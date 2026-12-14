#include "physics/physics.hpp"
#include "network/network.hpp"
#include "network/asset_client.hpp"
#include "network/auth.hpp"
#include "publish/publisher.hpp"
#include "config/settings.hpp"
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
    std::string stored = altoria::load_studio_token(); const char* envtoken = std::getenv("ALTORIA_TOKEN"); std::string tokenValue = (envtoken && *envtoken) ? envtoken : stored; const char* token = tokenValue.c_str();
    if (!*token) {
        std::fprintf(stderr, "set ALTORIA_TOKEN to a valid AltoriaPlay access token\n");
        return 2;
    }
    auto session=altoria::studio_me(api_base,token); if(!session.ok){std::string e; altoria::clear_studio_token(e); std::fprintf(stderr,"Studio session is invalid or expired (HTTP %d). Please sign in again\\n",session.http_status); return 2;}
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

int run_asset_command(int argc,char**argv,const std::string& command){
    std::string stored=altoria::load_studio_token(); const char* envtoken=std::getenv("ALTORIA_TOKEN"); std::string tokenValue=(envtoken&&*envtoken)?envtoken:stored; const char* token=tokenValue.c_str();
    if(!*token){std::fprintf(stderr,"set ALTORIA_TOKEN to a valid AltoriaPlay access token\n");return 2;}
    auto session=altoria::studio_me(argv[2],token); if(!session.ok){std::string e; altoria::clear_studio_token(e); std::fprintf(stderr,"Studio session is invalid or expired (HTTP %d). Please sign in again.\\n",session.http_status); return 2;}
    altoria::AssetAPIResult result;
    if(command=="--catalog-publish"){
        if(argc!=4){std::fprintf(stderr,"usage: altoria-studio --catalog-publish <api-base> <item-id>\\n");return 2;}
        char*end=nullptr;long long id=std::strtoll(argv[3],&end,10);if(!end||*end||id<=0)return 2;result=altoria::publish_catalog_item(argv[2],token,id);
    }else if(command=="--catalog-upload"){
        if(argc!=8){std::fprintf(stderr,"usage: altoria-studio --catalog-upload <api-base> <name> <description> <price-bricks> <asset-type> <file>\\n");return 2;}
        char*end=nullptr;long long price=std::strtoll(argv[5],&end,10);if(!end||*end||price<0)return 2;result=altoria::upload_catalog_asset(argv[2],token,argv[3],argv[4],price,argv[6],argv[7]);
    }else if(command=="--game-assets-set"){
        if(argc!=5){std::fprintf(stderr,"usage: altoria-studio --game-assets-set <api-base> <game-id> <asset-id,asset-id,...>\\n");return 2;}
        char*end=nullptr;long long gid=std::strtoll(argv[3],&end,10);if(!end||*end||gid<=0)return 2;result=altoria::set_game_assets(argv[2],token,gid,argv[4]);
    }else if(command=="--catalog-list"){
        if(argc!=3){std::fprintf(stderr,"usage: altoria-studio --catalog-list <api-base>\\n");return 2;}
        result=altoria::list_catalog(argv[2],token);
    }else if(command=="--catalog-download"){
        if(argc!=5){std::fprintf(stderr,"usage: altoria-studio --catalog-download <api-base> <item-id> <output-file>\\n");return 2;}
        char*end=nullptr;long long id=std::strtoll(argv[3],&end,10);if(!end||*end||id<=0)return 2;result=altoria::download_catalog_asset(argv[2],token,id,argv[4]);
    }else if(command=="--game-asset-download"){
        if(argc!=6){std::fprintf(stderr,"usage: altoria-studio --game-asset-download <api-base> <game-id> <asset-id> <output-file>\\n");return 2;}
        char*e1=nullptr;char*e2=nullptr;long long gid=std::strtoll(argv[3],&e1,10),aid=std::strtoll(argv[4],&e2,10);if(!e1||*e1||!e2||*e2||gid<=0||aid<=0)return 2;result=altoria::download_game_asset(argv[2],token,gid,aid,argv[5]);
    }else if(command=="--assets-list"){
        if(argc!=3){std::fprintf(stderr,"usage: altoria-studio --assets-list <api-base>\n");return 2;}
        result=altoria::list_assets(argv[2],token);
    }else if(command=="--asset-download"){
        if(argc!=5){std::fprintf(stderr,"usage: altoria-studio --asset-download <api-base> <asset-id> <output-file>\n");return 2;}
        char*end=nullptr;long long id=std::strtoll(argv[3],&end,10);if(!end||*end||id<=0){std::fprintf(stderr,"invalid asset id\n");return 2;}
        result=altoria::download_asset(argv[2],token,id,argv[4]);
    }else if(command=="--asset-upload"){
        if(argc!=8){std::fprintf(stderr,"usage: altoria-studio --asset-upload <api-base> <name> <asset-type> <format> <file> <public|private>\n");return 2;}
        result=altoria::upload_asset(argv[2],token,argv[3],argv[4],argv[5],argv[6],argv[7]);
    }
    if(!result.body.empty())std::printf("%s\n",result.body.c_str());
    if(!result.ok){std::fprintf(stderr,"AltoriaPlay asset API returned HTTP %d\n",result.http_status);return 1;}
    return 0;
}


