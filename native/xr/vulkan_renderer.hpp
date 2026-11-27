#pragma once

#include "dicom_series.hpp"
#include "transform.hpp"
#include "xr_checks.hpp"

#include <android/asset_manager.h>

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace livernav::xr {

inline constexpr std::size_t eyeCount = 2;

struct VolumeSpace {};

struct VolumeRenderOptions {
    bool transfer = false;
    std::optional<float> clipOffsetMetres;
};

class VulkanRenderer {
public:
    VulkanRenderer() = default;
    ~VulkanRenderer();
    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void createDevice(XrInstance instance, XrSystemId system);
    XrGraphicsBindingVulkan2KHR graphicsBinding() const;
    bool supportsColorFormat(VkFormat format, bool requireBlend) const;
    void createScene(VkFormat colorFormat, AAssetManager* assets, const liver::PhantomGeometry* phantom,
                     VolumeRenderOptions options, const std::function<void()>& pollStartupEvents);
    void setDicomVolume(const liver::DicomVolume& volume, const std::function<void()>& pollEvents);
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

    struct Volume {
        explicit Volume(VkDevice device) : device(device) {}
        ~Volume();
        Volume(const Volume&) = delete;
        Volume& operator=(const Volume&) = delete;

        VkDevice device;
        VolumeTexture voxels;
        VolumeTexture brickMaxima;
        Transform<LocalSpace, VolumeSpace> localFromVolume;
        Transform<VolumeSpace, LocalSpace> volumeFromLocal;
        std::array<float, 4> extentMetres{};
        bool imported = false;
    };

    struct Geometry {
        explicit Geometry(VkDevice device) : device(device) {}
        ~Geometry();
        Geometry(const Geometry&) = delete;
        Geometry& operator=(const Geometry&) = delete;

        VkDevice device;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        uint32_t sceneVertices = 0;
        uint32_t statusVertices = 0;
    };

    void createRenderPass();
    void createPipeline(AAssetManager* assets);
    VkPipeline createGraphicsPipeline(AAssetManager* assets, VkPipelineLayout layout, bool phantom);
    std::unique_ptr<Geometry> createGeometry(const Volume* volume);
    void createVolumeTextures(Volume& volume, liver::Extent3u dimensions);
    void createVolumeTexture(Volume& volume, VkExtent3D extent, VkDeviceSize maxResourceSize,
                             bool bricks);
    void uploadVolume(Volume& volume, liver::Extent3u dimensions,
                      const std::function<void(uint32_t, std::span<int16_t>)>& fillSlice,
                      const std::function<void()>& pollEvents);
    void createVolumeDescriptors();
    void writeVolumeDescriptors(const Volume& volume);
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
    std::unique_ptr<Volume> volume_;
    VkSampler volumeSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout volumeSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool volumeDescriptorPool_ = VK_NULL_HANDLE;
    VkDescriptorSet volumeDescriptor_ = VK_NULL_HANDLE;
    VolumeRenderOptions volumeOptions_;
    std::unique_ptr<Geometry> geometry_;
    std::array<Eye, eyeCount> eyes_;
};

}  // namespace livernav::xr
