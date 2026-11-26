#include "vulkan_renderer.hpp"

#include "mip_bricks.hpp"
#include "scene.hpp"

#include <android/log.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <type_traits>

namespace livernav::xr {
namespace {

static_assert(sizeof(ColumnMajorMatrix) == 64);  // GLSL mat4 push constant

struct PhantomSpace {};
struct SliceSpace {};

struct PhantomDraw {
    ColumnMajorMatrix clipFromModel;
    std::array<float, 4> eyeInPhantomMetres;
    std::array<float, 4> extentMetres;
    int32_t mode;
};
static_assert(offsetof(PhantomDraw, mode) == 96 && sizeof(PhantomDraw) == 100);

constexpr Transform<LocalSpace, PhantomSpace> localFromPhantom{{
    1, 0,  0, 0,  // phantom x to XR right
    0, 0, -1, 0,  // phantom y to XR forward
    0, 1,  0, 0,  // phantom z to XR up
    -0.41f, 0.06f, -1.45f, 1,
}};

struct SlicePanel {
    const char* label;
    float x;
    float y;
};
constexpr float sliceZ = -1.45f;
constexpr std::array slicePanels{
    SlicePanel{"AXIAL", 0.23f, -0.34f},
    SlicePanel{"CORONAL", 0.04f, 0.12f},
    SlicePanel{"SAGITTAL", 0.43f, 0.12f},
};

Transform<LocalSpace, SliceSpace> localFromSlice(const SlicePanel& panel) {
    return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, panel.x, panel.y, sliceZ, 1}};
}

constexpr VkShaderStageFlags phantomStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

VkShaderModule loadShader(VkDevice device, AAssetManager* assets, const char* path) {
    const std::unique_ptr<AAsset, decltype(&AAsset_close)> asset(
        AAssetManager_open(assets, path, AASSET_MODE_BUFFER), &AAsset_close);
    if (!asset) {
        throw std::runtime_error(std::string("Shader asset unavailable: ") + path);
    }

    const auto size = AAsset_getLength(asset.get());
    if (size < 4 || size % 4 != 0 || size > std::numeric_limits<int>::max()) {
        throw std::runtime_error(std::string("Invalid SPIR-V asset size: ") + path);
    }
    std::vector<uint32_t> words(static_cast<std::size_t>(size) / sizeof(uint32_t));
    if (AAsset_read(asset.get(), words.data(), static_cast<std::size_t>(size)) != size ||
        words.front() != 0x07230203u) {
        throw std::runtime_error(std::string("Invalid SPIR-V asset: ") + path);
    }

    VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = static_cast<std::size_t>(size);
    info.pCode = words.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    checkVk(vkCreateShaderModule(device, &info, nullptr, &shader), path);
    return shader;
}

}  // namespace

