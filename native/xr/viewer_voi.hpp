#pragma once

#include "hybrid_envelope.hpp"
#include "viewer_controllers.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace dicomnav::xr {

struct VoiBounds {
    std::array<float, 4> minimum{};
    std::array<float, 4> maximum{1, 1, 1, 0};
};

struct VoiCenterSpace {};

enum class VoiFrameStyle : int32_t { Idle = 1, Aimed = 2, Held = 3 };

inline std::optional<float> viewerBoundsAimDistance(
    const Transform<VolumeSpace, ViewerAimSpace>& volumeFromAim, const std::array<float, 4>& extentMetres,
    const VoiBounds& box) {
    float enter = 0.0f;
    float exit = viewerAimRangeMetres;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float origin = volumeFromAim.matrix[12 + axis];
        const float direction = -volumeFromAim.matrix[8 + axis];  // OpenXR aim points along -Z.
        const float low = (box.minimum[axis] - 0.5f) * extentMetres[axis];
        const float high = (box.maximum[axis] - 0.5f) * extentMetres[axis];
        if (std::abs(direction) < 1e-6f) {
            if (origin < low || origin > high) {
                return std::nullopt;
            }
            continue;
        }
        const auto [near, far] = std::minmax({(low - origin) / direction, (high - origin) / direction});
        enter = std::max(enter, near);
        exit = std::min(exit, far);
        if (enter > exit) {
            return std::nullopt;
        }
    }
    // Aiming from within the bounds reaches the exit face.
    return enter > 0.0f ? enter : exit;
}

struct ViewerVoi {
    std::array<uint32_t, 3> dimensions;
    std::array<uint32_t, 3> windowSize;
    std::array<float, 3> centerVoxels;

    VoiBounds bounds() const {
        VoiBounds result;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const float size = static_cast<float>(windowSize[axis]);
            const float dimension = static_cast<float>(dimensions[axis]);
            const float first = std::round(centerVoxels[axis] - size / 2.0f);
            result.minimum[axis] = first / dimension;
            result.maximum[axis] = (first + size) / dimension;
        }
        return result;
    }

    Transform<VolumeSpace, VoiCenterSpace> volumeFromCenter(const std::array<float, 4>& extentMetres) const {
        return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0,
                 (centerVoxels[0] / dimensions[0] - 0.5f) * extentMetres[0],
                 (centerVoxels[1] / dimensions[1] - 0.5f) * extentMetres[1],
                 (centerVoxels[2] / dimensions[2] - 0.5f) * extentMetres[2], 1}};
    }

    void placeCenter(const Transform<VolumeSpace, VoiCenterSpace>& center,
                     const std::array<float, 4>& extentMetres) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const float voxels = (center.matrix[12 + axis] / extentMetres[axis] + 0.5f) * dimensions[axis];
            clampCenter(axis, voxels);
        }
    }

    std::optional<float> aimDistance(const Transform<VolumeSpace, ControllerAimSpace>& volumeFromAim,
                                     const std::array<float, 4>& extentMetres) const {
        return viewerBoundsAimDistance(volumeFromAim, extentMetres, bounds());
    }

    void move(const TableDraw& table, const std::array<float, 4>& extentMetres,
              ViewerTableInput input, std::chrono::duration<float> framePeriod) {
        constexpr float metresPerSecond = 0.20f;
        const float distance = detail::viewerInputSeconds(framePeriod) * metresPerSecond;
        const std::array directionInTable{
            detail::viewerStickValue(input.moveX),
            detail::viewerStickValue(input.zoomY),
            -detail::viewerStickValue(input.moveY),
        };
        const auto& basis = table.tableFromVolume.matrix;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            // A table displacement in metres projects onto each DICOM raster axis.
            const float shift = basis[4 * axis] * directionInTable[0] +
                                basis[4 * axis + 1] * directionInTable[1] +
                                basis[4 * axis + 2] * directionInTable[2];
            clampCenter(axis, centerVoxels[axis] + shift * distance * dimensions[axis] / extentMetres[axis]);
        }
    }

private:
    void clampCenter(std::size_t axis, float voxels) {
        const float halfSize = static_cast<float>(windowSize[axis]) / 2.0f;
        centerVoxels[axis] = std::clamp(voxels, halfSize, static_cast<float>(dimensions[axis]) - halfSize);
    }
};

