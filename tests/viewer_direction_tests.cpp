#include "viewer_direction.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

using namespace dicomnav::xr;

namespace {

template <typename To, typename From>
Transform<To, From> translation(float x = 0, float y = 0, float z = 0) {
    return {{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1}};
}

Transform<ClipSpace, LocalSpace> view(float eyeX, float horizontalShift = 0) {
    constexpr float near = 0.05f, far = 20.0f;
    const Transform<ClipSpace, EyeSpace> clipFromEye{{
        1, 0, 0, 0, 0, -1, 0, 0, horizontalShift, 0, -far / (far - near), -1,
        0, 0, -far * near / (far - near), 0,
    }};
    return multiply(clipFromEye, translation<EyeSpace, LocalSpace>(-eyeX));
}

const auto leftView = view(-0.04f);
const auto rightView = view(0.04f);
const std::array stereoViews{leftView, rightView};
const auto head = translation<LocalSpace, HeadSpace>();
const auto tablePose = translation<LocalSpace, TableSpace>(0, 0, -1);
constexpr std::array<float, 4> smallExtent{0.01f, 0.01f, 0.01f, 0};

bool onlyOneEyeNeedsToSeeTheBounds() {
    const auto volume = translation<LocalSpace, VolumeSpace>(1.02f, 0, -1);
    const auto arrowForLeftEye = viewerDirectionArrow({leftView, leftView}, head, volume, smallExtent, tablePose, {});
    return arrowForLeftEye && !viewerDirectionArrow(stereoViews, head, volume, smallExtent, tablePose, {});
}

bool partiallyVisibleCouchSuppressesArrow() {
    const auto volume = translation<LocalSpace, VolumeSpace>(8, 0, -1);
    const auto couch = translation<LocalSpace, TableSpace>(1.2f, 0, -1);
    const TableDraw table{.minimum = {-0.3f, -0.1f, -0.1f, 1}, .maximum = {0.3f, 0.0f, 0.1f, 0}};
    return viewerDirectionArrow(stereoViews, head, volume, smallExtent, couch, {}) &&
           !viewerDirectionArrow(stereoViews, head, volume, smallExtent, couch, table);
}

bool handlesCornerSeparationAndBoundsCrossingTheView() {
    constexpr float cos45 = 0.70710678f;
    const Transform<LocalSpace, VolumeSpace> corner{{
        cos45, -cos45, 0, 0, cos45, cos45, 0, 0, 0, 0, 1, 0, 1.22f, 1.22f, -1, 1,
    }};
    const auto crossing = translation<LocalSpace, VolumeSpace>(0, 1.1f, -1);
    return viewerDirectionArrow(stereoViews, head, corner, {0.9f, 0.03f, 0.01f, 0}, tablePose, {}) &&
           !viewerDirectionArrow(stereoViews, head, crossing, {12, 0.4f, 0.01f, 0}, tablePose, {});
}

bool arrowPointsTowardsTargetInHeadSpace() {
    const auto direction = [](float x, float y, float z) {
        return viewerDirectionArrow(stereoViews, head, translation<LocalSpace, VolumeSpace>(x, y, z),
                                    smallExtent, tablePose, {});
    };
    const auto left = direction(-3, 0, -1);
    const auto behindLeft = direction(-0.1f, 0, 2);
    const auto behind = direction(0, 0, 2);
    const auto behindRight = direction(0.1f, 0, 2);
    const auto below = direction(0, -3, -1);
    return !direction(0, 0, -1) && left && left->matrix[12] < 0 &&
           behindLeft && behindLeft->matrix[0] < 0 && behindLeft->matrix[12] < 0 &&
           behind && behind->matrix[0] > 0 && behind->matrix[12] > 0 &&
           behindRight && behindRight->matrix[0] > 0 && behindRight->matrix[12] > 0 &&
           below && below->matrix[1] < 0 && below->matrix[13] < 0;
}

bool staysInsideBothAsymmetricViews() {
    const std::array shiftedViews{view(-0.04f, -0.2f), view(0.04f, 0.1f)};
    const auto volume = translation<LocalSpace, VolumeSpace>(3, 1, 1);
    const auto arrow = viewerDirectionArrow(shiftedViews, head, volume, smallExtent, tablePose, {});
    if (!arrow) {
        return false;
    }
    float furthestX = 0;
    for (const auto& projection : shiftedViews) {
        const auto [x, y, z, w] = [&] {
            const auto m = multiply(multiply(projection, head), *arrow).matrix;
            return std::array{m[12], m[13], m[14], m[15]};
        }();
        if (!(std::abs(x) < 0.91f * w && std::abs(y) < 0.91f * w && z > 0 && z < w)) {
            return false;
        }
        furthestX = std::max(furthestX, x / w);
    }
    return furthestX > 0.75f;
}

}  // namespace

int main() {
    const auto check = [](bool passed, const char* name) {
        if (!passed) {
            std::cerr << name << '\n';
        }
        return passed;
    };
    const std::array passed{
        check(onlyOneEyeNeedsToSeeTheBounds(), "single-eye visibility"),
        check(partiallyVisibleCouchSuppressesArrow(), "partly visible couch"),
        check(handlesCornerSeparationAndBoundsCrossingTheView(), "corner and crossing bounds"),
        check(arrowPointsTowardsTargetInHeadSpace(), "arrow direction"),
        check(staysInsideBothAsymmetricViews(), "inset asymmetric stereo views"),
    };
    return std::all_of(passed.begin(), passed.end(), [](bool result) { return result; }) ? 0 : 1;
}
