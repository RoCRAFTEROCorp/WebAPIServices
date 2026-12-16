#include "render/renderer.hpp"
#ifdef ALTORIA_HAS_OPENGL
#include <cstdio>
#if __has_include(<GLFW/glfw3.h>)
#  define HAS_GLFW 1
#  include <GLFW/glfw3.h>
#endif

namespace altoria {
class OpenGLRenderer final : public Renderer {
public:
    bool init(const RendererConfig& cfg) override {
        cfg_ = cfg;
#ifdef HAS_GLFW
        if (!glfwInit()) return false;
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        win_ = glfwCreateWindow(cfg.width, cfg.height, cfg.title.c_str(), nullptr, nullptr);
        if (!win_) { glfwTerminate(); return false; }
        glfwMakeContextCurrent(win_);
        if (cfg.vsync) glfwSwapInterval(1);
#else
        (void)cfg;
        return false;
#endif
        return true;
    }
    void begin_frame() override {}
    void end_frame() override {
#ifdef HAS_GLFW
        glfwSwapBuffers(win_); glfwPollEvents();
#endif
    }
    void resize(uint32_t w, uint32_t h) override { cfg_.width = w; cfg_.height = h; }
    void shutdown() override {
#ifdef HAS_GLFW
        if (win_) { glfwDestroyWindow(win_); win_ = nullptr; }
        glfwTerminate();
#endif
    }
    const char* backend_name() const override { return "OpenGL"; }
private:
    RendererConfig cfg_{};
#ifdef HAS_GLFW
    GLFWwindow* win_ = nullptr;
#endif
};
std::unique_ptr<Renderer> create_opengl_renderer() {
    auto r = std::make_unique<OpenGLRenderer>();
    RendererConfig probe;
    if (!r->init(probe)) return nullptr;
    return r;
}
} // namespace altoria
#else
namespace altoria { std::unique_ptr<Renderer> create_opengl_renderer() { return nullptr; } }
#endif