VulkanRenderer::~VulkanRenderer() {
    if (device_ != VK_NULL_HANDLE) {
        destroyEyeTargets();
        vkDestroyQueryPool(device_, timestampQueries_, nullptr);
        vkDestroyPipeline(device_, phantomPipeline_, nullptr);
        vkDestroyPipelineLayout(device_, phantomPipelineLayout_, nullptr);
        vkDestroyDescriptorPool(device_, volumeDescriptorPool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, volumeSetLayout_, nullptr);
        vkDestroySampler(device_, volumeSampler_, nullptr);
        for (const auto& texture : {volume_, brickMaxima_}) {
            vkDestroyImageView(device_, texture.view, nullptr);
            vkDestroyImage(device_, texture.image, nullptr);
            vkFreeMemory(device_, texture.memory, nullptr);
        }
        vkDestroyPipeline(device_, pipeline_, nullptr);
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        vkDestroyRenderPass(device_, renderPass_, nullptr);
        vkDestroyBuffer(device_, vertexBuffer_, nullptr);
        vkFreeMemory(device_, vertexMemory_, nullptr);
        vkDestroyFence(device_, renderFinished_, nullptr);
        vkDestroyCommandPool(device_, commandPool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
    }
}

void VulkanRenderer::createDevice(XrInstance instance, XrSystemId system) {
    const auto getRequirements = xrFunction<PFN_xrGetVulkanGraphicsRequirements2KHR>(
        instance, "xrGetVulkanGraphicsRequirements2KHR");
    const auto createInstance = xrFunction<PFN_xrCreateVulkanInstanceKHR>(
        instance, "xrCreateVulkanInstanceKHR");
    const auto getDevice = xrFunction<PFN_xrGetVulkanGraphicsDevice2KHR>(
        instance, "xrGetVulkanGraphicsDevice2KHR");
    const auto createDevice = xrFunction<PFN_xrCreateVulkanDeviceKHR>(
        instance, "xrCreateVulkanDeviceKHR");

    XrGraphicsRequirementsVulkan2KHR requirements{.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    checkXr(instance, getRequirements(instance, system, &requirements),
            "xrGetVulkanGraphicsRequirements2KHR");
    constexpr XrVersion baseline = XR_MAKE_VERSION(1, 0, 0);
    const XrVersion requested = std::max(baseline, requirements.minApiVersionSupported);
    if (requested > requirements.maxApiVersionSupported) {
        throw std::runtime_error("OpenXR runtime does not expose a supported Vulkan API version");
    }
    const uint32_t apiVersion = VK_MAKE_API_VERSION(0, XR_VERSION_MAJOR(requested),
                                                    XR_VERSION_MINOR(requested), 0);
    uint32_t availableVersion = VK_API_VERSION_1_0;
    const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (enumerateVersion) {
        checkVk(enumerateVersion(&availableVersion), "vkEnumerateInstanceVersion");
    }
    if (apiVersion > availableVersion) {
        throw std::runtime_error("Vulkan loader API version is below the OpenXR runtime requirement");
    }

    VkApplicationInfo appInfo{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    appInfo.pApplicationName = "LiverNavXR";
    appInfo.applicationVersion = 1;
    appInfo.apiVersion = apiVersion;
    VkInstanceCreateInfo vkInstanceInfo{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    vkInstanceInfo.pApplicationInfo = &appInfo;
    XrVulkanInstanceCreateInfoKHR xrInstanceInfo{.type = XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    xrInstanceInfo.systemId = system;
    xrInstanceInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrInstanceInfo.vulkanCreateInfo = &vkInstanceInfo;
    VkResult vulkanResult = VK_SUCCESS;
    checkXr(instance, createInstance(instance, &xrInstanceInfo, &instance_, &vulkanResult),
            "xrCreateVulkanInstanceKHR");
    checkVk(vulkanResult, "Vulkan instance creation via xrCreateVulkanInstanceKHR");

    XrVulkanGraphicsDeviceGetInfoKHR getDeviceInfo{.type = XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    getDeviceInfo.systemId = system;
    getDeviceInfo.vulkanInstance = instance_;
    checkXr(instance, getDevice(instance, &getDeviceInfo, &physicalDevice_),
            "xrGetVulkanGraphicsDevice2KHR");
    VkPhysicalDeviceProperties deviceProperties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &deviceProperties);
    if (deviceProperties.apiVersion < apiVersion) {
        throw std::runtime_error("OpenXR-selected Vulkan device API version is below the runtime requirement");
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "Vulkan %u.%u on %s",
                        VK_API_VERSION_MAJOR(apiVersion), VK_API_VERSION_MINOR(apiVersion),
                        deviceProperties.deviceName);

    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, families.data());
    const auto graphicsFamily = std::find_if(families.begin(), families.end(), [](const auto& family) {
        return family.queueCount != 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    });
    if (graphicsFamily == families.end()) {
        throw std::runtime_error("OpenXR-selected Vulkan device has no graphics queue");
    }
    queueFamily_ = static_cast<uint32_t>(graphicsFamily - families.begin());
    timestampBits_ = graphicsFamily->timestampValidBits;
    timestampPeriodNs_ = deviceProperties.limits.timestampPeriod;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = queueFamily_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkDeviceCreateInfo vkDeviceInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    vkDeviceInfo.queueCreateInfoCount = 1;
    vkDeviceInfo.pQueueCreateInfos = &queueInfo;
    XrVulkanDeviceCreateInfoKHR xrDeviceInfo{.type = XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    xrDeviceInfo.systemId = system;
    xrDeviceInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrDeviceInfo.vulkanPhysicalDevice = physicalDevice_;
    xrDeviceInfo.vulkanCreateInfo = &vkDeviceInfo;
    checkXr(instance, createDevice(instance, &xrDeviceInfo, &device_, &vulkanResult),
            "xrCreateVulkanDeviceKHR");
    checkVk(vulkanResult, "Vulkan device creation via xrCreateVulkanDeviceKHR");
    vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);

    VkCommandPoolCreateInfo poolInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = queueFamily_;
    checkVk(vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo commandInfo{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandInfo.commandPool = commandPool_;
    commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandInfo.commandBufferCount = 1;
    checkVk(vkAllocateCommandBuffers(device_, &commandInfo, &commands_), "vkAllocateCommandBuffers");
    const VkFenceCreateInfo fenceInfo{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    checkVk(vkCreateFence(device_, &fenceInfo, nullptr, &renderFinished_), "vkCreateFence");
}

XrGraphicsBindingVulkan2KHR VulkanRenderer::graphicsBinding() const {
    return {
        .type = XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR,
        .instance = instance_,
        .physicalDevice = physicalDevice_,
        .device = device_,
        .queueFamilyIndex = queueFamily_,
        .queueIndex = 0,
    };
}

bool VulkanRenderer::supportsColorFormat(VkFormat format) const {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, format, &properties);
    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
}

void VulkanRenderer::createScene(VkFormat colorFormat, AAssetManager* assets,
                                 const liver::PhantomGeometry* phantom,
                                 const std::function<void()>& pollStartupEvents) {
    colorFormat_ = colorFormat;
    for (const VkFormat format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, format, &properties);
        if (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            depthFormat_ = format;
            break;
        }
    }
    if (depthFormat_ == VK_FORMAT_UNDEFINED) {
        throw std::runtime_error("Vulkan device has no supported depth attachment format");
    }
    createRenderPass();
    if (phantom) {
        createVolume(*phantom, pollStartupEvents);
        if (timestampBits_ != 0) {
            const VkQueryPoolCreateInfo queries{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = 2,
            };
            checkVk(vkCreateQueryPool(device_, &queries, nullptr, &timestampQueries_),
                    "vkCreateQueryPool (timestamps)");
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "M2 GPU timestamp bits=%u period_ns=%.3f",
                            timestampBits_, timestampPeriodNs_);
    }
    createPipeline(assets);
    createGeometry();
}

void VulkanRenderer::createRenderPass() {
    // Clear both attachments and return the runtime-owned image in OpenXR's color-attachment layout.
    const std::array attachments{
        VkAttachmentDescription{
            .format = colorFormat_,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        },
        VkAttachmentDescription{
            .format = depthFormat_,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        },
    };
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    subpass.pDepthStencilAttachment = &depth;
    VkRenderPassCreateInfo info{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = static_cast<uint32_t>(attachments.size());
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    checkVk(vkCreateRenderPass(device_, &info, nullptr, &renderPass_), "vkCreateRenderPass");
}

void VulkanRenderer::createPipeline(AAssetManager* assets) {
    const VkPushConstantRange transform{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ColumnMajorMatrix)};
    VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &transform;
    checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_),
            "vkCreatePipelineLayout");
    pipeline_ = createGraphicsPipeline(assets, pipelineLayout_, false);
    if (volume_.image != VK_NULL_HANDLE) {
        const VkPushConstantRange phantomDraw{phantomStages, 0, sizeof(PhantomDraw)};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &volumeSetLayout_;
        layoutInfo.pPushConstantRanges = &phantomDraw;
        checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &phantomPipelineLayout_),
                "vkCreatePipelineLayout (phantom)");
        phantomPipeline_ = createGraphicsPipeline(assets, phantomPipelineLayout_, true);
    }
}

VkPipeline VulkanRenderer::createGraphicsPipeline(AAssetManager* assets, VkPipelineLayout layout,
                                                  bool phantom) {
    const auto destroyShader = [this](VkShaderModule shader) {
        vkDestroyShaderModule(device_, shader, nullptr);
    };
    using Shader = std::unique_ptr<std::remove_pointer_t<VkShaderModule>, decltype(destroyShader)>;
    const Shader vertex(loadShader(device_, assets, phantom ? "shaders/phantom.vert.spv"
                                                            : "shaders/stereo.vert.spv"), destroyShader);
    const Shader fragment(loadShader(device_, assets, phantom ? "shaders/phantom.frag.spv"
                                                              : "shaders/stereo.frag.spv"), destroyShader);
    const VkSpecializationMapEntry brickEdgeEntry{0, 0, sizeof(mipBrickEdge)};
    const VkSpecializationInfo phantomSpecialization{1, &brickEdgeEntry, sizeof(mipBrickEdge), &mipBrickEdge};
    const std::array stages{
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vertex.get(),
            .pName = "main",
        },
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = fragment.get(),
            .pName = "main",
            .pSpecializationInfo = phantom ? &phantomSpecialization : nullptr,
        },
    };
    const VkVertexInputBindingDescription vertexBinding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array vertexAttributes{
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, positionMetres)},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, color)},
    };
    VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    };
    if (!phantom) {
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &vertexBinding;
        vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(vertexAttributes.size());
        vertexInput.pVertexAttributeDescriptions = vertexAttributes.data();
    }
    VkPipelineInputAssemblyStateCreateInfo assembly{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
    };
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
    };
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
    };
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
    };
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
    };
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState colorAttachment{};
    colorAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                     VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    color.attachmentCount = 1;
    color.pAttachments = &colorAttachment;
    const std::array dynamics{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = static_cast<uint32_t>(dynamics.size());
    dynamic.pDynamicStates = dynamics.data();
    VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = static_cast<uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &color;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = renderPass_;
    info.basePipelineIndex = -1;
    VkPipeline pipeline = VK_NULL_HANDLE;
    checkVk(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
            "vkCreateGraphicsPipelines");
    return pipeline;
}

