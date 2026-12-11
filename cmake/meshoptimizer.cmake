include(FetchContent)

set(DICOMNAV_MESHOPTIMIZER_ARCHIVE "" CACHE FILEPATH "Offline path to the pinned meshoptimizer v1.3 archive")
set(meshoptimizer_archive "https://codeload.github.com/zeux/meshoptimizer/tar.gz/9e1f07b159d3cb777f1c67ed31fc11fd117986f4")
if(DICOMNAV_MESHOPTIMIZER_ARCHIVE)
    get_filename_component(meshoptimizer_archive "${DICOMNAV_MESHOPTIMIZER_ARCHIVE}" ABSOLUTE)
    if(NOT EXISTS "${meshoptimizer_archive}")
        message(FATAL_ERROR "DICOMNAV_MESHOPTIMIZER_ARCHIVE must point to the pinned v1.3 source archive")
    endif()
endif()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(meshoptimizer
    URL "${meshoptimizer_archive}"
    URL_HASH SHA256=e753b45fbc410031bd69cb278180ae31fa0d5430d0c3e662e3a3b100467ce0b3
    TIMEOUT 20
    INACTIVITY_TIMEOUT 10
)
set(MESHOPT_BUILD_SHARED_LIBS OFF)
set(MESHOPT_BUILD_DEMO OFF)
set(MESHOPT_BUILD_GLTFPACK OFF)
set(MESHOPT_INSTALL OFF)
FetchContent_MakeAvailable(meshoptimizer)
set_target_properties(meshoptimizer PROPERTIES POSITION_INDEPENDENT_CODE ON)
