#include "server/dedicated_server.hpp"
#include "core/datamodel/datamodel.hpp"
#include "scripting/luau_runtime.hpp"

#include <algorithm>
#include <fstream>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <limits>
#include <iterator>
#include <sstream>
#include <exception>

namespace altoria::server {
namespace {
std::string json_escape(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (unsigned char c : value) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: if (c >= 0x20) out += char(c); break;
        }
    }
    return out;
}

float number_property(const Instance& instance, const char* key, float fallback) {
    const auto it = instance.properties.find(key);
    if (it == instance.properties.end()) return fallback;
    char* end = nullptr;
    const float value = std::strtof(it->second.c_str(), &end);
    return end && *end == '\0' && std::isfinite(value) ? value : fallback;
}

Vec3 size_half_extents(const Instance& instance) {
    const auto it = instance.properties.find("size");
    const std::string value = it == instance.properties.end() ? "4,1,2" : it->second;
    std::istringstream dims(value);
    char comma1 = 0, comma2 = 0;
    float x = 4.0f, y = 1.0f, z = 2.0f;
    if (!(dims >> x >> comma1 >> y >> comma2 >> z) || comma1 != ',' || comma2 != ',' ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return {2.0f, 0.5f, 1.0f};
    return {std::max(0.025f, std::fabs(x) * 0.5f),
            std::max(0.025f, std::fabs(y) * 0.5f),
            std::max(0.025f, std::fabs(z) * 0.5f)};
}

std::string property_value(const Instance& instance, const char* key) {
    const auto it = instance.properties.find(key);
    return it == instance.properties.end() ? std::string{} : it->second;
}

std::string json_string_field(const std::string& json, const std::string& field) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return {};
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return {};
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' || json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    if (cursor >= json.size() || json[cursor] != '"') return {};
    ++cursor;
    std::string result;
    auto appendUtf8 = [&](uint32_t codepoint) {
        if (codepoint <= 0x7f) result.push_back(static_cast<char>(codepoint));
        else if (codepoint <= 0x7ff) {
            result.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else if (codepoint <= 0xffff) {
            result.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        } else {
            result.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
            result.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        }
    };
    auto readHexQuad = [&](uint32_t& value) {
        if (cursor + 4 > json.size()) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) {
            const char ch = json[cursor++];
            uint32_t digit = 0;
            if (ch >= '0' && ch <= '9') digit = static_cast<uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') digit = static_cast<uint32_t>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') digit = static_cast<uint32_t>(ch - 'A' + 10);
            else return false;
            value = (value << 4) | digit;
        }
        return true;
    };
    while (cursor < json.size()) {
        const unsigned char ch = static_cast<unsigned char>(json[cursor++]);
        if (ch == '"') return result;
        if (ch < 0x20) return {};
        if (ch != '\\') { result.push_back(static_cast<char>(ch)); continue; }
        if (cursor >= json.size()) return {};
        const char escape = json[cursor++];
        switch (escape) {
            case '"': result.push_back('"'); break;
            case '\\': result.push_back('\\'); break;
            case '/': result.push_back('/'); break;
            case 'b': result.push_back('\b'); break;
            case 'f': result.push_back('\f'); break;
            case 'n': result.push_back('\n'); break;
            case 'r': result.push_back('\r'); break;
            case 't': result.push_back('\t'); break;
            case 'u': {
                uint32_t codepoint = 0;
                if (!readHexQuad(codepoint)) return {};
                if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
                    if (cursor + 2 > json.size() || json[cursor] != '\\' || json[cursor + 1] != 'u') return {};
                    cursor += 2;
                    uint32_t low = 0;
                    if (!readHexQuad(low) || low < 0xdc00 || low > 0xdfff) return {};
                    codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
                } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) return {};
                appendUtf8(codepoint);
                break;
            }
            default: return {};
        }
    }
    return {};
}


float json_number_field(const std::string& json, const std::string& field, float fallback) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return fallback;
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return fallback;
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' || json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    char* end = nullptr;
    const float value = std::strtof(json.c_str() + cursor, &end);
    if (end == json.c_str() + cursor || !std::isfinite(value)) return fallback;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end != ',' && *end != '}' && *end != ']') return fallback;
    return value;
}

uint32_t json_u32_field(const std::string& json, const std::string& field, uint32_t fallback) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return fallback;
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return fallback;
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' ||
           json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    if (cursor >= json.size() || json[cursor] < '0' || json[cursor] > '9') return fallback;
    errno = 0;
    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(json.c_str() + cursor, &end, 10);
    if (errno == ERANGE || end == json.c_str() + cursor || parsed > std::numeric_limits<uint32_t>::max()) return fallback;
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*end != ',' && *end != '}' && *end != ']') return fallback;
    return static_cast<uint32_t>(parsed);
}

