#include "viewer_hands.hpp"

#include <iostream>

namespace {

using namespace dicomnav::xr;
using namespace std::chrono_literals;

template <typename To, typename From>
Transform<To, From> translation(float x, float y, float z) {
    return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1}};
}

bool near(float actual, float expected) {
    return std::abs(actual - expected) < 1e-5f;
}

ViewerHandInput handAt(float x, float y, float z, bool pinching = false) {
    return {
        .active = true,
        .pinching = pinching,
        .aim = translation<LocalSpace, ViewerAimSpace>(x, y, z),
        .palm = translation<LocalSpace, HandPalmSpace>(x, y, z),
    };
}

struct TestScene {
    std::array<float, 4> extent{0.4f, 0.4f, 0.4f, 0};
    Transform<LocalSpace, TableSpace> localFromTable = translation<LocalSpace, TableSpace>(0, 0, -0.8f);
    Transform<LocalSpace, VolumeSpace> localFromVolume = translation<LocalSpace, VolumeSpace>(0, 0, -0.8f);
    Transform<VolumeSpace, LocalSpace> volumeFromLocal = inverseRigid(localFromVolume);
    ViewerRotation rotation = viewerDefaultRotation;
    float zoom = viewerDefaultZoom;
    ViewerVoi voi{{100, 100, 100}, {30, 30, 30}, {50, 50, 50}};
    ViewerHandScene scene{localFromTable, rotation, zoom, localFromVolume, volumeFromLocal, extent, &voi};

    ViewerHandTarget target(const ViewerHandInput& hand, const ViewerHud& hud = {.visible = false}) {
        if (!hand.aim) {
            return {};
        }
        const auto headFromLocal = translation<HeadSpace, LocalSpace>(0, 0, 0);
        if (const auto button = viewerButtonHit(multiply(headFromLocal, *hand.aim), hud)) {
            return {.button = button};
        }
        const auto volumeFromAim = multiply(volumeFromLocal, *hand.aim);
        return {
            .voiDistance = scene.voi ? voi.aimDistance(volumeFromAim, extent) : std::nullopt,
            .volumeDistance = viewerBoundsAimDistance(volumeFromAim, extent, {}),
        };
    }

    ViewerHandUpdate update(ViewerHandInteraction& interaction, const ViewerHandInputs& hands) {
        return interaction.update(hands, {target(hands[0]), target(hands[1])}, &scene);
    }
};

bool checkHudCapture() {
    TestScene fixture;
    ViewerHandInteraction interaction;
    ViewerHud hud{.hands = true, .volumePlaced = true, .skinAvailable = true, .voiAvailable = true,
                  .pickerAvailable = true};
    for (const auto& [x, y] : {std::array{-0.127f, -0.05f}, std::array{0.127f, -0.05f},
                                std::array{-0.262f, -0.136f}, std::array{0.0f, -0.136f},
                                std::array{0.262f, -0.136f}}) {
        if (fixture.target(handAt(x, y, -0.35f), hud).button) {
            return false;
        }
    }
    ViewerHandInputs hands{handAt(0, 0.025f, -0.35f), {}};
    const auto frame = [&] {
        return interaction.update(hands, {fixture.target(hands[0], hud), {}}, &fixture.scene);
    };
    if (frame().button) {
        return false;
    }
    hands[0].pinching = true;
    if (frame().button != ViewerButton::Vessels) {
        return false;
    }
    const auto center = fixture.voi.centerVoxels;
    hands[0] = handAt(0.03f, 0, -0.35f, true);
    const auto stillPinching = frame();
    if (stillPinching.voiFrameStyle != VoiFrameStyle::Idle || stillPinching.button ||
        fixture.voi.centerVoxels != center) {
        return false;
    }
    hands[0].pinching = false;
    if (frame().voiFrameStyle != VoiFrameStyle::Aimed) {
        return false;
    }
    hands[0].pinching = true;
    if (frame().voiFrameStyle != VoiFrameStyle::Held) {
        return false;
    }

    const auto picker = handAt(0, -0.21f, -0.35f);
    const auto menu = handAt(0.325f, 0.04f, -0.35f);
    hud.volumePlaced = false;
    const auto startup = fixture.target(picker, hud).button;
    hud.visible = false;
    if (!startup || startup->button != ViewerButton::Picker || fixture.target(picker, hud).button ||
        fixture.target(menu, hud).button) {
        return false;
    }
    hud.menuHandleVisible = true;
    const auto opened = fixture.target(menu, hud).button;
    return opened && opened->button == ViewerButton::OpenHud;
}

