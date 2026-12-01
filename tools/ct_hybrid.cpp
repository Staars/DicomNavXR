#include "ct_roi_support.hpp"
#include "dicom_reduction.hpp"
#include "hybrid_envelope.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using Cell = std::array<int, 3>;
using livernav::xr::HybridEnvelope;

enum class Region : std::uint8_t { Air, Tissue, Visited, Body, Outside };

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

std::vector<Cell> flood(Grid& grid, Cell seed, Region from, Region to) {
    std::vector<Cell> cells{seed};
    grid.at(seed) = to;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto cell = cells[i];
        for (int axis = 0; axis < 3; ++axis) {
            for (const int step : {-1, 1}) {
                auto neighbour = cell;
                neighbour[axis] += step;
                if (grid.contains(neighbour) && grid.at(neighbour) == from) {
                    grid.at(neighbour) = to;
                    cells.push_back(neighbour);
                }
            }
        }
    }
    return cells;
}

HybridEnvelope make_envelope(const liver::DicomVolume& volume) {
    const auto& g = volume.geometry;
    const auto [width, height, depth] = g.dimensions;
    const Cell samples{int(std::min(width, 32u)), int(std::min(height, 32u)), int(std::min(depth, 64u))};
    // Pad the sampled grid with exterior air along all six faces.
    const Cell padded{samples[0] + 2, samples[1] + 2, samples[2] + 2};
    Grid grid{padded, std::vector<Region>(std::size_t(padded[0]) * padded[1] * padded[2])};
    const auto sample_index = [](int cell, int count, std::uint32_t dimension) {
        return std::size_t(2 * cell - 1) * dimension / (2 * count);
    };
    constexpr int tissue_hu = -200;
    std::vector<Cell> best;
    for (int z = 1; z <= samples[2]; ++z) {
        for (int y = 1; y <= samples[1]; ++y) {
            const auto row = (sample_index(z, samples[2], depth) * height +
                              sample_index(y, samples[1], height)) * width;
            for (int x = 1; x <= samples[0]; ++x) {
                if (volume.hu[row + sample_index(x, samples[0], width)] > tissue_hu) {
                    grid.at({x, y, z}) = Region::Tissue;
                }
            }
        }
    }
    for (int z = 1; z <= samples[2]; ++z) {
        for (int y = 1; y <= samples[1]; ++y) {
            for (int x = 1; x <= samples[0]; ++x) {
                const Cell cell{x, y, z};
                if (grid.at(cell) == Region::Tissue) {
                    auto component = flood(grid, cell, Region::Tissue, Region::Visited);
                    if (component.size() > best.size()) {
                        best = std::move(component);
                    }
                }
            }
        }
    }
    if (best.size() < 4) {
        throw std::runtime_error("The CT does not contain a connected tissue region on the envelope grid.");
    }
    std::ranges::fill(grid.regions, Region::Air);
    for (const auto& cell : best) {
        grid.at(cell) = Region::Body;
    }
    flood(grid, {0, 0, 0}, Region::Air, Region::Outside);

    HybridEnvelope envelope;
    std::vector<std::size_t> vertex_indices(grid.regions.size());
    const auto vertex = [&](const Cell& corner) {
        auto& saved = vertex_indices[grid.offset(corner)];
        if (saved == 0) {
            const double x = (double(corner[0]) * width / samples[0] - 0.5) * g.spacing.x;
            const double y = (double(corner[1]) * height / samples[1] - 0.5) * g.spacing.y;
            const double z = (double(corner[2]) * depth / samples[2] - 0.5) * g.spacing.z;
            const auto& a = g.column_direction;
            const auto& b = g.row_direction;
            const auto& c = g.slice_direction;
            const auto& origin = g.first_voxel_center;
            envelope.vertices.push_back({origin.x + x * a.x + y * b.x + z * c.x,
                                         origin.y + x * a.y + y * b.y + z * c.y,
                                         origin.z + x * a.z + y * b.z + z * c.z});
            saved = envelope.vertices.size();
        }
        return saved - 1;
    };

    for (const auto& cell : best) {
        for (int axis = 0; axis < 3; ++axis) {
            for (const int step : {-1, 1}) {
                auto neighbour = cell;
                neighbour[axis] += step;
                if (grid.at(neighbour) != Region::Outside) {
                    continue;
                }
                Cell corner{cell[0] - 1, cell[1] - 1, cell[2] - 1};
                corner[axis] += step > 0;
                // Cyclic order gives the positive outward normal. Reverse it on the lower face.
                const int u = (axis + (step > 0 ? 1 : 2)) % 3;
                const int v = (axis + (step > 0 ? 2 : 1)) % 3;
                const auto a = vertex(corner);
                ++corner[u];
                const auto b = vertex(corner);
                ++corner[v];
                const auto c = vertex(corner);
                --corner[u];
                const auto d = vertex(corner);
                envelope.triangles.push_back({a, b, c});
                envelope.triangles.push_back({a, c, d});
            }
        }
    }
    return envelope;
}

template <typename Number>
Number number(std::string_view argument) {
    Number value{};
    const auto end = argument.data() + argument.size();
    const auto [ptr, error] = std::from_chars(argument.data(), end, value);
    if (error != std::errc{} || ptr != end) {
        throw std::runtime_error("Invalid numeric hybrid export argument.");
    }
    return value;
}

int run(int argc, char** argv) {
    const bool centered = argc == 8 && std::string_view(argv[4]) == "--center-mm";
    if (argc != 4 && !centered) {
        std::cerr << "Usage: ct_hybrid <local-series-dir> <new-local-package-dir> <volume-factor>\n"
                     "       ct_hybrid <local-series-dir> <new-local-package-dir> 1 --center-mm SX SY SZ\n";
        return 2;
    }
    const auto factor = number<std::uint32_t>(argv[3]);
    if (!liver::valid_dicom_reduction_factor(factor)) {
        throw std::runtime_error("The volume factor must be 1, 2, 4, 8 or 16.");
    }
    if (centered && factor != 1) {
        throw std::runtime_error("A native-raster crop requires volume factor 1.");
    }
    auto input = liver::roi::import_directory(argv[1]);
    if (!input.volume) {
        throw std::runtime_error(input.diagnostic);
    }
    std::optional<liver::roi::VoxelBox> crop;
    if (centered) {
        crop = liver::roi::centered_box(input.volume->geometry,
                                       {number<double>(argv[5]), number<double>(argv[6]), number<double>(argv[7])});
    }
    const auto envelope = make_envelope(*input.volume);
    if (factor != 1) {
        *input.volume = liver::reduce_dicom_volume(*input.volume, factor, liver::DicomReductionFilter::Maximum);
    }
    liver::roi::export_hybrid(argv[2], *input.volume, envelope, factor != 1, crop);
    std::cout << "Local hybrid package verified.\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "ct_hybrid: Cannot read or write the local series or package directory.\n";
    } catch (const std::ios_base::failure&) {
        std::cerr << "ct_hybrid: Cannot write the local envelope.\n";
    } catch (const std::exception& error) {
        std::cerr << "ct_hybrid: " << error.what() << '\n';
    }
    return 1;
}
