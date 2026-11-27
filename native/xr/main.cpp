#include "dicom_bridge.hpp"
#include "vulkan_renderer.hpp"

#include <android/log.h>
#include <android/thermal.h>
#include <android_native_app_glue.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <string_view>
#include <time.h>
#include <utility>
#include <vector>

namespace livernav::xr {
namespace {

constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr auto opaque = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
constexpr XrPassthroughStateChangedFlagsFB passthroughFailureFlags =
    XR_PASSTHROUGH_STATE_CHANGED_REINIT_REQUIRED_BIT_FB |
    XR_PASSTHROUGH_STATE_CHANGED_NON_RECOVERABLE_ERROR_BIT_FB |
    XR_PASSTHROUGH_STATE_CHANGED_RECOVERABLE_ERROR_BIT_FB;

struct LaunchOptions {
    bool forceOpaque = false;
    bool simulatePassthroughFailure = false;
    bool stereoTest = false;
    bool baseline500MiB = false;
    bool volumeTransfer = false;
    bool volumeClip = false;
    int32_t clipOffsetMm = 0;

    bool dicomPickerEnabled() const {
        return LIVERNAV_DICOM_ENABLED && !stereoTest && !baseline500MiB;
    }

    VolumeRenderOptions volumeRenderOptions() const {
        VolumeRenderOptions render{.transfer = volumeTransfer};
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
        std::pair{"baseline_500mib", &LaunchOptions::baseline500MiB},
        std::pair{"volume_transfer", &LaunchOptions::volumeTransfer},
        std::pair{"volume_clip", &LaunchOptions::volumeClip},
    };
    for (const auto& [name, field] : extras) {
        const jstring key = env->NewStringUTF(name);
        if (clearJavaException(env) || !key) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot allocate an Android launch option name");
        }
        options.*field = env->CallBooleanMethod(intent, getBooleanExtra, key, JNI_FALSE) == JNI_TRUE;
        const bool failed = clearJavaException(env);
        env->DeleteLocalRef(key);
        if (failed) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot read Android launch options");
        }
    }
    if (options.volumeClip) {
        const auto getIntExtra = env->GetMethodID(intentClass, "getIntExtra", "(Ljava/lang/String;I)I");
        if (clearJavaException(env) || !getIntExtra) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot access the volume clip offset");
        }
        const jstring key = env->NewStringUTF("clip_offset_mm");
        if (clearJavaException(env) || !key) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot allocate the volume clip offset name");
        }
        options.clipOffsetMm = env->CallIntMethod(intent, getIntExtra, key, 0);
        if (clearJavaException(env)) {
            env->PopLocalFrame(nullptr);
            throw std::runtime_error("Cannot read the volume clip offset");
        }
    }
    env->PopLocalFrame(nullptr);
    if (options.stereoTest && options.baseline500MiB) {
        throw std::runtime_error("Launch options stereo_test and baseline_500mib are mutually exclusive");
    }
    if (options.stereoTest && (options.volumeTransfer || options.volumeClip)) {
        throw std::runtime_error("Volume drawing options require a volume scene");
    }
    if (options.clipOffsetMm < -1000 || options.clipOffsetMm > 1000) {
        throw std::runtime_error("clip_offset_mm must be between -1000 and 1000 mm");
    }
    return options;
}

