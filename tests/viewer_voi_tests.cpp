#include "hybrid_envelope.hpp"
#include "viewer_voi.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <string>

namespace {

using namespace dicomnav::xr;
using namespace std::chrono_literals;

constexpr dicomnav::DicomSeriesGeometry geometry{
    {112, 88, 128}, {3, 3, 4}, {30, -80, 12.5}, {0, 1, 0}, {-1, 0, 0}, {0, 0, 1},
};
constexpr std::array<float, 4> extent{0.336f, 0.264f, 0.512f, 0.0f};

bool near(float a, float b) {
    return std::abs(a - b) < 1e-5f;
}

bool checkWindow() {
    auto window = makeViewerVoi(geometry.dimensions, extent);
    const auto table = makeViewerTable(geometry, std::nullopt, 0.005f);
    const auto initial = window.bounds();
    if (window.windowSize != std::array<uint32_t, 3>{40, 40, 30} ||
        !near(initial.minimum[0] * 112, 20) || !near(initial.maximum[0] * 112, 60)) {
        return false;
    }
    const auto center = window.volumeFromCenter(extent).matrix;
    const Transform<VolumeSpace, ControllerAimSpace> aimInside{center};
    const auto exit = window.aimDistance(aimInside, extent);
    if (!exit || !near(*exit, 0.0592f)) {
        return false;
    }

    // In this fixture, table X, Y, Z correspond with negative row, column, slice.
    window.move(table, extent, {.moveX = 1, .moveY = 1, .zoomY = 1}, 50ms);
    const auto moved = window.bounds();
    if (!(moved.minimum[0] < initial.minimum[0] && moved.minimum[1] < initial.minimum[1] &&
          moved.minimum[2] > initial.minimum[2])) {
        return false;
    }
    for (int frame = 0; frame < 100; ++frame) {
        window.move(table, extent, {.moveX = 1, .moveY = 1, .zoomY = 1}, 50ms);
    }
    const auto atEdge = window.bounds();
    return atEdge.minimum[0] == 0 && atEdge.minimum[1] == 0 && atEdge.maximum[2] == 1 &&
           near((atEdge.maximum[2] - atEdge.minimum[2]) * 128, 30);
}

template <typename From>
Transform<LocalSpace, From> localPose(float x, float y, float z) {
    return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1}};
}

ViewerControllerInput controllerAt(float x, float y, float z, float squeeze = 0.0f) {
    return {squeeze, localPose<ControllerAimSpace>(x, y, z), localPose<ControllerGripSpace>(x, y, z)};
}

