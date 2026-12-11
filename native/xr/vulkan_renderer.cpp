#include "vulkan_renderer.hpp"

#include "dicom_bridge.hpp"
#include "mip_bricks.hpp"
#include "scene.hpp"
#include "volume.hpp"

#include <android/log.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <type_traits>

namespace dicomnav::xr {
namespace {

static_assert(sizeof(ColumnMajorMatrix) == 64);  // GLSL mat4 push constant

struct MeshDraw {
    ColumnMajorMatrix clipFromModel;
    std::array<float, 4> keyDirection;
    std::array<float, 4> fillDirection;
};
static_assert(sizeof(MeshDraw) == 96);

struct SliceSpace {};
struct LpsOffsetSpace {};

constexpr uint32_t timestampsPerEye = 2;
using DrawClock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

struct VolumeDraw {
    ColumnMajorMatrix clipFromModel;
    std::array<float, 3> eyeInVolumeMetres;
    float clipOffsetMetres;
    std::array<float, 3> extentMetres;
    int32_t mode;
    std::array<float, 3> voiMinimum;
    uint32_t hideTable;
    std::array<float, 3> voiMaximum;
    uint32_t displayValue;  // Vessel preset index for rays, or float visibility bits for skin.
};
static_assert(offsetof(VolumeDraw, clipOffsetMetres) == 76 && offsetof(VolumeDraw, mode) == 92 &&
              offsetof(VolumeDraw, voiMinimum) == 96 && offsetof(VolumeDraw, hideTable) == 108 &&
              offsetof(VolumeDraw, voiMaximum) == 112 && offsetof(VolumeDraw, displayValue) == 124 &&
              sizeof(VolumeDraw) == 128);

void addViewerButton(std::vector<Vertex>& vertices, ViewerButton button, bool selected, bool hovered,
                     std::string_view loadCaption, bool meshView,
                     bool hands = true, bool wrist = false) {
    const auto index = static_cast<std::size_t>(button);
    const auto bounds = wrist ? viewerWristButtons[index] : viewerButtons[index];
    if (bounds.width <= 0.0f) {
        return;
    }
    const float z = wrist ? viewerWristMenuZ : viewerButtonsZ;
    const auto border = hovered ? std::array{1.0f, 0.80f, 0.26f} :
        selected ? std::array{0.25f, 0.80f, 1.0f} : std::array{0.25f, 0.35f, 0.46f};
    const auto background = selected ? std::array{0.045f, 0.23f, 0.34f} : std::array{0.018f, 0.022f, 0.038f};
    const float inset = wrist ? 0.0015f : 0.003f;
    const float left = bounds.centerX - 0.5f * bounds.width;
    const float height = bounds.top - bounds.bottom;
    addRectangle(vertices, left, bounds.top, bounds.width, height, z, border);
    addRectangle(vertices, left + inset, bounds.top - inset, bounds.width - 2 * inset,
                 height - 2 * inset, z + 0.001f, background);
    const auto caption = [&]() -> std::string_view {
        switch (button) {
            case ViewerButton::Reset: return hands ? "RESET" : "B RESET";
            case ViewerButton::VoiOnly: return "VOI ONLY";
            case ViewerButton::Skin: return selected ? "SKIN ON" : "SKIN OFF";
            case ViewerButton::Vessels: return {};
            case ViewerButton::Move: return "MOVE";
            case ViewerButton::Hide: return "HUD OFF";
            case ViewerButton::Picker: return loadCaption;
            case ViewerButton::OpenHud: return "HUD ON";
            case ViewerButton::SwitchView: return meshView ? "VOLUME" : "MESH";
            case ViewerButton::PlaceOnTable: return "PLACE ON TABLE";
            case ViewerButton::ReverseOnTable: return "REVERSE";
            case ViewerButton::ConfirmOnTable: return "CONFIRM";
            case ViewerButton::ManualPlacement: return "MANUAL";
            case ViewerButton::ToggleSpeed: return selected ? "SPEED ON" : "SPEED OFF";
            case ViewerButton::Quit: return "QUIT";
        }
        return {};
    }();
    if (!caption.empty()) {
        const float pixel = wrist ? std::min(0.0035f, (bounds.width - 0.008f) / (4 * caption.size() - 1)) :
            0.0065f;
        addStatusLine(vertices, caption, (bounds.top + bounds.bottom + 5 * pixel) / 2,
                      {0.95f, 0.96f, 1.0f}, bounds.centerX, z + 0.002f, pixel);
    }
}

void addVoiFrame(std::vector<Vertex>& vertices) {
    constexpr float halfWidth = 0.006f;
    constexpr std::array color{0.25f, 0.80f, 1.0f};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        for (const float sideA : {0.0f, 1.0f}) {
            for (const float sideB : {0.0f, 1.0f}) {
                std::array<float, 3> lo{}, hi{};
                lo[axis] = -halfWidth;
                hi[axis] = 1.0f + halfWidth;
                lo[(axis + 1) % 3] = sideA - halfWidth;
                hi[(axis + 1) % 3] = sideA + halfWidth;
                lo[(axis + 2) % 3] = sideB - halfWidth;
                hi[(axis + 2) % 3] = sideB + halfWidth;
                addBox(vertices, {lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}, color);
            }
        }
    }
}

constexpr XrVector3f benchmarkVolumeCenter{-0.41f, 0.06f, -1.45f};

Transform<LocalSpace, VolumeSpace> placeDicomVolume(const dicomnav::DicomSeriesGeometry& geometry,
                                                   XrVector3f center) {
    // Preserve the historical standing-volume orientation used for offscreen comparisons.
    const auto directionInXr = [](dicomnav::DicomLpsDirection direction) {
        return std::array{static_cast<float>(-direction.x), static_cast<float>(direction.z),
                          static_cast<float>(direction.y)};
    };
    const auto x = directionInXr(geometry.column_direction);
    const auto y = directionInXr(geometry.row_direction);
    const auto z = directionInXr(geometry.slice_direction);
    return {{
        x[0], x[1], x[2], 0,
        y[0], y[1], y[2], 0,
        z[0], z[1], z[2], 0,
        center.x, center.y, center.z, 1,
    }};
}

template <typename To, typename From>
Transform<From, To> inverseVolumePose(Transform<To, From> pose) {
    // The rendered basis can include uniform zoom and the accepted DICOM
    // direction cosines can differ from an exactly orthonormal basis.
    const auto& m = pose.matrix;
    const auto crossColumns = [&m](int colA, int colB) {
        return std::array{m[colA + 1] * m[colB + 2] - m[colA + 2] * m[colB + 1],
                          m[colA + 2] * m[colB] - m[colA] * m[colB + 2],
                          m[colA] * m[colB + 1] - m[colA + 1] * m[colB]};
    };
    const std::array inverseRows{crossColumns(4, 8), crossColumns(8, 0), crossColumns(0, 4)};
    const auto& x = inverseRows[0];
    const float determinant = m[0] * x[0] + m[1] * x[1] + m[2] * x[2];
    ColumnMajorMatrix inverse{};
    inverse[15] = 1;
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const float factor = inverseRows[row][column] / determinant;
            inverse[4 * column + row] = factor;
            inverse[12 + row] -= factor * m[12 + column];
        }
    }
    return {inverse};
}

Transform<VolumeSpace, VolumeSpace> volumeFromMesh(const dicomnav::DicomSeriesGeometry& geometry,
                                                  dicomnav::DicomLpsMillimeters meshCenter) {
    const auto& [width, height, depth] = geometry.dimensions;
    const auto first = geometry.first_voxel_center;
    const auto last = geometry.voxel_center_mm(width - 1, height - 1, depth - 1);
    const auto metres = [](double mm) { return static_cast<float>(mm / millimetresPerMetre); };
    const auto& x = geometry.column_direction;
    const auto& y = geometry.row_direction;
    const auto& z = geometry.slice_direction;
    const Transform<LpsOffsetSpace, VolumeSpace> lpsFromVolume{{
        static_cast<float>(x.x), static_cast<float>(x.y), static_cast<float>(x.z), 0,
        static_cast<float>(y.x), static_cast<float>(y.y), static_cast<float>(y.z), 0,
        static_cast<float>(z.x), static_cast<float>(z.y), static_cast<float>(z.z), 0,
        0, 0, 0, 1,
    }};
    // PLY inspection axes are patient left, superior and anterior.
    const Transform<LpsOffsetSpace, VolumeSpace> lpsFromMesh{{
        1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0,
        metres(meshCenter.x - 0.5 * (first.x + last.x)),
        metres(meshCenter.y - 0.5 * (first.y + last.y)),
        metres(meshCenter.z - 0.5 * (first.z + last.z)), 1,
    }};
    return multiply(inverseVolumePose(lpsFromVolume), lpsFromMesh);
}

struct SlicePanel {
    std::string_view label;
    float x;
    float y;
};
constexpr float sliceZ = -1.45f;
constexpr std::array slicePanels{
    SlicePanel{"XY SLICE", 0.23f, -0.34f},
    SlicePanel{"XZ SLICE", 0.04f, 0.12f},
    SlicePanel{"YZ SLICE", 0.43f, 0.12f},
};

void addViewerDirectionArrow(std::vector<Vertex>& vertices) {
    const auto addArrow = [&](float radius, float z, const std::array<float, 3>& color) {
        const float shaftTop = 0.25f * radius;
        const float shoulder = 0.05f * radius;
        const float shaftBack = -0.96f * radius;
        addRectangle(vertices, shaftBack, shaftTop, shoulder - shaftBack, 2 * shaftTop, z, color);
        vertices.insert(vertices.end(), {
            {{shoulder, -0.73f * radius, z}, color}, {{radius, 0, z}, color},
            {{shoulder, 0.73f * radius, z}, color},
        });
    };
    addArrow(directionArrowRadiusMetres, 0, {0.028f, 0.032f, 0.049f});
    addArrow(0.79f * directionArrowRadiusMetres, 0.002f, {1.0f, 0.83f, 0.28f});
}

std::string_view dicomStatusLabel(DicomImportStatus status) {
    switch (status) {
        case DicomImportStatus::Idle: return {};
        case DicomImportStatus::Selecting: return "DICOM PICKER OPEN";
        case DicomImportStatus::Staging: return "PREPARING CT FILES";
        case DicomImportStatus::PickerFailed: return "DICOM PICKER FAILED";
        case DicomImportStatus::StageFailed: return "DICOM STAGING FAILED";
        case DicomImportStatus::Decoding: return "DECODING DICOM";
        case DicomImportStatus::PreparingTable: return "PREPARING TABLE";
        case DicomImportStatus::Reducing: return "REDUCING DICOM";
        case DicomImportStatus::AwaitingUpload: return "CT UPLOAD PENDING";
        case DicomImportStatus::Uploading: return "UPLOADING CT";
        case DicomImportStatus::AwaitingPlacement: return "WAITING FOR HEAD TRACKING";
        case DicomImportStatus::DecodeFailed: return "DICOM DECODE FAILED";
        case DicomImportStatus::UploadFailed: return "CT UPLOAD FAILED";
        case DicomImportStatus::PickerUnavailable: return "PICKER UNAVAILABLE";
        case DicomImportStatus::VerifyingPackage: return "VERIFYING CT PACKAGE";
        case DicomImportStatus::PackageInvalid: return "CT PACKAGE INVALID";
        case DicomImportStatus::PackageStorageFailed: return "CT PACKAGE STORAGE FAILED";
        case DicomImportStatus::SpeedProfileFailed: return "SPEED CHANGE FAILED";
    }
    return {};
}

