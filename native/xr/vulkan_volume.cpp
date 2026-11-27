#include "vulkan_renderer.hpp"

#include "mip_bricks.hpp"

#include <android/log.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <span>

namespace livernav::xr {
namespace {

constexpr VkFormat volumeFormat = VK_FORMAT_R16_SINT;
constexpr VkImageUsageFlags volumeUsage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
constexpr VkImageSubresourceRange volumeSubresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

struct StagingBuffer {
    VkDevice device;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;

    ~StagingBuffer() {
        if (mapped) {
            vkUnmapMemory(device, memory);
        }
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }
};

}  // namespace

VulkanRenderer::Volume::~Volume() {
    for (const auto& texture : {voxels, brickMaxima}) {
        vkDestroyImageView(device, texture.view, nullptr);
        vkDestroyImage(device, texture.image, nullptr);
        vkFreeMemory(device, texture.memory, nullptr);
    }
}

void VulkanRenderer::createVolumeTextures(Volume& volume, liver::Extent3u dimensions) {
    const VkExtent3D extent{dimensions.x, dimensions.y, dimensions.z};
    const uint64_t voxelBytes = uint64_t{extent.width} * extent.height * extent.depth * sizeof(int16_t);

    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, volumeFormat, &formatProperties);
    VkImageFormatProperties imageProperties{};
    const VkResult support = vkGetPhysicalDeviceImageFormatProperties(
        physicalDevice_, volumeFormat, VK_IMAGE_TYPE_3D, VK_IMAGE_TILING_OPTIMAL, volumeUsage, 0,
        &imageProperties);
    if (!volume.imported) {
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 image format=R16_SINT features=0x%" PRIx32 " result=%d "
                            "extent=%ux%ux%u max_extent=%ux%ux%u voxel_bytes=%" PRIu64 " max_resource_bytes=%" PRIu64,
                            formatProperties.optimalTilingFeatures, support, extent.width, extent.height, extent.depth,
                            imageProperties.maxExtent.width, imageProperties.maxExtent.height,
                            imageProperties.maxExtent.depth, voxelBytes, imageProperties.maxResourceSize);
    }
    checkVk(support, "R16_SINT 3D sampled/transfer-destination image support");
    if (extent.width > imageProperties.maxExtent.width || extent.height > imageProperties.maxExtent.height ||
        extent.depth > imageProperties.maxExtent.depth || voxelBytes > imageProperties.maxResourceSize) {
        throw std::runtime_error("Requested volume exceeds the Vulkan 3D image format limits");
    }
    if (!volume.imported) {
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 image spacing_mm=%.3fx%.3fx%.3f extent_m=%.3fx%.3fx%.3f",
                            volume.extentMetres[0] * 1000.0 / dimensions.x,
                            volume.extentMetres[1] * 1000.0 / dimensions.y,
                            volume.extentMetres[2] * 1000.0 / dimensions.z,
                            volume.extentMetres[0], volume.extentMetres[1], volume.extentMetres[2]);
    }

    const auto [bx, by, bz] = MipBricks::extentFor(dimensions);
    createVolumeTexture(volume, extent, imageProperties.maxResourceSize, false);
    createVolumeTexture(volume, {bx, by, bz}, imageProperties.maxResourceSize, true);
}

void VulkanRenderer::createVolumeTexture(Volume& volume, VkExtent3D extent,
                                         VkDeviceSize maxResourceSize, bool bricks) {
    auto& texture = bricks ? volume.brickMaxima : volume.voxels;
    const VkImageCreateInfo image{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = volumeFormat,
        .extent = extent,
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = volumeUsage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    checkVk(vkCreateImage(device_, &image, nullptr, &texture.image), "vkCreateImage (phantom texture)");

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, texture.image, &requirements);
    const VkMemoryAllocateInfo memory{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = requirements.size,
        .memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
    };
    VkPhysicalDeviceMemoryProperties physicalMemory{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &physicalMemory);
    const uint32_t imageHeap = physicalMemory.memoryTypes[memory.memoryTypeIndex].heapIndex;
    if (!volume.imported && !bricks) {
        for (uint32_t i = 0; i < physicalMemory.memoryHeapCount; ++i) {
            const auto& heap = physicalMemory.memoryHeaps[i];
            __android_log_print(ANDROID_LOG_INFO, logTag,
                                "M2 image heap=%u heap_bytes=%" PRIu64 " device_local=%d image_heap=%d",
                                i, heap.size, (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0, i == imageHeap);
        }
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 image allocation_bytes=%" PRIu64 " alignment_bytes=%" PRIu64 " memory_type=%u",
                            requirements.size, requirements.alignment, memory.memoryTypeIndex);
    } else if (!volume.imported) {
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 mip brick_allocation_bytes=%" PRIu64 " alignment_bytes=%" PRIu64 " memory_type=%u",
                            requirements.size, requirements.alignment, memory.memoryTypeIndex);
    }
    if (requirements.size > maxResourceSize ||
        requirements.size > physicalMemory.memoryHeaps[imageHeap].size) {
        throw std::runtime_error("Requested volume allocation exceeds the Vulkan image or heap limit");
    }
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &texture.memory), "vkAllocateMemory (phantom texture)");
    checkVk(vkBindImageMemory(device_, texture.image, texture.memory, 0), "vkBindImageMemory (phantom texture)");
    texture.view = createImageView(texture.image, volumeFormat, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_3D);
}

