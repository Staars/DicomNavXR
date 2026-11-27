cmake_minimum_required(VERSION 3.20)
project(LiverNavXR LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()
add_subdirectory(native/core)
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE livernav_core)
add_test(NAME core_tests COMMAND core_tests)
add_executable(phantom_tests tests/phantom_tests.cpp)
target_link_libraries(phantom_tests PRIVATE livernav_core)
target_include_directories(phantom_tests PRIVATE native/xr)
add_test(NAME phantom_tests COMMAND phantom_tests)
add_executable(dicom_validation_tests tests/dicom_validation_tests.cpp)
target_link_libraries(dicom_validation_tests PRIVATE livernav_dicom)
add_test(NAME dicom_validation_tests COMMAND dicom_validation_tests)

if(LIVERNAV_ENABLE_DICOM)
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
    set_tests_properties(dicom_fixture_regular dicom_fixture_irregular dicom_fixture_missing_position
        PROPERTIES FIXTURES_SETUP synthetic_ct)

    add_executable(dicom_import_tests tests/dicom_import_tests.cpp)
    target_link_libraries(dicom_import_tests PRIVATE livernav_dicom)
    add_test(NAME dicom_import_tests COMMAND dicom_import_tests "${fixture_dir}")
    set_tests_properties(dicom_import_tests PROPERTIES FIXTURES_REQUIRED synthetic_ct)
endif()
