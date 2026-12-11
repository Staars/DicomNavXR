#pragma once

#include "viewer_table.hpp"

#include <utility>

namespace dicomnav::xr {

struct ViewerAimSpace {};
using ControllerAimSpace = ViewerAimSpace;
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

enum class ViewerButton : std::size_t {
    Reset, VoiOnly, Skin, Vessels, Move, Hide, Picker, OpenHud, SwitchView,
    PlaceOnTable, ReverseOnTable, ConfirmOnTable, ManualPlacement, ToggleSpeed, Quit
};

struct ViewerButtonBounds {
    float centerX;
    float width;
    float top;
    float bottom;
};

inline constexpr std::array viewerButtons{
    ViewerButtonBounds{-0.300f, 0.180f, 0.132f, 0.060f},
    ViewerButtonBounds{-0.054f, 0.288f, 0.132f, 0.060f},
    ViewerButtonBounds{ 0.246f, 0.288f, 0.132f, 0.060f},
    ViewerButtonBounds{ 0.000f, 0.328f, 0.051f, 0.003f},
    ViewerButtonBounds{-0.290f, 0.200f, -0.014f, -0.086f},
    ViewerButtonBounds{ 0.290f, 0.200f, -0.014f, -0.086f},
    ViewerButtonBounds{ 0.000f, 0.330f, -0.186f, -0.258f},
    ViewerButtonBounds{ 0.325f, 0.208f, 0.080f, 0.008f},
    ViewerButtonBounds{ 0.315f, 0.220f, -0.186f, -0.258f},
    ViewerButtonBounds{},
    ViewerButtonBounds{},
    ViewerButtonBounds{},
    ViewerButtonBounds{},
    ViewerButtonBounds{ 0.000f, 0.245f, -0.274f, -0.346f},
    ViewerButtonBounds{-0.315f, 0.180f, -0.186f, -0.258f},
};
static_assert(viewerButtons.size() == static_cast<std::size_t>(ViewerButton::Quit) + 1);
inline constexpr float viewerButtonsZ = -0.8f;

struct ViewerButtonHit {
    ViewerButton button;
    float distanceMetres;
};

struct ViewerHud {
    bool visible = true;
    bool hands = false;
    bool volumePlaced = false;
    bool skinAvailable = false;
    bool voiAvailable = false;
    bool pickerAvailable = false;
    bool menuHandleVisible = false;
    bool meshView = false;
    bool canSwitchView = false;
    bool canPlaceOnTable = false;
    bool choosingTable = false;
    bool canConfirmTable = false;
    bool attachedToTable = false;
    bool canToggleSpeed = false;

    bool shows(ViewerButton button) const {
        if (choosingTable && button != ViewerButton::Quit) {
            return false;
        }
        if (!visible) {
            return hands && menuHandleVisible && button == ViewerButton::OpenHud;
        }
        switch (button) {
            case ViewerButton::Quit: return true;
            case ViewerButton::OpenHud: return false;
            case ViewerButton::Picker: return hands && pickerAvailable && !meshView;
            case ViewerButton::SwitchView: return canSwitchView;
            case ViewerButton::ToggleSpeed: return canToggleSpeed;
            case ViewerButton::Hide: return hands && volumePlaced;
            case ViewerButton::Reset: return volumePlaced && !choosingTable && !attachedToTable;
            case ViewerButton::VoiOnly: return volumePlaced && voiAvailable && !meshView &&
                                               !choosingTable && !attachedToTable;
            case ViewerButton::Skin: return volumePlaced && skinAvailable && !meshView;
            case ViewerButton::Vessels: return hands && volumePlaced && !meshView;
            case ViewerButton::Move: return hands && volumePlaced && !choosingTable && !attachedToTable;
            case ViewerButton::PlaceOnTable:
            case ViewerButton::ReverseOnTable:
            case ViewerButton::ConfirmOnTable:
            case ViewerButton::ManualPlacement:
                return false;  // Wrist menu only.
        }
        return false;
    }
};

template <typename PanelSpace>
inline std::optional<ViewerButtonHit> viewerPanelButtonHit(
    const Transform<PanelSpace, ViewerAimSpace>& panelFromAim, float panelZ,
    const std::array<ViewerButtonBounds, viewerButtons.size()>& buttons, const auto& shows) {
    const auto& aim = panelFromAim.matrix;
    if (aim[10] <= 0.0f) {
        return std::nullopt;
    }
    const float distance = (aim[14] - panelZ) / aim[10];
    if (distance < 0.0f || distance > viewerAimRangeMetres) {
        return std::nullopt;
    }
    const float y = aim[13] - distance * aim[9];
    const float x = aim[12] - distance * aim[8];
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        const auto button = static_cast<ViewerButton>(index);
        const auto bounds = buttons[index];
        if (shows(button) && y >= bounds.bottom && y <= bounds.top &&
            std::abs(x - bounds.centerX) <= bounds.width / 2.0f) {
            return ViewerButtonHit{button, distance};
        }
    }
    return std::nullopt;
}

