#include "render/renderer.hpp"
#ifdef ALTORIA_HAS_VULKAN
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace altoria {
namespace {
uint32_t find_memory_type(VkPhysicalDevice physical, uint32_t typeBits,
                          VkMemoryPropertyFlags required) {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0 &&
            (properties.memoryTypes[i].propertyFlags & required) == required) return i;
    }
    return std::numeric_limits<uint32_t>::max();
}
}

// This is an off-screen Vulkan renderer: it owns a real graphics device,
// command queue and color render target. Desktop presentation is intentionally
// left to a future Qt/Vulkan surface integration rather than faked here.
class VulkanRenderer final : public Renderer {
public:
    ~VulkanRenderer() override { shutdown(); }

    bool init(const RendererConfig& cfg) override {
        shutdown();
        cfg_ = cfg;
        cfg_.width = std::clamp(cfg_.width, 1u, 16384u);
        cfg_.height = std::clamp(cfg_.height, 1u, 16384u);

        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = cfg_.title.c_str();
        app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        app.pEngineName = "Altoria Engine";
        app.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        instanceInfo.pApplicationInfo = &app;
        if (vkCreateInstance(&instanceInfo, nullptr, &instance_) != VK_SUCCESS) return fail();

        uint32_t physicalCount = 0;
        if (vkEnumeratePhysicalDevices(instance_, &physicalCount, nullptr) != VK_SUCCESS || physicalCount == 0)
            return fail();
        std::vector<VkPhysicalDevice> devices(physicalCount);
        if (vkEnumeratePhysicalDevices(instance_, &physicalCount, devices.data()) != VK_SUCCESS) return fail();

        for (VkPhysicalDevice candidate : devices) {
            uint32_t familyCount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, nullptr);
            std::vector<VkQueueFamilyProperties> families(familyCount);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &familyCount, families.data());
            for (uint32_t i = 0; i < familyCount; ++i) {
                if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && families[i].queueCount > 0) {
                    physical_ = candidate;
                    queue_family_ = i;
                    break;
                }
            }
            if (physical_ != VK_NULL_HANDLE) break;
        }
        if (physical_ == VK_NULL_HANDLE) return fail();

        VkPhysicalDeviceProperties deviceProperties{};
        vkGetPhysicalDeviceProperties(physical_, &deviceProperties);
        const uint32_t major = VK_VERSION_MAJOR(deviceProperties.apiVersion);
        const uint32_t minor = VK_VERSION_MINOR(deviceProperties.apiVersion);
        if (major < 1 || (major == 1 && minor < 1)) return fail();

        const float priority = 1.0f;
        VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueInfo.queueFamilyIndex = queue_family_;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        if (vkCreateDevice(physical_, &deviceInfo, nullptr, &device_) != VK_SUCCESS) return fail();
        vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
        if (queue_ == VK_NULL_HANDLE) return fail();

        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = queue_family_;
        if (vkCreateCommandPool(device_, &poolInfo, nullptr, &command_pool_) != VK_SUCCESS) return fail();
        VkCommandBufferAllocateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commandInfo.commandPool = command_pool_;
        commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commandInfo.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(device_, &commandInfo, &command_buffer_) != VK_SUCCESS) return fail();
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (vkCreateFence(device_, &fenceInfo, nullptr, &frame_fence_) != VK_SUCCESS) return fail();
        if (!create_render_target()) return fail();
        initialized_ = true;
        return true;
    }

    void begin_frame() override {
        if (!initialized_ || frame_open_) return;
        if (vkWaitForFences(device_, 1, &frame_fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return;
        if (vkResetCommandBuffer(command_buffer_, 0) != VK_SUCCESS) return;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (vkBeginCommandBuffer(command_buffer_, &begin) != VK_SUCCESS) return;
        VkClearValue clear{};
        clear.color.float32[0] = 0.055f;
        clear.color.float32[1] = 0.075f;
        clear.color.float32[2] = 0.11f;
        clear.color.float32[3] = 1.0f;
        VkRenderPassBeginInfo renderBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        renderBegin.renderPass = render_pass_;
        renderBegin.framebuffer = framebuffer_;
        renderBegin.renderArea.extent = {cfg_.width, cfg_.height};
        renderBegin.clearValueCount = 1;
        renderBegin.pClearValues = &clear;
        vkCmdBeginRenderPass(command_buffer_, &renderBegin, VK_SUBPASS_CONTENTS_INLINE);
        frame_open_ = true;
    }

    void end_frame() override {
        if (!initialized_ || !frame_open_) return;
        vkCmdEndRenderPass(command_buffer_);
        frame_open_ = false;
        if (vkEndCommandBuffer(command_buffer_) != VK_SUCCESS) return;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command_buffer_;
        if (vkResetFences(device_, 1, &frame_fence_) != VK_SUCCESS) {
            initialized_ = false;
            return;
        }
        if (vkQueueSubmit(queue_, 1, &submit, frame_fence_) == VK_SUCCESS) {
            // Single-frame off-screen target: wait before reusing its image and command buffer.
            if (vkWaitForFences(device_, 1, &frame_fence_, VK_TRUE, UINT64_MAX) != VK_SUCCESS)
                initialized_ = false;
        } else {
            // Keep the fence signaled after a failed submit so a later begin_frame
            // cannot block forever waiting on work that was never queued.
            vkDestroyFence(device_, frame_fence_, nullptr);
            frame_fence_ = VK_NULL_HANDLE;
            VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateFence(device_, &fenceInfo, nullptr, &frame_fence_) != VK_SUCCESS)
                initialized_ = false;
        }
    }

    void resize(uint32_t width, uint32_t height) override {
        if (!device_ || width == 0 || height == 0) return;
        cfg_.width = std::clamp(width, 1u, 16384u);
        cfg_.height = std::clamp(height, 1u, 16384u);
        vkDeviceWaitIdle(device_);
        destroy_render_target();
        if (!create_render_target()) initialized_ = false;
    }

    void shutdown() override {
        initialized_ = false;
        frame_open_ = false;
        if (device_) vkDeviceWaitIdle(device_);
        destroy_render_target();
        if (device_ && frame_fence_) vkDestroyFence(device_, frame_fence_, nullptr);
        frame_fence_ = VK_NULL_HANDLE;
        if (device_ && command_pool_) vkDestroyCommandPool(device_, command_pool_, nullptr);
        command_pool_ = VK_NULL_HANDLE;
        command_buffer_ = VK_NULL_HANDLE;
        if (device_) vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
        queue_ = VK_NULL_HANDLE;
        physical_ = VK_NULL_HANDLE;
        if (instance_) vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }

    const char* backend_name() const override { return "Vulkan (off-screen)"; }

private:
    bool fail() { shutdown(); return false; }

    bool create_render_target() {
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
        imageInfo.extent = {cfg_.width, cfg_.height, 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(device_, &imageInfo, nullptr, &color_image_) != VK_SUCCESS) return false;

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, color_image_, &requirements);
        const uint32_t memoryType = find_memory_type(physical_, requirements.memoryTypeBits,
                                                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memoryType == std::numeric_limits<uint32_t>::max()) return false;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memoryType;
        if (vkAllocateMemory(device_, &allocation, nullptr, &color_memory_) != VK_SUCCESS) return false;
        if (vkBindImageMemory(device_, color_image_, color_memory_, 0) != VK_SUCCESS) return false;

        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = color_image_;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device_, &viewInfo, nullptr, &color_view_) != VK_SUCCESS) return false;

        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = VK_FORMAT_R8G8B8A8_UNORM;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference colorReference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorReference;
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo renderInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        renderInfo.attachmentCount = 1;
        renderInfo.pAttachments = &colorAttachment;
        renderInfo.subpassCount = 1;
        renderInfo.pSubpasses = &subpass;
        renderInfo.dependencyCount = 1;
        renderInfo.pDependencies = &dependency;
        if (vkCreateRenderPass(device_, &renderInfo, nullptr, &render_pass_) != VK_SUCCESS) return false;

        VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        framebufferInfo.renderPass = render_pass_;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = &color_view_;
        framebufferInfo.width = cfg_.width;
        framebufferInfo.height = cfg_.height;
        framebufferInfo.layers = 1;
        if (vkCreateFramebuffer(device_, &framebufferInfo, nullptr, &framebuffer_) != VK_SUCCESS) return false;
        return true;
    }

    void destroy_render_target() {
        if (!device_) return;
        if (framebuffer_) vkDestroyFramebuffer(device_, framebuffer_, nullptr);
        framebuffer_ = VK_NULL_HANDLE;
        if (render_pass_) vkDestroyRenderPass(device_, render_pass_, nullptr);
        render_pass_ = VK_NULL_HANDLE;
        if (color_view_) vkDestroyImageView(device_, color_view_, nullptr);
        color_view_ = VK_NULL_HANDLE;
        if (color_image_) vkDestroyImage(device_, color_image_, nullptr);
        color_image_ = VK_NULL_HANDLE;
        if (color_memory_) vkFreeMemory(device_, color_memory_, nullptr);
        color_memory_ = VK_NULL_HANDLE;
    }

    RendererConfig cfg_{};
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    uint32_t queue_family_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer_ = VK_NULL_HANDLE;
    VkFence frame_fence_ = VK_NULL_HANDLE;
    VkImage color_image_ = VK_NULL_HANDLE;
    VkDeviceMemory color_memory_ = VK_NULL_HANDLE;
    VkImageView color_view_ = VK_NULL_HANDLE;
    VkRenderPass render_pass_ = VK_NULL_HANDLE;
    VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
    bool initialized_ = false;
    bool frame_open_ = false;
};

std::unique_ptr<Renderer> create_vulkan_renderer() {
    auto renderer = std::make_unique<VulkanRenderer>();
    if (!renderer->init(RendererConfig{})) return nullptr;
    return renderer;
}
} // namespace altoria
#else
namespace altoria { std::unique_ptr<Renderer> create_vulkan_renderer() { return nullptr; } }
#endif