int run_auth_command(int argc,char**argv,const std::string&cmd){
 if(cmd=="--login"||cmd=="--signup"){
  int need=cmd=="--login"?5:6;if(argc!=need){std::fprintf(stderr,cmd=="--login"?"usage: --login [api-base] <username/email> <password>\n":"usage: --signup [api-base] <username> <email> <password>\n");return 2;}
  std::string error;if(!altoria::secure_api_base(argv[2],error)){std::fprintf(stderr,"%s\n",error.c_str());return 2;}
  auto r=cmd=="--login"?altoria::studio_login(argv[2],argv[3],argv[4]):altoria::studio_register(argv[2],argv[3],argv[4],argv[5]);
  if(!r.ok){std::fprintf(stderr,"Authentication failed (HTTP %d): %s\n",r.http_status,r.body.c_str());return 1;}
  if(r.token.empty()){std::fprintf(stderr,"Server response did not contain a session token; inspect auth API response contract.\n");return 1;}
  if(!altoria::save_studio_token(r.token,error)){std::fprintf(stderr,"%s\n",error.c_str());return 1;}
  // The Studio authentication flow immediately transitions the authenticated
  // account from online (set by the auth API) to in_studio.
  auto presence=altoria::studio_set_presence(argv[2],r.token,2);
  if(!presence.ok){std::fprintf(stderr,"Signed in, but Studio presence could not be updated (HTTP %d): %s\n",presence.http_status,presence.body.c_str());return 1;}
  std::puts("Signed in to AltoriaPlay Studio; presence is now in_studio.");return 0;
 }
 if(cmd=="--whoami"||cmd=="--logout"){
  if(argc!=3){std::fprintf(stderr,"usage: %s [api-base]\n",cmd.c_str());return 2;}
  std::string token=altoria::load_studio_token();if(token.empty()){std::puts("No saved Studio session.");return 1;}
  auto r=cmd=="--whoami"?altoria::studio_me(argv[2],token):altoria::studio_logout(argv[2],token);
  if(!r.ok){std::fprintf(stderr,"Session request failed (HTTP %d): %s\n",r.http_status,r.body.c_str());}
  std::string e;altoria::clear_studio_token(e);
  if(cmd=="--logout"&&r.ok){std::puts("Logged out and local session cleared.");return 0;}
  if(cmd=="--whoami"&&r.ok){std::puts(r.body.c_str());return 0;}return 1;
 }
 return 2;
}

} // namespace

