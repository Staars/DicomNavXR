#include "dicom_bridge.hpp"

#include "ct_package.hpp"
#include "xr_checks.hpp"

#include <android/log.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace dicomnav::xr {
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

bool callPackageResult(JNIEnv* env, jobject activity, const char* name, const char* signature,
                       const CtPackageImport& package, jvalue option) {
    if (env->PushLocalFrame(2) < 0) {
        jniFailed(env);
        return false;
    }
    const jclass activityClass = env->GetObjectClass(activity);
    const jmethodID method = activityClass ? env->GetMethodID(activityClass, name, signature) : nullptr;
    if (jniFailed(env) || !method) {
        env->PopLocalFrame(nullptr);
        return false;
    }
    const jstring id = env->NewStringUTF(package.generation.c_str());
    if (jniFailed(env) || !id) {
        env->PopLocalFrame(nullptr);
        return false;
    }
    const jvalue args[] = {{.l = id}, option, {.z = static_cast<jboolean>(package.paired)}};
    const bool applied = env->CallBooleanMethodA(activity, method, args) == JNI_TRUE;
    const bool succeeded = !jniFailed(env) && applied;
    env->PopLocalFrame(nullptr);
    return succeeded;
}

std::string packageArgument(JNIEnv* env, jstring value) {
    if (!value) {
        throw std::runtime_error("Missing CT package argument");
    }
    const auto release = [env, value](const char* text) { env->ReleaseStringUTFChars(value, text); };
    const std::unique_ptr<const char, decltype(release)> text(env->GetStringUTFChars(value, nullptr), release);
    if (jniFailed(env) || !text) {
        throw std::runtime_error("Unreadable CT package argument");
    }
    return text.get();
}

}  // namespace

DicomInbox::DicomInbox(jobject activity, uint32_t reductionFactor,
                       dicomnav::DicomReductionFilter reductionFilter)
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

bool DicomInbox::canLoadPair() const {
    std::lock_guard lock(inboxMutex);
    return status_ == DicomImportStatus::AwaitingPlacement || !dicomImportInProgress(status_);
}

void DicomInbox::finishUpload(DicomImportStatus result) {
    std::lock_guard lock(inboxMutex);
    if (status_ == DicomImportStatus::Uploading) {
        status_ = result;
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
        case DicomImportStatus::PackageStorageFailed:
        case DicomImportStatus::SpeedProfileFailed:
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
    dicomnav::DicomReductionFilter reductionFilter = dicomnav::DicomReductionFilter::Maximum;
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
        if (count <= 0 || ((trialRoi || envelopePath) && !DICOMNAV_CT_TRIAL_ENABLED) ||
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

        auto result = dicomnav::import_dicom_series(files, [](const dicomnav::DicomSeriesGeometry&) {
            __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM geometry validated");
        }, [&](std::size_t completed, std::size_t total) {
            report(DicomImportStatus::Decoding, static_cast<int>(100.0 * completed / total));
        }, envelope ? envelope->seriesMatch() : dicomnav::DicomSeriesMatch{});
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
            *result.volume = dicomnav::reduce_dicom_volume(*result.volume, reductionFactor, reductionFilter);
        }
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || activeInbox->generation_ != generation) {
            __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM upload skipped: viewer inactive");
            return env->NewStringUTF(inactive);
        }
        __android_log_print(ANDROID_LOG_INFO, logTag, "DICOM upload queued");
        activeInbox->pending_.emplace(Import{std::move(*result.volume), tissueBounds, trialRoi,
                                             std::move(envelope), std::nullopt});
        activeInbox->status_ = DicomImportStatus::AwaitingUpload;
        activeInbox->progressPercent_ = -1;
        return nullptr;
    } catch (const std::exception&) {
        return fail(unreadable);
    }
}