void VulkanRenderer::createGeometry() {
    std::vector<Vertex> vertices;
    if (volume_.image == VK_NULL_HANDLE) {
        addStereoGeometry(vertices);
    } else {
        for (std::size_t i = 0; i < slicePanels.size(); ++i) {
            const auto& panel = slicePanels[i];
            const float height = phantomExtentMetres_[i == 0 ? 1 : 2];
            addStatusLine(vertices, panel.label, panel.y - 0.5f * height - 0.012f,
                          {0.95f, 0.96f, 1.0f}, panel.x, sliceZ, 0.0045f);
        }
    }
    sceneVertices_ = static_cast<uint32_t>(vertices.size());
    addResearchStatus(vertices, volume_.image != VK_NULL_HANDLE ? 0.11f : 0.0f);
    statusVertices_ = static_cast<uint32_t>(vertices.size()) - sceneVertices_;
    const std::size_t size = vertices.size() * sizeof(Vertex);

    VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    checkVk(vkCreateBuffer(device_, &info, nullptr, &vertexBuffer_), "vkCreateBuffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, vertexBuffer_, &requirements);
    VkMemoryAllocateInfo memory{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = requirements.size;
    memory.memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &vertexMemory_), "vkAllocateMemory (geometry)");
    checkVk(vkBindBufferMemory(device_, vertexBuffer_, vertexMemory_, 0), "vkBindBufferMemory");
    void* data = nullptr;
    checkVk(vkMapMemory(device_, vertexMemory_, 0, size, 0, &data), "vkMapMemory");
    std::memcpy(data, vertices.data(), size);
    vkUnmapMemory(device_, vertexMemory_);
}

