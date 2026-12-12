#include "render/renderer.hpp"
#ifdef ALTORIA_HAS_VULKAN
#include <vulkan/vulkan.h>
#include <cstdio>
#include <vector>

namespace altoria {
class VulkanRenderer final : public Renderer {
public:
    bool init(const RendererConfig& cfg) override {
        cfg_ = cfg;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Altoria Studio";
        app.apiVersion = VK_API_VERSION_1_3;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        if (vkCreateInstance(&ici, nullptr, &instance_) != VK_SUCCESS) return false;
        uint32_t n = 0;
        vkEnumeratePhysicalDevices(instance_, &n, nullptr);
        if (!n) return false;
        std::vector<VkPhysicalDevice> devs(n);
        vkEnumeratePhysicalDevices(instance_, &n, devs.data());
        physical_ = devs[0];
        for (auto d : devs) {
            VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(d, &p);
            if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { physical_ = d; break; }
        }
        return true;
    }
    void begin_frame() override {}
    void end_frame() override {}
    void resize(uint32_t w, uint32_t h) override { cfg_.width = w; cfg_.height = h; }
    void shutdown() override { if (instance_) vkDestroyInstance(instance_, nullptr); }
    const char* backend_name() const override { return "Vulkan"; }
private:
    RendererConfig cfg_{};
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
};
std::unique_ptr<Renderer> create_vulkan_renderer() {
    auto r = std::make_unique<VulkanRenderer>();
    RendererConfig probe;
    if (!r->init(probe)) return nullptr;
    r->shutdown();
    return std::make_unique<VulkanRenderer>();
}
} // namespace altoria
#else
namespace altoria { std::unique_ptr<Renderer> create_vulkan_renderer() { return nullptr; } }
#endif