bool checkVoiAndRotation() {
    TestScene fixture;
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.025f, 0, -0.35f), handAt(-0.15f, 0, -0.35f)};
    const auto update = [&] { return fixture.update(interaction, hands); };
    if (update().voiFrameStyle != VoiFrameStyle::Aimed) {
        return false;
    }
    hands[0].pinching = true;
    if (update().voiFrameStyle != VoiFrameStyle::Held || fixture.voi.centerVoxels[0] != 50) {
        return false;
    }
    auto& rightPalm = hands[0].palm->matrix;
    rightPalm[0] = rightPalm[10] = -1;
    rightPalm[12] += 0.02f;
    if (update().voiFrameStyle != VoiFrameStyle::Held || !near(fixture.voi.centerVoxels[0], 55)) {
        return false;
    }
    // The second pinch lands on the CT body outside the VOI.
    hands[1].pinching = true;
    const auto movedVoi = fixture.voi.centerVoxels;
    const auto tableBefore = fixture.localFromTable.matrix;
    if (update().placementChanged || fixture.rotation.matrix != viewerDefaultRotation.matrix) {
        return false;
    }
    const float rightX = rightPalm[12];
    rightPalm = {0, -1, 0, 0, -1, 0, 0, 0, 0, 0, -1, 0, 0, rightX, -0.35f, 1};
    auto& leftPalm = hands[1].palm->matrix;
    leftPalm[13] = leftPalm[12];
    leftPalm[12] = 0;
    const auto rotated = update();
    const auto rotatedPose = fixture.rotation.matrix;
    if (!rotated.placementChanged || !near(rotatedPose[1], 1) || !near(rotatedPose[4], -1) ||
        !near(fixture.localFromTable.matrix[12] - tableBefore[12], 0.0525f) ||
        !near(fixture.localFromTable.matrix[13] - tableBefore[13], -0.0525f) ||
        !near(fixture.zoom, 1.0f) || fixture.voi.centerVoxels != movedVoi) {
        return false;
    }
    // A geometrically undefined frame cancels both pinches.
    leftPalm = rightPalm;
    if (update().voiFrameStyle != VoiFrameStyle::Idle) {
        return false;
    }
    leftPalm[12] = -0.15f;
    if (update().placementChanged || fixture.rotation.matrix != rotatedPose ||
        fixture.voi.centerVoxels != movedVoi) {
        return false;
    }
    hands[0].pinching = hands[1].pinching = false;
    update();
    hands[0].pinching = true;
    update();
    rightPalm[12] += 5.0f;
    if (update().voiFrameStyle != VoiFrameStyle::Held || fixture.voi.bounds().maximum[0] != 1) {
        return false;
    }
    const auto edge = fixture.voi.centerVoxels;
    hands[0].palm.reset();
    if (update().voiFrameStyle != VoiFrameStyle::Idle) {
        return false;
    }
    hands[0].palm = translation<LocalSpace, HandPalmSpace>(-0.1f, 0, -0.35f);
    return update().voiFrameStyle == VoiFrameStyle::Idle && fixture.voi.centerVoxels == edge;
}

