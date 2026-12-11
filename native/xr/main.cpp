#include "dicom_bridge.hpp"
#include "mesh_bridge.hpp"
#include "room_tables.hpp"
#include "scene.hpp"
#include "vulkan_renderer.hpp"

#include <android/log.h>
#include <android/thermal.h>
#include <android_native_app_glue.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <time.h>
#include <utility>
#include <vector>

namespace dicomnav::xr {
namespace {

constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr auto opaque = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
constexpr int32_t maxRenderScalePercent = 100;
constexpr int32_t minRenderScalePercent = 20;
enum class ViewerLaunchRequest { None, Volume, Mesh };
std::atomic<bool> viewerPairRequested{false};
std::atomic<ViewerLaunchRequest> viewerLaunchRequest{ViewerLaunchRequest::None};
constexpr XrPassthroughStateChangedFlagsFB passthroughFailureFlags =
    XR_PASSTHROUGH_STATE_CHANGED_REINIT_REQUIRED_BIT_FB |
    XR_PASSTHROUGH_STATE_CHANGED_NON_RECOVERABLE_ERROR_BIT_FB |
    XR_PASSTHROUGH_STATE_CHANGED_RECOVERABLE_ERROR_BIT_FB;

struct LaunchOptions {
    bool forceOpaque = false;
    bool simulatePassthroughFailure = false;
    bool stereoTest = false;
    bool renderBenchmark = false;
    bool meshBenchmark = false;
    bool volumeTransfer = false;
    bool volumeMip = false;
    bool volumeClip = false;
    bool loadStagedRoi = false;
    bool loadStagedHybrid = false;
    int32_t clipOffsetMm = 0;
    int32_t tableClearanceMm = defaultTableClearanceMm;
    int32_t renderScalePercent = maxRenderScalePercent;
    uint32_t dicomVolumeFactor = 1;
    MeshLodMode meshLodMode = MeshLodMode::Full;

    bool dicomPickerEnabled() const {
        return DICOMNAV_DICOM_ENABLED && !stereoTest && !meshBenchmark;
    }

    bool ctPackagesEnabled() const {
        return !stereoTest && !meshBenchmark && !loadStagedRoi && !loadStagedHybrid;
    }

    bool volumeViewerEnabled() const {
        return dicomPickerEnabled() || ctPackagesEnabled();
    }

    bool viewerEnabled() const {
        return volumeViewerEnabled() || meshBenchmark;
    }

    bool viewerInputEnabled() const {
        return volumeViewerEnabled() || (meshBenchmark && meshLodMode == MeshLodMode::Adaptive);
    }

    SceneMode sceneMode() const {
        if (stereoTest) {
            return SceneMode::StereoTest;
        }
        return viewerEnabled() ? SceneMode::DicomViewer : SceneMode::DicomDisabled;
    }

    VolumeRenderOptions volumeRenderOptions() const {
        VolumeRenderOptions render{
            .transfer = volumeViewerEnabled() && volumeTransfer && !volumeMip,
            .hybrid = loadStagedHybrid,
            .allowCtPackages = ctPackagesEnabled(),
            .meshBenchmark = meshBenchmark,
            .tableClearanceMetres = static_cast<float>(tableClearanceMm / millimetresPerMetre),
            .meshLodMode = meshLodMode,
        };
        if (volumeClip) {
            render.clipOffsetMetres = static_cast<float>(clipOffsetMm) / 1000.0f;
        }
        return render;
    }
};

bool clearJavaException(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

LaunchOptions readLaunchOptions(JNIEnv* env, jobject activity) {
    if (env->PushLocalFrame(8) < 0) {
        clearJavaException(env);
        throw std::runtime_error("Cannot allocate JNI references for launch options");
    }
    const jclass activityClass = env->GetObjectClass(activity);
    const jmethodID getIntent = env->GetMethodID(
        activityClass, "getIntent", "()Landroid/content/Intent;");
    if (clearJavaException(env) || !getIntent) {
        env->PopLocalFrame(nullptr);
        throw std::runtime_error("Cannot access the Android launch intent");
    }
    const jobject intent = env->CallObjectMethod(activity, getIntent);
    if (clearJavaException(env) || !intent) {
        env->PopLocalFrame(nullptr);
        throw std::runtime_error("Cannot read the Android launch intent");
    }
    const jclass intentClass = env->GetObjectClass(intent);
    const jmethodID getBooleanExtra = env->GetMethodID(
        intentClass, "getBooleanExtra", "(Ljava/lang/String;Z)Z");
    if (clearJavaException(env) || !getBooleanExtra) {
        env->PopLocalFrame(nullptr);
        throw std::runtime_error("Cannot access Android launch options");
    }
    LaunchOptions options;
    const std::array extras{
        std::pair{"force_opaque", &LaunchOptions::forceOpaque},
        std::pair{"simulate_passthrough_failure", &LaunchOptions::simulatePassthroughFailure},
        std::pair{"stereo_test", &LaunchOptions::stereoTest},
        std::pair{"render_benchmark", &LaunchOptions::renderBenchmark},
        std::pair{"mesh_benchmark", &LaunchOptions::meshBenchmark},
        std::pair{"volume_transfer", &LaunchOptions::volumeTransfer},
        std::pair{"volume_mip", &LaunchOptions::volumeMip},
        std::pair{"volume_clip", &LaunchOptions::volumeClip},
#if DICOMNAV_CT_TRIAL_ENABLED
        std::pair{"load_staged_roi", &LaunchOptions::loadStagedRoi},
        std::pair{"load_staged_hybrid", &LaunchOptions::loadStagedHybrid},
#endif
    };
    for (const auto& [name, field] : extras) {
        const jstring key = env->NewStringUTF(name);
        if (clearJavaException(env) || !key) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot allocate an Android launch option name");
        }
        const auto fallback = field == &LaunchOptions::volumeTransfer && options.volumeViewerEnabled()
                                  ? JNI_TRUE : JNI_FALSE;
        options.*field = env->CallBooleanMethod(intent, getBooleanExtra, key, fallback) == JNI_TRUE;
        const bool failed = clearJavaException(env);
        env->DeleteLocalRef(key);
        if (failed) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot read Android launch options");
        }
    }
    if (options.meshBenchmark) {
        if (!DICOMNAV_MESH_LOD_ENABLED || options.stereoTest || options.volumeTransfer || options.volumeMip ||
            options.volumeClip || options.loadStagedRoi || options.loadStagedHybrid || options.simulatePassthroughFailure) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Mesh benchmark requires the mesh LOD APK and a mesh-only launch.");
        }
        options.renderBenchmark = true;
        options.forceOpaque = true;
    }
    const auto getIntExtra = env->GetMethodID(intentClass, "getIntExtra", "(Ljava/lang/String;I)I");
    if (clearJavaException(env) || !getIntExtra) {
        env->PopLocalFrame(nullptr);
        throw std::runtime_error("Cannot access Android integer launch options");
    }
    const auto readIntExtra = [&](const char* name, jint fallback) {
        const jstring key = env->NewStringUTF(name);
        if (clearJavaException(env) || !key) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot allocate an Android launch option name");
        }
        const jint value = env->CallIntMethod(intent, getIntExtra, key, fallback);
        const bool failed = clearJavaException(env);
        env->DeleteLocalRef(key);
        if (failed) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot read Android integer launch options");
        }
        return value;
    };
    const bool useTrialDefaults = DICOMNAV_CT_TRIAL_ENABLED && options.dicomPickerEnabled();
    options.loadStagedRoi = useTrialDefaults && options.loadStagedRoi;
    const jint defaultDicomFactor = options.loadStagedHybrid ? 1 :
                                   options.loadStagedRoi ? 2 : useTrialDefaults ? 16 : 1;
    options.renderScalePercent = readIntExtra("render_scale_percent", maxRenderScalePercent);
    options.dicomVolumeFactor = static_cast<uint32_t>(readIntExtra("dicom_volume_factor", defaultDicomFactor));
    options.tableClearanceMm = readIntExtra("table_clearance_mm", defaultTableClearanceMm);
#if DICOMNAV_MESH_LOD_ENABLED
    const jint meshLod = readIntExtra("mesh_lod", 0);
    if (meshLod < static_cast<jint>(MeshLodMode::Adaptive) || meshLod > static_cast<jint>(MeshLodMode::Quarter)) {
        env->PopLocalFrame(nullptr);
        throw std::runtime_error("mesh_lod must be -1, 0, 1 or 2");
    }
    options.meshLodMode = static_cast<MeshLodMode>(meshLod);
#endif
    if (options.volumeClip) {
        options.clipOffsetMm = readIntExtra("clip_offset_mm", 0);
    }
    env->PopLocalFrame(nullptr);
    if (options.stereoTest && (options.volumeTransfer || options.volumeMip || options.volumeClip)) {
        throw std::runtime_error("Volume drawing options require a volume scene");
    }
    if (options.clipOffsetMm < -1000 || options.clipOffsetMm > 1000) {
        throw std::runtime_error("clip_offset_mm must be between -1000 and 1000 mm");
    }
    if (options.renderScalePercent < minRenderScalePercent ||
        options.renderScalePercent > maxRenderScalePercent) {
        throw std::runtime_error("render_scale_percent must be between 20 and 100");
    }
    if (!dicomnav::valid_dicom_preview_reduction_factor(options.dicomVolumeFactor)) {
        throw std::runtime_error("dicom_volume_factor must be 1, 2, 4, 8 or 16");
    }
    if (options.loadStagedHybrid &&
        (!useTrialDefaults || options.loadStagedRoi || options.volumeClip ||
         options.dicomVolumeFactor != 1 || options.renderScalePercent != maxRenderScalePercent)) {
        throw std::runtime_error("Hybrid CT requires its staged series, native voxels and full eye resolution.");
    }
    return options;
}

bool showFailure(JNIEnv* env, jobject activity, const char* details) {
    const std::string message =
        "XR mode could not start or resume. "
        "Close DicomNavXR and open it again.\n\n" + std::string(details);
    const jclass activityClass = env->GetObjectClass(activity);
    const jmethodID show = env->GetMethodID(activityClass, "showStartupError", "(Ljava/lang/String;)V");
    env->DeleteLocalRef(activityClass);
    if (clearJavaException(env) || !show) {
        return false;
    }
    const jstring text = env->NewStringUTF(message.c_str());
    if (clearJavaException(env) || !text) {
        return false;
    }
    env->CallVoidMethod(activity, show, text);
    env->DeleteLocalRef(text);
    return !clearJavaException(env);
}

struct AndroidState {
    bool resumed = false;
};

struct ActivityDestroyed {};

void onAndroidCommand(android_app* app, int32_t command) {
    auto& state = *static_cast<AndroidState*>(app->userData);
    switch (command) {
        case APP_CMD_RESUME:
            state.resumed = true;
            __android_log_print(ANDROID_LOG_INFO, logTag, "Android activity resumed");
            break;
        case APP_CMD_PAUSE:
        case APP_CMD_STOP:
            state.resumed = false;
            __android_log_print(ANDROID_LOG_INFO, logTag, "Android activity paused/stopped");
            break;
        default:
            break;
    }
}

void pollAndroid(android_app* app, int32_t timeoutMs) {
    while (!app->destroyRequested) {
        void* data = nullptr;
        const int result = ALooper_pollOnce(timeoutMs, nullptr, nullptr, &data);
        if (result == ALOOPER_POLL_ERROR) {
            throw std::runtime_error("Android activity looper failed");
        }
        if (result < 0) {
            return;
        }
        if (data) {
            auto* source = static_cast<android_poll_source*>(data);
            source->process(app, source);
        }
        timeoutMs = 0;
    }
}

// All enumerated lists here are fixed for the lifetime of their owning instance/session.
template <typename Element, typename Enumerate>
std::vector<Element> enumerate(XrInstance instance, const char* operation, Enumerate call,
                               const Element& initial = {}) {
    uint32_t count = 0;
    checkXr(instance, call(0, &count, nullptr), operation);
    if (!count) {
        return {};
    }
    std::vector<Element> found(count, initial);
    checkXr(instance, call(count, &count, found.data()), operation);
    found.resize(count);
    return found;
}

using FrameClock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

struct TimingSamples {
    double sum = 0;
    double maximum = 0;
    uint32_t count = 0;

    void add(double value) {
        sum += value;
        maximum = std::max(maximum, value);
        ++count;
    }

    double mean() const { return count ? sum / count : NAN; }
    double max() const { return count ? maximum : NAN; }
};

const char* drawContentName(DrawContent content) {
    switch (content) {
        case DrawContent::Scene: return "scene";
        case DrawContent::VolumeIdle: return "volume_idle";
        case DrawContent::Volume: return "volume";
        case DrawContent::MeshIdle: return "mesh_idle";
        case DrawContent::Mesh: return "mesh";
    }
    return "unknown";
}

struct FrameMetrics {
    FrameClock::time_point runStart{};
    FrameClock::time_point lastReport{};
    std::optional<DrawWorkload> workload;
    XrTime previousDisplayTime = 0;
    XrDuration previousPeriod = 0;
    TimingSamples cpuWall;
    TimingSamples cpuThread;
    TimingSamples cpuRecord;
    TimingSamples cpuSubmitWait;
    TimingSamples cpuFenceWait;
    TimingSamples gpuFrame;
    std::array<TimingSamples, eyeCount> gpuEyes;
    uint32_t rendered = 0;
    uint32_t paused = 0;
    uint32_t noRender = 0;
    uint32_t invalidViews = 0;
    uint32_t discarded = 0;
    uint64_t predictedGaps = 0;

