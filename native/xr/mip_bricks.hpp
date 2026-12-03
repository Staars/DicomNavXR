#pragma once

#include "extent.hpp"

#include <algorithm>
#include <limits>
#include <span>
#include <vector>

namespace dicomnav::xr {

inline constexpr std::uint32_t mipBrickEdge = 8;

class MipBricks {
public:
    static constexpr dicomnav::Extent3u extentFor(dicomnav::Extent3u voxels) {
        const auto divide = [](std::uint32_t size) {
            return size / mipBrickEdge + (size % mipBrickEdge != 0);
        };
        return {divide(voxels.x), divide(voxels.y), divide(voxels.z)};
    }

    explicit MipBricks(dicomnav::Extent3u voxels)
        : voxels_(voxels), dimensions_(extentFor(voxels)),
          maxima_(static_cast<std::size_t>(dimensions_.x) * dimensions_.y * dimensions_.z,
                  std::numeric_limits<std::int16_t>::lowest()) {}

    void includeSlice(std::uint32_t z, std::span<const std::int16_t> slice) {
        const std::size_t brickSlice = static_cast<std::size_t>(z / mipBrickEdge) * dimensions_.y;
        for (std::uint32_t y = 0; y < voxels_.y; ++y) {
            const auto row = slice.subspan(static_cast<std::size_t>(y) * voxels_.x, voxels_.x);
            const std::size_t brickRow = (brickSlice + y / mipBrickEdge) * dimensions_.x;
            for (std::uint32_t x = 0; x < dimensions_.x; ++x) {
                const std::uint32_t first = x * mipBrickEdge;
                const auto group = row.subspan(first, std::min(mipBrickEdge, voxels_.x - first));
                auto& maximum = maxima_[brickRow + x];
                maximum = std::max(maximum, *std::max_element(group.begin(), group.end()));
            }
        }
    }

    std::span<const std::int16_t> maxima() const { return maxima_; }

private:
    dicomnav::Extent3u voxels_;
    dicomnav::Extent3u dimensions_;
    std::vector<std::int16_t> maxima_;
};

}  // namespace dicomnav::xr