bool json_bool_field(const std::string& json, const std::string& field, bool fallback) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return fallback;
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return fallback;
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' || json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    if (json.compare(cursor, 4, "true") == 0) return true;
    if (json.compare(cursor, 5, "false") == 0) return false;
    return fallback;
}

bool constant_time_equal(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    unsigned char difference = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        difference |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]);
    return difference == 0;
}

bool is_ipv4_address(const std::string& value) {
    if (value.empty()) return false;
    unsigned int octets[4]{};
    char tail = 0;
    if (std::sscanf(value.c_str(), "%u.%u.%u.%u%c", &octets[0], &octets[1], &octets[2], &octets[3], &tail) != 4)
        return false;
    return std::all_of(std::begin(octets), std::end(octets), [](unsigned int octet) { return octet <= 255; });
}
} // namespace

DedicatedServer::DedicatedServer() = default;
DedicatedServer::~DedicatedServer() { shutdown(); }

bool DedicatedServer::load_place(const std::string& path, std::string& error) {
    shutdown();
    ATDocument loaded;
    if (!read_atpf(path, loaded, error)) return false;
    document_ = std::move(loaded);
    loaded_ = true;
    last_error_.clear();
    return true;
}

bool DedicatedServer::is_loopback_bind(const std::string& address) const {
    return address == "127.0.0.1" || address == "localhost";
}

