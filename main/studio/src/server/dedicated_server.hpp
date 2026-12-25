#pragma once

#include "formats/atpf.hpp"
#include "network/network.hpp"
#include "physics/physics.hpp"
#include "engine/character.hpp"
#include "scripting/luau_runtime.hpp"
#include "server/platform_control_client.hpp"

#include <cstdint>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace altoria::server {

struct DedicatedServerConfig {
    uint16_t port = 27015;
    std::string bind_address = "127.0.0.1";
    std::string authentication_token;
    std::string save_on_shutdown_path;
    // Optional AltoriaPlay matchmaking integration. When platform_game_id > 0,
    // the server registers itself and accepts only one-use join tickets.
    std::string api_base_url;
    std::string platform_server_key;
    std::string advertise_host;
    int64_t platform_game_id = 0;
    int64_t platform_game_version = 0; // published version number returned by Studio publish
    float tick_rate = 60.0f;
    int max_players = 32;
    int max_messages_per_second = 60;
};

struct DedicatedServerStats {
    uint64_t ticks = 0;
    uint64_t messages_received = 0;
    uint64_t players_connected = 0;
    uint64_t authentication_failures = 0;
    uint64_t rejected_messages = 0;
    uint64_t rate_limited_messages = 0;
    std::size_t physics_bodies = 0;
    double average_tick_time_ms = 0.0;
    double max_tick_time_ms = 0.0;
    bool persistence_succeeded = true;
};

class DedicatedServer {
public:
    DedicatedServer();
    ~DedicatedServer();
    bool load_place(const std::string& atpf_path, std::string& error);
    bool start(const DedicatedServerConfig& config, std::string& error);
    void tick(float elapsed_seconds);
    void shutdown();
    bool running() const;
    const ATDocument& document() const { return document_; }
    const DedicatedServerStats& stats() const { return stats_; }
    const std::string& last_error() const { return last_error_; }
    const char* network_backend() const;
private:
    struct PeerRate {
        std::chrono::steady_clock::time_point window_started{};
        int messages_in_window = 0;
        int violations = 0;
    };
    struct PlayerRuntime {
        engine::CharacterController controller;
        engine::CharacterInput input{};
        uint32_t last_input_sequence = 0;
        int64_t account_user_id = 0;
        bool has_input_sequence = false;
    };
    struct TicketRedemptionResult {
        bool valid = false;
        int64_t account_user_id = 0;
        std::string error;
    };
    struct PendingTicketRedemption {
        PeerID peer = kInvalidPeer;
        std::future<TicketRedemptionResult> result;
    };
    void finishPendingTicketRedemptions();
    void startPlatformHeartbeat();
    void stopPlatformHeartbeat();
    void process_message(PeerID peer, const std::string& message, NetworkChannel channel);
    void broadcast_state();
    void send_welcome(PeerID peer, int64_t accountUserId = 0);
    bool is_loopback_bind(const std::string& address) const;
    ATDocument document_;
    std::unique_ptr<PhysicsWorld> physics_;
    std::unique_ptr<NetworkServer> network_;
    std::vector<std::pair<std::string, BodyID>> bodies_;
    DedicatedServerConfig config_;
    DedicatedServerStats stats_;
    std::unordered_set<PeerID> authenticated_peers_;
    std::unordered_map<PeerID, PeerRate> peer_rates_;
    std::unordered_map<PeerID, PlayerRuntime> players_;
    std::unique_ptr<LuauPlaySession> server_scripts_;
    std::unique_ptr<PlatformControlClient> platform_control_;
    std::vector<PendingTicketRedemption> pending_ticket_redemptions_;
    std::unordered_set<PeerID> authenticating_peers_;
    std::thread platform_heartbeat_thread_;
    std::mutex platform_heartbeat_mutex_;
    std::condition_variable platform_heartbeat_cv_;
    bool platform_heartbeat_stop_ = false;
    std::atomic<int> platform_player_count_{0};
    std::atomic<bool> platform_heartbeat_failed_{false};
    std::string heartbeat_event_id_;
    std::string stepped_event_id_;
    float simulation_accumulator_ = 0.0f;
    float simulation_step_ = 1.0f / 60.0f;
    float spawn_x_ = 0.0f, spawn_y_ = 0.0f, spawn_z_ = 0.0f;
    bool loaded_ = false;
    bool running_ = false;
    std::string last_error_;
};

} // namespace altoria::server