bool checkGrabAndDrop() {
    auto window = makeViewerVoi(geometry.dimensions, extent);
    const auto volume = localPose<VolumeSpace>(0, 0, 0);
    const auto initial = window.centerVoxels;
    const auto center = window.volumeFromCenter(extent).matrix;
    const auto aimed = controllerAt(center[12], center[13], center[14] + 0.20f);
    auto missed = aimed;
    missed.aim->matrix[12] += 0.10f;
    auto facingAway = aimed;
    facingAway.aim->matrix[0] = -1;
    facingAway.aim->matrix[10] = -1;
    ViewerVoiGrab grab;
    ViewerControllerInputs inputs{missed, facingAway};
    const auto update = [&] { return grab.update(window, inputs, volume, inverseRigid(volume), extent); };

    if (update() != VoiFrameStyle::Idle) {
        return false;
    }
    inputs[0].squeeze = 0.9f;
    if (update() != VoiFrameStyle::Idle) {
        return false;
    }
    inputs[0].aim = aimed.aim;
    if (update() != VoiFrameStyle::Idle || window.centerVoxels != initial) {
        return false;
    }
    inputs = {aimed, aimed};
    if (update() != VoiFrameStyle::Aimed) {
        return false;
    }
    inputs[0].squeeze = inputs[1].squeeze = 0.9f;
    if (update() != VoiFrameStyle::Held || window.centerVoxels != initial) {
        return false;
    }

    // Both hands squeezed together. Only the captured hand can move the VOI.
    inputs[0].grip->matrix[12] += 0.012f;
    inputs[0].grip->matrix[13] -= 0.015f;
    inputs[0].grip->matrix[14] += 0.020f;
    inputs[1].grip->matrix[12] -= 0.030f;
    inputs[0].aim.reset();
    inputs[0].squeeze = 0.55f;  // The hysteresis keeps the grab held.
    if (update() != VoiFrameStyle::Held || !near(window.centerVoxels[0], initial[0] + 4) ||
        !near(window.centerVoxels[1], initial[1] - 5) || !near(window.centerVoxels[2], initial[2] + 5)) {
        return false;
    }
    const auto dropped = window.centerVoxels;
    inputs[0].squeeze = 0.4f;
    inputs[0].grip->matrix[12] += 0.1f;
    if (update() != VoiFrameStyle::Idle || window.centerVoxels != dropped) {
        return false;
    }
    inputs[1] = aimed;
    if (update() != VoiFrameStyle::Aimed) {
        return false;
    }
    inputs[1].squeeze = 0.9f;
    if (update() != VoiFrameStyle::Held || window.centerVoxels != dropped) {
        return false;
    }
    inputs[1].grip->matrix[12] -= 0.018f;
    if (update() != VoiFrameStyle::Held || !near(window.centerVoxels[0], dropped[0] - 6)) {
        return false;
    }

    const auto paused = window.centerVoxels;
    inputs[1].grip.reset();
    if (update() != VoiFrameStyle::Idle) {
        return false;
    }
    inputs[1].grip = aimed.grip;
    if (update() != VoiFrameStyle::Idle || window.centerVoxels != paused) {
        return false;
    }
    inputs[1].squeeze = 0.0f;
    if (update() != VoiFrameStyle::Aimed) {
        return false;
    }
    inputs[1].squeeze = 0.9f;
    if (update() != VoiFrameStyle::Held) {
        return false;
    }
    const auto focused = inputs;
    inputs = {};  // Focus lost and all actions inactive.
    if (update() != VoiFrameStyle::Idle) {
        return false;
    }
    inputs = focused;
    inputs[1].grip->matrix[12] += 0.12f;
    return update() == VoiFrameStyle::Idle && window.centerVoxels == paused;
}

bool checkGrabInRotatedZoomedVolume() {
    auto window = makeViewerVoi(geometry.dimensions, extent);
    const auto initial = window.centerVoxels;
    const Transform<LocalSpace, VolumeSpace> volume{{
        0, 0, -2, 0, 0, 2, 0, 0, 2, 0, 0, 0, 0.25f, 0.10f, -1.15f, 1,
    }};
    const Transform<VolumeSpace, LocalSpace> inverse{{
        0, 0, 0.5f, 0, 0, 0.5f, 0, 0, -0.5f, 0, 0, 0, -0.575f, -0.05f, -0.125f, 1,
    }};
    const auto center = multiply(volume, window.volumeFromCenter(extent)).matrix;
    ViewerControllerInputs inputs{controllerAt(center[12], center[13], center[14] + 0.04f)};
    ViewerVoiGrab grab;
    const auto update = [&] { return grab.update(window, inputs, volume, inverse, extent); };
    if (update() != VoiFrameStyle::Aimed) {
        return false;
    }
    inputs[0].squeeze = 1.0f;
    if (update() != VoiFrameStyle::Held || window.centerVoxels != initial) {
        return false;
    }
    // A quarter-turn of the grip around LOCAL X pivots the captured offset.
    auto& grip = inputs[0].grip->matrix;
    grip[5] = grip[10] = 0;
    grip[6] = 1;
    grip[9] = -1;
    if (update() != VoiFrameStyle::Held || !near((window.centerVoxels[0] - initial[0]) * 0.003f, -0.02f) ||
        !near((window.centerVoxels[1] - initial[1]) * 0.003f, 0.02f) || !near(window.centerVoxels[2], initial[2])) {
        return false;
    }
    grip[12] += 2;
    grip[13] -= 2;
    grip[14] += 2;
    const auto style = update();
    const auto bounds = window.bounds();
    return style == VoiFrameStyle::Held && bounds.minimum[0] == 0 && bounds.minimum[1] == 0 &&
           bounds.maximum[2] == 1 && near((bounds.maximum[2] - bounds.minimum[2]) * 128, 30);
}

