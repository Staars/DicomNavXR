#pragma once

#ifndef XR_USE_PLATFORM_ANDROID
#define XR_USE_PLATFORM_ANDROID
#endif
#ifndef XR_USE_GRAPHICS_API_VULKAN
#define XR_USE_GRAPHICS_API_VULKAN
#endif

#include <jni.h>
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <stdexcept>
#include <string>

namespace livernav::xr {

inline constexpr char logTag[] = "LiverNavXR";

inline std::string xrError(XrInstance instance, XrResult result) {
    char name[XR_MAX_RESULT_STRING_SIZE]{};
    if (instance != XR_NULL_HANDLE && XR_SUCCEEDED(xrResultToString(instance, result, name))) {
        return name;
    }
    return "XrResult " + std::to_string(result);
}

inline void checkXr(XrInstance instance, XrResult result, const char* operation) {
    if (XR_FAILED(result)) {
        throw std::runtime_error(std::string(operation) + " returned " + xrError(instance, result));
    }
}

template <typename Function>
Function xrFunction(XrInstance instance, const char* name) {
    PFN_xrVoidFunction function = nullptr;
    checkXr(instance, xrGetInstanceProcAddr(instance, name, &function), name);
    if (function == nullptr) {
        throw std::runtime_error(std::string(name) + " unavailable");
    }
    return reinterpret_cast<Function>(function);
}

inline void checkVk(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + " returned VkResult " +
                                 std::to_string(result));
    }
}

}  // namespace livernav::xr
