#pragma once

#include "dicom_series.hpp"

#include <string_view>

namespace liver::detail {

struct DicomSliceGeometry {
    std::uint32_t columns;
    std::uint32_t rows;
    double column_spacing_mm;
    double row_spacing_mm;
    DicomLpsMillimeters position;
    DicomLpsDirection column_direction;
    DicomLpsDirection row_direction;
    std::optional<double> spacing_between_slices_mm;
};

struct DicomGeometryResult {
    DicomSeriesGeometry geometry{};
    std::vector<std::size_t> order;
    std::string_view diagnostic;
};

DicomGeometryResult validate_dicom_geometry(std::span<const DicomSliceGeometry> slices);

struct DicomHuRescale {
    std::int64_t slope;
    std::int64_t intercept;
    std::int64_t denominator;
};

std::optional<DicomHuRescale> dicom_hu_rescale(std::string_view slope,
                                             std::string_view intercept);
bool decode_dicom_hu(std::span<const std::uint16_t> stored, unsigned bits_stored,
                     bool signed_samples, DicomHuRescale rescale, std::span<std::int16_t> hu);

}  // namespace liver::detail