inline std::optional<ViewerButtonHit> viewerButtonHit(
    const Transform<HeadSpace, ViewerAimSpace>& headFromAim, const ViewerHud& hud) {
    return viewerPanelButtonHit(headFromAim, viewerButtonsZ, viewerButtons,
                               [&hud](ViewerButton button) { return hud.shows(button); });
}

inline std::optional<ViewerButtonHit> viewerButtonHit(
    const Transform<HeadSpace, ViewerAimSpace>& headFromAim, bool skinAvailable, bool voiAvailable) {
    return viewerButtonHit(headFromAim, {.volumePlaced = true, .skinAvailable = skinAvailable,
                                        .voiAvailable = voiAvailable});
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

class ViewerRotationGrab {
public:
    bool update(const ColumnMajorMatrix& rightGrip, const ColumnMajorMatrix& leftGrip,
                const Transform<LocalSpace, TableSpace>& localFromTable,
                ViewerRotation& rotation) {
        auto tableFromLocal = inverseRigid(localFromTable);
        std::fill_n(tableFromLocal.matrix.begin() + 12, 3, 0.0f);
        std::array x{rightGrip[12] - leftGrip[12], rightGrip[13] - leftGrip[13], rightGrip[14] - leftGrip[14]};
        if (!normalize(x, 0.02f)) {
            *this = {};
            return false;
        }
        const auto along = [&](std::size_t axis) {
            return x[0] * rightGrip[4 * axis] + x[1] * rightGrip[4 * axis + 1] + x[2] * rightGrip[4 * axis + 2];
        };
        // Keep the initial axis for the entire gesture.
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
            return false;
        }
        const std::array z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
        const Transform<LocalSpace, GrabSpace> localFromGrab{{x[0], x[1], x[2], 0, y[0], y[1], y[2], 0,
                                                            z[0], z[1], z[2], 0, 0, 0, 0, 1}};
        const auto tableFromGrab = multiply(tableFromLocal, localFromGrab);
        if (!start_) {
            start_ = Start{inverseRigid(tableFromGrab), rotation, axis};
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

    bool active() const { return start_.has_value(); }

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

    std::optional<Start> start_;
};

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
            rotationGrab_ = {};
        }
        if (right <= viewerReleaseThreshold && left <= viewerReleaseThreshold) {
            armed_ = true;
        }
        if (!rotationGrab_.active() && !(armed_ && right >= viewerGrabThreshold && left >= viewerGrabThreshold)) {
            return false;
        }
        armed_ = false;
        rotationGrab_.update(inputs[0].grip->matrix, inputs[1].grip->matrix, localFromTable, rotation);
        return true;
    }

private:
    bool armed_ = false;
    ViewerRotationGrab rotationGrab_;
};

}  // namespace dicomnav::xr
