#pragma once

#include <jni.h>

namespace dicomnav::xr {

class VulkanRenderer;

void loadStandaloneMesh(JNIEnv* env, jobject activity, VulkanRenderer& renderer);
void loadSyntheticBenchmarkMesh(const char* filesDirectory, VulkanRenderer& renderer);

}  // namespace dicomnav::xr
