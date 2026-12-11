#pragma once

#include "fixtures.hpp"

#include <filesystem>
#include <limits>
#include <set>
#include <span>

namespace mesh_benchmark {

using Edge = std::array<Index, 2>;

struct Topology {
    std::size_t activeVertices{};
    std::size_t components{};
    std::size_t degenerateFaces{};
    std::size_t windingConflicts{};
    std::size_t nonmanifoldEdges{};
    std::set<Edge> boundary;
};

struct DistancesMm {
    double p95{};
    double maximum{};
};

struct StereoPose {
    const char* angle;
    const char* range;
    const char* eye;
    double distanceMetres;
    double lateralOffsetMetres;
    Vec3 backward;
};

struct Pixel {
    double inverseDepth{};
    Vec3 rgb{};
};

struct ImageDifferences {
    std::size_t referencePixels{};
    std::size_t missingPixels{};
    std::size_t extraPixels{};
    double meanRgbDifference{};
};

std::vector<Vec3> modelPositionsMetres(const dicomnav::MeshInspectionGeometry& mesh);
Topology topology(std::span<const Vec3> positions, std::span<const Index> indices);
DistancesMm surfaceDistances(std::span<const Vec3> positions, std::span<const Index> from,
                             std::span<const Index> to);
DistancesMm pointDistances(std::span<const Vec3> positions, std::span<const Index> triangles,
                           std::span<const Index> points);
std::vector<StereoPose> stereoPoses();
std::vector<Pixel> rasterize(const dicomnav::MeshInspectionGeometry& mesh, std::span<const Index> indices,
                             const StereoPose& pose);
ImageDifferences compareImages(std::span<const Pixel> reference, std::span<const Pixel> candidate);

}  // namespace mesh_benchmark
