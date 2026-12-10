#include "dicom_reduction.hpp"
#include "viewer_room_table.hpp"
#include "viewer_table.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>

namespace {

using namespace dicomnav::xr;

bool near(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

bool checkTablePose() {
    // Head yaw points left in LOCAL. Pitch contributes no tilt or offsets.
    const Transform<LocalSpace, HeadSpace> head{{0, 0, -1, 0,
                                               -0.6f, 0.8f, 0, 0,
                                               0.8f, 0.6f, 0, 0,
                                                2.0f, 1.7f, -3.0f, 1}};
    const TableDraw table{.minimum = {-0.28f, -0.077f, -1.18f, 1.0f},
                          .maximum = {0.28f, -0.007f, 1.18f, 0.0f}};
    const std::array<float, 4> extent{1.0f, 0.4f, 2.0f, 0.0f};
    const auto pose = viewerTablePose(head, table, extent);
    if (!pose) {
        return false;
    }
    const auto& m = pose->matrix;
    if (!near(m[2], -1) || !near(m[5], 1) || !near(m[8], 1) || !near(m[9], 0) ||
        !near(m[12] + table.maximum[2], 1.40) || !near(m[13] + table.maximum[1], 1.20) ||
        !near(m[14], -3)) {
        return false;
    }
    auto vertical = head;
    vertical.matrix[8] = vertical.matrix[10] = 0;
    const auto fromVertical = viewerTablePose(vertical, table, extent);
    if (!fromVertical || fromVertical->matrix != m) {
        return false;
    }
    auto moved = head;
    moved.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -1.0f, 1.4f, 3.0f, 1};
    const auto recentered = viewerTablePose(moved, table, extent);
    if (!recentered || !near(recentered->matrix[12], -1.0f) ||
        !near(recentered->matrix[13] + table.maximum[1], 0.90f) ||
        !near(recentered->matrix[14] + table.maximum[2], 2.40f)) {
        return false;
    }

    const TableDraw obliqueVolume{.tableFromVolume = {{0.8f, 0, 0.6f, 0, 0, 1, 0, 0,
                                                       -0.6f, 0, 0.8f, 0, 0, 0.04f, 0.12f, 1}}};
    const auto fallback = viewerTablePose(head, obliqueVolume, extent);
    return fallback && near(fallback->matrix[12], 0.18) && near(fallback->matrix[13], 1.16);
}

bool checkDistanceAdjustment() {
    using namespace std::chrono_literals;
    const Transform<LocalSpace, HeadSpace> head{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1.7f, 0, 1}};
    const Transform<TableSpace, VolumeSpace> tableFromVolume{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}};
    const TableDraw table{.tableFromVolume = tableFromVolume,
                          .minimum = {-0.28f, -0.07f, -0.58f, 1.0f}, .maximum = {0.28f, 0, 0.58f, 0}};
    const std::array<float, 4> extent{0.4f, 0.4f, 1.0f, 0};
    const auto initial = viewerTablePose(head, table, extent);
    if (!initial) {
        return false;
    }
    auto pose = *initial;
    const auto move = [&](float axis, std::chrono::duration<float> period = 10ms) {
        return adjustViewerTable(pose, head, {.moveY = axis}, period);
    };
    if (move(0) || move(0.15f) || move(std::numeric_limits<float>::quiet_NaN()) || move(-1, 0ms) ||
        pose.matrix != initial->matrix || !move(-0.6f) ||
        !near(pose.matrix[14] - initial->matrix[14], 0.00325f)) {
        return false;
    }
    const auto beforeStall = pose;
    if (!move(-1.0f, 2s) || !near(pose.matrix[14] - beforeStall.matrix[14], 0.0325f)) {
        return false;
    }
    for (int frame = 0; frame < 400; ++frame) {
        move(-1.0f);
    }
    const auto pulled = pose;
    auto movedHead = head;
    movedHead.matrix[12] = 1.0f;
    movedHead.matrix[14] = pose.matrix[14];
    if (pose.matrix[14] <= 0.0f ||
        adjustViewerTable(pose, movedHead, {}, 10ms) || pose.matrix != pulled.matrix ||
        !adjustViewerTable(pose, movedHead, {.moveY = -1}, 10ms) ||
        !near(pose.matrix[12], pulled.matrix[12]) || !near(pose.matrix[14] - pulled.matrix[14], 0.0065f)) {
        return false;
    }
    for (int frame = 0; frame < 1200; ++frame) {
        move(1.0f);
    }
    return pose.matrix[14] < -5.0f &&
           std::equal(pose.matrix.begin(), pose.matrix.begin() + 14, initial->matrix.begin());
}

