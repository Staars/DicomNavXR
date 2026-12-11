#include "ct_package.hpp"
#include "viewer_voi.hpp"

#include <cmath>
#include <iostream>

namespace {

bool check_package(const std::filesystem::path& path, dicomnav::CtPackageFilter filter,
                   dicomnav::DicomHuTransform transform) {
    const dicomnav::DicomSeriesGeometry source{
        {9, 11, 6}, {0.5, 0.75, 2.0}, {30.0, -80.0, 12.5},
        {0.0, 1.0, 0.0}, {-1.0, 0.0, 0.0}, {0.0, 0.0, 1.0}};
    const dicomnav::CtVoxelBox crop{{1, 2, 1}, {6, 9, 6}};
    std::vector<std::int16_t> hu(3 * 4 * 3);
    for (std::size_t i = 0; i < hu.size(); ++i) {
        hu[i] = static_cast<std::int16_t>(i) - 17;
    }
    hu.front() = INT16_MIN;
    hu.back() = INT16_MAX;

    const dicomnav::xr::HybridEnvelope envelope{
        .vertices = {source.voxel_center_mm(0, 0, 0), source.voxel_center_mm(8, 0, 0),
                     source.voxel_center_mm(0, 10, 0), source.voxel_center_mm(0, 0, 5)},
        .triangles = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}}};
    dicomnav::write_ct_package(path, source, crop, 2, filter, hu, envelope, transform);
    std::size_t read_bytes{};
    const auto packet = dicomnav::read_ct_package(path, [&](auto read, auto total) {
        if (read > read_bytes && read <= total && total == hu.size() * sizeof(std::int16_t)) {
            read_bytes = read;
        }
    });
    const auto& g = packet.volume.geometry;
    const auto reduced_center = g.first_voxel_center;
    const auto& received = packet.envelope;
    if (packet.volume.hu != hu || packet.volume.hu_transform != transform || packet.filter != filter ||
        read_bytes != hu.size() * sizeof(std::int16_t) || packet.reduction_factor != 2 ||
        g.dimensions.x != 3 || g.dimensions.y != 4 || g.dimensions.z != 3 ||
        std::abs(reduced_center.x - 28.21875) > 1e-12 ||
        std::abs(reduced_center.y + 79.33333333333333) > 1e-12 ||
        std::abs(reduced_center.z - 15.166666666666667) > 1e-12 ||
        !received.seriesUid.empty() || !received.crop || !received.crop->retainedDimensions ||
        received.vertices.size() != envelope.vertices.size() || received.triangles != envelope.triangles) {
        return false;
    }

    // The full skin still uses the center of the original voxel crop after reduction.
    const auto point = dicomnav::xr::envelopePointInVolume(received.vertices.front(), g, received.crop);
    return std::abs(point[0] + 0.0015f) < 1e-8f && std::abs(point[1] + 0.00375f) < 1e-8f &&
           std::abs(point[2] + 0.006f) < 1e-8f;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const std::filesystem::path path(argv[1]);
    bool passed = false;
    try {
        using dicomnav::CtPackageFilter;
        passed = check_package(path, CtPackageFilter::Maximum, {}) &&
                 check_package(path, CtPackageFilter::Maximum, {5, -17, 8}) &&
                 check_package(path, CtPackageFilter::Mean, {}) &&
                 check_package(path, CtPackageFilter::Mean, {5, -17, 8});
    } catch (const std::exception& error) {
        std::cerr << "Synthetic package round trip failed. " << error.what() << '\n';
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    return passed ? 0 : 1;
}
