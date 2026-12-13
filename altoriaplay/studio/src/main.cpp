#include "physics/physics.hpp"
#include "network/network.hpp"
#include "publish/publisher.hpp"
#include <chrono>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <cstdint>
#include <cerrno>

// ... existing includes ...

namespace {

void run_physics_demo() {
    using namespace altoria;
    auto world = create_physics_world();
    PhysicsConfig pc;
    if (!world->init(pc)) {
        std::fprintf(stderr, "physics init failed\n");
        return;
    }
    std::printf("Physics backend: %s\n", world->backend_name());

    // Ground
    RigidBodyDesc ground;
    ground.type         = BodyType::Static;
    ground.shape        = ShapeType::Box;
    ground.position     = {0, -0.5f, 0};
    ground.half_extents = {50, 0.5f, 50};
    world->add_body(ground);

    // Ball at (0, 10, 0)
    RigidBodyDesc ball;
    ball.shape    = ShapeType::Sphere;
    ball.position = {0, 10, 0};
    ball.radius   = 0.5f;
    ball.mass     = 1.0f;
    const BodyID ball_id = world->add_body(ball);

    // Box at (2, 8, 0)
    RigidBodyDesc box;
    box.shape        = ShapeType::Box;
    box.position     = {2, 8, 0};
    box.half_extents = {0.5f, 0.5f, 0.5f};
    box.mass         = 2.0f;
    const BodyID box_id = world->add_body(box);

    for (int i = 0; i < 600; ++i) world->step(1.0f / 60.0f);

    auto bt = world->get_transform(ball_id);
    auto xt = world->get_transform(box_id);
    std::printf("After 10s:\n  ball y = %.3f (expected ~0.5)\n  box  y = %.3f\n",
                bt.position.y, xt.position.y);

    world->shutdown();
}

void run_network_server(uint16_t port) {
    using namespace altoria;
    auto server = create_network_server();
    std::printf("Network backend: %s\n", server->backend_name());
    if (!server->listen(port)) {
        std::fprintf(stderr, "listen on %u failed\n", unsigned(port));
        return;
    }
    std::printf("Listening on :%u — Ctrl+C to stop\n", unsigned(port));

    for (;;) {
        std::vector<NetworkEvent> events;
        server->poll(events);
        for (const auto& ev : events) {
            switch (ev.type) {
                case NetworkEventType::Connected:
                    std::printf("[+] peer %u connected\n", ev.peer);
                    break;
                case NetworkEventType::Disconnected:
                    std::printf("[-] peer %u disconnected\n", ev.peer);
                    break;
                case NetworkEventType::Message:
                    std::printf("[msg] peer %u: %s\n", ev.peer, ev.data.c_str());
                    server->broadcast(ev.data, ev.peer);   // echo to others
                    break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
}

void run_network_client(const std::string& host, uint16_t port) {
    using namespace altoria;
    auto client = create_network_client();
    std::printf("Network backend: %s\n", client->backend_name());
    if (!client->connect(host, port)) {
        std::fprintf(stderr, "connect failed\n");
        return;
    }
    client->send("hello from Altoria Studio");
    for (int i = 0; i < 60; ++i) {
        std::vector<NetworkEvent> events;
        client->poll(events);
        for (const auto& ev : events) {
            if (ev.type == NetworkEventType::Message)
                std::printf("[msg] %s\n", ev.data.c_str());
            else if (ev.type == NetworkEventType::Disconnected) {
                std::printf("[-] disconnected\n");
                client->shutdown();
                return;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    client->shutdown();
}


int run_publish(const std::string& api_base, const std::string& game_id_text,
                const std::string& file_path, bool status_only) {
    char* end = nullptr;
    errno = 0;
    const long long game_id = std::strtoll(game_id_text.c_str(), &end, 10);
    if (errno != 0 || end == game_id_text.c_str() || *end != '\0' || game_id <= 0) {
        std::fprintf(stderr, "invalid game id\n");
        return 2;
    }
    const char* token = std::getenv("ALTORIA_TOKEN");
    if (!token || !*token) {
        std::fprintf(stderr, "set ALTORIA_TOKEN to a valid AltoriaPlay access token\n");
        return 2;
    }
    altoria::PublishConfig cfg;
    cfg.api_base = api_base;
    cfg.game_id = static_cast<int64_t>(game_id);
    cfg.token = token;
    const auto result = status_only
        ? altoria::get_game_publish_status(cfg)
        : altoria::publish_game_from_file(cfg, file_path);
    if (!result.body.empty()) std::printf("%s\n", result.body.c_str());
    if (!result.ok) {
        std::fprintf(stderr, "AltoriaPlay API returned HTTP %d\n", result.http_status);
        return 1;
    }
    std::printf("%s\n", status_only ? "Publish status retrieved." : "Game published successfully.");
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--publish") {
        if (argc != 5) {
            std::fprintf(stderr, "usage: altoria-studio --publish <api-base> <game-id> <file.atpf>\n");
            return 2;
        }
        return run_publish(argv[2], argv[3], argv[4], false);
    }
    if (argc > 1 && std::string(argv[1]) == "--publish-status") {
        if (argc != 4) {
            std::fprintf(stderr, "usage: altoria-studio --publish-status <api-base> <game-id>\n");
            return 2;
        }
        return run_publish(argv[2], argv[3], "", true);
    }
    if (argc > 1 && std::string(argv[1]) == "--server") {
        const auto port = argc > 2 ? static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 10)) : 27015;
        run_network_server(port);
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--client") {
        const std::string host = argc > 2 ? argv[2] : "127.0.0.1";
        const auto port = argc > 3 ? static_cast<uint16_t>(std::strtoul(argv[3], nullptr, 10)) : 27015;
        run_network_client(host, port);
        return 0;
    }
    run_physics_demo();
    return 0;
}