CtPackageImportResult DicomInbox::importPackage(JNIEnv* env, jobject activity, jstring path, jstring meshPath,
                                                jstring id, jint originValue, bool speedAvailable, jint profileValue) {
    uint64_t generation = 0;
    {
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || !env->IsSameObject(activity, activeInbox->activity_)) {
            return CtPackageImportResult::Inactive;
        }
        generation = activeInbox->generation_;
        activeInbox->status_ = DicomImportStatus::VerifyingPackage;
        activeInbox->progressPercent_ = 0;
    }
    const auto profile = static_cast<CtPackageProfile>(profileValue);
    const auto switchingProfile = profile != CtPackageProfile::Initial;
    const char* phase = "volume";
    try {
        const auto origin = static_cast<CtPackageOrigin>(originValue);
        if (origin != CtPackageOrigin::Incoming && origin != CtPackageOrigin::Current &&
            origin != CtPackageOrigin::Previous) {
            throw std::runtime_error("Invalid CT package origin");
        }
        if (switchingProfile && (profile < CtPackageProfile::Baseline || profile > CtPackageProfile::Fastest ||
                                 origin != CtPackageOrigin::Current || !meshPath)) {
            throw std::runtime_error("Invalid CT speed profile");
        }
        auto packageId = packageArgument(env, id);
        // A mesh-only switch addresses the active generation and keeps its CT resident.
        if (switchingProfile && !path) {
            phase = "mesh";
            auto mesh = readMeshPly(packageArgument(env, meshPath));
            std::lock_guard lock(inboxMutex);
            if (!activeInbox || activeInbox->generation_ != generation) {
                return CtPackageImportResult::Inactive;
            }
            CtPackageImport selection{std::move(packageId), origin, true, speedAvailable, profile};
            activeInbox->pending_.emplace(Import{{}, {}, false, {}, std::move(selection), std::move(mesh), true});
            activeInbox->status_ = DicomImportStatus::AwaitingUpload;
            activeInbox->progressPercent_ = -1;
            return CtPackageImportResult::Queued;
        }
        auto package = dicomnav::read_ct_package(packageArgument(env, path),
            [generation](std::size_t completed, std::size_t total) {
                std::lock_guard lock(inboxMutex);
                if (!activeInbox || activeInbox->generation_ != generation) {
                    throw std::runtime_error("CT viewer is inactive");
                }
                activeInbox->progressPercent_ = total ? static_cast<int>(100.0 * completed / total) : 0;
            });
        std::optional<HybridEnvelope> envelope;
        if (!package.envelope.vertices.empty()) {
            envelope.emplace(std::move(package.envelope));
        }
        const auto tissueBounds = switchingProfile || (envelope && envelope->crop) ? std::nullopt :
            sampleTissueBounds(package.volume);
        std::optional<MeshInspectionGeometry> mesh;
        if (meshPath) {
            phase = "mesh";
            mesh = readMeshPly(packageArgument(env, meshPath));
        }

        std::lock_guard lock(inboxMutex);
        if (!activeInbox || activeInbox->generation_ != generation) {
            return CtPackageImportResult::Inactive;
        }
        const CtPackageImport selection{std::move(packageId), origin, mesh.has_value(), speedAvailable,
                                        profile, package.reduction_factor};
        activeInbox->pending_.emplace(Import{std::move(package.volume), tissueBounds, false,
                                             std::move(envelope), selection, std::move(mesh)});
        activeInbox->status_ = DicomImportStatus::AwaitingUpload;
        activeInbox->progressPercent_ = -1;
        return CtPackageImportResult::Queued;
    } catch (const std::exception& error) {
        __android_log_print(ANDROID_LOG_WARN, logTag, "DICOM package %s rejected: %s", phase, error.what());
        std::lock_guard lock(inboxMutex);
        if (!activeInbox || activeInbox->generation_ != generation) {
            return CtPackageImportResult::Inactive;
        }
        // The worker can try the other optimized pair before reporting a terminal failure.
        if (!switchingProfile) {
            activeInbox->status_ = DicomImportStatus::PackageInvalid;
        }
        activeInbox->progressPercent_ = -1;
        return CtPackageImportResult::Invalid;
    }
}

bool startCtPackage(JNIEnv* env, jobject activity, CtPackageRequest request, bool pair) {
    const jclass activityClass = env->GetObjectClass(activity);
    const auto method = activityClass ? env->GetMethodID(activityClass, "startCtPackage", "(IZ)V") : nullptr;
    if (activityClass) {
        env->DeleteLocalRef(activityClass);
    }
    if (jniFailed(env) || !method) {
        return false;
    }
    env->CallVoidMethod(activity, method, static_cast<jint>(request), static_cast<jboolean>(pair));
    return !jniFailed(env);
}

