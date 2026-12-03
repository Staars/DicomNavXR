#pragma once

#include "viewer_voi.hpp"

namespace dicomnav::xr {

struct HandPalmSpace {};
struct WristMenuSpace {};

struct ViewerHandInput {
    bool active = false;
    std::optional<bool> pinching;
    std::optional<Transform<LocalSpace, ViewerAimSpace>> aim;
    std::optional<Transform<LocalSpace, HandPalmSpace>> palm;
    std::optional<std::array<float, 3>> wristInLocalMetres;
    std::array<bool, 3> otherPinches{};  // Middle, ring, little.

    bool open() const {
        return pinching && !*pinching && std::ranges::find(otherPinches, true) == otherPinches.end();
    }
};

using ViewerHandInputs = std::array<ViewerHandInput, 2>;

enum class HandVesselPreset : std::size_t { Low = 1, Medium, High, Shaded };

struct ViewerHandTarget {
    std::optional<ViewerButtonHit> button;
    std::optional<float> voiDistance;
    std::optional<float> volumeDistance;
};

struct ViewerHandScene {
    Transform<LocalSpace, TableSpace>& localFromTable;
    ViewerRotation& rotation;
    float& zoom;
    const Transform<LocalSpace, VolumeSpace>& localFromVolume;
    const Transform<VolumeSpace, LocalSpace>& volumeFromLocal;
    const std::array<float, 4>& extentMetres;
    ViewerVoi* voi;
    bool vesselPresets = true;
};

struct ViewerHandUpdate {
    std::optional<ViewerButton> button;
    VoiFrameStyle voiFrameStyle = VoiFrameStyle::Idle;
    bool placementChanged = false;
    std::optional<HandVesselPreset> vesselPreset;
};

class ViewerHandInteraction {
public:
    ViewerHandUpdate update(const ViewerHandInputs& hands, const std::array<ViewerHandTarget, 2>& targets,
                            ViewerHandScene* scene, bool wristMenuVisible = false) {
        if (wristMenuVisible != wristMenuVisible_) {
            releasePinches();
            wristMenuVisible_ = wristMenuVisible;
        }
        std::array<bool, 2> pressed{};
        std::optional<HandVesselPreset> vesselPreset;
        for (std::size_t hand = 0; hand < hands.size(); ++hand) {
            const auto& input = hands[hand];
            if (!input.aim || !input.pinching) {
                armed_[hand] = false;
            } else if (input.open()) {
                armed_[hand] = true;
            } else if (std::exchange(armed_[hand], false)) {
                const auto otherCount = std::ranges::count(input.otherPinches, true);
                pressed[hand] = *input.pinching && otherCount == 0;
                if (scene && scene->vesselPresets && !vesselPreset && !*input.pinching && otherCount == 1) {
                    if (input.otherPinches[0]) {
                        vesselPreset = HandVesselPreset::Low;
                    } else if (input.otherPinches[1]) {
                        vesselPreset = HandVesselPreset::Medium;
                    } else {
                        vesselPreset = hand == 0 ? HandVesselPreset::High : HandVesselPreset::Shaded;
                    }
                }
            }
        }

        if (wristMenuVisible) {
            return pressed[0] && targets[0].button ? ViewerHandUpdate{.button = targets[0].button->button}
                                                   : ViewerHandUpdate{};
        }
        const auto holding = [&hands](std::size_t hand) {
            return hands[hand].palm && hands[hand].pinching.value_or(false);
        };
        if (sceneGrab_) {
            if (scene && holding(0) && holding(1) &&
                updateSceneGrab(*scene, hands[0].palm->matrix, hands[1].palm->matrix)) {
                return {.voiFrameStyle = VoiFrameStyle::Held, .placementChanged = true};
            }
            endGrab();
            return {};
        }
        if (grab_ && (!scene || !holding(grab_->hand))) {
            endGrab();
            return {};
        }
        if (!grab_) {
            for (std::size_t hand = 0; hand < pressed.size(); ++hand) {
                if (pressed[hand] && targets[hand].button) {
                    return {.button = targets[hand].button->button};
                }
            }
        }
        if (!scene) {
            return {};
        }

        for (std::size_t hand = 0; hand < hands.size(); ++hand) {
            if (!holding(hand)) {
                volumePinch_[hand] = false;
            } else if (pressed[hand] && !targets[hand].button && targets[hand].volumeDistance) {
                volumePinch_[hand] = true;
            }
        }
        if (volumePinch_[0] && volumePinch_[1]) {
            if (!updateSceneGrab(*scene, hands[0].palm->matrix, hands[1].palm->matrix)) {
                endGrab();
                return {};
            }
            grab_.reset();
            return {.voiFrameStyle = VoiFrameStyle::Held};
        }
        if (!grab_) {
            for (std::size_t hand = 0; hand < pressed.size(); ++hand) {
                const auto& target = targets[hand];
                const bool canGrab = moveArmed_ ? target.volumeDistance.has_value() :
                    scene->voi && target.voiDistance.has_value();
                if (!target.button && pressed[hand] && holding(hand) && canGrab) {
                    const auto& palm = hands[hand].palm->matrix;
                    const auto start = moveArmed_ ? scene->localFromTable.matrix :
                        multiply(scene->localFromVolume, scene->voi->volumeFromCenter(scene->extentMetres)).matrix;
                    grab_ = Grab{hand, moveArmed_, {palm[12], palm[13], palm[14]}, start};
                    break;
                }
            }
        }
        if (!grab_) {
            if (vesselPreset && !volumePinch_[0] && !volumePinch_[1]) {
                return {.vesselPreset = vesselPreset};
            }
            for (std::size_t hand = 0; hand < hands.size(); ++hand) {
                if (armed_[hand] && !targets[hand].button && targets[hand].voiDistance) {
                    return {.voiFrameStyle = VoiFrameStyle::Aimed};
                }
            }
            return {};
        }

        const auto& palm = hands[grab_->hand].palm->matrix;
        auto moved = grab_->start;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            moved[12 + axis] += palm[12 + axis] - grab_->palmStartMetres[axis];
        }
        if (grab_->moveScene) {
            scene->localFromTable.matrix = moved;
            return {.voiFrameStyle = VoiFrameStyle::Held, .placementChanged = true};
        }

