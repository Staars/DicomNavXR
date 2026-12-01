#pragma once

#include "viewer_table.hpp"

#include <utility>

namespace livernav::xr {

struct ControllerAimSpace {};
struct ControllerGripSpace {};

struct ViewerControllerInput {
    std::optional<float> squeeze;
    std::optional<Transform<LocalSpace, ControllerAimSpace>> aim;
    std::optional<Transform<LocalSpace, ControllerGripSpace>> grip;
    std::optional<float> trigger;
};

using ViewerControllerInputs = std::array<ViewerControllerInput, 2>;

inline constexpr float viewerAimRangeMetres = 3.0f;
inline constexpr float viewerGrabThreshold = 0.65f;
inline constexpr float viewerReleaseThreshold = 0.45f;

enum class ViewerButton : std::size_t { Reset, VoiOnly, Skin };

struct ViewerButtonBounds {
    float centerX;
    float width;
};

inline constexpr std::array viewerButtons{ViewerButtonBounds{-0.300f, 0.18f},
                                          ViewerButtonBounds{-0.054f, 0.288f},
                                          ViewerButtonBounds{0.246f, 0.288f}};
inline constexpr float viewerButtonsTop = 0.132f;
inline constexpr float viewerButtonsBottom = 0.060f;
inline constexpr float viewerButtonsZ = -0.8f;

struct ViewerButtonHit {
    ViewerButton button;
    float distanceMetres;
};

inline bool viewerButtonAvailable(ViewerButton button, bool skinAvailable, bool voiAvailable) {
    return button == ViewerButton::Reset || (button == ViewerButton::VoiOnly && voiAvailable) ||
           (button == ViewerButton::Skin && skinAvailable);
}

inline std::optional<ViewerButtonHit> viewerButtonHit(
    const Transform<HeadSpace, ControllerAimSpace>& headFromAim, bool skinAvailable, bool voiAvailable) {
    const auto& aim = headFromAim.matrix;
    if (aim[10] <= 0.0f) {
        return std::nullopt;
    }
    const float distance = (aim[14] - viewerButtonsZ) / aim[10];
    if (distance < 0.0f || distance > viewerAimRangeMetres) {
        return std::nullopt;
    }
    const float y = aim[13] - distance * aim[9];
    if (y < viewerButtonsBottom || y > viewerButtonsTop) {
        return std::nullopt;
    }
    const float x = aim[12] - distance * aim[8];
    for (std::size_t index = 0; index < viewerButtons.size(); ++index) {
        const auto button = static_cast<ViewerButton>(index);
        const auto bounds = viewerButtons[index];
        if (viewerButtonAvailable(button, skinAvailable, voiAvailable) &&
            std::abs(x - bounds.centerX) <= bounds.width / 2.0f) {
            return ViewerButtonHit{button, distance};
        }
    }
    return std::nullopt;
}

class ViewerButtonTrigger {
public:
    std::optional<ViewerButton> update(std::optional<float> trigger, std::optional<ViewerButtonHit> hit) {
        if (!trigger || !std::isfinite(*trigger)) {
            *this = {};
        } else if (*trigger <= viewerReleaseThreshold) {
            armed_ = true;
            captured_ = false;
        } else if (*trigger >= viewerGrabThreshold && std::exchange(armed_, false) && hit) {
            captured_ = true;
            return hit->button;
        }
        return std::nullopt;
    }