bool showFailure(JNIEnv* env, jobject activity, const char* details) {
    const std::string message =
        "Der XR-Modus konnte nicht gestartet oder fortgesetzt werden. "
        "Schließe LiverNavXR und starte die App erneut.\n\n" + std::string(details);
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

struct FrameMetrics {
    FrameClock::time_point runStart{};
    FrameClock::time_point lastReport{};
    XrTime previousDisplayTime = 0;
    XrDuration previousPeriod = 0;
    TimingSamples cpuWall;
    TimingSamples cpuThread;
    TimingSamples gpu;
    uint32_t rendered = 0;
    uint32_t paused = 0;
    uint32_t noRender = 0;
    uint32_t invalidViews = 0;
    uint32_t discarded = 0;
    uint64_t predictedGaps = 0;

    bool observe(FrameClock::time_point now, const XrFrameState& frame, bool resumed, bool submitted,
                 bool frameDiscarded, double wallMs, std::optional<double> threadMs,
                 std::optional<double> gpuMs) {
        if (runStart == FrameClock::time_point{}) {
            runStart = lastReport = now;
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
            if (gpuMs) {
                gpu.add(*gpuMs);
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
        __android_log_print(
            ANDROID_LOG_INFO, logTag,
            "M2 frame elapsed_s=%.1f period_ms=%.3f rendered=%u paused=%u no_render=%u invalid_views=%u "
            "xr_discarded=%u predicted_gaps=%" PRIu64 " cpu_wall_mean_ms=%.3f cpu_wall_max_ms=%.3f "
            "cpu_thread_samples=%u cpu_thread_mean_ms=%.3f cpu_thread_max_ms=%.3f "
            "gpu_samples=%u gpu_mean_ms=%.3f gpu_max_ms=%.3f",
            std::chrono::duration<double>(now - runStart).count(), frame.predictedDisplayPeriod / 1e6,
            rendered, paused, noRender, invalidViews, discarded, predictedGaps,
            cpuWall.mean(), cpuWall.max(), cpuThread.count, cpuThread.mean(), cpuThread.max(),
            gpu.count, gpu.mean(), gpu.max());
        *this = {
            .runStart = runStart,
            .lastReport = now,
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

class XrApp {
public:
    XrApp(ANativeActivity* activity, LaunchOptions options) : activity_(activity), options_(options) {}
    ~XrApp();
    XrApp(const XrApp&) = delete;
    XrApp& operator=(const XrApp&) = delete;

    void initialize(const std::function<void()>& pollStartupEvents);
    bool pollEvents();
    void pollDicomPicker(JNIEnv* env);
    void receiveDicomVolume(JNIEnv* env, DicomInbox& inbox, const std::function<void()>& pollEvents);
    void renderFrame(bool resumed);
    bool running() const { return running_; }

private:
    void initializeInstance();
    std::vector<XrViewConfigurationView> initializeSystem();
    void initializeDicomPicker();
    void createSwapchains(const std::vector<XrViewConfigurationView>& config,
                          const std::function<void()>& pollStartupEvents);
    XrSpace createSpace(XrReferenceSpaceType type) const;
    void initializePassthrough();
    void destroyPassthrough() noexcept;
    void disablePassthrough(const char* reason) noexcept;
    void onPassthroughEvent(XrPassthroughStateChangedFlagsFB flags, const char* source);
    void initializeMetrics();
    void configureRefreshRate();
    void reportMetrics();
    std::optional<double> renderEye(std::size_t eye, const XrView& view, const XrPosef& head,
                                    bool passthrough);
    bool renderProjection(XrTime displayTime, bool passthrough,
                          std::array<XrCompositionLayerProjectionView, eyeCount>& projectionViews,
                          std::optional<double>& gpuMs);

    ANativeActivity* activity_;
    LaunchOptions options_;
    XrInstance instance_ = XR_NULL_HANDLE;
    XrSystemId system_ = XR_NULL_SYSTEM_ID;
    XrSession session_ = XR_NULL_HANDLE;
    XrSpace localSpace_ = XR_NULL_HANDLE;
    XrSpace headSpace_ = XR_NULL_HANDLE;
    XrActionSet dicomActions_ = XR_NULL_HANDLE;
    XrAction dicomPicker_ = XR_NULL_HANDLE;
    std::array<XrSwapchain, eyeCount> swapchains_{};
    std::array<XrExtent2Di, eyeCount> sizes_{};
    VulkanRenderer graphics_;
    XrPassthroughFB passthrough_ = XR_NULL_HANDLE;
    XrPassthroughLayerFB passthroughLayer_ = XR_NULL_HANDLE;
    PFN_xrDestroyPassthroughFB destroyFeature_ = nullptr;
    PFN_xrDestroyPassthroughLayerFB destroyLayer_ = nullptr;
    PFN_xrGetDisplayRefreshRateFB getDisplayRefreshRate_ = nullptr;
    PFN_xrQueryPerformanceMetricsCounterMETA queryPerformanceCounter_ = nullptr;
    XrPath compositorDrops_ = XR_NULL_PATH;
    AThermalManager* thermal_ = nullptr;
    FrameMetrics metrics_;
    uint32_t passthroughFrames_ = 0;
    bool passthroughAllowed_ = false;
    bool refreshRateAvailable_ = false;
    bool runtimeMetricsAvailable_ = false;
    bool touchPlusAvailable_ = false;
    bool running_ = false;
    bool firstFrame_ = true;
};

XrApp::~XrApp() {
    if (thermal_) {
        AThermal_releaseManager(thermal_);
    }
    destroyPassthrough();
    graphics_.destroyEyeTargets();
    if (session_ != XR_NULL_HANDLE) {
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
                throw std::runtime_error("Android meldet keine verfügbare OpenXR-Laufzeit "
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
            throw std::runtime_error(std::string("Die OpenXR-Laufzeit benötigt die Erweiterung ") +
                                     extension + " für diese App.");
        }
    }
    if (!options_.stereoTest) {
        refreshRateAvailable_ = available(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        if (refreshRateAvailable_) {
            enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        }
        runtimeMetricsAvailable_ = available(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
        if (runtimeMetricsAvailable_) {
            enabled.push_back(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
        }
    }
    if (options_.dicomPickerEnabled()) {
        touchPlusAvailable_ = available(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        if (touchPlusAvailable_) {
            enabled.push_back(XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        }
    }
    if (options_.forceOpaque) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "Opaque VR forced by launch option");
    } else if (available(XR_FB_PASSTHROUGH_EXTENSION_NAME)) {
        enabled.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);
        passthroughAllowed_ = true;
    } else {
        __android_log_print(ANDROID_LOG_INFO, logTag, "XR_FB_passthrough unavailable; using opaque VR");
    }
    for (const auto& extension : extensions) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR extension available: %s v%u",
                            extension.extensionName, extension.extensionVersion);
    }
    for (const char* extension : enabled) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR extension enabled: %s", extension);
    }

    XrInstanceCreateInfoAndroidKHR androidInfo{.type = XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    androidInfo.applicationVM = activity_->vm;
    androidInfo.applicationActivity = activity_->clazz;
    XrInstanceCreateInfo info{.type = XR_TYPE_INSTANCE_CREATE_INFO};
    info.next = &androidInfo;
    constexpr char name[] = "LiverNavXR";
    std::copy(std::begin(name), std::end(name), info.applicationInfo.applicationName);
    info.applicationInfo.applicationVersion = 1;
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    info.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
    info.enabledExtensionNames = enabled.data();
    checkXr(XR_NULL_HANDLE, xrCreateInstance(&info, &instance_), "xrCreateInstance");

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
    XrSystemProperties properties{.type = XR_TYPE_SYSTEM_PROPERTIES};
    checkXr(instance_, xrGetSystemProperties(instance_, system_, &properties),
            "xrGetSystemProperties");
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR system: %s", properties.systemName);

    const auto configs = enumerate<XrViewConfigurationType>(
        instance_, "xrEnumerateViewConfigurations",
        [this](uint32_t capacity, uint32_t* count, XrViewConfigurationType* data) {
            return xrEnumerateViewConfigurations(instance_, system_, capacity, count, data);
        });
    if (std::find(configs.begin(), configs.end(), stereo) == configs.end()) {
        throw std::runtime_error("Die OpenXR-Laufzeit meldet keine primäre Stereo-Ansicht.");
    }
    const auto blendModes = enumerate<XrEnvironmentBlendMode>(
        instance_, "xrEnumerateEnvironmentBlendModes",
        [this](uint32_t capacity, uint32_t* count, XrEnvironmentBlendMode* data) {
            return xrEnumerateEnvironmentBlendModes(instance_, system_, stereo, capacity, count, data);
        });
    if (std::find(blendModes.begin(), blendModes.end(), opaque) == blendModes.end()) {
        throw std::runtime_error("Die OpenXR-Laufzeit meldet keinen opaken Stereo-Kompositionsmodus.");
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
        throw std::runtime_error("Die OpenXR-Laufzeit meldet eine unerwartete Anzahl Stereo-Ansichten.");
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
    createSwapchains(views, pollStartupEvents);
    if (options_.dicomPickerEnabled()) {
        try {
            initializeDicomPicker();
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "M3 picker input unavailable: %s", error.what());
            dicomPicker_ = XR_NULL_HANDLE;
        }
    }
    if (!options_.stereoTest) {
        initializeMetrics();
    }
}

void XrApp::initializeDicomPicker() {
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
        .localizedActionName = "Open phantom DICOM",
    };
    checkXr(instance_, xrCreateAction(dicomActions_, &action, &dicomPicker_), "xrCreateAction");
    std::vector<std::pair<const char*, const char*>> profiles{
        {"/interaction_profiles/oculus/touch_controller", "/user/hand/right/input/a/click"},
        {"/interaction_profiles/khr/simple_controller", "/user/hand/right/input/select/click"},
    };
    if (touchPlusAvailable_) {
        profiles.emplace_back("/interaction_profiles/meta/touch_controller_plus", "/user/hand/right/input/a/click");
    }
    bool supported = false;
    for (const auto& [profile, binding] : profiles) {
        XrPath profilePath = XR_NULL_PATH;
        XrPath bindingPath = XR_NULL_PATH;
        checkXr(instance_, xrStringToPath(instance_, profile, &profilePath), "xrStringToPath (profile)");
        checkXr(instance_, xrStringToPath(instance_, binding, &bindingPath), "xrStringToPath (picker binding)");
        const XrActionSuggestedBinding suggestion{dicomPicker_, bindingPath};
        const XrInteractionProfileSuggestedBinding bindings{
            .type = XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
            .interactionProfile = profilePath,
            .countSuggestedBindings = 1,
            .suggestedBindings = &suggestion,
        };
        const XrResult result = xrSuggestInteractionProfileBindings(instance_, &bindings);
        if (result != XR_ERROR_PATH_UNSUPPORTED) {
            checkXr(instance_, result, "xrSuggestInteractionProfileBindings (DICOM picker)");
            supported = true;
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

void XrApp::pollDicomPicker(JNIEnv* env) {
    if (dicomPicker_ == XR_NULL_HANDLE) {
        return;
    }
    const XrActiveActionSet active{dicomActions_, XR_NULL_PATH};
    const XrActionsSyncInfo sync{
        .type = XR_TYPE_ACTIONS_SYNC_INFO,
        .countActiveActionSets = 1,
        .activeActionSets = &active,
    };
    const XrResult synced = xrSyncActions(session_, &sync);
    if (synced == XR_SESSION_NOT_FOCUSED || synced == XR_SESSION_LOSS_PENDING) {
        return;
    }
    checkXr(instance_, synced, "xrSyncActions");
    const XrActionStateGetInfo get{.type = XR_TYPE_ACTION_STATE_GET_INFO, .action = dicomPicker_};
    XrActionStateBoolean state{.type = XR_TYPE_ACTION_STATE_BOOLEAN};
    checkXr(instance_, xrGetActionStateBoolean(session_, &get, &state), "xrGetActionStateBoolean");
    if (state.isActive && state.changedSinceLastSync && state.currentState &&
        !openDicomPicker(env, activity_->clazz)) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M3 could not open the DICOM picker");
    }
}

void XrApp::receiveDicomVolume(JNIEnv* env, DicomInbox& inbox,
                              const std::function<void()>& pollEvents) {
    const auto pending = inbox.take();
    if (pending) {
        try {
            graphics_.setDicomVolume(*pending, pollEvents);
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "M3 DICOM upload failed: %s", error.what());
            showDicomUploadError(env, activity_->clazz);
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
    const auto supported = [this](int64_t format) {
        return graphics_.supportsColorFormat(static_cast<VkFormat>(format), options_.volumeTransfer);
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
    const liver::PhantomGeometry* phantom = nullptr;
    if (!options_.stereoTest) {
        phantom = options_.baseline500MiB ? &liver::kBaselinePhantom : &liver::kPreviewPhantom;
    }
    graphics_.createScene(static_cast<VkFormat>(*color), activity_->assetManager, phantom,
                          options_.volumeRenderOptions(), pollStartupEvents);
    if (options_.volumeTransfer || options_.volumeClip) {
        __android_log_print(ANDROID_LOG_INFO, logTag, "M3 volume_transfer=%d volume_clip=%d clip_offset_mm=%d",
                            options_.volumeTransfer, options_.volumeClip, options_.clipOffsetMm);
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR swapchain Vulkan format: %" PRId64, *color);

    for (std::size_t eye = 0; eye < eyeCount; ++eye) {
        pollStartupEvents();
        XrSwapchainCreateInfo info{.type = XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        info.format = *color;
        info.sampleCount = 1;
        info.width = config[eye].recommendedImageRectWidth;
        info.height = config[eye].recommendedImageRectHeight;
        info.faceCount = 1;
        info.arraySize = 1;
        info.mipCount = 1;
        constexpr auto maxDimension = static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
        if (!info.width || !info.height || info.width > maxDimension || info.height > maxDimension) {
            throw std::runtime_error("OpenXR reports an invalid recommended swapchain extent");
        }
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

        XrPassthroughCreateInfoFB feature{.type = XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
        feature.flags = XR_PASSTHROUGH_IS_RUNNING_AT_CREATION_BIT_FB;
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
        if (options_.baseline500MiB) {
            const auto enumerateRates = xrFunction<PFN_xrEnumerateDisplayRefreshRatesFB>(
                instance_, "xrEnumerateDisplayRefreshRatesFB");
            const auto rates = enumerate<float>(
                instance_, "xrEnumerateDisplayRefreshRatesFB",
                [&](uint32_t capacity, uint32_t* count, float* data) {
                    return enumerateRates(session_, capacity, count, data);
                });
            constexpr float targetHz = 90.0f;
            const auto target = std::find_if(rates.begin(), rates.end(), [](float rate) {
                return std::abs(rate - targetHz) < 0.1f;
            });
            if (target != rates.end()) {
                const auto requestRate = xrFunction<PFN_xrRequestDisplayRefreshRateFB>(
                    instance_, "xrRequestDisplayRefreshRateFB");
                checkXr(instance_, requestRate(session_, *target), "xrRequestDisplayRefreshRateFB");
                __android_log_print(ANDROID_LOG_INFO, logTag, "M2 display requested_hz=%.1f", *target);
            } else {
                __android_log_print(ANDROID_LOG_INFO, logTag, "M2 display 90 Hz unavailable");
            }
        }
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
        switch (event.type) {
            case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
                throw std::runtime_error("Die OpenXR-Laufzeit wurde beendet.");
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
                const auto& changed = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
                if (changed.session != session_) {
                    break;
                }
                switch (changed.state) {
                    case XR_SESSION_STATE_READY:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session READY");
                        if (!running_) {
                            XrSessionBeginInfo begin{.type = XR_TYPE_SESSION_BEGIN_INFO};
                            begin.primaryViewConfigurationType = stereo;
                            checkXr(instance_, xrBeginSession(session_, &begin), "xrBeginSession");
                            running_ = true;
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
                        throw std::runtime_error("Die OpenXR-Sitzung wurde von der Laufzeit beendet.");
                    default:
                        __android_log_print(ANDROID_LOG_INFO, logTag, "OpenXR session state: %d", changed.state);
                        break;
                }
                break;
            }
            case XR_TYPE_EVENT_DATA_PASSTHROUGH_STATE_CHANGED_FB:
                onPassthroughEvent(reinterpret_cast<const XrEventDataPassthroughStateChangedFB&>(event).flags,
                                   "OpenXR runtime");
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

std::optional<double> XrApp::renderEye(std::size_t eye, const XrView& view, const XrPosef& head,
                                      bool passthrough) {
    const XrSwapchain swapchain = swapchains_[eye];
    const XrSwapchainImageAcquireInfo acquire{.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t index = 0;
    checkXr(instance_, xrAcquireSwapchainImage(swapchain, &acquire, &index), "xrAcquireSwapchainImage");
    XrSwapchainImageWaitInfo wait{.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    XrResult result;
    do {
        result = xrWaitSwapchainImage(swapchain, &wait);
    } while (result == XR_TIMEOUT_EXPIRED);
    checkXr(instance_, result, "xrWaitSwapchainImage");
    const XrSwapchainImageReleaseInfo release{.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    std::optional<double> gpuMs;
    try {
        if (result == XR_SESSION_LOSS_PENDING) {
            throw std::runtime_error("OpenXR reported session loss while waiting for a stereo image");
        }
        gpuMs = graphics_.draw(eye, index, view, head, passthrough);
    } catch (...) {
        xrReleaseSwapchainImage(swapchain, &release);
        throw;
    }
    result = xrReleaseSwapchainImage(swapchain, &release);
    checkXr(instance_, result, "xrReleaseSwapchainImage");
    if (result == XR_SESSION_LOSS_PENDING) {
        throw std::runtime_error("OpenXR reported session loss while releasing a stereo image");
    }
    return gpuMs;
}

bool XrApp::renderProjection(XrTime displayTime, bool passthrough,
                             std::array<XrCompositionLayerProjectionView, eyeCount>& projectionViews,
                             std::optional<double>& gpuMs) {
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
        return false;
    }

    double gpuTotal = 0;
    bool allTimestamps = true;
    for (std::size_t eye = 0; eye < eyeCount; ++eye) {
        const auto eyeGpuMs = renderEye(eye, views[eye], head.pose, passthrough);
        allTimestamps &= eyeGpuMs.has_value();
        gpuTotal += eyeGpuMs.value_or(0.0);
        auto& projection = projectionViews[eye];
        projection.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projection.pose = views[eye].pose;
        projection.fov = views[eye].fov;
        projection.subImage.swapchain = swapchains_[eye];
        projection.subImage.imageRect.extent = sizes_[eye];
    }
    if (allTimestamps) {
        gpuMs = gpuTotal;
    }
    return true;
}

void XrApp::renderFrame(bool resumed) {
    const XrFrameWaitInfo wait{.type = XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{.type = XR_TYPE_FRAME_STATE};
    const XrResult waited = xrWaitFrame(session_, &wait, &frame);
    checkXr(instance_, waited, "xrWaitFrame");
    const auto cpuWallStart = FrameClock::now();
    const auto cpuThreadStart = options_.stereoTest ? std::nullopt : threadCpuTime();
    const XrFrameBeginInfo begin{.type = XR_TYPE_FRAME_BEGIN_INFO};
    const XrResult begun = xrBeginFrame(session_, &begin);
    checkXr(instance_, begun, "xrBeginFrame");

    XrFrameEndInfo end{.type = XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = opaque;
    const bool lossPending = waited == XR_SESSION_LOSS_PENDING || begun == XR_SESSION_LOSS_PENDING;
    const bool passthrough = passthroughLayer_ != XR_NULL_HANDLE;
    std::array<XrCompositionLayerProjectionView, eyeCount> views{};
    XrCompositionLayerProjection projection{.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerPassthroughFB background{.type = XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
    std::array<const XrCompositionLayerBaseHeader*, 2> layers{};
    std::optional<double> gpuMs;
    try {
        // XR_FRAME_DISCARDED refers to the previous frame. This frame has begun.
        if (!lossPending && resumed && frame.shouldRender &&
            renderProjection(frame.predictedDisplayTime, passthrough, views, gpuMs)) {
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
        throw std::runtime_error("Die OpenXR-Sitzung wurde von der Laufzeit beendet.");
    }
    if (!options_.stereoTest) {
        const auto cpuWallEnd = FrameClock::now();
        const auto cpuThreadEnd = threadCpuTime();
        std::optional<double> cpuThreadMs;
        if (cpuThreadStart && cpuThreadEnd) {
            cpuThreadMs = (*cpuThreadEnd - *cpuThreadStart).count();
        }
        if (metrics_.observe(cpuWallEnd, frame, resumed, end.layerCount != 0, begun == XR_FRAME_DISCARDED,
                             Milliseconds(cpuWallEnd - cpuWallStart).count(), cpuThreadMs, gpuMs)) {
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
}  // namespace livernav::xr

extern "C" void android_main(android_app* app) {
    using namespace livernav::xr;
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
        XrApp xr(app->activity, options);
        xr.initialize(pollStartupEvents);
        std::optional<DicomInbox> dicomInbox;
        if (options.dicomPickerEnabled()) {
            dicomInbox.emplace(app->activity->clazz);
        }
        const auto pollUploadEvents = [&] {
            pollAndroid(app, 0);
            if (app->destroyRequested) {
                throw ActivityDestroyed{};
            }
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
            if (xr.running()) {
                if (state.resumed && dicomInbox) {
                    xr.receiveDicomVolume(env, *dicomInbox, pollUploadEvents);
                    xr.pollDicomPicker(env);
                }
                xr.renderFrame(state.resumed);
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
