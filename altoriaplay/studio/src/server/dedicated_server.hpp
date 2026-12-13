#pragma once

#include "formats/atpf.hpp"
#include "network/network.hpp"
#include "physics/physics.hpp"

#include <memory>
#include <string>
#include <vector>

namespace altoria::server {

struct DedicatedServerConfig {
    uint16_t port = 27015;
    float tick_rate = 60.0f;
    int max_players = 32;
};

struct DedicatedServerStats {
    uint64_t ticks = 0;
    uint64_t messages_received = 0;
    uint64_t players_connected = 0;
    std::size_t physics_bodies = 0;
};

class DedicatedServer {
public:
    DedicatedServer();
    ~DedicatedServer();
    bool load_place(const std::string& atpf_path,std::string& error);
    bool start(const DedicatedServerConfig& config,std::string& error);
    void tick(float elapsed_seconds);
    void shutdown();
    bool running() const;
    const ATDocument& document() const { return document_; }
    const DedicatedServerStats& stats() const { return stats_; }
    const char* network_backend() const;
private:
    void process_message(PeerID peer,const std::string& message);
    void broadcast_state();
    ATDocument document_;
    std::unique_ptr<PhysicsWorld> physics_;
    std::unique_ptr<NetworkServer> network_;
    std::vector<std::pair<std::string,BodyID>> bodies_;
    DedicatedServerConfig config_;
    DedicatedServerStats stats_;
    bool loaded_ = false;
    bool running_ = false;
};

} // namespace altoria::server