        if (scene->voi) {
            const Transform<LocalSpace, VoiCenterSpace> localFromCenter{moved};
            scene->voi->placeCenter(multiply(scene->volumeFromLocal, localFromCenter), scene->extentMetres);
        }
        return {.voiFrameStyle = VoiFrameStyle::Held};
    }

    void toggleMove() { moveArmed_ = !moveArmed_; }
    bool moveArmed() const { return moveArmed_; }
    bool grabbing() const { return grab_.has_value() || sceneGrab_.has_value(); }

private:
    struct Grab {
        std::size_t hand;
        bool moveScene;
        std::array<float, 3> palmStartMetres;
        ColumnMajorMatrix start;
    };

    struct SceneGrab {
        ViewerRotationGrab rotation;
        std::array<float, 3> midpointMetres;
        std::array<float, 3> tableOriginMetres;
        std::array<float, 3> ctOffsetMetres;
        float distanceMetres;
        float zoom;
    };

    bool updateSceneGrab(ViewerHandScene& scene, const ColumnMajorMatrix& rightPalm,
                         const ColumnMajorMatrix& leftPalm) {
        const float distance = std::hypot(rightPalm[12] - leftPalm[12], rightPalm[13] - leftPalm[13],
                                          rightPalm[14] - leftPalm[14]);
        const std::array midpoint{(rightPalm[12] + leftPalm[12]) * 0.5f,
                                  (rightPalm[13] + leftPalm[13]) * 0.5f,
                                  (rightPalm[14] + leftPalm[14]) * 0.5f};
        if (!sceneGrab_) {
            const auto& table = scene.localFromTable.matrix;
            const auto& volume = scene.localFromVolume.matrix;
            sceneGrab_ = SceneGrab{{}, midpoint, {table[12], table[13], table[14]},
                                  {volume[12] - table[12], volume[13] - table[13], volume[14] - table[14]},
                                  distance, scene.zoom};
            return sceneGrab_->rotation.update(rightPalm, leftPalm, scene.localFromTable, scene.rotation);
        }
        const auto& start = *sceneGrab_;
        if (!sceneGrab_->rotation.update(rightPalm, leftPalm, scene.localFromTable, scene.rotation)) {
            return false;
        }
        scene.zoom = std::clamp(start.zoom * (distance / start.distanceMetres),
                                viewerMinimumZoom, viewerMaximumZoom);
        const float scaleChange = 1.0f - scene.zoom / start.zoom;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            // Scaling the table basis also scales its CT offset. Keep the CT centre
            // on the midpoint trajectory, including when zoom reaches a limit.
            scene.localFromTable.matrix[12 + axis] = start.tableOriginMetres[axis] +
                (midpoint[axis] - start.midpointMetres[axis]) + scaleChange * start.ctOffsetMetres[axis];
        }
        return true;
    }

    void releasePinches() {
        grab_.reset();
        sceneGrab_.reset();
        volumePinch_ = {};
        armed_ = {};
    }

    void endGrab() {
        releasePinches();
        moveArmed_ = false;
    }

    std::array<bool, 2> armed_{};
    std::array<bool, 2> volumePinch_{};
    std::optional<Grab> grab_;
    std::optional<SceneGrab> sceneGrab_;
    bool moveArmed_ = false;
    bool wristMenuVisible_ = false;
};

