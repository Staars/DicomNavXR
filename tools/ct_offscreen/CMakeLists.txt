cmake_minimum_required(VERSION 3.22.1)
project(LiverNavXROffscreenCt LANGUAGES C CXX)

if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "ct_offscreen requires the Android NDK and arm64-v8a")
endif()

set(LIVERNAV_OPENXR_HEADERS "" CACHE PATH "Include directory of the app's pinned OpenXR headers")
if(NOT EXISTS "${LIVERNAV_OPENXR_HEADERS}/openxr/openxr.h")
    message(FATAL_ERROR "Set LIVERNAV_OPENXR_HEADERS to the include directory of the app's OpenXR 1.1.54 AAR")
endif()

set(repo "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(xr_sources "${repo}/native/xr")
add_subdirectory("${repo}/native/core" "${CMAKE_CURRENT_BINARY_DIR}/livernav-core")
if(NOT LIVERNAV_ENABLE_DICOM)
    message(FATAL_ERROR "ct_offscreen requires LIVERNAV_ENABLE_DICOM=ON")
endif()

add_executable(ct_offscreen ct_offscreen.cpp
    "${xr_sources}/hybrid_envelope.cpp"
    "${xr_sources}/vulkan_renderer.cpp"
    "${xr_sources}/vulkan_volume.cpp"
)
target_compile_features(ct_offscreen PRIVATE cxx_std_20)
set_target_properties(ct_offscreen PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(ct_offscreen PRIVATE "${xr_sources}" "${LIVERNAV_OPENXR_HEADERS}")
target_link_libraries(ct_offscreen PRIVATE livernav_dicom android log vulkan)

find_program(glslc glslc HINTS "${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}"
    NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
foreach(shader phantom.vert phantom.frag envelope.vert envelope.frag stereo.vert stereo.frag)
    set(source "${repo}/shaders/${shader}")
    set(spirv "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader}.spv")
    add_custom_command(OUTPUT "${spirv}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        COMMAND "${glslc}" -c "${source}" -o "${spirv}"
        DEPENDS "${source}" "${glslc}"
        VERBATIM
    )
    list(APPEND shaders "${spirv}")
endforeach()
add_custom_target(ct_offscreen_shaders DEPENDS ${shaders})
add_dependencies(ct_offscreen ct_offscreen_shaders)
