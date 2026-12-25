#pragma once
#include "network/network.hpp"
#include "network/protocol.hpp"
#ifdef ALTORIA_HAS_ENET

#include <enet/enet.h>
#include <array>
#include <mutex>
#include <unordered_map>

namespace altoria {
namespace {

std::mutex g_enet_mutex;
unsigned int g_enet_users = 0;
bool acquire_enet() {
    std::lock_guard<std::mutex> lock(g_enet_mutex);
    if (g_enet_users == 0 && enet_initialize() != 0) return false;
    ++g_enet_users;
    return true;
}
void release_enet() {
    std::lock_guard<std::mutex> lock(g_enet_mutex);
    if (g_enet_users > 0 && --g_enet_users == 0) enet_deinitialize();
}

constexpr std::size_t kMaxPacketBytes = netproto::kMaxPayloadBytes + netproto::kHeaderSize;
constexpr std::size_t kChannelCount = static_cast<std::size_t>(NetworkChannel::Count);

bool decode_event(const ENetEvent& event, NetworkEvent& output) {
    if (!event.packet || event.packet->dataLength > kMaxPacketBytes) return false;
    const std::string packet(reinterpret_cast<const char*>(event.packet->data), event.packet->dataLength);
    std::string payload;
    NetworkChannel channel = NetworkChannel::Control;
    bool reliable = true;
    uint32_t sequence = 0;
    if (!netproto::decode(packet, payload, channel, reliable, sequence, false)) return false;
    if (static_cast<uint8_t>(channel) != event.channelID) return false;
    output = {NetworkEventType::Message, kInvalidPeer, std::move(payload), channel, sequence};
    return true;
}

class EnetServer final : public NetworkServer {
public:
    ~EnetServer() override { shutdown(); }

    bool listen(uint16_t port) override { return listen(port, "0.0.0.0"); }

    bool listen(uint16_t port, const std::string& bind_address) override {
        shutdown();
        if (!acquire_enet()) return false;
        enet_acquired_ = true;
        ENetAddress addr{};
        const std::string address = bind_address.empty() ? "127.0.0.1" : bind_address;
        if (address == "0.0.0.0" || address == "*") addr.host = ENET_HOST_ANY;
        else if (enet_address_set_host(&addr, address.c_str()) != 0) { shutdown(); return false; }
        addr.port = port;
        host_ = enet_host_create(&addr, 256, static_cast<size_t>(NetworkChannel::Count), 0, 0);
        if (!host_) { shutdown(); return false; }
        return true;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (!host_) return;
        ENetEvent ev{};
        while (enet_host_service(host_, &ev, 0) > 0) {
            switch (ev.type) {
                case ENET_EVENT_TYPE_CONNECT: {
                    const PeerID id = next_peer_++;
                    peers_[id] = ev.peer;
                    tx_sequences_[id].fill(1);
                    rx_sequences_[id].fill(0);
                    rx_seen_[id].fill(false);
                    ev.peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(id));
                    enet_peer_timeout(ev.peer, 8, 5000, 30000);
                    out.push_back({NetworkEventType::Connected, id, {}});
                    break;
                }
                case ENET_EVENT_TYPE_DISCONNECT: {
                    const PeerID id = static_cast<PeerID>(reinterpret_cast<uintptr_t>(ev.peer->data));
                    peers_.erase(id);
                    tx_sequences_.erase(id);
                    rx_sequences_.erase(id);
                    rx_seen_.erase(id);
                    out.push_back({NetworkEventType::Disconnected, id, {}});
                    break;
                }
                case ENET_EVENT_TYPE_RECEIVE: {
                    const PeerID id = static_cast<PeerID>(reinterpret_cast<uintptr_t>(ev.peer->data));
                    NetworkEvent decoded{};
                    decoded.peer = id;
                    const auto rxIt = rx_sequences_.find(id);
                    const auto seenIt = rx_seen_.find(id);
                    if (decode_event(ev, decoded) && rxIt != rx_sequences_.end() && seenIt != rx_seen_.end()) {
                        const auto channelIndex = static_cast<std::size_t>(decoded.channel);
                        if (decoded.sequence != 0 && channelIndex < kChannelCount &&
                            (!seenIt->second[channelIndex] || decoded.sequence > rxIt->second[channelIndex])) {
                            seenIt->second[channelIndex] = true;
                            rxIt->second[channelIndex] = decoded.sequence;
                            out.push_back(std::move(decoded));
                        } else enet_peer_disconnect_now(ev.peer, 0x1002);
                    } else enet_peer_disconnect_now(ev.peer, 0x1001);
                    enet_packet_destroy(ev.packet);
                    break;
                }
                default: break;
            }
        }
    }

