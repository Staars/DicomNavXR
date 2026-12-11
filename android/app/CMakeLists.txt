cmake_minimum_required(VERSION 3.22.1)
project(DicomNavXRAndroid LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "DicomNavXRAndroid requires the Android NDK and arm64-v8a")
endif()

find_package(OpenXR CONFIG REQUIRED)

set(xr_sources "${CMAKE_CURRENT_SOURCE_DIR}/../../native/xr")
set(android_native_app_glue "${ANDROID_NDK}/sources/android/native_app_glue")
option(DICOMNAV_ENABLE_CT_TRIAL "Enable the CT trial viewer launch options" OFF)
option(DICOMNAV_ENABLE_CAMERA_MARKERS "Build the debug camera probe's 2D detector" OFF)
option(DICOMNAV_ENABLE_MESH_LOD "Build the debug triangle mesh LOD experiment" OFF)
add_subdirectory("${xr_sources}/../core" "${CMAKE_CURRENT_BINARY_DIR}/dicomnav-core")

add_library(dicomnavxr SHARED
    "${xr_sources}/dicom_bridge.cpp"
    "${xr_sources}/hybrid_envelope.cpp"
    "${xr_sources}/main.cpp"
    "${xr_sources}/mesh_bridge.cpp"
    "${xr_sources}/room_tables.cpp"
    "${xr_sources}/vulkan_openxr.cpp"
    "${xr_sources}/vulkan_renderer.cpp"
    "${xr_sources}/vulkan_volume.cpp"
    "${android_native_app_glue}/android_native_app_glue.c"
)
# MLX_DCM uses run-as for transfers, so keep the APK debuggable with optimized native rendering.
target_compile_options(dicomnavxr PRIVATE "$<$<CONFIG:Debug>:-O2>")
target_compile_features(dicomnavxr PRIVATE cxx_std_20)
set_target_properties(dicomnavxr PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(dicomnavxr PRIVATE "${android_native_app_glue}" "${xr_sources}/../core")
target_compile_definitions(dicomnavxr PRIVATE XR_USE_PLATFORM_ANDROID XR_USE_GRAPHICS_API_VULKAN
    DICOMNAV_DICOM_ENABLED=$<BOOL:${DICOMNAV_ENABLE_DICOM}>
    DICOMNAV_CAMERA_PROBE_ENABLED=$<BOOL:${DICOMNAV_ENABLE_CAMERA_MARKERS}>
    DICOMNAV_CT_TRIAL_ENABLED=$<BOOL:${DICOMNAV_ENABLE_CT_TRIAL}>
    DICOMNAV_MESH_LOD_ENABLED=$<BOOL:${DICOMNAV_ENABLE_MESH_LOD}>)
target_link_libraries(dicomnavxr PRIVATE dicomnav_dicom dicomnav_ct_package dicomnav_mesh
    OpenXR::openxr_loader android log vulkan)

if(DICOMNAV_ENABLE_MESH_LOD)
    include("${xr_sources}/../../cmake/meshoptimizer.cmake")
    target_compile_options(meshoptimizer PRIVATE "$<$<CONFIG:Debug>:-O2>")
    target_sources(dicomnavxr PRIVATE "${xr_sources}/mesh_lod.cpp")
    target_link_libraries(dicomnavxr PRIVATE meshoptimizer)
endif()

if(DICOMNAV_ENABLE_CAMERA_MARKERS)
    add_subdirectory(src/cameraProbe/cpp)
endif()
