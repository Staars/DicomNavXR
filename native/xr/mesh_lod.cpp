#include "mesh_lod.hpp"

#include "mesh_ply.hpp"
#include "meshoptimizer.h"

#include <algorithm>
#include <cmath>

namespace dicomnav::xr {
namespace {

// Match the positional trial in the host benchmark.
constexpr float errorLimitMetres = 0.0015f;
constexpr float refinePixels = 1.0f;
constexpr float coarsenPixels = 0.75f;

}  // namespace

std::array<ReducedMeshIndices, meshLodCount> buildReducedMeshIndices(const MeshInspectionGeometry& source) {
    std::array<ReducedMeshIndices, meshLodCount> levels{};
    const auto fullCount = source.indices.size();
    if (fullCount < 6 || source.vertices.empty()) {
        return levels;
    }

    std::vector<std::uint32_t> scratch(fullCount);
    auto smallestCount = fullCount;
    for (std::size_t level = 1; level < levels.size(); ++level) {
        const auto targetTriangles = std::max<std::size_t>(1, (fullCount / 3) >> level);
        float errorMetres = 0;
        const auto count = meshopt_simplify(scratch.data(), source.indices.data(), fullCount,
                                            source.vertices.front().positionMetres.data(), source.vertices.size(),
                                            sizeof(MeshInspectionVertex), targetTriangles * 3, errorLimitMetres,
                                            meshopt_SimplifyErrorAbsolute | meshopt_SimplifyLockBorder,
                                            &errorMetres);
        if (count != 0 && count < smallestCount && count % 3 == 0 &&
            std::isfinite(errorMetres) && errorMetres >= 0) {
            levels[level].indices.assign(scratch.data(), scratch.data() + count);
            levels[level].errorMetres = errorMetres;
            smallestCount = count;
        }
    }
    return levels;
}

std::optional<float> meshLodPixelsPerMetre(const Transform<EyeSpace, VolumeSpace>& eyeFromMesh,
                                          const std::array<float, 4>& extentMetres,
                                          const std::array<float, 2>& focalPixels, float nearMetres) {
    const auto& m = eyeFromMesh.matrix;
    const auto halfExtent = [&](std::size_t row) {
        return 0.5f * (std::abs(m[row]) * extentMetres[0] + std::abs(m[4 + row]) * extentMetres[1] +
                       std::abs(m[8 + row]) * extentMetres[2]);
    };
    const float nearestDepth = -m[14] - halfExtent(2);
    if (!std::isfinite(nearestDepth) || nearestDepth <= nearMetres ||
        !(focalPixels[0] > 0) || !(focalPixels[1] > 0)) {
        return std::nullopt;
    }

    // Both triangle sets are inside the source bounds. Bound the perspective
    // change in x/depth and y/depth, including the contribution from depth error.
    // The row lengths account for zoom and the composed mesh placement.
    const auto rowLength = [&](std::size_t row) { return std::hypot(m[row], m[4 + row], m[8 + row]); };
    const float depthScale = rowLength(2);
    const auto projectedScale = [&](std::size_t row) {
        const float furthestAxis = std::abs(m[12 + row]) + halfExtent(row);
        return focalPixels[row] * (rowLength(row) + depthScale * furthestAxis / nearestDepth) / nearestDepth;
    };
    const float scale = std::hypot(projectedScale(0), projectedScale(1));
    return std::isfinite(scale) && scale > 0 ? std::optional{scale} : std::nullopt;
}

std::size_t chooseMeshLod(MeshLodMode mode, const std::array<MeshLodRange, meshLodCount>& ranges,
                         std::size_t previous, std::optional<float> stereoPixelsPerMetre) {
    if (mode == MeshLodMode::Full ||
        (mode == MeshLodMode::Adaptive && !stereoPixelsPerMetre)) {
        return 0;
    }
    const auto coarsest = mode == MeshLodMode::Adaptive ? ranges.size() - 1 : static_cast<std::size_t>(mode);
    for (std::size_t level = coarsest; level != 0; --level) {
        if (ranges[level].indexCount == 0) {
            continue;
        }
        const float budget = level > previous ? coarsenPixels : refinePixels;
        if (mode != MeshLodMode::Adaptive || ranges[level].errorMetres * *stereoPixelsPerMetre <= budget) {
            return level;
        }
    }
    return 0;
}

}  // namespace dicomnav::xr
