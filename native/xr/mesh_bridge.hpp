#pragma once

#include <jni.h>

namespace dicomnav::xr {

class VulkanRenderer;

void loadStandaloneMesh(JNIEnv* env, jobject activity, VulkanRenderer& renderer);

}  // namespace dicomnav::xr
