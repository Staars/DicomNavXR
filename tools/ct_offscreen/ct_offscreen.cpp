#include "vulkan_renderer.hpp"

#include "dicom_reduction.hpp"
#include "scene.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <string_view>

namespace dicomnav::xr {
namespace {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr VkFormat colorFormat = VK_FORMAT_R8G8B8A8_SRGB;
constexpr uint32_t warmupPairs = 12;

double millisecondsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::vector<uint32_t> readShaderFile(const fs::path& directory, const char* assetPath) {
    const fs::path path = directory / fs::path(assetPath).filename();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size < std::streamoff{4} || size > std::numeric_limits<int>::max() || size % 4 != 0) {
        throw std::runtime_error("Cannot read SPIR-V file: " + path.string());
    }
    std::vector<uint32_t> words(static_cast<std::size_t>(size) / sizeof(uint32_t));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(words.data()), size)) {
        throw std::runtime_error("Cannot read SPIR-V file: " + path.string());
    }
    return words;
}

uint32_t positiveInteger(std::string_view text) {
    uint32_t value = 0;
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || ptr != end || value == 0) {
        throw std::runtime_error("Expected a positive integer");
    }
    return value;
}

std::vector<fs::path> dicomFiles(const fs::path& directory) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.is_regular_file() && entry.path().extension() == ".dcm") {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

void printTiming(const char* name, std::vector<double>& times) {
    std::ranges::sort(times);
    const auto percentile = [&times](double fraction) {
        return times[static_cast<std::size_t>(std::ceil(fraction * times.size())) - 1];
    };
    std::cout << ' ' << name << "_p50_ms=" << percentile(0.5)
              << ' ' << name << "_p95_ms=" << percentile(0.95)
              << ' ' << name << "_max_ms=" << times.back();
}

constexpr dicomnav::Extent3u vesselFixtureDimensions{384, 320, 448};
constexpr std::size_t benchmarkVesselPreset = 3;

dicomnav::DicomVolume syntheticVesselVolume() {
    const auto [width, height, depth] = vesselFixtureDimensions;
    const dicomnav::DicomSeriesGeometry geometry{vesselFixtureDimensions, {1, 1, 1}, {0, 0, 0},
                                                  {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    dicomnav::DicomVolume volume{geometry, std::vector<int16_t>(std::size_t{width} * height * depth, -1000)};
    const auto square = [](int coordinate) { return coordinate * coordinate; };
    for (uint32_t slice = 0; slice < depth; ++slice) {
        const int z = static_cast<int>(slice) - static_cast<int>(depth / 2);
        for (uint32_t row = 0; row < height; ++row) {
            const int y = static_cast<int>(row) - static_cast<int>(height / 2);
            const int crossSection = square(5 * y) + square(3 * z);
            const bool denseRegion = square(4 * (std::abs(y) - 62)) + square(z) < square(164);
            for (uint32_t column = 0; column < width; ++column) {
                const int x = static_cast<int>(column) - static_cast<int>(width / 2);
                if (square(4 * x) + crossSection >= square(660)) {
                    continue;
                }
                int16_t hu = 40;
                // Interleave below-window tissue and above-window inclusions within bricks.
                if (denseRegion && std::abs(x) < 144 && (column + 2 * row + slice) % 7 == 0) {
                    hu = 1400;
                }
                // The tubes cross some inclusion bricks and run through their neighbors.
                const bool trunk = std::abs(z) < 170 && square(x) + square(y) < square(12);
                const bool branch = std::abs(z) < 120 && square(x + z / 3) + square(y - z / 2) < square(8);
                const bool side = std::abs(x) < 105 && square(y - 38) + square(z + x) < square(7);
                if (trunk || branch || side) {
                    hu = 350;
                }
                volume.hu[(std::size_t{slice} * height + row) * width + column] = hu;
            }
        }
    }
    return volume;
}

enum class StereoSubmission { PerEye, Batched };

struct PairTiming {
    std::array<double, eyeCount> eyeGpuMs{};
    std::optional<double> frameGpuMs;
    DrawCpuTiming cpu{};
    double wallMs = 0;
};

struct PairSamples {
    explicit PairSamples(uint32_t capacity) {
        for (auto* values : {&leftGpu, &rightGpu, &stereoGpuSum, &stereoGpuFrame, &cpuRecord,
                            &cpuSubmitWait, &cpuFenceWait, &wall}) {
            values->reserve(capacity);
        }
    }

    void add(const PairTiming& timing) {
        leftGpu.push_back(timing.eyeGpuMs[0]);
        rightGpu.push_back(timing.eyeGpuMs[1]);
        stereoGpuSum.push_back(timing.eyeGpuMs[0] + timing.eyeGpuMs[1]);
        if (timing.frameGpuMs) {
            stereoGpuFrame.push_back(*timing.frameGpuMs);
        }
        cpuRecord.push_back(timing.cpu.recordMs);
        cpuSubmitWait.push_back(timing.cpu.submitWaitMs);
        cpuFenceWait.push_back(timing.cpu.fenceWaitMs);
        wall.push_back(timing.wallMs);
    }

    void print(bool includeCpu) {
        printTiming("left_gpu", leftGpu);
        printTiming("right_gpu", rightGpu);
        printTiming("stereo_gpu_sum", stereoGpuSum);
        printTiming("stereo_wall", wall);
        if (!stereoGpuFrame.empty()) {
            printTiming("stereo_gpu_frame", stereoGpuFrame);
        }
        if (includeCpu) {
            printTiming("stereo_cpu_record", cpuRecord);
            printTiming("stereo_cpu_submit_wait", cpuSubmitWait);
            printTiming("stereo_cpu_fence_wait", cpuFenceWait);
        }
    }

    std::vector<double> leftGpu, rightGpu, stereoGpuSum, stereoGpuFrame, cpuRecord, cpuSubmitWait, cpuFenceWait, wall;
};

}  // namespace

class OffscreenCtBenchmark {
public:
    explicit OffscreenCtBenchmark(fs::path shaders, VkExtent2D extent)
        : readShader_([shaders](const char* path) { return readShaderFile(shaders, path); }), extent_(extent) {}

    ~OffscreenCtBenchmark() {
        const auto device = renderer_.device_;
        if (device == VK_NULL_HANDLE) {
            return;
        }
        renderer_.destroyEyeTargets();
        vkDestroyPipeline(device, alternateVesselPipeline_, nullptr);
        for (const auto& target : colors_) {
            vkDestroyImage(device, target.image, nullptr);
            vkFreeMemory(device, target.memory, nullptr);
        }
        vkDestroyBuffer(device, readback_, nullptr);
        vkFreeMemory(device, readbackMemory_, nullptr);
    }

    void initialize(SceneMode mode = SceneMode::OffscreenBenchmark, VolumeRenderOptions options = {}) {
        createDevice();
        if (!renderer_.supportsColorFormat(colorFormat, true)) {
            throw std::runtime_error("Vulkan device does not support RGBA8 sRGB color attachment blending");
        }
        renderer_.createScene(colorFormat, readShader_, mode, options, true);
        createTargets();
    }

    void upload(const dicomnav::DicomVolume& volume, const std::optional<TissueBounds>& tissueBounds = std::nullopt) {
        const auto uploadStart = Clock::now();
        renderer_.setDicomVolume(volume, [](int) {}, tissueBounds);
        std::cout << "dicom_upload_ms=" << millisecondsSince(uploadStart) << '\n';
    }

    void setCloseViewerPose() {
        constexpr XrPosef initialHead{.orientation = {0, 0, 0, 1}, .position = {0, 0, 0}};
        if (!renderer_.locateViewerTable(initialHead)) {
            throw std::runtime_error("Cannot place the DICOM viewer scene");
        }
        const auto& volume = *renderer_.volume_;
        const auto& couch = volume.table;
        const auto& localFromTable = renderer_.volumePlacement_.localFromTable->matrix;
        const auto& tableFromVolume = couch.tableFromVolume.matrix;
        const auto& extent = volume.extentMetres;
        const bool hasCouch = couch.minimum[3] != 0.0f;
        const float volumeRight = tableFromVolume[12] + 0.5f * (
            std::abs(tableFromVolume[0]) * extent[0] + std::abs(tableFromVolume[4]) * extent[1] +
            std::abs(tableFromVolume[8]) * extent[2]);
        const float rightEdge = hasCouch ? std::max(couch.maximum[0], volumeRight) : volumeRight;
        constexpr float benchmarkSideGapMetres = 0.25f;
        const float sideX = rightEdge + benchmarkSideGapMetres;
        const float eyeY = (hasCouch ? couch.maximum[1] : tableFromVolume[13]) + viewerTableTopBelowEyeMetres;
        const float run = sideX - tableFromVolume[12];
        const float drop = eyeY - tableFromVolume[13];
        const float halfPitch = -0.5f * std::atan2(drop, run);
        constexpr float sinCosHalfYaw = 0.707106781f;
        const float sinPitch = std::sin(halfPitch) * sinCosHalfYaw;
        const float cosPitch = std::cos(halfPitch) * sinCosHalfYaw;
        viewerHead_ = XrPosef{
            .orientation = {sinPitch, cosPitch, -sinPitch, cosPitch},
            .position = {localFromTable[12] + sideX, localFromTable[13] + eyeY,
                         localFromTable[14] + tableFromVolume[14]},
        };
        std::cout << "viewer_couch_present=" << hasCouch << " side_gap_m=" << benchmarkSideGapMetres
                  << " center_distance_m=" << std::hypot(run, drop) << '\n';
    }

    void run(const char* name, VolumeRenderOptions options, uint32_t samples) {
        if (options.transfer != renderer_.volumeOptions_.transfer ||
            options.clipOffsetMetres != renderer_.volumeOptions_.clipOffsetMetres) {
            renderer_.volumeOptions_ = options;
            const VkPipeline replacement = renderer_.createGraphicsPipeline(
                readShader_, renderer_.volumePipelineLayout_, VulkanRenderer::PipelineKind::Volume);
            vkDestroyPipeline(renderer_.device_, renderer_.volumePipeline_, nullptr);
            renderer_.volumePipeline_ = replacement;
        }

        std::cout << "running=" << name << std::endl;
        for (uint32_t i = 0; i < warmupPairs; ++i) {
            drawPair();
        }
        PairSamples measurements(samples);
        for (uint32_t i = 0; i < samples; ++i) {
            measurements.add(drawPair());
        }
        const auto leftImage = readback(0);
        const auto rightImage = readback(1);
        std::cout << "mode=" << name << " stereo_samples=" << samples;
        measurements.print(false);
        printReadback("left", leftImage);
        printReadback("right", rightImage);
        std::cout << std::endl;
    }

    void runBoundedVessels(uint32_t samples) {
        alternateVesselPipeline_ = renderer_.createGraphicsPipeline(
            readShader_, renderer_.volumePipelineLayout_, VulkanRenderer::PipelineKind::Vessels, false);
        renderer_.volumeHudVisible_ = false;
        renderer_.viewerVesselPreset_ = benchmarkVesselPreset;
        const auto preset = renderer_.viewerVesselPresets[benchmarkVesselPreset];
        std::cout << "running=bounded_vessels preset=" << benchmarkVesselPreset
                  << " low_hu=" << preset.lowHu << " high_hu=" << preset.highHu
                  << " measurement_order=rotating" << std::endl;

        struct Condition {
            const char* name;
            StereoSubmission submission;
            bool interval;
            PairSamples measurements;
        };
        std::array conditions{
            Condition{"per_eye_max_only", StereoSubmission::PerEye, false, PairSamples(samples)},
            Condition{"per_eye_interval", StereoSubmission::PerEye, true, PairSamples(samples)},
            Condition{"batched_max_only", StereoSubmission::Batched, false, PairSamples(samples)},
            Condition{"batched_interval", StereoSubmission::Batched, true, PairSamples(samples)},
        };
        const auto drawConditions = [&](uint32_t iterations, bool measure) {
            for (uint32_t i = 0; i < iterations; ++i) {
                for (std::size_t offset = 0; offset < conditions.size(); ++offset) {
                    auto& condition = conditions[(i + offset) % conditions.size()];
                    selectVesselPipeline(condition.interval);
                    const auto timing = drawPair(condition.submission);
                    if (measure) {
                        condition.measurements.add(timing);
                    }
                }
            }
        };
        drawConditions(warmupPairs, false);
        drawConditions(samples, true);

        std::optional<std::array<Readback, eyeCount>> reference;
        for (auto& condition : conditions) {
            selectVesselPipeline(condition.interval);
            drawPair(condition.submission);
            const std::array images{readback(0), readback(1)};
            if (!reference) {
                requireVesselPixels(images);
                if (images[0].hash == images[1].hash) {
                    throw std::runtime_error("The bounded vessel fixture must show distinct stereo views");
                }
                reference = images;
            } else {
                requireSameImages(*reference, images);
            }
            std::cout << "mode=" << condition.name << " stereo_samples=" << samples
                      << " submissions_per_pair=" << (condition.submission == StereoSubmission::Batched ? 1 : 2);
            condition.measurements.print(true);
            printReadback("left", images[0]);
            printReadback("right", images[1]);
            std::cout << std::endl;
        }

        for (std::size_t index = 1; index < renderer_.viewerVesselPresets.size(); ++index) {
            if (index == benchmarkVesselPreset || renderer_.viewerVesselPresets[index].shaded) {
                continue;
            }
            renderer_.viewerVesselPreset_ = index;
            selectVesselPipeline(false);
            drawPair(StereoSubmission::Batched);
            const std::array maxOnly{readback(0), readback(1)};
            requireVesselPixels(maxOnly);
            selectVesselPipeline(true);
            drawPair(StereoSubmission::Batched);
            requireSameImages(maxOnly, {readback(0), readback(1)});
        }
        std::cout << "bounded_vessel_readback=passed presets=3 eyes=2\n";
    }

    void verifyViewerTable() {
        constexpr dicomnav::Extent3u dimensions{13, 15, 14};
        const dicomnav::DicomSeriesGeometry geometry{dimensions, {20, 20, 20}, {100, -30, 500},
                                                  {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        dicomnav::DicomVolume volume{geometry, std::vector<int16_t>(13 * 15 * 14, -1000)};
        const auto index = [](int x, int y, int z) { return (z * 15 + y) * 13 + x; };
        for (int z = 3; z <= 9; ++z) {
            for (int y = 1; y <= 5; ++y) {
                for (int x = 2; x <= 7; ++x) {
                    volume.hu[index(x, y, z)] = 0;
                }
            }
        }
        for (int x = 8; x <= 10; ++x) {
            volume.hu[index(x, 3, 7)] = 150;
        }
        const auto bounds = sampleTissueBounds(volume);
        constexpr XrPosef startup{.orientation = {0, 0.707106781f, 0, 0.707106781f}, .position = {3, 2, 4}};
        constexpr XrPosef anchor{
            .orientation = {0, 0, 0, 1}, .position = {0, 0.495f, 0.58f + viewerFootDistanceMetres},
        };
        if (renderer_.locateViewerTable(startup)) {
            throw std::runtime_error("An empty viewer must not anchor the couch");
        }
        renderer_.setDicomVolume(volume, [](int) {}, bounds);
        if (renderer_.volumePlacement_.localFromTable || !renderer_.locateViewerTable(anchor) || renderer_.locateViewerTable(startup)) {
            throw std::runtime_error("The couch must take the pose after upload and remain anchored as the viewer moves");
        }
        const auto drawFromAbove = [&] {
            std::array<Readback, eyeCount> views{};
            for (std::size_t eye = 0; eye < views.size(); ++eye) {
                views[eye] = drawTableView(eye, 0.45f, eye == 0 ? -0.005f : 0.005f);
            }
            return views;
        };
        const auto reference = drawFromAbove();
        // Insert dense voxels inside the table under the same two rays. The front
        // tissue is translucent, so the reference changes if the ray is not cut.
        volume.hu[index(4, 7, 6)] = 1200;
        renderer_.setDicomVolume(volume, [](int) {}, bounds);
        if (renderer_.volumePlacement_.localFromTable || !renderer_.locateViewerTable(anchor)) {
            throw std::runtime_error("The replacement volume must use a fresh tracked pose");
        }
        const auto occluded = drawFromAbove();
        for (std::size_t eye = 0; eye < reference.size(); ++eye) {
            const auto& rgba = reference[eye].center;
            if (reference[eye].hash != occluded[eye].hash || rgba[0] <= rgba[2]) {
                throw std::runtime_error("Table must hide buried tissue while showing tissue above it");
            }
            const auto underside = drawTableView(eye, -0.45f, eye == 0 ? -0.005f : 0.005f);
            if (underside.center[2] <= underside.center[0] || underside.center[3] != 255) {
                throw std::runtime_error("Opaque table must hide tissue from below");
            }
        }
        std::cout << "viewer_table_occlusion=passed eyes=2\n";
    }

    void verifyShadedVessels() {
        constexpr dicomnav::Extent3u dimensions{13, 15, 17};
        const dicomnav::DicomSeriesGeometry geometry{dimensions, {20, 20, 20}, {0, 0, 0},
                                                  {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        dicomnav::DicomVolume volume{geometry, std::vector<int16_t>(13 * 15 * 17, -1000)};
        const auto addSlab = [&](int z, int16_t hu) {
            for (int y = 6; y <= 8; ++y) {
                for (int x = 5; x <= 7; ++x) {
                    volume.hu[(z * 15 + y) * 13 + x] = hu;
                }
            }
        };
        constexpr XrPosef anchor{
            .orientation = {0, 0, 0, 1}, .position = {0, 0.50f, viewerFootDistanceMetres + 0.17f},
        };
        const auto uploadAndSelect = [&] {
            renderer_.setDicomVolume(volume, [](int) {});
            if (!renderer_.locateViewerTable(anchor)) {
                throw std::runtime_error("The synthetic vessel volume could not be placed");
            }
            for (std::size_t click = 1; click < renderer_.viewerVesselPresets.size(); ++click) {
                renderer_.adjustViewerPose(anchor, {}, {}, true, false, std::chrono::milliseconds{14});
            }
        };
        const auto drawBothEyes = [&] {
            std::array<Readback, eyeCount> views{};
            for (std::size_t eye = 0; eye < views.size(); ++eye) {
                const XrPosef pose{.orientation = {0, 0, 0, 1},
                                   .position = {eye == 0 ? -0.005f : 0.005f, 0, 0.65f}};
                const XrView view{.type = XR_TYPE_VIEW, .pose = pose, .fov = {-0.6f, 0.6f, 0.6f, -0.6f}};
                renderer_.draw(eye, 0, view, anchor, true);
                views[eye] = readback(eye);
            }
            return views;
        };

        addSlab(8, 300);
        uploadAndSelect();
        const auto belowThreshold = drawBothEyes();
        addSlab(8, 320);
        uploadAndSelect();
        const auto faint = drawBothEyes();
        addSlab(8, 400);
        uploadAndSelect();
        const auto medium = drawBothEyes();
        addSlab(8, 650);
        uploadAndSelect();
        const auto dense = drawBothEyes();
        addSlab(16, 2800);
        uploadAndSelect();
        const auto denseWithRearSlab = drawBothEyes();
        for (std::size_t eye = 0; eye < dense.size(); ++eye) {
            const auto& weak = faint[eye].center;
            const auto& middle = medium[eye].center;
            const auto& strong = dense[eye].center;
            if (belowThreshold[eye].center[3] != 0 || weak[3] == 0 || weak[3] >= 64 ||
                middle[3] <= weak[3] || strong[3] <= middle[3] || strong[3] == 255 ||
                strong[0] <= strong[1] || strong[1] <= strong[2] ||
                strong[1] * middle[0] <= middle[1] * strong[0] ||
                denseWithRearSlab[eye].center[3] <= strong[3]) {
                throw std::runtime_error("Shaded vessels must gradually gain opacity and warm highlights with HU");
            }
        }
        std::cout << "shaded_vessels=passed eyes=2\n";
    }

private:
    struct ColorTarget {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    struct Readback {
        uint64_t hash;
        std::array<uint8_t, 4> center;
        bool hasVesselPixel;
    };

    static void requireVesselPixels(const std::array<Readback, eyeCount>& images) {
        if (!std::ranges::all_of(images, &Readback::hasVesselPixel)) {
            throw std::runtime_error("The bounded vessel fixture must show warm vessel pixels in both eyes");
        }
    }

    static void requireSameImages(const std::array<Readback, eyeCount>& reference,
                                  const std::array<Readback, eyeCount>& actual) {
        for (std::size_t i = 0; i < eyeCount; ++i) {
            if (actual[i].hash != reference[i].hash) {
                throw std::runtime_error("Bounded vessel rendering changed for eye " + std::to_string(i));
            }
        }
    }

    void selectVesselPipeline(bool interval) {
        if (interval != vesselIntervalActive_) {
            std::swap(renderer_.vesselPipeline_, alternateVesselPipeline_);
            vesselIntervalActive_ = interval;
        }
    }

    Readback drawTableView(std::size_t eye, float height, float offset) {
        constexpr float halfTurn = 0.707106781f;
        const XrPosef pose{.orientation = {height > 0 ? -halfTurn : halfTurn, 0, 0, halfTurn},
                           .position = {-0.04f + offset, height, 0.002f}};
        const XrView view{.type = XR_TYPE_VIEW, .pose = pose, .fov = {-0.6f, 0.6f, 0.6f, -0.6f}};
        renderer_.draw(eye, 0, view, pose, true);
        return readback(eye);
    }

    void createDevice() {
        constexpr VkApplicationInfo application{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "DicomNavXR offscreen CT benchmark",
            .apiVersion = VK_API_VERSION_1_0,
        };
        const VkInstanceCreateInfo instanceInfo{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo = &application,
        };
        checkVk(vkCreateInstance(&instanceInfo, nullptr, &renderer_.instance_), "vkCreateInstance");
        uint32_t count = 0;
        checkVk(vkEnumeratePhysicalDevices(renderer_.instance_, &count, nullptr), "vkEnumeratePhysicalDevices");
        std::vector<VkPhysicalDevice> devices(count);
        checkVk(vkEnumeratePhysicalDevices(renderer_.instance_, &count, devices.data()), "vkEnumeratePhysicalDevices");
        if (count == 0) {
            throw std::runtime_error("Vulkan loader exposes no physical device");
        }
        renderer_.physicalDevice_ = devices.front();
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(renderer_.physicalDevice_, &properties);
        renderer_.selectGraphicsQueue(properties);
        if (renderer_.timestampBits_ == 0) {
            throw std::runtime_error("Vulkan graphics queue lacks GPU timestamps");
        }
        if (extent_.width > properties.limits.maxFramebufferWidth ||
            extent_.height > properties.limits.maxFramebufferHeight) {
            throw std::runtime_error("Requested dimensions exceed Vulkan framebuffer limits");
        }
        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queueInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = renderer_.queueFamily_,
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };
        const VkDeviceCreateInfo deviceInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queueInfo,
        };
        checkVk(vkCreateDevice(renderer_.physicalDevice_, &deviceInfo, nullptr, &renderer_.device_),
                "vkCreateDevice");
        renderer_.createCommandResources();
        std::cout << "vulkan_device=" << std::quoted(properties.deviceName)
                  << " device_type=" << properties.deviceType
                  << " vendor_id=" << properties.vendorID << " device_id=" << properties.deviceID
                  << " driver_version=" << properties.driverVersion
                  << " timestamp_bits=" << renderer_.timestampBits_
                  << " timestamp_period_ns=" << renderer_.timestampPeriodNs_ << '\n';
    }

    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) {
        const VkMemoryAllocateInfo info{
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = renderer_.memoryType(requirements.memoryTypeBits, flags),
        };
        VkDeviceMemory memory = VK_NULL_HANDLE;
        checkVk(vkAllocateMemory(renderer_.device_, &info, nullptr, &memory), "vkAllocateMemory (offscreen)");
        return memory;
    }

    void createTargets() {
        const auto device = renderer_.device_;
        const VkImageCreateInfo imageInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = colorFormat,
            .extent = {extent_.width, extent_.height, 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        for (std::size_t i = 0; i < colors_.size(); ++i) {
            auto& color = colors_[i];
            checkVk(vkCreateImage(device, &imageInfo, nullptr, &color.image), "vkCreateImage (offscreen color)");
            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(device, color.image, &requirements);
            color.memory = allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            checkVk(vkBindImageMemory(device, color.image, color.memory, 0), "vkBindImageMemory (offscreen color)");
            renderer_.createEye(i, extent_, {{.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR, .image = color.image}});
        }

        const VkBufferCreateInfo bufferInfo{
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = imageBytes(),
            .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        };
        checkVk(vkCreateBuffer(device, &bufferInfo, nullptr, &readback_), "vkCreateBuffer (offscreen readback)");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, readback_, &requirements);
        readbackMemory_ = allocate(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        checkVk(vkBindBufferMemory(device, readback_, readbackMemory_, 0), "vkBindBufferMemory (offscreen readback)");
    }

    PairTiming drawPair(StereoSubmission submission = StereoSubmission::PerEye) {
        const auto start = Clock::now();
        constexpr XrPosef fixedHead{.orientation = {0, 0, 0, 1}, .position = {-0.41f, 0.06f, 0}};
        constexpr float centerDistanceMetres = 1.45f;
        constexpr float halfFovRadians = 0.65f;
        const XrPosef head = viewerHead_.value_or(fixedHead);
        const auto headOrientation = localFromHead(head).matrix;
        const float halfFovTangent = std::tan(halfFovRadians);
        std::array<XrView, eyeCount> views{};
        for (std::size_t i = 0; i < views.size(); ++i) {
            const float offsetMetres = i == 0 ? -0.032f : 0.032f;
            const float shift = viewerHead_ ? 0.0f : offsetMetres / centerDistanceMetres;
            auto& view = views[i];
            view = {
                .type = XR_TYPE_VIEW,
                .pose = head,
                .fov = {std::atan(-halfFovTangent - shift), std::atan(halfFovTangent - shift),
                        halfFovRadians, -halfFovRadians},
            };
            view.pose.position.x += headOrientation[0] * offsetMetres;
            view.pose.position.y += headOrientation[1] * offsetMetres;
            view.pose.position.z += headOrientation[2] * offsetMetres;
        }
        const auto requirePositive = [](const std::optional<double>& elapsed) {
            if (!elapsed || !std::isfinite(*elapsed) || *elapsed <= 0) {
                throw std::runtime_error("Vulkan renderer did not return a positive GPU timing");
            }
            return *elapsed;
        };
        PairTiming timing;
        const bool passthrough = viewerHead_.has_value();
        if (submission == StereoSubmission::Batched) {
            const auto elapsed = renderer_.drawStereo({}, views, head, passthrough, &timing.cpu);
            for (std::size_t i = 0; i < views.size(); ++i) {
                timing.eyeGpuMs[i] = requirePositive(elapsed.eyeGpuMs[i]);
            }
            timing.frameGpuMs = requirePositive(elapsed.frameGpuMs);
        } else {
            for (std::size_t i = 0; i < views.size(); ++i) {
                DrawCpuTiming cpu{};
                timing.eyeGpuMs[i] = requirePositive(renderer_.draw(i, 0, views[i], head, passthrough, &cpu));
                timing.cpu.recordMs += cpu.recordMs;
                timing.cpu.submitWaitMs += cpu.submitWaitMs;
                timing.cpu.fenceWaitMs += cpu.fenceWaitMs;
            }
        }
        timing.wallMs = millisecondsSince(start);
        return timing;
    }

    VkDeviceSize imageBytes() const {
        return VkDeviceSize{extent_.width} * extent_.height * 4;
    }

    Readback readback(std::size_t eye) {
        const VkImageMemoryBarrier transfer{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = colors_.at(eye).image,
            .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
        };
        const VkBufferImageCopy region{
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageExtent = {extent_.width, extent_.height, 1},
        };
        const VkMemoryBarrier hostRead{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        };
        renderer_.beginCommands();
        vkCmdPipelineBarrier(renderer_.commands_, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &transfer);
        vkCmdCopyImageToBuffer(renderer_.commands_, colors_[eye].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               readback_, 1, &region);
        vkCmdPipelineBarrier(renderer_.commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &hostRead, 0, nullptr, 0, nullptr);
        renderer_.submitCommands();

        void* mapped = nullptr;
        const auto bytes = imageBytes();
        checkVk(vkMapMemory(renderer_.device_, readbackMemory_, 0, bytes, 0, &mapped), "vkMapMemory (readback)");
        const auto* pixels = static_cast<const uint8_t*>(mapped);
        Readback output{.hash = 14695981039346656037ULL};
        for (const auto byte : std::span(pixels, bytes)) {
            output.hash = (output.hash ^ byte) * 1099511628211ULL;
        }
        for (VkDeviceSize offset = 0; offset < bytes; offset += 4) {
            const auto* rgba = pixels + offset;
            if (rgba[0] > rgba[1] && rgba[1] > rgba[2] && rgba[3] != 0) {
                output.hasVesselPixel = true;
                break;
            }
        }
        const auto centerPixel = (std::size_t{extent_.height / 2} * extent_.width + extent_.width / 2) * 4;
        std::copy_n(pixels + centerPixel, output.center.size(), output.center.begin());
        vkUnmapMemory(renderer_.device_, readbackMemory_);
        return output;
    }

    static void printReadback(const char* eye, const Readback& image) {
        const auto& [r, g, b, a] = image.center;
        std::cout << ' ' << eye << "_rgba_fnv1a64=" << std::hex << image.hash << std::dec
                  << ' ' << eye << "_center_rgba=" << int(r) << ',' << int(g) << ',' << int(b) << ',' << int(a);
    }

    VulkanRenderer renderer_;
    VulkanRenderer::ShaderReader readShader_;
    VkExtent2D extent_;
    std::optional<XrPosef> viewerHead_;
    std::array<ColorTarget, eyeCount> colors_{};
    VkPipeline alternateVesselPipeline_ = VK_NULL_HANDLE;
    bool vesselIntervalActive_ = true;
    VkBuffer readback_ = VK_NULL_HANDLE;
    VkDeviceMemory readbackMemory_ = VK_NULL_HANDLE;
};

int benchmarkMain(int argc, char** argv) {
    if (argc >= 2 && std::string_view(argv[1]) == "--benchmark-bounded-vessels") {
        if (argc < 3 || argc == 4 || argc > 6) {
            std::cerr << "Usage: ct_offscreen --benchmark-bounded-vessels <shader-dir> [width height [samples]]\n";
            return 2;
        }
        const VkExtent2D extent = argc >= 5 ? VkExtent2D{positiveInteger(argv[3]), positiveInteger(argv[4])}
                                            : VkExtent2D{1680, 1760};
        const uint32_t samples = argc == 6 ? positiveInteger(argv[5]) : 60;
        const auto [width, height, depth] = vesselFixtureDimensions;
        std::cout << std::fixed << std::setprecision(3)
                  << "fixture=synthetic_vessels dicom_dimensions=" << width << 'x' << height << 'x' << depth
                  << " spacing_mm=1,1,1"
                  << " eye_extent=" << extent.width << 'x' << extent.height << " color=R8G8B8A8_SRGB"
                  << " camera_profile=viewer-close warmup_stereo_pairs_per_mode=" << warmupPairs << '\n';
        OffscreenCtBenchmark benchmark(argv[2], extent);
        benchmark.initialize(SceneMode::DicomViewer, {.transfer = true});
        {
            const auto volume = syntheticVesselVolume();
            benchmark.upload(volume, sampleTissueBounds(volume));
        }
        benchmark.setCloseViewerPose();
        benchmark.runBoundedVessels(samples);
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--verify-viewer-table") {
        OffscreenCtBenchmark benchmark(argv[2], {256, 256});
        benchmark.initialize(SceneMode::DicomViewer, {.transfer = true});
        benchmark.verifyViewerTable();
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--verify-shaded-vessels") {
        OffscreenCtBenchmark benchmark(argv[2], {256, 256});
        benchmark.initialize(SceneMode::DicomViewer, {.transfer = true});
        benchmark.verifyShadedVessels();
        return 0;
    }
    if (argc < 3 || argc == 4 || argc > 8) {
        std::cerr << "Usage: ct_offscreen <synthetic-dicom-dir> <shader-dir>"
                     " [width height [samples [volume_factor=1|2|4|8|16 [viewer-close]]]]\n"
                     "       ct_offscreen --verify-viewer-table <shader-dir>\n"
                     "       ct_offscreen --verify-shaded-vessels <shader-dir>\n"
                     "       ct_offscreen --benchmark-bounded-vessels <shader-dir> [width height [samples]]\n";
        return 2;
    }
    const VkExtent2D extent = argc >= 5 ? VkExtent2D{positiveInteger(argv[3]), positiveInteger(argv[4])}
                                        : VkExtent2D{1024, 1024};
    const uint32_t samples = argc >= 6 ? positiveInteger(argv[5]) : 60;
    const uint32_t factor = argc >= 7 ? positiveInteger(argv[6]) : 1;
    if (!dicomnav::valid_dicom_preview_reduction_factor(factor)) {
        throw std::runtime_error("DICOM reduction factor must be 1, 2, 4, 8 or 16");
    }
    const bool closeViewer = argc == 8 && std::string_view(argv[7]) == "viewer-close";
    if (argc == 8 && !closeViewer) {
        throw std::runtime_error("Expected viewer-close as the final argument");
    }
    const auto files = dicomFiles(argv[1]);
    const auto start = Clock::now();
    auto import = dicomnav::import_dicom_series(files);
    if (!import.volume) {
        throw std::runtime_error("Synthetic series import failed: " + import.diagnostic);
    }
    const auto& [width, height, depth] = import.volume->geometry.dimensions;
    const auto& spacing = import.volume->geometry.spacing;
    std::cout << std::fixed << std::setprecision(3)
              << "dicom_dimensions=" << width << 'x' << height << 'x' << depth
              << " spacing_mm=" << spacing.x << ',' << spacing.y << ',' << spacing.z
              << " hu_bytes=" << import.volume->hu.size() * sizeof(int16_t)
              << " dicom_import_ms=" << millisecondsSince(start) << '\n'
              << "eye_extent=" << extent.width << 'x' << extent.height << " color=R8G8B8A8_SRGB"
              << " warmup_stereo_pairs=" << warmupPairs << " clip_offset_mm=" << (closeViewer ? "off" : "0")
              << " camera_profile=" << (closeViewer ? "viewer-close" : "fixed-reference") << '\n';
    OffscreenCtBenchmark benchmark(argv[2], extent);
    benchmark.initialize(closeViewer ? SceneMode::DicomViewer : SceneMode::OffscreenBenchmark,
                         {.transfer = closeViewer});
    const auto tissueBounds = closeViewer ? sampleTissueBounds(*import.volume) : std::nullopt;
    const auto uploadReduced = [&](dicomnav::DicomReductionFilter filter, const char* name) {
        const auto reductionStart = Clock::now();
        const auto reduced = dicomnav::reduce_dicom_volume(*import.volume, factor, filter);
        const auto [x, y, z] = reduced.geometry.dimensions;
        const auto [sx, sy, sz] = reduced.geometry.spacing;
        std::cout << "dicom_reduction_factor=" << factor << " filter=" << name
                  << " rendered_dimensions=" << x << 'x' << y << 'x' << z
                  << " rendered_spacing_mm=" << sx << ',' << sy << ',' << sz
                  << " rendered_hu_bytes=" << reduced.hu.size() * sizeof(int16_t)
                  << " dicom_reduction_ms=" << millisecondsSince(reductionStart) << '\n';
        benchmark.upload(reduced, tissueBounds);
    };
    if (closeViewer) {
        if (factor == 1) {
            benchmark.upload(*import.volume, tissueBounds);
        } else {
            uploadReduced(dicomnav::DicomReductionFilter::Mean, "mean");
        }
        import.volume.reset();
        benchmark.setCloseViewerPose();
        benchmark.run("viewer_transfer", {.transfer = true}, samples);
        return 0;
    }
    if (factor == 1) {
        benchmark.upload(*import.volume);
        import.volume.reset();
    } else {
        uploadReduced(dicomnav::DicomReductionFilter::Maximum, "maximum");
    }
    benchmark.run("mip", {}, samples);
    benchmark.run("mip_clipped", {.clipOffsetMetres = 0.0f}, samples);
    if (factor != 1) {
        uploadReduced(dicomnav::DicomReductionFilter::Mean, "mean");
        import.volume.reset();
    }
    benchmark.run("transfer", {.transfer = true}, samples);
    benchmark.run("transfer_clipped", {.transfer = true, .clipOffsetMetres = 0.0f}, samples);
    return 0;
}

}  // namespace dicomnav::xr

int main(int argc, char** argv) {
    try {
        return dicomnav::xr::benchmarkMain(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "ct_offscreen: " << error.what() << '\n';
        return 1;
    }
}
