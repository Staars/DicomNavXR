cmake_minimum_required(VERSION 3.22.1)
project(LiverNavXRAndroid LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "LiverNavXRAndroid requires the Android NDK and arm64-v8a")
endif()

find_package(OpenXR CONFIG REQUIRED)

set(xr_sources "${CMAKE_CURRENT_SOURCE_DIR}/../../native/xr")
set(android_native_app_glue "${ANDROID_NDK}/sources/android/native_app_glue")
option(LIVERNAV_ENABLE_CT_TRIAL "Enable the CT trial viewer launch options" OFF)
add_subdirectory("${xr_sources}/../core" "${CMAKE_CURRENT_BINARY_DIR}/livernav-core")

add_library(livernavxr SHARED
    "${xr_sources}/dicom_bridge.cpp"
    "${xr_sources}/hybrid_envelope.cpp"
    "${xr_sources}/main.cpp"
    "${xr_sources}/vulkan_openxr.cpp"
    "${xr_sources}/vulkan_renderer.cpp"
    "${xr_sources}/vulkan_volume.cpp"
    "${android_native_app_glue}/android_native_app_glue.c"
)
# Keep staging and MIP brick generation practical for large DICOM volumes in Debug APKs.
set_source_files_properties("${xr_sources}/vulkan_volume.cpp" PROPERTIES
    COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
target_compile_features(livernavxr PRIVATE cxx_std_20)
set_target_properties(livernavxr PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(livernavxr PRIVATE "${android_native_app_glue}" "${xr_sources}/../core")
target_compile_definitions(livernavxr PRIVATE XR_USE_PLATFORM_ANDROID XR_USE_GRAPHICS_API_VULKAN
    LIVERNAV_DICOM_ENABLED=$<BOOL:${LIVERNAV_ENABLE_DICOM}>
    LIVERNAV_CT_TRIAL_ENABLED=$<BOOL:${LIVERNAV_ENABLE_CT_TRIAL}>)
target_link_libraries(livernavxr PRIVATE livernav_dicom livernav_ct_package OpenXR::openxr_loader android log vulkan)

option(LIVERNAV_ENABLE_CAMERA_MARKERS "Build the debug camera probe's 2D detector" OFF)
if(LIVERNAV_ENABLE_CAMERA_MARKERS)
    add_subdirectory(src/cameraProbe/cpp)
endif()