inline constexpr float viewerVoiOnlyZoom = 1.5f;
inline constexpr float viewerVoiOnlyClearanceMetres = 0.30f;
// In table space +Y is anterior and +Z inferior. A quarter turn stands the CT upright.
inline constexpr ViewerRotation viewerVoiUprightRotation{{1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1}};

inline std::optional<Transform<LocalSpace, TableSpace>> viewerVoiTablePose(
    const Transform<LocalSpace, HeadSpace>& localFromHead, const TableDraw& table, const ViewerVoi& window,
    const std::array<float, 4>& extentMetres) {
    const auto& head = localFromHead.matrix;
    const auto back = detail::viewerHorizontalBack(head);
    if (!back) {
        return std::nullopt;
    }
    const auto [backX, backZ] = *back;
    const auto uprightTable = viewerRotatedTable(table, viewerVoiUprightRotation);
    const auto& basis = uprightTable.tableFromVolume.matrix;
    const auto bounds = window.bounds();
    auto volumeFromCenter = window.volumeFromCenter(extentMetres);
    float halfDepthMetres = 0.0f;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        volumeFromCenter.matrix[12 + axis] =
            0.5f * (bounds.minimum[axis] + bounds.maximum[axis] - 1.0f) * extentMetres[axis];
        halfDepthMetres += 0.5f * (bounds.maximum[axis] - bounds.minimum[axis]) * extentMetres[axis] *
                           std::abs(basis[4 * axis + 2]);
    }
    const float distance = viewerVoiOnlyClearanceMetres + viewerVoiOnlyZoom * halfDepthMetres;
    Transform<LocalSpace, TableSpace> pose{{
        backZ, 0, -backX, 0, 0, 1, 0, 0, backX, 0, backZ, 0,
        0, 0, 0, 1,
    }};
    const auto centerOffset = multiply(viewerDisplayTable(pose, viewerVoiOnlyZoom),
                                       multiply(uprightTable.tableFromVolume, volumeFromCenter)).matrix;
    pose.matrix[12] = head[12] - distance * backX - centerOffset[12];
    pose.matrix[13] = head[13] - centerOffset[13];
    pose.matrix[14] = head[14] - distance * backZ - centerOffset[14];
    return std::ranges::all_of(pose.matrix, [](float value) { return std::isfinite(value); })
        ? std::optional{pose} : std::nullopt;
}

class ViewerVoiGrab {
public:
    VoiFrameStyle update(ViewerVoi& window, const ViewerControllerInputs& inputs,
                         const Transform<LocalSpace, VolumeSpace>& localFromVolume,
                         const Transform<VolumeSpace, LocalSpace>& volumeFromLocal,
                         const std::array<float, 4>& extentMetres) {
        std::array<bool, 2> pressed{};
        for (std::size_t hand = 0; hand < inputs.size(); ++hand) {
            const auto& input = inputs[hand];
            if (!input.grip || !input.squeeze || !std::isfinite(*input.squeeze)) {
                armed_[hand] = false;
            } else if (*input.squeeze <= viewerReleaseThreshold) {
                armed_[hand] = true;
            } else if (*input.squeeze >= viewerGrabThreshold) {
                pressed[hand] = std::exchange(armed_[hand], false);
            }
        }

        const bool wasHeld = held_.has_value();
        if (held_) {
            const auto& input = inputs[held_->hand];
            if (input.grip && input.squeeze && std::isfinite(*input.squeeze) &&
                *input.squeeze > viewerReleaseThreshold) {
                const auto localFromCenter = multiply(*input.grip, held_->gripFromCenter);
                window.placeCenter(multiply(volumeFromLocal, localFromCenter), extentMetres);
                return VoiFrameStyle::Held;
            }
            held_.reset();
        }

        auto style = VoiFrameStyle::Idle;
        for (std::size_t hand = 0; hand < inputs.size(); ++hand) {
            const auto& input = inputs[hand];
            if ((!armed_[hand] && !pressed[hand]) || !input.aim ||
                !window.aimDistance(multiply(volumeFromLocal, *input.aim), extentMetres)) {
                continue;
            }
            if (!wasHeld && pressed[hand]) {
                const auto localFromCenter = multiply(localFromVolume, window.volumeFromCenter(extentMetres));
                held_ = HeldVoi{hand, multiply(inverseRigid(*input.grip), localFromCenter)};
                return VoiFrameStyle::Held;
            }
            style = VoiFrameStyle::Aimed;
        }
        return style;
    }

private:
    struct HeldVoi {
        std::size_t hand;
        Transform<ControllerGripSpace, VoiCenterSpace> gripFromCenter;
    };