bool checkMoveAndBodyRotation(bool mesh) {
    TestScene fixture;
    if (mesh) {
        fixture.scene.voi = nullptr;
        fixture.scene.vesselPresets = false;
    }
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), handAt(-0.13f, 0, -0.35f)};
    const auto update = [&] { return fixture.update(interaction, hands); };
    interaction.toggleMove();
    update();
    hands[0].pinching = true;
    if (!update().placementChanged) {
        return false;
    }
    hands[0].palm->matrix[12] += 0.04f;
    hands[0].palm->matrix[13] -= 0.05f;
    hands[0].palm->matrix[14] += 0.06f;
    update();
    const auto pose = fixture.localFromTable.matrix;
    hands[0].pinching = false;
    if (update().placementChanged || interaction.moveArmed() || !near(pose[12], 0.04f) ||
        !near(pose[13], -0.05f) || !near(pose[14], -0.74f)) {
        return false;
    }
    fixture.scene.voi = nullptr;
    update();
    hands[0].pinching = hands[1].pinching = true;
    if (update().placementChanged || !update().placementChanged) {
        return false;
    }
    hands[0].pinching = false;
    return !update().placementChanged && fixture.localFromTable.matrix == pose;
}

bool checkBimanualSceneGrab(bool mesh) {
    TestScene fixture;
    if (mesh) {
        fixture.scene.voi = nullptr;
        fixture.scene.vesselPresets = false;
    }
    ViewerHandInteraction interaction;
    fixture.localFromVolume.matrix[13] = 0.08f;
    fixture.volumeFromLocal = inverseRigid(fixture.localFromVolume);
    ViewerHandInputs hands{handAt(0.13f, 0.08f, -0.35f), handAt(-0.13f, 0.08f, -0.35f)};
    const auto update = [&] { return fixture.update(interaction, hands); };
    const auto placePalms = [&](float right, float left, float y, float z) {
        hands[0].palm = translation<LocalSpace, HandPalmSpace>(right, y, z);
        hands[1].palm = translation<LocalSpace, HandPalmSpace>(left, y, z);
    };
    const auto tableBefore = fixture.localFromTable.matrix;
    const auto voiBefore = fixture.voi.centerVoxels;
    update();
    hands[0].pinching = true;
    if (update().voiFrameStyle != VoiFrameStyle::Idle || interaction.grabbing()) {
        return false;
    }
    hands[1].pinching = true;
    if (update().placementChanged || !interaction.grabbing() || fixture.localFromTable.matrix != tableBefore) {
        return false;
    }
    placePalms(0.195f, -0.195f, 0.10f, -0.30f);
    if (!update().placementChanged || !near(fixture.zoom, 1.5f) ||
        !near(fixture.localFromTable.matrix[12], 0) || !near(fixture.localFromTable.matrix[13], -0.02f) ||
        !near(fixture.localFromTable.matrix[14], -0.75f) ||
        fixture.rotation.matrix != viewerDefaultRotation.matrix || fixture.voi.centerVoxels != voiBefore) {
        return false;
    }
    placePalms(0.54f, -0.46f, 0.10f, -0.30f);
    update();
    if (fixture.zoom != viewerMaximumZoom || !near(fixture.localFromTable.matrix[12], 0.04f) ||
        !near(fixture.localFromTable.matrix[13], -0.06f)) {
        return false;
    }
    placePalms(0.04f, -0.04f, 0.08f, -0.35f);
    update();
    if (fixture.zoom != viewerMinimumZoom || !near(fixture.localFromTable.matrix[13], 0.04f)) {
        return false;
    }
    placePalms(0.13f, -0.13f, 0.08f, -0.35f);
    update();
    if (!near(fixture.zoom, 1.0f) || fixture.localFromTable.matrix != tableBefore) {
        return false;
    }
    if (mesh) {
        hands[0].palm->matrix[13] += 0.04f;
        hands[1].palm->matrix[13] -= 0.04f;
        if (!update().placementChanged || near(fixture.rotation.matrix[1], 0)) {
            return false;
        }
        placePalms(0.13f, -0.13f, 0.08f, -0.35f);
        update();
        if (fixture.rotation.matrix != viewerDefaultRotation.matrix) {
            return false;
        }
    }
    hands[1].palm.reset();
    if (update().placementChanged || interaction.grabbing()) {
        return false;
    }
    placePalms(0.2f, -0.2f, 0.2f, -0.4f);
    return !update().placementChanged && fixture.localFromTable.matrix == tableBefore &&
        near(fixture.zoom, 1.0f) && fixture.voi.centerVoxels == voiBefore;
}

