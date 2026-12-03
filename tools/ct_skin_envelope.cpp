#include "ct_roi_support.hpp"
#include "hybrid_envelope.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <stdexcept>
#include <vector>

namespace dicomnav::roi {
namespace {

using Cell = std::array<int, 3>;
using dicomnav::xr::HybridEnvelope;

enum class Region : std::uint8_t { Air, Tissue, Visited };

struct Grid {
    Cell size;
    std::vector<Region> regions;

    std::size_t offset(const Cell& cell) const {
        return (std::size_t(cell[2]) * size[1] + cell[1]) * size[0] + cell[0];
    }

    Region& at(const Cell& cell) { return regions[offset(cell)]; }

    bool contains(const Cell& cell) const {
        return 0 <= cell[0] && cell[0] < size[0] && 0 <= cell[1] && cell[1] < size[1] &&
               0 <= cell[2] && cell[2] < size[2];
    }
};

std::vector<Cell> visit_component(Grid& grid, Cell seed) {
    std::vector<Cell> cells{seed};
    grid.at(seed) = Region::Visited;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto cell = cells[i];
        for (int axis = 0; axis < 3; ++axis) {
            for (const int step : {-1, 1}) {
                auto neighbour = cell;
                neighbour[axis] += step;
                if (grid.contains(neighbour) && grid.at(neighbour) == Region::Tissue) {
                    grid.at(neighbour) = Region::Visited;
                    cells.push_back(neighbour);
                }
            }
        }
    }
    return cells;
}

std::vector<Cell> largest_tissue_component(const dicomnav::DicomVolume& volume, const Cell& samples) {
    const auto [width, height, depth] = volume.geometry.dimensions;
    Grid grid{samples, std::vector<Region>(std::size_t(samples[0]) * samples[1] * samples[2])};
    const auto sample_index = [](int cell, int count, std::uint32_t dimension) {
        return std::size_t(2 * cell + 1) * dimension / (2 * count);
    };
    constexpr int tissue_hu = -200;
    for (int z = 0; z < samples[2]; ++z) {
        for (int y = 0; y < samples[1]; ++y) {
            const auto row = (sample_index(z, samples[2], depth) * height +
                              sample_index(y, samples[1], height)) * width;
            for (int x = 0; x < samples[0]; ++x) {
                if (volume.hu_transform.above_hu(volume.hu[row + sample_index(x, samples[0], width)], tissue_hu)) {
                    grid.at({x, y, z}) = Region::Tissue;
                }
            }
        }
    }
    std::vector<Cell> best;
    for (int z = 0; z < samples[2]; ++z) {
        for (int y = 0; y < samples[1]; ++y) {
            for (int x = 0; x < samples[0]; ++x) {
                const Cell cell{x, y, z};
                if (grid.at(cell) == Region::Tissue) {
                    auto component = visit_component(grid, cell);
                    if (component.size() > best.size()) {
                        best = std::move(component);
                    }
                }
            }
        }
    }
    return best;
}

using PlanePoint = std::array<double, 2>;
constexpr std::size_t sector_count = 96;
constexpr std::uint32_t max_planes = 128;
using Ring = std::array<PlanePoint, sector_count>;
static_assert((max_planes + 2) * sector_count + 2 <= dicomnav::xr::maxEnvelopeVertices);
static_assert(2 * (max_planes + 2) * sector_count <= dicomnav::xr::maxEnvelopeTriangles);

PlanePoint subtract(const PlanePoint& a, const PlanePoint& b) {
    return {a[0] - b[0], a[1] - b[1]};
}

double cross(const PlanePoint& a, const PlanePoint& b) {
    return a[0] * b[1] - a[1] * b[0];
}

std::vector<PlanePoint> convex_hull(std::vector<PlanePoint>& points) {
    std::ranges::sort(points);
    points.erase(std::ranges::unique(points).begin(), points.end());
    std::vector<PlanePoint> hull;
    const auto append = [&](const PlanePoint& point, std::size_t minimum) {
        while (hull.size() >= minimum &&
               cross(subtract(hull.back(), hull[hull.size() - 2]), subtract(point, hull.back())) <= 0.0) {
            hull.pop_back();
        }
        hull.push_back(point);
    };
    for (const auto& point : points) {
        append(point, 2);
    }
    const auto upper_minimum = hull.size() + 1;
    for (std::size_t i = points.size() - 1; i > 0; --i) {
        append(points[i - 1], upper_minimum);
    }
    hull.pop_back();
    return hull;
}

PlanePoint centre(std::span<const PlanePoint> points) {
    PlanePoint result{};
    for (const auto& p : points) {
        result[0] += p[0];
        result[1] += p[1];
    }
    return {result[0] / points.size(), result[1] / points.size()};
}

Ring sample_ring(std::span<const PlanePoint> hull, const Ring& directions) {
    const auto origin = centre(hull);
    Ring ring;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto& direction = directions[i];
        double radius = std::numeric_limits<double>::infinity();
        for (std::size_t edge = 0; edge < hull.size(); ++edge) {
            const auto start = hull[edge];
            const auto tangent = subtract(hull[(edge + 1) % hull.size()], start);
            const auto crossing = cross(direction, tangent);
            if (crossing > 0.0) {
                radius = std::min(radius, cross(subtract(start, origin), tangent) / crossing);
            }
        }
        ring[i] = {origin[0] + radius * direction[0], origin[1] + radius * direction[1]};
    }
    return ring;
}

