configure_file("${meshoptimizer_SOURCE_DIR}/LICENSE.md" "meshoptimizer-LICENSE.txt" COPYONLY)

add_executable(mesh_benchmark mesh_benchmark.cpp fixtures.cpp measurements.cpp)
set_target_properties(mesh_benchmark PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(mesh_benchmark PRIVATE "${PROJECT_SOURCE_DIR}/native/xr")
target_link_libraries(mesh_benchmark PRIVATE dicomnav_mesh meshoptimizer)
add_test(NAME mesh_benchmark
    COMMAND mesh_benchmark "${CMAKE_CURRENT_BINARY_DIR}/synthetic-results")

add_executable(mesh_lod_tests "${PROJECT_SOURCE_DIR}/tests/mesh_lod_tests.cpp" fixtures.cpp
    "${PROJECT_SOURCE_DIR}/native/xr/mesh_lod.cpp")
set_target_properties(mesh_lod_tests PROPERTIES CXX_EXTENSIONS OFF)
target_include_directories(mesh_lod_tests PRIVATE "${PROJECT_SOURCE_DIR}/native/xr" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(mesh_lod_tests PRIVATE dicomnav_mesh meshoptimizer)
add_test(NAME mesh_lod_tests COMMAND mesh_lod_tests "${CMAKE_CURRENT_BINARY_DIR}/triangle-lod-fixtures")