uint32_t VulkanRenderer::memoryType(uint32_t compatible, VkMemoryPropertyFlags required) const {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((compatible & (1u << i)) && (properties.memoryTypes[i].propertyFlags & required) == required) {
            return i;
        }
    }
    throw std::runtime_error("Vulkan device has no compatible memory type");
}

VkImageView VulkanRenderer::createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect,
                                           VkImageViewType type) const {
    VkImageViewCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = type;
    info.format = format;
    info.subresourceRange = {aspect, 0, 1, 0, 1};
    VkImageView view = VK_NULL_HANDLE;
    checkVk(vkCreateImageView(device_, &info, nullptr, &view), "vkCreateImageView");
    return view;
}

void VulkanRenderer::createEye(std::size_t index, VkExtent2D extent,
                               const std::vector<XrSwapchainImageVulkan2KHR>& images) {
    Eye& eye = eyes_.at(index);
    eye.extent = extent;
    VkImageCreateInfo depthInfo{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depthInfo.imageType = VK_IMAGE_TYPE_2D;
    depthInfo.format = depthFormat_;
    depthInfo.extent = {extent.width, extent.height, 1};
    depthInfo.mipLevels = 1;
    depthInfo.arrayLayers = 1;
    depthInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    depthInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    depthInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    depthInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    checkVk(vkCreateImage(device_, &depthInfo, nullptr, &eye.depth), "vkCreateImage (depth)");

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, eye.depth, &requirements);
    VkMemoryAllocateInfo memory{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = requirements.size;
    memory.memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &eye.depthMemory), "vkAllocateMemory (depth)");
    checkVk(vkBindImageMemory(device_, eye.depth, eye.depthMemory, 0), "vkBindImageMemory (depth)");
    eye.depthView = createImageView(eye.depth, depthFormat_, VK_IMAGE_ASPECT_DEPTH_BIT);

    eye.targets.resize(images.size());
    for (std::size_t i = 0; i < images.size(); ++i) {
        Target& target = eye.targets[i];
        target.color = createImageView(images[i].image, colorFormat_, VK_IMAGE_ASPECT_COLOR_BIT);
        const std::array views{target.color, eye.depthView};
        VkFramebufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        info.renderPass = renderPass_;
        info.attachmentCount = static_cast<uint32_t>(views.size());
        info.pAttachments = views.data();
        info.width = extent.width;
        info.height = extent.height;
        info.layers = 1;
        checkVk(vkCreateFramebuffer(device_, &info, nullptr, &target.framebuffer), "vkCreateFramebuffer");
    }
}

