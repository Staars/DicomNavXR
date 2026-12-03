#include "vulkan_renderer.hpp"

#include <android/log.h>

#include <algorithm>

namespace dicomnav::xr {

void VulkanRenderer::createDevice(XrInstance instance, XrSystemId system) {
    const auto getRequirements = xrFunction<PFN_xrGetVulkanGraphicsRequirements2KHR>(
        instance, "xrGetVulkanGraphicsRequirements2KHR");
    const auto createInstance = xrFunction<PFN_xrCreateVulkanInstanceKHR>(
        instance, "xrCreateVulkanInstanceKHR");
    const auto getDevice = xrFunction<PFN_xrGetVulkanGraphicsDevice2KHR>(
        instance, "xrGetVulkanGraphicsDevice2KHR");
    const auto createDevice = xrFunction<PFN_xrCreateVulkanDeviceKHR>(
        instance, "xrCreateVulkanDeviceKHR");

    XrGraphicsRequirementsVulkan2KHR requirements{.type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    checkXr(instance, getRequirements(instance, system, &requirements),
            "xrGetVulkanGraphicsRequirements2KHR");
    constexpr XrVersion baseline = XR_MAKE_VERSION(1, 0, 0);
    const XrVersion requested = std::max(baseline, requirements.minApiVersionSupported);
    if (requested > requirements.maxApiVersionSupported) {
        throw std::runtime_error("OpenXR runtime does not expose a supported Vulkan API version");
    }
    const uint32_t apiVersion = VK_MAKE_API_VERSION(0, XR_VERSION_MAJOR(requested),
                                                    XR_VERSION_MINOR(requested), 0);
    uint32_t availableVersion = VK_API_VERSION_1_0;
    const auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
        vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
    if (enumerateVersion) {
        checkVk(enumerateVersion(&availableVersion), "vkEnumerateInstanceVersion");
    }
    if (apiVersion > availableVersion) {
        throw std::runtime_error("Vulkan loader API version is below the OpenXR runtime requirement");
    }

    VkApplicationInfo appInfo{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO};
    appInfo.pApplicationName = "DicomNavXR";
    appInfo.applicationVersion = 1;
    appInfo.apiVersion = apiVersion;
    VkInstanceCreateInfo vkInstanceInfo{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    vkInstanceInfo.pApplicationInfo = &appInfo;
    XrVulkanInstanceCreateInfoKHR xrInstanceInfo{.type = XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    xrInstanceInfo.systemId = system;
    xrInstanceInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrInstanceInfo.vulkanCreateInfo = &vkInstanceInfo;
    VkResult vulkanResult = VK_SUCCESS;
    checkXr(instance, createInstance(instance, &xrInstanceInfo, &instance_, &vulkanResult),
            "xrCreateVulkanInstanceKHR");
    checkVk(vulkanResult, "Vulkan instance creation via xrCreateVulkanInstanceKHR");

    XrVulkanGraphicsDeviceGetInfoKHR getDeviceInfo{.type = XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    getDeviceInfo.systemId = system;
    getDeviceInfo.vulkanInstance = instance_;
    checkXr(instance, getDevice(instance, &getDeviceInfo, &physicalDevice_),
            "xrGetVulkanGraphicsDevice2KHR");
    VkPhysicalDeviceProperties deviceProperties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &deviceProperties);
    if (deviceProperties.apiVersion < apiVersion) {
        throw std::runtime_error("OpenXR-selected Vulkan device API version is below the runtime requirement");
    }
    __android_log_print(ANDROID_LOG_INFO, logTag, "Vulkan %u.%u on %s",
                        VK_API_VERSION_MAJOR(apiVersion), VK_API_VERSION_MINOR(apiVersion),
                        deviceProperties.deviceName);

    selectGraphicsQueue(deviceProperties);

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = queueFamily_;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    VkDeviceCreateInfo vkDeviceInfo{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    vkDeviceInfo.queueCreateInfoCount = 1;
    vkDeviceInfo.pQueueCreateInfos = &queueInfo;
    XrVulkanDeviceCreateInfoKHR xrDeviceInfo{.type = XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    xrDeviceInfo.systemId = system;
    xrDeviceInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrDeviceInfo.vulkanPhysicalDevice = physicalDevice_;
    xrDeviceInfo.vulkanCreateInfo = &vkDeviceInfo;
    checkXr(instance, createDevice(instance, &xrDeviceInfo, &device_, &vulkanResult),
            "xrCreateVulkanDeviceKHR");
    checkVk(vulkanResult, "Vulkan device creation via xrCreateVulkanDeviceKHR");
    createCommandResources();
}

}  // namespace dicomnav::xr
