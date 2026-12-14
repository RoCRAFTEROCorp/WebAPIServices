#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace altoria {

using PeerID = uint32_t;
constexpr PeerID kInvalidPeer = 0;

enum class NetworkEventType { Connected, Disconnected, Message };

struct NetworkEvent {
    NetworkEventType type;
    PeerID           peer = kInvalidPeer;
    std::string      data;               // payload for Message events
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
    virtual void  broadcast(const std::string& msg, PeerID exclude = 0)   = 0;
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
    virtual void  shutdown()                                              = 0;
    virtual bool  is_connected() const                                    = 0;
    virtual const char* backend_name() const                              = 0;
};

std::unique_ptr<NetworkServer> create_network_server();
std::unique_ptr<NetworkClient> create_network_client();
std::unique_ptr<NetworkServer> create_enet_server();
std::unique_ptr<NetworkClient> create_enet_client();

} // namespace altoria