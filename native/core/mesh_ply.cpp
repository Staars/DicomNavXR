#include "mesh_ply.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string_view>

namespace dicomnav {
namespace {

// Matches the MLX_DCM Quest transfer limit.
constexpr std::uint64_t maxPlyBytes = 128 * 1024 * 1024;
constexpr std::size_t maxHeaderBytes = 512;
constexpr std::size_t positionBytes = 12;
constexpr std::size_t coloredVertexBytes = positionBytes + 3;
constexpr std::size_t faceRecordBytes = 13;
constexpr double mmToMetres = 0.001;
using LpsMillimetres = std::array<float, 3>;

[[noreturn]] void rejectMesh() {
    throw std::runtime_error("The mesh is not a valid MLX_DCM PLY export.");
}

std::string_view nextLine(std::string_view& header) {
    const auto newline = header.find('\n');
    if (newline == std::string_view::npos) {
        rejectMesh();
    }
    const auto line = header.substr(0, newline);
    header.remove_prefix(newline + 1);
    return line;
}

void expectLine(std::string_view& header, std::string_view expected) {
    if (nextLine(header) != expected) {
        rejectMesh();
    }
}

std::uint64_t elementCount(std::string_view& header, std::string_view element) {
    auto line = nextLine(header);
    if (!line.starts_with(element)) {
        rejectMesh();
    }
    line.remove_prefix(element.size());
    std::uint64_t count = 0;
    const auto [end, error] = std::from_chars(line.data(), line.data() + line.size(), count);
    if (error != std::errc{} || end != line.data() + line.size() || count == 0 || count > maxPlyBytes) {
        rejectMesh();
    }
    return count;
}

std::uint32_t littleEndianWord(const unsigned char* bytes) {
    return std::uint32_t(bytes[0]) | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

LpsMillimetres readPoint(const unsigned char* record) {
    LpsMillimetres point{};
    for (std::size_t axis = 0; axis < point.size(); ++axis) {
        point[axis] = std::bit_cast<float>(littleEndianWord(record + 4 * axis));
        if (!std::isfinite(point[axis])) {
            rejectMesh();
        }
    }
    return point;
}

template <class ReadRecord>
void readRecords(std::ifstream& input, std::size_t count, std::size_t recordBytes, ReadRecord readRecord) {
    constexpr std::size_t batchSize = 4096;
    std::array<unsigned char, batchSize * coloredVertexBytes> buffer;
    for (std::size_t first = 0; first < count;) {
        const auto batch = std::min(batchSize, count - first);
        if (!input.read(reinterpret_cast<char*>(buffer.data()), batch * recordBytes)) {
            rejectMesh();
        }
        for (std::size_t i = 0; i < batch; ++i) {
            readRecord(first + i, buffer.data() + i * recordBytes);
        }
        first += batch;
    }
}

struct PlyLayout {
    std::size_t vertexCount;
    std::size_t faceCount;
    std::size_t vertexRecordBytes;
    std::streamoff headerBytes;
    bool hasColors;
};

PlyLayout readLayout(std::ifstream& input) {
    static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
    const auto size = input.tellg();
    if (size <= 0 || size > maxPlyBytes || !input.seekg(0)) {
        rejectMesh();
    }
    std::array<char, maxHeaderBytes> prefix;
    const auto prefixBytes = std::min<std::streamoff>(size, prefix.size());
    if (!input.read(prefix.data(), prefixBytes)) {
        rejectMesh();
    }
    std::string_view header(prefix.data(), static_cast<std::size_t>(prefixBytes));
    expectLine(header, "ply");
    expectLine(header, "format binary_little_endian 1.0");
    expectLine(header, "comment vertex coordinates: DICOM patient LPS, millimeters");
    const auto vertexCount = static_cast<std::size_t>(elementCount(header, "element vertex "));
    expectLine(header, "property float x");
    expectLine(header, "property float y");
    expectLine(header, "property float z");
    const bool hasColors = header.starts_with("property uchar red\n");
    if (hasColors) {
        expectLine(header, "property uchar red");
        expectLine(header, "property uchar green");
        expectLine(header, "property uchar blue");
    }
    const auto faceCount = static_cast<std::size_t>(elementCount(header, "element face "));
    expectLine(header, "property list uchar int vertex_indices");
    expectLine(header, "end_header");
    const auto vertexRecordBytes = hasColors ? coloredVertexBytes : positionBytes;
    const auto headerBytes = prefixBytes - static_cast<std::streamoff>(header.size());
    if (static_cast<std::uint64_t>(size - headerBytes) !=
            vertexCount * vertexRecordBytes + faceCount * faceRecordBytes ||
        !input.seekg(headerBytes)) {
        rejectMesh();
    }
    return {vertexCount, faceCount, vertexRecordBytes, headerBytes, hasColors};
}

struct LpsBounds {
    LpsMillimetres minimum{}, maximum{};

    void include(std::size_t index, const LpsMillimetres& point) {
        if (index == 0) {
            minimum = maximum = point;
        }
        for (std::size_t axis = 0; axis < point.size(); ++axis) {
            minimum[axis] = std::min(minimum[axis], point[axis]);
            maximum[axis] = std::max(maximum[axis], point[axis]);
        }
    }

    LpsMillimetres extentMetres() const {
        LpsMillimetres extent{};
        for (std::size_t axis = 0; axis < extent.size(); ++axis) {
            extent[axis] = static_cast<float>((double(maximum[axis]) - minimum[axis]) * mmToMetres);
        }
        if (std::max({extent[0], extent[1], extent[2]}) <= 0) {
            rejectMesh();
        }
        return extent;
    }
};

template <class ReadVertex>
void readVertices(std::ifstream& input, const PlyLayout& layout, ReadVertex readVertex) {
    readRecords(input, layout.vertexCount, layout.vertexRecordBytes, [&](std::size_t i, const unsigned char* record) {
        const auto point = readPoint(record);
        std::array<std::uint8_t, 3> rgb{};
        if (layout.hasColors) {
            rgb = {record[positionBytes], record[positionBytes + 1], record[positionBytes + 2]};
        }
        readVertex(i, point, rgb);
    });
}

template <class ReadFace>
void readFaces(std::ifstream& input, const PlyLayout& layout, ReadFace readFace) {
    readRecords(input, layout.faceCount, faceRecordBytes, [&](std::size_t i, const unsigned char* record) {
        if (record[0] != 3) {
            rejectMesh();
        }
        std::array<std::uint32_t, 3> triangle;
        for (std::size_t corner = 0; corner < triangle.size(); ++corner) {
            triangle[corner] = littleEndianWord(record + 1 + 4 * corner);
            if (triangle[corner] >= layout.vertexCount) {
                rejectMesh();
            }
        }
        readFace(i, triangle);
    });
}

}  // namespace

MeshPlyLpsGeometry readMeshPlyLps(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto layout = readLayout(input);
    MeshPlyLpsGeometry mesh;
    mesh.hasColors = layout.hasColors;
    mesh.vertices.resize(layout.vertexCount);
    mesh.indices.resize(layout.faceCount * 3);

    LpsBounds bounds;
    readVertices(input, layout, [&](std::size_t i, const auto& point, const auto& rgb) {
        bounds.include(i, point);
        mesh.vertices[i] = {point, rgb};
    });
    bounds.extentMetres();
    readFaces(input, layout, [&](std::size_t i, const auto& triangle) {
        std::copy(triangle.begin(), triangle.end(), mesh.indices.data() + 3 * i);
    });
    return mesh;
}

MeshInspectionGeometry readMeshPly(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto layout = readLayout(input);
    LpsBounds bounds;
    readVertices(input, layout, [&](std::size_t i, const auto& point, const auto&) {
        bounds.include(i, point);
    });

    std::array<double, 3> centerLpsMm{};
    for (std::size_t axis = 0; axis < centerLpsMm.size(); ++axis) {
        centerLpsMm[axis] = std::midpoint(double(bounds.minimum[axis]), double(bounds.maximum[axis]));
    }
    const auto extentLpsMetres = bounds.extentMetres();
    MeshInspectionGeometry mesh;
    mesh.extentMetres = {extentLpsMetres[0], extentLpsMetres[2], extentLpsMetres[1]};
    mesh.centerLpsMm = {centerLpsMm[0], centerLpsMm[1], centerLpsMm[2]};
    const float longestSideMetres = std::max({mesh.extentMetres[0], mesh.extentMetres[1], mesh.extentMetres[2]});
    if (!input.seekg(layout.headerBytes)) {
        rejectMesh();
    }
    mesh.vertices.resize(layout.vertexCount);
    mesh.indices.resize(layout.faceCount * 3);
    readVertices(input, layout, [&](std::size_t i, const auto& point, const auto& rgb) {
        auto& vertex = mesh.vertices[i];
        // X points to the patient's left, Y superior, and Z anterior.
        vertex.positionMetres = {
            static_cast<float>((point[0] - centerLpsMm[0]) * mmToMetres),
            static_cast<float>((point[2] - centerLpsMm[2]) * mmToMetres),
            static_cast<float>(-(point[1] - centerLpsMm[1]) * mmToMetres),
        };
        if (layout.hasColors) {
            vertex.bakedColor = {rgb[0], rgb[1], rgb[2], 255};
        }
    });

    readFaces(input, layout, [&](std::size_t i, const auto& triangle) {
        std::copy(triangle.begin(), triangle.end(), mesh.indices.data() + 3 * i);
        const auto& a = mesh.vertices[triangle[0]].positionMetres;
        const auto& b = mesh.vertices[triangle[1]].positionMetres;
        const auto& c = mesh.vertices[triangle[2]].positionMetres;
        std::array<float, 3> ab{}, ac{};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            ab[axis] = (b[axis] - a[axis]) / longestSideMetres;
            ac[axis] = (c[axis] - a[axis]) / longestSideMetres;
        }
        const std::array normal{
            ab[1] * ac[2] - ab[2] * ac[1],
            ab[2] * ac[0] - ab[0] * ac[2],
            ab[0] * ac[1] - ab[1] * ac[0],
        };
        for (std::size_t corner = 0; corner < 3; ++corner) {
            for (std::size_t axis = 0; axis < normal.size(); ++axis) {
                mesh.vertices[triangle[corner]].normal[axis] += normal[axis];
            }
        }
    });
    for (auto& vertex : mesh.vertices) {
        auto& normal = vertex.normal;
        const float length = std::hypot(normal[0], normal[1], normal[2]);
        if (length > 0) {
            for (auto& component : normal) {
                component /= length;
            }
        } else {
            normal = {0, 0, 1};
        }
    }
    return mesh;
}

}  // namespace dicomnav