int main(int argc, char** argv) {
    // Normalize API commands so the API base can be omitted and read from
    // BaseSettings.xml. Explicit URL arguments remain supported.
    std::vector<std::string> arguments;
    arguments.reserve(static_cast<size_t>(argc) + 1);
    for (int i = 0; i < argc; ++i) arguments.emplace_back(argv[i] ? argv[i] : "");
    if (arguments.size() > 1) {
        const std::string command = arguments[1];
        const bool api_command =
            command == "--login" || command == "--signup" ||
            command == "--whoami" || command == "--logout" ||
            command == "--catalog-publish" || command == "--catalog-upload" ||
            command == "--game-assets-set" || command == "--catalog-list" ||
            command == "--catalog-download" || command == "--game-asset-download" ||
            command == "--assets-list" || command == "--asset-download" ||
            command == "--asset-upload" || command == "--publish" ||
            command == "--publish-status";
        if (api_command) {
            const bool has_explicit_url = arguments.size() > 2 &&
                (arguments[2].rfind("https://", 0) == 0 ||
                 arguments[2].rfind("http://", 0) == 0);
            if (!has_explicit_url) {
                arguments.insert(arguments.begin() + 2, altoria::load_api_base_url(argv[0]));
            }
        }
    }
    std::vector<char*> normalized_argv;
    normalized_argv.reserve(arguments.size());
    for (auto& argument : arguments) normalized_argv.push_back(argument.data());
    argv = normalized_argv.data();
    argc = static_cast<int>(normalized_argv.size());

    if (argc > 1 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h")) {
        std::puts("AltoriaPlay Studio CLI\n\n"
                  "  --physics-demo                         Run the built-in physics diagnostic\n"
                  "  --server [port]                        Start the network test server\n"
                  "  --client [host] [port]                 Run the network test client\n"
                  "  --login [api-base] <user> <password>   Sign in and store a session\n"
                  "  --signup [api-base] <user> <email> <password>\n"
                  "  --whoami [api-base]                    Inspect the saved session\n"
                  "  --logout [api-base]                    Clear the saved session\n"
                  "  --publish [api-base] <game-id> <file.atpf>\n"
                  "  --publish-status [api-base] <game-id>\n"
                  "The graphical editor is the Qt 6 altoria-studio target.");
        return 0;
    }
    if(argc>1){std::string c=argv[1];if(c=="--login"||c=="--signup"||c=="--whoami"||c=="--logout")return run_auth_command(argc,argv,c);}
    if (argc > 1 && (std::string(argv[1]) == "--catalog-publish" || std::string(argv[1]) == "--catalog-upload" || std::string(argv[1]) == "--game-assets-set" || std::string(argv[1]) == "--catalog-list" || std::string(argv[1]) == "--catalog-download" || std::string(argv[1]) == "--game-asset-download" || std::string(argv[1]) == "--assets-list" || std::string(argv[1]) == "--asset-download" || std::string(argv[1]) == "--asset-upload")) return run_asset_command(argc, argv, argv[1]);
    if (argc > 1 && std::string(argv[1]) == "--publish") {
        if (argc != 5) {
            std::fprintf(stderr, "usage: altoria-studio --publish [api-base] <game-id> <file.atpf>\n");
            return 2;
        }
        return run_publish(argv[2], argv[3], argv[4], false);
    }
    if (argc > 1 && std::string(argv[1]) == "--publish-status") {
        if (argc != 4) {
            std::fprintf(stderr, "usage: altoria-studio --publish-status [api-base] <game-id>\n");
            return 2;
        }
        return run_publish(argv[2], argv[3], "", true);
    }
    if (argc > 1 && std::string(argv[1]) == "--physics-demo") {
        run_physics_demo();
        return 0;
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
    std::puts("AltoriaPlay Studio command-line tools\n\n"
              "Use the Qt 6 desktop executable (altoria-studio.exe) for the editor.\n"
              "Available diagnostic command: --physics-demo\n"
              "Use --help for the full automation command list.");
    return 0;
}