bool DedicatedServer::start(const DedicatedServerConfig& config, std::string& error) {
    if (!loaded_) { error = "load a valid ATPF place before starting the game server"; return false; }
    if (config.port == 0 || !std::isfinite(config.tick_rate) || config.tick_rate < 10 || config.tick_rate > 240 ||
        config.max_players < 1 || config.max_players > 256 || config.max_messages_per_second < 1 ||
        config.max_messages_per_second > 10000 || !is_ipv4_address(config.bind_address)) {
        error = "invalid bind address, server port, tick rate (10-240), player limit (1-256), or message rate";
        return false;
    }
    const bool platformConfigured = config.platform_game_id > 0 || !config.platform_server_key.empty() ||
        !config.advertise_host.empty() || !config.api_base_url.empty() || config.platform_game_version > 0;
    if (platformConfigured) {
        std::vector<std::string> missing;
        if (config.platform_game_id <= 0) missing.emplace_back("--game-id must be a positive game ID");
        if (config.platform_game_version <= 0) missing.emplace_back("--game-version must be the positive current published version");
        if (config.api_base_url.empty()) missing.emplace_back("--api-url is empty (or ALTORIA_API_URL is not set)");
        if (config.advertise_host.empty()) missing.emplace_back("--advertise is empty");
        if (config.platform_server_key.empty()) missing.emplace_back("ALTORIAPLAY_GAME_SERVER_KEY is not set in this PowerShell process");
        else if (config.platform_server_key.size() < 32) missing.emplace_back("ALTORIAPLAY_GAME_SERVER_KEY is shorter than 32 characters");
        if (!missing.empty()) {
            error = "AltoriaPlay matchmaking configuration is incomplete: ";
            for (std::size_t i = 0; i < missing.size(); ++i) {
                if (i) error += "; ";
                error += missing[i];
            }
            return false;
        }
    }
    if (!platformConfigured && !is_loopback_bind(config.bind_address) && config.authentication_token.size() < 32) {
        error = "non-loopback binds require matchmaking registration or a legacy authentication token of at least 32 characters";
        return false;
    }
    if (!config.authentication_token.empty() && config.authentication_token.size() < 32) {
        error = "authentication token must contain at least 32 characters";
        return false;
    }

    config_ = config;
    last_error_.clear();
    stats_ = {};
    authenticated_peers_.clear();
    peer_rates_.clear();
    platform_player_count_.store(0);
    players_.clear();
    simulation_accumulator_ = 0.0f;
    simulation_step_ = 1.0f / config.tick_rate;
    spawn_x_ = spawn_y_ = spawn_z_ = 0.0f;
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "SpawnLocation") continue;
        spawn_x_ = instance.transform[12];
        spawn_y_ = instance.transform[13] + size_half_extents(instance).y;
        spawn_z_ = instance.transform[14];
        break;
    }
    physics_ = create_physics_world();
    if (!physics_ || !physics_->init(PhysicsConfig{{0, -9.81f, 0}, 1.0f / config_.tick_rate, 2})) {
        error = "could not initialize physics backend";
        physics_.reset();
        return false;
    }
    bodies_.clear();
    for (const auto& instance : document_.instances) {
        if (instance.class_name != "Part" && instance.class_name != "MeshPart" && instance.class_name != "SpawnLocation") continue;
        RigidBodyDesc body;
        const auto anchored = instance.properties.find("anchored");
        const auto anchoredUpper = instance.properties.find("Anchored");
        const bool isAnchored = instance.class_name == "SpawnLocation" ||
            (anchored != instance.properties.end() && anchored->second == "true") ||
            (anchoredUpper != instance.properties.end() && anchoredUpper->second == "true");
        body.type = isAnchored ? BodyType::Static : BodyType::Dynamic;
        body.use_gravity = body.type == BodyType::Dynamic;
        body.position = {instance.transform[12], instance.transform[13], instance.transform[14]};
        body.half_extents = size_half_extents(instance);
        const std::string shape = property_value(instance, "shape");
        if (shape == "sphere" || shape == "Sphere") body.shape = ShapeType::Sphere;
        else if (shape == "capsule" || shape == "Capsule") body.shape = ShapeType::Capsule;
        body.radius = std::clamp(number_property(instance, "radius", body.shape == ShapeType::Capsule ? body.half_extents.x : 0.5f), 0.01f, 10000.0f);
        body.capsule_half_height = std::clamp(number_property(instance, "capsule_half_height", body.half_extents.y), 0.0f, 10000.0f);
        body.mass = std::max(0.01f, number_property(instance, "mass", 1.0f));
        body.restitution = std::clamp(number_property(instance, "restitution", 0.15f), 0.0f, 1.0f);
        body.friction = std::clamp(number_property(instance, "friction", 0.65f), 0.0f, 1.0f);
        body.linear_damping = std::clamp(number_property(instance, "linear_damping", 0.05f), 0.0f, 20.0f);
        body.angular_damping = std::clamp(number_property(instance, "angular_damping", 0.05f), 0.0f, 20.0f);
        body.gravity_scale = std::clamp(number_property(instance, "gravity_scale", 1.0f), -10.0f, 10.0f);
        const BodyID id = physics_->add_body(body);
        if (id != kInvalidBody) bodies_.emplace_back(instance.id, id);
    }
    // A dedicated server runs Script instances only. LocalScript instances are
    // never trusted/executed on the authoritative host.
    server_scripts_.reset();
    heartbeat_event_id_.clear();
    stepped_event_id_.clear();
    if (auto* runService = find_service(document_, "RunService")) {
        const std::string runServiceId = runService->id;
        for (const auto& child : document_.instances) {
            if (child.parent_id != runServiceId || child.class_name != "BindableEvent") continue;
            if (child.name == "Heartbeat") heartbeat_event_id_ = child.id;
            else if (child.name == "Stepped") stepped_event_id_ = child.id;
        }
        auto ensureSignal = [&](const char* name, std::string& id) {
            if (!id.empty()) return;
            Instance signal;
            signal.id = generate_instance_id();
            signal.parent_id = runServiceId;
            signal.class_name = "BindableEvent";
            signal.name = name;
            signal.properties["engine_signal"] = "true";
            id = signal.id;
            document_.instances.push_back(std::move(signal));
        };
        ensureSignal("Heartbeat", heartbeat_event_id_);
        ensureSignal("Stepped", stepped_event_id_);
    }
    if (LuauRuntime::available()) {
        server_scripts_ = std::make_unique<LuauPlaySession>();
        std::string runtimeError;
        if (!server_scripts_->begin(document_, LuauScriptContext::Server, 4, runtimeError)) {
            last_error_ = "server Luau VM unavailable: " + runtimeError;
            server_scripts_.reset();
        } else {
            // Copy sources before execution because scripts can mutate the DataModel.
            std::vector<std::pair<std::string, std::string>> startupScripts;
            for (const auto& instance : document_.instances) {
                if (instance.class_name != "Script") continue;
                const std::string source = property_value(instance, "source");
                if (!source.empty()) startupScripts.emplace_back(instance.name, source);
            }
            for (const auto& script : startupScripts) {
                const ScriptResult result = server_scripts_->start_script(script.first, script.second);
                if (!result.ok && !result.output.empty()) last_error_ = result.output;
            }
        }
    }

    network_ = create_network_server();
    if (!network_ || !network_->listen(config_.port, config_.bind_address)) {
        error = "could not bind TCP/ENet listen socket on " + config_.bind_address + ":" + std::to_string(config_.port);
        shutdown();
        return false;
    }
    if (config_.platform_game_id > 0) {
        std::string transport = network_->backend_name() && std::string(network_->backend_name()) == "ENet" ? "enet" : "tcp";
        platform_control_ = std::make_unique<PlatformControlClient>(config_.api_base_url,
            config_.platform_server_key, config_.platform_game_id, config_.platform_game_version,
            config_.advertise_host, config_.port, config_.max_players, transport);
        if (!platform_control_->registerServer(error)) {
            error = "AltoriaPlay server registration failed: " + error;
            shutdown();
            return false;
        }
        platform_player_count_.store(0);
        try {
            startPlatformHeartbeat();
        } catch (const std::exception& exception) {
            error = std::string("could not start AltoriaPlay heartbeat worker: ") + exception.what();
            shutdown();
            return false;
        }
    }
    stats_.physics_bodies = bodies_.size();
    running_ = true;
    error.clear();
    return true;
}

