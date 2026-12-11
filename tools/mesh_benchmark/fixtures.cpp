#include "fixtures.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace mesh_benchmark {
namespace {

constexpr double pi = std::numbers::pi_v<double>;
constexpr Rgb red{240, 35, 40};
constexpr Rgb green{30, 210, 105};
constexpr Rgb blue{40, 100, 235};

Index vertex(Fixture& fixture, Vec3 pointLpsMm, Rgb color) {
    const auto index = static_cast<Index>(fixture.positionsLpsMm.size());
    fixture.positionsLpsMm.push_back(pointLpsMm);
    fixture.colors.push_back(color);
    return index;
}

void triangle(Fixture& fixture, Index a, Index b, Index c) {
    fixture.indices.insert(fixture.indices.end(), {a, b, c});
}

void joinRings(Fixture& fixture, const std::vector<Index>& inner, const std::vector<Index>& outer) {
    for (std::size_t j = 0; j < inner.size(); ++j) {
        const auto next = (j + 1) % inner.size();
        triangle(fixture, inner[j], outer[j], inner[next]);
        triangle(fixture, inner[next], outer[j], outer[next]);
    }
}

void sphere(Fixture& fixture, Vec3 centerLpsMm, double radiusMm, int parallels, int meridians) {
    const auto north = vertex(fixture, centerLpsMm + Vec3{0, 0, radiusMm}, blue);
    std::vector<Index> previous;
    for (int i = 1; i < parallels; ++i) {
        // The power law concentrates parallels near the north pole.
        const auto latitude = pi * std::pow(static_cast<double>(i) / parallels, 1.55);
        std::vector<Index> ring;
        for (int j = 0; j < meridians; ++j) {
            const auto longitude = 2 * pi * j / meridians;
            const Vec3 unit{std::sin(latitude) * std::cos(longitude),
                            std::sin(latitude) * std::sin(longitude), std::cos(latitude)};
            ring.push_back(vertex(fixture, centerLpsMm + unit * radiusMm, i < parallels / 2 ? blue : green));
        }
        if (previous.empty()) {
            for (int j = 0; j < meridians; ++j) {
                triangle(fixture, north, ring[j], ring[(j + 1) % meridians]);
            }
        } else {
            joinRings(fixture, previous, ring);
        }
        previous = std::move(ring);
    }
    const auto south = vertex(fixture, centerLpsMm + Vec3{0, 0, -radiusMm}, green);
    for (int j = 0; j < meridians; ++j) {
        triangle(fixture, previous[j], south, previous[(j + 1) % meridians]);
    }
}

Fixture branches() {
    constexpr int halfRing = 8;
    constexpr int ringSize = 2 * halfRing;
    constexpr double radiusMm = 5;
    constexpr std::array colors{blue, green, red};
    Fixture fixture{.name = "branches-cut-detached", .components = 2, .boundaryEdges = ringSize};
    const auto top = vertex(fixture, {0, 0, radiusMm}, green);
    const auto bottom = vertex(fixture, {0, 0, -radiusMm}, green);
    // Neighboring limbs share one half ring through the center of the junction.
    std::array<std::vector<Index>, 3> seams;
    for (int limb = 0; limb < 3; ++limb) {
        const double azimuth = (2 * limb + 1) * pi / 3;
        for (int j = 1; j < halfRing; ++j) {
            const double polar = pi * j / halfRing;
            seams[limb].push_back(vertex(fixture, {radiusMm * std::sin(polar) * std::cos(azimuth),
                                                   radiusMm * std::sin(polar) * std::sin(azimuth),
                                                   radiusMm * std::cos(polar)}, green));
        }
    }
    for (int limb = 0; limb < 3; ++limb) {
        const auto& ahead = seams[limb];
        const auto& behind = seams[(limb + 2) % 3];
        std::vector<Index> previous{top};
        previous.insert(previous.end(), ahead.begin(), ahead.end());
        previous.push_back(bottom);
        previous.insert(previous.end(), behind.rbegin(), behind.rend());

        const double azimuth = 2 * pi * limb / 3;
        const Vec3 axis{std::cos(azimuth), std::sin(azimuth), 0};
        const Vec3 tangent{-axis.y, axis.x, 0};
        for (int station = 1; station <= 8; ++station) {
            const auto centerLpsMm = axis * (4 * station);
            std::vector<Index> ring;
            for (int j = 0; j < ringSize; ++j) {
                const double polar = 2 * pi * j / ringSize;
                const auto offsetMm = tangent * (radiusMm * std::sin(polar)) +
                    Vec3{0, 0, radiusMm * std::cos(polar)};
                ring.push_back(vertex(fixture, centerLpsMm + offsetMm, colors[limb]));
            }
            joinRings(fixture, previous, ring);
            previous = std::move(ring);
        }
        if (limb != 0) {
            const auto tip = vertex(fixture, axis * 32, colors[limb]);
            for (int j = 0; j < ringSize; ++j) {
                triangle(fixture, previous[j], tip, previous[(j + 1) % ringSize]);
            }
        }
    }
    sphere(fixture, {13, 14, 11}, 2.5, 6, 8);
    return fixture;
}

void sheet(Fixture& fixture, double offsetXmm, double offsetZmm, bool bands, Rgb color) {
    constexpr int width = 17;
    constexpr int height = 13;
    const auto start = static_cast<Index>(fixture.positionsLpsMm.size());
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const Vec3 positionLpsMm{2.0 * (x - 8) + offsetXmm, 2.0 * (y - 6),
                                     offsetZmm + 1.5 * std::sin(0.35 * x) * std::cos(0.3 * y)};
            const auto rgb = bands ? (x < 6 ? red : x < 11 ? blue : green) : color;
            vertex(fixture, positionLpsMm, rgb);
        }
    }
    for (int y = 0; y < height - 1; ++y) {
        for (int x = 0; x < width - 1; ++x) {
            const auto a = start + y * width + x;
            triangle(fixture, a, a + 1, a + width);
            triangle(fixture, a + 1, a + width + 1, a + width);
        }
    }
}

