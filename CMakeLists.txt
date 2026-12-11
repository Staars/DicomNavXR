cmake_minimum_required(VERSION 3.20)
project(DicomNavXR LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()
add_subdirectory(native/core)
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE dicomnav_core)
add_test(NAME core_tests COMMAND core_tests)
add_executable(phantom_tests tests/phantom_tests.cpp)
target_link_libraries(phantom_tests PRIVATE dicomnav_core)
target_include_directories(phantom_tests PRIVATE native/xr)
add_test(NAME phantom_tests COMMAND phantom_tests)
add_executable(dicom_validation_tests tests/dicom_validation_tests.cpp)
target_link_libraries(dicom_validation_tests PRIVATE dicomnav_dicom)
add_test(NAME dicom_validation_tests COMMAND dicom_validation_tests)
add_executable(viewer_table_tests tests/viewer_table_tests.cpp)
target_link_libraries(viewer_table_tests PRIVATE dicomnav_dicom)
target_include_directories(viewer_table_tests PRIVATE native/xr)
add_test(NAME viewer_table_tests COMMAND viewer_table_tests)
add_executable(viewer_direction_tests tests/viewer_direction_tests.cpp)
target_link_libraries(viewer_direction_tests PRIVATE dicomnav_dicom)
target_include_directories(viewer_direction_tests PRIVATE native/xr)
add_test(NAME viewer_direction_tests COMMAND viewer_direction_tests)
add_executable(viewer_voi_tests tests/viewer_voi_tests.cpp native/xr/hybrid_envelope.cpp)
target_link_libraries(viewer_voi_tests PRIVATE dicomnav_dicom)
target_include_directories(viewer_voi_tests PRIVATE native/xr)
add_test(NAME viewer_voi_tests COMMAND viewer_voi_tests)
add_executable(viewer_hand_tests tests/viewer_hand_tests.cpp)
target_link_libraries(viewer_hand_tests PRIVATE dicomnav_dicom)
target_include_directories(viewer_hand_tests PRIVATE native/xr)
add_test(NAME viewer_hand_tests COMMAND viewer_hand_tests)
add_executable(ct_package_codec_tests tests/ct_package_codec_tests.cpp)
target_link_libraries(ct_package_codec_tests PRIVATE dicomnav_ct_package)
add_test(NAME ct_package_codec_tests COMMAND ct_package_codec_tests "${CMAKE_CURRENT_BINARY_DIR}/codec-test.lvrct")
add_executable(mesh_ply_tests tests/mesh_ply_tests.cpp)
target_link_libraries(mesh_ply_tests PRIVATE dicomnav_mesh)
add_test(NAME mesh_ply_tests COMMAND mesh_ply_tests "${CMAKE_CURRENT_BINARY_DIR}/synthetic-mesh.ply")

option(DICOMNAV_ENABLE_MESH_BENCHMARK "Build the synthetic meshoptimizer host benchmark" OFF)
option(DICOMNAV_ENABLE_MESH_SPEED "Build the meshoptimizer PLY export helper" OFF)
if(DICOMNAV_ENABLE_MESH_BENCHMARK OR DICOMNAV_ENABLE_MESH_SPEED)
    include(cmake/meshoptimizer.cmake)
endif()
if(DICOMNAV_ENABLE_MESH_BENCHMARK)
    add_subdirectory(tools/mesh_benchmark)
endif()
if(DICOMNAV_ENABLE_MESH_SPEED)
    add_executable(mesh_speed tools/mesh_speed.cpp)
    set_target_properties(mesh_speed PROPERTIES CXX_EXTENSIONS OFF)
    target_link_libraries(mesh_speed PRIVATE dicomnav_mesh meshoptimizer)
    configure_file("${meshoptimizer_SOURCE_DIR}/LICENSE.md" "meshoptimizer-LICENSE.txt" COPYONLY)
endif()

