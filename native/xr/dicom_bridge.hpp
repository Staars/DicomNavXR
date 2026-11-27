#pragma once

#include "dicom_series.hpp"

#include <jni.h>

#include <optional>

namespace livernav::xr {

class DicomInbox {
public:
    explicit DicomInbox(jobject activity);
    ~DicomInbox();
    DicomInbox(const DicomInbox&) = delete;
    DicomInbox& operator=(const DicomInbox&) = delete;

    std::optional<liver::DicomVolume> take();
    static jstring import(JNIEnv* env, jobject activity, jobjectArray paths);

private:
    jobject activity_;
    uint64_t generation_ = 0;
    std::optional<liver::DicomVolume> pending_;
};

bool openDicomPicker(JNIEnv* env, jobject activity);
void showDicomUploadError(JNIEnv* env, jobject activity);

}  // namespace livernav::xr
