#pragma once

#include "dicom_reduction.hpp"
#include "hybrid_envelope.hpp"
#include "viewer_table.hpp"

#include <jni.h>

#include <optional>

namespace livernav::xr {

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
};

constexpr bool dicomImportInProgress(DicomImportStatus status) {
    switch (status) {
        case DicomImportStatus::Selecting:
        case DicomImportStatus::Staging:
        case DicomImportStatus::Decoding:
        case DicomImportStatus::PreparingTable:
        case DicomImportStatus::Reducing:
        case DicomImportStatus::AwaitingUpload:
        case DicomImportStatus::Uploading:
        case DicomImportStatus::AwaitingPlacement: return true;
        default: return false;
    }
}

class DicomInbox {
public:
    struct Import {
        liver::DicomVolume volume;
        std::optional<TissueBounds> tissueBounds;
        bool trialRoi;
        std::optional<HybridEnvelope> envelope;
    };

    struct Update {
        DicomImportStatus status;
        int progressPercent;
        std::optional<Import> import;
    };

    DicomInbox(jobject activity, uint32_t reductionFactor, liver::DicomReductionFilter reductionFilter);
    ~DicomInbox();
    DicomInbox(const DicomInbox&) = delete;
    DicomInbox& operator=(const DicomInbox&) = delete;

    Update take();
    bool canOpenPicker() const;
    void finishUpload(bool succeeded);
    void finishPlacement();
    static jstring import(JNIEnv* env, jobject activity, jobjectArray paths, bool trialRoi,
                          jstring envelopePath);
    static void reportPickerStatus(JNIEnv* env, jobject activity, DicomImportStatus status);
    static void reportStagingProgress(JNIEnv* env, jobject activity, int percent);

private:
    jobject activity_;
    const uint32_t reductionFactor_;
    const liver::DicomReductionFilter reductionFilter_;
    uint64_t generation_ = 0;
    DicomImportStatus status_ = DicomImportStatus::Idle;
    int progressPercent_ = -1;
    std::optional<Import> pending_;
};

bool openDicomPicker(JNIEnv* env, jobject activity);
#if LIVERNAV_CT_TRIAL_ENABLED
bool startStagedDicomRoi(JNIEnv* env, jobject activity);
bool startStagedHybrid(JNIEnv* env, jobject activity);
#endif
void showDicomUploadError(JNIEnv* env, jobject activity);

}  // namespace livernav::xr