bool checkSlideAndYaw() {
    using namespace std::chrono_literals;
    const Transform<LocalSpace, HeadSpace> forward{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1.7f, 0, 1}};
    const Transform<LocalSpace, HeadSpace> left{{0, 0, -1, 0, -0.6f, 0.8f, 0, 0,
                                                0.8f, 0.6f, 0, 0, 0, 1.7f, 0, 1}};
    const TableDraw table{.tableFromVolume = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.08f, 0.06f, 0.12f, 1}},
                          .minimum = {-0.28f, -0.07f, -0.58f, 1}, .maximum = {0.28f, 0, 0.58f, 0}};
    const std::array<float, 4> extent{0.4f, 0.4f, 0.8f, 0};
    const auto initial = viewerTablePose(left, table, extent);
    if (!initial) {
        return false;
    }
    auto pose = *initial;
    const auto adjust = [&](const Transform<LocalSpace, HeadSpace>& head, ViewerTableInput input,
                            std::chrono::duration<float> period = 10ms) {
        return adjustViewerTable(pose, head, input, period);
    };
    if (adjust(left, {.moveX = 0.15f, .yawX = -0.1f}) || pose.matrix != initial->matrix ||
        !adjust(left, {.moveX = 1}) || !near(pose.matrix[14] - initial->matrix[14], -0.0065f) ||
        !near(pose.matrix[12], initial->matrix[12]) || !near(pose.matrix[13], initial->matrix[13])) {
        return false;
    }
    pose = *initial;
    if (!adjust(left, {.moveX = 1, .moveY = 1, .yawX = 1}, 3s) ||
        !near(std::hypot(pose.matrix[12] - initial->matrix[12], pose.matrix[14] - initial->matrix[14]), 0.0325f) ||
        !(pose.matrix[12] < initial->matrix[12] && pose.matrix[14] < initial->matrix[14]) ||
        !near(pose.matrix[10], -std::sin(std::numbers::pi_v<float> / 60))) {
        return false;
    }

    const auto turned = pose;
    if (adjust(forward, {}) || pose.matrix != turned.matrix || !adjust(forward, {.yawX = -1}, 50ms) ||
        !near(pose.matrix[8], initial->matrix[8]) || !near(pose.matrix[10], initial->matrix[10]) ||
        pose.matrix[12] != turned.matrix[12] || pose.matrix[13] != turned.matrix[13] ||
        pose.matrix[14] != turned.matrix[14]) {
        return false;
    }
    for (int frame = 0; frame < 6000; ++frame) {
        adjust(forward, {.yawX = 1});
    }
    const auto& rotation = pose.matrix;
    const auto volume = multiply(pose, table.tableFromVolume).matrix;
    if (!near(std::hypot(rotation[0], rotation[2]), 1) || !near(std::hypot(rotation[8], rotation[10]), 1) ||
        !near(rotation[0] * rotation[10] - rotation[2] * rotation[8], 1) ||
        !near(std::hypot(volume[12] - rotation[12], volume[14] - rotation[14]), std::hypot(0.08, 0.12))) {
        return false;
    }

    // The modifier sends the vertical right-stick axis to LOCAL Y even after yaw.
    const auto beforeHeight = pose;
    if (!adjust(left, {.moveY = 1, .heightModifier = true}) ||
        !near(pose.matrix[13] - beforeHeight.matrix[13], 0.0065f) ||
        pose.matrix[12] != beforeHeight.matrix[12] || pose.matrix[14] != beforeHeight.matrix[14] ||
        !adjust(left, {.moveY = -1, .heightModifier = true})) {
        return false;
    }
    return pose.matrix == beforeHeight.matrix;
}