if(DICOMNAV_ENABLE_DICOM)
    if(APPLE AND NOT ANDROID)
        add_library(ct_roi_support STATIC tools/ct_roi_support.cpp tools/ct_skin_envelope.cpp
            native/xr/hybrid_envelope.cpp)
        set_target_properties(ct_roi_support PROPERTIES CXX_EXTENSIONS OFF)
        target_include_directories(ct_roi_support PUBLIC native/xr)
        target_link_libraries(ct_roi_support PUBLIC dicomnav_dicom PRIVATE dcmdata config)
        add_executable(ct_roi tools/ct_roi.cpp)
        set_target_properties(ct_roi PROPERTIES CXX_EXTENSIONS OFF)
        target_link_libraries(ct_roi PRIVATE ct_roi_support)
        add_executable(ct_hybrid tools/ct_hybrid.cpp)
        set_target_properties(ct_hybrid PROPERTIES CXX_EXTENSIONS OFF)
        target_link_libraries(ct_hybrid PRIVATE ct_roi_support)
        add_executable(ct_package tools/ct_package.cpp)
        set_target_properties(ct_package PROPERTIES CXX_EXTENSIONS OFF)
        target_link_libraries(ct_package PRIVATE ct_roi_support dicomnav_ct_package)

        enable_language(OBJCXX)
        add_executable(ct_roi_ui MACOSX_BUNDLE tools/ct_roi_ui.mm)
        set_target_properties(ct_roi_ui PROPERTIES
            OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON OBJCXX_EXTENSIONS OFF
            MACOSX_BUNDLE_GUI_IDENTIFIER org.dicomnavxr.roi
            MACOSX_BUNDLE_BUNDLE_NAME "DicomNavXR ROI Selector")
        target_compile_options(ct_roi_ui PRIVATE -fobjc-arc)
        target_link_libraries(ct_roi_ui PRIVATE ct_roi_support "-framework AppKit" "-framework CoreGraphics")
    endif()

    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(fixture_dir "${CMAKE_CURRENT_BINARY_DIR}/dicom-test-fixtures")
    add_test(NAME dicom_fixture_regular
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_dicom_fixture.py"
                "${fixture_dir}/regular")
    add_test(NAME dicom_fixture_irregular
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_dicom_fixture.py"
                "${fixture_dir}/irregular" --irregular)
    add_test(NAME dicom_fixture_missing_position
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_dicom_fixture.py"
                "${fixture_dir}/missing-position" --missing-position)
    add_test(NAME dicom_fixture_hybrid
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_dicom_fixture.py"
                "${fixture_dir}/hybrid" --hybrid)
    set_tests_properties(dicom_fixture_regular dicom_fixture_irregular dicom_fixture_missing_position
        PROPERTIES FIXTURES_SETUP synthetic_ct)
    set_tests_properties(dicom_fixture_hybrid PROPERTIES FIXTURES_SETUP synthetic_hybrid_ct)
    add_test(NAME hybrid_package_tests COMMAND viewer_voi_tests "${fixture_dir}/hybrid")
    set_tests_properties(hybrid_package_tests PROPERTIES FIXTURES_REQUIRED synthetic_hybrid_ct)
    add_test(NAME dicom_fixture_hybrid_2x
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_dicom_fixture.py"
                "${fixture_dir}/hybrid-2x" --hybrid --hybrid-resolution 2)
    set_tests_properties(dicom_fixture_hybrid_2x PROPERTIES FIXTURES_SETUP synthetic_hybrid_ct_2x)
    add_test(NAME hybrid_package_2x_tests COMMAND viewer_voi_tests "${fixture_dir}/hybrid-2x" 2)
    set_tests_properties(hybrid_package_2x_tests PROPERTIES FIXTURES_REQUIRED synthetic_hybrid_ct_2x)

    add_executable(dicom_import_tests tests/dicom_import_tests.cpp)
    target_link_libraries(dicom_import_tests PRIVATE dicomnav_dicom)
    add_test(NAME dicom_import_tests COMMAND dicom_import_tests "${fixture_dir}")
    set_tests_properties(dicom_import_tests PROPERTIES FIXTURES_REQUIRED synthetic_ct)
    if(TARGET ct_roi)
        add_test(NAME ct_roi_tests
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/ct_roi_tests.py"
                    "$<TARGET_FILE:ct_roi>" "$<TARGET_FILE:dicom_import_tests>" "${fixture_dir}")
        set_tests_properties(ct_roi_tests PROPERTIES FIXTURES_REQUIRED synthetic_ct)
    endif()
    if(TARGET ct_hybrid)
        add_test(NAME ct_hybrid_tests
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/ct_hybrid_tests.py"
                    "$<TARGET_FILE:ct_hybrid>")
    endif()
    if(TARGET ct_package)
        add_test(NAME ct_package_tests
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/ct_package_tests.py"
                    "$<TARGET_FILE:ct_package>" "${fixture_dir}")
        set_tests_properties(ct_package_tests PROPERTIES FIXTURES_REQUIRED synthetic_ct)
    endif()
endif()
