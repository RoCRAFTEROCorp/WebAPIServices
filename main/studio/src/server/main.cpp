#include "server/dedicated_server.hpp"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace { volatile std::sig_atomic_t g_running=1; void stop_server(int){g_running=0;} }

int main(int argc, char** argv) {
    std::string place;
    std::string bindAddress = "127.0.0.1";
    std::string token;
    std::string saveOnExit;
    std::string apiBase = [] { const char* value = std::getenv("ALTORIA_API_URL"); return value ? std::string(value) : std::string{}; }();
    std::string serviceKey = [] { const char* value = std::getenv("ALTORIAPLAY_GAME_SERVER_KEY"); return value ? std::string(value) : std::string{}; }();
    std::string advertiseHost;
    int64_t gameId = 0;
    int64_t gameVersion = 0;
    int maxPlayers = 32;
    int port = 27015;
    float tickRate = 60.0f;
    bool validateOnly = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--place" && i + 1 < argc) place = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (arg == "--bind" && i + 1 < argc) bindAddress = argv[++i];
        else if (arg == "--token" && i + 1 < argc) token = argv[++i];
        else if (arg == "--save-on-exit" && i + 1 < argc) saveOnExit = argv[++i];
        else if (arg == "--api-url" && i + 1 < argc) apiBase = argv[++i];
        else if (arg == "--advertise" && i + 1 < argc) advertiseHost = argv[++i];
        else if (arg == "--game-id" && i + 1 < argc) gameId = std::strtoll(argv[++i], nullptr, 10);
        else if (arg == "--game-version" && i + 1 < argc) gameVersion = std::strtoll(argv[++i], nullptr, 10);
        else if (arg == "--max-players" && i + 1 < argc) maxPlayers = std::atoi(argv[++i]);
        else if (arg == "--tick-rate" && i + 1 < argc) tickRate = std::strtof(argv[++i], nullptr);
        else if (arg == "--validate") validateOnly = true;
        else if (arg == "--help") {
            std::cout << "AltoriaPlay dedicated place server\n"
                      << "  --place FILE.atpf [--validate]\n"
                      << "  --bind 127.0.0.1 --port 27015 --tick-rate 60\n"
                      << "  --token SECRET (legacy auth; use matchmaking for published games)\n"
                      << "  --api-url https://api.altoriaplay.example --game-id 123 --game-version 4 --advertise game.example (port is set by --port)\n"
                      << "  --game-version must equal the latest version number returned by --publish\n"
                      << "  ALTORIAPLAY_GAME_SERVER_KEY must be set in the process environment (32+ chars)\n"
                      << "  --max-players 32 --save-on-exit FILE.atpf\n";
            return 0;
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            return 2;
        }
    }
    if (place.empty()) { std::cerr << "--place FILE.atpf is required\n"; return 2; }
    altoria::server::DedicatedServer server;
    std::string error;
    if (!server.load_place(place, error)) { std::cerr << "Place load failed: " << error << "\n"; return 1; }
    if (validateOnly) {
        std::cout << "Valid place: " << server.document().name << " (" << server.document().instances.size() << " instances)\n";
        return 0;
    }
    if (port < 1 || port > 65535) { std::cerr << "Port must be between 1 and 65535\n"; return 2; }
    altoria::server::DedicatedServerConfig config;
    config.port = static_cast<uint16_t>(port);
    config.bind_address = bindAddress;
    config.authentication_token = token;
    config.save_on_shutdown_path = saveOnExit;
    config.api_base_url = apiBase;
    config.platform_server_key = serviceKey;
    config.advertise_host = advertiseHost;
    config.platform_game_id = gameId;
    config.platform_game_version = gameVersion;
    config.max_players = maxPlayers;
    config.tick_rate = tickRate;
    if (!server.start(config, error)) { std::cerr << "Server start failed: " << error << "\n"; return 1; }
    std::signal(SIGINT, stop_server);
    std::signal(SIGTERM, stop_server);
    std::cout << "AltoriaPlay server for '" << server.document().name << "' listening on "
              << bindAddress << ':' << port << " using " << server.network_backend() << ".\n";
    if (gameId > 0) std::cout << "Registered with AltoriaPlay matchmaking for game #" << gameId
        << " version " << gameVersion << ". Player access uses single-use join tickets.\n";
    else if (token.empty()) std::cout << "Development mode: no token configured; loopback-only binding is enforced.\n";
    const auto frame = std::chrono::duration<double>(1.0 / static_cast<double>(tickRate));
    auto previous = std::chrono::steady_clock::now();
    while (g_running) {
        const auto now = std::chrono::steady_clock::now();
        const float dt = std::chrono::duration<float>(now - previous).count();
        previous = now;
        server.tick(dt);
        std::this_thread::sleep_for(frame);
    }
    server.shutdown();
    std::cout << "Server stopped. Ticks: " << server.stats().ticks
              << ", rejected messages: " << server.stats().rejected_messages
              << ", max tick ms: " << server.stats().max_tick_time_ms << "\n";
    if (!server.last_error().empty()) std::cerr << server.last_error() << "\n";
    return server.stats().persistence_succeeded ? 0 : 1;
}
