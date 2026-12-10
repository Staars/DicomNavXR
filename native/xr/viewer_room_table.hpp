#pragma once

#include "viewer_controllers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>

namespace dicomnav::xr {

// Meta's bounded 2D coordinates are in the anchor's XY plane, with +Z normal.
struct RoomTableSpace {};

struct RoomTableBounds {
    std::array<float, 2> minimum;
    std::array<float, 2> maximum;

    bool valid() const {
        return std::isfinite(minimum[0]) && std::isfinite(minimum[1]) &&
               std::isfinite(maximum[0]) && std::isfinite(maximum[1]) &&
               minimum[0] < maximum[0] && minimum[1] < maximum[1];
    }

    bool contains(float x, float y) const {
        return x >= minimum[0] && x <= maximum[0] && y >= minimum[1] && y <= maximum[1];
    }
};

struct RoomTable {
    std::size_t id;
    Transform<LocalSpace, RoomTableSpace> localFromSurface;
    RoomTableBounds bounds;
};

enum class RoomTableStatus {
    Unsupported, Idle, Permission, PermissionDenied, Loading, NoRoom, RoomUnclear, NoTables, Failed,
    TableUntracked, Ready
};

struct RoomTableFootprint {
    float width;
    float length;
};

struct RoomTablePreview {
    Transform<LocalSpace, TableSpace> localFromTable;
    Transform<RoomTableSpace, TableSpace> surfaceFromTable;
    float width;
    float length;
    bool overhang;
};

// Treat the boundary as ambiguous. The point and vertices share the floor's XY frame.
inline bool roomFloorContains(std::span<const std::array<float, 2>> vertices, float x, float y) {
    bool inside = false;
    if (vertices.size() < 3 || !std::isfinite(x) || !std::isfinite(y)) {
        return inside;
    }
    constexpr double edgeToleranceMetres = 0.0001;
    for (std::size_t i = 0, j = vertices.size() - 1; i < vertices.size(); j = i++) {
        const auto [ax, ay] = vertices[j];
        const auto [bx, by] = vertices[i];
        const double dx = double{bx} - ax, dy = double{by} - ay;
        const double px = double{x} - ax, py = double{y} - ay;
        const double length = std::hypot(dx, dy);
        const double projection = px * dx + py * dy;
        if (length > 0 && std::abs(dx * py - dy * px) <= edgeToleranceMetres * length &&
            projection >= 0 && projection <= length * length) {
            return false;
        }
        if ((ay > y) != (by > y) && px < (py * dx / dy)) {
            inside = !inside;
        }
    }
    return inside;
}

inline std::optional<float> roomTableAimDistance(
    const RoomTable& table, const Transform<LocalSpace, ViewerAimSpace>& localFromAim) {
    const auto aim = multiply(inverseRigid(table.localFromSurface), localFromAim).matrix;
    if (!table.bounds.valid() || aim[10] <= 0.0f || aim[14] <= 0.0f) {
        return std::nullopt;
    }
    const float distance = aim[14] / aim[10];
    if (distance > viewerAimRangeMetres ||
        !table.bounds.contains(aim[12] - aim[8] * distance, aim[13] - aim[9] * distance)) {
        return std::nullopt;
    }
    return distance;
}

inline RoomTablePreview roomTablePreview(const RoomTable& table,
                                         const Transform<LocalSpace, HeadSpace>& localFromHead,
                                         float supportY, RoomTableFootprint footprint,
                                         bool reversed, float zoom) {
    const auto& [minimum, maximum] = table.bounds;
    const float xSpan = maximum[0] - minimum[0], ySpan = maximum[1] - minimum[1];
    const float x = std::midpoint(minimum[0], maximum[0]), y = std::midpoint(minimum[1], maximum[1]);
    const bool lengthInX = xSpan >= ySpan;
    const auto head = multiply(inverseRigid(table.localFromSurface), localFromHead).matrix;
    // Viewer +Z is the foot end. +Y follows the tabletop normal. Choose the nearer end
    // when the user selects the table, then keep the orientation in the anchor's frame.
    const float sign = ((lengthInX ? head[12] >= x : head[13] >= y) != reversed) ? 1.0f : -1.0f;
    const Transform<RoomTableSpace, TableSpace> surfaceFromTable{{
        lengthInX ? 0.0f : -sign, lengthInX ? sign : 0.0f, 0, 0,
        0, 0, 1, 0,
        lengthInX ? sign : 0.0f, lengthInX ? 0.0f : sign, 0, 0,
        x, y, -supportY * zoom, 1,
    }};
    const float width = footprint.width * zoom, length = footprint.length * zoom;
    return {multiply(table.localFromSurface, surfaceFromTable), surfaceFromTable, width, length,
            width > std::min(xSpan, ySpan) || length > std::max(xSpan, ySpan)};
}

}  // namespace dicomnav::xr
