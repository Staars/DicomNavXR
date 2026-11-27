#pragma once

#include "phantom.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace liver {

struct DicomLpsMillimeters {
    double x, y, z;
};

struct DicomLpsDirection {
    double x, y, z;
};

struct DicomSpacingMillimeters {
    double x, y, z;
};

struct DicomSeriesGeometry {
    Extent3u dimensions;
    DicomSpacingMillimeters spacing;
    DicomLpsMillimeters first_voxel_center;
    // Increasing column (X) and row (Y) indices. DICOM lists these in this order.
    DicomLpsDirection column_direction;
    DicomLpsDirection row_direction;
    DicomLpsDirection slice_direction;

    constexpr DicomLpsMillimeters voxel_center_mm(std::uint32_t x, std::uint32_t y,
                                                std::uint32_t z) const {
        return {first_voxel_center.x + x * spacing.x * column_direction.x +
                    y * spacing.y * row_direction.x + z * spacing.z * slice_direction.x,
                first_voxel_center.y + x * spacing.x * column_direction.y +
                    y * spacing.y * row_direction.y + z * spacing.z * slice_direction.y,
                first_voxel_center.z + x * spacing.x * column_direction.z +
                    y * spacing.y * row_direction.z + z * spacing.z * slice_direction.z};
    }
};

struct DicomVolume {
    DicomSeriesGeometry geometry;
    // X fastest, then increasing Y and increasing LPS slice projection.
    std::vector<std::int16_t> hu;
};

struct DicomImportResult {
    std::optional<DicomVolume> volume;
    // Failure text contains no input paths or metadata values.
    std::string diagnostic;
};

DicomImportResult import_dicom_series(std::span<const std::filesystem::path> files);

}  // namespace liver