    void send(PeerID peer, const std::string& msg) override {
        send_on_channel(peer, msg, NetworkChannel::Control, true);
    }

    void send_on_channel(PeerID peer, const std::string& msg,
                         NetworkChannel channel, bool reliable) override {
        auto peerIt = peers_.find(peer);
        auto sequenceIt = tx_sequences_.find(peer);
        if (!host_ || peerIt == peers_.end() || sequenceIt == tx_sequences_.end()) return;
        const auto channelIndex = static_cast<std::size_t>(channel);
        if (channelIndex >= kChannelCount) return;
        std::string packet;
        if (!netproto::encode(msg, channel, reliable, sequenceIt->second[channelIndex]++, packet)) return;
        const enet_uint32 flags = reliable ? ENET_PACKET_FLAG_RELIABLE : 0;
        ENetPacket* p = enet_packet_create(packet.data(), packet.size(), flags);
        if (!p) return;
        if (enet_peer_send(peerIt->second, static_cast<enet_uint8>(channelIndex), p) != 0)
            enet_packet_destroy(p);
        enet_host_flush(host_);
    }

    void broadcast(const std::string& msg, PeerID exclude) override {
        broadcast_on_channel(msg, NetworkChannel::Control, true, exclude);
    }

    void broadcast_on_channel(const std::string& msg, NetworkChannel channel,
                              bool reliable, PeerID exclude) override {
        const auto channelIndex = static_cast<std::size_t>(channel);
        if (!host_ || channelIndex >= kChannelCount) return;
        for (const auto& entry : peers_) {
            if (entry.first == exclude) continue;
            auto sequenceIt = tx_sequences_.find(entry.first);
            if (sequenceIt == tx_sequences_.end()) continue;
            std::string packet;
            if (!netproto::encode(msg, channel, reliable, sequenceIt->second[channelIndex]++, packet)) continue;
            ENetPacket* p = enet_packet_create(packet.data(), packet.size(),
                                               reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
            if (p && enet_peer_send(entry.second, static_cast<enet_uint8>(channelIndex), p) != 0)
                enet_packet_destroy(p);
        }
        enet_host_flush(host_);
    }

    void kick(PeerID peer) override {
        auto it = peers_.find(peer);
        if (it == peers_.end()) return;
        enet_peer_disconnect(it->second, 0);
        enet_host_flush(host_);
    }

    void shutdown() override {
        peers_.clear();
        tx_sequences_.clear();
        rx_sequences_.clear();
        rx_seen_.clear();
        if (host_) { enet_host_destroy(host_); host_ = nullptr; }
        if (enet_acquired_) { release_enet(); enet_acquired_ = false; }
    }

    const char* backend_name() const override { return "ENet"; }

private:
    ENetHost* host_ = nullptr;
    PeerID next_peer_ = 1;
    bool enet_acquired_ = false;
    std::unordered_map<PeerID, ENetPeer*> peers_;
    std::unordered_map<PeerID, std::array<uint32_t, kChannelCount>> tx_sequences_;
    std::unordered_map<PeerID, std::array<uint32_t, kChannelCount>> rx_sequences_;
    std::unordered_map<PeerID, std::array<bool, kChannelCount>> rx_seen_;
};

class EnetClient final : public NetworkClient {
public:
    ~EnetClient() override { shutdown(); }