void DedicatedServer::startPlatformHeartbeat() {
    if (!platform_control_ || platform_heartbeat_thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(platform_heartbeat_mutex_);
        platform_heartbeat_stop_ = false;
    }
    platform_heartbeat_failed_.store(false);
    platform_heartbeat_thread_ = std::thread([this] {
        std::unique_lock<std::mutex> lock(platform_heartbeat_mutex_);
        while (!platform_heartbeat_cv_.wait_for(lock, std::chrono::seconds(10), [this] {
            return platform_heartbeat_stop_;
        })) {
            const int playerCount = platform_player_count_.load();
            lock.unlock();
            std::string heartbeatError;
            const bool success = platform_control_ && platform_control_->heartbeat(playerCount, heartbeatError);
            platform_heartbeat_failed_.store(!success);
            lock.lock();
        }
    });
}

void DedicatedServer::stopPlatformHeartbeat() {
    {
        std::lock_guard<std::mutex> lock(platform_heartbeat_mutex_);
        platform_heartbeat_stop_ = true;
    }
    platform_heartbeat_cv_.notify_all();
    if (platform_heartbeat_thread_.joinable()) platform_heartbeat_thread_.join();
}

void DedicatedServer::finishPendingTicketRedemptions() {
    for (auto it = pending_ticket_redemptions_.begin(); it != pending_ticket_redemptions_.end();) {
        if (!it->result.valid() || it->result.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
            ++it;
            continue;
        }
        const PeerID peer = it->peer;
        TicketRedemptionResult result;
        try {
            result = it->result.get();
        } catch (const std::exception& exception) {
            result.error = exception.what();
        } catch (...) {
            result.error = "unexpected ticket redemption failure";
        }
        it = pending_ticket_redemptions_.erase(it);
        authenticating_peers_.erase(peer);

        // A client may disconnect while the HTTPS redemption is in flight.
        // Its next heartbeat reconciles the server's player count with reality.
        if (peer_rates_.find(peer) == peer_rates_.end() || !network_) continue;

        if (!result.valid) {
            ++stats_.authentication_failures;
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"authentication_failed\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            players_.erase(peer);
            if (!result.error.empty()) last_error_ = "join ticket rejected: " + result.error;
            continue;
        }
        if (authenticated_peers_.size() >= static_cast<std::size_t>(config_.max_players)) {
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"rejected\",\"reason\":\"server_full\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            players_.erase(peer);
            continue;
        }

        authenticated_peers_.insert(peer);
        ++stats_.players_connected;
        PlayerRuntime player;
        player.account_user_id = result.account_user_id;
        player.controller.respawn(spawn_x_, spawn_y_, spawn_z_);
        players_.emplace(peer, std::move(player));
        send_welcome(peer, result.account_user_id);
    }
}