bool checkZoom() {
    using namespace std::chrono_literals;
    float zoom = viewerDefaultZoom;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    if (zoom != 1.0f || adjustViewerZoom(zoom, 0.15f, 10ms) != zoom ||
        adjustViewerZoom(zoom, nan, 10ms) != zoom || adjustViewerZoom(zoom, 1, 0ms) != zoom ||
        !near(adjustViewerZoom(zoom, 1, 2s), std::exp2(0.05f))) {
        return false;
    }
    for (int frame = 0; frame < 100; ++frame) {
        zoom = adjustViewerZoom(zoom, 1, 10ms);
    }
    if (std::abs(zoom - 2.0f) > 1e-5f) {
        return false;
    }
    if (adjustViewerZoom(zoom, 1, 50ms) != viewerMaximumZoom) {
        return false;
    }
    for (int frame = 0; frame < 50; ++frame) {
        zoom = adjustViewerZoom(zoom, -1, 50ms);
    }
    if (zoom != viewerMinimumZoom || adjustViewerZoom(zoom, 0, 10ms) != zoom) {
        return false;
    }

    const Transform<LocalSpace, HeadSpace> head{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 1.7f, 0, 1}};
    const TableDraw table{.tableFromVolume = {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.08f, 0.06f, 0.12f, 1}},
                          .minimum = {-0.28f, -0.07f, -0.58f, 1}, .maximum = {0.28f, -0.005f, 0.58f, 0}};
    const std::array<float, 4> extent{0.4f, 0.4f, 0.8f, 0};
    auto placement = viewerTablePose(head, table, extent, zoom);
    if (!placement || !near(-placement->matrix[14] - zoom * table.maximum[2], viewerFootDistanceMetres) ||
        !near(placement->matrix[13] + zoom * table.maximum[1], head.matrix[13] - viewerTableTopBelowEyeMetres)) {
        return false;
    }
    if (!adjustViewerTable(*placement, head, {.moveY = -1}, 10ms) ||
        !near(-placement->matrix[14] - zoom * table.maximum[2], viewerFootDistanceMetres - 0.0065f) ||
        !adjustViewerTable(*placement, head, {.yawX = 1}, 50ms)) {
        return false;
    }

    const auto& pivot = placement->matrix;
    const auto display = viewerDisplayTable(*placement, zoom);
    const auto physicalVolume = multiply(*placement, table.tableFromVolume).matrix;
    const auto displayVolume = multiply(display, table.tableFromVolume).matrix;
    for (std::size_t row = 0; row < 3; ++row) {
        if (display.matrix[12 + row] != pivot[12 + row] ||
            !near(displayVolume[12 + row] - pivot[12 + row],
                  zoom * (physicalVolume[12 + row] - pivot[12 + row]))) {
            return false;
        }
        for (std::size_t column = 0; column < 3; ++column) {
            if (!near(display.matrix[4 * column + row], zoom * pivot[4 * column + row])) {
                return false;
            }
        }
    }
    return near(std::hypot(pivot[8], pivot[10]), 1) &&
           viewerDisplayTable(*placement, viewerDefaultZoom).matrix == pivot;
}