    bool connect(const std::string& host, uint16_t port) override {
        shutdown();
        if (!acquire_enet()) return false;
        enet_acquired_ = true;
        host_ = enet_host_create(nullptr, 1, static_cast<size_t>(NetworkChannel::Count), 0, 0);
        if (!host_) { shutdown(); return false; }
        ENetAddress addr{};
        if (enet_address_set_host(&addr, host.c_str()) != 0) { shutdown(); return false; }
        addr.port = port;
        peer_ = enet_host_connect(host_, &addr, static_cast<size_t>(NetworkChannel::Count), 0);
        if (!peer_) { shutdown(); return false; }
        tx_sequences_.fill(1);
        rx_sequences_.fill(0);
        rx_seen_.fill(false);
        return true;
    }

    void poll(std::vector<NetworkEvent>& out) override {
        out.clear();
        if (!host_) return;
        ENetEvent ev{};
        while (enet_host_service(host_, &ev, 0) > 0) {
            switch (ev.type) {
                case ENET_EVENT_TYPE_CONNECT:
                    connected_ = true;
                    enet_peer_timeout(ev.peer, 8, 5000, 30000);
                    out.push_back({NetworkEventType::Connected, kInvalidPeer, {}});
                    break;
                case ENET_EVENT_TYPE_DISCONNECT:
                    connected_ = false;
                    out.push_back({NetworkEventType::Disconnected, kInvalidPeer, {}});
                    peer_ = nullptr;
                    break;
                case ENET_EVENT_TYPE_RECEIVE: {
                    NetworkEvent decoded{};
                    if (decode_event(ev, decoded)) {
                        const auto channelIndex = static_cast<std::size_t>(decoded.channel);
                        if (decoded.sequence != 0 && channelIndex < kChannelCount &&
                            (!rx_seen_[channelIndex] || decoded.sequence > rx_sequences_[channelIndex])) {
                            rx_seen_[channelIndex] = true;
                            rx_sequences_[channelIndex] = decoded.sequence;
                            out.push_back(std::move(decoded));
                        } else if (peer_) enet_peer_disconnect_now(peer_, 0x1002);
                    } else if (peer_) enet_peer_disconnect_now(peer_, 0x1001);
                    enet_packet_destroy(ev.packet);
                    break;
                }
                default: break;
            }
        }
    }

    void send(const std::string& msg) override {
        send_on_channel(msg, NetworkChannel::Control, true);
    }

    void send_on_channel(const std::string& msg, NetworkChannel channel, bool reliable) override {
        if (!peer_ || !connected_) return;
        const auto channelIndex = static_cast<std::size_t>(channel);
        if (channelIndex >= kChannelCount) return;
        std::string packet;
        if (!netproto::encode(msg, channel, reliable, tx_sequences_[channelIndex]++, packet)) return;
        ENetPacket* p = enet_packet_create(packet.data(), packet.size(),
                                           reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
        if (!p) return;
        if (enet_peer_send(peer_, static_cast<enet_uint8>(channelIndex), p) != 0)
            enet_packet_destroy(p);
        enet_host_flush(host_);
    }

    void shutdown() override {
        connected_ = false;
        peer_ = nullptr;
        tx_sequences_.fill(1);
        rx_sequences_.fill(0);
        rx_seen_.fill(false);
        if (host_) { enet_host_destroy(host_); host_ = nullptr; }
        if (enet_acquired_) { release_enet(); enet_acquired_ = false; }
    }

    bool is_connected() const override { return connected_; }
    const char* backend_name() const override { return "ENet"; }

private:
    ENetHost* host_ = nullptr;
    ENetPeer* peer_ = nullptr;
    bool connected_ = false;
    bool enet_acquired_ = false;
    std::array<uint32_t, kChannelCount> tx_sequences_{};
    std::array<uint32_t, kChannelCount> rx_sequences_{};
    std::array<bool, kChannelCount> rx_seen_{};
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
