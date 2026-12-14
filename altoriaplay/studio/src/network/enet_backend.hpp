#include "network/network.hpp"
#ifdef ALTORIA_HAS_ENET

#include <enet/enet.h>
#include <unordered_map>

namespace altoria {
namespace {

std::string event_payload(const ENetPacket* p) {
    return std::string(reinterpret_cast<const char*>(p->data), p->dataLength);
}

class EnetServer final : public NetworkServer {
public:
    ~EnetServer() override { shutdown(); }

    bool listen(uint16_t port) override { return listen(port, "0.0.0.0"); }

    bool listen(uint16_t port, const std::string& bind_address) override {
        if (enet_initialize() != 0) return false;
        ENetAddress addr{};
        const std::string address = bind_address.empty() ? "127.0.0.1" : bind_address;
        if (address == "0.0.0.0" || address == "*") addr.host = ENET_HOST_ANY;
        else if (enet_address_set_host(&addr, address.c_str()) != 0) { enet_deinitialize(); return false; }
        addr.port = port;
        host_ = enet_host_create(&addr, 32, 2, 0, 0);
        if (!host_) enet_deinitialize();
        return host_ != nullptr;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (!host_) return;
        ENetEvent ev;
        while (enet_host_service(host_, &ev, 0) > 0) {
            switch (ev.type) {
                case ENET_EVENT_TYPE_CONNECT: {
                    const PeerID id = next_peer_++;
                    peers_[id] = ev.peer;
                    ev.peer->data = reinterpret_cast<void*>(uintptr_t(id));
                    out.push_back({NetworkEventType::Connected, id, {}});
                    break;
                }
                case ENET_EVENT_TYPE_DISCONNECT: {
                    const PeerID id = PeerID(uintptr_t(ev.peer->data));
                    peers_.erase(id);
                    out.push_back({NetworkEventType::Disconnected, id, {}});
                    break;
                }
                case ENET_EVENT_TYPE_RECEIVE: {
                    const PeerID id = PeerID(uintptr_t(ev.peer->data));
                    out.push_back({NetworkEventType::Message, id, event_payload(ev.packet)});
                    enet_packet_destroy(ev.packet);
                    break;
                }
                default: break;
            }
        }
    }

    void send(PeerID peer, const std::string& msg) override {
        auto it = peers_.find(peer);
        if (it == peers_.end()) return;
        ENetPacket* p = enet_packet_create(msg.data(), msg.size(), ENET_PACKET_FLAG_RELIABLE);
        enet_peer_send(it->second, 0, p);
    }

    void broadcast(const std::string& msg, PeerID exclude) override {
        ENetPacket* p = enet_packet_create(msg.data(), msg.size(), ENET_PACKET_FLAG_RELIABLE);
        enet_host_broadcast(host_, 0, p);
        (void)exclude;   // simple broadcast; caller can filter on receive side
    }

    void kick(PeerID peer) override {
        auto it = peers_.find(peer);
        if (it == peers_.end()) return;
        enet_peer_disconnect(it->second, 0);
        peers_.erase(it);
    }

    void shutdown() override {
        peers_.clear();
        if (host_) { enet_host_destroy(host_); host_ = nullptr; }
        enet_deinitialize();
    }

    const char* backend_name() const override { return "ENet"; }

private:
    ENetHost* host_ = nullptr;
    PeerID next_peer_ = 1;
    std::unordered_map<PeerID, ENetPeer*> peers_;
};

class EnetClient final : public NetworkClient {
public:
    ~EnetClient() override { shutdown(); }

    bool connect(const std::string& host, uint16_t port) override {
        if (enet_initialize() != 0) return false;
        host_ = enet_host_create(nullptr, 1, 2, 0, 0);
        if (!host_) return false;
        ENetAddress addr{};
        if (enet_address_set_host(&addr, host.c_str()) != 0) { shutdown(); return false; }
        addr.port = port;
        peer_ = enet_host_connect(host_, &addr, 2, 0);
        if (!peer_) { shutdown(); return false; }
        return true;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (!host_) return;
        ENetEvent ev;
        while (enet_host_service(host_, &ev, 0) > 0) {
            switch (ev.type) {
                case ENET_EVENT_TYPE_CONNECT:
                    connected_ = true;
                    out.push_back({NetworkEventType::Connected, kInvalidPeer, {}});
                    break;
                case ENET_EVENT_TYPE_DISCONNECT:
                    connected_ = false;
                    out.push_back({NetworkEventType::Disconnected, kInvalidPeer, {}});
                    break;
                case ENET_EVENT_TYPE_RECEIVE:
                    out.push_back({NetworkEventType::Message, kInvalidPeer, event_payload(ev.packet)});
                    enet_packet_destroy(ev.packet);
                    break;
                default: break;
            }
        }
    }

    void send(const std::string& msg) override {
        if (!peer_) return;
        ENetPacket* p = enet_packet_create(msg.data(), msg.size(), ENET_PACKET_FLAG_RELIABLE);
        enet_peer_send(peer_, 0, p);
    }

    void shutdown() override {
        if (peer_) { enet_peer_disconnect(peer_, 0); peer_ = nullptr; }
        if (host_) { enet_host_destroy(host_); host_ = nullptr; }
        enet_deinitialize();
    }

    bool is_connected() const override { return connected_; }
    const char* backend_name() const override { return "ENet"; }

private:
    ENetHost* host_ = nullptr;
    ENetPeer* peer_ = nullptr;
    bool connected_ = false;
};

} // namespace

std::unique_ptr<NetworkServer> create_enet_server() { return std::make_unique<EnetServer>(); }
std::unique_ptr<NetworkClient> create_enet_client() { return std::make_unique<EnetClient>(); }

} // namespace altoria
#else
namespace altoria {
std::unique_ptr<NetworkServer> create_enet_server() { return nullptr; }
std::unique_ptr<NetworkClient> create_enet_client() { return nullptr; }
}
#endif