bool checkDicomTable() {
    // Grid columns point A, rows point L, slices point S. Mark an asymmetric
    // body with an isolated denser object farther posterior than its contact.
    const dicomnav::DicomSeriesGeometry geometry{{7, 6, 5}, {6, 8, 10}, {12, 50, -40},
                                              {0, -1, 0}, {1, 0, 0}, {0, 0, 1}};
    dicomnav::DicomVolume volume{geometry, std::vector<int16_t>(7 * 6 * 5, -1000)};
    const auto put = [&](int x, int y, int z, int16_t hu) { volume.hu[(z * 6 + y) * 7 + x] = hu; };
    put(3, 1, 1, 0);
    put(4, 1, 1, 0);
    put(3, 2, 1, 0);
    put(3, 2, 2, 120);
    put(3, 3, 2, 250);
    put(0, 5, 4, 1000);

    const auto bounds = sampleTissueBounds(volume);
    if (!bounds || !near(bounds->maximum.y, 35) || !near(bounds->minimum.x, 16) ||
        !near(bounds->maximum.x, 40) || !near(bounds->minimum.z, -35) ||
        !near(bounds->maximum.z, -15)) {
        return false;
    }
    const auto draw = makeViewerTable(geometry, bounds, 0.007f);
    const auto& m = draw.tableFromVolume.matrix;
    // X = A (up), Y = L (right), Z = S (forward); columns remain right-handed.
    if (!near(m[1], 1) || !near(m[4], 1) || !near(m[10], -1) ||
        !near(m[12], 0.004) || !near(m[13], 0.003) || !near(m[14], -0.005) ||
        !near(draw.maximum[1], -0.007) || !near(draw.minimum[1], -0.077) ||
        draw.minimum[3] != 1.0f) {
        return false;
    }
    const auto reduced = dicomnav::reduce_dicom_volume(volume, 2, dicomnav::DicomReductionFilter::Mean);
    const auto reducedDraw = makeViewerTable(reduced.geometry, bounds, 0.007f);
    for (std::size_t i = 0; i < m.size(); ++i) {
        if (!near(reducedDraw.tableFromVolume.matrix[i], m[i])) {
            return false;
        }
    }
    std::fill(volume.hu.begin(), volume.hu.end(), -1000);
    put(3, 1, 1, 1000);
    put(3, 2, 1, 1000);
    const auto sparseBounds = sampleTissueBounds(volume);
    const auto sparse = makeViewerTable(geometry, sparseBounds, 0.007f);
    return !sparseBounds && sparse.minimum[3] == 0.0f && near(sparse.tableFromVolume.matrix[14], 0);
}

bool checkRoomFloor() {
    const std::array<std::array<float, 2>, 6> floor{{
        {0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3},
    }};
    return roomFloorContains(floor, 0.5f, 2.0f) && roomFloorContains(floor, 1.5f, 0.5f) &&
           !roomFloorContains(floor, 2.0f, 2.0f) && !roomFloorContains(floor, 1.0f, 2.0f) &&
           !roomFloorContains(floor, 0.0f, 0.0f) && !roomFloorContains(floor, -0.5f, 0.5f) &&
           !roomFloorContains(floor, std::numeric_limits<float>::quiet_NaN(), 1.0f);
}

