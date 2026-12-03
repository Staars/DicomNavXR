#pragma once

#include "extent.hpp"

#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace dicomnav {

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

struct DicomHuTransform {
    std::int64_t slope = 1;
    std::int64_t intercept = 0;
    std::int64_t denominator = 1;

    constexpr bool operator==(const DicomHuTransform&) const = default;

    constexpr bool valid_for_int16() const {
        constexpr auto min = std::numeric_limits<std::int64_t>::min();
        constexpr auto max = std::numeric_limits<std::int64_t>::max();
        return slope > 0 && denominator > 0 && slope <= max / 32768 &&
            intercept >= min + 32768 * slope && intercept <= max - 32767 * slope;
    }

    constexpr std::int64_t hu_numerator(std::int16_t sample) const {
        return slope * sample + intercept;
    }

    constexpr double to_hu(std::int16_t sample) const {
        return static_cast<double>(hu_numerator(sample)) / static_cast<double>(denominator);
    }

    constexpr bool above_hu(std::int16_t sample, std::int16_t threshold) const {
        const auto numerator = hu_numerator(sample);
        const auto integral = numerator / denominator;
        return integral > threshold || (integral == threshold && numerator % denominator > 0);
    }
};

struct DicomVolume {
    DicomSeriesGeometry geometry;
    // X fastest, then increasing Y and increasing LPS slice projection. A nonidentity
    // transform maps each stored sample to its exact rational HU value.
    std::vector<std::int16_t> hu;
    DicomHuTransform hu_transform{};
};

struct DicomImportResult {
    std::optional<DicomVolume> volume;
    // Failure text contains no input paths or metadata values.
    std::string diagnostic;
};

using DicomGeometryCallback = void (*)(const DicomSeriesGeometry&);
using DicomProgressCallback = std::function<void(std::size_t completed, std::size_t total)>;

struct DicomSeriesMatch {
    std::string_view uid;
    bool synthetic_only = false;
};

enum class DicomHuStorage { Integral, AllowAffine };

DicomImportResult import_dicom_series(std::span<const std::filesystem::path> files,
                                     DicomGeometryCallback on_geometry_validated = nullptr,
                                     const DicomProgressCallback& on_progress = {},
                                     DicomSeriesMatch expected_series = {},
                                     DicomHuStorage hu_storage = DicomHuStorage::Integral);

}  // namespace dicomnav