bool checkViewerButtons() {
    const auto head = localPose<HeadSpace>(0.12f, 0.23f, -0.5f);
    auto aim = localPose<ControllerAimSpace>(head.matrix[12] + viewerButtons[0].centerX,
                                             head.matrix[13] + 0.10f, head.matrix[14] - 0.14f);
    const auto hit = [&](bool skinAvailable = true, bool voiAvailable = true) {
        return viewerButtonHit(multiply(inverseRigid(head), aim), skinAvailable, voiAvailable);
    };
    const auto reset = hit();
    if (!reset || reset->button != ViewerButton::Reset || !near(reset->distanceMetres, 0.66f)) {
        return false;
    }
    aim.matrix[12] = head.matrix[12] + viewerButtons[1].centerX;
    const auto voiOnly = hit(false);
    if (!voiOnly || voiOnly->button != ViewerButton::VoiOnly || hit(true, false)) {
        return false;
    }
    aim.matrix[12] = head.matrix[12] + viewerButtons[2].centerX;
    const auto skin = hit();
    if (!skin || skin->button != ViewerButton::Skin || hit(false)) {
        return false;
    }
    aim.matrix[13] -= 0.10f;
    if (hit()) {
        return false;
    }

    ViewerButtonTrigger trigger;
    if (trigger.update(0.9f, reset) || trigger.update(0.0f, reset) ||
        trigger.update(0.9f, reset) != ViewerButton::Reset || !trigger.captured() ||
        trigger.update(0.9f, skin) || trigger.update(0.55f, {}) || !trigger.captured() ||
        trigger.update(0.3f, skin) || trigger.captured() ||
        trigger.update(0.9f, {}) || trigger.update(0.9f, skin)) {
        return false;
    }
    trigger.update(std::nullopt, skin);
    return !trigger.update(0.9f, voiOnly) && !trigger.update(0.0f, voiOnly) &&
           trigger.update(0.9f, voiOnly) == ViewerButton::VoiOnly;
}

bool checkVoiOnlyPose() {
    auto window = makeViewerVoi(geometry.dimensions, extent);
    window.centerVoxels = {23.7f, 62.3f, 82.4f};
    const auto bounds = window.bounds();
    const auto table = makeViewerTable(geometry, TissueBounds{{-50, -150, -200}, {200, 300, 600}}, 0.005f);
    // The head is yawed 90 degrees and pitched. The VOI follows heading in the horizontal plane.
    const Transform<LocalSpace, HeadSpace> head{{
        0, 0, -1, 0, -0.6f, 0.8f, 0, 0, 0.8f, 0.6f, 0, 0, 3.0f, 1.65f, -2.0f, 1,
    }};
    const auto placedVolume = [&](const ViewerVoi& selection) {
        const auto placement = viewerVoiTablePose(head, table, selection, extent);
        const auto upright = viewerRotatedTable(table, viewerVoiUprightRotation);
        return placement ? std::optional{multiply(viewerDisplayTable(*placement, viewerVoiOnlyZoom),
                                                  upright.tableFromVolume)} : std::nullopt;
    };
    const auto pose = placedVolume(window);
    const auto expectedBasis = std::array{-1.5f, 0.0f, 0.0f, 0.0f,
                                          0.0f, 0.0f, 1.5f, 0.0f,
                                          0.0f, 1.5f, 0.0f, 0.0f};
    if (!pose || !std::equal(expectedBasis.begin(), expectedBasis.end(), pose->matrix.begin(), near) ||
        window.bounds().minimum != bounds.minimum || window.bounds().maximum != bounds.maximum) {
        return false;
    }
    const auto centeredAtClearance = [&](const Transform<LocalSpace, VolumeSpace>& placed, const ViewerVoi& voi) {
        auto frontCenter = voi.volumeFromCenter(extent);
        const auto box = voi.bounds();
        frontCenter.matrix[12] = (box.minimum[0] - 0.5f) * extent[0];
        for (std::size_t axis = 1; axis < 3; ++axis) {
            frontCenter.matrix[12 + axis] = 0.5f * (box.minimum[axis] + box.maximum[axis] - 1.0f) * extent[axis];
        }
        const auto view = multiply(placed, frontCenter).matrix;
        return near(view[12], head.matrix[12] - 0.30f) && near(view[13], head.matrix[13]) &&
               near(view[14], head.matrix[14]);
    };
    if (!centeredAtClearance(*pose, window)) {
        return false;
    }

    // The usual stick movement works in the upright view. A second placement recenters the new selection.
    const auto upright = viewerRotatedTable(table, viewerVoiUprightRotation);
    window.move(upright, extent, {.moveX = 1, .moveY = -1, .zoomY = 1}, 50ms);
    const auto recentered = placedVolume(window);
    return recentered && window.bounds().minimum != bounds.minimum &&
           std::equal(expectedBasis.begin(), expectedBasis.end(), recentered->matrix.begin(), near) &&
           recentered->matrix != pose->matrix && centeredAtClearance(*recentered, window);
}

