#pragma once

#include "extent.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <vector>

namespace dicomnav::xr {

inline constexpr std::uint32_t mipBrickEdge = 8;

struct StoredSampleWindow {
    std::int32_t minimum = 1;
    std::int32_t maximum = 0;
};

struct MipBrick {
    std::int16_t maximum = std::numeric_limits<std::int16_t>::lowest();
    std::int16_t vesselMask = 0;
};
static_assert(sizeof(MipBrick) == 2 * sizeof(std::int16_t));

class MipBricks {
public:
    static constexpr dicomnav::Extent3u extentFor(dicomnav::Extent3u voxels) {
        const auto divide = [](std::uint32_t size) {
            return size / mipBrickEdge + (size % mipBrickEdge != 0);
        };
        return {divide(voxels.x), divide(voxels.y), divide(voxels.z)};
    }

    template <std::size_t presetCount>
    MipBricks(dicomnav::Extent3u voxels, const std::array<StoredSampleWindow, presetCount>& windows)
        : voxels_(voxels), dimensions_(extentFor(voxels)),
          bricks_(static_cast<std::size_t>(dimensions_.x) * dimensions_.y * dimensions_.z),
          sampleMasks_(maximumSample - minimumSample + 1) {
        static_assert(presetCount <= std::numeric_limits<std::uint8_t>::digits);
        // The shader tests inclusive stored-sample bounds. Build the mask from
        // those same bounds, including empty windows, before visiting voxels.
        for (std::size_t i = 0; i < windows.size(); ++i) {
            const auto first = std::max(windows[i].minimum, minimumSample);
            const auto last = std::min(windows[i].maximum, maximumSample);
            if (first <= last) {
                const auto bit = static_cast<std::uint8_t>(1U << i);
                firstOccupiedSample_ = std::min(firstOccupiedSample_, first);
                activeMask_ |= bit;
                for (auto sample = first; sample <= last; ++sample) {
                    sampleMasks_[sample - minimumSample] |= bit;
                }
            }
        }
    }

    void includeSlice(std::uint32_t z, std::span<const std::int16_t> slice) {
        const std::size_t brickSlice = static_cast<std::size_t>(z / mipBrickEdge) * dimensions_.y;
        for (std::uint32_t y = 0; y < voxels_.y; ++y) {
            const auto row = slice.subspan(static_cast<std::size_t>(y) * voxels_.x, voxels_.x);
            const std::size_t brickRow = (brickSlice + y / mipBrickEdge) * dimensions_.x;
            for (std::uint32_t x = 0; x < dimensions_.x; ++x) {
                const std::uint32_t first = x * mipBrickEdge;
                const auto group = row.subspan(first, std::min(mipBrickEdge, voxels_.x - first));
                auto& brick = bricks_[brickRow + x];
                const auto maximum = *std::max_element(group.begin(), group.end());
                brick.maximum = std::max(brick.maximum, maximum);
                if (maximum >= firstOccupiedSample_ && brick.vesselMask != activeMask_) {
                    for (const auto sample : group) {
                        brick.vesselMask |= sampleMasks_[sample - minimumSample];
                    }
                }
            }
        }
    }

    std::span<const MipBrick> data() const { return bricks_; }

private:
    static constexpr std::int32_t minimumSample = std::numeric_limits<std::int16_t>::min();
    static constexpr std::int32_t maximumSample = std::numeric_limits<std::int16_t>::max();
    dicomnav::Extent3u voxels_;
    dicomnav::Extent3u dimensions_;
    std::vector<MipBrick> bricks_;
    std::vector<std::uint8_t> sampleMasks_;
    std::int32_t firstOccupiedSample_ = maximumSample + 1;
    std::uint8_t activeMask_ = 0;
};

}  // namespace dicomnav::xr
