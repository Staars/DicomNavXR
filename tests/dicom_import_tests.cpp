#include "dicom_series.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <span>
#include <string_view>

namespace {

std::vector<std::filesystem::path> list_fixture(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file() && entry.path().filename().string().starts_with("slice-")) {
            paths.push_back(entry.path());
        }
    }
    std::ranges::sort(paths);
    return paths;
}

bool check_fixture(const dicomnav::DicomVolume& volume) {
    const auto& geometry = volume.geometry;
    const auto [width, height, depth] = geometry.dimensions;
    const auto [x_spacing, y_spacing, z_spacing] = geometry.spacing;
    const auto first = geometry.voxel_center_mm(0, 0, 0);
    const auto end = geometry.voxel_center_mm(95, 79, 63);
    if (width != 96 || height != 80 || depth != 64 || x_spacing != 4 || y_spacing != 3 || z_spacing != 5 ||
        first.x != 30 || first.y != -80 || first.z != 12.5 || end.x != -207 || end.y != 300 || end.z != 327.5 ||
        volume.hu.size() != 96 * 80 * 64) {
        std::cerr << "The imported synthetic geometry disagrees with the reference fixture.\n";
        return false;
    }
    struct Landmark {
        std::size_t x, y, z;
        std::int16_t expected;
    };
    constexpr std::array landmarks{
        Landmark{0, 0, 0, -1000}, Landmark{48, 40, 32, 1200}, Landmark{24, 48, 18, 180},
        Landmark{70, 23, 40, -140}, Landmark{45, 35, 24, 50},
    };
    for (const auto [x, y, z, expected] : landmarks) {
        if (volume.hu[(z * height + y) * width + x] != expected) {
            std::cerr << "The imported synthetic HU disagree with a reference landmark.\n";
            return false;
        }
    }
    return true;
}

bool check_rejected(const dicomnav::DicomImportResult& result, std::string_view message) {
    if (result.volume || result.diagnostic.find(message) == std::string::npos) {
        std::cerr << "Unexpected synthetic import result for " << message << ": " << result.diagnostic << '\n';
        return false;
    }
    return true;
}

bool check_crop(const dicomnav::DicomVolume& source, const std::filesystem::path& directory,
                dicomnav::Extent3u first, dicomnav::Extent3u size) {
    const auto result = dicomnav::import_dicom_series(list_fixture(directory));
    if (!result.volume) {
        std::cerr << "Synthetic crop import failed. " << result.diagnostic << '\n';
        return false;
    }
    const auto& crop = *result.volume;
    const auto& geometry = crop.geometry;
    const auto& source_geometry = source.geometry;
    const auto same_xyz = [](const auto& a, const auto& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    };
    const auto source_first = source_geometry.voxel_center_mm(first.x, first.y, first.z);
    const auto source_last = source_geometry.voxel_center_mm(first.x + size.x - 1, first.y + size.y - 1,
                                                            first.z + size.z - 1);
    if (!same_xyz(geometry.dimensions, size) || !same_xyz(geometry.spacing, source_geometry.spacing) ||
        !same_xyz(geometry.column_direction, source_geometry.column_direction) ||
        !same_xyz(geometry.row_direction, source_geometry.row_direction) ||
        !same_xyz(geometry.slice_direction, source_geometry.slice_direction) ||
        !same_xyz(geometry.voxel_center_mm(0, 0, 0), source_first) ||
        !same_xyz(geometry.voxel_center_mm(size.x - 1, size.y - 1, size.z - 1), source_last)) {
        std::cerr << "The crop changed the source voxel geometry.\n";
        return false;
    }

    const auto width = source_geometry.dimensions.x;
    const auto height = source_geometry.dimensions.y;
    const auto [crop_width, crop_height, crop_depth] = size;
    for (std::size_t z = 0; z < crop_depth; ++z) {
        for (std::size_t y = 0; y < crop_height; ++y) {
            const auto source_offset = ((z + first.z) * height + (y + first.y)) * width + first.x;
            const auto crop_offset = (z * crop_height + y) * crop_width;
            if (!std::ranges::equal(std::span(source.hu).subspan(source_offset, crop_width),
                                    std::span(crop.hu).subspan(crop_offset, crop_width))) {
                std::cerr << "The crop changed source HU values or voxel order.\n";
                return false;
            }
        }
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 4) {
        return 2;
    }
    const std::filesystem::path base(argv[1]);
    auto regular = list_fixture(base / "regular");
    const auto irregular = list_fixture(base / "irregular");
    const auto missing = list_fixture(base / "missing-position");
    std::size_t completedSteps = 0;
    bool validProgress = true;
    const auto valid = dicomnav::import_dicom_series(regular, nullptr, [&](std::size_t completed, std::size_t total) {
        ++completedSteps;
        validProgress &= completed == completedSteps && total == 2 * regular.size();
    });
    if (!valid.volume) {
        std::cerr << "Synthetic DICOM import failed: " << valid.diagnostic << '\n';
        return 1;
    }
    if (argc == 4) {
        const bool valid_crops = check_crop(*valid.volume, argv[2], {20, 21, 22}, {40, 35, 26}) &&
                                 check_crop(*valid.volume, argv[3], {36, 24, 20}, {24, 31, 24});
        return valid_crops ? 0 : 1;
    }
    if (!validProgress || completedSteps != 2 * regular.size()) {
        std::cerr << "Synthetic DICOM import did not report all header and pixel processing steps.\n";
        return 1;
    }
    if (!check_fixture(*valid.volume) ||
        !check_rejected(dicomnav::import_dicom_series(irregular), "irregular spacing") ||
        !check_rejected(dicomnav::import_dicom_series(missing), "Missing or invalid Image Position")) {
        return 1;
    }
    regular.push_back(irregular.front());
    if (!check_rejected(dicomnav::import_dicom_series(regular), "one study, one series")) {
        return 1;
    }
    regular.pop_back();
    regular.push_back(regular.front());
    return check_rejected(dicomnav::import_dicom_series(regular), "duplicate SOP instances") ? 0 : 1;
}