std::string_view meshStatusLabel(MeshViewStatus status) {
    switch (status) {
        case MeshViewStatus::Empty: return "SEND AN APPROVED MESH FROM MLX DCM";
        case MeshViewStatus::Active: return {};
        case MeshViewStatus::Invalid: return "MESH PLY INVALID";
        case MeshViewStatus::UploadFailed: return "MESH GPU UPLOAD FAILED";
        case MeshViewStatus::StorageFailed: return "MESH STORAGE FAILED";
    }
    return {};
}

Transform<LocalSpace, SliceSpace> localFromSlice(const SlicePanel& panel) {
    return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, panel.x, panel.y, sliceZ, 1}};
}

constexpr VkShaderStageFlags volumeStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

std::vector<uint32_t> readShaderAsset(AAssetManager* assets, const char* path) {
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
    if (AAsset_read(asset.get(), words.data(), static_cast<std::size_t>(size)) != size) {
        throw std::runtime_error(std::string("Invalid SPIR-V asset: ") + path);
    }
    return words;
}

VkShaderModule createShaderModule(VkDevice device, std::span<const uint32_t> words, const char* path) {
    if (words.empty() || words.front() != 0x07230203u) {
        throw std::runtime_error(std::string("Invalid SPIR-V module: ") + path);
    }
    VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = words.size_bytes();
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
        vkDestroyPipeline(device_, envelopePipeline_, nullptr);
        vkDestroyPipeline(device_, vesselPipeline_, nullptr);
        vkDestroyPipeline(device_, shadedVesselPipeline_, nullptr);
        vkDestroyPipeline(device_, volumePipeline_, nullptr);
        vkDestroyPipelineLayout(device_, volumePipelineLayout_, nullptr);
        vkDestroyDescriptorPool(device_, volumeDescriptorPool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, volumeSetLayout_, nullptr);
        vkDestroySampler(device_, volumeSampler_, nullptr);
        volume_.reset();
        mesh_.reset();
        meshGeometry_.reset();
        geometry_.reset();
        vkDestroyPipeline(device_, meshPipeline_, nullptr);
        vkDestroyPipelineLayout(device_, meshPipelineLayout_, nullptr);
        vkDestroyPipeline(device_, pipeline_, nullptr);
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        vkDestroyRenderPass(device_, renderPass_, nullptr);
        vkDestroyFence(device_, renderFinished_, nullptr);
        vkDestroyCommandPool(device_, commandPool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
    }
}

void VulkanRenderer::selectGraphicsQueue(const VkPhysicalDeviceProperties& deviceProperties) {
    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, families.data());
    const auto graphicsFamily = std::find_if(families.begin(), families.end(), [](const auto& family) {
        return family.queueCount != 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    });
    if (graphicsFamily == families.end()) {
        throw std::runtime_error("Vulkan device has no graphics queue");
    }
    queueFamily_ = static_cast<uint32_t>(graphicsFamily - families.begin());
    timestampBits_ = graphicsFamily->timestampValidBits;
    timestampPeriodNs_ = deviceProperties.limits.timestampPeriod;
}

void VulkanRenderer::createCommandResources() {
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

bool VulkanRenderer::supportsColorFormat(VkFormat format, bool requireBlend) const {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, format, &properties);
    VkFormatFeatureFlags required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    if (requireBlend) {
        required |= VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
    }
    return (properties.optimalTilingFeatures & required) == required;
}

void VulkanRenderer::createScene(VkFormat colorFormat, AAssetManager* assets,
                                 SceneMode mode, VolumeRenderOptions options, bool measureGpu) {
    createScene(colorFormat, [assets](const char* path) { return readShaderAsset(assets, path); },
                mode, options, measureGpu);
}

void VulkanRenderer::createScene(VkFormat colorFormat, const ShaderReader& readShader,
                                 SceneMode mode, VolumeRenderOptions options, bool measureGpu) {
    colorFormat_ = colorFormat;
    sceneMode_ = mode;
    volumeOptions_ = options;
    if (options.meshBenchmark) {
        viewerMode_ = ViewerMode::Mesh;
        meshHudVisible_ = options.meshLodMode == MeshLodMode::Adaptive;
    }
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
    if ((mode == SceneMode::DicomViewer && !options.meshBenchmark) || mode == SceneMode::OffscreenBenchmark) {
        createVolumeDescriptors();
    }
    if (measureGpu) {
        if (timestampBits_ != 0) {
            const VkQueryPoolCreateInfo queries{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = timestampsPerEye * eyeCount,
            };
            checkVk(vkCreateQueryPool(device_, &queries, nullptr, &timestampQueries_),
                    "vkCreateQueryPool (timestamps)");
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "M2 GPU timestamp bits=%u period_ns=%.3f",
                            timestampBits_, timestampPeriodNs_);
    }
    createPipeline(readShader);
    if (!options.meshBenchmark) {
        geometry_ = createGeometry(volume_.get(), dicomImportStatus_);
    }
}

void VulkanRenderer::setDicomImportStatus(DicomImportStatus status, int progressPercent, bool speedTransition) {
    if (status == dicomImportStatus_ && progressPercent == dicomProgressPercent_ &&
        speedTransition == speedTransition_) {
        return;
    }
    if (dicomImportInProgress(status) && (!showingMesh() || speedTransition)) {
        if (!speedTransition) {
            leaveRoomTable();
        }
        cancelViewerInteraction();
    }
    try {
        auto volumeHud = createGeometry(volume_.get(), status, progressPercent, {}, speedTransition);
        if (hasPair() && (speedTransition || speedTransition_ || status == DicomImportStatus::SpeedProfileFailed ||
                         dicomImportStatus_ == DicomImportStatus::SpeedProfileFailed)) {
            meshGeometry_ = createGeometry(nullptr, status, progressPercent, meshViewStatus_, speedTransition);
        }
        geometry_ = std::move(volumeHud);
        dicomImportStatus_ = status;
        dicomProgressPercent_ = progressPercent;
        speedTransition_ = speedTransition;
    } catch (const std::exception&) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM scene status update failed");
    }
}

VulkanRenderer::ViewerModel* VulkanRenderer::viewerModel() {
    return showingMesh() ? static_cast<ViewerModel*>(mesh_.get()) : volume_.get();
}

const VulkanRenderer::ViewerModel* VulkanRenderer::viewerModel() const {
    return showingMesh() ? static_cast<const ViewerModel*>(mesh_.get()) : volume_.get();
}

VulkanRenderer::ViewerPlacement& VulkanRenderer::viewerPlacement() {
    return showingMesh() && !hasPair() ? meshPlacement_ : volumePlacement_;
}

const VulkanRenderer::ViewerPlacement& VulkanRenderer::viewerPlacement() const {
    return showingMesh() && !hasPair() ? meshPlacement_ : volumePlacement_;
}

ViewerVoi* VulkanRenderer::activeVoi() {
    return !showingMesh() && volume_ && volume_->voi ? &*volume_->voi : nullptr;
}

void VulkanRenderer::updateViewerModelPose(ViewerModel& model, const ViewerPlacement& placement) const {
    if (!placement.localFromTable) {
        return;
    }
    auto& canonical = hasPair() && &model == mesh_.get() ? *volume_ : model;
    const auto localFromDisplayTable = viewerDisplayTable(*placement.localFromTable, placement.zoom);
    const auto displayTable = viewerRotatedTable(canonical.table, placement.rotation);
    canonical.localFromVolume = multiply(localFromDisplayTable, displayTable.tableFromVolume);
    canonical.volumeFromLocal = inverseVolumePose(canonical.localFromVolume);
    if (hasPair() && &canonical == volume_.get()) {
        mesh_->localFromVolume = multiply(volume_->localFromVolume, *mesh_->volumeFromMesh);
        mesh_->volumeFromLocal = inverseVolumePose(mesh_->localFromVolume);
    }
}

bool VulkanRenderer::locateViewerTable(const XrPosef& headInLocalSpace) {
    if (sceneMode_ != SceneMode::DicomViewer) {
        return false;
    }
    const auto head = localFromHead(headInLocalSpace);
    if (mesh_ && showingMesh() && !hasPair() && !meshPlacement_.localFromTable) {
        meshPlacement_.localFromTable = viewerTablePose(head, mesh_->table, mesh_->extentMetres, meshPlacement_.zoom);
        if (volumeOptions_.meshBenchmark && meshPlacement_.localFromTable) {
            auto& anchor = meshPlacement_.localFromTable->matrix;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                anchor[12 + axis] = head.matrix[12 + axis] - viewerFootDistanceMetres * head.matrix[8 + axis];
            }
        }
        updateViewerModelPose(*mesh_, meshPlacement_);
    }
    if (!volume_ || volumePlacement_.localFromTable || placementBeforeRoom_) {
        return false;
    }
    volumePlacement_.localFromTable = viewerTablePose(head, volume_->table, volume_->extentMetres,
                                                     volumePlacement_.zoom);
    if (!volumePlacement_.localFromTable) {
        return false;
    }
    updateViewerModelPose(*volume_, volumePlacement_);
    if (dicomImportStatus_ == DicomImportStatus::AwaitingPlacement) {
        setDicomImportStatus(DicomImportStatus::Idle);
        __android_log_print(ANDROID_LOG_INFO, logTag, "M3 unregistered DICOM volume ready");
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "M3 viewer table anchored in LOCAL");
    return true;
}

ViewerHud VulkanRenderer::viewerHud() const {
    const bool placed = viewerModel() && viewerPlacement().localFromTable;
    return {
        .visible = viewerHudVisible(),
        .hands = viewerHandControls_,
        .volumePlaced = placed,
        .skinAvailable = placed && !showingMesh() && volume_->envelopeSurface.has_value(),
        .voiAvailable = placed && !showingMesh() && volume_->voi.has_value(),
        .pickerAvailable = !showingMesh() && viewerPickerAvailable_,
        .menuHandleVisible = viewerHandMenuVisible_,
        .meshView = showingMesh(),
        .canSwitchView = hasPair(),
        .canPlaceOnTable = placed && roomTableEligible() && roomTableStatus_ != RoomTableStatus::Unsupported,
        .choosingTable = placementBeforeRoom_ && (!roomTableSelection_ || !roomTableSelection_->confirmed),
        .canConfirmTable = roomTableSelection_ && !roomTableSelection_->confirmed && roomTableVisual_,
        .attachedToTable = roomTableSelection_ && roomTableSelection_->confirmed,
        .canToggleSpeed = hasPair() && speedAvailable_ && placed && !placementBeforeRoom_ &&
            !dicomImportInProgress(dicomImportStatus_),
    };
}

bool VulkanRenderer::viewerImportBlockingControls() const {
    return (!showingMesh() || speedTransition_) && dicomImportInProgress(dicomImportStatus_);
}

bool VulkanRenderer::roomTableEligible() const {
    return sceneMode_ == SceneMode::DicomViewer && !showingMesh() && volume_ && volume_->roomFootprint;
}

void VulkanRenderer::setRoomTables(RoomTableStatus status, std::span<const RoomTable> tables) {
    roomTableStatus_ = status;
    if (!placementBeforeRoom_) {
        return;
    }
    roomTables_.assign(tables.begin(), tables.end());
    refreshRoomTable();
}

void VulkanRenderer::showRoomTable(const RoomTable& table, RoomTablePreview preview) {
    preview.localFromTable = multiply(table.localFromSurface, preview.surfaceFromTable);
    if (volume_->roomPhantom) {
        volumePlacement_ = {preview.localFromTable, viewerDefaultRotation, placementBeforeRoom_->zoom, true};
        updateViewerModelPose(*volume_, volumePlacement_);
    }
    roomTableVisual_ = RoomTableVisual{table, preview};
}

