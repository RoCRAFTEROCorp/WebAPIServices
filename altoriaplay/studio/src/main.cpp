#include "render/renderer.hpp"
#include "formats/atpf.hpp"
#include "publish/publisher.hpp"
#include "tools/editor.hpp"
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace altoria;

static void usage() {
    std::printf(
        "Altoria Studio\n"
        "  --open <file.atpf|.atpm>        Open a place/model file\n"
        "  --new <name>                    Create a new place\n"
        "  --save <file.atpf>              Save current place\n"
        "  --publish <game_id> <token>     Publish to AltoriaPlay\n"
        "  --api <url>                     Override API base URL\n"
        "  --backend vulkan|opengl|auto    Renderer backend (default auto)\n"
        "  --headless                      Run without a renderer (CI/publishing)\n");
}

int main(int argc, char** argv) {
    RendererConfig cfg{};
    ATDocument doc;
    Editor editor;
    std::string backend = "auto";
    bool headless = false;
    PublishConfig pc{};

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--headless") headless = true;
        else if (a == "--backend" && i+1 < argc) backend = argv[++i];
        else if (a == "--api" && i+1 < argc)     pc.api_base = argv[++i];
        else if (a == "--open" && i+1 < argc) {
            std::string err, path = argv[++i];
            bool is_atpf = path.size() > 5 && path.substr(path.size()-5) == ".atpf";
            bool okk = is_atpf ? read_atpf(path, doc, err) : read_atpm(path, doc, err);
            if (!okk) { std::fprintf(stderr, "open failed: %s\n", err.c_str()); return 1; }
            std::printf("Opened %s\n", path.c_str());
        }
        else if (a == "--new" && i+1 < argc) { doc.name = argv[++i]; }
        else if (a == "--save" && i+1 < argc) {
            std::string err, path = argv[++i];
            bool okk = (path.size() > 5 && path.substr(path.size()-5) == ".atpf")
                        ? write_atpf(path, doc, err) : write_atpm(path, doc, err);
            if (!okk) { std::fprintf(stderr, "save failed: %s\n", err.c_str()); return 1; }
            std::printf("Saved %s\n", path.c_str());
        }
        else if (a == "--publish" && i+2 < argc) {
            pc.game_id = std::atoll(argv[++i]);
            pc.token   = argv[++i];
            auto r = publish_game(pc, doc);
            std::printf("Publish status %d: %s\n", r.http_status, r.body.c_str());
            if (!r.ok) return 2;
        }
        else if (a == "--help" || a == "-h") { usage(); return 0; }
    }

    if (headless) { std::printf("Headless mode complete.\n"); return 0; }

    std::unique_ptr<Renderer> r;
    if      (backend == "vulkan") r = create_vulkan_renderer();
    else if (backend == "opengl") r = create_opengl_renderer();
    else {
        r = create_vulkan_renderer();
        if (!r) r = create_opengl_renderer();
    }
    if (!r) { std::fprintf(stderr, "No renderer available.\n"); return 3; }

    std::printf("Using %s backend.\n", r->backend_name());
    if (!r->init(cfg)) { std::fprintf(stderr, "Renderer init failed.\n"); return 3; }

    editor.add_part(doc, 0, 0, 0);
    for (int frame = 0; frame < 3; ++frame) {
        r->begin_frame();
        r->end_frame();
    }
    r->shutdown();
    return 0;
}
