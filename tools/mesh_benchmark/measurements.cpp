#include "measurements.hpp"

#include "transform.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <stdexcept>

namespace mesh_benchmark {
namespace {

constexpr int imageSide = 256;
constexpr double horizontalFovRadians = 55 * std::numbers::pi_v<double> / 180;
constexpr double nearPlaneMetres = 0.01;

struct MeshSpace {};
using EyeFromMesh = dicomnav::xr::Transform<dicomnav::xr::EyeSpace, MeshSpace>;

struct Triangle {
    Vec3 a, b, c;
    Vec3 normal;
};

struct EdgeUses {
    unsigned forward{};
    unsigned backward{};
};

template <typename NearestSquared>
DistancesMm sampleDistances(std::span<const Vec3> positions, std::span<const Index> indices,
                            NearestSquared nearestSquared) {
    std::vector<double> samples;
    std::vector<bool> visited(positions.size());
    for (std::size_t face = 0; face < indices.size(); face += 3) {
        Vec3 centroid{};
        for (const auto i : indices.subspan(face, 3)) {
            if (!visited[i]) {
                visited[i] = true;
                samples.push_back(nearestSquared(positions[i]));
            }
            centroid = centroid + positions[i];
        }
        samples.push_back(nearestSquared(centroid * (1.0 / 3)));
    }
    const auto p95 = (samples.size() * 95 + 99) / 100 - 1;
    std::nth_element(samples.begin(), samples.begin() + p95, samples.end());
    return {1000 * std::sqrt(samples[p95]), 1000 * std::sqrt(*std::max_element(samples.begin(), samples.end()))};
}

double squaredSegmentDistance(Vec3 point, Vec3 start, Vec3 end) {
    const auto segment = end - start;
    const auto offset = point - start;
    const auto lengthSquared = dot(segment, segment);
    if (lengthSquared == 0) {
        return dot(offset, offset);
    }
    const auto nearest = offset - segment * std::clamp(dot(offset, segment) / lengthSquared, 0.0, 1.0);
    return dot(nearest, nearest);
}

double squaredTriangleDistance(Vec3 point, const Triangle& face) {
    const auto [a, b, c, normal] = face;
    const auto normalLengthSquared = dot(normal, normal);
    if (normalLengthSquared > 0) {
        const auto scale = dot(point - a, normal) / normalLengthSquared;
        const auto projected = point - normal * scale;
        if (dot(cross(b - a, projected - a), normal) >= 0 &&
            dot(cross(c - b, projected - b), normal) >= 0 &&
            dot(cross(a - c, projected - c), normal) >= 0) {
            return scale * scale * normalLengthSquared;
        }
    }
    return std::min({squaredSegmentDistance(point, a, b), squaredSegmentDistance(point, b, c),
                     squaredSegmentDistance(point, c, a)});
}

Vec3 normalized(Vec3 value) {
    return value * (1 / std::sqrt(dot(value, value)));
}

EyeFromMesh eyeFromMesh(const StereoPose& pose) {
    const auto backward = normalized(pose.backward);
    const auto right = normalized(cross(Vec3{0, 1, 0}, backward));
    const auto up = cross(backward, right);
    const auto center = backward * pose.distanceMetres + right * pose.lateralOffsetMetres;
    return {{static_cast<float>(right.x), static_cast<float>(up.x), static_cast<float>(backward.x), 0,
             static_cast<float>(right.y), static_cast<float>(up.y), static_cast<float>(backward.y), 0,
             static_cast<float>(right.z), static_cast<float>(up.z), static_cast<float>(backward.z), 0,
             static_cast<float>(-dot(right, center)), static_cast<float>(-dot(up, center)),
             static_cast<float>(-dot(backward, center)), 1}};
}

struct Projected {
    double x, y, inverseDepth;
    Vec3 rgb;
};

Projected project(const dicomnav::MeshInspectionVertex& vertex, const EyeFromMesh& eye, double focalPixels) {
    const auto [x, y, z] = vertex.positionMetres;
    const auto& m = eye.matrix;
    const auto depth = -(m[2] * x + m[6] * y + m[10] * z + m[14]);
    if (depth <= nearPlaneMetres) {
        throw std::runtime_error("Synthetic camera crossed the mesh near plane");
    }
    const auto pixelX = imageSide * 0.5 + focalPixels * (m[0] * x + m[4] * y + m[8] * z + m[12]) / depth;
    const auto pixelY = imageSide * 0.5 - focalPixels * (m[1] * x + m[5] * y + m[9] * z + m[13]) / depth;
    if (pixelX < 0 || pixelX >= imageSide || pixelY < 0 || pixelY >= imageSide) {
        throw std::runtime_error("Synthetic camera cropped the source mesh");
    }
    const auto& rgb = vertex.bakedColor;
    return {pixelX, pixelY, 1.0 / depth, {rgb[0] / 255.0, rgb[1] / 255.0, rgb[2] / 255.0}};
}

double edgeFunction(const Projected& a, const Projected& b, double x, double y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

void rasterizeTriangle(std::span<Pixel> image, const Projected& a, const Projected& b, const Projected& c) {
    const auto area = edgeFunction(a, b, c.x, c.y);
    if (std::abs(area) < 1e-12) {
        return;
    }
    const auto minX = static_cast<int>(std::floor(std::min({a.x, b.x, c.x})));
    const auto maxX = static_cast<int>(std::floor(std::max({a.x, b.x, c.x})));
    const auto minY = static_cast<int>(std::floor(std::min({a.y, b.y, c.y})));
    const auto maxY = static_cast<int>(std::floor(std::max({a.y, b.y, c.y})));
    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            const auto wa = edgeFunction(b, c, x + 0.5, y + 0.5) / area;
            const auto wb = edgeFunction(c, a, x + 0.5, y + 0.5) / area;
            const auto wc = 1 - wa - wb;
            if (std::min({wa, wb, wc}) < -1e-12) {
                continue;
            }
            const auto ra = wa * a.inverseDepth, rb = wb * b.inverseDepth, rc = wc * c.inverseDepth;
            const auto inverseDepth = ra + rb + rc;
            auto& pixel = image[y * imageSide + x];
            if (inverseDepth > pixel.inverseDepth) {
                pixel = {inverseDepth, (a.rgb * ra + b.rgb * rb + c.rgb * rc) * (1 / inverseDepth)};
            }
        }
    }
}

}  // namespace