void VulkanRenderer::refreshRoomTable() {
    const bool hadPlacement = volumePlacement_.localFromTable.has_value();
    roomTableVisual_.reset();
    volumePlacement_.localFromTable.reset();
    if (roomTableSelection_ && roomTableStatus_ == RoomTableStatus::Ready) {
        const auto& selection = *roomTableSelection_;
        const auto table = std::ranges::find(roomTables_, selection.id, &RoomTable::id);
        if (table != roomTables_.end()) {
            showRoomTable(*table, selection.orientations[selection.reversed]);
        }
    }
    if (hadPlacement && !volumePlacement_.localFromTable && roomTableSelection_) {
        cancelViewerInteraction();
    }
}

void VulkanRenderer::leaveRoomTable(bool keepPlacement) {
    if (!placementBeforeRoom_) {
        return;
    }
    if (!keepPlacement) {
        volumePlacement_ = *placementBeforeRoom_;
    }
    placementBeforeRoom_.reset();
    roomTableSelection_.reset();
    roomTableVisual_.reset();
    roomTables_.clear();
    roomTableRequest_ = RoomTableRequest::Stop;
    if (volume_) {
        updateViewerModelPose(*volume_, volumePlacement_);
    }
    cancelViewerInteraction();
}

std::optional<VulkanRenderer::RoomFeedback> VulkanRenderer::roomFeedback() const {
    if (!placementBeforeRoom_) {
        return std::nullopt;
    }
    if (roomTableSelection_ && roomTableStatus_ != RoomTableStatus::Unsupported) {
        if (!roomTableVisual_) {
            return RoomFeedback::TrackingLost;
        }
        if (roomTableSelection_->confirmed) {
            return std::nullopt;
        }
    }
    switch (roomTableStatus_) {
        case RoomTableStatus::Unsupported: return RoomFeedback::Passthrough;
        case RoomTableStatus::Idle:
        case RoomTableStatus::Loading: return RoomFeedback::Loading;
        case RoomTableStatus::Permission: return RoomFeedback::Permission;
        case RoomTableStatus::PermissionDenied: return RoomFeedback::PermissionDenied;
        case RoomTableStatus::NoRoom: return RoomFeedback::NoRoom;
        case RoomTableStatus::RoomUnclear: return RoomFeedback::RoomUnclear;
        case RoomTableStatus::NoTables: return RoomFeedback::NoTables;
        case RoomTableStatus::Failed: return RoomFeedback::Failed;
        case RoomTableStatus::TableUntracked: return RoomFeedback::TrackingLost;
        case RoomTableStatus::Ready:
            if (!roomTableVisual_) {
                return RoomFeedback::AimAtTable;
            }
            if (roomTableVisual_->preview.overhang) {
                return RoomFeedback::Overhang;
            }
            return roomTableSelection_ ? RoomFeedback::Confirm : RoomFeedback::PickTable;
    }
    return std::nullopt;
}

void VulkanRenderer::adjustViewerPose(const XrPosef& headInLocalSpace, ViewerTableInput input,
                                      ViewerControllerInputs controllers, bool cycleVessels, bool resetPlacement,
                                      std::chrono::duration<float> framePeriod) {
    if (sceneMode_ != SceneMode::DicomViewer || viewerImportBlockingControls()) {
        return;
    }
    const auto head = localFromHead(headInLocalSpace);
    if (placementBeforeRoom_ && resetPlacement) {
        leaveRoomTable();
        return;
    }
    const auto headFromLocal = inverseRigid(head);
    auto& placement = viewerPlacement();
    auto* model = viewerModel();
    const auto hud = viewerHud();
    std::optional<ViewerButton> selected;
    for (std::size_t hand = 0; hand < controllers.size(); ++hand) {
        auto& controller = controllers[hand];
        std::optional<ViewerButtonHit> hit;
        viewerAims_[hand].reset();
        if (controller.aim) {
            hit = viewerButtonHit(multiply(headFromLocal, *controller.aim), hud);
            viewerAims_[hand] = ViewerAim{*controller.aim, hit};
            if (hit) {
                controller.aim.reset();
            }
        }
        const auto click = viewerButtonTriggers_[hand].update(controller.trigger, hit);
        if (!selected) {
            selected = click;
        }
    }
    if (selected == ViewerButton::SwitchView || selected == ViewerButton::Quit) {
        applyViewerButton(*selected, head);
        return;
    }
    if (hud.choosingTable || !placement.localFromTable || !model) {
        return;
    }
    if (resetPlacement) {
        resetViewerPlacement(head);
        return;
    }
    if (selected == ViewerButton::Reset) {
        applyViewerButton(*selected, head);
        return;
    }
    if (cycleVessels && !showingMesh()) {
        viewerVesselPreset_ = (viewerVesselPreset_ + 1) % viewerVesselPresets.size();
    }
    if (selected && applyViewerButton(*selected, head)) {
        return;
    }
    if (!placementBeforeRoom_ && viewerVolumeGrab_.update(controllers, *placement.localFromTable, placement.rotation)) {
        viewerVoiGrab_ = {};
        voiFrameStyle_ = VoiFrameStyle::Idle;
        updateViewerModelPose(*model, placement);
        return;
    }
    if (auto* voi = activeVoi()) {
        const auto displayTable = viewerRotatedTable(model->table, placement.rotation);
        voiFrameStyle_ = viewerVoiGrab_.update(*voi, controllers, model->localFromVolume,
                                              model->volumeFromLocal, model->extentMetres);
        if (voiFrameStyle_ == VoiFrameStyle::Held) {
            return;
        }
        const auto trigger = controllers.front().trigger.value_or(0.0f);
        const auto& aim = viewerAims_.front();
        if (trigger >= 0.5f && !viewerButtonTriggers_.front().captured() && (!aim || !aim->button)) {
            voi->move(displayTable, model->extentMetres, input, framePeriod);
            return;
        }
    }
    if (placementBeforeRoom_) {
        return;
    }
    const float zoom = adjustViewerZoom(placement.zoom, input.zoomY, framePeriod);
    const bool poseChanged = adjustViewerTable(*placement.localFromTable, head, input, framePeriod);
    if (poseChanged || zoom != placement.zoom) {
        placement.zoom = zoom;
        updateViewerModelPose(*model, placement);
    }
}

ViewerHandRequests VulkanRenderer::adjustViewerHands(const XrPosef& headInLocalSpace, const ViewerHandInputs& hands,
                                                     bool pickerAvailable, std::chrono::nanoseconds displayTime) {
    if (sceneMode_ != SceneMode::DicomViewer) {
        return {};
    }
    const auto shortcuts = viewerHandInteraction_.updateShortcuts(hands);
    if (shortcuts.togglePassthrough) {
        cancelViewerInteraction();
        return {.togglePassthrough = true};
    }
    if (viewerImportBlockingControls()) {
        return {};
    }
    const auto head = localFromHead(headInLocalSpace);
    const auto headFromLocal = inverseRigid(head);
    viewerPickerAvailable_ = pickerAvailable;
    if (shortcuts.toggleHud) {
        toggleViewerHud();
    }
    localFromWristMenu_ = viewerWristMenuGesture_.update(hands[1], head, displayTime, viewerHandInteraction_.grabbing());
    if (!viewerHudVisible() && !localFromWristMenu_) {
        auto legacyHands = hands;
        if (hands[1].wristInLocalMetres) {
            legacyHands[1] = {};
        }
        viewerHandMenuVisible_ = viewerHandMenuGesture_.update(legacyHands, displayTime);
    } else {
        viewerHandMenuGesture_ = {};
        viewerHandMenuVisible_ = false;
    }
    const auto hud = viewerHud();
    if (shortcuts.toggleSkin && hud.skinAvailable) {
        applyViewerButton(ViewerButton::Skin, head);
    }
    auto& placement = viewerPlacement();
    auto* model = viewerModel();
    auto* voi = activeVoi();
    std::array<ViewerHandTarget, 2> targets{};
    const RoomTable* aimedTable = nullptr;
    viewerAims_ = {};
    for (std::size_t hand = 0; hand < hands.size(); ++hand) {
        const auto& aim = hands[hand].aim;
        if (!aim || (localFromWristMenu_ && hand != 0)) {
            continue;
        }
        auto& target = targets[hand];
        if (localFromWristMenu_) {
            target.button = viewerWristButtonHit(multiply(inverseRigid(*localFromWristMenu_), *aim), hud);
        } else {
            target.button = viewerButtonHit(multiply(headFromLocal, *aim), hud);
        }
        if (hud.choosingTable && hand == 0 && !localFromWristMenu_ && !target.button && !roomTableSelection_ &&
            roomTableStatus_ == RoomTableStatus::Ready) {
            for (const auto& table : roomTables_) {
                if (const auto distance = roomTableAimDistance(table, *aim);
                    distance && *distance < target.roomTableDistance.value_or(viewerAimRangeMetres)) {
                    target.roomTableDistance = distance;
                    aimedTable = &table;
                }
            }
        }
        if (!hud.choosingTable && hud.volumePlaced && !localFromWristMenu_ && !target.button) {
            const auto volumeFromAim = multiply(model->volumeFromLocal, *aim);
            if (!placementBeforeRoom_) {
                target.volumeDistance = viewerBoundsAimDistance(volumeFromAim, model->extentMetres, {});
            }
            if (voi) {
                target.voiDistance = voi->aimDistance(volumeFromAim, model->extentMetres);
            }
        }
        const auto distance = target.button ? std::optional{target.button->distanceMetres} :
            target.roomTableDistance ? target.roomTableDistance :
            target.voiDistance ? target.voiDistance : target.volumeDistance;
        viewerAims_[hand] = ViewerAim{*aim, target.button, distance};
    }

    std::optional<ViewerHandScene> scene;
    if (hud.volumePlaced && !hud.choosingTable) {
        const auto& pivot = hasPair() ? volume_->localFromVolume : model->localFromVolume;
        scene.emplace(ViewerHandScene{*placement.localFromTable, placement.rotation, placement.zoom,
                                      pivot, model->volumeFromLocal, model->extentMetres,
                                      voi, !showingMesh(), hud.canSwitchView});
    }
    const auto update = viewerHandInteraction_.update(hands, targets, scene ? &*scene : nullptr,
                                                       localFromWristMenu_.has_value());
    voiFrameStyle_ = update.voiFrameStyle;
    if (update.placementChanged) {
        updateViewerModelPose(*model, placement);
    }
    if (aimedTable) {
        const auto preview = [&](bool reversed) {
            return roomTablePreview(*aimedTable, head, volume_->roomSupportY, *volume_->roomFootprint,
                                    reversed, placementBeforeRoom_->zoom);
        };
        auto normal = preview(false);
        if (update.roomTableSelected) {
            roomTableSelection_ = RoomTableSelection{aimedTable->id, {normal, preview(true)}};
        }
        showRoomTable(*aimedTable, normal);
    }
    if (!update.button) {
        return {};
    }
    switch (*update.button) {
        case ViewerButton::Picker:
            return {.openPicker = true};
        case ViewerButton::Hide:
            viewerHandInteraction_ = {};
            [[fallthrough]];
        case ViewerButton::OpenHud:
            toggleViewerHud();
            viewerHandMenuGesture_ = {};
            viewerHandMenuVisible_ = false;
            break;
        case ViewerButton::Move:
            viewerHandInteraction_.toggleMove();
            break;
        case ViewerButton::Vessels:
            viewerVesselPreset_ = (viewerVesselPreset_ + 1) % viewerVesselPresets.size();
            break;
        default:
            applyViewerButton(*update.button, head);
            break;
    }
    return {};
}