bool checkVolumeRotation() {
    ViewerVolumeGrab grab;
    ViewerRotation rotation = viewerDefaultRotation;
    const Transform<LocalSpace, TableSpace> localFromTable{{
        0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0.35f, 0, -0.4f, 1,
    }};
    ViewerControllerInputs inputs{controllerAt(0.18f, 0, -0.4f, 0.9f),
                                  controllerAt(-0.18f, 0, -0.4f, 0.9f)};
    const auto update = [&] { return grab.update(inputs, localFromTable, rotation); };
    if (update()) {
        return false;
    }
    inputs[0].squeeze = inputs[1].squeeze = 0.0f;
    if (update()) {
        return false;
    }
    inputs[0].squeeze = 0.9f;
    if (update()) {
        return false;
    }
    inputs[1].squeeze = 0.9f;
    if (!update() || rotation.matrix != viewerDefaultRotation.matrix) {
        return false;
    }
    const auto held = inputs;
    // Both controllers rotate a quarter turn around LOCAL X and translate as a pair.
    constexpr Transform<LocalSpace, LocalSpace> localMotion{{
        1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0.2f, -0.3f, 0.1f, 1,
    }};
    for (auto& input : inputs) {
        input.grip = multiply(localMotion, *input.grip);
        input.squeeze = 0.55f;
    }
    auto orientation = localMotion;
    std::fill_n(orientation.matrix.begin() + 12, 3, 0.0f);
    auto tableOrientation = localFromTable;
    std::fill_n(tableOrientation.matrix.begin() + 12, 3, 0.0f);
    const auto expected = multiply(multiply(inverseRigid(tableOrientation), orientation), tableOrientation);
    if (!update()) {
        return false;
    }
    for (std::size_t element = 0; element < rotation.matrix.size(); ++element) {
        if (!near(rotation.matrix[element], expected.matrix[element])) {
            return false;
        }
    }
    TableDraw base;
    base.minimum[3] = 1.0f;
    base.tableFromVolume.matrix = localPose<VolumeSpace>(0.1f, 0.2f, 0.3f).matrix;
    const auto rotated = viewerRotatedTable(base, rotation);
    if (rotated.minimum[3] != 0.0f || rotated.tableFromVolume.matrix[12] != base.tableFromVolume.matrix[12] ||
        rotated.tableFromVolume.matrix[13] != base.tableFromVolume.matrix[13] ||
        rotated.tableFromVolume.matrix[14] != base.tableFromVolume.matrix[14]) {
        return false;
    }
    inputs = held;
    if (!update() || rotation.matrix != viewerDefaultRotation.matrix ||
        viewerRotatedTable(base, rotation).minimum != base.minimum) {
        return false;
    }

    inputs[0].grip.reset();
    if (update()) {
        return false;
    }
    inputs = held;
    if (update()) {
        return false;
    }
    inputs[0].squeeze = inputs[1].squeeze = 0.0f;
    if (update()) {
        return false;
    }
    inputs = held;
    if (!update()) {
        return false;
    }
    inputs[0].squeeze = 0.4f;
    return !update() && rotation.matrix == viewerDefaultRotation.matrix;
}

