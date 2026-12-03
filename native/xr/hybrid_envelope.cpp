#include "hybrid_envelope.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace dicomnav::xr {
namespace {

using Point = HybridEnvelopeSurface::Point;

Point subtract(const Point& a, const Point& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

float dot(const Point& a, const Point& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Point cross(const Point& a, const Point& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float segmentDistanceSquared(const Point& offset, const Point& edge) {
    const float lengthSquared = dot(edge, edge);
    const float along = lengthSquared > 0.0f ? std::clamp(dot(offset, edge) / lengthSquared, 0.0f, 1.0f) : 0.0f;
    const Point remainder{offset[0] - along * edge[0], offset[1] - along * edge[1], offset[2] - along * edge[2]};
    return dot(remainder, remainder);
}

float triangleDistanceSquared(const Point& p, const Point& a, const Point& b, const Point& c) {
    const auto ab = subtract(b, a), bc = subtract(c, b), ca = subtract(a, c);
    const auto ap = subtract(p, a), bp = subtract(p, b), cp = subtract(p, c);
    const auto normal = cross(ab, bc);
    const float normalSquared = dot(normal, normal);
    if (normalSquared > 0.0f && dot(cross(ab, ap), normal) >= 0.0f &&
        dot(cross(bc, bp), normal) >= 0.0f && dot(cross(ca, cp), normal) >= 0.0f) {
        const float height = dot(ap, normal);
        return (height / normalSquared) * height;
    }
    return std::min({segmentDistanceSquared(ap, ab), segmentDistanceSquared(bp, bc),
                     segmentDistanceSquared(cp, ca)});
}

bool crossesPositiveX(const Point& p, const Point& a, const Point& b, const Point& c) {
    // Test the Y/Z projection with half-open edges so shared triangulation edges count once.
    const auto edge = [](const Point& from, const Point& to, const Point& point) {
        return (double(to[1]) - from[1]) * (double(point[2]) - from[2]) -
               (double(to[2]) - from[2]) * (double(point[1]) - from[1]);
    };
    const double area = edge(a, b, c);
    if (area == 0.0) {
        return false;
    }
    const auto accepted = [area](double value, const Point& from, const Point& to) {
        if (value != 0.0) {
            return (value > 0.0) == (area > 0.0);
        }
        const bool forward = from[2] != to[2] ? from[2] < to[2] : from[1] < to[1];
        return forward == (area > 0.0);
    };
    const double wa = edge(b, c, p), wb = edge(c, a, p), wc = edge(a, b, p);
    return accepted(wa, b, c) && accepted(wb, c, a) && accepted(wc, a, b) &&
           (wa * a[0] + wb * b[0] + wc * c[0]) / area > p[0];
}

}  // namespace

HybridEnvelope readHybridEnvelope(const std::filesystem::path& path) {
    const auto invalid = [] {
        return std::runtime_error("The staged hybrid envelope is invalid.");
    };
    std::ifstream input(path);
    std::string line;
    constexpr std::string_view uidPrefix = "# SeriesInstanceUID ";
    constexpr std::string_view legacySyntheticHeader = "# LiverNavXR synthetic envelope; DICOM LPS mm";
    constexpr std::string_view legacyLocalHeader = "# LiverNavXR local CT envelope; DICOM LPS mm";
    constexpr std::string_view legacyCropHeader = "# LiverNavXR local CT crop envelope; DICOM LPS mm";
    HybridEnvelope envelope;
    if (!std::getline(input, line)) {
        throw invalid();
    }
    envelope.synthetic = line == syntheticEnvelopeHeader || line == legacySyntheticHeader;
    const bool cropped = line == localCropEnvelopeHeader || line == legacyCropHeader;
    if (!envelope.synthetic && !cropped && line != localEnvelopeHeader && line != legacyLocalHeader) {
        throw invalid();
    }
    if (!std::getline(input, line) || !line.starts_with(uidPrefix)) {
        throw invalid();
    }

    envelope.seriesUid = line.substr(uidPrefix.size());
    if (envelope.seriesUid.empty() || envelope.seriesUid.size() > 64 ||
        !std::all_of(envelope.seriesUid.begin(), envelope.seriesUid.end(),
                     [](char c) { return c == '.' || (c >= '0' && c <= '9'); })) {
        throw invalid();
    }
    if (cropped) {
        if (!std::getline(input, line) || !line.starts_with(sourceVoxelBoxPrefix) || line.size() > 128) {
            throw invalid();
        }
        std::istringstream record(line.substr(std::string_view(sourceVoxelBoxPrefix).size()));
        record.imbue(std::locale::classic());
        std::array<std::uint32_t, 6> grid{};
        for (auto& value : grid) {
            std::int64_t parsed{};
            if (!(record >> parsed) || parsed < 0 || parsed > std::numeric_limits<std::uint32_t>::max()) {
                throw invalid();
            }
            value = static_cast<std::uint32_t>(parsed);
        }
        std::string extra;
        if (record >> extra || grid[3] >= grid[0] || grid[4] >= grid[1] || grid[5] >= grid[2]) {
            throw invalid();
        }
        envelope.crop = HybridSourceCrop{{grid[0], grid[1], grid[2]}, {grid[3], grid[4], grid[5]}};
    }

    while (std::getline(input, line)) {
        if (line.size() > 256) {
            throw invalid();
        }
        std::istringstream record(line);
        record.imbue(std::locale::classic());
        std::string kind;
        std::string extra;
        record >> kind;
        if (kind == "v") {
            dicomnav::DicomLpsMillimeters vertex{};
            if (envelope.vertices.size() == maxEnvelopeVertices || !envelope.triangles.empty() ||
                !(record >> vertex.x >> vertex.y >> vertex.z) || record >> extra ||
                !std::isfinite(vertex.x) || !std::isfinite(vertex.y) || !std::isfinite(vertex.z)) {
                throw invalid();
            }
            envelope.vertices.push_back(vertex);
        } else if (kind == "f") {
            std::array<std::size_t, 3> face{};
            if (envelope.triangles.size() == maxEnvelopeTriangles ||
                !(record >> face[0] >> face[1] >> face[2]) || record >> extra ||
                face[0] == face[1] || face[0] == face[2] || face[1] == face[2] ||
                std::any_of(face.begin(), face.end(), [&](std::size_t index) {
                    return index == 0 || index > envelope.vertices.size();
                })) {
                throw invalid();
            }
            for (auto& index : face) {
                --index;
            }
            envelope.triangles.push_back(face);
        } else {
            throw invalid();
        }
    }
    if (!input.eof() || envelope.triangles.empty()) {
        throw invalid();
    }
    return envelope;
}

HybridEnvelopeSurface::HybridEnvelopeSurface(std::span<const Point> vertices) : triangles_(vertices.size() / 3) {
    std::iota(triangles_.begin(), triangles_.end(), std::size_t{0});
    if (!triangles_.empty()) {
        build(vertices, 0, triangles_.size());
    }
}

std::size_t HybridEnvelopeSurface::build(std::span<const Point> vertices, std::size_t first, std::size_t end) {
    const auto& firstPoint = vertices[3 * triangles_[first]];
    Node node{firstPoint, firstPoint, first, end};
    for (std::size_t i = first; i < end; ++i) {
        for (const auto& point : vertices.subspan(3 * triangles_[i], 3)) {
            for (std::size_t axis = 0; axis < point.size(); ++axis) {
                node.minimum[axis] = std::min(node.minimum[axis], point[axis]);
                node.maximum[axis] = std::max(node.maximum[axis], point[axis]);
            }
        }
    }
    const auto index = nodes_.size();
    nodes_.push_back(node);
    constexpr std::size_t leafSize = 8;
    if (end - first > leafSize) {
        const auto size = subtract(node.maximum, node.minimum);
        const auto axis = std::ranges::max_element(size) - size.begin();
        const auto midpoint = first + (end - first) / 2;
        const auto centre = [&](std::size_t triangle) {
            const auto v = vertices.subspan(3 * triangle, 3);
            return v[0][axis] + v[1][axis] + v[2][axis];
        };
        std::ranges::nth_element(std::ranges::subrange(triangles_.begin() + first, triangles_.begin() + end),
                                 triangles_.begin() + midpoint, {}, centre);
        const auto left = build(vertices, first, midpoint);
        const auto right = build(vertices, midpoint, end);
        nodes_[index].left = left;
        nodes_[index].right = right;
    }
    return index;
}

float HybridEnvelopeSurface::visibility(std::span<const Point> vertices, const Point& head, float zoom) const {
    if (nodes_.empty() || !std::isfinite(zoom) || zoom <= 0.0f ||
        !std::ranges::all_of(head, [](float position) { return std::isfinite(position); })) {
        return 0.0f;
    }
    constexpr float fadeDistanceMetres = 0.16f;
    const float fadeDistanceInVolume = fadeDistanceMetres / zoom;
    float nearestSquared = fadeDistanceInVolume * fadeDistanceInVolume;
    bool inside = false;
    // When the point is outside the root box it cannot be inside the closed mesh.
    const auto& root = nodes_.front();
    const bool mayBeInside = head[0] >= root.minimum[0] && head[0] <= root.maximum[0] &&
                             head[1] >= root.minimum[1] && head[1] <= root.maximum[1] &&
                             head[2] >= root.minimum[2] && head[2] <= root.maximum[2];
    const auto visit = [&](auto&& recurse, std::size_t index) -> void {
        const auto& node = nodes_[index];
        float distanceSquared = 0.0f;
        for (std::size_t axis = 0; axis < head.size(); ++axis) {
            const float gap = std::max({node.minimum[axis] - head[axis], head[axis] - node.maximum[axis], 0.0f});
            distanceSquared += gap * gap;
        }
        const bool rayTouches = mayBeInside && head[0] < node.maximum[0] &&
                                head[1] >= node.minimum[1] && head[1] <= node.maximum[1] &&
                                head[2] >= node.minimum[2] && head[2] <= node.maximum[2];
        if (!rayTouches && distanceSquared >= nearestSquared) {
            return;
        }
        if (node.left != 0) {
            recurse(recurse, node.left);
            recurse(recurse, node.right);
            return;
        }
        for (std::size_t i = node.first; i < node.end; ++i) {
            const auto triangle = vertices.subspan(3 * triangles_[i], 3);
            if (rayTouches && crossesPositiveX(head, triangle[0], triangle[1], triangle[2])) {
                inside = !inside;
            }
            if (distanceSquared < nearestSquared) {
                nearestSquared = std::min(nearestSquared,
                    triangleDistanceSquared(head, triangle[0], triangle[1], triangle[2]));
            }
        }
    };
    visit(visit, 0);
    const float blend = std::clamp(std::sqrt(nearestSquared) / fadeDistanceInVolume, 0.0f, 1.0f);
    return inside ? 0.0f : blend * blend * (3.0f - 2.0f * blend);
}

}  // namespace dicomnav::xr