Fixture obliqueCopy(const Fixture& source) {
    auto copy = source;
    copy.name += "-oblique";
    const auto sinA = std::sin(pi / 6), cosA = std::cos(pi / 6);
    const auto sinB = std::sin(-pi / 5), cosB = std::cos(-pi / 5);
    for (auto& point : copy.positionsLpsMm) {
        const Vec3 tilted{point.x, cosB * point.y - sinB * point.z, sinB * point.y + cosB * point.z};
        point = {cosA * tilted.x - sinA * tilted.y + 147,
                 sinA * tilted.x + cosA * tilted.y - 83, tilted.z + 213};
    }
    return copy;
}

void writeWord(std::ostream& out, std::uint32_t word) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.put(static_cast<char>((word >> shift) & 0xff));
    }
}

void requireClose(double actual, double expected, const char* message) {
    if (std::abs(actual - expected) > 1e-8) {
        throw std::runtime_error(message);
    }
}

}  // namespace

std::vector<Fixture> makeFixtures() {
    Fixture uneven{.name = "uneven-sphere", .components = 1, .boundaryEdges = 0};
    sphere(uneven, {}, 20, 13, 24);
    Fixture sheets{.name = "nearby-sheets", .components = 2, .boundaryEdges = 112};
    sheet(sheets, -1.5, 0, false, blue);
    sheet(sheets, 1.5, 1.8, false, red);
    Fixture bands{.name = "color-bands", .components = 1, .boundaryEdges = 56};
    sheet(bands, 0, 0, true, {});
    std::vector<Fixture> fixtures;
    for (auto& fixture : std::array{std::move(uneven), branches(), std::move(sheets), std::move(bands)}) {
        fixtures.push_back(obliqueCopy(fixture));
        fixtures.push_back(std::move(fixture));
    }
    return fixtures;
}

dicomnav::MeshInspectionGeometry writeAndCheckPly(const std::filesystem::path& path,
                                                 const Fixture& fixture, bool colored) {
    std::ofstream out(path, std::ios::binary);
    out << "ply\nformat binary_little_endian 1.0\n"
           "comment vertex coordinates: DICOM patient LPS, millimeters\n"
           "element vertex " << fixture.positionsLpsMm.size() <<
           "\nproperty float x\nproperty float y\nproperty float z\n";
    if (colored) {
        out << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    }
    out << "element face " << fixture.indices.size() / 3 <<
           "\nproperty list uchar int vertex_indices\nend_header\n";
    std::array<float, 3> minimum{}, maximum{};
    std::vector<std::array<float, 3>> writtenLpsMm;
    for (std::size_t i = 0; i < fixture.positionsLpsMm.size(); ++i) {
        const auto [x, y, z] = fixture.positionsLpsMm[i];
        const std::array point{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
        if (i == 0) {
            minimum = maximum = point;
        }
        for (std::size_t axis = 0; axis < point.size(); ++axis) {
            writeWord(out, std::bit_cast<std::uint32_t>(point[axis]));
            minimum[axis] = std::min(minimum[axis], point[axis]);
            maximum[axis] = std::max(maximum[axis], point[axis]);
        }
        writtenLpsMm.push_back(point);
        if (colored) {
            for (const auto channel : fixture.colors[i]) {
                out.put(static_cast<char>(channel));
            }
        }
    }
    for (std::size_t i = 0; i < fixture.indices.size(); i += 3) {
        out.put(3);
        for (int corner = 0; corner < 3; ++corner) {
            writeWord(out, fixture.indices[i + corner]);
        }
    }
    out.close();
    if (!out) {
        throw std::runtime_error("Could not write synthetic fixture " + path.string());
    }

    auto mesh = dicomnav::readMeshPly(path);
    if (mesh.indices != fixture.indices || mesh.vertices.size() != writtenLpsMm.size()) {
        throw std::runtime_error("PLY changed synthetic vertex count, face count or winding");
    }
    const auto& center = mesh.centerLpsMm;
    const std::array sourceCenter{center.x, center.y, center.z};
    for (std::size_t axis = 0; axis < sourceCenter.size(); ++axis) {
        requireClose(sourceCenter[axis], (static_cast<double>(minimum[axis]) + maximum[axis]) * 0.5,
                     "Unexpected source center in LPS millimeters");
    }
    const std::array<std::size_t, 3> lpsAxes{0, 2, 1};
    constexpr std::array directions{1, 1, -1};
    for (std::size_t axis = 0; axis < lpsAxes.size(); ++axis) {
        const auto lps = lpsAxes[axis];
        requireClose(mesh.extentMetres[axis], (static_cast<double>(maximum[lps]) - minimum[lps]) * 0.001,
                     "Unexpected model extent in meters");
        for (std::size_t i = 0; i < writtenLpsMm.size(); ++i) {
            requireClose(mesh.vertices[i].positionMetres[axis],
                         (writtenLpsMm[i][lps] - sourceCenter[lps]) * (0.001 * directions[axis]),
                         "Unexpected centered model position in meters");
        }
    }
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto& rgb = fixture.colors[i];
        const auto expected = colored ? std::array<std::uint8_t, 4>{rgb[0], rgb[1], rgb[2], 255}
                                      : std::array<std::uint8_t, 4>{};
        if (mesh.vertices[i].bakedColor != expected) {
            throw std::runtime_error("PLY changed vertex color");
        }
    }
    return mesh;
}

}  // namespace mesh_benchmark
