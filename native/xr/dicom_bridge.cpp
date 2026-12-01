#include "dicom_bridge.hpp"

#include "xr_checks.hpp"

#include <android/log.h>

#include <algorithm>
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

DicomInbox::DicomInbox(jobject activity, uint32_t reductionFactor,
                       liver::DicomReductionFilter reductionFilter)
    : activity_(activity), reductionFactor_(reductionFactor), reductionFilter_(reductionFilter) {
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

DicomInbox::Update DicomInbox::take() {
    std::lock_guard lock(inboxMutex);
    if (status_ == DicomImportStatus::AwaitingUpload) {
        status_ = DicomImportStatus::Uploading;
    }
    return {status_, progressPercent_, std::exchange(pending_, std::nullopt)};
}

bool DicomInbox::canOpenPicker() const {
    std::lock_guard lock(inboxMutex);
    return !dicomImportInProgress(status_);
}

void DicomInbox::finishUpload(bool succeeded) {
    std::lock_guard lock(inboxMutex);
    if (status_ == DicomImportStatus::Uploading) {
        status_ = succeeded ? DicomImportStatus::AwaitingPlacement : DicomImportStatus::UploadFailed;
    }
}

void DicomInbox::finishPlacement() {
    std::lock_guard lock(inboxMutex);
    if (status_ == DicomImportStatus::AwaitingPlacement) {
        status_ = DicomImportStatus::Idle;
    }
}

void DicomInbox::reportPickerStatus(JNIEnv* env, jobject activity, DicomImportStatus status) {
    std::lock_guard lock(inboxMutex);
    if (!activeInbox || !env->IsSameObject(activity, activeInbox->activity_)) {
        return;
    }
    switch (status) {
        case DicomImportStatus::Selecting:
        case DicomImportStatus::Idle:
        case DicomImportStatus::PickerFailed:
        case DicomImportStatus::Staging:
        case DicomImportStatus::StageFailed:
            activeInbox->status_ = status;
            activeInbox->progressPercent_ = -1;
            break;
        default:
            break;
    }
}

void DicomInbox::reportStagingProgress(JNIEnv* env, jobject activity, int percent) {
    std::lock_guard lock(inboxMutex);
    if (activeInbox && activeInbox->status_ == DicomImportStatus::Staging &&
        env->IsSameObject(activity, activeInbox->activity_)) {
        activeInbox->progressPercent_ = std::clamp(percent, 0, 100);
    }
}

jstring DicomInbox::import(JNIEnv* env, jobject activity, jobjectArray paths, bool trialRoi,
                           jstring envelopePath) {
    constexpr char inactive[] = "The DICOM viewer is no longer active.";
    constexpr char unreadable[] = "The staged DICOM series could not be read.";
    uint64_t generation = 0;
    uint32_t reductionFactor = 1;
    liver::DicomReductionFilter reductionFilter = liver::DicomReductionFilter::Maximum;
    {
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || !env->IsSameObject(activity, activeInbox->activity_)) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM decode skipped: viewer inactive");
            return env->NewStringUTF(inactive);
        }
        generation = activeInbox->generation_;
        reductionFactor = activeInbox->reductionFactor_;
        reductionFilter = activeInbox->reductionFilter_;
        activeInbox->status_ = DicomImportStatus::Decoding;
        activeInbox->progressPercent_ = 0;
    }

    const jsize count = paths ? env->GetArrayLength(paths) : 0;
    const char* phase = "decode";
    const auto report = [generation](DicomImportStatus status, int percent = -1) {
        std::lock_guard lock(inboxMutex);
        if (activeInbox && activeInbox->generation_ == generation) {
            activeInbox->status_ = status;
            activeInbox->progressPercent_ = percent;
        }
    };
    const auto fail = [&](const char* diagnostic) -> jstring {
        __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM %s failed: %s", phase, diagnostic);
        report(DicomImportStatus::DecodeFailed);
        return env->ExceptionCheck() ? nullptr : env->NewStringUTF(diagnostic);
    };
    try {
        __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM decode started");
        if (count <= 0 || ((trialRoi || envelopePath) && !LIVERNAV_CT_TRIAL_ENABLED) ||
            (envelopePath && (trialRoi || reductionFactor != 1))) {
            return fail(unreadable);
        }
        std::optional<HybridEnvelope> envelope;
        if (envelopePath) {
            phase = "hybrid envelope";
            const auto releasePath = [env, envelopePath](const char* text) {
                env->ReleaseStringUTFChars(envelopePath, text);
            };
            const std::unique_ptr<const char, decltype(releasePath)> text(
                env->GetStringUTFChars(envelopePath, nullptr), releasePath);
            if (!text) {
                return fail(unreadable);
            }
            try {
                envelope = readHybridEnvelope(text.get());
            } catch (const std::runtime_error&) {
                return fail("The staged hybrid envelope is invalid.");
            }
            phase = "decode";
        }
        std::vector<std::filesystem::path> files;
        files.reserve(static_cast<std::size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            const auto value = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
            if (env->ExceptionCheck() || !value) {
                return fail(unreadable);
            }
            {
                const auto releasePath = [env, value](const char* text) {
                    env->ReleaseStringUTFChars(value, text);
                };
                const std::unique_ptr<const char, decltype(releasePath)> text(
                    env->GetStringUTFChars(value, nullptr), releasePath);
                if (!text) {
                    return fail(unreadable);
                }
                // The activity supplies only controlled ASCII filenames in private storage.
                files.emplace_back(text.get());
            }
            env->DeleteLocalRef(value);
        }

        auto result = liver::import_dicom_series(files, [](const liver::DicomSeriesGeometry&) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM geometry validated");
        }, [&](std::size_t completed, std::size_t total) {
            report(DicomImportStatus::Decoding, static_cast<int>(100.0 * completed / total));
        }, envelope ? envelope->seriesMatch() : liver::DicomSeriesMatch{});
        if (!result.volume) {
            return fail(result.diagnostic.c_str());
        }
        const auto& raw = result.volume->geometry.dimensions;
        if (trialRoi && (raw.x != 138 || raw.y != 138 || raw.z != 300)) {
            return fail("The staged CT trial ROI must measure 138 by 138 by 300 voxels.");
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM decode complete");
        phase = "posterior reference";
        report(DicomImportStatus::PreparingTable);
        const auto tissueBounds = envelope && envelope->crop ? std::nullopt : sampleTissueBounds(*result.volume);
        phase = "reduction";
        if (reductionFactor != 1) {
            report(DicomImportStatus::Reducing);
            *result.volume = liver::reduce_dicom_volume(*result.volume, reductionFactor, reductionFilter);
        }
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || activeInbox->generation_ != generation) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM upload skipped: viewer inactive");
            return env->NewStringUTF(inactive);
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM upload queued");
        activeInbox->pending_.emplace(Import{std::move(*result.volume), tissueBounds, trialRoi,
                                             std::move(envelope)});
        activeInbox->status_ = DicomImportStatus::AwaitingUpload;
        activeInbox->progressPercent_ = -1;
        return nullptr;
    } catch (const std::exception&) {
        return fail(unreadable);
    }
}

