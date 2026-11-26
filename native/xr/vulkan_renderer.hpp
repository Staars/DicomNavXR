#pragma once

#include "xr_checks.hpp"
#include "phantom.hpp"

#include <android/asset_manager.h>

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace livernav::xr {

inline constexpr std::size_t eyeCount = 2;

class VulkanRenderer {
public:
    VulkanRenderer() = default;
    ~VulkanRenderer();
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void createDevice(XrInstance instance, XrSystemId system);
    XrGraphicsBindingVulkan2KHR graphicsBinding() const;
    bool supportsColorFormat(VkFormat format) const;
    void createScene(VkFormat colorFormat, AAssetManager* assets, const liver::PhantomGeometry* phantom,
                     const std::function<void()>& pollStartupEvents);
    void createEye(std::size_t eye, VkExtent2D extent,
                   const std::vector<XrSwapchainImageVulkan2KHR>& images);
    std::optional<double> draw(std::size_t eye, uint32_t imageIndex, const XrView& viewInLocalSpace,
                               const XrPosef& headInLocalSpace, bool passthrough);
    void destroyEyeTargets() noexcept;

private:
    struct Target {
        VkImageView color = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };

    struct Eye {
        VkExtent2D extent{};
        VkImage depth = VK_NULL_HANDLE;
        VkDeviceMemory depthMemory = VK_NULL_HANDLE;
        VkImageView depthView = VK_NULL_HANDLE;
        std::vector<Target> targets;
    };

    struct VolumeTexture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };

    void createRenderPass();
    void createPipeline(AAssetManager* assets);
    VkPipeline createGraphicsPipeline(AAssetManager* assets, VkPipelineLayout layout, bool phantom);
    void createGeometry();
    void createVolume(const liver::PhantomGeometry& geometry, const std::function<void()>& pollStartupEvents);
    void createVolumeTexture(VolumeTexture& texture, VkExtent3D extent, VkDeviceSize maxResourceSize);
    void uploadVolume(const liver::PhantomGeometry& geometry, const std::function<void()>& pollStartupEvents);
    void createVolumeDescriptors();
    void beginCommands();
    void submitCommands();
    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect,
                                VkImageViewType type = VK_IMAGE_VIEW_TYPE_2D) const;
    uint32_t memoryType(uint32_t compatible, VkMemoryPropertyFlags required) const;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queueFamily_ = 0;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandBuffer commands_ = VK_NULL_HANDLE;
    VkFence renderFinished_ = VK_NULL_HANDLE;
    VkQueryPool timestampQueries_ = VK_NULL_HANDLE;
    uint32_t timestampBits_ = 0;
    double timestampPeriodNs_ = 0;
    VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout phantomPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline phantomPipeline_ = VK_NULL_HANDLE;
    VolumeTexture volume_;
    VolumeTexture brickMaxima_;
    VkSampler volumeSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout volumeSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool volumeDescriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet volumeDescriptor_ = VK_NULL_HANDLE;
    std::array<float, 4> phantomExtentMetres_{};
    VkBuffer vertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory vertexMemory_ = VK_NULL_HANDLE;
    uint32_t sceneVertices_ = 0;
    uint32_t statusVertices_ = 0;
    std::array<Eye, eyeCount> eyes_;
};

}  // namespace livernav::xr
