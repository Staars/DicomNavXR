#pragma once

#include "dicom_reduction.hpp"
#include "hybrid_envelope.hpp"
#include "mesh_ply.hpp"
#include "viewer_table.hpp"

#include <jni.h>

#include <optional>
#include <string>

namespace dicomnav::xr {

enum class DicomImportStatus {
    // Values sent by MainActivity.reportDicomPickerStatus.
    Idle = 0,
    Selecting = 1,
    Staging = 2,
    PickerFailed = 3,
    StageFailed = 4,
    Decoding,
    PreparingTable,
    Reducing,
    AwaitingUpload,
    Uploading,
    AwaitingPlacement,
    DecodeFailed,
    UploadFailed,
    PickerUnavailable,
    VerifyingPackage,
    PackageInvalid,
    PackageStorageFailed,
    SpeedProfileFailed,
};

constexpr bool dicomImportInProgress(DicomImportStatus status) {
    switch (status) {
        case DicomImportStatus::Selecting:
        case DicomImportStatus::Staging:
        case DicomImportStatus::Decoding:
        case DicomImportStatus::VerifyingPackage:
        case DicomImportStatus::PreparingTable:
        case DicomImportStatus::Reducing:
        case DicomImportStatus::AwaitingUpload:
        case DicomImportStatus::Uploading:
        case DicomImportStatus::AwaitingPlacement: return true;
        default: return false;
    }
}

// Request and result values also appear in MainActivity. Origin values also appear in LocalPackageStore.
enum class CtPackageRequest { Startup, ReloadOrPicker, Reload, RestoreCurrent, RestorePrevious, OpenPair };
enum class CtPackageImportResult { Queued, Invalid, Inactive };
enum class CtPackageOrigin { Incoming, Current, Previous };
enum class CtPackageProfile { Initial = -1, Baseline, Fast, Fastest };

struct CtPackageImport {
    std::string generation;
    CtPackageOrigin origin;
    bool paired = false;
    bool speedAvailable = false;
    CtPackageProfile profile = CtPackageProfile::Initial;
    uint32_t reductionFactor = 1;
};

class DicomInbox {
public:
    struct Import {
        dicomnav::DicomVolume volume;
        std::optional<TissueBounds> tissueBounds;
        bool trialRoi;
        std::optional<HybridEnvelope> envelope;
        std::optional<CtPackageImport> package;
        std::optional<MeshInspectionGeometry> mesh;
        bool meshOnlyProfile = false;
    };

    struct Update {
        DicomImportStatus status;
        int progressPercent;
        std::optional<Import> import;
    };

    DicomInbox(jobject activity, uint32_t reductionFactor, dicomnav::DicomReductionFilter reductionFilter);
    ~DicomInbox();
    DicomInbox(const DicomInbox&) = delete;
    DicomInbox& operator=(const DicomInbox&) = delete;

    Update take();
    bool canOpenPicker() const;
    bool canLoadPair() const;
    void finishUpload(DicomImportStatus result);
    void finishPlacement();
    static jstring import(JNIEnv* env, jobject activity, jobjectArray paths, bool trialRoi,
                          jstring envelopePath);
    static CtPackageImportResult importPackage(JNIEnv* env, jobject activity, jstring path, jstring meshPath,
                                               jstring generation, jint origin, bool speedAvailable, jint profile);
    static void reportPickerStatus(JNIEnv* env, jobject activity, DicomImportStatus status);
    static void reportStagingProgress(JNIEnv* env, jobject activity, int percent);

private:
    jobject activity_;
    const uint32_t reductionFactor_;
    const dicomnav::DicomReductionFilter reductionFilter_;
    uint64_t generation_ = 0;
    DicomImportStatus status_ = DicomImportStatus::Idle;
    int progressPercent_ = -1;
    std::optional<Import> pending_;
};

bool startCtPackage(JNIEnv* env, jobject activity, CtPackageRequest request, bool pair = false);
bool startCtPackageProfile(JNIEnv* env, jobject activity, const CtPackageImport& package, CtPackageProfile profile);
bool activateCtPackage(JNIEnv* env, jobject activity, const CtPackageImport& package);
bool rejectCtPackage(JNIEnv* env, jobject activity, const CtPackageImport& package, bool storageFailed);
bool openDicomPicker(JNIEnv* env, jobject activity);
#if DICOMNAV_CT_TRIAL_ENABLED
bool startStagedDicomRoi(JNIEnv* env, jobject activity);
bool startStagedHybrid(JNIEnv* env, jobject activity);
#endif
void showDicomUploadError(JNIEnv* env, jobject activity);

}  // namespace dicomnav::xr