    std::array<bool, 2> armed_{};
    std::optional<HeldVoi> held_;
};

inline ViewerVoi makeViewerVoi(dicomnav::Extent3u dimensions, const std::array<float, 4>& extentMetres) {
    constexpr float sizeMetres = 0.12f;
    // This initial view covers the middle branch of the synthetic hybrid fixture.
    constexpr std::array initialCenter{0.36f, 0.55f, 0.60f};
    ViewerVoi window{.dimensions = {dimensions.x, dimensions.y, dimensions.z}};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float dimension = static_cast<float>(window.dimensions[axis]);
        const float size = std::clamp(std::round(sizeMetres * dimension / extentMetres[axis]),
                                      1.0f, dimension);
        window.windowSize[axis] = static_cast<uint32_t>(size);
        window.centerVoxels[axis] = std::clamp(initialCenter[axis] * dimension, size / 2.0f,
                                             dimension - size / 2.0f);
    }
    return window;
}

inline std::array<float, 3> envelopePointInVolume(dicomnav::DicomLpsMillimeters point,
                                                 const dicomnav::DicomSeriesGeometry& geometry,
                                                 const std::optional<HybridSourceCrop>& crop = {}) {
    const auto& first = geometry.first_voxel_center;
    const auto last = geometry.voxel_center_mm(geometry.dimensions.x - 1, geometry.dimensions.y - 1,
                                                geometry.dimensions.z - 1);
    const auto dx = point.x - 0.5 * (first.x + last.x);
    const auto dy = point.y - 0.5 * (first.y + last.y);
    const auto dz = point.z - 0.5 * (first.z + last.z);
    const std::array directions{geometry.column_direction, geometry.row_direction, geometry.slice_direction};
    const auto& [sx, sy, sz] = geometry.spacing;
    const std::array spacing{sx, sy, sz};
    const auto [width, height, depth] = geometry.dimensions;
    const std::array dimensions{width, height, depth};
    const auto [nx, ny, nz] = crop ? crop->sourceDimensions : geometry.dimensions;
    const auto [x, y, z] = crop ? crop->firstVoxel : dicomnav::Extent3u{};
    const auto [rx, ry, rz] = crop && crop->retainedDimensions ? *crop->retainedDimensions : geometry.dimensions;
    const std::array sourceDimensions{nx, ny, nz};
    const std::array firstIndex{x, y, z};
    const std::array retainedDimensions{rx, ry, rz};
    std::array<float, 3> metres{};
    for (std::size_t axis = 0; axis < metres.size(); ++axis) {
        if (firstIndex[axis] >= sourceDimensions[axis] || retainedDimensions[axis] == 0 ||
            retainedDimensions[axis] > sourceDimensions[axis] - firstIndex[axis]) {
            throw std::runtime_error("The hybrid crop extends outside the source DICOM lattice.");
        }
        const auto& direction = directions[axis];
        const double mm = direction.x * dx + direction.y * dy + direction.z * dz;
        const double sourceSpacing = spacing[axis] * dimensions[axis] / retainedDimensions[axis];
        const double center = firstIndex[axis] + 0.5 * retainedDimensions[axis];
        const double lower = -center * sourceSpacing;
        const double upper = (sourceDimensions[axis] - center) * sourceSpacing;
        if (!std::isfinite(mm) || mm < lower - 0.001 || mm > upper + 0.001 ||
            std::abs(mm / millimetresPerMetre) > std::numeric_limits<float>::max()) {
            throw std::runtime_error("The hybrid envelope extends outside the DICOM lattice.");
        }
        metres[axis] = static_cast<float>(mm / millimetresPerMetre);
    }
    return metres;
}

}  // namespace dicomnav::xr
