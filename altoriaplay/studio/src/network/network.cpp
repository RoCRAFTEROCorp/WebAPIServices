#include "network/network.hpp"
#ifdef ALTORIA_HAS_ENET
#include "network/enet_backend.hpp"
#endif

#include <cstring>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  pragma comment(lib, "ws2_32.lib")
   using socket_t = SOCKET;
   constexpr socket_t kInvalidSocket = INVALID_SOCKET;
#  define ALTORIA_CLOSE_SOCKET(s) closesocket(s)
#else
#  include <arpa/inet.h>
#  include <errno.h>
#  include <fcntl.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <sys/select.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <unistd.h>
   using socket_t = int;
   constexpr socket_t kInvalidSocket = -1;
#  define ALTORIA_CLOSE_SOCKET(s) ::close(s)
#endif

namespace altoria {
namespace {

bool wsa_init() {
#ifdef _WIN32
    static bool done = false;
    if (!done) {
        WSADATA d;
        if (WSAStartup(MAKEWORD(2, 2), &d) != 0) return false;
        done = true;
    }
#endif
    return true;
}

bool make_nonblocking(socket_t s) {
#ifdef _WIN32
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
    const int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

bool would_block() {
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

// Length-prefix framing: [ u32_be length ][ payload ]
bool encode_frame(const std::string& msg, std::string& out) {
    if (msg.size() > (16u * 1024u * 1024u)) return false;
    out.resize(4 + msg.size());
    const uint32_t n = static_cast<uint32_t>(msg.size());
    out[0] = char((n >> 24) & 0xFF);
    out[1] = char((n >> 16) & 0xFF);
    out[2] = char((n >>  8) & 0xFF);
    out[3] = char((n      ) & 0xFF);
    std::memcpy(&out[4], msg.data(), msg.size());
    return true;
}

uint32_t decode_len(const char* p) {
    return (uint32_t(uint8_t(p[0])) << 24) |
           (uint32_t(uint8_t(p[1])) << 16) |
           (uint32_t(uint8_t(p[2])) <<  8) |
           (uint32_t(uint8_t(p[3])));
}

struct Conn {
    socket_t    fd = kInvalidSocket;
    PeerID      id = 0;
    std::string rx;
    std::string tx;
};

// -------------------- Server --------------------

class TcpServer final : public NetworkServer {
public:
    ~TcpServer() override { shutdown(); }

    bool listen(uint16_t port) override { return listen(port, "0.0.0.0"); }

    bool listen(uint16_t port, const std::string& bind_address) override {
        if (!wsa_init()) return false;
        listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd_ == kInvalidSocket) return false;

        int one = 1;
        setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof(one));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        const std::string address = bind_address.empty() ? "127.0.0.1" : bind_address;
        if (inet_pton(AF_INET, address.c_str(), &addr.sin_addr) != 1) { shutdown(); return false; }
        if (bind(listen_fd_, (sockaddr*)&addr, sizeof(addr)) != 0) { shutdown(); return false; }
        if (::listen(listen_fd_, 16) != 0)                        { shutdown(); return false; }
        if (!make_nonblocking(listen_fd_))                        { shutdown(); return false; }
        return true;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (listen_fd_ == kInvalidSocket) return;

        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(listen_fd_, &rd);
        socket_t max_fd = listen_fd_;
        for (auto& [id, c] : conns_) { (void)id; FD_SET(c.fd, &rd); if (c.fd > max_fd) max_fd = c.fd; }

        timeval tv{};                          // 0 = non-blocking
        const int ready = select(int(max_fd + 1), &rd, nullptr, nullptr, &tv);
        if (ready <= 0) { flush_writes(); return; }

        if (FD_ISSET(listen_fd_, &rd)) {
            for (;;) {
                socket_t fd = accept(listen_fd_, nullptr, nullptr);
                if (fd == kInvalidSocket) break;
                make_nonblocking(fd);
                Conn c;
                c.fd = fd;
                c.id = next_peer_++;
                conns_[c.id] = std::move(c);
                out.push_back({NetworkEventType::Connected, conns_[c.id].id, {}});
            }
        }

        for (auto it = conns_.begin(); it != conns_.end(); ) {
            if (!FD_ISSET(it->second.fd, &rd)) { ++it; continue; }

            char buf[4096];
            const int n = int(recv(it->second.fd, buf, sizeof(buf), 0));
            if (n == 0) {
                out.push_back({NetworkEventType::Disconnected, it->second.id, {}});
                ALTORIA_CLOSE_SOCKET(it->second.fd);
                it = conns_.erase(it);
                continue;
            }
            if (n < 0) {
                if (would_block()) { ++it; continue; }
                out.push_back({NetworkEventType::Disconnected, it->second.id, {}});
                ALTORIA_CLOSE_SOCKET(it->second.fd);
                it = conns_.erase(it);
                continue;
            }

            it->second.rx.append(buf, size_t(n));
            if (it->second.rx.size() > (16u * 1024u * 1024u + 4u)) {
                out.push_back({NetworkEventType::Disconnected, it->second.id, {}});
                ALTORIA_CLOSE_SOCKET(it->second.fd);
                it = conns_.erase(it);
                continue;
            }
            bool invalidFrame = false;
            while (it->second.rx.size() >= 4) {
                const uint32_t len = decode_len(it->second.rx.data());
                if (len > 16u * 1024u * 1024u) { invalidFrame = true; break; }
                if (it->second.rx.size() < 4 + len) break;
                std::string msg = it->second.rx.substr(4, len);
                it->second.rx.erase(0, 4 + len);
                out.push_back({NetworkEventType::Message, it->second.id, std::move(msg)});
            }
            if (invalidFrame) {
                out.push_back({NetworkEventType::Disconnected, it->second.id, {}});
                ALTORIA_CLOSE_SOCKET(it->second.fd);
                it = conns_.erase(it);
                continue;
            }
            ++it;
        }
        flush_writes();
    }

    void send(PeerID peer, const std::string& msg) override {
        auto it = conns_.find(peer);
        if (it == conns_.end()) return;
        std::string frame;
        if (!encode_frame(msg, frame)) return;
        it->second.tx.append(frame);
        flush_writes();
    }

    void broadcast(const std::string& msg, PeerID exclude) override {
        std::string frame;
        if (!encode_frame(msg, frame)) return;
        for (auto& [id, c] : conns_) {
            if (id == exclude) continue;
            c.tx.append(frame);
        }
        flush_writes();
    }

    void kick(PeerID peer) override {
        auto it = conns_.find(peer);
        if (it == conns_.end()) return;
        ALTORIA_CLOSE_SOCKET(it->second.fd);
        conns_.erase(it);
    }

    void shutdown() override {
        for (auto& [id, c] : conns_) { (void)id; ALTORIA_CLOSE_SOCKET(c.fd); }
        conns_.clear();
        if (listen_fd_ != kInvalidSocket) { ALTORIA_CLOSE_SOCKET(listen_fd_); listen_fd_ = kInvalidSocket; }
    }

    const char* backend_name() const override { return "TCP"; }

private:
    void flush_writes() {
        for (auto& [id, c] : conns_) {
            (void)id;
            if (c.tx.empty()) continue;
            const int sent = int(::send(c.fd, c.tx.data(), int(c.tx.size()), 0));
            if (sent > 0) c.tx.erase(0, size_t(sent));
        }
    }

    socket_t listen_fd_ = kInvalidSocket;
    PeerID   next_peer_ = 1;
    std::unordered_map<PeerID, Conn> conns_;
};

// -------------------- Client --------------------

class TcpClient final : public NetworkClient {
public:
    ~TcpClient() override { shutdown(); }