    bool observe(FrameClock::time_point now, const XrFrameState& frame, bool resumed, bool submitted,
                 bool frameDiscarded, double wallMs, std::optional<double> threadMs,
                 const DrawCpuTiming& drawCpuTiming, const StereoDrawTiming& drawGpuTiming) {
        if (runStart == FrameClock::time_point{}) {
            runStart = lastReport = now;
        }
        if (submitted && workload != drawGpuTiming.workload) {
            *this = {.runStart = runStart, .lastReport = now, .workload = drawGpuTiming.workload};
        }
        discarded += frameDiscarded;
        if (!resumed) {
            ++paused;
        } else if (!frame.shouldRender) {
            ++noRender;
        } else if (!submitted) {
            ++invalidViews;
        } else {
            ++rendered;
            cpuWall.add(wallMs);
            if (threadMs) {
                cpuThread.add(*threadMs);
            }
            cpuRecord.add(drawCpuTiming.recordMs);
            cpuSubmitWait.add(drawCpuTiming.submitWaitMs);
            cpuFenceWait.add(drawCpuTiming.fenceWaitMs);
            if (drawGpuTiming.frameGpuMs) {
                gpuFrame.add(*drawGpuTiming.frameGpuMs);
            }
            for (std::size_t eye = 0; eye < eyeCount; ++eye) {
                if (drawGpuTiming.eyeGpuMs[eye]) {
                    gpuEyes[eye].add(*drawGpuTiming.eyeGpuMs[eye]);
                }
            }
        }
        if (resumed && frame.shouldRender && frame.predictedDisplayPeriod > 0) {
            const auto periodDelta = std::abs(previousPeriod - frame.predictedDisplayPeriod);
            if (previousDisplayTime > 0 && periodDelta <= frame.predictedDisplayPeriod / 100 &&
                frame.predictedDisplayTime > previousDisplayTime) {
                const double intervals = static_cast<double>(frame.predictedDisplayTime - previousDisplayTime) /
                                         static_cast<double>(previousPeriod);
                if (intervals >= 1.5) {
                    predictedGaps += static_cast<uint64_t>(std::round(intervals)) - 1;
                }
            }
            previousDisplayTime = frame.predictedDisplayTime;
            previousPeriod = frame.predictedDisplayPeriod;
        } else {
            previousDisplayTime = 0;
        }
        if (now - lastReport < std::chrono::seconds{10}) {
            return false;
        }
        const char* view = rendered == 0 ? "none" : workload ? drawContentName(workload->content) : "unknown";
        const int meshLod = rendered != 0 && workload && workload->meshLod ?
            static_cast<int>(*workload->meshLod) : -1;
        __android_log_print(
            ANDROID_LOG_INFO, logTag,
            "M2 frame elapsed_s=%.1f period_ms=%.3f view=%s mesh_lod=%d "
            "rendered=%u paused=%u no_render=%u invalid_views=%u "
            "xr_discarded=%u predicted_gaps=%" PRIu64 " cpu_wall_mean_ms=%.3f cpu_wall_max_ms=%.3f "
            "cpu_thread_samples=%u cpu_thread_mean_ms=%.3f cpu_thread_max_ms=%.3f "
            "cpu_record_mean_ms=%.3f cpu_submit_wait_mean_ms=%.3f cpu_fence_wait_mean_ms=%.3f "
            "gpu_frame_samples=%u gpu_frame_mean_ms=%.3f gpu_frame_max_ms=%.3f "
            "gpu_left_mean_ms=%.3f gpu_right_mean_ms=%.3f",
            std::chrono::duration<double>(now - runStart).count(), frame.predictedDisplayPeriod / 1e6, view, meshLod,
            rendered, paused, noRender, invalidViews, discarded, predictedGaps,
            cpuWall.mean(), cpuWall.max(), cpuThread.count, cpuThread.mean(), cpuThread.max(),
            cpuRecord.mean(), cpuSubmitWait.mean(), cpuFenceWait.mean(), gpuFrame.count, gpuFrame.mean(), gpuFrame.max(),
            gpuEyes[0].mean(), gpuEyes[1].mean());
        *this = {
            .runStart = runStart,
            .lastReport = now,
            .workload = workload,
            .previousDisplayTime = previousDisplayTime,
            .previousPeriod = previousPeriod,
        };
        return true;
    }
};

std::optional<Milliseconds> threadCpuTime() {
    timespec value{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) != 0) {
        return std::nullopt;
    }
    return std::chrono::seconds{value.tv_sec} + std::chrono::nanoseconds{value.tv_nsec};
}

struct ViewerInput {
    ViewerTableInput table;
    XrActionStateBoolean picker{};
    XrActionStateBoolean cycleVessels{};
    XrActionStateBoolean resetPlacement{};
    XrActionStateBoolean toggleHud{};
    bool focused = false;
    bool actionsSynced = false;
};

enum class ViewerInputSource { None, Controllers, Hands };
enum class RoomDataPermission : jint { Denied, Pending, Granted };

struct ViewerControllerBindings {
    std::vector<XrActionSuggestedBinding> touch;
    std::vector<XrActionSuggestedBinding> simple;
};

class XrApp {
public:
    XrApp(ANativeActivity* activity, JNIEnv* env, LaunchOptions options)
        : activity_(activity), env_(env), options_(options) {}
    ~XrApp();
    XrApp(const XrApp&) = delete;
    XrApp& operator=(const XrApp&) = delete;

    void initialize(const std::function<void()>& pollStartupEvents);
    void openRequestedPair(JNIEnv* env, DicomInbox& inbox);
    void openRequestedSpeed(JNIEnv* env, DicomInbox& inbox);
    void updateViewerMode(JNIEnv* env);
    bool pollEvents();
    ViewerInput pollViewerActions();
    void openRequestedDicom(JNIEnv* env, const DicomInbox& inbox);
    void receiveDicomVolume(JNIEnv* env, DicomInbox& inbox, const std::function<bool()>& pollUploadEvents);
    void renderFrame(bool canPresent, DicomInbox* inbox, const ViewerInput& input);
    bool running() const { return running_; }
    bool userPresent() const { return userPresent_; }

private:
    void initializeInstance();
    std::vector<XrViewConfigurationView> initializeSystem();
    void initializeViewerActions();
    ViewerControllerBindings initializeViewerControllerActions();
    ViewerControllerInputs locateViewerControllers(XrTime displayTime);
    void initializeViewerHands();
    void destroyViewerHands() noexcept;
    ViewerHandInputs locateViewerHands(XrTime displayTime) const;
    void updateViewerInteraction(const XrPosef& head, XrTime displayTime, XrDuration displayPeriod,
                                 DicomInbox* inbox, const ViewerInput& input);
    void cancelViewerInput();
    RoomDataPermission roomDataPermission(bool request) const;
    void updateRoomTables(XrTime displayTime, bool passthrough, const std::optional<XrPosef>& head);
    void reportViewerInteractionProfiles() const;
    void createSwapchains(const std::vector<XrViewConfigurationView>& config,
                          const std::function<void()>& pollStartupEvents);
    XrSpace createSpace(XrReferenceSpaceType type) const;
    void initializePassthrough();
    void togglePassthrough();
    void destroyPassthrough() noexcept;
    void disablePassthrough(const char* reason) noexcept;
    void onPassthroughEvent(XrPassthroughStateChangedFlagsFB flags, const char* source);
    void initializeMetrics();
    void configureRefreshRate();
    void reportMetrics();
    StereoDrawTiming renderStereo(const std::array<XrView, eyeCount>& views, const XrPosef& head,
                                  bool passthrough, DrawCpuTiming* cpuTiming);
    bool renderProjection(const XrFrameState& frame, bool passthrough,
                          std::array<XrCompositionLayerProjectionView, eyeCount>& projectionViews,
                          StereoDrawTiming& gpuTiming, DrawCpuTiming* cpuTiming,
                          DicomInbox* inbox, const ViewerInput& input);

    struct ViewerController {
        XrPath hand = XR_NULL_PATH;
        XrSpace aim = XR_NULL_HANDLE;
        XrSpace grip = XR_NULL_HANDLE;
        std::optional<std::array<bool, 2>> reportedActivity;
    };

    struct ActivePair {
        CtPackageImport package;
        DicomSeriesGeometry geometry;
        std::size_t meshIndexCount;
    };

    ANativeActivity* activity_;
    JNIEnv* env_;
    LaunchOptions options_;
    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId system_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace localSpace_ = XR_NULL_HANDLE;
    XrSpace headSpace_ = XR_NULL_HANDLE;
    std::deque<XrEventDataReferenceSpaceChangePending> pendingLocalChanges_;
    RoomTables roomTables_;
    jmethodID roomDataPermissionMethod_ = nullptr;
    std::optional<FrameClock::time_point> roomPermissionDeadline_;
    bool roomPermissionDenied_ = false;
    XrActionSet dicomActions_ = XR_NULL_HANDLE;
    XrAction dicomPicker_ = XR_NULL_HANDLE;
    XrAction tableMove_ = XR_NULL_HANDLE;
    XrAction tableYaw_ = XR_NULL_HANDLE;
    XrAction tableZoom_ = XR_NULL_HANDLE;
    XrAction tableHeight_ = XR_NULL_HANDLE;
    XrAction vesselPreset_ = XR_NULL_HANDLE;
    XrAction resetViewer_ = XR_NULL_HANDLE;
    XrAction toggleHud_ = XR_NULL_HANDLE;
    XrAction controllerSqueeze_ = XR_NULL_HANDLE;
    XrAction controllerTrigger_ = XR_NULL_HANDLE;
    XrAction controllerAim_ = XR_NULL_HANDLE;
    std::array<ViewerController, 2> viewerControllers_{};
    std::array<XrHandTrackerEXT, 2> viewerHands_{};
    PFN_xrDestroyHandTrackerEXT destroyHandTracker_ = nullptr;
    PFN_xrLocateHandJointsEXT locateHandJoints_ = nullptr;
    ViewerInputSource viewerInputSource_ = ViewerInputSource::None;
    std::array<XrSwapchain, eyeCount> swapchains_{};
    std::array<XrExtent2Di, eyeCount> sizes_{};
    VulkanRenderer graphics_;
    std::optional<ActivePair> activePair_;
    bool switchingSpeed_ = false;
    XrPassthroughFB passthrough_ = XR_NULL_HANDLE;
    XrPassthroughLayerFB passthroughLayer_ = XR_NULL_HANDLE;
    PFN_xrDestroyPassthroughFB destroyFeature_ = nullptr;
    PFN_xrDestroyPassthroughLayerFB destroyLayer_ = nullptr;
    PFN_xrPassthroughStartFB startPassthrough_ = nullptr;
    PFN_xrPassthroughPauseFB pausePassthrough_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB getDisplayRefreshRate_ = nullptr;
    PFN_xrQueryPerformanceMetricsCounterMETA queryPerformanceCounter_ = nullptr;
    XrPath compositorDrops_ = XR_NULL_PATH;
    AThermalManager* thermal_ = nullptr;
    FrameMetrics metrics_;
    uint32_t passthroughFrames_ = 0;
    bool passthroughAllowed_ = false;
    bool passthroughEnabled_ = true;
    bool passthroughToggleRequested_ = false;
    bool refreshRateAvailable_ = false;
    bool runtimeMetricsAvailable_ = false;
    bool touchPlusAvailable_ = false;
    bool handTrackingAvailable_ = false;
    bool roomTablesAvailable_ = false;
    bool handDataSourceAvailable_ = false;
    bool userPresenceAvailable_ = false;
    bool userPresent_ = true;
    bool controllerInputArmed_ = false;
    bool viewerPickerRequested_ = false;
    bool focused_ = false;
    bool running_ = false;
    bool exitRequested_ = false;
    bool firstFrame_ = true;
};

XrApp::~XrApp() {
    if (thermal_) {
        AThermal_releaseManager(thermal_);
    }
    destroyPassthrough();
    graphics_.destroyEyeTargets();
    if (session_ != XR_NULL_HANDLE) {
        roomTables_.stop();
        destroyViewerHands();
        for (XrSwapchain swapchain : swapchains_) {
            if (swapchain != XR_NULL_HANDLE) {
                xrDestroySwapchain(swapchain);
            }
        }
        if (headSpace_ != XR_NULL_HANDLE) {
            xrDestroySpace(headSpace_);
        }
        if (localSpace_ != XR_NULL_HANDLE) {
            xrDestroySpace(localSpace_);
        }
        for (const auto& controller : viewerControllers_) {
            if (controller.aim != XR_NULL_HANDLE) {
                xrDestroySpace(controller.aim);
            }
            if (controller.grip != XR_NULL_HANDLE) {
                xrDestroySpace(controller.grip);
            }
        }
        xrDestroySession(session_);
    }
    if (instance_ != XR_NULL_HANDLE) {
        if (dicomActions_ != XR_NULL_HANDLE) {
            xrDestroyActionSet(dicomActions_);
        }
        xrDestroyInstance(instance_);
    }
}

