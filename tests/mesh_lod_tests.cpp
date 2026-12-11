#include "fixtures.hpp"
#include "mesh_lod.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {

using namespace dicomnav::xr;

void require(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

void checkReducedLevels(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    const auto fixture = mesh_benchmark::makeFixtures().front();
    const auto plain = mesh_benchmark::writeAndCheckPly(directory / "plain.ply", fixture, false);
    const auto colored = mesh_benchmark::writeAndCheckPly(directory / "colored.ply", fixture, true);
    const auto plainLevels = buildReducedMeshIndices(plain);
    const auto coloredLevels = buildReducedMeshIndices(colored);
    require(plainLevels[0].indices.empty(), "Full detail should use the original index array");

    auto previousCount = plain.indices.size();
    for (std::size_t level = 1; level < plainLevels.size(); ++level) {
        const auto& reduced = plainLevels[level];
        require(reduced.indices == coloredLevels[level].indices &&
                    reduced.errorMetres == coloredLevels[level].errorMetres,
                "The positional experiment must use the same indices for plain and colored PLY");
        require(!reduced.indices.empty() && reduced.indices.size() < previousCount &&
                    reduced.indices.size() % 3 == 0,
                "Expected strictly smaller indexed triangle levels for the sphere");
        require(std::isfinite(reduced.errorMetres) && reduced.errorMetres >= 0 &&
                    reduced.errorMetres <= 0.0015f, "Expected an absolute error estimate in model metres");
        require(std::ranges::all_of(reduced.indices, [&](auto index) { return index < plain.vertices.size(); }),
                "Reduced indices must reference the original vertices");
        previousCount = reduced.indices.size();
    }
    auto singleTriangle = plain;
    singleTriangle.indices.resize(3);
    const auto unchanged = buildReducedMeshIndices(singleTriangle);
    require(unchanged[1].indices.empty() && unchanged[2].indices.empty(),
            "A single triangle has no reduced level");
}

void checkSelection() {
    constexpr std::array ranges{MeshLodRange{0, 120, 0}, MeshLodRange{120, 60, 0.0005f},
                                MeshLodRange{180, 30, 0.001f}};
    constexpr auto adaptive = MeshLodMode::Adaptive;
    require(chooseMeshLod(MeshLodMode::Full, ranges, 2, 1.0f) == 0, "Full detail must be forced");
    require(chooseMeshLod(MeshLodMode::Quarter, ranges, 0, std::nullopt) == 2, "Fixed 25% failed");
    auto missing = ranges;
    missing[2].indexCount = 0;
    require(chooseMeshLod(MeshLodMode::Quarter, missing, 0, std::nullopt) == 1, "Fixed fallback failed");
    require(chooseMeshLod(adaptive, ranges, 0, 700.0f) == 2, "Distant mesh should coarsen");
    require(chooseMeshLod(adaptive, ranges, 1, 850.0f) == 1, "Coarsening must respect hysteresis");
    require(chooseMeshLod(adaptive, ranges, 2, 850.0f) == 2, "Current level should persist in the hysteresis band");
    require(chooseMeshLod(adaptive, ranges, 2, 1100.0f) == 1, "An approaching mesh should refine");
    require(chooseMeshLod(adaptive, ranges, 2, 2100.0f) == 0, "An approaching mesh should reach full detail");
    require(chooseMeshLod(adaptive, ranges, 2, std::nullopt) == 0, "Missing stereo estimate should select full detail");

    constexpr float nearMetres = 0.05f;
    constexpr std::array extent{0.20f, 0.08f, 0.02f, 0.0f};
    constexpr std::array focal{850.0f, 850.0f};
    Transform<EyeSpace, VolumeSpace> eye{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, -2, 1}};
    const auto left = meshLodPixelsPerMetre(eye, extent, focal, nearMetres);
    const auto right = meshLodPixelsPerMetre(eye, extent, {1700.0f, 1700.0f}, nearMetres);
    require(left && right && chooseMeshLod(adaptive, ranges, 0, left) == 2 &&
                chooseMeshLod(adaptive, ranges, 0, std::max(*left, *right)) == 1,
            "The more restrictive eye must determine the shared LOD");
    eye.matrix[0] = eye.matrix[5] = eye.matrix[10] = 2.0f;
    const auto zoomed = meshLodPixelsPerMetre(eye, extent, focal, nearMetres);
    require(zoomed && *zoomed > *left * 2, "Zoom should grow the error and reduce nearest depth");
    eye = {{0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, -0.14f, 1}};
    require(!meshLodPixelsPerMetre(eye, extent, focal, nearMetres),
            "A rotated extent crossing the near plane should invalidate the estimate");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2, "Expected a synthetic fixture directory");
        checkReducedLevels(argv[1]);
        checkSelection();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