bool checkMenuGesture() {
    ViewerHandMenuGesture gesture;
    ViewerHandInputs hands{handAt(0, 0, -0.35f), {}};
    auto& palm = hands[0].palm->matrix;
    palm[0] = palm[5] = -1;
    if (gesture.update(hands, 0ms) || gesture.update(hands, 900ms)) {
        return false;
    }
    palm[0] = palm[5] = 1;
    gesture.update(hands, 1s);
    palm[0] = palm[5] = -1;
    if (gesture.update(hands, 1100ms) || gesture.update(hands, 1449ms) ||
        !gesture.update(hands, 1450ms)) {
        return false;
    }
    palm[0] = palm[5] = 1;
    hands[0].pinching = true;
    return gesture.update(hands, 5449ms) && !gesture.update(hands, 5450ms);
}

bool checkWristMenu() {
    ViewerWristMenuGesture gesture;
    auto left = handAt(-0.2f, -0.2f, -0.45f);
    left.wristInLocalMetres = std::array{-0.2f, -0.2f, -0.45f};
    const auto head = translation<LocalSpace, HeadSpace>(0, 0, 0);
    if (gesture.update(left, head, 0ms, false)) {
        return false;
    }
    left.palm->matrix[0] = left.palm->matrix[5] = -1;
    if (gesture.update(left, head, 100ms, false) || gesture.update(left, head, 449ms, false)) {
        return false;
    }
    const auto menu = gesture.update(left, head, 450ms, false);
    const auto atMenuDepth = [&left](const ColumnMajorMatrix& pose) {
        const auto [x, y, z] = *left.wristInLocalMetres;
        return near(pose[12] + 0.05f * pose[8], x) && near(pose[13] + 0.05f * pose[9], y + 0.085f) &&
            near(pose[14] + 0.05f * pose[10], z) &&
            near(std::hypot(pose[12], pose[13], pose[14]), std::hypot(x, y + 0.085f, z) + 0.05f);
    };
    if (!menu || !atMenuDepth(menu->matrix)) {
        return false;
    }
    ViewerHud hud{.visible = false, .hands = true, .volumePlaced = true, .skinAvailable = true,
                  .voiAvailable = true, .pickerAvailable = true, .canSwitchView = true};
    for (const auto& [x, y] : {std::array{-0.126f, 0.003f}, std::array{0.126f, 0.003f},
                                std::array{-0.126f, -0.041f}, std::array{0.0f, -0.041f},
                                std::array{0.126f, -0.041f}}) {
        if (viewerWristButtonHit(translation<WristMenuSpace, ViewerAimSpace>(x, y, 0.25f), hud)) {
            return false;
        }
    }
    const auto hit = [&hud, &menu](ViewerButton button) {
        const auto bounds = viewerWristButtons[static_cast<std::size_t>(button)];
        const auto menuFromAim = translation<WristMenuSpace, ViewerAimSpace>(
            bounds.centerX, (bounds.top + bounds.bottom) * 0.5f, 0.25f);
        const auto localFromAim = multiply(*menu, menuFromAim);
        return viewerWristButtonHit(multiply(inverseRigid(*menu), localFromAim), hud);
    };
    for (std::size_t index = 0; index < static_cast<std::size_t>(ViewerButton::PlaceOnTable); ++index) {
        const auto button = static_cast<ViewerButton>(index);
        const auto selection = hit(button);
        const auto expected = button == ViewerButton::Hide ? ViewerButton::OpenHud : button;
        if (!selection || selection->button != expected || !near(selection->distanceMetres, 0.25f)) {
            return false;
        }
    }
    hud.visible = true;
    hud.pickerAvailable = false;
    hud.voiAvailable = false;
    hud.skinAvailable = false;
    const auto hide = hit(ViewerButton::Hide);
    if (!hide || hide->button != ViewerButton::Hide || hit(ViewerButton::Picker) ||
        hit(ViewerButton::Skin) || hit(ViewerButton::VoiOnly)) {
        return false;
    }
    left.wristInLocalMetres->at(0) += 0.1f;
    const auto moved = gesture.update(left, head, 500ms, false);
    if (!moved || !atMenuDepth(moved->matrix) || gesture.update(left, head, 550ms, true) ||
        gesture.update(left, head, 800ms, false)) {
        return false;
    }
    if (!gesture.update(left, head, 1150ms, false)) {
        return false;
    }
    left.wristInLocalMetres.reset();
    if (gesture.update(left, head, 1160ms, false)) {
        return false;
    }

    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.1f, 0, -0.35f), handAt(-0.1f, 0, -0.35f)};
    const std::array rightHit{ViewerHandTarget{.button = ViewerButtonHit{ViewerButton::Reset, 0.2f}},
                              ViewerHandTarget{.button = ViewerButtonHit{ViewerButton::Picker, 0.3f}}};
    interaction.update(hands, rightHit, nullptr);
    hands[0].pinching = true;
    if (interaction.update(hands, rightHit, nullptr, true).button) {
        return false;
    }
    hands[0].pinching = false;
    hands[1].pinching = true;
    if (interaction.update(hands, rightHit, nullptr, true).button) {
        return false;
    }
    hands[0].pinching = true;
    if (interaction.update(hands, rightHit, nullptr, true).button != ViewerButton::Reset ||
        interaction.update(hands, rightHit, nullptr, true).button) {
        return false;
    }
    return !interaction.update(hands, rightHit, nullptr).button;
}