std::vector<Vec3> modelPositionsMetres(const dicomnav::MeshInspectionGeometry& mesh) {
    std::vector<Vec3> result;
    result.reserve(mesh.vertices.size());
    for (const auto& vertex : mesh.vertices) {
        const auto [x, y, z] = vertex.positionMetres;
        result.push_back({x, y, z});
    }
    return result;
}

Topology topology(std::span<const Vec3> positions, std::span<const Index> indices) {
    std::vector<Index> parents(positions.size(), std::numeric_limits<Index>::max());
    const auto root = [&](Index current) {
        while (parents[current] != current) {
            parents[current] = parents[parents[current]];
            current = parents[current];
        }
        return current;
    };
    std::map<Edge, EdgeUses> edges;
    Topology result;
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        const std::array face{indices[i], indices[i + 1], indices[i + 2]};
        for (const auto vertex : face) {
            if (vertex >= positions.size()) {
                throw std::runtime_error("Triangle index is outside the source vertex buffer");
            }
            if (parents[vertex] == std::numeric_limits<Index>::max()) {
                parents[vertex] = vertex;
                ++result.activeVertices;
                ++result.components;
            }
        }
        const auto normal = cross(positions[face[1]] - positions[face[0]], positions[face[2]] - positions[face[0]]);
        if (dot(normal, normal) < 1e-26) {
            ++result.degenerateFaces;
        }
        for (int j = 0; j < 3; ++j) {
            const auto a = face[j], b = face[(j + 1) % 3];
            const auto rootA = root(a), rootB = root(b);
            if (rootA != rootB) {
                parents[rootB] = rootA;
                --result.components;
            }
            auto& edge = edges[{std::min(a, b), std::max(a, b)}];
            ++(a < b ? edge.forward : edge.backward);
        }
    }
    for (const auto& [edge, uses] : edges) {
        const auto total = uses.forward + uses.backward;
        if (total == 1) {
            result.boundary.insert(edge);
        } else if (total > 2) {
            ++result.nonmanifoldEdges;
        } else if (uses.forward != uses.backward) {
            ++result.windingConflicts;
        }
    }
    return result;
}

