#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace altoria {

using PeerID = uint32_t;
constexpr PeerID kInvalidPeer = 0;
// The TCP backend uses select(); keep the peer cap aligned with the API
// matchmaking limit (256). The Windows FD_SETSIZE is raised in network.cpp.
constexpr std::size_t kMaxTcpPeers = 256;

enum class NetworkEventType { Connected, Disconnected, Message };
enum class NetworkChannel : uint8_t {
    Control = 0,       // authentication and scene lifecycle (reliable)
    Chat = 1,          // chat/system notifications (reliable)
    Input = 2,         // client input intents (unreliable sequenced)
    Snapshot = 3,      // server world snapshots (unreliable sequenced)
    Assets = 4,        // asset/chunk transfer (reliable)
    Count = 5
};

struct NetworkEvent {
    NetworkEventType type;
    PeerID           peer = kInvalidPeer;
    std::string      data;               // decoded application payload for Message events
    NetworkChannel   channel = NetworkChannel::Control;
    uint32_t         sequence = 0;
};

class NetworkServer {
public:
    virtual ~NetworkServer() = default;
    virtual bool  listen(uint16_t port)                                   = 0;
    virtual bool  listen(uint16_t port, const std::string& bind_address) {
        (void)bind_address;
        return listen(port);
    }
    virtual void  poll(std::vector<NetworkEvent>& out)                    = 0;
    virtual void  send(PeerID peer, const std::string& msg)               = 0;
    virtual void  send_on_channel(PeerID peer, const std::string& msg,
                                  NetworkChannel channel, bool reliable = true) {
        (void)channel; (void)reliable; send(peer, msg);
    }
    virtual void  broadcast(const std::string& msg, PeerID exclude = 0)   = 0;
    virtual void  broadcast_on_channel(const std::string& msg, NetworkChannel channel,
                                       bool reliable = true, PeerID exclude = 0) {
        (void)channel; (void)reliable; broadcast(msg, exclude);
    }
    virtual void  kick(PeerID peer)                                       = 0;
    virtual void  shutdown()                                              = 0;
    virtual const char* backend_name() const                              = 0;
};

class NetworkClient {
public:
    virtual ~NetworkClient() = default;
    virtual bool  connect(const std::string& host, uint16_t port)         = 0;
    virtual void  poll(std::vector<NetworkEvent>& out)                    = 0;
    virtual void  send(const std::string& msg)                            = 0;
    virtual void  send_on_channel(const std::string& msg, NetworkChannel channel,
                                  bool reliable = true) {
        (void)channel; (void)reliable; send(msg);
    }
    virtual void  shutdown()                                              = 0;
    virtual bool  is_connected() const                                    = 0;
    virtual const char* backend_name() const                              = 0;
};

std::unique_ptr<NetworkServer> create_network_server();
std::unique_ptr<NetworkClient> create_network_client();
// Select the negotiated transport returned by AltoriaPlay matchmaking.
// Unknown/empty values intentionally use the build's default backend.
std::unique_ptr<NetworkClient> create_network_client(const std::string& backend);
std::unique_ptr<NetworkServer> create_enet_server();
std::unique_ptr<NetworkClient> create_enet_client();

} // namespace altoria