void VulkanRenderer::destroyEyeTargets() noexcept {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    vkDeviceWaitIdle(device_);
    for (Eye& eye : eyes_) {
        for (const Target& target : eye.targets) {
            vkDestroyFramebuffer(device_, target.framebuffer, nullptr);
            vkDestroyImageView(device_, target.color, nullptr);
        }
        vkDestroyImageView(device_, eye.depthView, nullptr);
        vkDestroyImage(device_, eye.depth, nullptr);
        vkFreeMemory(device_, eye.depthMemory, nullptr);
        eye = {};
    }
}

void VulkanRenderer::beginCommands() {
    checkVk(vkResetCommandBuffer(commands_, 0), "vkResetCommandBuffer");
    VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checkVk(vkBeginCommandBuffer(commands_, &begin), "vkBeginCommandBuffer");
}

void VulkanRenderer::submitCommands() {
    checkVk(vkEndCommandBuffer(commands_), "vkEndCommandBuffer");
    checkVk(vkResetFences(device_, 1, &renderFinished_), "vkResetFences");
    VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands_;
    checkVk(vkQueueSubmit(queue_, 1, &submit, renderFinished_), "vkQueueSubmit");
    checkVk(vkWaitForFences(device_, 1, &renderFinished_, VK_TRUE, UINT64_MAX), "vkWaitForFences");
}