class ViewerHandMenuGesture {
public:
    bool update(const ViewerHandInputs& hands, std::chrono::nanoseconds displayTime) {
        using namespace std::chrono_literals;
        for (std::size_t hand = 0; hand < hands.size(); ++hand) {
            const auto& input = hands[hand];
            auto& roll = rolls_[hand];
            if (!input.palm || !input.open()) {
                roll = {};
                continue;
            }
            // OpenXR palm +Y points toward the back of the hand.
            const float palmUp = -input.palm->matrix[5];
            if (palmUp < 0.45f) {
                roll = {.ready = true};
            } else if (palmUp >= 0.8f && roll.ready) {
                if (!roll.turnedAt) {
                    roll.turnedAt = displayTime;
                } else if (displayTime - *roll.turnedAt >= 350ms) {
                    showUntil_ = displayTime + 4s;
                    roll = {};
                }
            } else {
                roll.turnedAt.reset();
            }
        }
        return showUntil_ && displayTime < *showUntil_;
    }

private:
    struct Roll {
        bool ready = false;
        std::optional<std::chrono::nanoseconds> turnedAt;
    };

    std::array<Roll, 2> rolls_{};
    std::optional<std::chrono::nanoseconds> showUntil_;
};

inline constexpr float viewerWristMenuZ = 0.0f;
inline constexpr std::array<ViewerButtonBounds, viewerButtons.size()> viewerWristButtons{
    ViewerButtonBounds{-0.126f, 0.118f,  0.110f,  0.072f},  // Reset
    ViewerButtonBounds{ 0.000f, 0.118f,  0.066f,  0.028f},  // VOI only
    ViewerButtonBounds{-0.126f, 0.118f,  0.066f,  0.028f},  // Skin
    ViewerButtonBounds{ 0.000f, 0.118f,  0.022f, -0.016f},  // HU
    ViewerButtonBounds{ 0.126f, 0.118f,  0.066f,  0.028f},  // Move
    ViewerButtonBounds{-0.126f, 0.118f,  0.022f, -0.016f},  // Zoom out
    ViewerButtonBounds{ 0.126f, 0.118f,  0.022f, -0.016f},  // Zoom in
    ViewerButtonBounds{ 0.126f, 0.118f,  0.110f,  0.072f},  // Hide HUD
    ViewerButtonBounds{-0.126f, 0.118f, -0.022f, -0.060f},  // Rotate X
    ViewerButtonBounds{ 0.000f, 0.118f, -0.022f, -0.060f},  // Rotate Y
    ViewerButtonBounds{ 0.126f, 0.118f, -0.022f, -0.060f},  // Rotate Z
    ViewerButtonBounds{ 0.000f, 0.118f,  0.110f,  0.072f},  // Picker
    ViewerButtonBounds{ 0.126f, 0.118f,  0.110f,  0.072f},  // Open HUD
    ViewerButtonBounds{ 0.000f, 0.118f, -0.066f, -0.104f},  // Switch view
};