    bool captured() const { return captured_; }

private:
    bool armed_ = false;
    bool captured_ = false;
};

using ViewerRotation = Transform<TableSpace, TableSpace>;
inline constexpr ViewerRotation viewerDefaultRotation{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};

inline TableDraw viewerRotatedTable(TableDraw table, const ViewerRotation& rotation) {
    const auto& base = table.tableFromVolume.matrix;
    auto rotated = multiply(rotation, table.tableFromVolume);
    std::copy_n(base.begin() + 12, 4, rotated.matrix.begin() + 12);
    table.tableFromVolume = rotated;
    if (rotation.matrix != viewerDefaultRotation.matrix) {
        table.minimum[3] = 0.0f;
    }
    return table;
}

class ViewerVolumeGrab {
public:
    bool update(const ViewerControllerInputs& inputs, const Transform<LocalSpace, TableSpace>& localFromTable,
                ViewerRotation& rotation) {
        for (const auto& input : inputs) {
            if (!input.grip || !input.squeeze || !std::isfinite(*input.squeeze)) {
                *this = {};
                return false;
            }
        }
        const float right = *inputs[0].squeeze, left = *inputs[1].squeeze;
        if (right <= viewerReleaseThreshold || left <= viewerReleaseThreshold) {
            start_.reset();
        }
        if (right <= viewerReleaseThreshold && left <= viewerReleaseThreshold) {
            armed_ = true;
        }
        if (!start_ && !(armed_ && right >= viewerGrabThreshold && left >= viewerGrabThreshold)) {
            return false;
        }

        auto tableFromLocal = inverseRigid(localFromTable);
        std::fill_n(tableFromLocal.matrix.begin() + 12, 3, 0.0f);
        const auto& rightGrip = inputs[0].grip->matrix;
        const auto& leftGrip = inputs[1].grip->matrix;
        std::array x{rightGrip[12] - leftGrip[12], rightGrip[13] - leftGrip[13], rightGrip[14] - leftGrip[14]};
        if (!normalize(x, 0.02f)) {
            *this = {};
            return true;
        }
        const auto along = [&](std::size_t axis) {
            return x[0] * rightGrip[4 * axis] + x[1] * rightGrip[4 * axis + 1] + x[2] * rightGrip[4 * axis + 2];
        };
        // Choose the grip axis least aligned with the controller baseline and keep it for the gesture.
        std::size_t axis = start_ ? start_->gripAxis : 0;
        if (!start_) {
            for (std::size_t candidate = 1; candidate < 3; ++candidate) {
                if (std::abs(along(candidate)) < std::abs(along(axis))) {
                    axis = candidate;
                }
            }
        }
        const float projection = along(axis);
        std::array y{rightGrip[4 * axis] - projection * x[0],
                     rightGrip[4 * axis + 1] - projection * x[1],
                     rightGrip[4 * axis + 2] - projection * x[2]};
        if (!normalize(y, 0.05f)) {
            // End the gesture at a singularity so crossing it cannot cause a half turn.
            *this = {};
            return true;
        }
        const std::array z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
        const Transform<LocalSpace, GrabSpace> localFromGrab{{x[0], x[1], x[2], 0, y[0], y[1], y[2], 0,
                                                            z[0], z[1], z[2], 0, 0, 0, 0, 1}};
        const auto tableFromGrab = multiply(tableFromLocal, localFromGrab);
        if (!start_) {
            start_ = Start{inverseRigid(tableFromGrab), rotation, axis};
            armed_ = false;
        } else {
            rotation = multiply(multiply(tableFromGrab, start_->grabFromTable), start_->rotation);
            constexpr float tolerance = 0.00001f;
            const auto& m = rotation.matrix;
            if (std::abs(m[1]) < tolerance && std::abs(m[2]) < tolerance && std::abs(m[4]) < tolerance &&
                std::abs(m[6]) < tolerance && std::abs(m[8]) < tolerance && std::abs(m[9]) < tolerance &&
                m[0] > 0 && m[5] > 0 && m[10] > 0) {
                rotation = viewerDefaultRotation;
            }
        }
        return true;
    }

private:
    struct GrabSpace {};
    struct Start {
        Transform<GrabSpace, TableSpace> grabFromTable;
        ViewerRotation rotation;
        std::size_t gripAxis;
    };

    static bool normalize(std::array<float, 3>& vector, float minimum) {
        const float length = std::hypot(vector[0], vector[1], vector[2]);
        if (!std::isfinite(length) || length < minimum) {
            return false;
        }
        for (auto& coordinate : vector) {
            coordinate /= length;
        }
        return true;
    }

    bool armed_ = false;
    std::optional<Start> start_;
};

}  // namespace livernav::xr