bool checkMiddlePinchShortcuts() {
    TestScene fixture;
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), handAt(-0.13f, 0, -0.35f)};
    const auto update = [&] { return fixture.update(interaction, hands); };
    const auto middlePinch = [&](std::size_t hand, std::optional<ViewerButton> expected) {
        update();
        hands[hand].middlePinching = true;
        const bool matched = update().button == expected;
        const bool repeated = update().button.has_value();
        hands[hand].middlePinching = false;
        return matched && !repeated;
    };
    if (!middlePinch(0, ViewerButton::Vessels) || !middlePinch(0, ViewerButton::Vessels) ||
        !middlePinch(1, std::nullopt)) {
        return false;
    }

    fixture.scene.canSwitchView = true;
    if (!middlePinch(1, ViewerButton::SwitchView) || !middlePinch(0, ViewerButton::Vessels)) {
        return false;
    }
    fixture.scene.vesselPresets = false;
    if (!middlePinch(0, std::nullopt) || !middlePinch(1, ViewerButton::SwitchView)) {
        return false;
    }
    fixture.scene.vesselPresets = true;

    update();
    hands[0].middlePinching = hands[1].middlePinching = true;
    if (update().button != ViewerButton::SwitchView || update().button) {
        return false;
    }
    hands[0].middlePinching = hands[1].middlePinching = false;

    update();
    hands[0].ringPinching = true;
    if (update().button) {
        return false;
    }
    hands[0].middlePinching = true;
    if (update().button) {
        return false;
    }
    hands[0].ringPinching = false;
    if (update().button) {
        return false;
    }
    hands[0].middlePinching = false;
    update();
    hands[0].pinching = hands[0].middlePinching = true;
    if (update().button) {
        return false;
    }
    hands[0].pinching = hands[0].middlePinching = false;

    update();
    hands[0].pinching = true;
    update();
    hands[1].middlePinching = true;
    if (update().button) {
        return false;
    }
    hands[0].pinching = false;
    const auto aim = hands[1].aim;
    hands[1].aim.reset();
    hands[1].middlePinching = false;
    update();
    hands[1].aim = aim;
    hands[1].middlePinching = true;
    if (update().button) {
        return false;
    }
    hands[1].middlePinching = false;

    interaction.update(hands, {}, &fixture.scene, true);
    hands[0].middlePinching = true;
    return !interaction.update(hands, {}, &fixture.scene, true).button && !update().button;
}

