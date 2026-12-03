option(DICOMNAV_ENABLE_DICOM "Build the DCMTK series importer" ${ANDROID})
set(DICOMNAV_DCMTK_ARCHIVE "" CACHE FILEPATH "Offline path to the official dcmtk-3.7.0.tar.gz")

add_library(dicomnav_core INTERFACE)
target_include_directories(dicomnav_core INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(dicomnav_core INTERFACE cxx_std_20)

add_library(dicomnav_ct_package STATIC ct_package.cpp)
set_target_properties(dicomnav_ct_package PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
target_include_directories(dicomnav_ct_package PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../xr")
target_link_libraries(dicomnav_ct_package PUBLIC dicomnav_core)

add_library(dicomnav_mesh STATIC mesh_ply.cpp)
set_target_properties(dicomnav_mesh PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
target_link_libraries(dicomnav_mesh PUBLIC dicomnav_core)

add_library(dicomnav_dicom STATIC dicom_series.cpp dicom_validation.cpp dicom_reduction.cpp)
if(ANDROID)
    # Keep reduction and package checksum times practical in Debug APKs.
    set_source_files_properties(dicom_reduction.cpp ct_package.cpp mesh_ply.cpp
        PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()
set_target_properties(dicomnav_dicom PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
target_link_libraries(dicomnav_dicom PUBLIC dicomnav_core)
target_compile_definitions(dicomnav_dicom PRIVATE DICOMNAV_ENABLE_DICOM=$<BOOL:${DICOMNAV_ENABLE_DICOM}>)

if(DICOMNAV_ENABLE_DICOM)
    include(FetchContent)

    set(archive "https://support.dcmtk.org/redmine/attachments/download/222/dcmtk-3.7.0.tar.gz")
    if(DICOMNAV_DCMTK_ARCHIVE)
        get_filename_component(archive "${DICOMNAV_DCMTK_ARCHIVE}" ABSOLUTE)
        if(NOT EXISTS "${archive}")
            message(FATAL_ERROR "DICOMNAV_DCMTK_ARCHIVE must point to the official dcmtk-3.7.0.tar.gz")
        endif()
    endif()
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(dcmtk
        URL "${archive}"
        URL_HASH SHA256=4158ecde05904b075204db1ce07b0f82922dd62ab79586a5ad50cea22e92be08
        TIMEOUT 20
        INACTIVITY_TIMEOUT 10
        PATCH_COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/dcmtk_no_emulator.cmake"
    )

    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(DCMTK_MODULES "oficonv;ofstd;oflog;dcmdata" CACHE STRING "DCMTK modules for DicomNavXR" FORCE)
    set(BUILD_APPS OFF CACHE BOOL "Disable DCMTK command-line utilities and tests" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "Link DCMTK statically" FORCE)
    set(BUILD_SINGLE_SHARED_LIBRARY OFF CACHE BOOL "Disable combined DCMTK library" FORCE)
    set(DCMTK_DEFAULT_DICT builtin CACHE STRING "Embed the DICOM dictionary" FORCE)
    set(DCMTK_USE_DCMDICTPATH OFF CACHE BOOL "Disable external dictionaries" FORCE)
    set(DCMTK_ENABLE_CHARSET_CONVERSION "<disabled>" CACHE STRING "Disable character set conversion" FORCE)
    foreach(dependency TIFF PNG XML ZLIB OPENSSL SNDFILE ICONV STDLIBC_ICONV WRAP OPENJPEG DOXYGEN)
        set(DCMTK_WITH_${dependency} OFF CACHE BOOL "Disable unused DCMTK dependency" FORCE)
    endforeach()
    if(ANDROID)
        set(DCMTK_NO_TRY_RUN ON CACHE BOOL "Check Android compiler features without an emulator" FORCE)
        # Usually supplied by DCMTK's emulator setup. The importer reads staged files directly.
        set(ANDROID_TEMPORARY_FILES_LOCATION "/data/local/cache" CACHE STRING "DCMTK Android default temporary path")
    endif()
    FetchContent_MakeAvailable(dcmtk)
    target_link_libraries(dicomnav_dicom PRIVATE dcmdata config)
    configure_file("${dcmtk_SOURCE_DIR}/COPYRIGHT" "${CMAKE_BINARY_DIR}/DCMTK-COPYRIGHT.txt" COPYONLY)
endif()