std::optional<double> VulkanRenderer::draw(std::size_t index, uint32_t imageIndex,
                                          const XrView& viewInLocalSpace,
                                          const XrPosef& headInLocalSpace, bool passthrough) {
    const Eye& eye = eyes_.at(index);
    const Target& target = eye.targets.at(imageIndex);
    const Transform<EyeSpace, LocalSpace> eyeFromLocal = inverseRigid(localFromEye(viewInLocalSpace));
    const Transform<ClipSpace, LocalSpace> clipFromLocal =
        multiply(clipFromEye(viewInLocalSpace.fov), eyeFromLocal);
    const Transform<ClipSpace, HeadSpace> clipFromHead =
        multiply(clipFromLocal, localFromHead(headInLocalSpace));

    beginCommands();
    if (timestampQueries_ != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(commands_, timestampQueries_, 0, 2);
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestampQueries_, 0);
    }
    std::array<VkClearValue, 2> clear{};
    clear[0].color = passthrough ? VkClearColorValue{{0.0f, 0.0f, 0.0f, 0.0f}}
                                 : VkClearColorValue{{0.018f, 0.029f, 0.054f, 1.0f}};
    clear[1].depthStencil = {1.0f, 0};
    const VkRect2D area{{0, 0}, eye.extent};
    VkRenderPassBeginInfo pass{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = renderPass_;
    pass.framebuffer = target.framebuffer;
    pass.renderArea = area;
    pass.clearValueCount = static_cast<uint32_t>(clear.size());
    pass.pClearValues = clear.data();
    vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);

    const VkViewport viewport{0, 0, static_cast<float>(eye.extent.width),
                             static_cast<float>(eye.extent.height), 0, 1};
    vkCmdSetViewport(commands_, 0, 1, &viewport);
    vkCmdSetScissor(commands_, 0, 1, &area);
    if (phantomPipeline_ != VK_NULL_HANDLE) {
        const auto phantomFromEye = multiply(inverseRigid(localFromPhantom), localFromEye(viewInLocalSpace));
        PhantomDraw draw{
            .clipFromModel = multiply(clipFromLocal, localFromPhantom).matrix,
            .eyeInPhantomMetres = {phantomFromEye.matrix[12], phantomFromEye.matrix[13],
                                  phantomFromEye.matrix[14], 0.0f},
            .extentMetres = phantomExtentMetres_,
            .mode = 0,
        };
        vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, phantomPipeline_);
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, phantomPipelineLayout_, 0, 1,
                                &volumeDescriptor_, 0, nullptr);
        vkCmdPushConstants(commands_, phantomPipelineLayout_, phantomStages, 0, sizeof(draw), &draw);
        vkCmdDraw(commands_, 36, 1, 0, 0);
        for (std::size_t i = 0; i < slicePanels.size(); ++i) {
            draw.clipFromModel = multiply(clipFromLocal, localFromSlice(slicePanels[i])).matrix;
            draw.mode = static_cast<int32_t>(i + 1);
            vkCmdPushConstants(commands_, phantomPipelineLayout_, phantomStages, 0, sizeof(draw), &draw);
            vkCmdDraw(commands_, 6, 1, 0, 0);
        }
    }

    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(commands_, 0, 1, &vertexBuffer_, &offset);
    vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                       sizeof(ColumnMajorMatrix), clipFromLocal.matrix.data());
    vkCmdDraw(commands_, sceneVertices_, 1, 0, 0);

    const VkClearAttachment statusDepth{.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .clearValue = clear[1]};
    const VkClearRect statusArea{area, 0, 1};
    vkCmdClearAttachments(commands_, 1, &statusDepth, 1, &statusArea);
    vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                       sizeof(ColumnMajorMatrix), clipFromHead.matrix.data());
    vkCmdDraw(commands_, statusVertices_, 1, sceneVertices_, 0);

    vkCmdEndRenderPass(commands_);
    if (timestampQueries_ != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestampQueries_, 1);
    }
    submitCommands();
    if (timestampQueries_ == VK_NULL_HANDLE) {
        return std::nullopt;
    }
    uint64_t timestamps[2]{};
    const VkResult result = vkGetQueryPoolResults(device_, timestampQueries_, 0, 2, sizeof(timestamps),
                                                  timestamps, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (result == VK_NOT_READY) {
        return std::nullopt;
    }
    checkVk(result, "vkGetQueryPoolResults");
    const uint64_t validMask = UINT64_MAX >> (64 - timestampBits_);
    const uint64_t elapsedTicks = (timestamps[1] - timestamps[0]) & validMask;
    return static_cast<double>(elapsedTicks) * timestampPeriodNs_ / 1e6;
}

}  // namespace livernav::xr
