#pragma once

#include "dicom_series.hpp"

#include <string_view>

namespace dicomnav::detail {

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

using DicomHuRescale = DicomHuTransform;

std::optional<DicomHuRescale> dicom_hu_rescale(std::string_view slope,
                                             std::string_view intercept);
bool decode_dicom_hu(std::span<const std::uint16_t> stored, unsigned bits_stored,
                     bool signed_samples, DicomHuRescale rescale, std::span<std::int16_t> hu);

DicomHuTransform packed_dicom_hu_transform(unsigned bits_stored, bool signed_samples,
                                           DicomHuRescale rescale);
void decode_dicom_samples(std::span<const std::uint16_t> stored, unsigned bits_stored,
                          bool signed_samples, std::span<std::int16_t> decoded);
bool materialize_integral_dicom_hu(std::span<std::int16_t> samples, DicomHuTransform transform);

}  // namespace dicomnav::detail
