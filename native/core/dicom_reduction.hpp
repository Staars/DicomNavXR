#pragma once

#include "dicom_series.hpp"

namespace dicomnav {

enum class DicomReductionFilter { Maximum, Mean };

constexpr bool valid_dicom_preview_reduction_factor(uint32_t factor) {
    return factor == 1 || factor == 2 || factor == 4 || factor == 8 || factor == 16;
}

constexpr bool valid_dicom_reduction_factor(uint32_t factor) {
    return valid_dicom_preview_reduction_factor(factor) || factor == 32 || factor == 64;
}

// Given a nonempty grid and a valid factor, preserve its outer voxel edges in LPS.
constexpr DicomSeriesGeometry reduced_dicom_geometry(DicomSeriesGeometry geometry, uint32_t factor) {
    if (factor == 1) {
        return geometry;
    }
    const auto [width, height, depth] = geometry.dimensions;
    const auto reduce_axis = [factor](uint32_t size) { return size / factor + (size % factor != 0); };
    const Extent3u target{reduce_axis(width), reduce_axis(height), reduce_axis(depth)};
    const auto before = geometry.spacing;
    const DicomSpacingMillimeters after{
        width * before.x / target.x, height * before.y / target.y, depth * before.z / target.z};
    const double x_shift = (after.x - before.x) / 2;
    const double y_shift = (after.y - before.y) / 2;
    const double z_shift = (after.z - before.z) / 2;
    const auto& x = geometry.column_direction;
    const auto& y = geometry.row_direction;
    const auto& z = geometry.slice_direction;
    geometry.first_voxel_center.x += x_shift * x.x + y_shift * y.x + z_shift * z.x;
    geometry.first_voxel_center.y += x_shift * x.y + y_shift * y.y + z_shift * z.y;
    geometry.first_voxel_center.z += x_shift * x.z + y_shift * y.z + z_shift * z.z;
    geometry.spacing = after;
    geometry.dimensions = target;
    return geometry;
}

// Create equal physical bins over the source bounds. Mean rounds to the nearest
// stored code (ties away from zero), keeping the source HU transform.
DicomVolume reduce_dicom_volume(const DicomVolume& volume, uint32_t factor, DicomReductionFilter filter);

}  // namespace dicomnav