bool VulkanRenderer::applyViewerButton(ViewerButton button, const Transform<LocalSpace, HeadSpace>& head) {
    switch (button) {
        case ViewerButton::Quit:
            viewerQuitRequested_ = true;
            cancelViewerInteraction();
            return true;
        case ViewerButton::PlaceOnTable:
            placementBeforeRoom_ = volumePlacement_;
            volumePlacement_.localFromTable.reset();
            roomTableRequest_ = RoomTableRequest::Start;
            cancelViewerInteraction();
            return true;
        case ViewerButton::ReverseOnTable:
            if (roomTableSelection_ && roomTableVisual_) {
                roomTableSelection_->reversed = !roomTableSelection_->reversed;
                refreshRoomTable();
            }
            return true;
        case ViewerButton::ConfirmOnTable:
            if (roomTableSelection_ && roomTableVisual_) {
                if (volume_->roomPhantom) {
                    roomTableSelection_->confirmed = true;
                    cancelViewerInteraction();
                } else {
                    // Adopt the confirmed pose in LOCAL and release the room anchors.
                    volumePlacement_ = {roomTableVisual_->preview.localFromTable, viewerDefaultRotation,
                                        placementBeforeRoom_->zoom, true};
                    leaveRoomTable(true);
                }
            }
            return true;
        case ViewerButton::ManualPlacement:
            leaveRoomTable();
            return true;
        case ViewerButton::SwitchView:
            viewerModeRequest_ = showingMesh() ? ViewerMode::Volume : ViewerMode::Mesh;
            return true;
        case ViewerButton::ToggleSpeed:
            speedModeRequested_ = true;
            return true;
        case ViewerButton::Reset:
            resetViewerPlacement(head);
            return true;
        case ViewerButton::Skin:
            viewerSkinEnabled_ = !viewerSkinEnabled_;
            break;
        case ViewerButton::VoiOnly: {
            const auto placement = viewerVoiTablePose(head, volume_->table, *volume_->voi, volume_->extentMetres);
            if (placement) {
                volumePlacement_ = {*placement, viewerVoiUprightRotation, viewerVoiOnlyZoom};
                viewerSkinEnabled_ = false;
                viewerVolumeGrab_ = {};
                viewerVoiGrab_ = {};
                viewerHandInteraction_ = {};
                voiFrameStyle_ = VoiFrameStyle::Idle;
                updateViewerModelPose(*volume_, volumePlacement_);
            }
            return true;
        }
        default:
            break;
    }
    return false;
}

void VulkanRenderer::resetViewerPlacement(const Transform<LocalSpace, HeadSpace>& head) {
    auto* model = viewerModel();
    const auto& canonical = hasPair() ? *volume_ : *model;
    const auto anchor = viewerTablePose(head, canonical.table, canonical.extentMetres);
    if (!anchor) {
        return;
    }
    viewerPlacement() = {*anchor};
    cancelViewerInteraction();
    if (!showingMesh()) {
        viewerVesselPreset_ = 0;
        viewerSkinEnabled_ = true;
        if (volume_->voi) {
            const auto [width, height, depth] = volume_->voi->dimensions;
            volume_->voi = makeViewerVoi({width, height, depth}, volume_->extentMetres);
        }
    }
    updateViewerModelPose(*model, viewerPlacement());
    __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer placement reset");
}

void VulkanRenderer::cancelViewerInteraction() {
    viewerAims_ = {};
    viewerButtonTriggers_ = {};
    viewerVolumeGrab_ = {};
    viewerVoiGrab_ = {};
    viewerHandInteraction_ = {};
    viewerHandMenuGesture_ = {};
    viewerWristMenuGesture_ = {};
    localFromWristMenu_.reset();
    viewerHandMenuVisible_ = false;
    voiFrameStyle_ = VoiFrameStyle::Idle;
}

void VulkanRenderer::changeViewerLocalSpace(std::optional<XrPosef> localInPreviousSpace) {
    cancelViewerInteraction();
    if (placementBeforeRoom_) {
        roomTableVisual_.reset();
        roomTables_.clear();
        volumePlacement_.localFromTable.reset();
    }
    if (!localInPreviousSpace) {
        if (placementBeforeRoom_) {
            placementBeforeRoom_->localFromTable.reset();
            placementBeforeRoom_->placedOnPhysicalTable = false;
        }
        volumePlacement_.localFromTable.reset();
        volumePlacement_.placedOnPhysicalTable = false;
        meshPlacement_.localFromTable.reset();
        return;
    }
    const Transform<LocalSpace, LocalSpace> previousFromLocal{detail::matrixFromPose(*localInPreviousSpace)};
    const auto localFromPrevious = inverseRigid(previousFromLocal);
    if (placementBeforeRoom_ && placementBeforeRoom_->localFromTable) {
        auto& manual = placementBeforeRoom_->localFromTable;
        manual = multiply(localFromPrevious, *manual);
    }
    if (mesh_ && meshPlacement_.localFromTable) {
        meshPlacement_.localFromTable = multiply(localFromPrevious, *meshPlacement_.localFromTable);
        updateViewerModelPose(*mesh_, meshPlacement_);
    }
    if (volume_ && volumePlacement_.localFromTable) {
        volumePlacement_.localFromTable = multiply(localFromPrevious, *volumePlacement_.localFromTable);
        updateViewerModelPose(*volume_, volumePlacement_);
    }
}

VulkanRenderer::Mesh::~Mesh() {
    vkDestroyBuffer(device, buffer, nullptr);
    vkFreeMemory(device, memory, nullptr);
}

std::unique_ptr<VulkanRenderer::Mesh> VulkanRenderer::prepareMesh(const MeshInspectionGeometry& source) {
    const auto vertices = std::as_bytes(std::span(source.vertices));
    const auto indices = std::as_bytes(std::span(source.indices));
    if (meshPipeline_ == VK_NULL_HANDLE || vertices.empty() || indices.empty()) {
        throw std::runtime_error("The mesh viewer could not prepare its geometry.");
    }
    const auto upload = [&](std::span<const ReducedMeshIndices> levels) {
        auto candidate = std::make_unique<Mesh>(device_);
        candidate->indexOffset = vertices.size();
        candidate->lods[0].indexCount = static_cast<uint32_t>(source.indices.size());
        candidate->table.tableFromVolume = {viewerDefaultRotation.matrix};
        std::copy(source.extentMetres.begin(), source.extentMetres.end(), candidate->extentMetres.begin());
        auto totalIndices = candidate->lods[0].indexCount;
        for (std::size_t level = 1; level < levels.size(); ++level) {
            const auto count = static_cast<uint32_t>(levels[level].indices.size());
            candidate->lods[level] = {totalIndices, count, levels[level].errorMetres};
            totalIndices += count;
        }
        auto* mapped = static_cast<std::byte*>(mapGeometryBuffer(
            vertices.size() + sizeof(uint32_t) * totalIndices,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            candidate->buffer, candidate->memory));
        std::memcpy(mapped, vertices.data(), vertices.size());
        auto* indexData = mapped + vertices.size();
        std::memcpy(indexData, indices.data(), indices.size());
        for (std::size_t level = 1; level < levels.size(); ++level) {
            const auto reduced = std::as_bytes(std::span(levels[level].indices));
            if (!reduced.empty()) {
                std::memcpy(indexData + sizeof(uint32_t) * candidate->lods[level].firstIndex,
                            reduced.data(), reduced.size());
            }
        }
        vkUnmapMemory(device_, candidate->memory);
        return candidate;
    };
#if DICOMNAV_MESH_LOD_ENABLED
    if (volumeOptions_.meshLodMode != MeshLodMode::Full) {
        try {
            return upload(buildReducedMeshIndices(source));
        } catch (const std::bad_alloc&) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "Mesh LOD allocation failed, using full detail");
        } catch (const std::runtime_error&) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "Mesh LOD upload failed, using full detail");
        }
    }
#endif
    return upload({});
}

void VulkanRenderer::setMesh(const MeshInspectionGeometry& source, const std::function<void()>& commit) {
    auto candidate = prepareMesh(source);
    commit();
    mesh_ = std::move(candidate);
    meshPlacement_ = {};
    meshGeometry_.reset();
}

void VulkanRenderer::setPairedMeshProfile(const MeshInspectionGeometry& source,
                                         const DicomSeriesGeometry& geometry, bool faster) {
    if (!hasPair()) {
        throw std::runtime_error("Mesh profile requires a displayed pair");
    }
    auto candidate = prepareMesh(source);
    candidate->volumeFromMesh = volumeFromMesh(geometry, source.centerLpsMm);
    mesh_ = std::move(candidate);
    speedModeEnabled_ = faster;
    setDicomImportStatus(DicomImportStatus::Idle);
}

void VulkanRenderer::setMeshViewStatus(MeshViewStatus status) {
    if (!meshGeometry_ || status != meshViewStatus_) {
        meshViewStatus_ = status;
        meshGeometry_ = createGeometry(nullptr, DicomImportStatus::Idle, -1, status);
    }
}

void VulkanRenderer::setViewerMode(ViewerMode mode) {
    if (volumeOptions_.meshBenchmark || !volumeOptions_.allowCtPackages || mode == viewerMode_) {
        return;
    }
    if (mode == ViewerMode::Mesh && !meshGeometry_) {
        setMeshViewStatus(meshViewStatus_);
    }
    leaveRoomTable();
    viewerMode_ = mode;
    cancelViewerInteraction();
    __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer mode: %s", showingMesh() ? "Mesh" : "Volume");
}

DrawWorkload VulkanRenderer::drawMesh(const Transform<ClipSpace, LocalSpace>& clipFromLocal) {
    if (!mesh_ || !viewerPlacement().localFromTable) {
        return {DrawContent::MeshIdle, std::nullopt};
    }
    const auto& localFromModel = mesh_->localFromVolume;
    // The placement uses uniform zoom and the CT basis is orthonormal to import precision.
    // Move the lights into model space once per draw so the shader can use unit normals directly.
    const auto modelLight = [&matrix = localFromModel.matrix](float x, float y, float z) {
        const float modelX = matrix[0] * x + matrix[1] * y + matrix[2] * z;
        const float modelY = matrix[4] * x + matrix[5] * y + matrix[6] * z;
        const float modelZ = matrix[8] * x + matrix[9] * y + matrix[10] * z;
        const float inverseLength = 1.0f / std::hypot(modelX, modelY, modelZ);
        return std::array{modelX * inverseLength, modelY * inverseLength, modelZ * inverseLength, 0.0f};
    };
    const MeshDraw draw{
        multiply(clipFromLocal, localFromModel).matrix,
        modelLight(0.45f, 0.85f, 0.75f),
        modelLight(-0.65f, 0.2f, -0.5f),
    };
    constexpr VkDeviceSize offset = 0;
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, meshPipeline_);
    vkCmdBindVertexBuffers(commands_, 0, 1, &mesh_->buffer, &offset);
    vkCmdBindIndexBuffer(commands_, mesh_->buffer, mesh_->indexOffset, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(commands_, meshPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(draw), &draw);
    const auto lod = mesh_->activeLod;
    const auto& range = mesh_->lods[lod];
    vkCmdDrawIndexed(commands_, range.indexCount, 1, range.firstIndex, 0, 0);
    return {DrawContent::Mesh, lod};
}

