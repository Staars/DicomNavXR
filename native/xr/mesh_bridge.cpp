#include "mesh_bridge.hpp"

#include "dicom_bridge.hpp"
#include "vulkan_renderer.hpp"

#include <android/log.h>

#include <filesystem>
#include <memory>
#include <stdexcept>

namespace dicomnav::xr {
namespace {

bool clearException(JNIEnv* env) {
    if (!env->ExceptionCheck()) {
        return false;
    }
    // Exceptions can contain private paths. Display only the generic mesh status.
    env->ExceptionClear();
    return true;
}

class LocalFrame {
public:
    explicit LocalFrame(JNIEnv* env) : env_(env), valid_(env->PushLocalFrame(24) == JNI_OK) {}
    ~LocalFrame() {
        if (valid_) {
            env_->PopLocalFrame(nullptr);
        }
    }
    explicit operator bool() const { return valid_; }

private:
    JNIEnv* env_;
    bool valid_;
};

}  // namespace

void loadSyntheticBenchmarkMesh(const char* filesDirectory, VulkanRenderer& renderer) {
    if (!filesDirectory || !*filesDirectory) {
        throw std::runtime_error("Mesh benchmark invalid: private files directory unavailable.");
    }
    const auto fixture = std::filesystem::path(filesDirectory) / "mesh-benchmark.ply";
    std::error_code fileError;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(fixture, fileError))) {
        throw std::runtime_error("Mesh benchmark invalid: stage a synthetic mesh as files/mesh-benchmark.ply.");
    }
    const auto mesh = [&] {
        try {
            return readMeshPly(fixture);
        } catch (const std::exception&) {
            throw std::runtime_error("Mesh benchmark invalid: synthetic PLY could not be read.");
        }
    }();
    try {
        renderer.setMesh(mesh, [] {});
        renderer.setMeshViewStatus(MeshViewStatus::Active);
    } catch (const std::exception&) {
        throw std::runtime_error("Mesh benchmark invalid: synthetic PLY could not be uploaded.");
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "Synthetic mesh benchmark ready: fixture=mesh-benchmark.ply");
}

void loadStandaloneMesh(JNIEnv* env, jobject activity, VulkanRenderer& renderer) {
    const LocalFrame frame(env);
    if (clearException(env) || !frame) {
        renderer.setMeshViewStatus(MeshViewStatus::StorageFailed);
        return;
    }
    const auto activityClass = env->GetObjectClass(activity);
    if (clearException(env) || !activityClass) {
        renderer.setMeshViewStatus(MeshViewStatus::StorageFailed);
        return;
    }
    const auto select = env->GetMethodID(activityClass, "selectMeshPackage", "(I)[Ljava/lang/String;");
    if (clearException(env) || !select) {
        renderer.setMeshViewStatus(MeshViewStatus::StorageFailed);
        return;
    }
    const auto finish = env->GetMethodID(activityClass, "finishMeshPackage",
                                        "(Ljava/lang/String;ILjava/lang/String;)V");
    if (clearException(env) || !finish) {
        renderer.setMeshViewStatus(MeshViewStatus::StorageFailed);
        return;
    }

    auto status = MeshViewStatus::Empty;
    for (const auto origin : {CtPackageOrigin::Incoming, CtPackageOrigin::Current, CtPackageOrigin::Previous}) {
        if (origin != CtPackageOrigin::Incoming && renderer.hasMesh()) {
            break;
        }
        const auto originValue = static_cast<jint>(origin);
        const auto selection = reinterpret_cast<jobjectArray>(env->CallObjectMethod(activity, select, originValue));
        if (clearException(env)) {
            status = MeshViewStatus::StorageFailed;
            break;
        }
        if (!selection) {
            continue;
        }
        const auto id = reinterpret_cast<jstring>(env->GetObjectArrayElement(selection, 0));
        if (clearException(env) || !id) {
            status = MeshViewStatus::StorageFailed;
            break;
        }
        const auto path = reinterpret_cast<jstring>(env->GetObjectArrayElement(selection, 1));
        if (clearException(env) || !path) {
            status = MeshViewStatus::StorageFailed;
            break;
        }
        const auto releaseUtf = [env, path](const char* text) { env->ReleaseStringUTFChars(path, text); };
        const std::unique_ptr<const char, decltype(releaseUtf)> file(env->GetStringUTFChars(path, nullptr), releaseUtf);
        if (clearException(env) || !file) {
            status = MeshViewStatus::StorageFailed;
            break;
        }
        std::optional<MeshInspectionGeometry> mesh;
        const char* rejection = "invalid";
        auto candidateStatus = MeshViewStatus::Invalid;
        try {
            mesh = readMeshPly(file.get());
        } catch (const std::bad_alloc&) {
            rejection = "upload_failed";
            candidateStatus = MeshViewStatus::UploadFailed;
        } catch (const std::exception&) {
            // The previous mesh can still be opened when the incoming PLY is invalid.
        }
        if (mesh) {
            bool commitFailed = false;
            try {
                renderer.setMesh(*mesh, [&] {
                    env->CallVoidMethod(activity, finish, id, originValue, static_cast<jstring>(nullptr));
                    if (clearException(env)) {
                        commitFailed = true;
                        throw std::runtime_error("Mesh activation could not be saved.");
                    }
                });
                renderer.setMeshViewStatus(status == MeshViewStatus::Empty ? MeshViewStatus::Active : status);
                return;
            } catch (const std::exception&) {
                rejection = commitFailed ? "storage_failed" : "upload_failed";
                candidateStatus = commitFailed ? MeshViewStatus::StorageFailed : MeshViewStatus::UploadFailed;
            }
        }
        if (origin == CtPackageOrigin::Incoming) {
            const auto reason = env->NewStringUTF(rejection);
            if (clearException(env) || !reason) {
                status = MeshViewStatus::StorageFailed;
                break;
            }
            env->CallVoidMethod(activity, finish, id, originValue, reason);
            if (clearException(env)) {
                candidateStatus = MeshViewStatus::StorageFailed;
            }
        }
        if (status == MeshViewStatus::Empty) {
            status = candidateStatus;
        }
    }
    renderer.setMeshViewStatus(status == MeshViewStatus::Empty && renderer.hasMesh() ? MeshViewStatus::Active : status);
}

}  // namespace dicomnav::xr