    bool connect(const std::string& host, uint16_t port) override {
        if (!wsa_init()) return false;
        shutdown();

        addrinfo hints{};
        hints.ai_family   = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        char port_str[8];
        std::snprintf(port_str, sizeof(port_str), "%u", unsigned(port));

        addrinfo* result = nullptr;
        if (getaddrinfo(host.c_str(), port_str, &hints, &result) != 0) return false;
        for (addrinfo* rp = result; rp; rp = rp->ai_next) {
            fd_ = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
            if (fd_ == kInvalidSocket) continue;
            if (::connect(fd_, rp->ai_addr, int(rp->ai_addrlen)) == 0) break;
            ALTORIA_CLOSE_SOCKET(fd_);
            fd_ = kInvalidSocket;
        }
        freeaddrinfo(result);
        if (fd_ == kInvalidSocket) return false;

        int one = 1;
        setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
        make_nonblocking(fd_);
        return true;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (fd_ == kInvalidSocket) return;

        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(fd_, &rd);
        timeval tv{};
        const int ready = select(int(fd_ + 1), &rd, nullptr, nullptr, &tv);
        if (ready <= 0) return;
        if (!FD_ISSET(fd_, &rd)) return;

        char buf[4096];
        const int n = int(recv(fd_, buf, sizeof(buf), 0));
        if (n == 0) {
            out.push_back({NetworkEventType::Disconnected, kInvalidPeer, {}});
            shutdown();
            return;
        }
        if (n < 0) {
            if (!would_block()) {
                out.push_back({NetworkEventType::Disconnected, kInvalidPeer, {}});
                shutdown();
            }
            return;
        }
        rx_.append(buf, size_t(n));
        if (rx_.size() > (16u * 1024u * 1024u + 4u)) {
            shutdown();
            out.push_back({NetworkEventType::Disconnected, 0, {}});
            return;
        }
        while (rx_.size() >= 4) {
            const uint32_t len = decode_len(rx_.data());
            if (len > 16u * 1024u * 1024u) {
                shutdown();
                out.push_back({NetworkEventType::Disconnected, 0, {}});
                return;
            }
            if (rx_.size() < 4 + len) break;
            std::string msg = rx_.substr(4, len);
            rx_.erase(0, 4 + len);
            out.push_back({NetworkEventType::Message, kInvalidPeer, std::move(msg)});
        }
    }

    void send(const std::string& msg) override {
        if (fd_ == kInvalidSocket) return;
        std::string frame;
        if (!encode_frame(msg, frame)) return;
        (void)::send(fd_, frame.data(), int(frame.size()), 0);
    }

    void shutdown() override {
        if (fd_ != kInvalidSocket) { ALTORIA_CLOSE_SOCKET(fd_); fd_ = kInvalidSocket; }
        rx_.clear();
    }

    bool is_connected() const override { return fd_ != kInvalidSocket; }
    const char* backend_name() const override { return "TCP"; }

private:
    socket_t    fd_ = kInvalidSocket;
    std::string rx_;
};

} // namespace

std::unique_ptr<NetworkServer> create_network_server() {
#ifdef ALTORIA_HAS_ENET
    if (auto e = create_enet_server()) return e;
#endif
    return std::make_unique<TcpServer>();
}

std::unique_ptr<NetworkClient> create_network_client() {
#ifdef ALTORIA_HAS_ENET
    if (auto e = create_enet_client()) return e;
#endif
    return std::make_unique<TcpClient>();
}

#ifndef ALTORIA_HAS_ENET
std::unique_ptr<NetworkServer> create_enet_server() { return nullptr; }
std::unique_ptr<NetworkClient> create_enet_client() { return nullptr; }
#endif

} // namespace altoria