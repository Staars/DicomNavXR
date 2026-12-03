#pragma once

#include "transform.hpp"
#include "viewer_table.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace dicomnav::xr {

struct DirectionArrowSpace {};

inline constexpr float directionArrowRadiusMetres = 0.032f;

namespace detail {

using DirectionVector = std::array<double, 3>;

struct DirectionPlane {
    DirectionVector normal;
    double offset;
};

inline double dot(const DirectionVector& a, const DirectionVector& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline DirectionVector cross(const DirectionVector& a, const DirectionVector& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0]};
}

template <typename Space>
inline std::optional<std::array<DirectionPlane, 6>> directionClipPlanes(
    const Transform<ClipSpace, Space>& clipFromSpace, double inset = 1.0) {
    const auto& m = clipFromSpace.matrix;
    const auto plane = [&m](int row, double sign, double w) -> DirectionPlane {
        return {{sign * m[row] + w * m[3], sign * m[row + 4] + w * m[7],
                 sign * m[row + 8] + w * m[11]}, sign * m[row + 12] + w * m[15]};
    };
    // Vulkan clipping in homogeneous coordinates: |x| and |y| <= w, and 0 <= z <= w.
    std::array planes{plane(0, 1, inset), plane(0, -1, inset), plane(1, 1, inset),
                      plane(1, -1, inset), plane(2, 1, 0), plane(2, -1, 1)};
    for (auto& p : planes) {
        const double length = std::hypot(p.normal[0], p.normal[1], p.normal[2]);
        if (length == 0 || !std::isfinite(length) || !std::isfinite(p.offset)) {
            return std::nullopt;
        }
        for (auto& coordinate : p.normal) {
            coordinate /= length;
        }
        p.offset /= length;
    }
    return planes;
}

template <typename Space>
inline bool viewerBoundsMayBeVisible(const Transform<ClipSpace, Space>& clipFromBounds,
                                     const DirectionVector& minimum, const DirectionVector& maximum) {
    const auto frustum = directionClipPlanes(clipFromBounds);
    if (!frustum) {
        return true;
    }
    // Keep touches and tiny numerical errors on the visible side of the test.
    constexpr double epsilonMetres = 0.00001;
    const DirectionVector centre{(minimum[0] + maximum[0]) / 2, (minimum[1] + maximum[1]) / 2,
                                 (minimum[2] + maximum[2]) / 2};
    const auto contains = [](const DirectionPlane& p, const DirectionVector& v) {
        return dot(p.normal, v) + p.offset >= -epsilonMetres;
    };
    for (const auto& p : *frustum) {
        const DirectionVector furthest{p.normal[0] >= 0 ? maximum[0] : minimum[0],
                                       p.normal[1] >= 0 ? maximum[1] : minimum[1],
                                       p.normal[2] >= 0 ? maximum[2] : minimum[2]};
        if (!contains(p, furthest)) {
            return false;
        }
    }
    if (std::all_of(frustum->begin(), frustum->end(), [&](const auto& p) { return contains(p, centre); })) {
        return true;
    }

    // A bounded intersection has a vertex where three independent boundary planes meet.
    // The common frustum-face test alone cannot resolve separation at edges and corners.
    std::array<DirectionPlane, 12> planes{};
    std::copy(frustum->begin(), frustum->end(), planes.begin());
    for (int axis = 0; axis < 3; ++axis) {
        planes[6 + 2 * axis].normal[axis] = 1;
        planes[6 + 2 * axis].offset = -minimum[axis];
        planes[7 + 2 * axis].normal[axis] = -1;
        planes[7 + 2 * axis].offset = maximum[axis];
    }
    for (std::size_t i = 0; i + 2 < planes.size(); ++i) {
        const auto& a = planes[i];
        for (std::size_t j = i + 1; j + 1 < planes.size(); ++j) {
            const auto& b = planes[j];
            const auto aCrossB = cross(a.normal, b.normal);
            for (std::size_t k = j + 1; k < planes.size(); ++k) {
                const auto& c = planes[k];
                const double determinant = dot(aCrossB, c.normal);
                if (std::abs(determinant) <= 1e-12) {
                    continue;
                }
                const auto bCrossC = cross(b.normal, c.normal);
                const auto cCrossA = cross(c.normal, a.normal);
                DirectionVector point{};
                for (int axis = 0; axis < 3; ++axis) {
                    point[axis] = -(a.offset * bCrossC[axis] + b.offset * cCrossA[axis] +
                                    c.offset * aCrossB[axis]) / determinant;
                }
                if (std::all_of(planes.begin(), planes.end(), [&](const auto& p) { return contains(p, point); })) {
                    return true;
                }
            }
        }
    }
    return false;
}

}  // namespace detail