bool checkEnvelopePoint() {
    const auto point = envelopePointInVolume(geometry.voxel_center_mm(20, 45, 70), geometry);
    return near(point[0], (20.0f - 55.5f) * 0.003f) &&
           near(point[1], (45.0f - 43.5f) * 0.003f) &&
           near(point[2], (70.0f - 63.5f) * 0.004f);
}

bool checkCropEnvelopePoint() {
    auto cropped = geometry;
    cropped.dimensions = {42, 44, 50};
    cropped.first_voxel_center = geometry.voxel_center_mm(30, 20, 40);
    const HybridSourceCrop source{geometry.dimensions, {30, 20, 40}};
    const auto outsideCrop = geometry.voxel_center_mm(10, 70, 30);
    const auto point = envelopePointInVolume(outsideCrop, cropped, source);
    if (!near(point[0], (10.0f - 50.5f) * 0.003f) ||
        !near(point[1], (70.0f - 41.5f) * 0.003f) ||
        !near(point[2], (30.0f - 64.5f) * 0.004f)) {
        return false;
    }
    try {
        envelopePointInVolume(geometry.voxel_center_mm(112, 70, 30), cropped, source);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

bool checkEnvelopeVisibility() {
    // Test a closed tetrahedron. Its bounding box contains exterior points.
    constexpr HybridEnvelopeSurface::Point a{0, 0, 0}, b{1, 0, 0}, c{0, 1, 0}, d{0, 0, 1};
    constexpr std::array vertices{a, b, c, a, b, d, a, c, d, b, c, d};
    const HybridEnvelopeSurface surface(vertices);
    const auto visibility = [&](HybridEnvelopeSurface::Point point, float zoom = 1.0f) {
        return surface.visibility(vertices, point, zoom);
    };
    if (visibility({0.1f, 0.1f, 0.1f}) != 0.0f || visibility({0.0f, 0.1f, 0.1f}) != 0.0f ||
        visibility({0.9f, 0.9f, 0.9f}) != 1.0f || visibility({-0.25f, 0.3f, 0.3f}) != 1.0f ||
        !near(visibility({-0.08f, 0.3f, 0.3f}), 7.0f / 27.0f) ||
        !near(visibility({-0.12f, 0.3f, 0.3f}), 0.5f) ||
        !near(visibility({-0.06f, 0.3f, 0.3f}, 2.0f), 0.5f)) {
        return false;
    }

    // At a flat cap, the horizontal ray crosses the exact diagonal of two triangles.
    constexpr HybridEnvelopeSurface::Point e{1, 1, 0}, f{1, 0, 1}, g{0, 1, 1}, h{1, 1, 1};
    constexpr std::array box{
        a, b, e, a, e, c, d, f, h, d, h, g, a, b, f, a, f, d,
        c, e, h, c, h, g, a, c, g, a, g, d, b, e, h, b, h, f,
    };
    const HybridEnvelopeSurface capped(box);
    return capped.visibility(box, {0.5f, 0.5f, 0.5f}, 1.0f) == 0.0f &&
           capped.visibility(box, {1.0f, 0.5f, 0.5f}, 1.0f) == 0.0f &&
           near(capped.visibility(box, {1.12f, 0.5f, 0.5f}, 1.0f), 0.5f);
}

bool checkPackage(const std::filesystem::path& directory, unsigned long resolution) {
    const auto envelope = readHybridEnvelope(directory / "envelope.obj");
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(directory / "dicom")) {
        files.push_back(entry.path());
    }
    const auto result = dicomnav::import_dicom_series(files, nullptr, {}, envelope.seriesMatch());
    if (!result.volume) {
        std::cerr << result.diagnostic << '\n';
        return false;
    }
    const auto& fine = result.volume->geometry;
    const auto [width, height, depth] = fine.dimensions;
    const auto [sx, sy, sz] = fine.spacing;
    if (width != geometry.dimensions.x * resolution || height != geometry.dimensions.y * resolution ||
        depth != geometry.dimensions.z * resolution || sx * resolution != geometry.spacing.x ||
        sy * resolution != geometry.spacing.y || sz * resolution != geometry.spacing.z) {
        return false;
    }
    const auto window = makeViewerVoi(fine.dimensions, extent);
    const auto baselineWindow = makeViewerVoi(geometry.dimensions, extent);
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (window.windowSize[axis] != baselineWindow.windowSize[axis] * resolution) {
            return false;
        }
    }
    for (const auto& vertex : envelope.vertices) {
        const auto actual = envelopePointInVolume(vertex, fine);
        const auto expected = envelopePointInVolume(vertex, geometry);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (!near(actual[axis], expected[axis])) {
                return false;
            }
        }
    }
    std::vector<HybridEnvelopeSurface::Point> vertices;
    auto cropped = fine;
    const auto cropStart = static_cast<uint32_t>(4 * resolution);
    const HybridSourceCrop crop{fine.dimensions, {cropStart, cropStart, cropStart}};
    cropped.dimensions = {cropStart, cropStart, cropStart};
    cropped.first_voxel_center = fine.voxel_center_mm(cropStart, cropStart, cropStart);
    std::vector<HybridEnvelopeSurface::Point> croppedVertices;
    for (const auto& triangle : envelope.triangles) {
        for (const auto index : triangle) {
            vertices.push_back(envelopePointInVolume(envelope.vertices[index], fine));
            croppedVertices.push_back(envelopePointInVolume(envelope.vertices[index], cropped, crop));
        }
    }
    const HybridEnvelopeSurface surface(vertices);
    const HybridEnvelopeSurface cropSurface(croppedVertices);
    const auto originalCentre = fine.voxel_center_mm(width / 2, height / 2, depth / 2);
    const auto bodyPointOutsideCrop = envelopePointInVolume(originalCentre, cropped, crop);
    if (surface.visibility(vertices, {0, 0, 0}, 1.0f) != 0.0f ||
        surface.visibility(vertices, {0, 0, 0.5f}, 1.0f) != 1.0f ||
        cropSurface.visibility(croppedVertices, bodyPointOutsideCrop, 1.0f) != 0.0f) {
        return false;
    }
    // Sample the lower middle subvoxel so the terminal branch point is still in view.
    const auto offset = (resolution - 1) / 2;
    const std::size_t sample = 27 * resolution + offset +
                               width * (55 * resolution + offset + height * (79 * resolution + offset));
    return result.volume->hu.at(sample) == 1060 &&
           !dicomnav::import_dicom_series(files, nullptr, {}, {"2.25.0", true}).volume;
}

}  // namespace

int main(int argc, char** argv) {
    if (!checkWindow() || !checkVoiOnlyPose() || !checkEnvelopePoint() || !checkCropEnvelopePoint()) {
        std::cerr << "Hybrid VOI geometry is inconsistent\n";
        return 1;
    }
    if (!checkEnvelopeVisibility()) {
        std::cerr << "Hybrid envelope visibility is inconsistent\n";
        return 1;
    }
    if (!checkGrabAndDrop() || !checkGrabInRotatedZoomedVolume()) {
        std::cerr << "Hybrid VOI grab is inconsistent\n";
        return 1;
    }
    if (!checkViewerButtons() || !checkVolumeRotation()) {
        std::cerr << "Viewer buttons or two-controller rotation are inconsistent\n";
        return 1;
    }
    if (argc >= 2 && !checkPackage(argv[1], argc == 3 ? std::stoul(argv[2]) : 1)) {
        std::cerr << "Synthetic hybrid package did not validate\n";
        return 1;
    }
}