void VulkanRenderer::uploadVolume(Volume& volume, liver::Extent3u dimensions,
                                  const std::function<void(uint32_t, std::span<int16_t>)>& fillSlice,
                                  const std::function<void()>& pollEvents) {
    const auto start = std::chrono::steady_clock::now();
    const auto [width, height, depth] = dimensions;
    const std::size_t sliceVoxels = static_cast<std::size_t>(width) * height;
    const VkDeviceSize sliceBytes = sliceVoxels * sizeof(int16_t);
    const auto [bx, by, bz] = MipBricks::extentFor(dimensions);
    MipBricks bricks(dimensions);
    const VkDeviceSize brickBytes = bricks.maxima().size_bytes();
    constexpr VkDeviceSize stagingTargetBytes = 16 * 1024 * 1024;
    const auto batchDepth = static_cast<uint32_t>(
        std::clamp<VkDeviceSize>(stagingTargetBytes / sliceBytes, 1, depth));
    const VkDeviceSize stagingBytes = std::max(sliceBytes * batchDepth, brickBytes);
    StagingBuffer staging{.device = device_};
    const VkBufferCreateInfo buffer{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = stagingBytes,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    checkVk(vkCreateBuffer(device_, &buffer, nullptr, &staging.buffer), "vkCreateBuffer (phantom staging)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, staging.buffer, &requirements);
    const VkMemoryAllocateInfo memory{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = requirements.size,
        .memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &staging.memory), "vkAllocateMemory (phantom staging)");
    checkVk(vkBindBufferMemory(device_, staging.buffer, staging.memory, 0), "vkBindBufferMemory (phantom staging)");
    checkVk(vkMapMemory(device_, staging.memory, 0, stagingBytes, 0, &staging.mapped), "vkMapMemory (phantom staging)");

    VkImageMemoryBarrier transition{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = volume.voxels.image,
        .subresourceRange = volumeSubresource,
    };
    auto* voxels = static_cast<int16_t*>(staging.mapped);
    for (uint32_t z = 0; z < depth;) {
        pollEvents();
        const uint32_t sliceCount = std::min(batchDepth, depth - z);
        for (uint32_t i = 0; i < sliceCount; ++i) {
            const std::span<int16_t> slice(voxels + i * sliceVoxels, sliceVoxels);
            fillSlice(z + i, slice);
            bricks.includeSlice(z + i, slice);
        }

        beginCommands();
        if (z == 0) {
            vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &transition);
        }
        const VkBufferImageCopy copy{
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {0, 0, static_cast<int32_t>(z)},
            .imageExtent = {width, height, sliceCount},
        };
        vkCmdCopyBufferToImage(commands_, staging.buffer, volume.voxels.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1, &copy);
        z += sliceCount;
        if (z == depth) {
            transition.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            transition.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            transition.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            transition.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &transition);
        }
        // The fence completes each copy before the host overwrites the shared staging buffer.
        submitCommands();
    }
    pollEvents();
    std::ranges::copy(bricks.maxima(), voxels);
    beginCommands();
    transition.srcAccessMask = 0;
    transition.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    transition.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    transition.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.image = volume.brickMaxima.image;
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    const VkBufferImageCopy brickCopy{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {bx, by, bz},
    };
    vkCmdCopyBufferToImage(commands_, staging.buffer, volume.brickMaxima.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &brickCopy);
    transition.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    transition.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    transition.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    submitCommands();
    pollEvents();
    if (!volume.imported) {
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 image staging_allocation_bytes=%" PRIu64 " generation_upload_ms=%.2f",
                            requirements.size, elapsed.count());
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M2 mip traversal=brick_dda brick_edge=%u brick_extent=%ux%ux%u brick_bytes=%" PRIu64,
                            mipBrickEdge, bx, by, bz, brickBytes);
    }
}

void VulkanRenderer::createVolumeDescriptors() {
    const VkSamplerCreateInfo sampler{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_NEAREST,
        .minFilter = VK_FILTER_NEAREST,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    };
    checkVk(vkCreateSampler(device_, &sampler, nullptr, &volumeSampler_), "vkCreateSampler (phantom)");
    std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
    for (uint32_t i = 0; i < bindings.size(); ++i) {
        bindings[i] = {
            .binding = i,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
    }
    const VkDescriptorSetLayoutCreateInfo layout{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()),
        .pBindings = bindings.data(),
    };
    checkVk(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &volumeSetLayout_),
            "vkCreateDescriptorSetLayout (phantom)");
    const VkDescriptorPoolSize combinedSampler{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               static_cast<uint32_t>(bindings.size())};
    const VkDescriptorPoolCreateInfo pool{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = 1,
        .pPoolSizes = &combinedSampler,
    };
    checkVk(vkCreateDescriptorPool(device_, &pool, nullptr, &volumeDescriptorPool_),
            "vkCreateDescriptorPool (phantom)");
    const VkDescriptorSetAllocateInfo allocate{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = volumeDescriptorPool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &volumeSetLayout_,
    };
    checkVk(vkAllocateDescriptorSets(device_, &allocate, &volumeDescriptor_), "vkAllocateDescriptorSets (phantom)");
}

void VulkanRenderer::writeVolumeDescriptors(const Volume& volume) {
    const std::array images{
        VkDescriptorImageInfo{volumeSampler_, volume.voxels.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        VkDescriptorImageInfo{volumeSampler_, volume.brickMaxima.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    std::array<VkWriteDescriptorSet, images.size()> updates{};
    for (uint32_t i = 0; i < updates.size(); ++i) {
        updates[i] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = volumeDescriptor_,
            .dstBinding = i,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &images[i],
        };
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(updates.size()), updates.data(), 0, nullptr);
}

}  // namespace livernav::xr
