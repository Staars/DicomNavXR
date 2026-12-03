#include "ct_roi_support.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {

namespace fs = std::filesystem;
using dicomnav::Extent3u;
using dicomnav::roi::VoxelBox;

template <typename T>
T number(std::string_view text) {
    T value{};
    const auto end = text.data() + text.size();
    const auto [ptr, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || ptr != end) {
        throw std::runtime_error("Invalid numeric crop argument.");
    }
    return value;
}

VoxelBox parse_box(const dicomnav::DicomSeriesGeometry& geometry, char** values, bool centered) {
    if (centered) {
        return dicomnav::roi::centered_box(geometry,
                                       {number<double>(values[0]), number<double>(values[1]), number<double>(values[2])});
    }

    const Extent3u first{number<std::uint32_t>(values[0]), number<std::uint32_t>(values[1]),
                         number<std::uint32_t>(values[2])};
    const Extent3u size{number<std::uint32_t>(values[3]), number<std::uint32_t>(values[4]),
                        number<std::uint32_t>(values[5])};
    return {first, size};
}

void describe(const dicomnav::DicomSeriesGeometry& geometry) {
    const auto [x, y, z] = geometry.dimensions;
    const auto [sx, sy, sz] = geometry.spacing;
    std::cout << "dimensions=" << x << 'x' << y << 'x' << z << " spacing_mm="
              << std::setprecision(std::numeric_limits<double>::max_digits10)
              << sx << ',' << sy << ',' << sz << '\n';
}

int run(int argc, char** argv) {
    const bool describe_only = argc == 3 && std::string_view(argv[2]) == "--describe";
    const bool center = argc == 7 && std::string_view(argv[3]) == "--center-mm";
    const bool explicit_box = argc == 10 && std::string_view(argv[3]) == "--voxels";
    if (!describe_only && !center && !explicit_box) {
        std::cerr << "Usage: ct_roi <series-dir> --describe\n"
                     "       ct_roi <series-dir> <new-output-dir> --voxels X Y Z NX NY NZ\n"
                     "       ct_roi <series-dir> <new-output-dir> --center-mm SX SY SZ\n";
        return 2;
    }

    const auto input = dicomnav::roi::import_directory(argv[1]);
    if (!input.volume) {
        throw std::runtime_error(input.diagnostic);
    }
    const auto& source = *input.volume;
    if (describe_only) {
        describe(source.geometry);
        return 0;
    }

    const auto box = parse_box(source.geometry, argv + 4, center);
    const auto geometry = dicomnav::roi::export_crop(argv[2], source, box);
    const auto [x, y, z] = box.first;
    std::cout << "first_voxel=" << x << ',' << y << ',' << z << ' ';
    describe(geometry);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const fs::filesystem_error&) {
        std::cerr << "ct_roi: Cannot read or write the local series directory.\n";
    } catch (const std::exception& error) {
        std::cerr << "ct_roi: " << error.what() << '\n';
    }
    return 1;
}
