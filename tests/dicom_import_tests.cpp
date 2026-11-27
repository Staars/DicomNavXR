#include "dicom_series.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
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

bool check_fixture(const liver::DicomVolume& volume) {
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

bool check_rejected(const liver::DicomImportResult& result, std::string_view message) {
    if (result.volume || result.diagnostic.find(message) == std::string::npos) {
        std::cerr << "Unexpected synthetic import result for " << message << ": " << result.diagnostic << '\n';
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const std::filesystem::path base(argv[1]);
    auto regular = list_fixture(base / "regular");
    const auto irregular = list_fixture(base / "irregular");
    const auto missing = list_fixture(base / "missing-position");
    const auto valid = liver::import_dicom_series(regular);
    if (!valid.volume) {
        std::cerr << "Synthetic DICOM import failed: " << valid.diagnostic << '\n';
        return 1;
    }
    if (!check_fixture(*valid.volume) ||
        !check_rejected(liver::import_dicom_series(irregular), "irregular spacing") ||
        !check_rejected(liver::import_dicom_series(missing), "Missing or invalid Image Position")) {
        return 1;
    }
    regular.push_back(irregular.front());
    if (!check_rejected(liver::import_dicom_series(regular), "one study, one series")) {
        return 1;
    }
    regular.pop_back();
    regular.push_back(regular.front());
    return check_rejected(liver::import_dicom_series(regular), "duplicate SOP instances") ? 0 : 1;
}