bool openDicomPicker(JNIEnv* env, jobject activity) {
    return callActivity(env, activity, "startDicomPicker");
}

#if LIVERNAV_CT_TRIAL_ENABLED
bool startStagedDicomRoi(JNIEnv* env, jobject activity) {
    return callActivity(env, activity, "startStagedDicomRoi");
}

bool startStagedHybrid(JNIEnv* env, jobject activity) {
    return callActivity(env, activity, "startStagedHybrid");
}
#endif

void showDicomUploadError(JNIEnv* env, jobject activity) {
    if (!callActivity(env, activity, "showDicomUploadError", "The DICOM volume could not be uploaded.")) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "M3 could not display the upload diagnostic");
    }
}

}  // namespace livernav::xr

extern "C" JNIEXPORT jstring JNICALL
Java_org_livernavxr_research_MainActivity_importDicomSeries(JNIEnv* env, jobject activity,
                                                           jobjectArray paths, jboolean trialRoi,
                                                           jstring envelopePath) {
    return livernav::xr::DicomInbox::import(env, activity, paths, trialRoi == JNI_TRUE, envelopePath);
}

extern "C" JNIEXPORT void JNICALL
Java_org_livernavxr_research_MainActivity_reportDicomPickerStatus(JNIEnv* env, jobject activity,
                                                                jint status) {
    livernav::xr::DicomInbox::reportPickerStatus(env, activity,
                                               static_cast<livernav::xr::DicomImportStatus>(status));
}

extern "C" JNIEXPORT void JNICALL
Java_org_livernavxr_research_MainActivity_reportDicomStagingProgress(JNIEnv* env, jobject activity,
                                                                    jint percent) {
    livernav::xr::DicomInbox::reportStagingProgress(env, activity, percent);
}