void DedicatedServer::tick(float elapsed_seconds) {
    if (!running_ || !physics_ || !network_) return;
    const auto tickStart = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::isfinite(elapsed_seconds) ? elapsed_seconds : 0.0f, 0.0f, 0.25f);

    std::vector<NetworkEvent> events;
    network_->poll(events);
    for (const auto& event : events) {
        if (event.type == NetworkEventType::Connected) {
            peer_rates_[event.peer] = PeerRate{std::chrono::steady_clock::now(), 0, 0};
            if (config_.authentication_token.empty() && !platform_control_) {
                if (authenticated_peers_.size() >= static_cast<std::size_t>(config_.max_players)) {
                    ++stats_.rejected_messages;
                    network_->send(event.peer, "{\"type\":\"rejected\",\"reason\":\"server_full\"}");
                    network_->kick(event.peer);
                } else {
                    authenticated_peers_.insert(event.peer);
                    ++stats_.players_connected;
                    PlayerRuntime player;
                    player.controller.respawn(spawn_x_, spawn_y_, spawn_z_);
                    players_.emplace(event.peer, std::move(player));
                    send_welcome(event.peer);
                }
            } else {
                network_->send(event.peer, "{\"type\":\"hello\",\"protocol\":2,\"auth_required\":true,\"auth_scheme\":\"altoriaplay_join_ticket\"}");
            }
        } else if (event.type == NetworkEventType::Disconnected) {
            if (authenticated_peers_.erase(event.peer) > 0 && stats_.players_connected > 0) --stats_.players_connected;
            peer_rates_.erase(event.peer);
            authenticating_peers_.erase(event.peer);
            players_.erase(event.peer);
        } else if (event.type == NetworkEventType::Message) {
            ++stats_.messages_received;
            process_message(event.peer, event.data, event.channel);
        }
    }
    finishPendingTicketRedemptions();
    // Count in-flight ticket redemptions as occupied slots too. The API may
    // already have atomically converted a reservation into player_count while
    // the HTTPS response is still being processed by this server tick.
    platform_player_count_.store(static_cast<int>(authenticated_peers_.size() + authenticating_peers_.size()));
    if (platform_heartbeat_failed_.load())
        last_error_ = "AltoriaPlay matchmaking heartbeat failed; new joins may be temporarily unavailable";
    else if (last_error_.rfind("AltoriaPlay matchmaking heartbeat failed", 0) == 0)
        last_error_.clear();

    // Bounded fixed-step simulation. A long host stall may drop excess accumulated
    // time instead of allowing an unbounded catch-up spiral.
    simulation_accumulator_ = std::min(simulation_accumulator_ + dt, simulation_step_ * 8.0f);
    int simulatedSteps = 0;
    while (simulation_accumulator_ >= simulation_step_ && simulatedSteps < 8) {
        if (server_scripts_ && server_scripts_->running()) {
            const ScriptResult scheduled = server_scripts_->step(simulation_step_);
            if (!scheduled.ok && !scheduled.output.empty()) last_error_ = scheduled.output;
            if (!stepped_event_id_.empty()) {
                const ScriptResult stepped = server_scripts_->fire_event(stepped_event_id_, simulation_step_);
                if (!stepped.ok && !stepped.output.empty()) last_error_ = stepped.output;
            }
        }
        physics_->step(simulation_step_);
        // Refresh authoritative colliders after the physics step, then resolve
        // player capsules against solid scene AABBs (in addition to the spawn floor).
        for (const auto& pair : bodies_) {
            auto* instance = find_instance(document_, pair.first);
            if (!instance || property_value(*instance, "can_collide") == "false" ||
                property_value(*instance, "CanCollide") == "false") continue;
            const Transform transform = physics_->get_transform(pair.second);
            const Vec3 half = size_half_extents(*instance);
            for (auto& entry : players_) {
                entry.second.controller.resolve_aabb(transform.position.x, transform.position.y,
                    transform.position.z, half.x, half.y, half.z);
            }
        }
        for (auto& entry : players_) {
            entry.second.controller.step(simulation_step_, entry.second.input, spawn_y_);
            // Resolve once more after movement so fast input cannot tunnel through
            // thin static AABBs at the authoritative tick rate.
            for (const auto& pair : bodies_) {
                auto* instance = find_instance(document_, pair.first);
                if (!instance || property_value(*instance, "can_collide") == "false" ||
                    property_value(*instance, "CanCollide") == "false") continue;
                const Transform transform = physics_->get_transform(pair.second);
                const Vec3 half = size_half_extents(*instance);
                entry.second.controller.resolve_aabb(transform.position.x, transform.position.y,
                    transform.position.z, half.x, half.y, half.z);
            }
        }
        if (server_scripts_ && server_scripts_->running() && !heartbeat_event_id_.empty()) {
            const ScriptResult heartbeat = server_scripts_->fire_event(heartbeat_event_id_, simulation_step_);
            if (!heartbeat.ok && !heartbeat.output.empty()) last_error_ = heartbeat.output;
        }
        simulation_accumulator_ -= simulation_step_;
        ++simulatedSteps;
        ++stats_.ticks;
        if (stats_.ticks % 3 == 0) broadcast_state();
    }

    for (const auto& pair : bodies_) {
        if (auto* instance = find_instance(document_, pair.first)) {
            const auto transform = physics_->get_transform(pair.second);
            instance->transform[12] = transform.position.x;
            instance->transform[13] = transform.position.y;
            instance->transform[14] = transform.position.z;
        }
    }

    const double duration = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tickStart).count();
    stats_.max_tick_time_ms = std::max(stats_.max_tick_time_ms, duration);
    if (simulatedSteps > 0) {
        const double sample = duration / static_cast<double>(simulatedSteps);
        stats_.average_tick_time_ms += (sample - stats_.average_tick_time_ms) /
            static_cast<double>(std::max<uint64_t>(1, stats_.ticks));
    }
}

