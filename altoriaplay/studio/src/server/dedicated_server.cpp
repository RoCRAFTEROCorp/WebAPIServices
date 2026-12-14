#include "server/dedicated_server.hpp"
#include "core/datamodel/datamodel.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <iterator>
#include <sstream>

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
    while (cursor < json.size()) {
        const char ch = json[cursor++];
        if (ch == '"') return result;
        // Protocol string fields are deliberately ASCII and do not accept escapes.
        if (ch == '\\' || static_cast<unsigned char>(ch) < 0x20) return {};
        result.push_back(ch);
    }
    return {};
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
    if (!is_loopback_bind(config.bind_address) && config.authentication_token.size() < 32) {
        error = "non-loopback binds require an authentication token of at least 32 characters";
        return false;
    }
    if (!config.authentication_token.empty() && config.authentication_token.size() < 32) {
        error = "authentication token must contain at least 32 characters";
        return false;
    }

    config_ = config;
    stats_ = {};
    authenticated_peers_.clear();
    peer_rates_.clear();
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
        body.type = (anchored != instance.properties.end() && anchored->second == "true") ? BodyType::Static : BodyType::Dynamic;
        body.use_gravity = body.type == BodyType::Dynamic;
        body.position = {instance.transform[12], instance.transform[13], instance.transform[14]};
        std::istringstream dims(instance.properties.count("size") ? instance.properties.at("size") : "4,1,2");
        char comma = ',';
        float sx = 4, sy = 1, sz = 2;
        if (dims >> sx >> comma >> sy >> comma >> sz)
            body.half_extents = {std::max(0.05f, std::fabs(sx) * 0.5f), std::max(0.05f, std::fabs(sy) * 0.5f), std::max(0.05f, std::fabs(sz) * 0.5f)};
        body.mass = std::max(0.01f, number_property(instance, "mass", 1.0f));
        body.restitution = std::clamp(number_property(instance, "restitution", 0.15f), 0.0f, 1.0f);
        body.friction = std::clamp(number_property(instance, "friction", 0.65f), 0.0f, 1.0f);
        const BodyID id = physics_->add_body(body);
        if (id != kInvalidBody) bodies_.emplace_back(instance.id, id);
    }
    network_ = create_network_server();
    if (!network_ || !network_->listen(config_.port, config_.bind_address)) {
        error = "could not bind TCP/ENet listen socket on " + config_.bind_address + ":" + std::to_string(config_.port);
        shutdown();
        return false;
    }
    stats_.physics_bodies = bodies_.size();
    running_ = true;
    error.clear();
    last_error_.clear();
    return true;
}

void DedicatedServer::tick(float elapsed_seconds) {
    if (!running_ || !physics_ || !network_) return;
    const auto tickStart = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::isfinite(elapsed_seconds) ? elapsed_seconds : 0.0f, 0.0f, 0.25f);
    physics_->step(dt);
    for (const auto& pair : bodies_) {
        if (auto* instance = find_instance(document_, pair.first)) {
            const auto transform = physics_->get_transform(pair.second);
            instance->transform[12] = transform.position.x;
            instance->transform[13] = transform.position.y;
            instance->transform[14] = transform.position.z;
        }
    }

    std::vector<NetworkEvent> events;
    network_->poll(events);
    for (const auto& event : events) {
        if (event.type == NetworkEventType::Connected) {
            peer_rates_[event.peer] = PeerRate{std::chrono::steady_clock::now(), 0, 0};
            if (config_.authentication_token.empty()) {
                if (authenticated_peers_.size() >= static_cast<std::size_t>(config_.max_players)) {
                    ++stats_.rejected_messages;
                    network_->send(event.peer, "{\"type\":\"rejected\",\"reason\":\"server_full\"}");
                    network_->kick(event.peer);
                } else {
                    authenticated_peers_.insert(event.peer);
                    ++stats_.players_connected;
                    send_welcome(event.peer);
                }
            } else {
                network_->send(event.peer, "{\"type\":\"hello\",\"protocol\":1,\"auth_required\":true}");
            }
        } else if (event.type == NetworkEventType::Disconnected) {
            if (authenticated_peers_.erase(event.peer) > 0 && stats_.players_connected > 0) --stats_.players_connected;
            peer_rates_.erase(event.peer);
        } else if (event.type == NetworkEventType::Message) {
            ++stats_.messages_received;
            process_message(event.peer, event.data);
        }
    }
    ++stats_.ticks;
    if (stats_.ticks % 3 == 0) broadcast_state();
    const double duration = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tickStart).count();
    stats_.max_tick_time_ms = std::max(stats_.max_tick_time_ms, duration);
    stats_.average_tick_time_ms += (duration - stats_.average_tick_time_ms) / static_cast<double>(stats_.ticks);
}

void DedicatedServer::send_welcome(PeerID peer) {
    if (!network_) return;
    network_->send(peer, "{\"type\":\"welcome\",\"protocol\":1,\"tick_rate\":" + std::to_string(config_.tick_rate) + "}");
}

void DedicatedServer::process_message(PeerID peer, const std::string& message) {
    if (!network_) return;
    if (message.size() > 16u * 1024u) {
        ++stats_.rejected_messages;
        network_->send(peer, "{\"type\":\"error\",\"message\":\"message_too_large\"}");
        network_->kick(peer);
        const bool wasAuthenticated = authenticated_peers_.erase(peer) > 0;
        peer_rates_.erase(peer);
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
            }
            return;
        }
    }

    if (!authenticated_peers_.count(peer)) {
        const std::string type = json_string_field(message, "type");
        const std::string token = json_string_field(message, "token");
        if (type != "authenticate" || !constant_time_equal(token, config_.authentication_token)) {
            ++stats_.authentication_failures;
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"authentication_failed\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            return;
        }
        if (authenticated_peers_.size() >= static_cast<std::size_t>(config_.max_players)) {
            ++stats_.rejected_messages;
            network_->send(peer, "{\"type\":\"rejected\",\"reason\":\"server_full\"}");
            network_->kick(peer);
            peer_rates_.erase(peer);
            return;
        }
        authenticated_peers_.insert(peer);
        ++stats_.players_connected;
        send_welcome(peer);
        return;
    }

    const std::string type = json_string_field(message, "type");
    if (type == "ping") {
        network_->send(peer, "{\"type\":\"pong\",\"tick\":" + std::to_string(stats_.ticks) + "}");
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
    out << "{\"type\":\"state\",\"tick\":" << stats_.ticks << ",\"entities\":[";
    bool first = true;
    for (const auto& pair : bodies_) {
        const auto* instance = find_instance(document_, pair.first);
        if (!instance) continue;
        if (!first) out << ',';
        first = false;
        out << "{\"id\":\"" << json_escape(instance->id) << "\",\"p\":["
            << instance->transform[12] << ',' << instance->transform[13] << ',' << instance->transform[14] << "]}";
    }
    out << "]}";
    const std::string payload = out.str();
    for (const PeerID peer : authenticated_peers_) network_->send(peer, payload);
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
    if (network_) { network_->shutdown(); network_.reset(); }
    if (physics_) { physics_->shutdown(); physics_.reset(); }
    authenticated_peers_.clear();
    peer_rates_.clear();
    bodies_.clear();
    stats_.physics_bodies = 0;
}

bool DedicatedServer::running() const { return running_; }
const char* DedicatedServer::network_backend() const { return network_ ? network_->backend_name() : "not running"; }

} // namespace altoria::server