DistancesMm surfaceDistances(std::span<const Vec3> positions, std::span<const Index> from,
                             std::span<const Index> to) {
    std::vector<Triangle> triangles;
    triangles.reserve(to.size() / 3);
    for (std::size_t i = 0; i < to.size(); i += 3) {
        const auto a = positions[to[i]], b = positions[to[i + 1]], c = positions[to[i + 2]];
        triangles.push_back({a, b, c, cross(b - a, c - a)});
    }
    return sampleDistances(positions, from, [&](Vec3 point) {
        auto nearest = std::numeric_limits<double>::infinity();
        for (const auto& face : triangles) {
            nearest = std::min(nearest, squaredTriangleDistance(point, face));
        }
        return nearest;
    });
}

DistancesMm pointDistances(std::span<const Vec3> positions, std::span<const Index> triangles,
                           std::span<const Index> points) {
    return sampleDistances(positions, triangles, [&](Vec3 point) {
        auto nearest = std::numeric_limits<double>::infinity();
        for (const auto i : points) {
            const auto offset = point - positions[i];
            nearest = std::min(nearest, dot(offset, offset));
        }
        return nearest;
    });
}

std::vector<StereoPose> stereoPoses() {
    struct Range { const char* name; double distanceMetres; };
    struct Angle { const char* name; Vec3 backward; };
    std::vector<StereoPose> poses;
    for (const auto angle : {Angle{"front", {0.10, 1, 0.25}}, Angle{"grazing", {0.96, 0.20, 0.18}}}) {
        for (const auto range : {Range{"near", 0.18}, Range{"middle", 0.35}, Range{"far", 0.70}}) {
            poses.push_back({angle.name, range.name, "left", range.distanceMetres, -0.032, angle.backward});
            poses.push_back({angle.name, range.name, "right", range.distanceMetres, 0.032, angle.backward});
        }
    }
    return poses;
}

std::vector<Pixel> rasterize(const dicomnav::MeshInspectionGeometry& mesh, std::span<const Index> indices,
                             const StereoPose& pose) {
    const auto eye = eyeFromMesh(pose);
    const auto focalPixels = (imageSide * 0.5) / std::tan(horizontalFovRadians * 0.5);
    std::vector<Projected> projected;
    projected.reserve(mesh.vertices.size());
    for (const auto& vertex : mesh.vertices) {
        projected.push_back(project(vertex, eye, focalPixels));
    }
    std::vector<Pixel> image(imageSide * imageSide);
    for (std::size_t i = 0; i < indices.size(); i += 3) {
        rasterizeTriangle(image, projected[indices[i]], projected[indices[i + 1]], projected[indices[i + 2]]);
    }
    return image;
}

ImageDifferences compareImages(std::span<const Pixel> reference, std::span<const Pixel> candidate) {
    ImageDifferences result;
    std::size_t sharedPixels{};
    double rgbDifference{};
    for (std::size_t i = 0; i < reference.size(); ++i) {
        const auto a = reference[i], b = candidate[i];
        const auto visible = a.inverseDepth > 0;
        const auto retained = b.inverseDepth > 0;
        result.referencePixels += visible;
        result.missingPixels += visible && !retained;
        result.extraPixels += !visible && retained;
        if (visible && retained) {
            ++sharedPixels;
            const auto diff = a.rgb - b.rgb;
            rgbDifference += std::abs(diff.x) + std::abs(diff.y) + std::abs(diff.z);
        }
    }
    if (sharedPixels > 0) {
        result.meanRgbDifference = rgbDifference / (3 * sharedPixels);
    }
    return result;
}

}  // namespace mesh_benchmark
