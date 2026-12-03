#pragma once

#include "dicom_series.hpp"
#include "transform.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <vector>

namespace dicomnav::xr {

struct VolumeSpace {};
struct TableSpace {};

// std140 layout. XYZ bounds are in table metres and minimum.w enables the cuboid.
struct TableDraw {
    Transform<TableSpace, VolumeSpace> tableFromVolume{};
    std::array<float, 4> minimum{};
    std::array<float, 4> maximum{};
};
static_assert(sizeof(TableDraw) == 96);

inline constexpr int defaultTableClearanceMm = 5;
inline constexpr double millimetresPerMetre = 1000.0;
inline constexpr float viewerFootDistanceMetres = 0.60f;
inline constexpr float viewerTableTopBelowEyeMetres = 0.50f;
inline constexpr float viewerDefaultZoom = 1.0f;
inline constexpr float viewerMinimumZoom = 0.5f;
inline constexpr float viewerMaximumZoom = 2.0f;

struct ViewerTableInput {
    float moveX = 0.0f;
    float moveY = 0.0f;
    float yawX = 0.0f;
    float zoomY = 0.0f;
    bool heightModifier = false;
};

inline Transform<LocalSpace, TableSpace> viewerDisplayTable(
    Transform<LocalSpace, TableSpace> localFromTable, float zoom) {
    // Scale the basis about the table origin without translating the pivot.
    for (std::size_t column = 0; column < 3; ++column) {
        for (std::size_t row = 0; row < 3; ++row) {
            localFromTable.matrix[4 * column + row] *= zoom;
        }
    }
    return localFromTable;
}

namespace detail {

inline float viewerInputSeconds(std::chrono::duration<float> framePeriod) {
    constexpr auto maxFramePeriod = std::chrono::duration<float>{0.05f};
    if (!std::isfinite(framePeriod.count()) || framePeriod.count() <= 0) {
        return 0.0f;
    }
    return std::min(framePeriod, maxFramePeriod).count();
}

inline float viewerStickValue(float raw) {
    constexpr float deadZone = 0.2f;
    if (!std::isfinite(raw) || std::abs(raw) <= deadZone) {
        return 0.0f;
    }
    const float magnitude = (std::min(std::abs(raw), 1.0f) - deadZone) / (1.0f - deadZone);
    return std::copysign(magnitude, raw);
}

inline std::optional<std::array<float, 2>> viewerHorizontalBack(const ColumnMajorMatrix& head) {
    std::array back{head[8], head[10]};
    float length = std::hypot(back[0], back[1]);
    // At vertical gaze use the horizontal right axis to recover the heading.
    if (length < 1e-4f) {
        back = {-head[2], head[0]};
        length = std::hypot(back[0], back[1]);
    }
    if (!std::isfinite(length) || length < 1e-4f) {
        return std::nullopt;
    }
    return std::array{back[0] / length, back[1] / length};
}

}  // namespace detail

inline float adjustViewerZoom(float zoom, float zoomY, std::chrono::duration<float> framePeriod) {
    const float step = detail::viewerInputSeconds(framePeriod) * detail::viewerStickValue(zoomY);
    // At full stick deflection, the scale doubles or halves per second.
    return step == 0.0f ? zoom : std::clamp(zoom * std::exp2(step), viewerMinimumZoom, viewerMaximumZoom);
}

inline std::optional<Transform<LocalSpace, TableSpace>> viewerTablePose(
    const Transform<LocalSpace, HeadSpace>& localFromHead, const TableDraw& table,
    const std::array<float, 4>& volumeExtentMetres, float zoom = viewerDefaultZoom) {
    const auto& head = localFromHead.matrix;
    // OpenXR forward is -Z. Project the head's back vector onto the LOCAL horizontal plane.
    const auto back = detail::viewerHorizontalBack(head);
    if (!back || !std::isfinite(zoom) || zoom <= 0 ||
        !std::isfinite(head[12]) || !std::isfinite(head[13]) || !std::isfinite(head[14])) {
        return std::nullopt;
    }
    const auto [backX, backZ] = *back;
    const auto& v = table.tableFromVolume.matrix;
    const bool hasCouch = table.minimum[3] != 0;
    // In table coordinates +Z points towards the foot end and the viewer.
    const float nearestZ = hasCouch ? table.maximum[2] : v[14] +
        0.5f * (std::abs(v[2]) * volumeExtentMetres[0] + std::abs(v[6]) * volumeExtentMetres[1] +
                std::abs(v[10]) * volumeExtentMetres[2]);
    const float referenceY = hasCouch ? table.maximum[1] : v[13];
    const float distanceMetres = zoom * nearestZ + viewerFootDistanceMetres;
    const Transform<LocalSpace, TableSpace> placement{{
        backZ, 0, -backX, 0, 0, 1, 0, 0, backX, 0, backZ, 0,
        head[12] - distanceMetres * backX, head[13] - viewerTableTopBelowEyeMetres - zoom * referenceY,
        head[14] - distanceMetres * backZ, 1,
    }};
    return std::isfinite(placement.matrix[12]) && std::isfinite(placement.matrix[13]) &&
           std::isfinite(placement.matrix[14]) ? std::optional{placement} : std::nullopt;
}

inline bool adjustViewerTable(Transform<LocalSpace, TableSpace>& localFromTable,
                              const Transform<LocalSpace, HeadSpace>& localFromHead, ViewerTableInput input,
                              std::chrono::duration<float> framePeriod) {
    constexpr float metresPerSecond = 0.65f;
    constexpr float radiansPerSecond = std::numbers::pi_v<float> / 3.0f;
    const float seconds = detail::viewerInputSeconds(framePeriod);
    if (seconds == 0.0f) {
        return false;
    }
    const float slide = detail::viewerStickValue(input.moveX);
    const float depthOrHeight = detail::viewerStickValue(input.moveY);
    const float push = input.heightModifier ? 0.0f : depthOrHeight;
    const float lift = input.heightModifier ? depthOrHeight : 0.0f;
    const float turn = detail::viewerStickValue(input.yawX);
    auto& pose = localFromTable.matrix;
    bool moved = false;
    if (slide != 0.0f || push != 0.0f || lift != 0.0f) {
        const auto [backX, backZ] = detail::viewerHorizontalBack(localFromHead.matrix).value_or(
            std::array{pose[8], pose[10]});
        const float step = metresPerSecond * seconds / std::max(1.0f, std::hypot(slide, lift, push));
        const std::array next{pose[12] + (slide * backZ - push * backX) * step,
                              pose[13] + lift * step,
                              pose[14] - (slide * backX + push * backZ) * step};
        if (std::ranges::all_of(next, [](float position) { return std::isfinite(position); })) {
            moved = !std::equal(next.begin(), next.end(), pose.begin() + 12);
            std::copy(next.begin(), next.end(), pose.begin() + 12);
        }
    }

    if (turn != 0.0f) {
        // LOCAL is gravity-aligned. Rebuild the yaw basis to preserve scale through repeated turns.
        const float yaw = std::atan2(pose[8], pose[10]) + turn * radiansPerSecond * seconds;
        const float backX = std::sin(yaw);
        const float backZ = std::cos(yaw);
        pose = {backZ, 0, -backX, 0, 0, 1, 0, 0, backX, 0, backZ, 0, pose[12], pose[13], pose[14], 1};
    }
    return moved || turn != 0.0f;
}

struct TissueBounds {
    dicomnav::DicomLpsMillimeters minimum;
    dicomnav::DicomLpsMillimeters maximum;
};

inline std::optional<TissueBounds> sampleTissueBounds(const dicomnav::DicomVolume& source) {
    const auto [width, height, depth] = source.geometry.dimensions;
    using Index = std::uint32_t;
    if (width == 0 || height == 0 || depth == 0 || source.hu.empty()) {
        return std::nullopt;
    }
    constexpr std::size_t sampleBudget = 1'048'576;
    constexpr std::int16_t minimumTissueHu = -200;
    constexpr std::size_t minimumConnectedSamples = 4;
    Index stride = 1;
    const auto samples = [&stride](Index dimension) { return 1 + (dimension - 1) / stride; };
    while (std::size_t{samples(width)} * samples(height) * samples(depth) > sampleBudget) {
        stride *= 2;
    }
    const Index nx = samples(width), ny = samples(height), nz = samples(depth);
    const Index xy = nx * ny;
    const Index count = xy * nz;
    const auto sourceIndex = [stride](Index sampled, Index dimension) {
        return std::min(sampled * stride + stride / 2, dimension - 1);
    };
    std::vector<std::uint8_t> foreground(count);
    for (Index z = 0; z < nz; ++z) {
        for (Index y = 0; y < ny; ++y) {
            const std::size_t row = (std::size_t{sourceIndex(z, depth)} * height + sourceIndex(y, height)) * width;
            for (Index x = 0; x < nx; ++x) {
                foreground[z * xy + y * nx + x] =
                    source.hu_transform.above_hu(source.hu[row + sourceIndex(x, width)], minimumTissueHu);
            }
        }
    }

    std::optional<TissueBounds> best;
    std::size_t bestSize = minimumConnectedSamples - 1;
    std::vector<Index> connected;
    const auto enqueue = [&](Index i) {
        if (foreground[i]) {
            foreground[i] = 0;
            connected.push_back(i);
        }
    };
    const double inf = std::numeric_limits<double>::infinity();
    for (Index i = 0; i < count; ++i) {
        if (!foreground[i]) {
            continue;
        }
        connected.clear();
        enqueue(i);
        TissueBounds bounds{{inf, inf, inf}, {-inf, -inf, -inf}};
        for (std::size_t cursor = 0; cursor < connected.size(); ++cursor) {
            const auto j = connected[cursor];
            const Index x = j % nx, y = j / nx % ny, z = j / xy;
            const auto [l, p, s] = source.geometry.voxel_center_mm(
                sourceIndex(x, width), sourceIndex(y, height), sourceIndex(z, depth));
            bounds.minimum = {std::min(bounds.minimum.x, l), std::min(bounds.minimum.y, p),
                              std::min(bounds.minimum.z, s)};
            bounds.maximum = {std::max(bounds.maximum.x, l), std::max(bounds.maximum.y, p),
                              std::max(bounds.maximum.z, s)};
            if (x > 0) enqueue(j - 1);
            if (x + 1 < nx) enqueue(j + 1);
            if (y > 0) enqueue(j - nx);
            if (y + 1 < ny) enqueue(j + nx);
            if (z > 0) enqueue(j - xy);
            if (z + 1 < nz) enqueue(j + xy);
        }
        if (connected.size() > bestSize) {
            bestSize = connected.size();
            best = bounds;
        }
    }
    if (best) {
        const auto& [dx, dy, dz] = source.geometry.spacing;
        const auto& x = source.geometry.column_direction;
        const auto& y = source.geometry.row_direction;
        const auto& z = source.geometry.slice_direction;
        const double halfL = 0.5 * (dx * std::abs(x.x) + dy * std::abs(y.x) + dz * std::abs(z.x));
        const double halfP = 0.5 * (dx * std::abs(x.y) + dy * std::abs(y.y) + dz * std::abs(z.y));
        const double halfS = 0.5 * (dx * std::abs(x.z) + dy * std::abs(y.z) + dz * std::abs(z.z));
        best->minimum = {best->minimum.x - halfL, best->minimum.y - halfP, best->minimum.z - halfS};
        best->maximum = {best->maximum.x + halfL, best->maximum.y + halfP, best->maximum.z + halfS};
    }
    return best;
}

inline TableDraw makeViewerTable(const dicomnav::DicomSeriesGeometry& g,
                                 const std::optional<TissueBounds>& bounds, float clearanceMetres) {
    const auto last = g.voxel_center_mm(g.dimensions.x - 1, g.dimensions.y - 1, g.dimensions.z - 1);
    const auto& first = g.first_voxel_center;
    const dicomnav::DicomLpsMillimeters center{0.5 * (first.x + last.x), 0.5 * (first.y + last.y),
                                            0.5 * (first.z + last.z)};
    auto origin = center;
    if (bounds) {
        origin = {0.5 * (bounds->minimum.x + bounds->maximum.x), bounds->maximum.y,
                  0.5 * (bounds->minimum.z + bounds->maximum.z)};
    }
    const auto metres = [](double mm) { return static_cast<float>(mm / millimetresPerMetre); };
    const auto directionInTable = [](dicomnav::DicomLpsDirection d) {
        return std::array{static_cast<float>(d.x), static_cast<float>(-d.y), static_cast<float>(-d.z)};
    };
    const auto x = directionInTable(g.column_direction);
    const auto y = directionInTable(g.row_direction);
    const auto z = directionInTable(g.slice_direction);
    TableDraw draw{.tableFromVolume = {{
        x[0], x[1], x[2], 0, y[0], y[1], y[2], 0, z[0], z[1], z[2], 0,
        metres(center.x - origin.x), -metres(center.y - origin.y), -metres(center.z - origin.z), 1,
    }}};
    if (bounds) {
        const float halfWidth = std::max(0.28f, 0.05f + 0.5f * metres(bounds->maximum.x - bounds->minimum.x));
        const float halfLength = std::max(0.58f, 0.10f + 0.5f * metres(bounds->maximum.z - bounds->minimum.z));
        const float top = -clearanceMetres;
        draw.minimum = {-halfWidth, top - 0.07f, -halfLength, 1.0f};
        draw.maximum = {halfWidth, top, halfLength, 0.0f};
    }
    return draw;
}

}  // namespace dicomnav::xr