void XrApp::initializeInstance() {
    const auto initializeLoader = xrFunction<PFN_xrInitializeLoaderKHR>(
        XR_NULL_HANDLE, "xrInitializeLoaderKHR");
    XrLoaderInitInfoAndroidKHR loaderInfo{.type = XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loaderInfo.applicationVM = activity_->vm;
    loaderInfo.applicationContext = activity_->clazz;
    checkXr(XR_NULL_HANDLE,
            initializeLoader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&loaderInfo)),
            "xrInitializeLoaderKHR");

    const auto extensions = enumerate<XrExtensionProperties>(
        instance_, "xrEnumerateInstanceExtensionProperties",
        [](uint32_t capacity, uint32_t* count, XrExtensionProperties* data) {
            const XrResult result = xrEnumerateInstanceExtensionProperties(nullptr, capacity, count, data);
            if (result == XR_ERROR_RUNTIME_UNAVAILABLE) {
                throw std::runtime_error("Android reports no available OpenXR runtime "
                                         "(XR_ERROR_RUNTIME_UNAVAILABLE).");
            }
            return result;
        },
        XrExtensionProperties{.type = XR_TYPE_EXTENSION_PROPERTIES});
    const auto available = [&extensions](std::string_view name) {
        return std::any_of(extensions.begin(), extensions.end(), [name](const auto& extension) {
            return extension.extensionName == name;
        });
    };
    std::vector<const char*> enabled{
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
        XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME,
    };
    for (const char* extension : enabled) {
        if (!available(extension)) {
            throw std::runtime_error(std::string("The OpenXR runtime needs the ") +
                                     extension + " extension to run this app.");
        }
    }
    if (!options_.stereoTest) {
        refreshRateAvailable_ = available(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        if (refreshRateAvailable_) {
            enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        }
    }
    runtimeMetricsAvailable_ = options_.renderBenchmark && available(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
    if (runtimeMetricsAvailable_) {
        enabled.push_back(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
    }
    if (options_.viewerInputEnabled()) {
        touchPlusAvailable_ = available(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        if (touchPlusAvailable_) {
            enabled.push_back(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        }
    }
    userPresenceAvailable_ = available(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
    if (userPresenceAvailable_) {
        enabled.push_back(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
    }
    if (options_.forceOpaque) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "Opaque VR forced by launch option");
    } else if (available(XR_FB_PASSTHROUGH_EXTENSION_NAME)) {
        enabled.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);
        passthroughAllowed_ = true;
    } else {
        __android_log_print(ANDROID_LOG_INFO, logTag, "XR_FB_passthrough unavailable; using opaque VR");
    }
    const auto controllerExtensionCount = enabled.size();
    handTrackingAvailable_ = options_.viewerInputEnabled() && available(XR_EXT_HAND_TRACKING_EXTENSION_NAME) &&
                             available(XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME);
    if (handTrackingAvailable_) {
        enabled.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
        enabled.push_back(XR_FB_HAND_TRACKING_AIM_EXTENSION_NAME);
        handDataSourceAvailable_ = available(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
        if (handDataSourceAvailable_) {
            enabled.push_back(XR_EXT_HAND_TRACKING_DATA_SOURCE_EXTENSION_NAME);
        }
    }
    const auto handExtensionCount = enabled.size();
    roomTablesAvailable_ = !DICOMNAV_CAMERA_PROBE_ENABLED && handTrackingAvailable_ && passthroughAllowed_ &&
        std::ranges::all_of(roomTableExtensions, available);
    if (roomTablesAvailable_) {
        enabled.insert(enabled.end(), roomTableExtensions.begin(), roomTableExtensions.end());
    }
    for (const auto& extension : extensions) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR extension available: %s v%u",
                            extension.extensionName, extension.extensionVersion);
    }
    XrInstanceCreateInfoAndroidKHR androidInfo{.type = XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    androidInfo.applicationVM = activity_->vm;
    androidInfo.applicationActivity = activity_->clazz;
    XrInstanceCreateInfo info{.type = XR_TYPE_INSTANCE_CREATE_INFO};
    info.next = &androidInfo;
    constexpr char name[] = "DicomNavXR";
    std::copy(std::begin(name), std::end(name), info.applicationInfo.applicationName);
    info.applicationInfo.applicationVersion = 1;
    // Meta applies the hand aim and joint-location flag corrections at API version 1.1.49.
    constexpr XrVersion controllerApiVersion = XR_MAKE_VERSION(1, 0, 0);
    constexpr XrVersion handApiVersion = XR_MAKE_VERSION(1, 1, 54);
    info.applicationInfo.apiVersion = handTrackingAvailable_ ? handApiVersion : controllerApiVersion;
    info.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
    info.enabledExtensionNames = enabled.data();
    auto result = xrCreateInstance(&info, &instance_);
    if (result == XR_ERROR_EXTENSION_NOT_PRESENT && roomTablesAvailable_) {
        roomTablesAvailable_ = false;
        enabled.resize(handExtensionCount);
        info.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
        info.enabledExtensionNames = enabled.data();
        result = xrCreateInstance(&info, &instance_);
    }
    if (result == XR_ERROR_API_VERSION_UNSUPPORTED && handTrackingAvailable_) {
        handTrackingAvailable_ = false;
        handDataSourceAvailable_ = false;
        roomTablesAvailable_ = false;
        enabled.resize(controllerExtensionCount);
        info.applicationInfo.apiVersion = controllerApiVersion;
        info.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
        info.enabledExtensionNames = enabled.data();
        result = xrCreateInstance(&info, &instance_);
    }
    checkXr(XR_NULL_HANDLE, result, "xrCreateInstance");
    for (const char* extension : enabled) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR extension enabled: %s", extension);
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR API requested: %u.%u.%u",
                        static_cast<unsigned>(XR_VERSION_MAJOR(info.applicationInfo.apiVersion)),
                        static_cast<unsigned>(XR_VERSION_MINOR(info.applicationInfo.apiVersion)),
                        static_cast<unsigned>(XR_VERSION_PATCH(info.applicationInfo.apiVersion)));

    XrInstanceProperties properties{.type = XR_TYPE_INSTANCE_PROPERTIES};
    checkXr(instance_, xrGetInstanceProperties(instance_, &properties), "xrGetInstanceProperties");
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR runtime: %s %u.%u.%u", properties.runtimeName,
                        static_cast<unsigned>(XR_VERSION_MAJOR(properties.runtimeVersion)),
                        static_cast<unsigned>(XR_VERSION_MINOR(properties.runtimeVersion)),
                        static_cast<unsigned>(XR_VERSION_PATCH(properties.runtimeVersion)));
}

std::vector<XrViewConfigurationView> XrApp::initializeSystem() {
    XrSystemGetInfo get{.type = XR_TYPE_SYSTEM_GET_INFO};
    get.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    checkXr(instance_, xrGetSystem(instance_, &get, &system_), "xrGetSystem");
    XrSystemUserPresencePropertiesEXT presence{.type = XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT};
    XrSystemHandTrackingPropertiesEXT handTracking{.type = XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
    handTracking.next = userPresenceAvailable_ ? &presence : nullptr;
    XrSystemProperties properties{.type = XR_TYPE_SYSTEM_PROPERTIES};
    properties.next = handTrackingAvailable_ ? static_cast<void*>(&handTracking) : handTracking.next;
    checkXr(instance_, xrGetSystemProperties(instance_, system_, &properties),
            "xrGetSystemProperties");
    userPresenceAvailable_ = presence.supportsUserPresence == XR_TRUE;
    handTrackingAvailable_ = handTracking.supportsHandTracking == XR_TRUE;
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR system: %s", properties.systemName);

    const auto configs = enumerate<XrViewConfigurationType>(
        instance_, "xrEnumerateViewConfigurations",
        [this](uint32_t capacity, uint32_t* count, XrViewConfigurationType* data) {
            return xrEnumerateViewConfigurations(instance_, system_, capacity, count, data);
        });
    if (std::find(configs.begin(), configs.end(), stereo) == configs.end()) {
        throw std::runtime_error("The OpenXR runtime reports no primary stereo view configuration.");
    }
    const auto blendModes = enumerate<XrEnvironmentBlendMode>(
        instance_, "xrEnumerateEnvironmentBlendModes",
        [this](uint32_t capacity, uint32_t* count, XrEnvironmentBlendMode* data) {
            return xrEnumerateEnvironmentBlendModes(instance_, system_, stereo, capacity, count, data);
        });
    if (std::find(blendModes.begin(), blendModes.end(), opaque) == blendModes.end()) {
        throw std::runtime_error("The OpenXR runtime reports no opaque stereo blend mode.");
    }
    if (passthroughAllowed_) {
        XrSystemPassthroughPropertiesFB feature{.type = XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB};
        properties.next = &feature;
        const XrResult result = xrGetSystemProperties(instance_, system_, &properties);
        if (XR_FAILED(result)) {
            const std::string reason = "Passthrough system query returned " + xrError(instance_, result);
            disablePassthrough(reason.c_str());
        } else if (!feature.supportsPassthrough || properties.graphicsProperties.maxLayerCount < 2) {
            disablePassthrough("OpenXR system does not support the required passthrough layers");
        }
    }
    auto views = enumerate<XrViewConfigurationView>(
        instance_, "xrEnumerateViewConfigurationViews",
        [this](uint32_t capacity, uint32_t* count, XrViewConfigurationView* data) {
            return xrEnumerateViewConfigurationViews(instance_, system_, stereo, capacity, count, data);
        },
        XrViewConfigurationView{.type = XR_TYPE_VIEW_CONFIGURATION_VIEW});
    if (views.size() != eyeCount) {
        throw std::runtime_error("The OpenXR runtime reports an unexpected number of stereo views.");
    }
    return views;
}

XrSpace XrApp::createSpace(XrReferenceSpaceType type) const {
    XrReferenceSpaceCreateInfo info{.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    info.referenceSpaceType = type;
    info.poseInReferenceSpace.orientation.w = 1.0f;
    XrSpace space = XR_NULL_HANDLE;
    checkXr(instance_, xrCreateReferenceSpace(session_, &info, &space), "xrCreateReferenceSpace");
    return space;
}

void XrApp::initialize(const std::function<void()>& pollStartupEvents) {
    initializeInstance();
    pollStartupEvents();
    const auto views = initializeSystem();
    graphics_.createDevice(instance_, system_);
    pollStartupEvents();
    const auto binding = graphics_.graphicsBinding();
    XrSessionCreateInfo info{.type = XR_TYPE_SESSION_CREATE_INFO};
    info.next = &binding;
    info.systemId = system_;
    checkXr(instance_, xrCreateSession(instance_, &info, &session_), "xrCreateSession");
    localSpace_ = createSpace(XR_REFERENCE_SPACE_TYPE_LOCAL);
    headSpace_ = createSpace(XR_REFERENCE_SPACE_TYPE_VIEW);
    if (roomTablesAvailable_) {
        const jclass activityClass = env_->GetObjectClass(activity_->clazz);
        if (activityClass) {
            roomDataPermissionMethod_ = env_->GetMethodID(activityClass, "roomDataPermission", "(Z)I");
            env_->DeleteLocalRef(activityClass);
        }
        if (!clearJavaException(env_) && roomDataPermissionMethod_) {
            roomTables_.initialize(instance_, session_);
        }
    }
    createSwapchains(views, pollStartupEvents);
    if (options_.meshBenchmark) {
        loadSyntheticBenchmarkMesh(activity_->internalDataPath, graphics_);
    }
    if (options_.viewerInputEnabled()) {
        initializeViewerHands();
        try {
            initializeViewerActions();
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "M3 picker input unavailable: %s", error.what());
            dicomPicker_ = XR_NULL_HANDLE;
            tableMove_ = XR_NULL_HANDLE;
            tableYaw_ = XR_NULL_HANDLE;
            tableZoom_ = XR_NULL_HANDLE;
            if (!locateHandJoints_) {
                graphics_.setDicomImportStatus(DicomImportStatus::PickerUnavailable);
            }
        }
    }
    if (options_.renderBenchmark) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "Render benchmark enabled: render_scale_percent=%d",
                            options_.renderScalePercent);
        initializeMetrics();
    }
}