bool checkRoomTable() {
    const RoomTable table{
        .id = 7,
        .localFromSurface = {{1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 2, 0.8f, -3, 1}},
        .bounds = {{-0.7f, -0.9f}, {1.3f, -0.1f}},
    };
    const Transform<LocalSpace, HeadSpace> head{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 4, 1.6f, -2.5f, 1}};
    const TableDraw draw{.maximum = {0, -0.005f, 0, 0}};
    const RoomTableFootprint footprint{0.6f, 1.5f};
    const auto preview = roomTablePreview(table, head, draw.maximum[1], footprint, false, 1.2f);
    const auto reversed = roomTablePreview(table, head, draw.maximum[1], footprint, true, 1.2f);
    const auto oversized = roomTablePreview(table, head, draw.maximum[1], footprint, false, 1.5f);
    const auto& pose = preview.localFromTable.matrix;
    const auto& reverse = reversed.localFromTable.matrix;
    if (preview.overhang || reversed.overhang || !oversized.overhang || !near(oversized.length, 2.25) ||
        !near(preview.width, 0.72) || !near(preview.length, 1.8) ||
        !near(pose[2], -1) || !near(pose[5], 1) || !near(pose[8], 1) ||
        !near(pose[12], 2.3) || !near(pose[13], 0.806) || !near(pose[14], -2.5) ||
        !near(reverse[2], 1) || !near(reverse[5], 1) || !near(reverse[8], -1) ||
        !std::equal(pose.begin() + 12, pose.end(), reverse.begin() + 12)) {
        return false;
    }

    auto moved = table;
    moved.localFromSurface.matrix[12] += 0.1f;
    const auto refreshed = multiply(moved.localFromSurface, preview.surfaceFromTable).matrix;
    if (!near(refreshed[12], pose[12] + 0.1f) || !near(refreshed[8], pose[8])) {
        return false;
    }
    moved.bounds = {{-0.4f, -1.0f}, {0.4f, 1.0f}};
    auto otherHead = head;
    otherHead.matrix[14] = -3.5f;
    const auto alternateAxis = roomTablePreview(moved, otherHead, draw.maximum[1], footprint, false, 1.0f);
    if (!near(alternateAxis.localFromTable.matrix[0], -1) ||
        !near(alternateAxis.localFromTable.matrix[10], -1)) {
        return false;
    }

    auto tilted = table;
    tilted.localFromSurface.matrix = {1, 0, 0, 0, 0, 0.6f, -0.8f, 0,
                                      0, 0.8f, 0.6f, 0, 2, 0.8f, -3, 1};
    constexpr float zoom = 1.6f;
    const auto tiltedPreview = roomTablePreview(tilted, head, draw.maximum[1], footprint, false, zoom);
    const auto surfaceFromDisplay = multiply(inverseRigid(tilted.localFromSurface),
        viewerDisplayTable(tiltedPreview.localFromTable, zoom)).matrix;
    const float couchTop = surfaceFromDisplay[14] + surfaceFromDisplay[6] * draw.maximum[1];
    if (!near(couchTop, 0.0f) || !near(surfaceFromDisplay[14], -zoom * draw.maximum[1])) {
        return false;
    }

    auto aim = Transform<LocalSpace, ViewerAimSpace>{table.localFromSurface.matrix};
    aim.matrix[12] = pose[12];
    aim.matrix[13] = 1.8f;
    aim.matrix[14] = pose[14];
    const auto hit = roomTableAimDistance(table, aim);
    if (!hit || !near(*hit, 1.0)) {
        return false;
    }
    aim.matrix[12] = 3.4f;
    if (roomTableAimDistance(table, aim)) {
        return false;
    }
    aim.matrix[12] = pose[12];
    aim.matrix[13] = 0.7f;
    return !roomTableAimDistance(table, aim);
}

}  // namespace

int main() {
    if (!checkTablePose()) {
        std::cerr << "Invalid yaw-only LOCAL table placement\n";
        return 1;
    }
    if (!checkDistanceAdjustment()) {
        std::cerr << "Invalid viewer distance adjustment or release behavior\n";
        return 1;
    }
    if (!checkSlideAndYaw()) {
        std::cerr << "Invalid lateral movement, yaw or rigid scale\n";
        return 1;
    }
    if (!checkZoom()) {
        std::cerr << "Invalid viewer zoom input, shared transform or movement range\n";
        return 1;
    }
    if (!checkDicomTable()) {
        std::cerr << "Invalid asymmetric DICOM table contact or LPS mapping\n";
        return 1;
    }
    if (!checkRoomFloor() || !checkRoomTable()) {
        std::cerr << "Invalid room floor containment, tabletop aiming or room placement\n";
        return 1;
    }
    return 0;
}
