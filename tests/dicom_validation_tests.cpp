#include "dicom_validation.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <string_view>

namespace {

using liver::detail::DicomSliceGeometry;
using liver::detail::decode_dicom_hu;
using liver::detail::dicom_hu_rescale;
using liver::detail::validate_dicom_geometry;

bool expect(bool condition, std::string_view test) {
    if (!condition) {
        std::cerr << "Failed DICOM validation check: " << test << '\n';
    }
    return condition;
}

bool near(double actual, double expected) {
    return std::abs(actual - expected) < 1e-10;
}

bool check_geometry() {
    // X runs along +LPS Y. Y runs along (-0.6, 0, 0.8). The resulting
    // increasing slice axis is (0.8, 0, 0.6), oblique to all axial planes.
    constexpr DicomSliceGeometry first{4, 3, 0.65, 1.25, {10, -15, 5},
                                        {0, 1, 0}, {-0.6, 0, 0.8}, 2.5};
    auto second = first;
    second.position = {12, -15, 6.5};
    auto third = first;
    third.position = {14, -15, 8};
    const std::array shuffled{third, first, second};
    const auto checked = validate_dicom_geometry(shuffled);
    const auto& geometry = checked.geometry;
    const auto landmark = geometry.voxel_center_mm(3, 2, 2);
    bool passed = expect(checked.diagnostic.empty() && checked.order == std::vector<std::size_t>{1, 2, 0},
                         "oblique slice order from LPS projection");
    passed &= expect(geometry.dimensions.x == 4 && geometry.dimensions.y == 3 && geometry.dimensions.z == 3 &&
                     near(geometry.spacing.x, 0.65) && near(geometry.spacing.y, 1.25) && near(geometry.spacing.z, 2.5),
                     "anisotropic voxel spacing and dimensions");
    passed &= expect(near(landmark.x, 12.5) && near(landmark.y, -13.05) && near(landmark.z, 10),
                     "absolute LPS landmark position");
    const auto check_rejection = [&](DicomSliceGeometry bad, std::string_view diagnostic) {
        const auto rejected = validate_dicom_geometry(std::array{first, bad, third});
        return expect(rejected.order.empty() && rejected.diagnostic.find(diagnostic) != std::string_view::npos,
                      diagnostic);
    };
    passed &= check_rejection(first, "duplicate slice positions");
    auto bad = second;
    bad.position = {12.4, -15, 6.8};
    passed &= check_rejection(bad, "irregular spacing");
    bad = second;
    bad.position.y += 0.25;
    passed &= check_rejection(bad, "orthogonal grid");
    bad = second;
    bad.row_direction = {0.6, 0, -0.8};
    passed &= check_rejection(bad, "inconsistent Image Orientation");
    bad = second;
    bad.column_direction = {0, 2, 0};
    passed &= check_rejection(bad, "orthogonal unit directions");
    bad = second;
    bad.row_spacing_mm = 1.30;
    passed &= check_rejection(bad, "inconsistent Pixel Spacing");
    bad = second;
    bad.spacing_between_slices_mm = 3;
    passed &= check_rejection(bad, "Spacing Between Slices disagrees");
    bad = second;
    bad.position.x = std::numeric_limits<double>::infinity();
    passed &= check_rejection(bad, "invalid Image Position");
    passed &= expect(!validate_dicom_geometry(std::array{first}).diagnostic.empty(),
                     "single slice cannot establish normal spacing");
    return passed;
}

bool check_hu() {
    const auto unsigned_rescale = dicom_hu_rescale("2", "-1024");
    const auto signed_rescale = dicom_hu_rescale(" .1e+0 ", "-3");
    const auto unchanged = dicom_hu_rescale("1", "0");
    const auto near_fraction = dicom_hu_rescale("1", "0.000000000001");
    if (!expect(unsigned_rescale && signed_rescale && unchanged && near_fraction, "decimal Rescale Slope and Intercept")) {
        return false;
    }
    std::array<std::int16_t, 3> hu{};
    bool passed = expect(decode_dicom_hu(std::array<std::uint16_t, 3>{12, 1112, 0xF226}, 12, false,
                                          *unsigned_rescale, hu) &&
                         hu == std::array<std::int16_t, 3>{-1000, 1200, 76},
                         "unsigned samples with unused high bits and integer rescale");
    passed &= expect(decode_dicom_hu(std::array<std::uint16_t, 3>{0xFFE2, 30, 80}, 12, true,
                                      *signed_rescale, hu) &&
                     hu == std::array<std::int16_t, 3>{-6, 0, 5},
                     "12-bit sign extension and exact decimal cancellation");
    passed &= expect(!decode_dicom_hu(std::array<std::uint16_t, 3>{31, 30, 80}, 12, true,
                                       *signed_rescale, hu), "reject fractional HU");
    passed &= expect(!decode_dicom_hu(std::array<std::uint16_t, 3>{1, 2, 3}, 12, false,
                                       *near_fraction, hu), "reject HU arbitrarily close to an integer");
    passed &= expect(!decode_dicom_hu(std::array<std::uint16_t, 3>{32768, 0, 1}, 16, false,
                                       *unchanged, hu), "reject signed HU overflow");
    passed &= expect(decode_dicom_hu(std::array<std::uint16_t, 3>{0x8000, 0x7fff, 0xffff}, 16, true,
                                      *unchanged, hu) &&
                     hu == std::array<std::int16_t, 3>{-32768, 32767, -1}, "keep signed HU limits");
    passed &= expect(!dicom_hu_rescale("0", "-1024") && !dicom_hu_rescale("1", "NaN") &&
                     !dicom_hu_rescale("1e+-2", "0") && !dicom_hu_rescale("1", "1E9999"),
                     "reject unsupported or malformed decimal transform");
    return passed;
}

}  // namespace

int main() {
    const bool geometry_ok = check_geometry();
    const bool hu_ok = check_hu();
    return geometry_ok && hu_ok ? 0 : 1;
}
