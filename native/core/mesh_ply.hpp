#pragma once

#include "dicom_series.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace dicomnav {

struct MeshInspectionVertex {
    std::array<float, 3> positionMetres;
    std::array<float, 3> normal;
    // The alpha byte indicates whether this vertex carries baked CT color.
    std::array<std::uint8_t, 4> bakedColor{};
};

struct MeshInspectionGeometry {
    std::vector<MeshInspectionVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::array<float, 3> extentMetres{};
    DicomLpsMillimeters centerLpsMm{};
};

// Reads the MLX_DCM binary triangle export in DICOM patient LPS millimetres,
// including baked vertex colors when supplied.
// The returned positions are centered and use a right-handed, Y-up metre basis.
MeshInspectionGeometry readMeshPly(const std::filesystem::path& path);

struct MeshPlyLpsVertex {
    std::array<float, 3> positionLpsMm;
    std::array<std::uint8_t, 3> rgb{};
};

struct MeshPlyLpsGeometry {
    std::vector<MeshPlyLpsVertex> vertices;
    std::vector<std::uint32_t> indices;
    bool hasColors = false;
};

// Reads the same export without converting or centering the stored coordinates.
MeshPlyLpsGeometry readMeshPlyLps(const std::filesystem::path& path);

}  // namespace dicomnav
