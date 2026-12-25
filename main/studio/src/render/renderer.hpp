#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace altoria {

struct RendererConfig {
    uint32_t width  = 1600;
    uint32_t height = 900;
    std::string title = "Altoria Studio";
    bool vsync = true;
};

class Renderer {
public:
    virtual ~Renderer() = default;
    virtual bool init(const RendererConfig& cfg) = 0;
    virtual void begin_frame() = 0;
    virtual void end_frame()   = 0;
    virtual void resize(uint32_t w, uint32_t h) = 0;
    virtual void shutdown()    = 0;
    virtual const char* backend_name() const = 0;
};

std::unique_ptr<Renderer> create_renderer();
std::unique_ptr<Renderer> create_vulkan_renderer();
std::unique_ptr<Renderer> create_opengl_renderer();

} // namespace altoria
