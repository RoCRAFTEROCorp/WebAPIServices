#include "render/renderer.hpp"

namespace altoria {
std::unique_ptr<Renderer> create_renderer() {
#ifdef ALTORIA_HAS_OPENGL
    if (auto renderer = create_opengl_renderer()) return renderer;
#endif
#ifdef ALTORIA_HAS_VULKAN
    if (auto renderer = create_vulkan_renderer()) return renderer;
#endif
    return nullptr;
}
} // namespace altoria