bool checkRoomPlacementCapture() {
    ViewerHud hud{.hands = true, .volumePlaced = true, .canPlaceOnTable = true};
    const auto hit = [&hud](ViewerButton button) {
        const auto bounds = viewerWristButtons[static_cast<std::size_t>(button)];
        return viewerWristButtonHit(translation<WristMenuSpace, ViewerAimSpace>(
            bounds.centerX, (bounds.top + bounds.bottom) * 0.5f, 0.25f), hud);
    };
    const auto place = hit(ViewerButton::PlaceOnTable);
    if (hud.shows(ViewerButton::PlaceOnTable) || !place || place->button != ViewerButton::PlaceOnTable) {
        return false;
    }
    hud.choosingTable = true;
    if (viewerWristShows(hud, ViewerButton::ConfirmOnTable) ||
        !viewerWristShows(hud, ViewerButton::ManualPlacement)) {
        return false;
    }
    hud.canConfirmTable = true;
    if (!viewerWristShows(hud, ViewerButton::ConfirmOnTable) ||
        !viewerWristShows(hud, ViewerButton::ReverseOnTable)) {
        return false;
    }

    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), handAt(-0.13f, 0, -0.35f)};
    const std::array roomTargets{ViewerHandTarget{.roomTableDistance = 0.75f}, ViewerHandTarget{}};
    interaction.update(hands, roomTargets, nullptr);
    hands[0].pinching = true;
    if (!interaction.update(hands, roomTargets, nullptr).roomTableSelected ||
        interaction.update(hands, roomTargets, nullptr).roomTableSelected) {
        return false;
    }
    const std::array confirmTargets{
        ViewerHandTarget{.button = ViewerButtonHit{ViewerButton::ConfirmOnTable, 0.3f}}, ViewerHandTarget{}};
    if (interaction.update(hands, confirmTargets, nullptr, true).button) {
        return false;
    }
    hands[0].pinching = false;
    interaction.update(hands, confirmTargets, nullptr, true);
    hands[0].pinching = true;
    return interaction.update(hands, confirmTargets, nullptr, true).button == ViewerButton::ConfirmOnTable &&
        !interaction.update(hands, confirmTargets, nullptr, true).button;
}

bool checkLittlePinchShortcuts() {
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), handAt(-0.13f, 0, -0.35f)};
    for (auto& hand : hands) {
        hand.aim.reset();
    }
    const auto update = [&](bool hud, bool skin) {
        const auto shortcuts = interaction.updateShortcuts(hands);
        return shortcuts.toggleHud == hud && shortcuts.toggleSkin == skin && !shortcuts.togglePassthrough;
    };
    hands[0].littlePinching = true;
    if (!update(false, false)) {
        return false;
    }
    hands[0].littlePinching = false;
    if (!update(false, false)) {
        return false;
    }
    hands[0].littlePinching = true;
    if (!update(true, false) || !update(false, false)) {
        return false;
    }
    hands[0].littlePinching = false;
    if (!update(false, false)) {
        return false;
    }
    hands[0].littlePinching = hands[1].littlePinching = true;
    if (!update(true, true) || !update(false, false)) {
        return false;
    }
    hands[1].littlePinching = false;
    update(false, false);
    hands[1].ringPinching = hands[1].littlePinching = true;
    if (!update(false, false)) {
        return false;
    }
    hands[1].ringPinching = false;
    if (!update(false, false)) {
        return false;
    }
    hands[1].littlePinching = false;
    update(false, false);
    const auto palm = std::exchange(hands[1].palm, std::nullopt);
    update(false, false);
    hands[1].palm = palm;
    hands[1].littlePinching = true;
    if (!update(false, false)) {
        return false;
    }
    hands[1].littlePinching = false;
    update(false, false);
    hands[1].littlePinching = true;
    return update(false, true);
}