void XrApp::initializeViewerActions() {
    const XrActionSetCreateInfo actionSet{
        .type = XR_TYPE_ACTION_SET_CREATE_INFO,
        .actionSetName = "research_viewer",
        .localizedActionSetName = "Research viewer",
    };
    checkXr(instance_, xrCreateActionSet(instance_, &actionSet, &dicomActions_), "xrCreateActionSet");
    const XrActionCreateInfo action{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "open_dicom",
        .actionType = XR_ACTION_TYPE_BOOLEAN_INPUT,
        .localizedActionName = "Open DICOM folder",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &action, &dicomPicker_), "xrCreateAction");
    const XrActionCreateInfo move{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "move_table",
        .actionType = XR_ACTION_TYPE_VECTOR2F_INPUT,
        .localizedActionName = "Move CT and table",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &move, &tableMove_), "xrCreateAction (table move)");
    const XrActionCreateInfo yaw{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "rotate_table",
        .actionType = XR_ACTION_TYPE_FLOAT_INPUT,
        .localizedActionName = "Rotate CT and table",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &yaw, &tableYaw_), "xrCreateAction (table yaw)");
    const XrActionCreateInfo zoom{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "zoom_table",
        .actionType = XR_ACTION_TYPE_FLOAT_INPUT,
        .localizedActionName = "Zoom CT and table",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &zoom, &tableZoom_), "xrCreateAction (table zoom)");
    const XrActionCreateInfo height{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "table_height_modifier",
        .actionType = XR_ACTION_TYPE_BOOLEAN_INPUT,
        .localizedActionName = "Move CT and table vertically",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &height, &tableHeight_), "xrCreateAction (table height)");
    const XrActionCreateInfo vessels{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "cycle_vessel_preset",
        .actionType = XR_ACTION_TYPE_BOOLEAN_INPUT,
        .localizedActionName = "Cycle vessel HU windows",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &vessels, &vesselPreset_), "xrCreateAction (vessel preset)");
    const XrActionCreateInfo reset{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "reset_viewer",
        .actionType = XR_ACTION_TYPE_BOOLEAN_INPUT,
        .localizedActionName = "Reset CT placement",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &reset, &resetViewer_), "xrCreateAction (viewer reset)");
    const XrActionCreateInfo hud{
        .type = XR_TYPE_ACTION_CREATE_INFO,
        .actionName = "toggle_viewer_hud",
        .actionType = XR_ACTION_TYPE_BOOLEAN_INPUT,
        .localizedActionName = "Toggle viewer HUD",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &hud, &toggleHud_), "xrCreateAction (viewer HUD)");
    ViewerControllerBindings controllerBindings;
    try {
        controllerBindings = initializeViewerControllerActions();
    } catch (const std::exception& error) {
        controllerSqueeze_ = XR_NULL_HANDLE;
        controllerTrigger_ = XR_NULL_HANDLE;
        controllerAim_ = XR_NULL_HANDLE;
        __android_log_print(ANDROID_LOG_WARN, logTag, "Viewer controller input unavailable: %s", error.what());
    }
    constexpr char touchPicker[] = "/user/hand/right/input/a/click";
    struct Profile {
        const char* path;
        const char* picker;
        bool touch;
    };
    std::vector<Profile> profiles{
        {"/interaction_profiles/oculus/touch_controller", touchPicker, true},
        {"/interaction_profiles/khr/simple_controller", "/user/hand/right/input/select/click", false},
    };
    if (touchPlusAvailable_) {
        profiles.push_back({"/interaction_profiles/meta/touch_controller_plus", touchPicker, true});
    }
    const auto toPath = [&](const char* name) {
        XrPath path = XR_NULL_PATH;
        checkXr(instance_, xrStringToPath(instance_, name, &path), "xrStringToPath (viewer binding)");
        return path;
    };
    const std::array touchBindings{
        XrActionSuggestedBinding{resetViewer_, toPath("/user/hand/right/input/b/click")},
        XrActionSuggestedBinding{tableMove_, toPath("/user/hand/right/input/thumbstick")},
        XrActionSuggestedBinding{tableYaw_, toPath("/user/hand/left/input/thumbstick/x")},
        XrActionSuggestedBinding{tableZoom_, toPath("/user/hand/left/input/thumbstick/y")},
        XrActionSuggestedBinding{tableHeight_, toPath("/user/hand/left/input/x/click")},
        XrActionSuggestedBinding{vesselPreset_, toPath("/user/hand/left/input/y/click")},
        XrActionSuggestedBinding{toggleHud_, toPath("/user/hand/right/input/thumbstick/click")},
    };
    const XrActionSuggestedBinding menuReset{resetViewer_, toPath("/user/hand/left/input/menu/click")};
    bool supported = false;
    for (const auto& [profile, picker, touch] : profiles) {
        const auto profilePath = toPath(profile);
        std::vector<XrActionSuggestedBinding> suggestions{{dicomPicker_, toPath(picker)}};
        const auto& poseAndButtons = touch ? controllerBindings.touch : controllerBindings.simple;
        suggestions.insert(suggestions.end(), poseAndButtons.begin(), poseAndButtons.end());
        if (touch) {
            suggestions.insert(suggestions.end(), touchBindings.begin(), touchBindings.end());
        }
        suggestions.push_back(menuReset);
        const auto suggest = [&](const auto& candidates) {
            const XrInteractionProfileSuggestedBinding bindings{
                .type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
                .interactionProfile = profilePath,
                .countSuggestedBindings = static_cast<uint32_t>(candidates.size()),
                .suggestedBindings = candidates.data(),
            };
            const XrResult result = xrSuggestInteractionProfileBindings(instance_, &bindings);
            if (result != XR_ERROR_PATH_UNSUPPORTED) {
                checkXr(instance_, result, "xrSuggestInteractionProfileBindings (viewer)");
            }
            return result;
        };
        if (suggest(suggestions) != XR_ERROR_PATH_UNSUPPORTED) {
            supported = true;
            continue;
        }

        // A successful suggestion replaces the entire set for the profile.
        // Retry with accepted bindings plus one candidate to isolate a rejected path.
        std::vector<XrActionSuggestedBinding> accepted{suggestions.front()};
        if (suggest(accepted) == XR_ERROR_PATH_UNSUPPORTED) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "Viewer profile unavailable: %s", profile);
            continue;
        }
        supported = true;
        for (auto binding = std::next(suggestions.begin()); binding != suggestions.end(); ++binding) {
            accepted.push_back(*binding);
            if (suggest(accepted) == XR_ERROR_PATH_UNSUPPORTED) {
                char path[XR_MAX_PATH_LENGTH]{};
                uint32_t length = 0;
                xrPathToString(instance_, binding->binding, sizeof(path), &length, path);
                __android_log_print(ANDROID_LOG_WARN, logTag, "Viewer binding unavailable: %s %s", profile, path);
                accepted.pop_back();
            }
        }
    }
    if (!supported) {
        throw std::runtime_error("No supported interaction profile for the DICOM picker");
    }
    const XrSessionActionSetsAttachInfo attach{
        .type = XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO,
        .countActionSets = 1,
        .actionSets = &dicomActions_,
    };
    checkXr(instance_, xrAttachSessionActionSets(session_, &attach), "xrAttachSessionActionSets");
}

ViewerControllerBindings XrApp::initializeViewerControllerActions() {
    // Visit the right hand first when both hands select in the same frame.
    constexpr std::array hands{"/user/hand/right", "/user/hand/left"};
    const auto toPath = [&](const char* name) {
        XrPath path = XR_NULL_PATH;
        checkXr(instance_, xrStringToPath(instance_, name, &path), "xrStringToPath (viewer controller)");
        return path;
    };
    const std::array handPaths{toPath(hands[0]), toPath(hands[1])};
    const auto createAction = [&](XrActionType type, const char* name, const char* label) {
        XrActionCreateInfo info{
            .type = XR_TYPE_ACTION_CREATE_INFO,
            .actionType = type,
            .countSubactionPaths = static_cast<uint32_t>(handPaths.size()),
            .subactionPaths = handPaths.data(),
        };
        std::snprintf(info.actionName, sizeof(info.actionName), "%s", name);
        std::snprintf(info.localizedActionName, sizeof(info.localizedActionName), "%s", label);
        XrAction action = XR_NULL_HANDLE;
        checkXr(instance_, xrCreateAction(dicomActions_, &info, &action), "xrCreateAction (viewer controller)");
        return action;
    };
    controllerSqueeze_ = createAction(XR_ACTION_TYPE_FLOAT_INPUT, "grab_voi", "Grab CT or CT window");
    controllerTrigger_ = createAction(XR_ACTION_TYPE_FLOAT_INPUT, "viewer_trigger", "Select or move CT window");
    controllerAim_ = createAction(XR_ACTION_TYPE_POSE_INPUT, "voi_controller_aim", "Viewer aiming pose");
    const XrAction grip = createAction(XR_ACTION_TYPE_POSE_INPUT, "voi_controller_grip", "Viewer grip pose");
    const auto createActionSpace = [&](XrAction action, XrPath hand, XrSpace& space) {
        XrActionSpaceCreateInfo info{
            .type = XR_TYPE_ACTION_SPACE_CREATE_INFO,
            .action = action,
            .subactionPath = hand,
        };
        info.poseInActionSpace.orientation.w = 1.0f;
        checkXr(instance_, xrCreateActionSpace(session_, &info, &space), "xrCreateActionSpace (viewer controller)");
    };
    ViewerControllerBindings bindings;
    for (std::size_t hand = 0; hand < hands.size(); ++hand) {
        auto& controller = viewerControllers_[hand];
        controller.hand = handPaths[hand];
        createActionSpace(controllerAim_, controller.hand, controller.aim);
        createActionSpace(grip, controller.hand, controller.grip);
        const std::string inputPath = std::string(hands[hand]) + "/input/";
        const XrActionSuggestedBinding aim{controllerAim_, toPath((inputPath + "aim/pose").c_str())};
        bindings.touch.push_back(aim);
        bindings.touch.push_back({controllerTrigger_, toPath((inputPath + "trigger/value").c_str())});
        bindings.touch.push_back({controllerSqueeze_, toPath((inputPath + "squeeze/value").c_str())});
        const XrActionSuggestedBinding gripBinding{grip, toPath((inputPath + "grip/pose").c_str())};
        bindings.touch.push_back(gripBinding);
        bindings.simple.insert(bindings.simple.end(), {aim, gripBinding});
        // On the simple profile, right Select opens the picker. Left Select clicks HUD buttons.
        if (hand == 1) {
            bindings.simple.push_back({controllerTrigger_, toPath((inputPath + "select/click").c_str())});
        }
    }
    return bindings;
}

void XrApp::reportViewerInteractionProfiles() const {
    for (std::size_t hand = 0; hand < viewerControllers_.size(); ++hand) {
        const auto path = viewerControllers_[hand].hand;
        if (path == XR_NULL_PATH) {
            continue;
        }
        XrInteractionProfileState state{.type = XR_TYPE_INTERACTION_PROFILE_STATE};
        if (xrGetCurrentInteractionProfile(session_, path, &state) != XR_SUCCESS) {
            continue;
        }
        char name[XR_MAX_PATH_LENGTH] = "none";
        if (state.interactionProfile != XR_NULL_PATH) {
            uint32_t length = 0;
            xrPathToString(instance_, state.interactionProfile, sizeof(name), &length, name);
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer profile hand=%s profile=%s",
                            hand == 0 ? "right" : "left", name);
    }
}

ViewerControllerInputs XrApp::locateViewerControllers(XrTime displayTime) {
    ViewerControllerInputs inputs{};
    if (controllerAim_ == XR_NULL_HANDLE) {
        return inputs;
    }
    const auto locate = [&](XrSpace space) -> std::optional<ColumnMajorMatrix> {
        constexpr XrSpaceLocationFlags tracked = XR_SPACE_LOCATION_POSITION_VALID_BIT |
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
            XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        XrSpaceLocation location{.type = XR_TYPE_SPACE_LOCATION};
        if (xrLocateSpace(space, localSpace_, displayTime, &location) != XR_SUCCESS ||
            (location.locationFlags & tracked) != tracked) {
            return std::nullopt;
        }
        const auto matrix = detail::matrixFromPose(location.pose);
        if (!std::all_of(matrix.begin(), matrix.end(), [](float element) { return std::isfinite(element); })) {
            return std::nullopt;
        }
        return matrix;
    };
    const auto readFloat = [&](XrAction action, XrPath hand) -> std::optional<float> {
        const XrActionStateGetInfo get{
            .type = XR_TYPE_ACTION_STATE_GET_INFO,
            .action = action,
            .subactionPath = hand,
        };
        XrActionStateFloat state{.type = XR_TYPE_ACTION_STATE_FLOAT};
        if (xrGetActionStateFloat(session_, &get, &state) == XR_SUCCESS && state.isActive) {
            return state.currentState;
        }
        return std::nullopt;
    };
    for (std::size_t hand = 0; hand < viewerControllers_.size(); ++hand) {
        auto& controller = viewerControllers_[hand];
        auto& input = inputs[hand];
        input.squeeze = readFloat(controllerSqueeze_, controller.hand);
        input.trigger = readFloat(controllerTrigger_, controller.hand);
        if (const auto grip = locate(controller.grip)) {
            input.grip = Transform<LocalSpace, ControllerGripSpace>{*grip};
        }
        const XrActionStateGetInfo getAim{
            .type = XR_TYPE_ACTION_STATE_GET_INFO,
            .action = controllerAim_,
            .subactionPath = controller.hand,
        };
        XrActionStatePose aimState{.type = XR_TYPE_ACTION_STATE_POSE};
        const bool aimActive = xrGetActionStatePose(session_, &getAim, &aimState) == XR_SUCCESS && aimState.isActive;
        if (aimActive) {
            if (const auto aim = locate(controller.aim)) {
                input.aim = Transform<LocalSpace, ControllerAimSpace>{*aim};
            }
        }
        const std::array activity{aimActive, input.trigger.has_value()};
        if (controller.reportedActivity != activity) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer input hand=%s aim_active=%d trigger_active=%d",
                                hand == 0 ? "right" : "left", activity[0], activity[1]);
            controller.reportedActivity = activity;
        }
    }
    return inputs;
}

