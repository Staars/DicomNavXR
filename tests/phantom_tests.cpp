#include "mip_bricks.hpp"
#include "phantom.hpp"
#include "volume.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Hu = std::int16_t;
using Pixel = std::uint8_t;

bool check_brick_maxima() {
    // Different partial extents exercise all three axes and X-fastest packing.
    constexpr dicomnav::Extent3u dimensions{9, 10, 11};
    dicomnav::xr::MipBricks bricks(dimensions, std::array<dicomnav::xr::StoredSampleWindow, 0>{});
    std::array<Hu, dimensions.x * dimensions.y> slice{};
    for (std::uint32_t z = 0; z < dimensions.z; ++z) {
        slice.fill(-1000);
        if (z == 7 || z == 10) {
            const Hu offset = z == 7 ? 0 : 100;
            slice[7 * dimensions.x + 7] = -900 + offset;
            slice[7 * dimensions.x + 8] = -850 + offset;
            slice[9 * dimensions.x + 7] = -800 + offset;
            slice[9 * dimensions.x + 8] = -750 + offset;
        }
        bricks.includeSlice(z, slice);
    }
    constexpr std::array<Hu, 8> expected{-900, -850, -800, -750, -800, -750, -700, -650};
    if (!std::ranges::equal(bricks.data(), expected, {}, &dicomnav::xr::MipBrick::maximum)) {
        std::cerr << "Incorrect signed-HU brick maxima or partial brick ordering\n";
        return false;
    }
    return true;
}

bool check_brick_vessel_masks() {
    using dicomnav::xr::StoredSampleWindow;
    constexpr dicomnav::Extent3u dimensions{17, 9, 9};
    constexpr auto lowest = std::numeric_limits<Hu>::min();
    constexpr auto highest = std::numeric_limits<Hu>::max();
    constexpr std::array windows{
        StoredSampleWindow{}, StoredSampleWindow{121, 499}, StoredSampleWindow{181, 649},
        StoredSampleWindow{251, 1199}, StoredSampleWindow{highest + 1, highest},
        StoredSampleWindow{lowest, lowest},
    };
    dicomnav::xr::MipBricks bricks(dimensions, windows);
    std::array<Hu, dimensions.x * dimensions.y> slice{};
    for (std::uint32_t z = 0; z < dimensions.z; ++z) {
        slice.fill(-1000);
        if (z == 0) {
            // Both sides of all three bounded presets, with no sample in any of them.
            slice[0] = 0;
            slice[1] = 1300;
            slice[8] = 120;
            slice[16] = 251;
            slice[8 * dimensions.x] = 500;
            slice[8 * dimensions.x + 8] = 650;
            slice[8 * dimensions.x + 16] = 1200;
        } else if (z == 7) {
            slice[8] = 121;
        } else if (z == 8) {
            slice[0] = lowest;
            slice[8] = 180;
            slice[16] = 650;
            slice[dimensions.x + 16] = 499;
            slice[8 * dimensions.x] = 250;
            slice[8 * dimensions.x + 8] = highest;
            slice[8 * dimensions.x + 16] = 1199;
        }
        bricks.includeSlice(z, slice);
    }
    constexpr std::array<Hu, 12> masks{0, 2, 14, 12, 8, 0, 32, 2, 14, 6, 0, 8};
    constexpr std::array<Hu, 12> maxima{1300, 121, 251, 500, 650, 1200, -1000, 180, 650, 250, highest, 1199};
    if (!std::ranges::equal(bricks.data(), masks, {}, &dicomnav::xr::MipBrick::vesselMask) ||
        !std::ranges::equal(bricks.data(), maxima, {}, &dicomnav::xr::MipBrick::maximum)) {
        std::cerr << "Incorrect exact vessel mask, signed maximum, or partial brick ordering\n";
        return false;
    }
    return true;
}

constexpr int kReferenceWidth = 128;
constexpr int kReferenceHeight = 128;
constexpr int kReferenceDepth = 250;

constexpr std::int64_t square(std::int64_t value) {
    return value * value;
}