bool checkPassthroughPinchShortcut() {
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), handAt(-0.13f, 0, -0.35f)};
    hands[1].aim.reset();
    const auto update = [&](bool toggle) {
        const auto shortcuts = interaction.updateShortcuts(hands);
        return shortcuts.togglePassthrough == toggle && !shortcuts.toggleHud && !shortcuts.toggleSkin;
    };

    hands[1].ringPinching = true;
    if (!update(false)) {
        return false;
    }
    hands[1].ringPinching = false;
    update(false);
    hands[0].ringPinching = true;
    if (!update(false)) {
        return false;
    }
    hands[0].ringPinching = false;
    update(false);
    hands[0].littlePinching = true;
    hands[1].ringPinching = true;
    if (!update(true) || !update(false)) {
        return false;
    }
    hands[0].littlePinching = false;
    hands[1].ringPinching = false;
    update(false);
    hands[1].ringPinching = true;
    if (!update(true) || !update(false)) {
        return false;
    }

    hands[1].ringPinching = false;
    update(false);
    hands[1].ringPinching = hands[1].middlePinching = true;
    if (!update(false)) {
        return false;
    }
    hands[1].middlePinching = false;
    if (!update(false)) {
        return false;
    }
    hands[1].ringPinching = false;
    update(false);
    hands[1].ringPinching = true;
    hands[1].pinching = true;
    if (!update(false)) {
        return false;
    }
    hands[1].ringPinching = false;
    hands[1].pinching = false;
    update(false);
    const auto palm = std::exchange(hands[1].palm, std::nullopt);
    update(false);
    hands[1].palm = palm;
    hands[1].ringPinching = true;
    return update(false);
}

bool checkQuitHud() {
    const ViewerHud handsHud{.hands = true};
    const ViewerHud controllerHud{};
    const auto box = viewerButtons[static_cast<std::size_t>(ViewerButton::Quit)];
    ViewerHandInputs hands{handAt(box.centerX, (box.top + box.bottom) / 2, -0.4f), {}};
    const Transform<HeadSpace, ViewerAimSpace> headFromAim{hands[0].aim->matrix};
    const auto handHit = viewerButtonHit(headFromAim, handsHud);
    const auto controllerHit = viewerButtonHit(headFromAim, controllerHud);
    if (!handHit || handHit->button != ViewerButton::Quit ||
        !controllerHit || controllerHit->button != ViewerButton::Quit ||
        viewerWristShows(handsHud, ViewerButton::Quit) ||
        viewerButtonHit(headFromAim, ViewerHud{.visible = false, .hands = true})) {
        return false;
    }

    ViewerHandInteraction interaction;
    const std::array<ViewerHandTarget, 2> targets{{{.button = handHit}, {}}};
    if (interaction.update(hands, targets, nullptr).button) {
        return false;
    }
    hands[0].pinching = true;
    if (interaction.update(hands, targets, nullptr).button != ViewerButton::Quit ||
        interaction.update(hands, targets, nullptr).button) {
        return false;
    }

    ViewerButtonTrigger trigger;
    return !trigger.update(0.0f, controllerHit) &&
           trigger.update(1.0f, controllerHit) == ViewerButton::Quit &&
           !trigger.update(1.0f, controllerHit);
}

bool checkMeshControls() {
    const ViewerHud hud{.hands = true, .volumePlaced = true, .skinAvailable = true, .voiAvailable = true,
                        .pickerAvailable = true, .meshView = true, .canSwitchView = true};
    for (const auto button : {ViewerButton::VoiOnly, ViewerButton::Skin, ViewerButton::Vessels,
                              ViewerButton::Picker}) {
        if (hud.shows(button) || viewerWristShows(hud, button)) {
            return false;
        }
    }
    for (const auto button : {ViewerButton::SwitchView, ViewerButton::Move, ViewerButton::Reset}) {
        if (!hud.shows(button) || !viewerWristShows(hud, button)) {
            return false;
        }
    }
    TestScene fixture;
    fixture.scene.voi = nullptr;
    fixture.scene.vesselPresets = false;
    ViewerHandInteraction interaction;
    ViewerHandInputs hands{handAt(0.13f, 0, -0.35f), {}};
    const auto switchBounds = viewerButtons[static_cast<std::size_t>(ViewerButton::SwitchView)];
    hands[0] = handAt(switchBounds.centerX, (switchBounds.top + switchBounds.bottom) / 2, -0.35f);
    const auto click = [&] {
        return interaction.update(hands, {fixture.target(hands[0], hud), {}}, &fixture.scene);
    };
    click();
    hands[0].pinching = true;
    return click().button == ViewerButton::SwitchView && !click().button;
}

