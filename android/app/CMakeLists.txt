cmake_minimum_required(VERSION 3.22.1)
project(DicomNavXRAndroid LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "DicomNavXRAndroid requires the Android NDK and arm64-v8a")
endif()

find_package(OpenXR CONFIG REQUIRED)

set(xr_sources "${CMAKE_CURRENT_SOURCE_DIR}/../../native/xr")
set(android_native_app_glue "${ANDROID_NDK}/sources/android/native_app_glue")
option(DICOMNAV_ENABLE_CT_TRIAL "Enable the CT trial viewer launch options" OFF)
add_subdirectory("${xr_sources}/../core" "${CMAKE_CURRENT_BINARY_DIR}/dicomnav-core")

add_library(dicomnavxr SHARED
    "${xr_sources}/dicom_bridge.cpp"
    "${xr_sources}/hybrid_envelope.cpp"
    "${xr_sources}/main.cpp"
    "${xr_sources}/mesh_bridge.cpp"
    "${xr_sources}/vulkan_openxr.cpp"
    "${xr_sources}/vulkan_renderer.cpp"
    "${xr_sources}/vulkan_volume.cpp"
    "${android_native_app_glue}/android_native_app_glue.c"
)
# Keep staging and MIP brick generation practical for large DICOM volumes in Debug APKs.
set_source_files_properties("${xr_sources}/vulkan_volume.cpp" PROPERTIES
    COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
target_compile_features(dicomnavxr PRIVATE cxx_std_20)
set_target_properties(dicomnavxr PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(dicomnavxr PRIVATE "${android_native_app_glue}" "${xr_sources}/../core")
target_compile_definitions(dicomnavxr PRIVATE XR_USE_PLATFORM_ANDROID XR_USE_GRAPHICS_API_VULKAN
    DICOMNAV_DICOM_ENABLED=$<BOOL:${DICOMNAV_ENABLE_DICOM}>
    DICOMNAV_CT_TRIAL_ENABLED=$<BOOL:${DICOMNAV_ENABLE_CT_TRIAL}>)
target_link_libraries(dicomnavxr PRIVATE dicomnav_dicom dicomnav_ct_package dicomnav_mesh
    OpenXR::openxr_loader android log vulkan)

option(DICOMNAV_ENABLE_CAMERA_MARKERS "Build the debug camera probe's 2D detector" OFF)
if(DICOMNAV_ENABLE_CAMERA_MARKERS)
    add_subdirectory(src/cameraProbe/cpp)
endif()