// Reference coordinates are integer sixteenths of a millimetre. Cross-multiply
// the ellipsoid equation written with its physical semiaxes in millimetres.
constexpr bool in_ellipsoid(int dx, int dy, int dz, int rx, int ry, int rz) {
    return square(dx) * square(ry * rz) + square(dy) * square(rx * rz) +
               square(dz) * square(rx * ry) <= square(16LL * rx * ry * rz);
}

constexpr Hu reference_hu(int x, int y, int z) {
    const int x16 = 48 * x - 3048;
    const int y16 = 40 * y - 2540;
    const int z16 = 32 * z - 3984;
    if (!in_ellipsoid(x16 + 288, y16 - 128, z16 + 320, 136, 102, 170)) {
        return -1000;
    }
    if (-208 <= x16 && x16 < 128 && -128 <= y16 && y16 < 160 && -1088 <= z16 && z16 < 1472) {
        return 1200;
    }
    if (in_ellipsoid(x16 - 512, y16 + 288, z16 - 448, 48, 32, 80)) {
        return 180;
    }
    if (in_ellipsoid(x16 + 704, y16 - 352, z16 + 560, 54, 36, 72)) {
        return -140;
    }
    return in_ellipsoid(x16 + 128, y16 + 752, z16 + 608, 28, 21, 56) ? 0 : 50;
}

bool check_geometry_and_voxels() {
    const auto& baseline = dicomnav::kBaselinePhantom;
    const auto& preview = dicomnav::kPreviewPhantom;
    const auto base_size = baseline.extent_meters();
    const auto preview_size = preview.extent_meters();
    const auto near = [](float left, float right) { return std::abs(left - right) < 1e-7f; };
    const auto& [bx, by, bz] = baseline.dimensions;
    const auto& [px, py, pz] = preview.dimensions;
    if (bx != 512 || by != 512 || bz != 1000 || px != kReferenceWidth || py != kReferenceHeight ||
        pz != kReferenceDepth || dicomnav::volume_bytes(bx, by, bz, sizeof(Hu)) != 524288000ULL ||
        !near(base_size.x, 0.384f) || !near(base_size.y, 0.320f) || !near(base_size.z, 0.500f) ||
        !near(preview_size.x, base_size.x) || !near(preview_size.y, base_size.y) ||
        !near(preview_size.z, base_size.z)) {
        std::cerr << "Unexpected phantom size or physical extent\n";
        return false;
    }
    const auto first = baseline.voxel_center_mm(0, 0, 0);
    const auto last = baseline.voxel_center_mm(511, 511, 999);
    const auto next_x = baseline.voxel_center_mm(1, 0, 0);
    const auto next_y = baseline.voxel_center_mm(0, 1, 0);
    const auto next_z = baseline.voxel_center_mm(0, 0, 1);
    if (first.x != -191.625f || first.y != -159.6875f || first.z != -249.75f ||
        last.x != 191.625f || last.y != 159.6875f || last.z != 249.75f ||
        next_x.x - first.x != 0.75f || next_x.y != first.y || next_x.z != first.z ||
        next_y.x != first.x || next_y.y - first.y != 0.625f || next_y.z != first.z ||
        next_z.x != first.x || next_z.y != first.y || next_z.z - first.z != 0.5f) {
        std::cerr << "Unexpected voxel center or axis direction\n";
        return false;
    }

    struct Sample {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t z;
        Hu hu;
    };
    constexpr std::array samples{
        Sample{0, 0, 0, -1000}, Sample{511, 511, 999, -1000}, Sample{256, 256, 500, 1200},
        Sample{298, 227, 556, 180}, Sample{197, 291, 430, -140}, Sample{245, 180, 424, 0},
        Sample{256, 312, 500, 50}, Sample{239, 256, 500, 1200}, Sample{238, 256, 500, -140},
        Sample{266, 256, 500, 1200}, Sample{267, 256, 500, 180},
    };
    for (const auto [x, y, z, hu] : samples) {
        if (dicomnav::phantom_hu(baseline, x, y, z) != hu) {
            std::cerr << "Baseline HU mismatch at " << x << ',' << y << ',' << z << '\n';
            return false;
        }
    }
    return true;
}

