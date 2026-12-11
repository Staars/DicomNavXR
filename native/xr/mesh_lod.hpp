#pragma once

#include "transform.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace dicomnav {
struct MeshInspectionGeometry;
}

namespace dicomnav::xr {

struct VolumeSpace;

enum class MeshLodMode { Adaptive = -1, Full = 0, Half = 1, Quarter = 2 };
inline constexpr std::size_t meshLodCount = 3;

struct ReducedMeshIndices {
    std::vector<std::uint32_t> indices;
    float errorMetres = 0;
};

struct MeshLodRange {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    float errorMetres = 0;
};

// Generate each reduced level from the validated full PLY. Array slot 0 is the
// original index buffer held by the caller. Empty reduced levels are unavailable.
std::array<ReducedMeshIndices, meshLodCount> buildReducedMeshIndices(const MeshInspectionGeometry& source);

// Convert a model-space error estimate to pixels in one eye over the full mesh bounds.
// Return no estimate when the bounds intersect or lie behind the near plane.
std::optional<float> meshLodPixelsPerMetre(const Transform<EyeSpace, VolumeSpace>& eyeFromMesh,
                                          const std::array<float, 4>& extentMetres,
                                          const std::array<float, 2>& focalPixels, float nearMetres);

std::size_t chooseMeshLod(MeshLodMode mode, const std::array<MeshLodRange, meshLodCount>& ranges,
                         std::size_t previous, std::optional<float> stereoPixelsPerMetre);

}  // namespace dicomnav::xr