void XrApp::initializeViewerHands() {
    if (!handTrackingAvailable_) {
        return;
    }
    try {
        const auto create = xrFunction<PFN_xrCreateHandTrackerEXT>(instance_, "xrCreateHandTrackerEXT");
        destroyHandTracker_ = xrFunction<PFN_xrDestroyHandTrackerEXT>(instance_, "xrDestroyHandTrackerEXT");
        locateHandJoints_ = xrFunction<PFN_xrLocateHandJointsEXT>(instance_, "xrLocateHandJointsEXT");
        XrHandTrackingDataSourceEXT unobstructed = XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;
        const XrHandTrackingDataSourceInfoEXT dataSource{
            .type = XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT,
            .requestedDataSourceCount = 1,
            .requestedDataSources = &unobstructed,
        };
        constexpr std::array hands{XR_HAND_RIGHT_EXT, XR_HAND_LEFT_EXT};
        for (std::size_t hand = 0; hand < hands.size(); ++hand) {
            const XrHandTrackerCreateInfoEXT createInfo{
                .type = XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT,
                .next = handDataSourceAvailable_ ? &dataSource : nullptr,
                .hand = hands[hand],
                .handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT,
            };
            checkXr(instance_, create(session_, &createInfo, &viewerHands_[hand]), "xrCreateHandTrackerEXT");
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer hand trackers created");
    } catch (const std::exception& error) {
        destroyViewerHands();
        __android_log_print(ANDROID_LOG_WARN, logTag, "Viewer hand input unavailable: %s", error.what());
    }
}

void XrApp::destroyViewerHands() noexcept {
    for (auto& tracker : viewerHands_) {
        if (tracker != XR_NULL_HANDLE) {
            destroyHandTracker_(tracker);
            tracker = XR_NULL_HANDLE;
        }
    }
    locateHandJoints_ = nullptr;
}

ViewerHandInputs XrApp::locateViewerHands(XrTime displayTime) const {
    ViewerHandInputs inputs{};
    if (!locateHandJoints_) {
        return inputs;
    }
    const XrHandJointsLocateInfoEXT info{
        .type = XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT,
        .baseSpace = localSpace_,
        .time = displayTime,
    };
    const auto trackedPose = [](const XrPosef& pose) -> std::optional<ColumnMajorMatrix> {
        const auto [x, y, z, w] = pose.orientation;
        const float normSquared = x * x + y * y + z * z + w * w;
        if (!std::isfinite(normSquared) || std::abs(normSquared - 1.0f) > 0.01f) {
            return std::nullopt;
        }
        const auto matrix = detail::matrixFromPose(pose);
        if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); })) {
            return std::nullopt;
        }
        return matrix;
    };
    constexpr XrSpaceLocationFlags tracked = XR_SPACE_LOCATION_POSITION_VALID_BIT |
        XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
        XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    constexpr auto systemGesture = XR_HAND_TRACKING_AIM_SYSTEM_GESTURE_BIT_FB | XR_HAND_TRACKING_AIM_MENU_PRESSED_BIT_FB;
    for (std::size_t hand = 0; hand < viewerHands_.size(); ++hand) {
        std::array<XrHandJointLocationEXT, XR_HAND_JOINT_COUNT_EXT> joints{};
        XrHandTrackingDataSourceStateEXT source{.type = XR_TYPE_HAND_TRACKING_DATA_SOURCE_STATE_EXT};
        XrHandTrackingAimStateFB aim{
            .type = XR_TYPE_HAND_TRACKING_AIM_STATE_FB,
            .next = handDataSourceAvailable_ ? &source : nullptr,
        };
        XrHandJointLocationsEXT locations{
            .type = XR_TYPE_HAND_JOINT_LOCATIONS_EXT,
            .next = &aim,
            .jointCount = static_cast<uint32_t>(joints.size()),
            .jointLocations = joints.data(),
        };
        if (locateHandJoints_(viewerHands_[hand], &info, &locations) != XR_SUCCESS || !locations.isActive ||
            (handDataSourceAvailable_ && (!source.isActive || source.dataSource != XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT))) {
            continue;
        }
        auto& input = inputs[hand];
        input.active = true;
        if ((aim.status & systemGesture) != 0) {
            continue;
        }
        input.pinching = (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB) != 0;
        input.middlePinching = (aim.status & XR_HAND_TRACKING_AIM_MIDDLE_PINCHING_BIT_FB) != 0;
        input.ringPinching = (aim.status & XR_HAND_TRACKING_AIM_RING_PINCHING_BIT_FB) != 0;
        input.littlePinching = (aim.status & XR_HAND_TRACKING_AIM_LITTLE_PINCHING_BIT_FB) != 0;
        if ((aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB) != 0) {
            if (const auto matrix = trackedPose(aim.aimPose)) {
                input.aim = Transform<LocalSpace, ViewerAimSpace>{*matrix};
            }
        }
        const auto& palm = joints[XR_HAND_JOINT_PALM_EXT];
        if ((palm.locationFlags & tracked) == tracked) {
            if (const auto matrix = trackedPose(palm.pose)) {
                input.palm = Transform<LocalSpace, HandPalmSpace>{*matrix};
            }
        }
        constexpr XrSpaceLocationFlags positionTracked =
            XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        const auto& wrist = joints[XR_HAND_JOINT_WRIST_EXT];
        if ((wrist.locationFlags & positionTracked) == positionTracked) {
            const auto [x, y, z] = wrist.pose.position;
            if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z)) {
                input.wristInLocalMetres = std::array{x, y, z};
            }
        }
    }
    return inputs;
}

ViewerInput XrApp::pollViewerActions() {
    if (!focused_) {
        return {};
    }
    if (dicomPicker_ == XR_NULL_HANDLE) {
        return {.focused = true};
    }
    const XrActiveActionSet active{dicomActions_, XR_NULL_PATH};
    const XrActionsSyncInfo sync{
        .type = XR_TYPE_ACTIONS_SYNC_INFO,
        .countActiveActionSets = 1,
        .activeActionSets = &active,
    };
    const XrResult synced = xrSyncActions(session_, &sync);
    if (synced == XR_SESSION_NOT_FOCUSED || synced == XR_SESSION_LOSS_PENDING) {
        cancelViewerInput();
        return {};
    }
    checkXr(instance_, synced, "xrSyncActions");
    const auto readButton = [&](XrAction action) {
        const XrActionStateGetInfo getButton{.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = action};
        XrActionStateBoolean button{.type = XR_TYPE_ACTION_STATE_BOOLEAN};
        checkXr(instance_, xrGetActionStateBoolean(session_, &getButton, &button), "xrGetActionStateBoolean (viewer)");
        return button;
    };
    const XrActionStateGetInfo getMove{.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = tableMove_};
    XrActionStateVector2f move{.type = XR_TYPE_ACTION_STATE_VECTOR2F};
    const XrResult moveResult = xrGetActionStateVector2f(session_, &getMove, &move);
    checkXr(instance_, moveResult, "xrGetActionStateVector2f (table move)");
    const XrActionStateGetInfo getYaw{.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = tableYaw_};
    XrActionStateFloat yaw{.type = XR_TYPE_ACTION_STATE_FLOAT};
    const XrResult yawResult = xrGetActionStateFloat(session_, &getYaw, &yaw);
    checkXr(instance_, yawResult, "xrGetActionStateFloat (table yaw)");
    const XrActionStateGetInfo getZoom{.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = tableZoom_};
    XrActionStateFloat zoom{.type = XR_TYPE_ACTION_STATE_FLOAT};
    const XrResult zoomResult = xrGetActionStateFloat(session_, &getZoom, &zoom);
    checkXr(instance_, zoomResult, "xrGetActionStateFloat (table zoom)");
    const auto height = readButton(tableHeight_);
    return {
        .table = {
            .moveX = moveResult == XR_SUCCESS && move.isActive ? move.currentState.x : 0.0f,
            .moveY = moveResult == XR_SUCCESS && move.isActive ? move.currentState.y : 0.0f,
            .yawX = yawResult == XR_SUCCESS && yaw.isActive ? yaw.currentState : 0.0f,
            .zoomY = zoomResult == XR_SUCCESS && zoom.isActive ? zoom.currentState : 0.0f,
            .heightModifier = height.isActive && height.currentState,
        },
        .picker = readButton(dicomPicker_),
        .cycleVessels = readButton(vesselPreset_),
        .resetPlacement = readButton(resetViewer_),
        .toggleHud = readButton(toggleHud_),
        .focused = true,
        .actionsSynced = true,
    };
}

void XrApp::openRequestedDicom(JNIEnv* env, const DicomInbox& inbox) {
    if (!std::exchange(viewerPickerRequested_, false) || !focused_ || !inbox.canOpenPicker()) {
        return;
    }
    bool opened = false;
#if DICOMNAV_CT_TRIAL_ENABLED
    if (options_.loadStagedHybrid) {
        opened = startStagedHybrid(env, activity_->clazz);
    } else
#endif
    if (options_.ctPackagesEnabled()) {
        DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::Staging);
        opened = startCtPackage(env, activity_->clazz,
            options_.dicomPickerEnabled() ? CtPackageRequest::ReloadOrPicker : CtPackageRequest::Reload);
    } else {
        opened = openDicomPicker(env, activity_->clazz);
    }
    if (!opened) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M3 could not open the DICOM picker");
        DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::PickerFailed);
    }
}

void XrApp::openRequestedPair(JNIEnv* env, DicomInbox& inbox) {
    if (!options_.ctPackagesEnabled() || !viewerPairRequested.load() || !inbox.canLoadPair()) {
        return;
    }
    viewerPairRequested.store(false);
    DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::Staging);
    if (!startCtPackage(env, activity_->clazz, CtPackageRequest::OpenPair, true)) {
        DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::PackageStorageFailed);
    }
}

void XrApp::openRequestedSpeed(JNIEnv* env, DicomInbox& inbox) {
    if (!graphics_.takeSpeedModeRequest() || !focused_ || !inbox.canOpenPicker() ||
        !activePair_ || !activePair_->package.speedAvailable) {
        return;
    }
    cancelViewerInput();
    const auto profile = graphics_.speedModeEnabled() ? CtPackageProfile::Baseline : CtPackageProfile::Fastest;
    DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::Staging);
    switchingSpeed_ = startCtPackageProfile(env, activity_->clazz, activePair_->package, profile);
    if (!switchingSpeed_) {
        DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::SpeedProfileFailed);
    }
}

void XrApp::updateViewerMode(JNIEnv* env) {
    const auto request = viewerLaunchRequest.exchange(ViewerLaunchRequest::None);
    auto mode = graphics_.takeViewerModeRequest();
    if (!options_.ctPackagesEnabled()) {
        return;
    }
    if (request == ViewerLaunchRequest::Mesh) {
        if (!graphics_.hasLinkedMesh()) {
            loadStandaloneMesh(env, activity_->clazz, graphics_);
        }
        mode = ViewerMode::Mesh;
    } else if (request == ViewerLaunchRequest::Volume) {
        mode = ViewerMode::Volume;
    }
    if (mode && (*mode == ViewerMode::Mesh) != graphics_.showingMesh()) {
        cancelViewerInput();
        graphics_.setViewerMode(*mode);
        metrics_ = {};
    }
}

void XrApp::updateViewerInteraction(const XrPosef& head, XrTime displayTime, XrDuration displayPeriod,
                                    DicomInbox* inbox, const ViewerInput& input) {
    auto controllers = input.actionsSynced ? locateViewerControllers(displayTime) : ViewerControllerInputs{};
    const auto hands = input.focused ? locateViewerHands(displayTime) : ViewerHandInputs{};
    const bool handsActive = std::ranges::any_of(hands, &ViewerHandInput::active);
    const bool controllersActive = input.picker.isActive || std::ranges::any_of(controllers, [](const auto& controller) {
        return controller.aim || controller.grip || controller.trigger || controller.squeeze;
    });
    const auto source = handsActive && (handDataSourceAvailable_ || !controllersActive) ? ViewerInputSource::Hands
        : controllersActive ? ViewerInputSource::Controllers : ViewerInputSource::None;
    if (source != viewerInputSource_) {
        cancelViewerInput();
        viewerInputSource_ = source;
        if (source != ViewerInputSource::None) {
            graphics_.setViewerHandControls(source == ViewerInputSource::Hands);
            __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer input source: %s",
                                source == ViewerInputSource::Hands ? "hands" : "controllers");
        }
    }
    const bool pickerAvailable = !graphics_.showingMesh() && inbox && inbox->canOpenPicker();
    if (source == ViewerInputSource::Hands) {
        const auto requests = graphics_.adjustViewerHands(head, hands, pickerAvailable,
                                                          std::chrono::nanoseconds{displayTime});
        viewerPickerRequested_ = requests.openPicker;
        passthroughToggleRequested_ = requests.togglePassthrough;
    } else if (source == ViewerInputSource::Controllers) {
        const auto down = [](const XrActionStateBoolean& action) { return action.isActive && action.currentState; };
        const auto pressed = [&down](const XrActionStateBoolean& action) {
            return down(action) && action.changedSinceLastSync;
        };
        const auto& table = input.table;
        if (!controllerInputArmed_) {
            const bool sticksNeutral = detail::viewerStickValue(table.moveX) == 0 &&
                detail::viewerStickValue(table.moveY) == 0 && detail::viewerStickValue(table.yawX) == 0 &&
                detail::viewerStickValue(table.zoomY) == 0 && !table.heightModifier;
            const bool gripsReleased = std::ranges::all_of(controllers, [](const auto& controller) {
                return controller.squeeze.value_or(0.0f) <= viewerReleaseThreshold &&
                       controller.trigger.value_or(0.0f) <= viewerReleaseThreshold;
            });
            controllerInputArmed_ = sticksNeutral && gripsReleased && !down(input.picker) &&
                !down(input.toggleHud) && !down(input.cycleVessels) && !down(input.resetPlacement);
        }
        if (controllerInputArmed_ && pressed(input.toggleHud)) {
            graphics_.toggleViewerHud();
        }
        if (controllerInputArmed_ && pickerAvailable && pressed(input.picker)) {
            viewerPickerRequested_ = true;
            return;
        }
        if (!controllerInputArmed_) {
            for (auto& controller : controllers) {
                controller.trigger.reset();
                controller.squeeze.reset();
            }
        }
        graphics_.adjustViewerPose(head, controllerInputArmed_ ? table : ViewerTableInput{}, controllers,
                                   controllerInputArmed_ && pressed(input.cycleVessels),
                                   controllerInputArmed_ && pressed(input.resetPlacement),
                                   std::chrono::nanoseconds{displayPeriod});
    }
}