bool startCtPackageProfile(JNIEnv* env, jobject activity, const CtPackageImport& package, CtPackageProfile profile) {
    if (env->PushLocalFrame(2) < 0) {
        jniFailed(env);
        return false;
    }
    const jclass activityClass = env->GetObjectClass(activity);
    const auto method = activityClass ? env->GetMethodID(
        activityClass, "startCtPackageProfile", "(Ljava/lang/String;I)V") : nullptr;
    if (jniFailed(env) || !method) {
        env->PopLocalFrame(nullptr);
        return false;
    }
    const auto id = env->NewStringUTF(package.generation.c_str());
    if (jniFailed(env) || !id) {
        env->PopLocalFrame(nullptr);
        return false;
    }
    env->CallVoidMethod(activity, method, id, static_cast<jint>(profile));
    const bool succeeded = !jniFailed(env);
    env->PopLocalFrame(nullptr);
    return succeeded;
}

bool activateCtPackage(JNIEnv* env, jobject activity, const CtPackageImport& package) {
    return callPackageResult(env, activity, "activateCtPackage", "(Ljava/lang/String;IZ)Z", package,
                             jvalue{.i = static_cast<jint>(package.origin)});
}

bool rejectCtPackage(JNIEnv* env, jobject activity, const CtPackageImport& package, bool storageFailed) {
    return callPackageResult(env, activity, "rejectCtPackage", "(Ljava/lang/String;ZZ)Z", package,
                             jvalue{.z = static_cast<jboolean>(storageFailed)});
}

bool openDicomPicker(JNIEnv* env, jobject activity) {
    return callActivity(env, activity, "startDicomPicker");
}

#if DICOMNAV_CT_TRIAL_ENABLED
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

}  // namespace dicomnav::xr

extern "C" JNIEXPORT jstring JNICALL
Java_org_dicomnavxr_research_MainActivity_importDicomSeries(JNIEnv* env, jobject activity,
                                                           jobjectArray paths, jboolean trialRoi,
                                                           jstring envelopePath) {
    return dicomnav::xr::DicomInbox::import(env, activity, paths, trialRoi == JNI_TRUE, envelopePath);
}

extern "C" JNIEXPORT jint JNICALL
Java_org_dicomnavxr_research_MainActivity_importCtPackage(JNIEnv* env, jobject activity,
                                                         jstring path, jstring meshPath, jstring id, jint origin,
                                                         jboolean speedAvailable, jint profile) {
    return static_cast<jint>(dicomnav::xr::DicomInbox::importPackage(
        env, activity, path, meshPath, id, origin, speedAvailable == JNI_TRUE, profile));
}

extern "C" JNIEXPORT void JNICALL
Java_org_dicomnavxr_research_MainActivity_reportCtPackageProfileError(JNIEnv* env, jobject activity) {
    dicomnav::xr::DicomInbox::reportPickerStatus(env, activity, dicomnav::xr::DicomImportStatus::SpeedProfileFailed);
}

extern "C" JNIEXPORT void JNICALL
Java_org_dicomnavxr_research_MainActivity_reportCtPackageStorageError(JNIEnv* env, jobject activity) {
    dicomnav::xr::DicomInbox::reportPickerStatus(env, activity, dicomnav::xr::DicomImportStatus::PackageStorageFailed);
}

extern "C" JNIEXPORT void JNICALL
Java_org_dicomnavxr_research_MainActivity_reportDicomPickerStatus(JNIEnv* env, jobject activity,
                                                                jint status) {
    dicomnav::xr::DicomInbox::reportPickerStatus(env, activity,
                                               static_cast<dicomnav::xr::DicomImportStatus>(status));
}

extern "C" JNIEXPORT void JNICALL
Java_org_dicomnavxr_research_MainActivity_reportDicomStagingProgress(JNIEnv* env, jobject activity,
                                                                    jint percent) {
    dicomnav::xr::DicomInbox::reportStagingProgress(env, activity, percent);
}
