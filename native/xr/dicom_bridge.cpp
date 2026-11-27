#include "dicom_bridge.hpp"

#include "xr_checks.hpp"

#include <android/log.h>

#include <memory>
#include <mutex>
#include <utility>

namespace livernav::xr {
namespace {

std::mutex inboxMutex;
DicomInbox* activeInbox = nullptr;
uint64_t lastGeneration = 0;

bool jniFailed(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    env->ExceptionClear();
    return true;
}

bool callActivity(JNIEnv* env, jobject activity, const char* name, const char* message = nullptr) {
    if (env->PushLocalFrame(2) < 0) {
        jniFailed(env);
        return false;
    }
    const jclass activityClass = env->GetObjectClass(activity);
    const jmethodID method = activityClass ? env->GetMethodID(
        activityClass, name, message ? "(Ljava/lang/String;)V" : "()V") : nullptr;
    if (jniFailed(env) || !method) {
        env->PopLocalFrame(nullptr);
        return false;
    }
    if (message) {
        const jstring text = env->NewStringUTF(message);
        if (jniFailed(env) || !text) {
            env->PopLocalFrame(nullptr);
            return false;
        }
        env->CallVoidMethod(activity, method, text);
    } else {
        env->CallVoidMethod(activity, method);
    }
    const bool succeeded = !jniFailed(env);
    env->PopLocalFrame(nullptr);
    return succeeded;
}

}  // namespace

DicomInbox::DicomInbox(jobject activity) : activity_(activity) {
    // NativeActivity's global reference remains live for the lifetime of android_main.
    std::lock_guard lock(inboxMutex);
    generation_ = ++lastGeneration;
    activeInbox = this;
}

DicomInbox::~DicomInbox() {
    std::lock_guard lock(inboxMutex);
    if (activeInbox == this) {
        activeInbox = nullptr;
    }
}

std::optional<liver::DicomVolume> DicomInbox::take() {
    std::lock_guard lock(inboxMutex);
    return std::exchange(pending_, std::nullopt);
}

jstring DicomInbox::import(JNIEnv* env, jobject activity, jobjectArray paths) {
    constexpr char inactive[] = "The DICOM viewer is no longer active.";
    constexpr char unreadable[] = "The staged DICOM series could not be read.";
    uint64_t generation = 0;
    {
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || !env->IsSameObject(activity, activeInbox->activity_)) {
            return env->NewStringUTF(inactive);
        }
        generation = activeInbox->generation_;
    }

    try {
        const jsize count = paths ? env->GetArrayLength(paths) : 0;
        if (count <= 0) {
            return env->NewStringUTF(unreadable);
        }
        std::vector<std::filesystem::path> files;
        files.reserve(static_cast<std::size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            const auto value = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
            if (env->ExceptionCheck()) {
                return nullptr;
            }
            if (!value) {
                return env->NewStringUTF(unreadable);
            }
            {
                const auto releasePath = [env, value](const char* text) {
                    env->ReleaseStringUTFChars(value, text);
                };
                const std::unique_ptr<const char, decltype(releasePath)> text(
                    env->GetStringUTFChars(value, nullptr), releasePath);
                if (!text) {
                    return nullptr;
                }
                // The activity generates ASCII filenames in its own private cache.
                files.emplace_back(text.get());
            }
            env->DeleteLocalRef(value);
        }

        auto result = liver::import_dicom_series(files);
        if (!result.volume) {
            return env->NewStringUTF(result.diagnostic.c_str());
        }
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || activeInbox->generation_ != generation) {
            return env->NewStringUTF(inactive);
        }
        activeInbox->pending_ = std::move(result.volume);
        return nullptr;
    } catch (const std::exception&) {
        return env->NewStringUTF(unreadable);
    }
}

bool openDicomPicker(JNIEnv* env, jobject activity) {
    return callActivity(env, activity, "startDicomPicker");
}

void showDicomUploadError(JNIEnv* env, jobject activity) {
    if (!callActivity(env, activity, "showDicomUploadError", "The DICOM volume could not be uploaded.")) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M3 could not display the upload diagnostic");
    }
}

}  // namespace livernav::xr

extern "C" JNIEXPORT jstring JNICALL
Java_org_livernavxr_research_MainActivity_importDicomSeries(JNIEnv* env, jobject activity,
                                                           jobjectArray paths) {
    return livernav::xr::DicomInbox::import(env, activity, paths);
}
