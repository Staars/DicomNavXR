#pragma once

#include "dicom_series.hpp"

#include <array>

namespace dicomnav::xr { struct HybridEnvelope; }

namespace dicomnav::roi {

struct VoxelBox {
    Extent3u first;
    Extent3u size;
};

DicomImportResult import_directory(const std::filesystem::path& directory,
                                   const DicomProgressCallback& progress = {},
                                   DicomHuStorage hu_storage = DicomHuStorage::Integral);

VoxelBox centered_box(const DicomSeriesGeometry& geometry, const std::array<double, 3>& size_mm);

dicomnav::xr::HybridEnvelope make_envelope(const DicomVolume& volume);

// Publish a verified classic CT series in a new directory. The selected HU are unchanged.
DicomSeriesGeometry export_crop(const std::filesystem::path& directory, const DicomVolume& source, VoxelBox box);

void export_hybrid(const std::filesystem::path& directory, const DicomVolume& source,
                   const dicomnav::xr::HybridEnvelope& envelope, bool reduced,
                   std::optional<VoxelBox> crop = std::nullopt);

void refresh_hybrid_envelope(const std::filesystem::path& directory, const DicomVolume& source,
                             const dicomnav::xr::HybridEnvelope& envelope, bool reduced);

}  // namespace dicomnav::roi