void VulkanRenderer::setDicomVolume(const dicomnav::DicomVolume& source,
                                   const std::function<void(int)>& reportProgress,
                                   const std::optional<TissueBounds>& tissueBounds, bool trialRoi,
                                   const std::optional<HybridEnvelope>& envelope,
                                   const std::function<void()>& commit,
                                   const MeshInspectionGeometry* pairedMesh, bool roomPhantom,
                                   std::optional<bool> speedMode) {
    const auto& [width, height, depth] = source.geometry.dimensions;
    const auto& spacing = source.geometry.spacing;
    const auto bytes = dicomnav::volume_bytes(width, height, depth, sizeof(int16_t));
    if (volumePipeline_ == VK_NULL_HANDLE) {
        throw std::runtime_error("This scene cannot display DICOM volumes");
    }
    if (!bytes || *bytes / sizeof(int16_t) != source.hu.size()) {
        throw std::runtime_error("DICOM texture does not match the voxel dimensions");
    }
    if (!source.hu_transform.valid_for_int16()) {
        throw std::runtime_error("DICOM HU transform is invalid for the texture format");
    }
    if (!volumeOptions_.allowCtPackages && volumeOptions_.hybrid != envelope.has_value()) {
        throw std::runtime_error("This scene requires a matching DICOM hybrid package.");
    }
    const bool preservePlacement = speedMode.has_value();
    if (preservePlacement && (!hasPair() || !pairedMesh || volume_->voi.has_value() != envelope.has_value())) {
        throw std::runtime_error("CT speed profile does not match the displayed pair");
    }
    auto candidate = std::make_unique<Volume>(device_);
    candidate->extentMetres = {static_cast<float>(width * spacing.x / 1000.0),
                              static_cast<float>(height * spacing.y / 1000.0),
                              static_cast<float>(depth * spacing.z / 1000.0), 0.0f};
    if (!std::all_of(candidate->extentMetres.begin(), candidate->extentMetres.begin() + 3, [](float extent) {
            return std::isfinite(extent) && extent > 0.0f;
        })) {
        throw std::runtime_error("DICOM physical extent is not representable in XR metres");
    }
    reportProgress(0);
    const bool viewer = sceneMode_ == SceneMode::DicomViewer;
    if (viewer) {
        candidate->gridLabel = (envelope ? (envelope->crop ? "HYBRID ROI " : "HYBRID ") :
                                trialRoi ? "ROI " : "DICOM ") +
                               std::to_string(width) + 'X' +
                               std::to_string(height) + 'X' + std::to_string(depth);
    } else {
        candidate->localFromVolume = placeDicomVolume(source.geometry, benchmarkVolumeCenter);
        candidate->volumeFromLocal = inverseVolumePose(candidate->localFromVolume);
    }
    auto tableBounds = tissueBounds;
    if (preservePlacement) {
        candidate->extentMetres = volume_->extentMetres;
        candidate->voi = volume_->voi;
        candidate->envelopeVertices = volume_->envelopeVertices;
        candidate->envelopeSurface = volume_->envelopeSurface;
    } else if (envelope) {
        candidate->voi = makeViewerVoi(source.geometry.dimensions, candidate->extentMetres);
        std::vector<std::array<float, 3>> points;
        points.reserve(envelope->vertices.size());
        if (envelope->crop) {
            const auto first = envelope->vertices.front();
            tableBounds = TissueBounds{first, first};
        }
        for (const auto& point : envelope->vertices) {
            points.push_back(envelopePointInVolume(point, source.geometry, envelope->crop));
            if (envelope->crop) {
                auto& [minimum, maximum] = *tableBounds;
                minimum = {std::min(minimum.x, point.x), std::min(minimum.y, point.y), std::min(minimum.z, point.z)};
                maximum = {std::max(maximum.x, point.x), std::max(maximum.y, point.y), std::max(maximum.z, point.z)};
            }
        }
        candidate->envelopeVertices.reserve(3 * envelope->triangles.size());
        for (const auto& triangle : envelope->triangles) {
            for (const auto index : triangle) {
                candidate->envelopeVertices.push_back(points.at(index));
            }
        }
        candidate->envelopeSurface.emplace(candidate->envelopeVertices);
    }
    if (preservePlacement) {
        candidate->table = volume_->table;
        candidate->roomFootprint = volume_->roomFootprint;
        candidate->roomSupportY = volume_->roomSupportY;
        candidate->roomPhantom = volume_->roomPhantom;
    } else if (viewer) {
        candidate->table = makeViewerTable(source.geometry, tableBounds, volumeOptions_.tableClearanceMetres);
        const auto& basis = candidate->table.tableFromVolume.matrix;
        const auto rasterSpan = [&](std::size_t row) {
            return std::abs(basis[row]) * candidate->extentMetres[0] +
                std::abs(basis[row + 4]) * candidate->extentMetres[1] +
                std::abs(basis[row + 8]) * candidate->extentMetres[2];
        };
        const auto width = tableBounds ?
            static_cast<float>((tableBounds->maximum.x - tableBounds->minimum.x) / millimetresPerMetre) :
            rasterSpan(0);
        const auto length = tableBounds ?
            static_cast<float>((tableBounds->maximum.z - tableBounds->minimum.z) / millimetresPerMetre) :
            rasterSpan(2);
        const auto supportY = tableBounds ? candidate->table.maximum[1] : basis[13] - 0.5f * rasterSpan(1);
        if (std::isfinite(width) && width > 0.0f && std::isfinite(length) && length > 0.0f &&
            std::isfinite(supportY)) {
            candidate->roomFootprint = RoomTableFootprint{width, length};
            candidate->roomSupportY = supportY;
            candidate->roomPhantom = roomPhantom && envelope && envelope->synthetic && tableBounds;
        }
    }
    const auto uniform = createVolumeUniform(*candidate, source.hu_transform);
    createVolumeTextures(*candidate, source.geometry.dimensions);
    uploadVolume(*candidate, source.geometry.dimensions, source.hu, uniform, reportProgress);
    const auto status = viewer && !preservePlacement ? DicomImportStatus::AwaitingPlacement : DicomImportStatus::Idle;
    auto geometry = createGeometry(candidate.get(), status);
    std::unique_ptr<Mesh> meshCandidate;
    std::unique_ptr<Geometry> meshHud;
    if (pairedMesh) {
        meshCandidate = prepareMesh(*pairedMesh);
        meshCandidate->volumeFromMesh = volumeFromMesh(source.geometry, pairedMesh->centerLpsMm);
        meshHud = createGeometry(nullptr, DicomImportStatus::Idle, -1, MeshViewStatus::Active);
    }
    if (commit) {
        commit();
    }
    // All copies and previous draws use the same queue and complete before submitCommands returns.
    if (!preservePlacement) {
        leaveRoomTable();
    }
    writeVolumeDescriptors(*candidate);
    if (pairedMesh || hasPair()) {
        if (!preservePlacement) {
            setViewerMode(ViewerMode::Volume);
        }
        mesh_ = std::move(meshCandidate);
        meshGeometry_ = std::move(meshHud);
        meshPlacement_ = {};
        meshViewStatus_ = pairedMesh ? MeshViewStatus::Active : MeshViewStatus::Empty;
    }
    volume_ = std::move(candidate);
    geometry_ = std::move(geometry);
    cancelViewerInteraction();
    if (preservePlacement) {
        updateViewerModelPose(*volume_, volumePlacement_);
    } else {
        volumePlacement_ = {};
        viewerVesselPreset_ = 0;
        viewerSkinEnabled_ = true;
    }
    speedModeEnabled_ = speedMode.value_or(false);
    speedTransition_ = false;
    dicomImportStatus_ = status;
    dicomProgressPercent_ = -1;
    __android_log_print(ANDROID_LOG_INFO, logTag, "M3 DICOM GPU upload complete");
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

void VulkanRenderer::createPipeline(const ShaderReader& readShader) {
    const VkPushConstantRange transform{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ColumnMajorMatrix)};
    VkPipelineLayoutCreateInfo layoutInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &transform;
    checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_),
            "vkCreatePipelineLayout");
    pipeline_ = createGraphicsPipeline(readShader, pipelineLayout_, PipelineKind::Geometry);
    if (volumeOptions_.allowCtPackages || volumeOptions_.meshBenchmark) {
        const VkPushConstantRange meshDraw{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(MeshDraw)};
        layoutInfo.pPushConstantRanges = &meshDraw;
        checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &meshPipelineLayout_),
                "vkCreatePipelineLayout (mesh)");
        meshPipeline_ = createGraphicsPipeline(readShader, meshPipelineLayout_, PipelineKind::Mesh);
    }
    if (volumeSetLayout_ != VK_NULL_HANDLE) {
        const VkPushConstantRange volumeDraw{volumeStages, 0, sizeof(VolumeDraw)};
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &volumeSetLayout_;
        layoutInfo.pPushConstantRanges = &volumeDraw;
        checkVk(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &volumePipelineLayout_),
                "vkCreatePipelineLayout (volume)");
        volumePipeline_ = createGraphicsPipeline(readShader, volumePipelineLayout_, PipelineKind::Volume);
        if (sceneMode_ == SceneMode::DicomViewer) {
            vesselPipeline_ = createGraphicsPipeline(readShader, volumePipelineLayout_, PipelineKind::Vessels);
            shadedVesselPipeline_ = createGraphicsPipeline(readShader, volumePipelineLayout_, PipelineKind::ShadedVessels);
        }
        if (volumeOptions_.hybrid || volumeOptions_.allowCtPackages) {
            envelopePipeline_ = createGraphicsPipeline(readShader, volumePipelineLayout_, PipelineKind::Envelope);
        }
    }
}