inline std::optional<Transform<HeadSpace, DirectionArrowSpace>> viewerDirectionArrow(
    const std::array<Transform<ClipSpace, LocalSpace>, 2>& clipFromLocal,
    const Transform<LocalSpace, HeadSpace>& localFromHead,
    const Transform<LocalSpace, VolumeSpace>& localFromVolume, const std::array<float, 4>& volumeExtentMetres,
    const Transform<LocalSpace, TableSpace>& localFromTable, const TableDraw& table) {
    const detail::DirectionVector halfExtent{volumeExtentMetres[0] / 2.0, volumeExtentMetres[1] / 2.0,
                                             volumeExtentMetres[2] / 2.0};
    const detail::DirectionVector volumeMinimum{-halfExtent[0], -halfExtent[1], -halfExtent[2]};
    const detail::DirectionVector tableMinimum{table.minimum[0], table.minimum[1], table.minimum[2]};
    const detail::DirectionVector tableMaximum{table.maximum[0], table.maximum[1], table.maximum[2]};
    for (const auto& view : clipFromLocal) {
        if (detail::viewerBoundsMayBeVisible(multiply(view, localFromVolume), volumeMinimum, halfExtent) ||
            (table.minimum[3] != 0 && detail::viewerBoundsMayBeVisible(multiply(view, localFromTable),
                                                                     tableMinimum, tableMaximum))) {
            return std::nullopt;
        }
    }

    const auto headFromVolume = multiply(inverseRigid(localFromHead), localFromVolume);
    const double x = headFromVolume.matrix[12], y = headFromVolume.matrix[13], z = headFromVolume.matrix[14];
    // Use bearing and elevation so a target behind the user points toward the turn.
    // Directly forward or backward, a horizontal turn has no preferred side.
    const double bearing = std::atan2(x == 0 ? 0.0 : x, -z);
    const double elevation = std::atan2(y, std::hypot(x, z));
    const double length = std::hypot(bearing, elevation);
    if (!std::isfinite(length)) {
        return std::nullopt;
    }
    const double right = length > 0 ? bearing / length : 1;
    const double up = length > 0 ? elevation / length : 0;

    // Find the end of the ray in the inset shared view at a fixed head distance.
    constexpr double arrowZ = -0.65;
    constexpr double viewInset = 0.91;
    double enter = 0;
    double exit = std::numeric_limits<double>::infinity();
    for (const auto& view : clipFromLocal) {
        const auto planes = detail::directionClipPlanes(multiply(view, localFromHead), viewInset);
        if (!planes) {
            return std::nullopt;
        }
        for (const auto& p : *planes) {
            const double intercept = p.normal[2] * arrowZ + p.offset - directionArrowRadiusMetres;
            const double slope = p.normal[0] * right + p.normal[1] * up;
            if (slope < 0) {
                exit = std::min(exit, -intercept / slope);
            } else if (slope > 0) {
                enter = std::max(enter, -intercept / slope);
            } else if (intercept < 0) {
                return std::nullopt;
            }
        }
    }
    if (!std::isfinite(exit) || exit < enter) {
        return std::nullopt;
    }
    const float dx = static_cast<float>(right), dy = static_cast<float>(up);
    return Transform<HeadSpace, DirectionArrowSpace>{{
        dx, dy, 0, 0, -dy, dx, 0, 0, 0, 0, 1, 0,
        static_cast<float>(right * exit), static_cast<float>(up * exit), static_cast<float>(arrowZ), 1,
    }};
}

}  // namespace dicomnav::xr