void DedicatedServer::send_welcome(PeerID peer, int64_t accountUserId) {
    if (!network_) return;
    std::ostringstream out;
    out << "{\"type\":\"welcome\",\"protocol\":2,\"tick_rate\":"
        << config_.tick_rate << ",\"player_id\":" << peer << ",\"account_user_id\":"
        << accountUserId << ",\"server_authoritative\":true}";
    network_->send_on_channel(peer, out.str(), NetworkChannel::Control, true);
}

void DedicatedServer::process_message(PeerID peer, const std::string& message, NetworkChannel channel) {
    if (!network_) return;
    if (message.size() > 16u * 1024u) {
        ++stats_.rejected_messages;
        network_->send(peer, "{\"type\":\"error\",\"message\":\"message_too_large\"}");
        network_->kick(peer);
        const bool wasAuthenticated = authenticated_peers_.erase(peer) > 0;
        peer_rates_.erase(peer);
        players_.erase(peer);
        if (wasAuthenticated && stats_.players_connected > 0) --stats_.players_connected;
        return;
    }

    auto rate = peer_rates_.find(peer);
    if (rate != peer_rates_.end()) {
        const auto now = std::chrono::steady_clock::now();
        if (now - rate->second.window_started >= std::chrono::seconds(1)) {
            rate->second.window_started = now;
            rate->second.messages_in_window = 0;
        }
        ++rate->second.messages_in_window;
        if (rate->second.messages_in_window > config_.max_messages_per_second) {
            ++stats_.rate_limited_messages;
            ++stats_.rejected_messages;
            ++rate->second.violations;
            network_->send(peer, "{\"type\":\"error\",\"message\":\"rate_limited\"}");
            if (rate->second.violations >= 3) {
                network_->kick(peer);
                if (authenticated_peers_.erase(peer) > 0 && stats_.players_connected > 0) --stats_.players_connected;
                peer_rates_.erase(peer);
                players_.erase(peer);
            }
            return;
        }
    }

    if (!authenticated_peers_.count(peer)) {
        if (channel != NetworkChannel::Control) {
            ++stats_.rejected_messages;
            network_->kick(peer);
            peer_rates_.erase(peer);
            return;
        }
        if (authenticating_peers_.count(peer)) return;
        const std::string type = json_string_field(message, "type");
        const std::string token = json_string_field(message, "token");
        int64_t accountUserId = 0;
        bool credentialValid = false;
        // Check local + in-flight slots before consuming a one-use ticket. The
        // API separately reserves capacity across all dedicated-server clients.
        if (authenticated_peers_.size() + authenticating_peers_.size() >= static_cast<std::size_t>(config_.max_players)) {
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"rejected\",\"reason\":\"server_full\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            players_.erase(peer);
            return;
        }
        if (type == "authenticate" && platform_control_) {
            const std::string ticket = json_string_field(message, "ticket");
            PlatformControlClient* control = platform_control_.get();
            const int64_t expectedGameId = config_.platform_game_id;
            try {
                PendingTicketRedemption pending;
                pending.peer = peer;
                pending.result = std::async(std::launch::async, [control, ticket, expectedGameId] {
                    TicketRedemptionResult result;
                    result.valid = control->redeemJoinTicket(ticket, expectedGameId,
                                                              result.account_user_id, result.error);
                    return result;
                });
                authenticating_peers_.insert(peer);
                pending_ticket_redemptions_.push_back(std::move(pending));
            } catch (const std::exception& exception) {
                authenticating_peers_.erase(peer);
                ++stats_.authentication_failures;
                ++stats_.rejected_messages;
                network_->send(peer, "{\"type\":\"authentication_failed\"}");
                network_->kick(peer);
                peer_rates_.erase(peer);
                last_error_ = std::string("could not start join ticket validation: ") + exception.what();
            }
            return;
        } else if (type == "authenticate" && !config_.authentication_token.empty()) {
            credentialValid = constant_time_equal(token, config_.authentication_token);
        }
        if (!credentialValid) {
            ++stats_.authentication_failures;
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"authentication_failed\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            players_.erase(peer);
            return;
        }
        authenticated_peers_.insert(peer);
        ++stats_.players_connected;
        PlayerRuntime player;
        player.account_user_id = accountUserId;
        player.controller.respawn(spawn_x_, spawn_y_, spawn_z_);
        players_.emplace(peer, std::move(player));
        send_welcome(peer, accountUserId);
        return;
    }

    const std::string type = json_string_field(message, "type");
    if (type == "input") {
        if (channel != NetworkChannel::Input || players_.find(peer) == players_.end()) {
            ++stats_.rejected_messages;
            return;
        }
        auto& player = players_.at(peer);
        const uint32_t sequence = json_u32_field(message, "seq", 0);
        if ((player.has_input_sequence && sequence <= player.last_input_sequence) || sequence == 0) {
            ++stats_.rejected_messages;
            return;
        }
        player.last_input_sequence = sequence;
        player.has_input_sequence = true;
        player.input.move_x = std::clamp(json_number_field(message, "move_x", 0.0f), -1.0f, 1.0f);
        player.input.move_z = std::clamp(json_number_field(message, "move_z", 0.0f), -1.0f, 1.0f);
        player.input.camera_yaw = std::clamp(json_number_field(message, "camera_yaw", 0.0f), -1000.0f, 1000.0f);
        player.input.jump = json_bool_field(message, "jump", false);
        player.input.sprint = json_bool_field(message, "sprint", false);
    } else if (type == "chat") {
        if (channel != NetworkChannel::Chat) {
            ++stats_.rejected_messages;
            return;
        }
        std::string body = json_string_field(message, "body");
        if (body.size() > 512) {
            ++stats_.rejected_messages;
            network_->send_on_channel(peer, "{\"type\":\"chat_error\",\"reason\":\"message_too_long\"}", NetworkChannel::Chat, true);
            return;
        }
        for (char& ch : body) {
            if (ch == '\t') ch = ' ';
            else if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
        }
        const auto first = body.find_first_not_of(" \r\n\t");
        if (first == std::string::npos) return;
        const auto last = body.find_last_not_of(" \r\n\t");
        body = body.substr(first, last - first + 1);
        if (body.empty()) return;
        const std::string payload = "{\"type\":\"chat\",\"sender_id\":" +
            std::to_string(peer) + ",\"body\":\"" + json_escape(body) + "\"}";
        network_->broadcast_on_channel(payload, NetworkChannel::Chat, true);
    } else if (type == "respawn" || type == "reset_character") {
        if (channel != NetworkChannel::Control) { ++stats_.rejected_messages; return; }
        auto playerIt = players_.find(peer);
        if (playerIt == players_.end()) { ++stats_.rejected_messages; return; }
        playerIt->second.controller.respawn(spawn_x_, spawn_y_, spawn_z_);
        std::ostringstream respawned;
        respawned << "{\"type\":\"character_respawned\",\"health\":"
                  << playerIt->second.controller.health() << ",\"max_health\":"
                  << playerIt->second.controller.max_health() << "}";
        network_->send_on_channel(peer, respawned.str(), NetworkChannel::Control, true);
    } else if (type == "report_player") {
        if (channel != NetworkChannel::Control) { ++stats_.rejected_messages; return; }
        const uint64_t target = json_u32_field(message, "target_player_id", 0);
        std::string reason = json_string_field(message, "reason");
        if (target == 0 || target == peer || reason.empty() || reason.size() > 512 || players_.find(target) == players_.end()) {
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"report_result\",\"ok\":false,\"reason\":\"invalid_report\"}");
            return;
        }
        // Reports are acknowledged and retained in the dedicated server diagnostic log.
        for (char& ch : reason) if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
        const std::string reportLine = "Player report: reporter=" + std::to_string(peer) + ", target=" +
            std::to_string(target) + ", reason=" + reason;
        bool persisted = false;
        {
            std::ofstream reports("player_reports.log", std::ios::app);
            if (reports) {
                reports << reportLine << '\n';
                reports.flush();
                persisted = static_cast<bool>(reports);
            }
        }
        if (persisted) {
            network_->send_on_channel(peer, "{\"type\":\"report_result\",\"ok\":true}", NetworkChannel::Control, true);
        } else {
            ++stats_.rejected_messages;
            network_->send_on_channel(peer, "{\"type\":\"report_result\",\"ok\":false,\"reason\":\"report_storage_failed\"}", NetworkChannel::Control, true);
        }
    } else if (type == "ping") {
        network_->send_on_channel(peer, "{\"type\":\"pong\",\"tick\":" + std::to_string(stats_.ticks) + "}", NetworkChannel::Control, true);
    } else if (type == "snapshot") {
        std::ostringstream out;
        out << "{\"type\":\"snapshot\",\"place\":\"" << json_escape(document_.name)
            << "\",\"entities\":" << bodies_.size() << "}";
        network_->send(peer, out.str());
    } else if (type == "stats") {
        std::ostringstream out;
        out.precision(5);
        out << "{\"type\":\"stats\",\"ticks\":" << stats_.ticks
            << ",\"players\":" << stats_.players_connected
            << ",\"messages\":" << stats_.messages_received
            << ",\"rejected\":" << stats_.rejected_messages
            << ",\"average_tick_ms\":" << stats_.average_tick_time_ms
            << ",\"max_tick_ms\":" << stats_.max_tick_time_ms << "}";
        network_->send(peer, out.str());
    } else {
        ++stats_.rejected_messages;
        network_->send(peer, "{\"type\":\"error\",\"message\":\"unsupported_or_unvalidated_command\"}");
    }
}

