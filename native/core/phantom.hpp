#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>

namespace liver {

struct Extent3u {
    std::uint32_t x;
    std::uint32_t y;
    std::uint32_t z;
};

struct PhantomMillimeters {
    float x;
    float y;
    float z;
};

struct PhantomMeters {
    float x;
    float y;
    float z;
};

// Synthetic local axes, independent of any patient coordinate system or XR pose.
struct PhantomGeometry {
    Extent3u dimensions;
    PhantomMillimeters spacing;

    constexpr PhantomMeters extent_meters() const {
        return {dimensions.x * spacing.x / 1000.0f,
                dimensions.y * spacing.y / 1000.0f,
                dimensions.z * spacing.z / 1000.0f};
    }

    constexpr PhantomMillimeters voxel_center_mm(std::uint32_t x, std::uint32_t y,
                                                 std::uint32_t z) const {
        return {(static_cast<float>(x) + 0.5f - dimensions.x * 0.5f) * spacing.x,
                (static_cast<float>(y) + 0.5f - dimensions.y * 0.5f) * spacing.y,
                (static_cast<float>(z) + 0.5f - dimensions.z * 0.5f) * spacing.z};
    }
};

inline constexpr PhantomGeometry kBaselinePhantom{{512, 512, 1000}, {0.75f, 0.625f, 0.5f}};
inline constexpr PhantomGeometry kPreviewPhantom{{128, 128, 250}, {3.0f, 2.5f, 2.0f}};

namespace detail {

constexpr double square(double value) {
    return value * value;
}

constexpr bool inside_ellipsoid(double x, double y, double z, double x_factor, double y_factor,
                                double z_factor, double radius) {
    return square(x * x_factor) + square(y * y_factor) + square(z * z_factor) <= square(radius);
}

constexpr std::int16_t phantom_hu_at(PhantomMillimeters point) {
    // The dyadic voxel spacing and integer shape factors keep these comparisons exact
    // in double precision for the two built-in grids, including points on a surface.
    const double x = point.x;
    const double y = point.y;
    const double z = point.z;
    if (!inside_ellipsoid(x + 18, y - 8, z + 20, 15, 20, 12, 2040)) {
        return -1000;
    }
    if (x >= -13 && x < 8 && y >= -8 && y < 10 && z >= -68 && z < 92) {
        return 1200;
    }
    if (inside_ellipsoid(x - 32, y + 18, z - 28, 10, 15, 6, 480)) {
        return 180;
    }
    if (inside_ellipsoid(x + 44, y - 22, z + 35, 4, 6, 3, 216)) {
        return -140;
    }
    if (inside_ellipsoid(x + 8, y + 47, z + 38, 6, 8, 3, 168)) {
        return 0;
    }
    return 50;
}

}  // namespace detail

constexpr std::int16_t phantom_hu(const PhantomGeometry& geometry, std::uint32_t x,
                                 std::uint32_t y, std::uint32_t z) {
    assert(x < geometry.dimensions.x && y < geometry.dimensions.y && z < geometry.dimensions.z);
    return detail::phantom_hu_at(geometry.voxel_center_mm(x, y, z));
}

// One tightly packed XY slice of signed HU, X fastest, followed by increasing Y.
inline bool fill_phantom_slice(const PhantomGeometry& geometry, std::uint32_t z,
                               std::span<std::int16_t> output) {
    const auto [width, height, depth] = geometry.dimensions;
    if (width == 0 || height == 0 || z >= depth ||
        output.size() != static_cast<std::uint64_t>(width) * height) {
        return false;
    }
    std::size_t index = 0;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            output[index++] = phantom_hu(geometry, x, y, z);
        }
    }
    return true;
}

}  // namespace liver