void XrApp::cancelViewerInput() {
    graphics_.cancelViewerInteraction();
    controllerInputArmed_ = false;
    viewerPickerRequested_ = false;
}

RoomDataPermission XrApp::roomDataPermission(bool request) const {
    const auto status = env_->CallIntMethod(activity_->clazz, roomDataPermissionMethod_, jboolean{request});
    return clearJavaException(env_) ? RoomDataPermission::Denied : static_cast<RoomDataPermission>(status);
}

void XrApp::updateRoomTables(XrTime displayTime, bool passthrough, const std::optional<XrPosef>& head) {
    const auto request = graphics_.takeRoomTableRequest();
    const bool eligible = graphics_.roomTableEligible();
    if (request == RoomTableRequest::Stop || !eligible || !passthroughAllowed_) {
        if (roomTables_.available() && roomTables_.status() != RoomTableStatus::Idle) {
            roomTables_.stop();
        }
        roomPermissionDeadline_.reset();
        roomPermissionDenied_ = false;
    }
    if (!roomTables_.available() || !passthrough) {
        graphics_.setRoomTables(RoomTableStatus::Unsupported, {});
        return;
    }
    if (request == RoomTableRequest::Start && eligible) {
        roomTables_.stop();
        roomPermissionDeadline_.reset();
        roomPermissionDenied_ = false;
        switch (roomDataPermission(true)) {
            case RoomDataPermission::Granted:
                roomTables_.start();
                break;
            case RoomDataPermission::Pending:
                roomPermissionDeadline_ = FrameClock::now() + std::chrono::minutes{2};
                break;
            case RoomDataPermission::Denied:
                roomPermissionDenied_ = true;
                break;
        }
    } else if (roomPermissionDeadline_ && focused_) {
        const auto permission = roomDataPermission(false);
        if (permission != RoomDataPermission::Pending || FrameClock::now() >= *roomPermissionDeadline_) {
            roomPermissionDeadline_.reset();
            if (permission == RoomDataPermission::Granted) {
                roomTables_.start();
            } else {
                roomPermissionDenied_ = true;
            }
        }
    }
    roomTables_.update(localSpace_, displayTime, head && focused_ ? std::optional{localFromHead(*head)} : std::nullopt);
    const auto status = roomPermissionDeadline_ ? RoomTableStatus::Permission : roomPermissionDenied_ ?
        RoomTableStatus::PermissionDenied : roomTables_.status();
    graphics_.setRoomTables(status, roomTables_.tables());
}

void XrApp::receiveDicomVolume(JNIEnv* env, DicomInbox& inbox,
                              const std::function<bool()>& pollUploadEvents) {
    auto [status, progressPercent, pending] = inbox.take();
    if (!pending) {
        switchingSpeed_ = switchingSpeed_ && dicomImportInProgress(status);
        graphics_.setDicomImportStatus(dicomPicker_ == XR_NULL_HANDLE && !locateHandJoints_ && status == DicomImportStatus::Idle
                                               ? DicomImportStatus::PickerUnavailable : status,
                                       progressPercent, switchingSpeed_);
        return;
    }
    const auto profile = pending->package ? pending->package->profile : CtPackageProfile::Initial;
    const bool switchingProfile = profile != CtPackageProfile::Initial;
    __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM upload started");
    FrameClock::time_point nextProgressFrame{};
    std::exception_ptr frameFailure;
    bool storageFailed = false;
    const auto reportUpload = [&](int percent) {
        try {
            if (pollUploadEvents() && FrameClock::now() >= nextProgressFrame) {
                graphics_.setDicomImportStatus(DicomImportStatus::Uploading, percent, switchingProfile);
                renderFrame(true, nullptr, {});
                nextProgressFrame = FrameClock::now() + std::chrono::milliseconds(50);
            }
        } catch (...) {
            frameFailure = std::current_exception();
            throw;
        }
    };
    try {
        if (switchingProfile) {
            if (!switchingSpeed_ || !activePair_ || pending->package->generation != activePair_->package.generation ||
                !pending->mesh || !graphics_.hasLinkedMesh()) {
                throw std::runtime_error("CT speed profile does not match the active transfer");
            }
            if (pending->meshOnlyProfile) {
                const bool faster = profile != CtPackageProfile::Baseline;
                const auto indexCount = pending->mesh->indices.size();
                if (faster ? indexCount >= activePair_->meshIndexCount : indexCount != activePair_->meshIndexCount) {
                    throw std::runtime_error("Mesh profile does not match the original mesh detail");
                }
                graphics_.setPairedMeshProfile(*pending->mesh, activePair_->geometry, faster);
                switchingSpeed_ = false;
                metrics_ = {};
                inbox.finishUpload(DicomImportStatus::Idle);
                __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer mesh profile active: %d", static_cast<int>(profile));
                return;
            }
            const auto ratio = 1u << static_cast<unsigned>(profile);
            const auto expected = reduced_dicom_geometry(activePair_->geometry, ratio);
            const auto& actual = pending->volume.geometry;
            const auto sameDimensions = [](Extent3u a, Extent3u b) {
                return a.x == b.x && a.y == b.y && a.z == b.z;
            };
            const auto sameVector = [](const auto& a, const auto& b, double tolerance) {
                return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance &&
                    std::abs(a.z - b.z) <= tolerance;
            };
            if (pending->package->reductionFactor != activePair_->package.reductionFactor * ratio ||
                !sameDimensions(actual.dimensions, expected.dimensions) ||
                !sameVector(actual.spacing, expected.spacing, 1e-5) ||
                !sameVector(actual.first_voxel_center, expected.first_voxel_center, 1e-5) ||
                !sameVector(actual.column_direction, expected.column_direction, 1e-8) ||
                !sameVector(actual.row_direction, expected.row_direction, 1e-8) ||
                !sameVector(actual.slice_direction, expected.slice_direction, 1e-8)) {
                throw std::runtime_error("CT speed profile geometry differs from the active transfer");
            }
            if (ratio > 1 && (sameDimensions(actual.dimensions, activePair_->geometry.dimensions) ||
                             pending->mesh->indices.size() >= activePair_->meshIndexCount)) {
                throw std::runtime_error("CT speed profile does not reduce the paired data");
            }
        }
        std::function<void()> commit;
        if (pending->package) {
            commit = [&] {
                pollUploadEvents();
                if (!activateCtPackage(env, activity_->clazz, *pending->package)) {
                    storageFailed = true;
                    throw std::runtime_error("CT package activation failed");
                }
            };
        }
        graphics_.setDicomVolume(pending->volume, reportUpload, pending->tissueBounds, pending->trialRoi,
                                 pending->envelope, commit, pending->mesh ? &*pending->mesh : nullptr,
                                 options_.loadStagedHybrid && !pending->package,
                                 switchingProfile ? std::optional{profile != CtPackageProfile::Baseline} : std::nullopt);
        if (switchingProfile) {
            switchingSpeed_ = false;
            __android_log_print(ANDROID_LOG_INFO, logTag, "Viewer speed profile active: %d", static_cast<int>(profile));
        } else {
            activePair_.reset();
            if (pending->package && pending->mesh) {
                activePair_.emplace(ActivePair{std::move(*pending->package), pending->volume.geometry,
                                               pending->mesh->indices.size()});
            }
            graphics_.setSpeedAvailable(activePair_ && activePair_->package.speedAvailable);
            roomTables_.stop();
            roomPermissionDeadline_.reset();
            roomPermissionDenied_ = false;
        }
        metrics_ = {};
        inbox.finishUpload(switchingProfile ? DicomImportStatus::Idle : DicomImportStatus::AwaitingPlacement);
    } catch (const std::exception& error) {
        if (frameFailure) {
            std::rethrow_exception(frameFailure);
        }
        if (switchingProfile) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "Viewer speed profile failed: %s", error.what());
            inbox.finishUpload(DicomImportStatus::SpeedProfileFailed);
            pending.reset();
            if (profile == CtPackageProfile::Fastest && activePair_ && !storageFailed) {
                DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::Staging);
                switchingSpeed_ = startCtPackageProfile(env, activity_->clazz, activePair_->package, CtPackageProfile::Fast);
                if (switchingSpeed_) {
                    return;
                }
                DicomInbox::reportPickerStatus(env, activity_->clazz, DicomImportStatus::SpeedProfileFailed);
            }
            switchingSpeed_ = false;
            graphics_.setDicomImportStatus(DicomImportStatus::SpeedProfileFailed);
            return;
        }
        const auto package = std::move(pending->package);
        if (package) {
            if (package->origin == CtPackageOrigin::Incoming &&
                !rejectCtPackage(env, activity_->clazz, *package, storageFailed)) {
                storageFailed = true;
            }
        } else {
            __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM upload failed: %s", error.what());
        }
        const auto failure = storageFailed ? DicomImportStatus::PackageStorageFailed : DicomImportStatus::UploadFailed;
        inbox.finishUpload(failure);
        pending.reset();
        if (status == DicomImportStatus::Uploading) {
            graphics_.setDicomImportStatus(failure);
        }
        showDicomUploadError(env, activity_->clazz);
        if (package && !graphics_.hasVolume() && package->origin != CtPackageOrigin::Previous) {
            startCtPackage(env, activity_->clazz, package->origin == CtPackageOrigin::Incoming
                ? CtPackageRequest::RestoreCurrent : CtPackageRequest::RestorePrevious, package->paired);
        }
    }
}

