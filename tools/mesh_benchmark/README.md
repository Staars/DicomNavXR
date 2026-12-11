# Synthetic meshoptimizer benchmark on macOS

Run this opt-in C++20 benchmark from the DicomNavXR checkout on an ARM64 Mac. It generates its own synthetic meshes and accepts only an output directory.

```sh
cmake -S . -B build/meshoptimizer-host -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DDICOMNAV_ENABLE_MESH_BENCHMARK=ON
cmake --build build/meshoptimizer-host
ctest --test-dir build/meshoptimizer-host --output-on-failure
```

The benchmark links meshoptimizer v1.3 statically. CMake pins the source to commit `9e1f07b159d3cb777f1c67ed31fc11fd117986f4` and verifies the archive SHA-256 `e753b45fbc410031bd69cb278180ae31fa0d5430d0c3e662e3a3b100467ce0b3`. For an offline build, pass `-DDICOMNAV_MESHOPTIMIZER_ARCHIVE=/absolute/path/to/the-pinned-commit.tar.gz` at configure time. Find the MIT license at `tools/mesh_benchmark/meshoptimizer-LICENSE.txt` inside the build directory. [v1.3 release](https://github.com/zeux/meshoptimizer/releases/tag/v1.3) · [Pinned archive](https://codeload.github.com/zeux/meshoptimizer/tar.gz/9e1f07b159d3cb777f1c67ed31fc11fd117986f4) · [MIT license](https://github.com/zeux/meshoptimizer/blob/v1.3/LICENSE.md)

CTest writes the fixtures and CSVs under `build/meshoptimizer-host/tools/mesh_benchmark/synthetic-results/`. Run `build/meshoptimizer-host/tools/mesh_benchmark/mesh_benchmark <output-directory>` to choose another location.

The opt-in build also runs `mesh_lod_tests` against the triangle LOD generator
used by the Quest renderer. It checks indexed reductions of plain and RGB
fixtures, full-detail fallback, and stereo selection with zoom, near-plane
intersection, and hysteresis. [Quest benchmark instructions](../../android/README.md#triangle-lod-benchmark)

## Fixtures and measurements

The 16 PLY files cover a 40 mm unevenly tessellated sphere, three connected 10 mm diameter limbs with one open cut and a detached 5 mm sphere, two closely spaced sheets, and a surface with sharp color bands. Each shape has plain and RGB exports plus a copy rotated by −36° around LPS X and 30° around LPS Z, then translated by (147, −83, 213) mm. The production PLY reader verifies the round trip, with explicit checks of source indices and winding, LPS anchor, centered positions in meters, extents and RGB.

- `triangle_levels.csv` records full detail and levels requested at 50% and 25% of the source triangles. Each indexed level uses the full source vertex buffer, center and extent. The positional error setting is 1.5 mm. The RGB and normal method uses the same absolute-error setting for meshoptimizer's combined score, with per-channel weights of 0.10 for normalized RGB and 0.05 for unit normal components. Both methods lock open borders. Sampled distances use each referenced vertex and each face centroid in both directions. The library's estimated error, its combined attribute score and sampled surface distances are separate columns. The buffer estimates count one shared vertex buffer and one level's indices. Source PLY size is the observed transfer size for the current format. [v1.3 simplification API](https://raw.githubusercontent.com/zeux/meshoptimizer/v1.3/src/meshoptimizer.h)
- `stereo_views.csv` compares full and reduced triangles using a 256 × 256, unlit, two-sided CPU rasterizer with depth testing and perspective-correct RGB interpolation. It measures each eye separately at 0.18, 0.35 and 0.70 m, at front and grazing angles, with a 55° horizontal field of view and 64 mm eye spacing. Missing and extra pixels compare coverage against full detail. The RGB difference is a mean absolute difference per normalized channel over pixels covered by both surfaces.
- `point_levels.csv` selects 50% and 25% of the source vertices referenced by the full triangles. The RGB method uses normalized RGB and a color weight of 1.0. The output records actual counts, sampled full-surface distance to the nearest retained point, selection time and estimated compact vertex buffer size. [v1.3 point reduction API](https://raw.githubusercontent.com/zeux/meshoptimizer/v1.3/src/meshoptimizer.h)

## Initial ARM64 result

The host build and all 10 CTests passed. The run produced 64 triangle-level rows, 768 stereo rows and 48 point-level rows. All tested triangle levels had the source component count and border edges, with zero degenerate faces, winding conflicts or nonmanifold edges.

At 144 of 576 triangles, the oblique RGB sphere's sampled full-to-level maximum was 1.83 mm for position-only simplification and 1.44 mm with RGB and normals. The 1.5 mm library setting limits its internal estimate. For the oblique branching fixture, the quarter-size point selection returned 109 of 112 requested points and had a 5.13 mm maximum sampled nearest-point distance.

The CPU rasterizer gives fixture comparisons at fixed poses. Area-weighted point sampling, rendered point coverage and flicker, paired CT alignment, Android builds and Quest 3 performance are outside this run's measurements.
