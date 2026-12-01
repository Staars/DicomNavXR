#pragma once

#include "dicom_series.hpp"

namespace liver {

enum class DicomReductionFilter { Maximum, Mean };

constexpr bool valid_dicom_reduction_factor(uint32_t factor) {
    return factor == 1 || factor == 2 || factor == 4 || factor == 8 || factor == 16;
}

// Create a grid with equal physical bins over the source volume's bounds.
DicomVolume reduce_dicom_volume(const DicomVolume& volume, uint32_t factor, DicomReductionFilter filter);

}  // namespace liver
