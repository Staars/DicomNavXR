#include "dicom_reduction.hpp"

#include "volume.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace liver {
namespace {

struct AxisBin {
    uint64_t begin;
    uint64_t end;
    uint32_t scale;

    uint32_t first() const { return begin / scale; }
    uint32_t past_last() const { return end / scale + (end % scale != 0); }

    double weight(uint32_t source_index) const {
        const uint64_t source_start = uint64_t{source_index} * scale;
        return static_cast<double>(std::min(end, source_start + scale) - std::max(begin, source_start));
    }
};

std::vector<AxisBin> axis_bins(uint32_t source_size, uint32_t target_size) {
    std::vector<AxisBin> bins;
    bins.reserve(target_size);
    // In these units one source cell spans target_size and one target cell spans source_size.
    for (uint32_t i = 0; i < target_size; ++i) {
        const uint64_t begin = uint64_t{i} * source_size;
        bins.push_back({begin, begin + source_size, target_size});
    }
    return bins;
}

template <DicomReductionFilter filter>
std::vector<int16_t> reduce_samples(const DicomVolume& volume, Extent3u target) {
    const auto [width, height, depth] = volume.geometry.dimensions;
    const auto x_bins = axis_bins(width, target.x);
    const auto y_bins = axis_bins(height, target.y);
    const auto z_bins = axis_bins(depth, target.z);
    const double total_weight = static_cast<double>(volume.hu.size());
    std::vector<int16_t> samples;
    samples.reserve(std::size_t{target.x} * target.y * target.z);
    for (const auto& z_bin : z_bins) {
        for (const auto& y_bin : y_bins) {
            for (const auto& x_bin : x_bins) {
                int16_t maximum = std::numeric_limits<int16_t>::min();
                double weighted_sum = 0;
                for (uint32_t z = z_bin.first(); z < z_bin.past_last(); ++z) {
                    for (uint32_t y = y_bin.first(); y < y_bin.past_last(); ++y) {
                        const auto row_start = (std::size_t{z} * height + y) * width;
                        double yz_weight = 0;
                        if constexpr (filter == DicomReductionFilter::Mean) {
                            yz_weight = z_bin.weight(z) * y_bin.weight(y);
                        }
                        for (uint32_t x = x_bin.first(); x < x_bin.past_last(); ++x) {
                            const int16_t hu = volume.hu[row_start + x];
                            if constexpr (filter == DicomReductionFilter::Maximum) {
                                maximum = std::max(maximum, hu);
                            } else {
                                weighted_sum += hu * yz_weight * x_bin.weight(x);
                            }
                        }
                    }
                }
                if constexpr (filter == DicomReductionFilter::Maximum) {
                    samples.push_back(maximum);
                } else {
                    samples.push_back(static_cast<int16_t>(std::round(weighted_sum / total_weight)));
                }
            }
        }
    }
    return samples;
}

}  // namespace

DicomVolume reduce_dicom_volume(const DicomVolume& volume, uint32_t factor, DicomReductionFilter filter) {
    if (!valid_dicom_reduction_factor(factor)) {
        throw std::invalid_argument("DICOM reduction factor must be 1, 2, 4, 8 or 16");
    }
    auto geometry = volume.geometry;
    const auto [width, height, depth] = geometry.dimensions;
    const auto bytes = volume_bytes(width, height, depth, sizeof(int16_t));
    if (!bytes || *bytes / sizeof(int16_t) != volume.hu.size()) {
        throw std::invalid_argument("DICOM geometry does not match its voxel data");
    }
    if (factor == 1) {
        return volume;
    }
    const auto reduce_axis = [factor](uint32_t size) { return size / factor + (size % factor != 0); };
    const Extent3u target{reduce_axis(width), reduce_axis(height), reduce_axis(depth)};
    auto samples = filter == DicomReductionFilter::Maximum
        ? reduce_samples<DicomReductionFilter::Maximum>(volume, target)
        : reduce_samples<DicomReductionFilter::Mean>(volume, target);
    const auto before = geometry.spacing;
    const DicomSpacingMillimeters after{
        width * before.x / target.x, height * before.y / target.y, depth * before.z / target.z};
    // Move the first center so the original lower voxel edge stays fixed in LPS.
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
    return {geometry, std::move(samples)};
}

}  // namespace liver