VkPipeline VulkanRenderer::createGraphicsPipeline(const ShaderReader& readShader, VkPipelineLayout layout,
                                                  PipelineKind kind, bool vesselBrickSkipping) {
    const auto destroyShader = [this](VkShaderModule shader) {
        vkDestroyShaderModule(device_, shader, nullptr);
    };
    using Shader = std::unique_ptr<std::remove_pointer_t<VkShaderModule>, decltype(destroyShader)>;
    const bool shadedVessels = kind == PipelineKind::ShadedVessels;
    const bool vessels = kind == PipelineKind::Vessels || shadedVessels;
    const bool volumePipeline = kind == PipelineKind::Volume || vessels;
    const bool envelopePipeline = kind == PipelineKind::Envelope;
    const bool meshPipeline = kind == PipelineKind::Mesh;
    const char* vertexPath = volumePipeline ? "shaders/phantom.vert.spv" :
                             envelopePipeline ? "shaders/envelope.vert.spv" :
                             meshPipeline ? "shaders/mesh.vert.spv" : "shaders/stereo.vert.spv";
    const char* fragmentPath = volumePipeline ? "shaders/phantom.frag.spv" :
                               envelopePipeline ? "shaders/envelope.frag.spv" : "shaders/stereo.frag.spv";
    const Shader vertex(createShaderModule(device_, readShader(vertexPath), vertexPath), destroyShader);
    const Shader fragment(createShaderModule(device_, readShader(fragmentPath), fragmentPath), destroyShader);
    const std::array<uint32_t, 7> volumeConstants{
        mipBrickEdge, volumeOptions_.transfer || vessels, volumeOptions_.clipOffsetMetres.has_value(),
        sceneMode_ == SceneMode::DicomViewer, vessels, shadedVessels, vesselBrickSkipping,
    };
    const std::array<VkSpecializationMapEntry, 7> volumeEntries{{
        {0, 0, sizeof(uint32_t)},
        {1, 4, sizeof(VkBool32)},
        {2, 8, sizeof(VkBool32)},
        {3, 12, sizeof(VkBool32)},
        {5, 16, sizeof(VkBool32)},
        {6, 20, sizeof(VkBool32)},
        {7, 24, sizeof(VkBool32)},
    }};
    const VkSpecializationInfo volumeSpecialization{
        static_cast<uint32_t>(volumeEntries.size()), volumeEntries.data(),
        sizeof(volumeConstants), volumeConstants.data(),
    };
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
            .pSpecializationInfo = volumePipeline ? &volumeSpecialization : nullptr,
        },
    };
    const VkVertexInputBindingDescription vertexBinding{
        0, static_cast<uint32_t>(meshPipeline ? sizeof(MeshInspectionVertex) : sizeof(Vertex)),
        VK_VERTEX_INPUT_RATE_VERTEX,
    };
    const std::array vertexAttributes{
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT,
            static_cast<uint32_t>(meshPipeline ? offsetof(MeshInspectionVertex, positionMetres) :
                                                offsetof(Vertex, positionMetres))},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT,
            static_cast<uint32_t>(meshPipeline ? offsetof(MeshInspectionVertex, normal) : offsetof(Vertex, color))},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R8G8B8A8_UNORM,
            static_cast<uint32_t>(offsetof(MeshInspectionVertex, bakedColor))},
    };
    VkPipelineVertexInputStateCreateInfo vertexInput{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    };
    if (!volumePipeline) {
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &vertexBinding;
        vertexInput.vertexAttributeDescriptionCount = meshPipeline ? static_cast<uint32_t>(vertexAttributes.size()) : 2;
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
    depth.depthWriteEnable = envelopePipeline ? VK_FALSE : VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState colorAttachment{};
    if ((volumePipeline && (volumeOptions_.transfer || vessels)) || envelopePipeline) {
        colorAttachment.blendEnable = VK_TRUE;
        colorAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        colorAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        colorAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        colorAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        colorAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        colorAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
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

VulkanRenderer::Geometry::~Geometry() {
    vkDestroyBuffer(device, buffer, nullptr);
    vkFreeMemory(device, memory, nullptr);
}

std::unique_ptr<VulkanRenderer::Geometry> VulkanRenderer::createGeometry(const Volume* volume,
                                                                          DicomImportStatus status,
                                                                          int progressPercent,
                                                                          std::optional<MeshViewStatus> meshStatus,
                                                                          bool speedTransition) {
    auto geometry = std::make_unique<Geometry>(device_);
    const bool meshView = meshStatus.has_value();
    const bool meshLoaded = meshView && (*meshStatus == MeshViewStatus::Active || mesh_);
    const std::string_view speedStatus = speedTransition ? "SWITCHING SPEED" :
        status == DicomImportStatus::SpeedProfileFailed ? "SPEED CHANGE FAILED" : "";
    std::vector<Vertex> vertices;
    if (sceneMode_ == SceneMode::StereoTest) {
        addStereoGeometry(vertices);
    } else if (sceneMode_ == SceneMode::DicomViewer && volume && volume->table.minimum[3] != 0.0f) {
        const auto& lo = volume->table.minimum;
        const auto& hi = volume->table.maximum;
        addBox(vertices, {lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}, {0.23f, 0.30f, 0.34f});
    } else if (sceneMode_ == SceneMode::OffscreenBenchmark && volume) {
        for (std::size_t i = 0; i < slicePanels.size(); ++i) {
            const auto& panel = slicePanels[i];
            const float height = volume->extentMetres[i == 0 ? 1 : 2];
            addStatusLine(vertices, panel.label,
                          panel.y - 0.5f * height - 0.012f,
                          {0.95f, 0.96f, 1.0f}, panel.x, sliceZ, 0.0045f);
        }
    }
    geometry->sceneVertices = static_cast<uint32_t>(vertices.size());
    const std::string_view meshLabel = volumeOptions_.meshBenchmark ? "SYNTHETIC MESH" : "BONE MESH";
    if (meshView) {
        addResearchStatus(vertices, meshLoaded ? 0.11f : -0.17f, meshLoaded ? meshLabel : "NO MESH LOADED",
                          {}, speedStatus.empty() ? meshStatusLabel(*meshStatus) : speedStatus,
                          speedTransition ? progressPercent : -1);
    } else if (sceneMode_ == SceneMode::DicomViewer) {
        const bool loading = dicomImportInProgress(status);
        const std::string_view pickerCue = loading || status == DicomImportStatus::PickerUnavailable ? "" :
            volumeOptions_.hybrid ? "PRESS A TO RELOAD HYBRID" :
            volumeOptions_.allowCtPackages ? "PRESS A TO LOAD CT" : "PRESS A TO LOAD DICOM";
        const std::string_view loaded = volume ? std::string_view(volume->gridLabel) : "NO CT LOADED";
        const std::string_view volumeLabel = loading ? "" : loaded;
        addResearchStatus(vertices, !loading && volume ? 0.11f : -0.17f, volumeLabel,
                          pickerCue, speedTransition ? speedStatus : dicomStatusLabel(status), progressPercent);
    } else if (sceneMode_ == SceneMode::DicomDisabled) {
        addResearchStatus(vertices, 0.11f, "DICOM IMPORT DISABLED");
    } else {
        addResearchStatus(vertices, volume ? 0.11f : 0.0f);
    }
    geometry->statusVertices = static_cast<uint32_t>(vertices.size()) - geometry->sceneVertices;
    if (sceneMode_ == SceneMode::DicomViewer && (volume || meshLoaded)) {
        addViewerDirectionArrow(vertices);
        geometry->directionVertices = static_cast<uint32_t>(vertices.size()) -
                                      geometry->sceneVertices - geometry->statusVertices;
    }
    if (volume && volume->voi) {
        constexpr std::array color{0.39f, 0.67f, 0.74f};
        for (const auto& point : volume->envelopeVertices) {
            vertices.push_back({{point[0], point[1], point[2]}, color});
        }
        geometry->envelopeVertices = static_cast<uint32_t>(volume->envelopeVertices.size());
        const auto frameStart = vertices.size();
        addVoiFrame(vertices);
        geometry->frameVertices = static_cast<uint32_t>(vertices.size() - frameStart);
    }
    if (sceneMode_ == SceneMode::DicomViewer) {
        const std::string_view loadCaption = volumeOptions_.hybrid ? "LOAD HYBRID" :
            volumeOptions_.allowCtPackages ? "LOAD CT" : "LOAD DICOM";
        const auto appendRange = [&](Geometry::Range& range, auto draw) {
            range.first = static_cast<uint32_t>(vertices.size());
            draw();
            range.count = static_cast<uint32_t>(vertices.size()) - range.first;
        };
        appendRange(geometry->handStatus, [&] {
            if (meshView) {
                addResearchStatus(vertices, meshLoaded ? 0.11f : -0.17f, meshLoaded ? meshLabel : "NO MESH LOADED",
                                  {}, speedStatus.empty() ? meshStatusLabel(*meshStatus) : speedStatus,
                                  speedTransition ? progressPercent : -1);
                return;
            }
            const bool loading = dicomImportInProgress(status);
            const std::string_view loaded = volume ? std::string_view(volume->gridLabel) : "NO CT LOADED";
            addResearchStatus(vertices, !loading && volume ? 0.11f : -0.17f, loading ? "" : loaded,
                              {}, speedTransition ? speedStatus : dicomStatusLabel(status), progressPercent);
        });
        for (std::size_t button = 0; button < geometry->buttons.size(); ++button) {
            auto& variants = geometry->buttons[button];
            for (std::size_t state = 0; state < variants.size(); ++state) {
                appendRange(variants[state], [&] {
                    addViewerButton(vertices, static_cast<ViewerButton>(button), (state & 2) != 0, (state & 1) != 0,
                                    loadCaption, meshView);
                });
                appendRange(geometry->wristButtons[button][state], [&] {
                    addViewerButton(vertices, static_cast<ViewerButton>(button), (state & 2) != 0, (state & 1) != 0,
                                    loadCaption, meshView, true, true);
                });
            }
        }
        for (std::size_t state = 0; state < geometry->controllerResetButtons.size(); ++state) {
            appendRange(geometry->controllerResetButtons[state], [&] {
                addViewerButton(vertices, ViewerButton::Reset, false, state != 0, loadCaption, meshView, false);
            });
        }
        for (std::size_t state = 0; state < geometry->aimBeams.size(); ++state) {
            appendRange(geometry->aimBeams[state], [&] {
                const auto color = state == 0 ? std::array{0.25f, 0.80f, 1.0f} : std::array{1.0f, 0.80f, 0.26f};
                addBox(vertices, {-0.0015f, -0.0015f, -1.0f}, {0.0015f, 0.0015f, 0.0f}, color);
            });
        }
        appendRange(geometry->aimPoint, [&] {
            addBox(vertices, {-0.005f, -0.005f, -0.005f}, {0.005f, 0.005f, 0.005f}, {1.0f, 0.80f, 0.26f});
        });
        if (volume && volume->roomFootprint) {
            constexpr std::array<std::string_view, static_cast<std::size_t>(RoomFeedback::Count)> labels{
                "LOADING SAVED ROOM", "ALLOW SPATIAL DATA", "SPATIAL DATA DENIED", "NO SAVED ROOM",
                "CURRENT ROOM UNCLEAR", "NO MAPPED TABLE", "ROOM QUERY FAILED", "POINT AT TABLETOP",
                "PINCH TO SELECT TABLE", "WRIST MENU REVERSE OR CONFIRM", "TABLE OVERHANG",
                "TABLE TRACKING LOST", "TABLE PLACEMENT NEEDS PASSTHROUGH",
            };
            for (std::size_t i = 0; i < labels.size(); ++i) {
                appendRange(geometry->roomStatus[i], [&] {
                    constexpr float pixel = 0.005f;
                    const float width = (4 * labels[i].size() + 3) * pixel;
                    addRectangle(vertices, -width / 2, -0.118f, width, 0.041f, viewerButtonsZ,
                                 {0.018f, 0.022f, 0.038f});
                    addStatusLine(vertices, labels[i], -0.126f, {1.0f, 0.83f, 0.28f}, 0,
                                  viewerButtonsZ + 0.002f, pixel);
                });
            }
            constexpr std::array colors{std::array{0.20f, 0.74f, 0.94f},
                                        std::array{0.48f, 0.96f, 0.77f},
                                        std::array{1.0f, 0.73f, 0.26f}};
            for (std::size_t i = 0; i < colors.size(); ++i) {
                appendRange(geometry->roomOutlines[i], [&] {
                    constexpr float stroke = 0.008f;
                    addRectangle(vertices, -0.5f, 0.5f, 1.0f, stroke, 0.0f, colors[i]);
                    addRectangle(vertices, -0.5f, -0.5f + stroke, 1.0f, stroke, 0.0f, colors[i]);
                    addRectangle(vertices, -0.5f, 0.5f - stroke, stroke, 1.0f - 2 * stroke, 0.0f, colors[i]);
                    addRectangle(vertices, 0.5f - stroke, 0.5f - stroke, stroke, 1.0f - 2 * stroke, 0.0f, colors[i]);
                });
            }
            appendRange(geometry->roomHeadMarker, [&] {
                addRectangle(vertices, -0.12f, 0.5f, 0.24f, 0.035f, 0.0f, {0.95f, 0.96f, 1.0f});
            });
        }
        if (!meshView) {
            for (const bool hands : {false, true}) {
                for (std::size_t preset = 0; preset < viewerVesselPresets.size(); ++preset) {
                    appendRange(geometry->vesselLabels[hands][preset], [&] {
                        const auto bounds = viewerButtons[static_cast<std::size_t>(ViewerButton::Vessels)];
                        const auto [low, high, shaded] = viewerVesselPresets[preset];
                        std::string label;
                        if (preset == 0) {
                            label = hands ? "HU PRESET OFF" : "Y VESSELS OFF";
                        } else {
                            label = shaded ? "SOFT " + std::to_string(low) + "+ HU" :
                                std::to_string(low) + "-" + std::to_string(high) + " HU";
                            if (!hands) {
                                label.insert(0, "Y ");
                            }
                        }
                        addStatusLine(vertices, label, bounds.top - 0.009f, {0.64f, 0.87f, 1.0f}, bounds.centerX,
                                      viewerButtonsZ + 0.002f, 0.006f);
                    });
                }
            }
            for (std::size_t preset = 0; preset < viewerVesselPresets.size(); ++preset) {
                appendRange(geometry->wristVesselLabels[preset], [&] {
                    const auto bounds = viewerWristButtons[static_cast<std::size_t>(ViewerButton::Vessels)];
                    const auto [low, high, shaded] = viewerVesselPresets[preset];
                    const auto label = preset == 0 ? std::string{"HU OFF"} : shaded ? std::to_string(low) + "+ HU" :
                        std::to_string(low) + "-" + std::to_string(high) + " HU";
                    constexpr float pixel = 0.0023f;
                    addStatusLine(vertices, label, (bounds.top + bounds.bottom + 5 * pixel) / 2,
                                  {0.64f, 0.87f, 1.0f}, bounds.centerX, viewerWristMenuZ + 0.002f, pixel);
                });
            }
        }
        for (std::size_t tenth = 0; tenth < geometry->zoomLabels.size(); ++tenth) {
            appendRange(geometry->zoomLabels[tenth], [&] {
                const std::size_t zoom = tenth + 5;
                const auto label = std::to_string(zoom / 10) + "." + std::to_string(zoom % 10) + "X";
                addStatusLine(vertices, label, -0.034f, {0.64f, 0.87f, 1.0f}, 0,
                              viewerButtonsZ + 0.002f, 0.007f);
            });
        }
    }
    const std::size_t size = vertices.size() * sizeof(Vertex);
    void* data = mapGeometryBuffer(size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, geometry->buffer, geometry->memory);
    std::memcpy(data, vertices.data(), size);
    vkUnmapMemory(device_, geometry->memory);
    return geometry;
}

void* VulkanRenderer::mapGeometryBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                        VkBuffer& buffer, VkDeviceMemory& allocation) {
    VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    checkVk(vkCreateBuffer(device_, &info, nullptr, &buffer), "vkCreateBuffer (geometry)");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer, &requirements);
    VkMemoryAllocateInfo memory{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    memory.allocationSize = requirements.size;
    memory.memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    checkVk(vkAllocateMemory(device_, &memory, nullptr, &allocation), "vkAllocateMemory (geometry)");
    checkVk(vkBindBufferMemory(device_, buffer, allocation, 0), "vkBindBufferMemory");
    void* data = nullptr;
    checkVk(vkMapMemory(device_, allocation, 0, size, 0, &data), "vkMapMemory");
    return data;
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

void VulkanRenderer::submitCommands(DrawCpuTiming* cpuTiming) {
    checkVk(vkEndCommandBuffer(commands_), "vkEndCommandBuffer");
    checkVk(vkResetFences(device_, 1, &renderFinished_), "vkResetFences");
    VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands_;
    checkVk(vkQueueSubmit(queue_, 1, &submit, renderFinished_), "vkQueueSubmit");
    const auto waitStart = cpuTiming ? DrawClock::now() : DrawClock::time_point{};
    checkVk(vkWaitForFences(device_, 1, &renderFinished_, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    if (cpuTiming) {
        cpuTiming->fenceWaitMs = Milliseconds(DrawClock::now() - waitStart).count();
    }
}

void VulkanRenderer::updateViewerPresentation(const std::array<XrView, eyeCount>& viewsInLocalSpace,
                                              const XrPosef& headInLocalSpace) {
    headFromDirectionArrow_.reset();
    viewerSkinVisibility_ = 0.0f;
    const auto* model = viewerModel();
    const auto& placement = viewerPlacement();
    if (sceneMode_ != SceneMode::DicomViewer || !model || !placement.localFromTable) {
        return;
    }
    const auto head = localFromHead(headInLocalSpace);
    if (!showingMesh() && viewerSkinEnabled_ && volume_->envelopeSurface) {
        const auto volumeFromHead = multiply(volume_->volumeFromLocal, head).matrix;
        viewerSkinVisibility_ = volume_->envelopeSurface->visibility(volume_->envelopeVertices,
            {volumeFromHead[12], volumeFromHead[13], volumeFromHead[14]}, placement.zoom);
    }
    if (placementBeforeRoom_ || !viewerHudVisible() ||
        viewerImportBlockingControls()) {
        return;
    }
    std::array<Transform<ClipSpace, LocalSpace>, eyeCount> clipFromLocal{};
    for (std::size_t index = 0; index < clipFromLocal.size(); ++index) {
        const auto& view = viewsInLocalSpace[index];
        clipFromLocal[index] = multiply(clipFromEye(view.fov), inverseRigid(localFromEye(view)));
    }
    auto displayTable = viewerRotatedTable(model->table, placement.rotation);
    if (placement.placedOnPhysicalTable) {
        displayTable.minimum[3] = 0.0f;
    }
    headFromDirectionArrow_ = viewerDirectionArrow(clipFromLocal, head, model->localFromVolume, model->extentMetres,
                                                  viewerDisplayTable(*placement.localFromTable, placement.zoom),
                                                  displayTable);
}

void VulkanRenderer::drawRoomTable(const Geometry& geometry,
                                   const Transform<ClipSpace, LocalSpace>& clipFromLocal) {
    const auto& [table, preview] = *roomTableVisual_;
    const auto& [minimum, maximum] = table.bounds;
    const auto width = maximum[0] - minimum[0];
    const auto length = maximum[1] - minimum[1];
    const Transform<RoomTableSpace, RoomTableSpace> surfaceFromOutline{{
        width, 0, 0, 0, 0, length, 0, 0, 0, 0, 1, 0,
        (minimum[0] + maximum[0]) / 2, (minimum[1] + maximum[1]) / 2, 0.004f, 1,
    }};
    const Transform<TableSpace, RoomTableSpace> tableFromFootprint{{
        preview.width, 0, 0, 0, 0, 0, -preview.length, 0, 0, 1, 0, 0,
        0, volume_->roomSupportY * placementBeforeRoom_->zoom + 0.008f, 0, 1,
    }};
    const auto drawRange = [&](const auto& clipFromOutline, Geometry::Range range) {
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(ColumnMajorMatrix), clipFromOutline.matrix.data());
        vkCmdDraw(commands_, range.count, 1, range.first, 0);
    };
    drawRange(multiply(multiply(clipFromLocal, table.localFromSurface), surfaceFromOutline),
              geometry.roomOutlines[0]);
    const auto clipFromFootprint = multiply(multiply(clipFromLocal, preview.localFromTable), tableFromFootprint);
    drawRange(clipFromFootprint, geometry.roomOutlines[preview.overhang ? 2 : 1]);
    drawRange(clipFromFootprint, geometry.roomHeadMarker);
}

std::optional<double> VulkanRenderer::draw(std::size_t eye, uint32_t imageIndex, const XrView& viewInLocalSpace,
                                          const XrPosef& headInLocalSpace, bool passthrough,
                                          DrawCpuTiming* cpuTiming) {
    const DrawView view{eye, imageIndex, viewInLocalSpace};
    return drawViews(std::span{&view, 1}, headInLocalSpace, passthrough, cpuTiming).eyeGpuMs[0];
}

StereoDrawTiming VulkanRenderer::drawStereo(const std::array<uint32_t, eyeCount>& imageIndices,
                                           const std::array<XrView, eyeCount>& viewsInLocalSpace,
                                           const XrPosef& headInLocalSpace, bool passthrough,
                                           DrawCpuTiming* cpuTiming) {
    const std::array views{
        DrawView{0, imageIndices[0], viewsInLocalSpace[0]},
        DrawView{1, imageIndices[1], viewsInLocalSpace[1]},
    };
    return drawViews(views, headInLocalSpace, passthrough, cpuTiming);
}

#if DICOMNAV_MESH_LOD_ENABLED
void VulkanRenderer::updateMeshLod(std::span<const DrawView> views, bool reportSelection) {
    const auto mode = volumeOptions_.meshLodMode;
    if ((mode == MeshLodMode::Full && !reportSelection) ||
        !showingMesh() || !mesh_ || !viewerPlacement().localFromTable) {
        return;
    }
    std::optional<float> stereoScale;
    if (mode == MeshLodMode::Adaptive && views.size() == eyeCount) {
        stereoScale = 0.0f;
        for (const auto& view : views) {
            const auto& xrView = view.viewInLocalSpace;
            const auto eyeFromMesh = multiply(inverseRigid(localFromEye(xrView)), mesh_->localFromVolume);
            const auto projection = clipFromEye(xrView.fov).matrix;
            const auto extent = eyes_.at(view.eye).extent;
            const auto eyeScale = meshLodPixelsPerMetre(eyeFromMesh, mesh_->extentMetres,
                {0.5f * extent.width * projection[0], -0.5f * extent.height * projection[5]}, eyeNearMetres);
            if (!eyeScale) {
                stereoScale.reset();
                break;
            }
            stereoScale = std::max(*stereoScale, *eyeScale);
        }
    }
    mesh_->activeLod = chooseMeshLod(mode, mesh_->lods, mesh_->activeLod, stereoScale);
    if (reportSelection && mesh_->reportedLod != mesh_->activeLod) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "Mesh LOD requested=%d active=%zu",
                            static_cast<int>(mode), mesh_->activeLod);
        mesh_->reportedLod = mesh_->activeLod;
    }
}
#endif

StereoDrawTiming VulkanRenderer::drawViews(std::span<const DrawView> views, const XrPosef& headInLocalSpace,
                                          bool passthrough, DrawCpuTiming* cpuTiming) {
#if DICOMNAV_MESH_LOD_ENABLED
    updateMeshLod(views, cpuTiming != nullptr);
#endif
    const auto recordStart = cpuTiming ? DrawClock::now() : DrawClock::time_point{};
    const auto viewCount = static_cast<uint32_t>(views.size());
    const auto queryCount = timestampsPerEye * viewCount;
    beginCommands();
    if (timestampQueries_ != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(commands_, timestampQueries_, 0, queryCount);
    }
    StereoDrawTiming timing{};
    for (uint32_t viewIndex = 0; viewIndex < viewCount; ++viewIndex) {
        const auto workload = recordEye(views[viewIndex], headInLocalSpace, passthrough,
                                        timestampsPerEye * viewIndex);
        if (viewIndex == 0) {
            timing.workload = workload;
        } else if (timing.workload != workload) {
            timing.workload.reset();
        }
    }
    const auto submitStart = cpuTiming ? DrawClock::now() : DrawClock::time_point{};
    submitCommands(cpuTiming);
    if (cpuTiming) {
        const auto completed = DrawClock::now();
        cpuTiming->recordMs = Milliseconds(submitStart - recordStart).count();
        cpuTiming->submitWaitMs = Milliseconds(completed - submitStart).count();
    }

    if (timestampQueries_ == VK_NULL_HANDLE) {
        return timing;
    }
    std::array<uint64_t, timestampsPerEye * eyeCount> timestamps{};
    const VkResult result = vkGetQueryPoolResults(device_, timestampQueries_, 0, queryCount,
                                                  queryCount * sizeof(uint64_t), timestamps.data(),
                                                  sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (result == VK_NOT_READY) {
        return timing;
    }
    checkVk(result, "vkGetQueryPoolResults");
    const uint64_t validMask = UINT64_MAX >> (64 - timestampBits_);
    const auto elapsedMs = [&](uint32_t first, uint32_t last) {
        const uint64_t elapsedTicks = (timestamps[last] - timestamps[first]) & validMask;
        return static_cast<double>(elapsedTicks) * timestampPeriodNs_ / 1e6;
    };
    for (uint32_t viewIndex = 0; viewIndex < viewCount; ++viewIndex) {
        const uint32_t firstQuery = timestampsPerEye * viewIndex;
        timing.eyeGpuMs[viewIndex] = elapsedMs(firstQuery, firstQuery + 1);
    }
    timing.frameGpuMs = elapsedMs(0, queryCount - 1);
    return timing;
}

DrawWorkload VulkanRenderer::recordEye(const DrawView& view, const XrPosef& headInLocalSpace, bool passthrough,
                                       uint32_t firstQuery) {
    const Eye& eye = eyes_.at(view.eye);
    const Target& target = eye.targets.at(view.imageIndex);
    const auto& viewInLocalSpace = view.viewInLocalSpace;
    const Transform<EyeSpace, LocalSpace> eyeFromLocal = inverseRigid(localFromEye(viewInLocalSpace));
    const Transform<ClipSpace, LocalSpace> clipFromLocal =
        multiply(clipFromEye(viewInLocalSpace.fov), eyeFromLocal);
    const Transform<ClipSpace, HeadSpace> clipFromHead =
        multiply(clipFromLocal, localFromHead(headInLocalSpace));

    if (timestampQueries_ != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestampQueries_, firstQuery);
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
    const bool showViewer = sceneMode_ == SceneMode::DicomViewer;
    const bool showMesh = showingMesh();
    DrawWorkload workload{showViewer ? DrawContent::VolumeIdle : DrawContent::Scene, std::nullopt};
    const auto& geometry = showMesh ? *meshGeometry_ : *geometry_;
    const VkDeviceSize offset = 0;
    const auto bindGeometry = [&] {
        vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
        vkCmdBindVertexBuffers(commands_, 0, 1, &geometry.buffer, &offset);
    };
    const auto drawScene = [&](const ColumnMajorMatrix& clipFromScene) {
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(ColumnMajorMatrix), clipFromScene.data());
        vkCmdDraw(commands_, geometry.sceneVertices, 1, 0, 0);
    };
    const bool volumePlaced = !showMesh && (!placementBeforeRoom_ || passthrough) &&
        volumePlacement_.localFromTable.has_value();
    const bool hideTable = volumePlacement_.placedOnPhysicalTable ||
        volumePlacement_.rotation.matrix != viewerDefaultRotation.matrix;
    if (passthrough && roomTableVisual_ && (!roomTableSelection_ || !roomTableSelection_->confirmed)) {
        bindGeometry();
        drawRoomTable(geometry, clipFromLocal);
    }
    if (showViewer && volumePlaced && !hideTable && geometry.sceneVertices != 0) {
        bindGeometry();
        drawScene(multiply(clipFromLocal,
                          viewerDisplayTable(*volumePlacement_.localFromTable, volumePlacement_.zoom)).matrix);
    }
    if (!showMesh && volume_ && (!showViewer || volumePlaced)) {
        workload.content = DrawContent::Volume;
        const auto volumeFromEye = multiply(volume_->volumeFromLocal, localFromEye(viewInLocalSpace));
        const auto& extent = volume_->extentMetres;
        const auto bounds = volume_->voi ? volume_->voi->bounds() : VoiBounds{};
        const bool shadedVessels = viewerVesselPresets[viewerVesselPreset_].shaded;
        VolumeDraw draw{
            .eyeInVolumeMetres = {volumeFromEye.matrix[12], volumeFromEye.matrix[13],
                                 volumeFromEye.matrix[14]},
            .clipOffsetMetres = volumeOptions_.clipOffsetMetres.value_or(0.0f),
            .extentMetres = {extent[0], extent[1], extent[2]},
            .voiMinimum = {bounds.minimum[0], bounds.minimum[1], bounds.minimum[2]},
            .hideTable = hideTable,
            .voiMaximum = {bounds.maximum[0], bounds.maximum[1], bounds.maximum[2]},
            .displayValue = static_cast<uint32_t>(viewerVesselPreset_),
        };
        const VkPipeline rayPipeline = shadedVessels ? shadedVesselPipeline_ :
            viewerVesselPreset_ != 0 ? vesselPipeline_ : volumePipeline_;
        vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, rayPipeline);
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, volumePipelineLayout_, 0, 1,
                                &volumeDescriptor_, 0, nullptr);
        const auto drawVolume = [&] {
            draw.clipFromModel = multiply(clipFromLocal, volume_->localFromVolume).matrix;
            draw.mode = volume_->voi ? -1 : 0;
            vkCmdPushConstants(commands_, volumePipelineLayout_, volumeStages, 0, sizeof(draw), &draw);
            vkCmdDraw(commands_, 36, 1, 0, 0);
        };
        const bool showSlices = sceneMode_ == SceneMode::OffscreenBenchmark;
        if (!showSlices || !volumeOptions_.transfer) {
            drawVolume();
        }
        if (showSlices) {
            for (std::size_t i = 0; i < slicePanels.size(); ++i) {
                draw.clipFromModel = multiply(clipFromLocal, localFromSlice(slicePanels[i])).matrix;
                draw.mode = static_cast<int32_t>(i + 1);
                vkCmdPushConstants(commands_, volumePipelineLayout_, volumeStages, 0, sizeof(draw), &draw);
                vkCmdDraw(commands_, 6, 1, 0, 0);
            }
            if (volumeOptions_.transfer) {
                drawVolume();
            }
        }
        if (volume_->voi) {
            const uint32_t firstEnvelope = geometry.sceneVertices + geometry.statusVertices +
                                           geometry.directionVertices;
            vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, envelopePipeline_);
            vkCmdBindVertexBuffers(commands_, 0, 1, &geometry.buffer, &offset);
            if (viewerSkinVisibility_ > 0.0f) {
                draw.mode = 0;
                draw.displayValue = std::bit_cast<uint32_t>(viewerSkinVisibility_);
                vkCmdPushConstants(commands_, volumePipelineLayout_, volumeStages, 0, sizeof(draw), &draw);
                vkCmdDraw(commands_, geometry.envelopeVertices, 1, firstEnvelope, 0);
            }
            draw.mode = static_cast<int32_t>(voiFrameStyle_);
            vkCmdPushConstants(commands_, volumePipelineLayout_, volumeStages, 0, sizeof(draw), &draw);
            vkCmdDraw(commands_, geometry.frameVertices, 1, firstEnvelope + geometry.envelopeVertices, 0);
        }
    }

    if (!showViewer && geometry.sceneVertices != 0) {
        bindGeometry();
        drawScene(clipFromLocal.matrix);
    }
    if (showMesh) {
        workload = drawMesh(clipFromLocal);
    }

    const auto hud = viewerHud();
    const auto tableFeedback = roomFeedback();
    const bool showHud = !showViewer || hud.visible;
    const bool showViewerControls = showViewer && !viewerImportBlockingControls();
    if (showHud || (showViewerControls && hud.hands) || tableFeedback) {
        bindGeometry();
        const VkClearAttachment statusDepth{.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .clearValue = clear[1]};
        const VkClearRect statusArea{area, 0, 1};
        vkCmdClearAttachments(commands_, 1, &statusDepth, 1, &statusArea);
    }
    if (tableFeedback) {
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(ColumnMajorMatrix), clipFromHead.matrix.data());
        const auto status = geometry.roomStatus[static_cast<std::size_t>(*tableFeedback)];
        vkCmdDraw(commands_, status.count, 1, status.first, 0);
    }
    if (showHud) {
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(ColumnMajorMatrix), clipFromHead.matrix.data());
        const auto status = hud.hands ? geometry.handStatus :
            Geometry::Range{geometry.sceneVertices, geometry.statusVertices};
        vkCmdDraw(commands_, status.count, 1, status.first, 0);
        if (headFromDirectionArrow_ && geometry.directionVertices != 0) {
            const auto clipFromArrow = multiply(clipFromHead, *headFromDirectionArrow_);
            vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(ColumnMajorMatrix), clipFromArrow.matrix.data());
            vkCmdDraw(commands_, geometry.directionVertices, 1,
                      geometry.sceneVertices + geometry.statusVertices, 0);
        }
    }
    if (showViewerControls && (showHud || hud.hands)) {
        const auto buttonHovered = [this](ViewerButton button) {
            return std::ranges::any_of(viewerAims_, [button](const auto& aim) {
                return aim && aim->button && aim->button->button == button;
            });
        };
        const auto buttonSelected = [this](ViewerButton button) {
            return (button == ViewerButton::Skin && viewerSkinEnabled_) ||
                   (button == ViewerButton::Move && viewerHandInteraction_.moveArmed()) ||
                   (button == ViewerButton::ToggleSpeed && speedModeEnabled_);
        };
        vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(ColumnMajorMatrix), clipFromHead.matrix.data());
        for (std::size_t index = 0; index < geometry.buttons.size(); ++index) {
            const auto button = static_cast<ViewerButton>(index);
            if (!hud.shows(button)) {
                continue;
            }
            const bool hovered = !localFromWristMenu_ && buttonHovered(button);
            const bool selected = buttonSelected(button);
            const auto range = button == ViewerButton::Reset && !hud.hands ? geometry.controllerResetButtons[hovered]
                : geometry.buttons[index][2 * selected + hovered];
            vkCmdDraw(commands_, range.count, 1, range.first, 0);
        }
        if (showHud && hud.volumePlaced && !hud.choosingTable) {
            if (!showMesh) {
                if (!hud.hands) {
                    const auto base = geometry.buttons[static_cast<std::size_t>(ViewerButton::Vessels)][0];
                    vkCmdDraw(commands_, base.count, 1, base.first, 0);
                }
                const auto label = geometry.vesselLabels[hud.hands][viewerVesselPreset_];
                vkCmdDraw(commands_, label.count, 1, label.first, 0);
            }
            if (hud.hands) {
                const auto zoomLabel = geometry.zoomLabels[std::lround(10 * viewerPlacement().zoom) - 5];
                vkCmdDraw(commands_, zoomLabel.count, 1, zoomLabel.first, 0);
            }
        }
        if (hud.hands && localFromWristMenu_) {
            const auto clipFromMenu = multiply(clipFromLocal, *localFromWristMenu_);
            vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(ColumnMajorMatrix), clipFromMenu.matrix.data());
            for (std::size_t index = 0; index < geometry.wristButtons.size(); ++index) {
                const auto button = static_cast<ViewerButton>(index);
                if (viewerWristShows(hud, button)) {
                    const auto range = geometry.wristButtons[index][2 * buttonSelected(button) +
                                                                     buttonHovered(button)];
                    vkCmdDraw(commands_, range.count, 1, range.first, 0);
                }
            }
            if (volumePlaced && viewerWristShows(hud, ViewerButton::Vessels)) {
                const auto range = geometry.wristVesselLabels[viewerVesselPreset_];
                vkCmdDraw(commands_, range.count, 1, range.first, 0);
            }
        }
        for (const auto& aim : viewerAims_) {
            if (!aim) {
                continue;
            }
            float distance = viewerAimRangeMetres;
            if (hud.hands) {
                distance = aim->handHitDistance.value_or(distance);
            } else if (aim->button) {
                distance = aim->button->distanceMetres;
            } else if (volumePlaced && volume_->voi) {
                distance = volume_->voi->aimDistance(multiply(volume_->volumeFromLocal, aim->localFromAim),
                                                     volume_->extentMetres).value_or(distance);
            }
            auto beam = aim->localFromAim;
            for (std::size_t row = 0; row < 3; ++row) {
                beam.matrix[8 + row] *= distance;
            }
            const auto clipFromBeam = multiply(clipFromLocal, beam);
            vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                               sizeof(ColumnMajorMatrix), clipFromBeam.matrix.data());
            const auto range = geometry.aimBeams[aim->button || aim->handHitDistance];
            vkCmdDraw(commands_, range.count, 1, range.first, 0);
            if (aim->handHitDistance) {
                auto point = aim->localFromAim;
                for (std::size_t row = 0; row < 3; ++row) {
                    point.matrix[12 + row] -= point.matrix[8 + row] * std::max(0.0f, distance - 0.008f);
                }
                const auto clipFromPoint = multiply(clipFromLocal, point);
                vkCmdPushConstants(commands_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                                   sizeof(ColumnMajorMatrix), clipFromPoint.matrix.data());
                const auto marker = geometry.aimPoint;
                vkCmdDraw(commands_, marker.count, 1, marker.first, 0);
            }
        }
    }

    vkCmdEndRenderPass(commands_);
    if (timestampQueries_ != VK_NULL_HANDLE) {
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestampQueries_, firstQuery + 1);
    }
    return workload;
}

}  // namespace dicomnav::xr