inline bool viewerWristShows(const ViewerHud& hud, ViewerButton button) {
    if (button == ViewerButton::Hide || button == ViewerButton::OpenHud) {
        return button == (hud.visible ? ViewerButton::Hide : ViewerButton::OpenHud);
    }
    auto options = hud;
    options.visible = true;
    return options.shows(button);
}

inline std::optional<ViewerButtonHit> viewerWristButtonHit(
    const Transform<WristMenuSpace, ViewerAimSpace>& menuFromAim, const ViewerHud& hud) {
    return viewerPanelButtonHit(menuFromAim, viewerWristMenuZ, viewerWristButtons,
                               [&hud](ViewerButton button) { return viewerWristShows(hud, button); });
}

class ViewerWristMenuGesture {
public:
    std::optional<Transform<LocalSpace, WristMenuSpace>> update(
        const ViewerHandInput& left, const Transform<LocalSpace, HeadSpace>& localFromHead,
        std::chrono::nanoseconds displayTime, bool grabbing) {
        using namespace std::chrono_literals;
        // OpenXR palm +Y points toward the back of the hand.
        if (grabbing || !left.open() || !left.palm || !left.wristInLocalMetres ||
            -left.palm->matrix[5] < (visible_ ? 0.6f : 0.8f)) {
            *this = {};
            return std::nullopt;
        }
        if (!turnedAt_) {
            turnedAt_ = displayTime;
        }
        if (displayTime - *turnedAt_ < 350ms) {
            return std::nullopt;
        }

        auto origin = *left.wristInLocalMetres;
        origin[1] += 0.085f;  // Place the panel above the wrist in gravity-aligned LOCAL.
        const auto& head = localFromHead.matrix;
        std::array back{head[12] - origin[0], head[13] - origin[1], head[14] - origin[2]};
        const float distance = std::hypot(back[0], back[1], back[2]);
        const float heading = std::hypot(back[0], back[2]);
        if (!std::isfinite(distance) || heading < 1e-4f) {
            *this = {};
            return std::nullopt;
        }
        const std::array right{back[2] / heading, 0.0f, -back[0] / heading};
        for (auto& coordinate : back) {
            coordinate /= distance;
        }
        const std::array up{back[1] * right[2], back[2] * right[0] - back[0] * right[2], -back[1] * right[0]};
        visible_ = true;
        return Transform<LocalSpace, WristMenuSpace>{{
            right[0], right[1], right[2], 0, up[0], up[1], up[2], 0,
            back[0], back[1], back[2], 0, origin[0], origin[1], origin[2], 1,
        }};
    }

private:
    std::optional<std::chrono::nanoseconds> turnedAt_;
    bool visible_ = false;
};

inline ViewerRotation viewerHandRotationStep(const TableDraw& table, const ViewerRotation& rotation,
                                             std::size_t axis) {
    constexpr float radians = std::numbers::pi_v<float> / 12;
    const auto& basis = table.tableFromVolume.matrix;
    const std::array direction{basis[axis * 4], basis[axis * 4 + 1], basis[axis * 4 + 2]};
    const float length = std::hypot(direction[0], direction[1], direction[2]);
    const float x = direction[0] / length, y = direction[1] / length, z = direction[2] / length;
    const float c = std::cos(radians), s = std::sin(radians), t = 1 - c;
    const ViewerRotation step{{
        c + t * x * x, t * x * y + s * z, t * x * z - s * y, 0,
        t * x * y - s * z, c + t * y * y, t * y * z + s * x, 0,
        t * x * z + s * y, t * y * z - s * x, c + t * z * z, 0,
        0, 0, 0, 1,
    }};
    // Post-multiply so the step uses the current CT raster axis.
    return multiply(rotation, step);
}

}  // namespace dicomnav::xr