void DedicatedServer::broadcast_state() {
    if (!network_ || authenticated_peers_.empty()) return;
    std::ostringstream out;
    out.precision(6);
    out << "{\"type\":\"state\",\"protocol\":2,\"tick\":" << stats_.ticks << ",\"entities\":[";
    bool first = true;
    for (const auto& pair : bodies_) {
        const auto* instance = find_instance(document_, pair.first);
        if (!instance) continue;
        if (!first) out << ',';
        first = false;
        out << "{\"id\":\"" << json_escape(instance->id) << "\",\"p\":["
            << instance->transform[12] << ',' << instance->transform[13] << ',' << instance->transform[14] << "]}";
    }
    out << "],\"players\":[";
    first = true;
    for (const auto& entry : players_) {
        const auto& motion = entry.second.controller.motion();
        if (!first) out << ',';
        first = false;
        out << "{\"id\":" << entry.first << ",\"account_user_id\":" << entry.second.account_user_id
            << ",\"p\":[" << motion.x << ',' << motion.y << ',' << motion.z
            << "],\"health\":" << entry.second.controller.health() << ",\"max_health\":" << entry.second.controller.max_health() << ",\"v\":["
            << motion.velocity_x << ',' << motion.velocity_y << ',' << motion.velocity_z
            << "],\"state\":" << static_cast<int>(motion.state) << "}";
    }
    out << "]}";
    const std::string payload = out.str();
    network_->broadcast_on_channel(payload, NetworkChannel::Snapshot, false);
}