void XrApp::createSwapchains(const std::vector<XrViewConfigurationView>& config,
                             const std::function<void()>& pollStartupEvents) {
    const auto formats = enumerate<int64_t>(
        instance_, "xrEnumerateSwapchainFormats",
        [this](uint32_t capacity, uint32_t* count, int64_t* data) {
            return xrEnumerateSwapchainFormats(session_, capacity, count, data);
        });
    // Preserve runtime ordering within each group. sRGB is preferred for linear shader colors.
    const auto srgb = [](int64_t format) {
        return format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB;
    };
    const auto unorm = [](int64_t format) {
        return format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_B8G8R8A8_UNORM;
    };
    const auto renderOptions = options_.volumeRenderOptions();
    const auto supported = [this](int64_t format) {
        return graphics_.supportsColorFormat(static_cast<VkFormat>(format),
                                             options_.viewerEnabled());
    };
    auto color = std::find_if(formats.begin(), formats.end(),
                              [&](int64_t format) { return srgb(format) && supported(format); });
    if (color == formats.end()) {
        color = std::find_if(formats.begin(), formats.end(),
                             [&](int64_t format) { return unorm(format) && supported(format); });
    }
    if (color == formats.end()) {
        throw std::runtime_error("OpenXR and Vulkan do not share an RGBA8 color attachment format");
    }
    graphics_.createScene(static_cast<VkFormat>(*color), activity_->assetManager,
                          options_.sceneMode(), renderOptions, options_.renderBenchmark);
    if (options_.volumeViewerEnabled()) {
        __android_log_print(ANDROID_LOG_INFO, logTag,
                            "M3 volume_transfer=%d volume_clip=%d clip_offset_mm=%d table_clearance_mm=%d",
                            renderOptions.transfer, options_.volumeClip, options_.clipOffsetMm,
                            options_.tableClearanceMm);
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR swapchain Vulkan format: %" PRId64, *color);
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR render_scale_percent=%" PRId32,
                        options_.renderScalePercent);

    constexpr auto maxDimension = static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
    const auto scaleDimension = [percent = static_cast<uint64_t>(options_.renderScalePercent)](uint32_t recommended) {
        return std::max<uint32_t>(1, static_cast<uint32_t>(recommended * percent / 100));
    };
    for (std::size_t eye = 0; eye < eyeCount; ++eye) {
        pollStartupEvents();
        const uint32_t recommendedWidth = config[eye].recommendedImageRectWidth;
        const uint32_t recommendedHeight = config[eye].recommendedImageRectHeight;
        if (!recommendedWidth || !recommendedHeight ||
            recommendedWidth > maxDimension || recommendedHeight > maxDimension) {
            throw std::runtime_error("OpenXR reports an invalid recommended swapchain extent");
        }
        XrSwapchainCreateInfo info{.type = XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        info.format = *color;
        info.sampleCount = 1;
        info.width = scaleDimension(recommendedWidth);
        info.height = scaleDimension(recommendedHeight);
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        sizes_[eye] = {static_cast<int32_t>(info.width), static_cast<int32_t>(info.height)};
        checkXr(instance_, xrCreateSwapchain(session_, &info, &swapchains_[eye]), "xrCreateSwapchain");
        const auto images = enumerate<XrSwapchainImageVulkan2KHR>(
            instance_, "xrEnumerateSwapchainImages",
            [this, eye](uint32_t capacity, uint32_t* count, XrSwapchainImageVulkan2KHR* data) {
                return xrEnumerateSwapchainImages(swapchains_[eye], capacity, count,
                        reinterpret_cast<XrSwapchainImageBaseHeader*>(data));
            },
            XrSwapchainImageVulkan2KHR{.type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
        if (images.empty()) {
            throw std::runtime_error("OpenXR created a swapchain with no images");
        }
        graphics_.createEye(eye, VkExtent2D{info.width, info.height}, images);
        __android_log_print(ANDROID_LOG_INFO, logTag, "Eye %zu: %ux%u, %zu swapchain images", eye,
                            info.width, info.height, images.size());
    }
}

void XrApp::initializePassthrough() {
    if (!passthroughAllowed_) {
        return;
    }
    try {
        const auto createFeature = xrFunction<PFN_xrCreatePassthroughFB>(instance_, "xrCreatePassthroughFB");
        const auto createLayer = xrFunction<PFN_xrCreatePassthroughLayerFB>(instance_, "xrCreatePassthroughLayerFB");
        destroyFeature_ = xrFunction<PFN_xrDestroyPassthroughFB>(instance_, "xrDestroyPassthroughFB");
        destroyLayer_ = xrFunction<PFN_xrDestroyPassthroughLayerFB>(instance_, "xrDestroyPassthroughLayerFB");
        startPassthrough_ = xrFunction<PFN_xrPassthroughStartFB>(instance_, "xrPassthroughStartFB");
        pausePassthrough_ = xrFunction<PFN_xrPassthroughPauseFB>(instance_, "xrPassthroughPauseFB");

        XrPassthroughCreateInfoFB feature{.type = XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
        feature.flags = passthroughEnabled_ ? XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB : 0;
        checkXr(instance_, createFeature(session_, &feature, &passthrough_), "xrCreatePassthroughFB");
        XrPassthroughLayerCreateInfoFB layer{.type = XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
        layer.passthrough = passthrough_;
        layer.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
        layer.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
        checkXr(instance_, createLayer(session_, &layer, &passthroughLayer_), "xrCreatePassthroughLayerFB");
    } catch (const std::exception& error) {
        disablePassthrough(error.what());
    }
}

void XrApp::togglePassthrough() {
    if (passthrough_ == XR_NULL_HANDLE || passthroughLayer_ == XR_NULL_HANDLE) {
        return;
    }
    const auto result = passthroughEnabled_ ? pausePassthrough_(passthrough_) : startPassthrough_(passthrough_);
    if (XR_FAILED(result)) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "Passthrough toggle failed: %s", xrError(instance_, result).c_str());
        return;
    }
    passthroughEnabled_ = !passthroughEnabled_;
    __android_log_print(ANDROID_LOG_INFO, logTag, "Passthrough view %s", passthroughEnabled_ ? "enabled" : "disabled");
}

void XrApp::destroyPassthrough() noexcept {
    if (passthroughLayer_ != XR_NULL_HANDLE) {
        destroyLayer_(passthroughLayer_);
        passthroughLayer_ = XR_NULL_HANDLE;
    }
    if (passthrough_ != XR_NULL_HANDLE) {
        destroyFeature_(passthrough_);
        passthrough_ = XR_NULL_HANDLE;
    }
}

void XrApp::disablePassthrough(const char* reason) noexcept {
    __android_log_print(ANDROID_LOG_WARN, logTag, "Passthrough disabled, switching to opaque VR: %s", reason);
    passthroughAllowed_ = false;
    firstFrame_ = true;
    destroyPassthrough();
}

void XrApp::onPassthroughEvent(XrPassthroughStateChangedFlagsFB flags, const char* source) {
    __android_log_print(ANDROID_LOG_INFO, logTag, "Passthrough state event (%s): 0x%" PRIx64, source, flags);
    if ((flags & passthroughFailureFlags) && passthroughAllowed_) {
        disablePassthrough(source);
    }
}

void XrApp::initializeMetrics() {
    thermal_ = AThermal_acquireManager();
    if (!runtimeMetricsAvailable_) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "M2 compositor drop counter unavailable");
        return;
    }
    try {
        const auto enumeratePaths = xrFunction<PFN_xrEnumeratePerformanceMetricsCounterPathsMETA>(
            instance_, "xrEnumeratePerformanceMetricsCounterPathsMETA");
        const auto paths = enumerate<XrPath>(
            instance_, "xrEnumeratePerformanceMetricsCounterPathsMETA",
            [&](uint32_t capacity, uint32_t* count, XrPath* data) {
                return enumeratePaths(instance_, capacity, count, data);
            });
        XrPath droppedFrameCount = XR_NULL_PATH;
        checkXr(instance_, xrStringToPath(instance_, "/perfmetrics_meta/compositor/dropped_frame_count",
                                          &droppedFrameCount), "xrStringToPath (compositor dropped frames)");
        if (std::find(paths.begin(), paths.end(), droppedFrameCount) == paths.end()) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "M2 compositor drop counter unavailable");
            return;
        }
        const auto setMetrics = xrFunction<PFN_xrSetPerformanceMetricsStateMETA>(
            instance_, "xrSetPerformanceMetricsStateMETA");
        const XrPerformanceMetricsStateMETA state{
            .type = XR_TYPE_PERFORMANCE_METRICS_STATE_META,
            .enabled = XR_TRUE,
        };
        checkXr(instance_, setMetrics(session_, &state), "xrSetPerformanceMetricsStateMETA");
        queryPerformanceCounter_ = xrFunction<PFN_xrQueryPerformanceMetricsCounterMETA>(
            instance_, "xrQueryPerformanceMetricsCounterMETA");
        compositorDrops_ = droppedFrameCount;
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M2 compositor drop counter unavailable: %s", error.what());
    }
}

void XrApp::configureRefreshRate() {
    if (!refreshRateAvailable_) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "M2 display refresh rate extension unavailable");
        return;
    }
    try {
        getDisplayRefreshRate_ = xrFunction<PFN_xrGetDisplayRefreshRateFB>(instance_, "xrGetDisplayRefreshRateFB");
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M2 display refresh rate configuration: %s", error.what());
    }
}

void XrApp::reportMetrics() {
    const AThermalStatus status = thermal_ ? AThermal_getCurrentThermalStatus(thermal_) : ATHERMAL_STATUS_ERROR;
    const float headroom = thermal_ ? AThermal_getThermalHeadroom(thermal_, 0) : NAN;
    __android_log_print(ANDROID_LOG_INFO, logTag, "M2 thermal status=%d headroom=%.3f", status, headroom);
    if (getDisplayRefreshRate_) {
        float hz = 0.0f;
        if (getDisplayRefreshRate_(session_, &hz) == XR_SUCCESS) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "M2 display active_hz=%.1f", hz);
        }
    }
    if (queryPerformanceCounter_) {
        XrPerformanceMetricsCounterMETA counter{.type = XR_TYPE_PERFORMANCE_METRICS_COUNTER_META};
        const XrResult result = queryPerformanceCounter_(session_, compositorDrops_, &counter);
        if (result == XR_SUCCESS &&
            (counter.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_UINT_VALUE_VALID_BIT_META)) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "M2 compositor dropped_frame_count=%u", counter.uintValue);
        } else if (result == XR_SUCCESS &&
                   (counter.counterFlags & XR_PERFORMANCE_METRICS_COUNTER_FLOAT_VALUE_VALID_BIT_META)) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "M2 compositor dropped_frame_count=%.3f", counter.floatValue);
        } else {
            __android_log_print(ANDROID_LOG_INFO, logTag, "M2 compositor drop counter unavailable: result=%d flags=0x%" PRIx64,
                                result, counter.counterFlags);
        }
    }
}

bool XrApp::pollEvents() {
    for (;;) {
        XrEventDataBuffer event{.type = XR_TYPE_EVENT_DATA_BUFFER};
        const XrResult result = xrPollEvent(instance_, &event);
        if (result == XR_EVENT_UNAVAILABLE) {
            return true;
        }
        checkXr(instance_, result, "xrPollEvent");
        roomTables_.handleEvent(event);
        switch (event.type) {
            case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
                throw std::runtime_error("The OpenXR runtime ended.");
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
                const auto& changed = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
                if (changed.session != session_) {
                    break;
                }
                focused_ = changed.state == XR_SESSION_STATE_FOCUSED;
                if (!focused_) {
                    cancelViewerInput();
                }
                switch (changed.state) {
                    case XR_SESSION_STATE_READY:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session READY");
                        if (!running_) {
                            XrSessionBeginInfo begin{.type = XR_TYPE_SESSION_BEGIN_INFO};
                            begin.primaryViewConfigurationType = stereo;
                            checkXr(instance_, xrBeginSession(session_, &begin), "xrBeginSession");
                            running_ = true;
                            userPresent_ = true;
                            firstFrame_ = true;
                            initializePassthrough();
                            if (!options_.stereoTest) {
                                metrics_ = {};
                                configureRefreshRate();
                            }
                        }
                        break;
                    case XR_SESSION_STATE_STOPPING:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session STOPPING");
                        if (running_) {
                            destroyPassthrough();
                            checkXr(instance_, xrEndSession(session_), "xrEndSession");
                            running_ = false;
                        }
                        break;
                    case XR_SESSION_STATE_EXITING:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session EXITING");
                        return false;
                    case XR_SESSION_STATE_LOSS_PENDING:
                        throw std::runtime_error("The OpenXR runtime ended the session.");
                    default:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session state: %d", changed.state);
                        break;
                }
                break;
            }
            case XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT: {
                const auto& changed = reinterpret_cast<const XrEventDataUserPresenceChangedEXT&>(event);
                if (userPresenceAvailable_ && running_ && changed.session == session_) {
                    userPresent_ = changed.isUserPresent == XR_TRUE;
                    if (!userPresent_) {
                        cancelViewerInput();
                    }
                    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR user present=%d", userPresent_);
                }
                break;
            }
            case XR_TYPE_EVENT_DATA_PASSTHROUGH_STATE_CHANGED_FB:
                onPassthroughEvent(reinterpret_cast<const XrEventDataPassthroughStateChangedFB&>(event).flags,
                                   "OpenXR runtime");
                break;
            case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
                const auto& change = reinterpret_cast<const XrEventDataReferenceSpaceChangePending&>(event);
                if (change.session == session_ && change.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                    pendingLocalChanges_.push_back(change);
                }
                break;
            }
            case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
                cancelViewerInput();
                reportViewerInteractionProfiles();
                break;
            case XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB: {
                const auto& changed = reinterpret_cast<const XrEventDataDisplayRefreshRateChangedFB&>(event);
                __android_log_print(ANDROID_LOG_INFO, logTag, "M2 display changed_hz=%.1f to %.1f",
                                    changed.fromDisplayRefreshRate, changed.toDisplayRefreshRate);
                break;
            }
            case XR_TYPE_EVENT_DATA_EVENTS_LOST:
                __android_log_print(ANDROID_LOG_WARN, logTag, "OpenXR runtime reported lost events");
                break;
            default:
                break;
        }
    }
}

