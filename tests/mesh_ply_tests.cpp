#include "mesh_ply.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void writeWord(std::ostream& out, std::uint32_t word) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.put(static_cast<char>((word >> shift) & 0xff));
    }
}

void writePly(const std::filesystem::path& path, float firstX = 80, std::uint32_t lastIndex = 2,
              bool truncate = false, bool withLps = true, char faceCorners = 3) {
    std::ofstream out(path, std::ios::binary);
    out << "ply\nformat binary_little_endian 1.0\n";
    if (withLps) {
        out << "comment vertex coordinates: DICOM patient LPS, millimeters\n";
    }
    out << "element vertex 3\nproperty float x\nproperty float y\nproperty float z\n"
           "element face 1\nproperty list uchar int vertex_indices\nend_header\n";
    const std::array positions{
        firstX, 100.0f, 200.0f,
        120.0f, 100.0f, 200.0f,
        80.0f, 100.0f, 230.0f,
    };
    for (const float coordinate : positions) {
        writeWord(out, std::bit_cast<std::uint32_t>(coordinate));
    }
    out.put(faceCorners);
    writeWord(out, 0);
    writeWord(out, 1);
    if (!truncate) {
        writeWord(out, lastIndex);
    }
    out.close();
    require(out.good(), "Could not write synthetic test fixture");
}

bool rejects(const std::filesystem::path& path) {
    try {
        dicomnav::readMeshPly(path);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2, "Need a synthetic fixture path");
        const std::filesystem::path path(argv[1]);
        writePly(path);
        const auto mesh = dicomnav::readMeshPly(path);
        require(mesh.vertices.size() == 3 && mesh.indices == std::vector<std::uint32_t>{0, 1, 2},
                "The PLY triangle winding and indices must be preserved");
        require(std::abs(mesh.extentMetres[0] - 0.04f) < 1e-6f &&
                    std::abs(mesh.extentMetres[1] - 0.03f) < 1e-6f && mesh.extentMetres[2] == 0,
                "The physical extent must be converted from millimetres");
        const auto& position = mesh.vertices[0].positionMetres;
        require(std::abs(position[0] + 0.02f) < 1e-6f && std::abs(position[1] + 0.015f) < 1e-6f &&
                    position[2] == 0,
                "The inspection coordinate basis must center the DICOM LPS vertices");
        for (const auto& vertex : mesh.vertices) {
            require(vertex.normal == std::array{0.0f, 0.0f, 1.0f}, "Expected anterior-facing normals");
        }
        writePly(path, std::numeric_limits<float>::quiet_NaN());
        require(rejects(path), "Nonfinite position accepted");
        writePly(path, 80, 3);
        require(rejects(path), "Out-of-range index accepted");
        writePly(path, 80, 2, true);
        require(rejects(path), "Truncated PLY accepted");
        writePly(path, 80, 2, false, false);
        require(rejects(path), "PLY with unspecified coordinates accepted");
        writePly(path, 80, 2, false, true, 4);
        require(rejects(path), "Nontriangle face accepted");
        std::filesystem::remove(path);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