bool check_preview() {
    const auto& preview = dicomnav::kPreviewPhantom;
    std::vector<Hu> slice(kReferenceWidth * kReferenceHeight);
    std::array<Hu, 1> wrong_size{42};
    if (dicomnav::fill_phantom_slice(preview, 0, wrong_size) || wrong_size[0] != 42 ||
        dicomnav::fill_phantom_slice(preview, kReferenceDepth, slice)) {
        std::cerr << "Out-of-bounds slice or invalid span accepted\n";
        return false;
    }
    for (int z = 0; z < kReferenceDepth; ++z) {
        if (!dicomnav::fill_phantom_slice(preview, z, slice)) {
            std::cerr << "Valid preview slice was rejected\n";
            return false;
        }
        for (int y = 0; y < kReferenceHeight; ++y) {
            for (int x = 0; x < kReferenceWidth; ++x) {
                const Hu expected = reference_hu(x, y, z);
                if (slice[y * kReferenceWidth + x] != expected) {
                    std::cerr << "Preview HU mismatch at " << x << ',' << y << ',' << z << '\n';
                    return false;
                }
            }
        }
    }
    return true;
}

using Sampler = Hu (*)(int column, int row, int depth);

struct ReferenceView {
    std::string_view name;
    std::string_view orientation;
    int width;
    int height;
    int depth;
    Sampler sample;
};

constexpr std::array kReferenceViews{
    ReferenceView{"axial", "+X right (3 mm), +Y up (2.5 mm)",
                  kReferenceWidth, kReferenceHeight, kReferenceDepth, reference_hu},
    ReferenceView{"coronal", "+X right (3 mm), +Z up (2 mm)",
                  kReferenceWidth, kReferenceDepth, kReferenceHeight,
                  [](int column, int row, int depth) { return reference_hu(column, depth, row); }},
    ReferenceView{"sagittal", "+Y right (2.5 mm), +Z up (2 mm)",
                  kReferenceHeight, kReferenceDepth, kReferenceWidth,
                  [](int column, int row, int depth) { return reference_hu(depth, column, row); }},
};

constexpr Pixel window(Hu hu) {
    return static_cast<Pixel>((std::clamp<int>(hu + 200, 0, 600) * 255 + 300) / 600);
}

bool write_pgm(const std::filesystem::path& path, const ReferenceView& view,
               const std::vector<Pixel>& pixels) {
    std::ofstream file(path, std::ios::binary);
    file << "P5\n# -200 to 400 HU, linear; " << view.orientation << '\n'
         << view.width << ' ' << view.height << "\n255\n";
    file.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
    file.close();
    if (!file) {
        std::cerr << "Could not write reference image " << path << '\n';
        return false;
    }
    return true;
}

bool write_references(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        std::cerr << "Could not create reference directory " << directory << '\n';
        return false;
    }
    for (const auto& view : kReferenceViews) {
        std::vector<Pixel> mpr;
        std::vector<Pixel> mip;
        mpr.reserve(view.width * view.height);
        mip.reserve(view.width * view.height);
        for (int row = view.height - 1; row >= 0; --row) {
            for (int column = 0; column < view.width; ++column) {
                mpr.push_back(window(view.sample(column, row, view.depth / 2)));
                Hu maximum = view.sample(column, row, 0);
                for (int depth = 1; depth < view.depth; ++depth) {
                    maximum = std::max(maximum, view.sample(column, row, depth));
                }
                mip.push_back(window(maximum));
            }
        }
        if (!write_pgm(directory / (std::string(view.name) + "-mpr.pgm"), view, mpr) ||
            !write_pgm(directory / (std::string(view.name) + "-mip.pgm"), view, mip)) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, const char* argv[]) {
    if (argc == 3 && std::string_view(argv[1]) == "--references") {
        return write_references(argv[2]) ? 0 : 1;
    }
    if (argc != 1) {
        std::cerr << "Usage: phantom_tests [--references DIRECTORY]\n";
        return 2;
    }
    return check_geometry_and_voxels() && check_preview() && check_brick_maxima() && check_brick_vessel_masks() ? 0 : 1;
}
