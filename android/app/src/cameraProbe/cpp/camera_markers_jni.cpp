#include <jni.h>

#include <apriltag.h>
#include <tag36h11.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>

namespace {

constexpr int kMinDimension = 32;
constexpr int kMaxWidth = 1280;
constexpr int kMaxHeight = 960;
constexpr int kMaxReportedTags = 16;
constexpr int kValuesPerTag = 9;  // ID followed by four pairs of image pixel coordinates.

}  // namespace

extern "C" JNIEXPORT jdoubleArray JNICALL
Java_org_livernavxr_research_CameraMarkerDetector_detect(
    JNIEnv* env, jclass, jobject packed_luma, jint width, jint height) {
    if (packed_luma == nullptr || width < kMinDimension || width > kMaxWidth ||
        height < kMinDimension || height > kMaxHeight) {
        return nullptr;
    }
    auto* pixels = static_cast<std::uint8_t*>(env->GetDirectBufferAddress(packed_luma));
    if (pixels == nullptr || env->GetDirectBufferCapacity(packed_luma) < width * height) {
        return nullptr;
    }

    const std::unique_ptr<apriltag_family_t, decltype(&tag36h11_destroy)> family(
        tag36h11_create(), tag36h11_destroy);
    const std::unique_ptr<apriltag_detector_t, decltype(&apriltag_detector_destroy)> detector(
        apriltag_detector_create(), apriltag_detector_destroy);
    if (!family || !detector) {
        return nullptr;
    }
    apriltag_detector_add_family_bits(detector.get(), family.get(), 0);
    if (family->impl == nullptr) {
        return nullptr;
    }
    detector->nthreads = 1;
    detector->quad_decimate = 2.0F;
    detector->debug = false;
    image_u8_t image{.width = width, .height = height, .stride = width, .buf = pixels};

    const std::unique_ptr<zarray_t, decltype(&apriltag_detections_destroy)> detections(
        apriltag_detector_detect(detector.get(), &image), apriltag_detections_destroy);
    if (!detections) {
        return nullptr;
    }
    // Element zero contains the total number of detections with finite corners.
    std::array<jdouble, 1 + kValuesPerTag * kMaxReportedTags> values{};
    jsize length = 1;
    for (int index = 0; index < zarray_size(detections.get()); ++index) {
        apriltag_detection_t* detection;
        zarray_get(detections.get(), index, &detection);
        bool finite = true;
        for (const auto& corner : detection->p) {
            finite &= std::isfinite(corner[0]) && std::isfinite(corner[1]);
        }
        if (!finite) {
            continue;
        }
        ++values[0];
        if (length == values.size()) {
            continue;
        }
        values[length++] = detection->id;
        for (const auto& corner : detection->p) {
            values[length++] = corner[0];
            values[length++] = corner[1];
        }
    }
    jdoubleArray result = env->NewDoubleArray(length);
    if (result != nullptr) {
        env->SetDoubleArrayRegion(result, 0, length, values.data());
    }
    return result;
}