bool checkSpeedButton() {
    constexpr auto speed = ViewerButton::ToggleSpeed;
    constexpr auto index = static_cast<std::size_t>(speed);
    const auto mainBounds = viewerButtons[index];
    const auto wristBounds = viewerWristButtons[index];
    const auto headFromAim = translation<HeadSpace, ViewerAimSpace>(
        mainBounds.centerX, (mainBounds.top + mainBounds.bottom) / 2, -0.4f);
    const auto menuFromAim = translation<WristMenuSpace, ViewerAimSpace>(
        wristBounds.centerX, (wristBounds.top + wristBounds.bottom) / 2, 0.25f);
    for (const bool meshView : {false, true}) {
        ViewerHud hud{.hands = true, .volumePlaced = true, .meshView = meshView, .canToggleSpeed = true};
        const auto mainHit = viewerButtonHit(headFromAim, hud);
        const auto wristHit = viewerWristButtonHit(menuFromAim, hud);
        if (!mainHit || mainHit->button != speed || !wristHit || wristHit->button != speed) {
            return false;
        }
        hud.visible = false;
        if (viewerButtonHit(headFromAim, hud)) {
            return false;
        }
        hud.visible = true;
        hud.canToggleSpeed = false;
        if (viewerButtonHit(headFromAim, hud) || viewerWristButtonHit(menuFromAim, hud)) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main() {
    if (!checkHudCapture()) {
        std::cerr << "Hand HUD hit or pinch capture failed\n";
        return 1;
    }
    if (!checkVoiAndRotation()) {
        std::cerr << "VOI spread, rotation or tracking cancellation failed\n";
        return 1;
    }
    if (!checkMoveAndBodyRotation(false)) {
        std::cerr << "Scene translation or CT-body rotation failed\n";
        return 1;
    }
    if (!checkBimanualSceneGrab(false)) {
        std::cerr << "Bimanual zoom, midpoint or tracking cancellation failed\n";
        return 1;
    }
    if (!checkMenuGesture()) {
        std::cerr << "Hidden HUD handle gesture failed\n";
        return 1;
    }
    if (!checkWristMenu()) {
        std::cerr << "Wrist menu pose, hits or pinch capture failed\n";
        return 1;
    }
    if (!checkRoomPlacementCapture()) {
        std::cerr << "Table selection or wrist confirmation capture failed\n";
        return 1;
    }
    if (!checkMiddlePinchShortcuts()) {
        std::cerr << "Middle-finger pinch routing or capture failed\n";
        return 1;
    }
    if (!checkLittlePinchShortcuts()) {
        std::cerr << "Little-finger pinch routing or capture failed\n";
        return 1;
    }
    if (!checkPassthroughPinchShortcut()) {
        std::cerr << "Passthrough pinch routing or capture failed\n";
        return 1;
    }
    if (!checkQuitHud()) {
        std::cerr << "Quit main HUD visibility or capture failed\n";
        return 1;
    }
    if (!checkMeshControls() || !checkMoveAndBodyRotation(true) || !checkBimanualSceneGrab(true)) {
        std::cerr << "Shared mesh gestures or volume-only control suppression failed\n";
        return 1;
    }
    if (!checkSpeedButton()) {
        std::cerr << "Speed HUD or wrist menu hit test failed\n";
        return 1;
    }
}
