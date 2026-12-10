#include "vulkan_renderer.hpp"

#include "mip_bricks.hpp"

#include <android/log.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>

namespace dicomnav::xr {
namespace {

constexpr VkFormat volumeFormat = VK_FORMAT_R16_SINT;
constexpr VkFormat brickFormat = VK_FORMAT_R16G16_SINT;
constexpr VkImageUsageFlags volumeUsage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
constexpr VkImageSubresourceRange volumeSubresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr std::int32_t minimumSample = std::numeric_limits<std::int16_t>::min();
constexpr std::int32_t maximumSample = std::numeric_limits<std::int16_t>::max();
constexpr std::int16_t visibleMinimumHu = -200;

std::int32_t firstMatchingSample(dicomnav::DicomHuTransform transform, std::int16_t threshold, bool inclusive) {
    std::int32_t lower = minimumSample;
    std::int32_t upper = maximumSample + 1;
    // The affine mapping is strictly increasing. Use quotient and remainder so
    // the comparison stays exact even if threshold * denominator would overflow.
    while (lower < upper) {
        const auto middle = lower + (upper - lower) / 2;
        const auto numerator = transform.hu_numerator(static_cast<std::int16_t>(middle));
        const auto integral = numerator / transform.denominator;
        const auto remainder = numerator % transform.denominator;
        if (integral > threshold || (integral == threshold && (remainder > 0 || (inclusive && remainder == 0)))) {
            upper = middle;
        } else {
            lower = middle + 1;
        }
    }
    return lower;
}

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
    vkDestroyBuffer(device, uniformBuffer, nullptr);
    vkFreeMemory(device, uniformMemory, nullptr);
    for (const auto& texture : {voxels, bricks}) {
        vkDestroyImageView(device, texture.view, nullptr);
        vkDestroyImage(device, texture.image, nullptr);
        vkFreeMemory(device, texture.memory, nullptr);
    }
}

VulkanRenderer::VolumeUniform VulkanRenderer::createVolumeUniform(Volume& volume,
                                                                 dicomnav::DicomHuTransform huTransform) {
    // Anchor the shader conversion at the sample nearest 0 HU to avoid
    // subtracting large rounded values near the display windows.
    const auto zero = firstMatchingSample(huTransform, 0, true);
    const auto clampedSample = [](std::int32_t sample) {
        return static_cast<std::int16_t>(std::clamp(sample, minimumSample, maximumSample));
    };
    const auto upper = clampedSample(zero);
    const auto lower = clampedSample(zero - 1);
    const auto reference = std::abs(huTransform.to_hu(lower)) < std::abs(huTransform.to_hu(upper)) ? lower : upper;
    VolumeUniform uniform{
        .table = volume.table,
        .huConversion = {static_cast<float>(static_cast<double>(huTransform.slope) / huTransform.denominator),
                         static_cast<float>(huTransform.to_hu(reference)), static_cast<float>(reference), 0.0f},
        .displayLimits = {firstMatchingSample(huTransform, visibleMinimumHu, true),
                          firstMatchingSample(huTransform, visibleMinimumHu, false), maximumSample, 0},
        .vesselPresets = {},
    };
    for (std::size_t index = 1; index < viewerVesselPresets.size(); ++index) {
        const auto [low, high, shaded] = viewerVesselPresets[index];
        uniform.vesselPresets[index] = {
            firstMatchingSample(huTransform, low, false),
            shaded ? maximumSample : firstMatchingSample(huTransform, high, true) - 1,
            low, high,
        };
    }

    const VkBufferCreateInfo buffer{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = sizeof(VolumeUniform),
        .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    checkVk(vkCreateBuffer(device_, &buffer, nullptr, &volume.uniformBuffer), "vkCreateBuffer (volume uniform)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, volume.uniformBuffer, &requirements);
    const VkMemoryAllocateInfo memory{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = requirements.size,
        .memoryTypeIndex = memoryType(requirements.memoryTypeBits,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &volume.uniformMemory), "vkAllocateMemory (volume uniform)");
    checkVk(vkBindBufferMemory(device_, volume.uniformBuffer, volume.uniformMemory, 0), "vkBindBufferMemory (volume uniform)");
    void* mapped = nullptr;
    checkVk(vkMapMemory(device_, volume.uniformMemory, 0, sizeof(VolumeUniform), 0, &mapped), "vkMapMemory (volume uniform)");
    std::memcpy(mapped, &uniform, sizeof(uniform));
    vkUnmapMemory(device_, volume.uniformMemory);
    return uniform;
}

void VulkanRenderer::createVolumeTextures(Volume& volume, dicomnav::Extent3u dimensions) {
    const VkExtent3D extent{dimensions.x, dimensions.y, dimensions.z};
    const uint64_t voxelBytes = uint64_t{extent.width} * extent.height * extent.depth * sizeof(int16_t);

    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, volumeFormat, &formatProperties);
    VkImageFormatProperties imageProperties{};
    const VkResult support = vkGetPhysicalDeviceImageFormatProperties(
        physicalDevice_, volumeFormat, VK_IMAGE_TYPE_3D, VK_IMAGE_TILING_OPTIMAL, volumeUsage, 0,
        &imageProperties);
    __android_log_print(ANDROID_LOG_INFO, logTag,
                        "DICOM image format=R16_SINT features=0x%" PRIx32 " result=%d "
                        "max_extent=%ux%ux%u max_resource_bytes=%" PRIu64,
                        formatProperties.optimalTilingFeatures, support,
                        imageProperties.maxExtent.width, imageProperties.maxExtent.height,
                        imageProperties.maxExtent.depth, imageProperties.maxResourceSize);
    checkVk(support, "R16_SINT 3D sampled/transfer-destination image support");
    if (extent.width > imageProperties.maxExtent.width || extent.height > imageProperties.maxExtent.height ||
        extent.depth > imageProperties.maxExtent.depth || voxelBytes > imageProperties.maxResourceSize) {
        throw std::runtime_error("Requested volume exceeds the Vulkan 3D image format limits");
    }

    const auto [bx, by, bz] = MipBricks::extentFor(dimensions);
    VkImageFormatProperties brickProperties{};
    checkVk(vkGetPhysicalDeviceImageFormatProperties(physicalDevice_, brickFormat, VK_IMAGE_TYPE_3D,
                                                    VK_IMAGE_TILING_OPTIMAL, volumeUsage, 0, &brickProperties),
            "R16G16_SINT 3D sampled/transfer-destination image support");
    if (bx > brickProperties.maxExtent.width || by > brickProperties.maxExtent.height ||
        bz > brickProperties.maxExtent.depth || uint64_t{bx} * by * bz * sizeof(MipBrick) > brickProperties.maxResourceSize) {
        throw std::runtime_error("Requested brick grid exceeds the Vulkan 3D image format limits");
    }
    createVolumeTexture(volume, extent, imageProperties.maxResourceSize, false);
    createVolumeTexture(volume, {bx, by, bz}, brickProperties.maxResourceSize, true);
}

void VulkanRenderer::createVolumeTexture(Volume& volume, VkExtent3D extent,
                                         VkDeviceSize maxResourceSize, bool bricks) {
    auto& texture = bricks ? volume.bricks : volume.voxels;
    const VkFormat format = bricks ? brickFormat : volumeFormat;
    const VkImageCreateInfo image{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_3D,
        .format = format,
        .extent = extent,
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = volumeUsage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    checkVk(vkCreateImage(device_, &image, nullptr, &texture.image), "vkCreateImage (volume texture)");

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
    if (!bricks) {
        for (uint32_t i = 0; i < physicalMemory.memoryHeapCount; ++i) {
            const auto& heap = physicalMemory.memoryHeaps[i];
            __android_log_print(ANDROID_LOG_INFO, logTag,
                                "DICOM image heap=%u heap_bytes=%" PRIu64 " device_local=%d image_heap=%d",
                                i, heap.size, (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0, i == imageHeap);
        }
    }
    if (requirements.size > maxResourceSize ||
        requirements.size > physicalMemory.memoryHeaps[imageHeap].size) {
        throw std::runtime_error("Requested volume allocation exceeds the Vulkan image or heap limit");
    }
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &texture.memory), "vkAllocateMemory (volume texture)");
    checkVk(vkBindImageMemory(device_, texture.image, texture.memory, 0), "vkBindImageMemory (volume texture)");
    texture.view = createImageView(texture.image, format, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_3D);
}

void VulkanRenderer::uploadVolume(Volume& volume, dicomnav::Extent3u dimensions,
                                  std::span<const int16_t> voxels, const VolumeUniform& uniform,
                                  const std::function<void(int)>& reportProgress) {
    const auto start = std::chrono::steady_clock::now();
    const auto [width, height, depth] = dimensions;
    const std::size_t sliceVoxels = static_cast<std::size_t>(width) * height;
    const VkDeviceSize sliceBytes = sliceVoxels * sizeof(int16_t);
    const auto [bx, by, bz] = MipBricks::extentFor(dimensions);
    std::array<StoredSampleWindow, viewerVesselPresets.size()> windows{};
    for (std::size_t i = 1; i < windows.size(); ++i) {
        if (!viewerVesselPresets[i].shaded) {
            windows[i] = {uniform.vesselPresets[i][0], uniform.vesselPresets[i][1]};
        }
    }
    MipBricks bricks(dimensions, windows);
    const VkDeviceSize brickBytes = bricks.data().size_bytes();
    const VkDeviceSize totalBytes = sliceBytes * depth + brickBytes;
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
    checkVk(vkCreateBuffer(device_, &buffer, nullptr, &staging.buffer), "vkCreateBuffer (volume staging)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, staging.buffer, &requirements);
    const VkMemoryAllocateInfo memory{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = requirements.size,
        .memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
    };
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &staging.memory), "vkAllocateMemory (volume staging)");
    checkVk(vkBindBufferMemory(device_, staging.buffer, staging.memory, 0), "vkBindBufferMemory (volume staging)");
    checkVk(vkMapMemory(device_, staging.memory, 0, stagingBytes, 0, &staging.mapped), "vkMapMemory (volume staging)");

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
    auto* mapped = static_cast<int16_t*>(staging.mapped);
    for (uint32_t z = 0; z < depth;) {
        const uint32_t sliceCount = std::min(batchDepth, depth - z);
        for (uint32_t i = 0; i < sliceCount; ++i) {
            const auto slice = voxels.subspan((z + i) * sliceVoxels, sliceVoxels);
            std::ranges::copy(slice, mapped + i * sliceVoxels);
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
        reportProgress(static_cast<int>(100.0 * (sliceBytes * z) / totalBytes));
    }
    std::memcpy(staging.mapped, bricks.data().data(), brickBytes);
    beginCommands();
    transition.srcAccessMask = 0;
    transition.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    transition.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    transition.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.image = volume.bricks.image;
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    const VkBufferImageCopy brickCopy{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {bx, by, bz},
    };
    vkCmdCopyBufferToImage(commands_, staging.buffer, volume.bricks.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &brickCopy);
    transition.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    transition.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    transition.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    submitCommands();
    reportProgress(100);
    const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - start;
    __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM image upload_ms=%.2f", elapsed.count());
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
    checkVk(vkCreateSampler(device_, &sampler, nullptr, &volumeSampler_), "vkCreateSampler (volume)");
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layout{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()),
        .pBindings = bindings.data(),
    };
    checkVk(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &volumeSetLayout_),
            "vkCreateDescriptorSetLayout (volume)");
    const std::array poolSizes{
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2},
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
    };
    const VkDescriptorPoolCreateInfo pool{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1,
        .poolSizeCount = static_cast<uint32_t>(poolSizes.size()),
        .pPoolSizes = poolSizes.data(),
    };
    checkVk(vkCreateDescriptorPool(device_, &pool, nullptr, &volumeDescriptorPool_),
            "vkCreateDescriptorPool (volume)");
    const VkDescriptorSetAllocateInfo allocate{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = volumeDescriptorPool_,
        .descriptorSetCount = 1,
        .pSetLayouts = &volumeSetLayout_,
    };
    checkVk(vkAllocateDescriptorSets(device_, &allocate, &volumeDescriptor_), "vkAllocateDescriptorSets (volume)");
}

void VulkanRenderer::writeVolumeDescriptors(const Volume& volume) {
    const std::array images{
        VkDescriptorImageInfo{volumeSampler_, volume.voxels.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        VkDescriptorImageInfo{volumeSampler_, volume.bricks.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    std::array<VkWriteDescriptorSet, 3> updates{};
    for (uint32_t i = 0; i < images.size(); ++i) {
        updates[i] = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = volumeDescriptor_,
            .dstBinding = i,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &images[i],
        };
    }
    const VkDescriptorBufferInfo uniform{volume.uniformBuffer, 0, sizeof(VolumeUniform)};
    updates[2] = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = volumeDescriptor_,
        .dstBinding = 2,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
        .pBufferInfo = &uniform,
    };
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(updates.size()), updates.data(), 0, nullptr);
}

}  // namespace dicomnav::xr
