#include "fixtures.hpp"
#include "measurements.hpp"

#include "meshoptimizer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace mesh_benchmark {
namespace {

using Clock = std::chrono::steady_clock;
using Attributes = std::array<float, 6>;
constexpr float errorLimitMetres = 0.0015f;
constexpr std::array attributeWeights{0.10f, 0.10f, 0.10f, 0.05f, 0.05f, 0.05f};

struct Level {
    const char* method;
    std::size_t requestedTriangles;
    std::vector<Index> indices;
    double milliseconds{};
    float error{};
    bool weighted{};
};

double elapsedMilliseconds(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

std::vector<Attributes> normalizedAttributes(const dicomnav::MeshInspectionGeometry& mesh) {
    std::vector<Attributes> attributes;
    attributes.reserve(mesh.vertices.size());
    for (const auto& vertex : mesh.vertices) {
        const auto& color = vertex.bakedColor;
        const auto& normal = vertex.normal;
        attributes.push_back({color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f,
                              normal[0], normal[1], normal[2]});
    }
    return attributes;
}

Level simplify(const dicomnav::MeshInspectionGeometry& mesh, std::size_t requestedTriangles,
               std::span<const Attributes> attributes, bool protectBoundary) {
    Level level{.method = attributes.empty() ? "position" : "rgb-normal",
                .requestedTriangles = requestedTriangles, .indices = std::vector<Index>(mesh.indices.size()),
                .weighted = !attributes.empty()};
    const auto* positions = mesh.vertices.front().positionMetres.data();
    const auto stride = sizeof(mesh.vertices.front());
    unsigned options = meshopt_SimplifyErrorAbsolute;
    if (protectBoundary) {
        options |= meshopt_SimplifyLockBorder;
    }
    const auto start = Clock::now();
    const auto count = attributes.empty()
        ? meshopt_simplify(level.indices.data(), mesh.indices.data(), mesh.indices.size(), positions,
                           mesh.vertices.size(), stride, 3 * requestedTriangles, errorLimitMetres,
                           options, &level.error)
        : meshopt_simplifyWithAttributes(level.indices.data(), mesh.indices.data(), mesh.indices.size(),
                                         positions, mesh.vertices.size(), stride, attributes.front().data(),
                                         sizeof(Attributes), attributeWeights.data(), attributeWeights.size(),
                                         nullptr, 3 * requestedTriangles, errorLimitMetres, options, &level.error);
    level.milliseconds = elapsedMilliseconds(start);
    if (count == 0 || count > mesh.indices.size() || count % 3 != 0 || !std::isfinite(level.error)) {
        throw std::runtime_error("meshoptimizer returned an invalid triangle level");
    }
    level.indices.resize(count);
    return level;
}

std::size_t changedBorderEdges(const Topology& source, const Topology& candidate) {
    std::vector<Edge> difference;
    std::set_symmetric_difference(source.boundary.begin(), source.boundary.end(),
                                  candidate.boundary.begin(), candidate.boundary.end(),
                                  std::back_inserter(difference));
    return difference.size();
}

void reportTriangleLevel(std::ostream& report, const std::string& asset,
                         const dicomnav::MeshInspectionGeometry& mesh, std::span<const Vec3> positions,
                         const Topology& sourceTopology, const Level& level, std::uintmax_t sourcePlyBytes,
                         double fixtureMilliseconds) {
    const auto stats = topology(positions, level.indices);
    const auto borderChanges = changedBorderEdges(sourceTopology, stats);
    const auto fullDetail = level.indices == mesh.indices;
    const auto fromFull = fullDetail ? DistancesMm{} : surfaceDistances(positions, mesh.indices, level.indices);
    const auto toFull = fullDetail ? DistancesMm{} : surfaceDistances(positions, level.indices, mesh.indices);
    const auto& anchor = mesh.centerLpsMm;
    const auto& extent = mesh.extentMetres;
    const auto vertexBytes = mesh.vertices.size() * sizeof(mesh.vertices.front());
    const auto levelIndexBytes = level.indices.size() * sizeof(Index);
    report << asset << ',' << level.method << ',' << level.requestedTriangles << ','
           << level.indices.size() / 3 << ',' << stats.activeVertices << ',' << stats.components << ','
           << stats.boundary.size() << ',' << borderChanges << ',' << stats.degenerateFaces << ','
           << stats.windingConflicts << ',' << stats.nonmanifoldEdges << ',' << fromFull.p95 << ','
           << fromFull.maximum << ',' << toFull.p95 << ',' << toFull.maximum << ',';
    if (level.weighted) {
        report << ',' << level.error;
    } else {
        report << 1000 * level.error << ',';
    }
    report << ',' << fixtureMilliseconds << ',' << level.milliseconds << ',' << sourcePlyBytes << ','
           << vertexBytes << ',' << levelIndexBytes << ',' << vertexBytes + levelIndexBytes << ','
           << anchor.x << ',' << anchor.y << ',' << anchor.z << ','
           << extent[0] << ',' << extent[1] << ',' << extent[2] << '\n';
}

void reportPoints(std::ostream& report, const std::string& asset, const dicomnav::MeshInspectionGeometry& mesh,
                  std::span<const Vec3> positions, std::span<const Attributes> attributes) {
    const auto* vertexPositions = mesh.vertices.front().positionMetres.data();
    const auto vertexCount = mesh.vertices.size();
    for (const bool useColor : {false, true}) {
        if (useColor && attributes.empty()) {
            continue;
        }
        for (const auto divisor : {2, 4}) {
            const auto target = vertexCount / divisor;
            std::vector<Index> indices(target);
            const auto start = Clock::now();
            const auto count = meshopt_simplifyPoints(indices.data(), vertexPositions, vertexCount,
                                                     sizeof(mesh.vertices.front()),
                                                     useColor ? attributes.front().data() : nullptr,
                                                     useColor ? sizeof(Attributes) : 0, useColor ? 1.0f : 0.0f,
                                                     target);
            const auto milliseconds = elapsedMilliseconds(start);
            if (count == 0 || count > target) {
                throw std::runtime_error("meshoptimizer returned an invalid point count");
            }
            indices.resize(count);
            std::vector<bool> selected(vertexCount);
            for (const auto index : indices) {
                if (index >= vertexCount || selected[index]) {
                    throw std::runtime_error("meshoptimizer returned an invalid point index");
                }
                selected[index] = true;
            }
            const auto distance = pointDistances(positions, mesh.indices, indices);
            report << asset << ',' << (useColor ? "position-rgb" : "position") << ',' << vertexCount << ','
                   << target << ',' << count << ',' << distance.p95 << ',' << distance.maximum << ','
                   << milliseconds << ',' << count * sizeof(mesh.vertices.front()) << '\n';
        }
    }
}

void benchmark(const std::filesystem::path& output) {
    std::filesystem::create_directories(output);
    std::ofstream meshes(output / "triangle_levels.csv");
    std::ofstream points(output / "point_levels.csv");
    std::ofstream views(output / "stereo_views.csv");
    meshes << std::setprecision(9)
           << "asset,method,requested_triangles,triangles,referenced_vertices,components,border_edges,"
              "changed_border_edges,degenerate_faces,winding_conflicts,nonmanifold_edges,"
              "full_to_level_p95_mm,full_to_level_max_mm,level_to_full_p95_mm,level_to_full_max_mm,"
              "meshopt_position_error_mm,meshopt_attribute_score,ply_write_read_verify_ms,simplify_ms,"
              "source_ply_bytes,shared_vertex_bytes,level_index_bytes,one_level_buffer_bytes,"
              "center_l_mm,center_p_mm,center_s_mm,extent_x_m,extent_y_m,extent_z_m\n";
    points << std::setprecision(9)
           << "asset,method,input_points,requested_points,points,full_to_points_p95_mm,"
              "full_to_points_max_mm,simplify_ms,compact_point_vertex_bytes\n";
    views << std::setprecision(9)
          << "asset,method,requested_triangles,angle,range,distance_m,eye,reference_pixels,"
             "missing_pixels,extra_pixels,mean_shared_rgb_difference\n";
    const auto poses = stereoPoses();
    for (const auto& fixture : makeFixtures()) {
        for (const bool colored : {false, true}) {
            const auto asset = fixture.name + (colored ? "-rgb" : "-plain");
            const auto path = output / (asset + ".ply");
            const auto start = Clock::now();
            const auto mesh = writeAndCheckPly(path, fixture, colored);
            const auto fixtureMilliseconds = elapsedMilliseconds(start);
            const auto positions = modelPositionsMetres(mesh);
            const auto sourceTopology = topology(positions, mesh.indices);
            if (sourceTopology.components != fixture.components || sourceTopology.boundary.size() != fixture.boundaryEdges ||
                sourceTopology.activeVertices != mesh.vertices.size() || sourceTopology.degenerateFaces != 0 ||
                sourceTopology.nonmanifoldEdges != 0 || sourceTopology.windingConflicts != 0) {
                throw std::runtime_error("Unexpected source topology in " + asset);
            }
            const auto triangleCount = mesh.indices.size() / 3;
            const auto attributes = colored ? normalizedAttributes(mesh) : std::vector<Attributes>{};
            std::vector<Level> levels{{"full", triangleCount, mesh.indices}};
            for (const auto divisor : {2, 4}) {
                levels.push_back(simplify(mesh, triangleCount / divisor, {}, fixture.boundaryEdges > 0));
                if (colored) {
                    levels.push_back(simplify(mesh, triangleCount / divisor, attributes, fixture.boundaryEdges > 0));
                }
            }
            const auto plyBytes = std::filesystem::file_size(path);
            for (const auto& level : levels) {
                reportTriangleLevel(meshes, asset, mesh, positions, sourceTopology, level, plyBytes, fixtureMilliseconds);
            }
            reportPoints(points, asset, mesh, positions, attributes);
            for (const auto& pose : poses) {
                const auto reference = rasterize(mesh, mesh.indices, pose);
                for (const auto& level : levels) {
                    const auto candidate = level.indices == mesh.indices ? reference : rasterize(mesh, level.indices, pose);
                    const auto differences = compareImages(reference, candidate);
                    if (differences.referencePixels == 0) {
                        throw std::runtime_error("Empty stereo reference in " + asset);
                    }
                    views << asset << ',' << level.method << ',' << level.requestedTriangles << ',' << pose.angle << ','
                          << pose.range << ',' << pose.distanceMetres << ',' << pose.eye << ','
                          << differences.referencePixels << ',' << differences.missingPixels << ','
                          << differences.extraPixels << ',';
                    if (colored) {
                        views << differences.meanRgbDifference;
                    }
                    views << '\n';
                }
            }
        }
    }
    meshes.close();
    points.close();
    views.close();
    if (!meshes || !points || !views) {
        throw std::runtime_error("Could not write synthetic benchmark reports");
    }
}

}  // namespace
}  // namespace mesh_benchmark

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: mesh_benchmark <synthetic-output-directory>\n";
        return 2;
    }
    try {
        mesh_benchmark::benchmark(argv[1]);
        std::cout << "Wrote synthetic PLY fixtures and benchmark CSVs to " << argv[1] << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
