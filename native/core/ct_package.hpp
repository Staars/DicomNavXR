#pragma once

#include "dicom_series.hpp"
#include "hybrid_envelope.hpp"

namespace dicomnav {

inline constexpr std::uint64_t max_ct_package_bytes = 768ULL * 1024 * 1024;

struct CtVoxelBox {
    Extent3u first;
    Extent3u past_last;
};

enum class CtPackageFilter : std::uint32_t { Native = 0, Maximum = 1, Mean = 2 };

struct CtPackage {
    DicomVolume volume;
    dicomnav::xr::HybridEnvelope envelope;
    std::uint32_t reduction_factor;
    CtPackageFilter filter;
};

DicomSeriesGeometry cropped_ct_geometry(const DicomSeriesGeometry& source, CtVoxelBox crop);

CtPackage read_ct_package(const std::filesystem::path& path, const DicomProgressCallback& progress = {});
void verify_ct_package(const std::filesystem::path& path);

// Write a previously prepared HU raster and its optional full-source envelope to a staging file.
void write_ct_package(const std::filesystem::path& path, const DicomSeriesGeometry& source,
                      CtVoxelBox crop, std::uint32_t factor, CtPackageFilter filter, std::span<const std::int16_t> hu,
                      const dicomnav::xr::HybridEnvelope& envelope, DicomHuTransform hu_transform = {});

}  // namespace dicomnav