std::vector<Ring> make_rings(std::span<const Cell> body, const Cell& samples, int first_plane,
                             int last_plane, const PlanePoint& cell_mm) {
    struct RowBounds {
        int minimum;
        int maximum;
    };
    const auto row_index = [&](int z, int y) { return std::size_t(z - first_plane) * samples[1] + y; };
    std::vector<RowBounds> rows(row_index(last_plane + 1, 0), {samples[0], -1});
    for (const auto& [x, y, z] : body) {
        auto& row = rows[row_index(z, y)];
        row.minimum = std::min(row.minimum, x);
        row.maximum = std::max(row.maximum, x);
    }
    Ring directions;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const auto angle = 2 * std::numbers::pi * i / directions.size();
        directions[i] = {std::cos(angle), std::sin(angle)};
    }

    std::vector<Ring> rings;
    for (int z = first_plane; z <= last_plane; ++z) {
        std::vector<PlanePoint> points;
        for (int y = 0; y < samples[1]; ++y) {
            const auto [left, right] = rows[row_index(z, y)];
            if (right >= left) {
                for (const int x : {left, right + 1}) {
                    points.push_back({x * cell_mm[0], y * cell_mm[1]});
                    points.push_back({x * cell_mm[0], (y + 1) * cell_mm[1]});
                }
            }
        }
        // A connected component touches every plane between its first and last samples.
        // Taking one outer outline per plane bridges cavities open to a slice or scan edge.
        rings.push_back(sample_ring(convex_hull(points), directions));
    }
    return rings;
}

PlanePoint smooth_point(const PlanePoint& before, const PlanePoint& current, const PlanePoint& after) {
    return {0.25 * before[0] + 0.5 * current[0] + 0.25 * after[0],
            0.25 * before[1] + 0.5 * current[1] + 0.25 * after[1]};
}

void smooth_rings(std::vector<Ring>& rings) {
    for (auto& ring : rings) {
        for (int pass = 0; pass < 4; ++pass) {
            const auto before = ring;
            for (std::size_t k = 0; k < sector_count; ++k) {
                ring[k] = smooth_point(before[(k + sector_count - 1) % sector_count], before[k],
                                       before[(k + 1) % sector_count]);
            }
        }
    }
    for (int pass = 0; pass < 2; ++pass) {
        const auto before = rings;
        for (std::size_t i = 0; i < rings.size(); ++i) {
            const auto& previous = before[i == 0 ? i : i - 1];
            const auto& next = before[std::min(i + 1, rings.size() - 1)];
            for (std::size_t k = 0; k < sector_count; ++k) {
                rings[i][k] = smooth_point(previous[k], before[i][k], next[k]);
            }
        }
    }
}

}  // namespace

HybridEnvelope make_envelope(const dicomnav::DicomVolume& volume) {
    const auto& g = volume.geometry;
    const auto [width, height, depth] = g.dimensions;
    const Cell samples{int(std::min(width, 128u)), int(std::min(height, 128u)), int(std::min(depth, max_planes))};
    const auto body = largest_tissue_component(volume, samples);
    if (body.size() < 4) {
        throw std::runtime_error("The CT does not contain a connected tissue region on the envelope grid.");
    }
    const auto [first, last] = std::ranges::minmax_element(body, {}, [](const Cell& cell) { return cell[2]; });
    const auto first_plane = (*first)[2];
    const auto last_plane = (*last)[2];
    const auto plane_mm = depth * g.spacing.z / samples[2];
    auto rings = make_rings(body, samples, first_plane, last_plane,
                            {width * g.spacing.x / samples[0], height * g.spacing.y / samples[1]});
    smooth_rings(rings);

    HybridEnvelope envelope;
    const auto vertex = [&](const PlanePoint& p, double plane) {
        const double x = p[0] - 0.5 * g.spacing.x;
        const double y = p[1] - 0.5 * g.spacing.y;
        const double z = plane * plane_mm - 0.5 * g.spacing.z;
        const auto& a = g.column_direction;
        const auto& b = g.row_direction;
        const auto& c = g.slice_direction;
        const auto& origin = g.first_voxel_center;
        envelope.vertices.push_back({origin.x + x * a.x + y * b.x + z * c.x,
                                     origin.y + x * a.y + y * b.y + z * c.y,
                                     origin.z + x * a.z + y * b.z + z * c.z});
    };
    const auto append_cap_ring = [&](const Ring& ring, double plane) {
        const auto middle = centre(ring);
        for (const auto& point : ring) {
            constexpr double cap_scale = 0.96;
            vertex({std::lerp(middle[0], point[0], cap_scale), std::lerp(middle[1], point[1], cap_scale)}, plane);
        }
    };
    append_cap_ring(rings.front(), first_plane);
    for (std::size_t i = 0; i < rings.size(); ++i) {
        for (const auto& point : rings[i]) {
            vertex(point, first_plane + i + 0.5);
        }
    }
    append_cap_ring(rings.back(), last_plane + 1);
    const auto cap_offset = envelope.vertices.size();
    vertex(centre(rings.front()), first_plane);
    vertex(centre(rings.back()), last_plane + 1);

    for (std::size_t k = 0; k < sector_count; ++k) {
        const auto next = (k + 1) % sector_count;
        envelope.triangles.push_back({cap_offset, next, k});
        for (std::size_t i = 0; i <= rings.size(); ++i) {
            const auto a = i * sector_count + k;
            const auto b = i * sector_count + next;
            envelope.triangles.push_back({a, b, a + sector_count});
            envelope.triangles.push_back({b, b + sector_count, a + sector_count});
        }
        const auto last_ring = (rings.size() + 1) * sector_count;
        envelope.triangles.push_back({last_ring + k, last_ring + next, cap_offset + 1});
    }
    return envelope;
}

}  // namespace dicomnav::roi