StereoDrawTiming XrApp::renderStereo(const std::array<XrView, eyeCount>& views, const XrPosef& head,
                                    bool passthrough, DrawCpuTiming* cpuTiming) {
    const XrSwapchainImageAcquireInfo acquire{.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    const XrSwapchainImageWaitInfo wait{
        .type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
        .timeout = XR_INFINITE_DURATION,
    };
    const XrSwapchainImageReleaseInfo release{.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    std::array<uint32_t, eyeCount> imageIndices{};
    std::size_t readyCount = 0;
    std::size_t releaseIndex = 0;
    const auto releaseNext = [&] { return xrReleaseSwapchainImage(swapchains_[releaseIndex++], &release); };
    try {
        for (std::size_t eye = 0; eye < eyeCount; ++eye) {
            const XrSwapchain swapchain = swapchains_[eye];
            const XrResult acquired = xrAcquireSwapchainImage(swapchain, &acquire, &imageIndices[eye]);
            checkXr(instance_, acquired, "xrAcquireSwapchainImage");
            XrResult waited;
            do {
                waited = xrWaitSwapchainImage(swapchain, &wait);
            } while (waited == XR_TIMEOUT_EXPIRED);
            checkXr(instance_, waited, "xrWaitSwapchainImage");
            ++readyCount;
            if (acquired == XR_SESSION_LOSS_PENDING || waited == XR_SESSION_LOSS_PENDING) {
                throw std::runtime_error("OpenXR reported session loss before rendering stereo images");
            }
        }
        const auto timing = graphics_.drawStereo(imageIndices, views, head, passthrough, cpuTiming);
        while (releaseIndex < readyCount) {
            const XrResult released = releaseNext();
            checkXr(instance_, released, "xrReleaseSwapchainImage");
            if (released == XR_SESSION_LOSS_PENDING) {
                throw std::runtime_error("OpenXR reported session loss while releasing a stereo image");
            }
        }
        return timing;
    } catch (...) {
        // A swapchain image can be released only after a successful wait on that swapchain.
        while (releaseIndex < readyCount) {
            releaseNext();
        }
        throw;
    }
}

bool XrApp::renderProjection(const XrFrameState& frame, bool passthrough,
                             std::array<XrCompositionLayerProjectionView, eyeCount>& projectionViews,
                             StereoDrawTiming& gpuTiming, DrawCpuTiming* cpuTiming, DicomInbox* inbox,
                             const ViewerInput& input) {
    const XrTime displayTime = frame.predictedDisplayTime;
    while (!pendingLocalChanges_.empty() && displayTime >= pendingLocalChanges_.front().changeTime) {
        const auto& change = pendingLocalChanges_.front();
        cancelViewerInput();
        graphics_.changeViewerLocalSpace(change.poseValid ? std::optional{change.poseInPreviousSpace} : std::nullopt);
        pendingLocalChanges_.pop_front();
    }
    XrViewLocateInfo locate{.type = XR_TYPE_VIEW_LOCATE_INFO};
    locate.viewConfigurationType = stereo;
    locate.displayTime = displayTime;
    locate.space = localSpace_;
    XrViewState viewState{.type = XR_TYPE_VIEW_STATE};
    std::array<XrView, eyeCount> views{};
    for (auto& view : views) {
        view.type = XR_TYPE_VIEW;
    }
    uint32_t count = 0;
    checkXr(instance_, xrLocateViews(session_, &locate, &viewState, static_cast<uint32_t>(views.size()),
                                    &count, views.data()), "xrLocateViews");
    constexpr XrViewStateFlags validViews = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if (count != views.size() || (viewState.viewStateFlags & validViews) != validViews) {
        return false;
    }
    XrSpaceLocation head{.type = XR_TYPE_SPACE_LOCATION};
    checkXr(instance_, xrLocateSpace(headSpace_, localSpace_, displayTime, &head), "xrLocateSpace");
    constexpr XrSpaceLocationFlags validHead =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((head.locationFlags & validHead) != validHead) {
        updateRoomTables(displayTime, passthrough, std::nullopt);
        return false;
    }
    constexpr auto trackedHead = XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    constexpr auto trackedViews = XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
    const bool tracked = (head.locationFlags & trackedHead) == trackedHead;
    updateRoomTables(displayTime, passthrough, tracked && (viewState.viewStateFlags & trackedViews) == trackedViews ?
        std::optional{head.pose} : std::nullopt);
    if (tracked) {
        if (graphics_.locateViewerTable(head.pose)) {
            if (inbox) {
                inbox->finishPlacement();
            }
        } else {
            updateViewerInteraction(head.pose, displayTime, frame.predictedDisplayPeriod, inbox, input);
        }
    } else {
        cancelViewerInput();
    }
    graphics_.updateViewerPresentation(views, head.pose);

    gpuTiming = renderStereo(views, head.pose, passthrough, cpuTiming);
    for (std::size_t eye = 0; eye < eyeCount; ++eye) {
        auto& projection = projectionViews[eye];
        projection.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projection.pose = views[eye].pose;
        projection.fov = views[eye].fov;
        projection.subImage.swapchain = swapchains_[eye];
        projection.subImage.imageRect.extent = sizes_[eye];
    }
    return true;
}

void XrApp::renderFrame(bool canPresent, DicomInbox* inbox, const ViewerInput& input) {
    if (std::exchange(passthroughToggleRequested_, false)) {
        togglePassthrough();
    }
    if (!canPresent) {
        cancelViewerInput();
    }
    const XrFrameWaitInfo wait{.type = XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{.type = XR_TYPE_FRAME_STATE};
    const XrResult waited = xrWaitFrame(session_, &wait, &frame);
    checkXr(instance_, waited, "xrWaitFrame");
    const auto cpuWallStart = options_.renderBenchmark ? FrameClock::now() : FrameClock::time_point{};
    const auto cpuThreadStart = options_.renderBenchmark ? threadCpuTime() : std::nullopt;
    const XrFrameBeginInfo begin{.type = XR_TYPE_FRAME_BEGIN_INFO};
    const XrResult begun = xrBeginFrame(session_, &begin);
    checkXr(instance_, begun, "xrBeginFrame");

    XrFrameEndInfo end{.type = XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = opaque;
    const bool lossPending = waited == XR_SESSION_LOSS_PENDING || begun == XR_SESSION_LOSS_PENDING;
    const bool passthrough = passthroughEnabled_ && passthroughLayer_ != XR_NULL_HANDLE;
    std::array<XrCompositionLayerProjectionView, eyeCount> views{};
    XrCompositionLayerProjection projection{.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerPassthroughFB background{.type = XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
    std::array<const XrCompositionLayerBaseHeader*, 2> layers{};
    StereoDrawTiming drawGpuTiming{};
    DrawCpuTiming drawCpuTiming{};
    try {
        // XR_FRAME_DISCARDED refers to the previous frame. This frame has begun.
        if (!lossPending && canPresent && frame.shouldRender &&
            renderProjection(frame, passthrough, views, drawGpuTiming,
                             options_.renderBenchmark ? &drawCpuTiming : nullptr, inbox, input)) {
            projection.space = localSpace_;
            projection.viewCount = static_cast<uint32_t>(views.size());
            projection.views = views.data();
            if (passthrough) {
                background.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                background.layerHandle = passthroughLayer_;
                layers[end.layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&background);
                projection.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            }
            layers[end.layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
            end.layers = layers.data();
        } else {
            cancelViewerInput();
        }
    } catch (...) {
        xrEndFrame(session_, &end);
        throw;
    }
    const XrResult ended = xrEndFrame(session_, &end);
    if (end.layerCount == 2 && (ended == XR_ERROR_LAYER_INVALID || ended == XR_ERROR_LAYER_LIMIT_EXCEEDED ||
                               ended == XR_ERROR_RUNTIME_FAILURE)) {
        const std::string reason = "xrEndFrame with passthrough returned " + xrError(instance_, ended);
        disablePassthrough(reason.c_str());
        return;
    }
    checkXr(instance_, ended, "xrEndFrame");
    if (lossPending || ended == XR_SESSION_LOSS_PENDING) {
        throw std::runtime_error("The OpenXR runtime ended the session.");
    }
    if (graphics_.takeViewerQuitRequest() && !exitRequested_) {
        exitRequested_ = true;
        const auto result = xrRequestExitSession(session_);
        if (XR_FAILED(result)) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "xrRequestExitSession failed: %s",
                                xrError(instance_, result).c_str());
            ANativeActivity_finish(activity_);
        }
    }
    if (options_.renderBenchmark) {
        const auto cpuWallEnd = FrameClock::now();
        const auto cpuThreadEnd = threadCpuTime();
        std::optional<double> cpuThreadMs;
        if (cpuThreadStart && cpuThreadEnd) {
            cpuThreadMs = (*cpuThreadEnd - *cpuThreadStart).count();
        }
        if (metrics_.observe(cpuWallEnd, frame, canPresent, end.layerCount != 0, begun == XR_FRAME_DISCARDED,
                             Milliseconds(cpuWallEnd - cpuWallStart).count(), cpuThreadMs,
                             drawCpuTiming, drawGpuTiming)) {
            reportMetrics();
        }
    }
    if (end.layerCount != 0 && firstFrame_) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "First stereo frame submitted (%s)",
                            passthrough ? "passthrough" : "opaque VR");
        firstFrame_ = false;
    }
    if (end.layerCount == 2 && options_.simulatePassthroughFailure && ++passthroughFrames_ == 180) {
        onPassthroughEvent(XR_PASSTHROUGH_STATE_CHANGED_RECOVERABLE_ERROR_BIT_FB,
                           "simulated after 180 passthrough stereo frames");
    }
}

}  // namespace
}  // namespace dicomnav::xr

extern "C" JNIEXPORT void JNICALL
Java_org_dicomnavxr_research_MainActivity_requestViewerMode(JNIEnv*, jobject, jboolean mesh, jboolean pair) {
    using namespace dicomnav::xr;
    if (pair == JNI_TRUE) {
        viewerPairRequested.store(true);
    } else {
        viewerLaunchRequest.store(mesh == JNI_TRUE ? ViewerLaunchRequest::Mesh : ViewerLaunchRequest::Volume);
    }
}

extern "C" void android_main(android_app* app) {
    using namespace dicomnav::xr;
    JNIEnv* env = nullptr;
    JavaVM* vm = app->activity->vm;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
        __android_log_print(ANDROID_LOG_ERROR, logTag, "Cannot attach Android native thread to JVM");
        ANativeActivity_finish(app->activity);
        return;
    }

    AndroidState state;
    app->userData = &state;
    app->onAppCmd = onAndroidCommand;
    try {
        const auto pollStartupEvents = [&] {
            pollAndroid(app, 0);
            while (!app->destroyRequested && !state.resumed) {
                pollAndroid(app, -1);
            }
            if (app->destroyRequested) {
                throw ActivityDestroyed{};
            }
        };
        pollStartupEvents();
        const auto options = readLaunchOptions(env, app->activity->clazz);
        XrApp xr(app->activity, env, options);
        xr.initialize(pollStartupEvents);
        std::optional<DicomInbox> dicomInbox;
        if (options.volumeViewerEnabled()) {
            const bool transfer = options.volumeRenderOptions().transfer;
            const auto filter = transfer ? dicomnav::DicomReductionFilter::Mean
                                         : dicomnav::DicomReductionFilter::Maximum;
            dicomInbox.emplace(app->activity->clazz, options.dicomVolumeFactor, filter);
            if (options.dicomVolumeFactor != 1 || options.loadStagedRoi) {
                __android_log_print(ANDROID_LOG_INFO, logTag, "M3 dicom_volume_factor=%u filter=%s",
                                    options.dicomVolumeFactor, transfer ? "mean" : "maximum");
            }
#if DICOMNAV_CT_TRIAL_ENABLED
            if (options.loadStagedRoi || options.loadStagedHybrid) {
                DicomInbox::reportPickerStatus(env, app->activity->clazz, DicomImportStatus::Staging);
                const bool started = options.loadStagedHybrid ?
                    startStagedHybrid(env, app->activity->clazz) : startStagedDicomRoi(env, app->activity->clazz);
                if (!started) {
                    __android_log_print(ANDROID_LOG_WARN, logTag, "M3 could not start staged CT trial import");
                    DicomInbox::reportPickerStatus(env, app->activity->clazz, DicomImportStatus::StageFailed);
                }
            }
#endif
            if (options.ctPackagesEnabled()) {
                DicomInbox::reportPickerStatus(env, app->activity->clazz, DicomImportStatus::Staging);
                if (!startCtPackage(env, app->activity->clazz, CtPackageRequest::Startup)) {
                    DicomInbox::reportPickerStatus(env, app->activity->clazz, DicomImportStatus::PackageStorageFailed);
                }
            }
        }
        const auto pollUploadEvents = [&] {
            pollAndroid(app, 0);
            if (app->destroyRequested) {
                throw ActivityDestroyed{};
            }
            if (!xr.pollEvents()) {
                ANativeActivity_finish(app->activity);
                throw ActivityDestroyed{};
            }
            return state.resumed && xr.running() && xr.userPresent();
        };
        while (!app->destroyRequested) {
            pollAndroid(app, xr.running() ? 0 : 50);
            if (app->destroyRequested) {
                break;
            }
            if (!xr.pollEvents()) {
                ANativeActivity_finish(app->activity);
                break;
            }
            if (dicomInbox) {
                xr.openRequestedPair(env, *dicomInbox);
            }
            if (xr.running()) {
                ViewerInput input;
                if (state.resumed && xr.userPresent()) {
                    if (dicomInbox) {
                        xr.updateViewerMode(env);
                        xr.receiveDicomVolume(env, *dicomInbox, pollUploadEvents);
                    }
                    if (options.viewerInputEnabled() && state.resumed && xr.running() && xr.userPresent()) {
                        input = xr.pollViewerActions();
                    }
                }
                if (xr.running()) {
                    xr.renderFrame(state.resumed && xr.userPresent(), dicomInbox ? &*dicomInbox : nullptr, input);
                    if (dicomInbox) {
                        xr.openRequestedSpeed(env, *dicomInbox);
                        xr.openRequestedDicom(env, *dicomInbox);
                    }
                }
            }
        }
    } catch (const ActivityDestroyed&) {
        // A close during startup unwinds any partial XR and Vulkan setup.
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, logTag, "%s", error.what());
        if (!app->destroyRequested && !showFailure(env, app->activity->clazz, error.what())) {
            ANativeActivity_finish(app->activity);
        }
    }
    try {
        // Keep consuming NativeActivity callbacks until the activity or error dialog closes.
        while (!app->destroyRequested) {
            pollAndroid(app, -1);
        }
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_ERROR, logTag, "%s", error.what());
        ANativeActivity_finish(app->activity);
    }
    app->onAppCmd = nullptr;
    app->userData = nullptr;
    vm->DetachCurrentThread();
}