void DedicatedServer::shutdown() {
    const bool wasRunning = running_;
    running_ = false;
    if (wasRunning && !config_.save_on_shutdown_path.empty()) {
        std::string error;
        if (!write_atpf(config_.save_on_shutdown_path, document_, error)) {
            stats_.persistence_succeeded = false;
            last_error_ = "server place persistence failed: " + error;
        }
    }
    stopPlatformHeartbeat();
    for (auto& pending : pending_ticket_redemptions_) {
        if (pending.result.valid()) pending.result.wait();
    }
    pending_ticket_redemptions_.clear();
    authenticating_peers_.clear();
    if (platform_control_) {
        std::string unregisterError;
        if (!platform_control_->unregisterServer(unregisterError) && !unregisterError.empty())
            last_error_ = "AltoriaPlay server unregister failed: " + unregisterError;
        platform_control_.reset();
    }
    heartbeat_event_id_.clear();
    stepped_event_id_.clear();
    if (network_) { network_->shutdown(); network_.reset(); }
    if (physics_) { physics_->shutdown(); physics_.reset(); }
    authenticated_peers_.clear();
    peer_rates_.clear();
    players_.clear();
    simulation_accumulator_ = 0.0f;
    bodies_.clear();
    stats_.physics_bodies = 0;
}

bool DedicatedServer::running() const { return running_; }
const char* DedicatedServer::network_backend() const { return network_ ? network_->backend_name() : "not running"; }

} // namespace altoria::server
