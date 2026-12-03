include(FetchContent)

set(DICOMNAV_APRILTAG_ARCHIVE "" CACHE FILEPATH "Offline path to the official AprilTag v3.4.5 tar.gz")
set(archive "https://codeload.github.com/AprilRobotics/apriltag/tar.gz/refs/tags/v3.4.5")
if(DICOMNAV_APRILTAG_ARCHIVE)
    get_filename_component(archive "${DICOMNAV_APRILTAG_ARCHIVE}" ABSOLUTE)
    if(NOT EXISTS "${archive}")
        message(FATAL_ERROR "DICOMNAV_APRILTAG_ARCHIVE must point to the official AprilTag v3.4.5 tar.gz")
    endif()
endif()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(apriltag
    URL "${archive}"
    URL_HASH SHA256=3749f48220db78c29c375a373861f4e1f4138e5dbae3c298584e96cfcc556515
    TIMEOUT 20
    INACTIVITY_TIMEOUT 10
    # Populate sources without building upstream's other tag families and pose library.
    SOURCE_SUBDIR no-cmakelists
)
FetchContent_MakeAvailable(apriltag)

find_package(Threads REQUIRED)
file(GLOB apriltag_common "${apriltag_SOURCE_DIR}/common/*.c")
add_library(dicomnav_apriltag STATIC
    "${apriltag_SOURCE_DIR}/apriltag.c"
    "${apriltag_SOURCE_DIR}/apriltag_quad_thresh.c"
    "${apriltag_SOURCE_DIR}/tag36h11.c"
    ${apriltag_common}
)
set_target_properties(dicomnav_apriltag PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON)
target_include_directories(dicomnav_apriltag SYSTEM PUBLIC "${apriltag_SOURCE_DIR}")
target_compile_options(dicomnav_apriltag PRIVATE "$<$<CONFIG:Debug>:-O2>")
target_link_libraries(dicomnav_apriltag PUBLIC Threads::Threads m)

add_library(dicomnav_camera_markers SHARED camera_markers_jni.cpp)
set_target_properties(dicomnav_camera_markers PROPERTIES CXX_EXTENSIONS OFF CXX_VISIBILITY_PRESET hidden)
target_compile_features(dicomnav_camera_markers PRIVATE cxx_std_20)
target_link_libraries(dicomnav_camera_markers PRIVATE dicomnav_apriltag)
