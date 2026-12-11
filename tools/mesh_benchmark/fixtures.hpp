#pragma once

#include "mesh_ply.hpp"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace mesh_benchmark {

struct Vec3 {
    double x, y, z;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

using Index = std::uint32_t;
using Rgb = std::array<std::uint8_t, 3>;

struct Fixture {
    std::string name;
    std::vector<Vec3> positionsLpsMm;
    std::vector<Rgb> colors;
    std::vector<Index> indices;
    std::size_t components;
    std::size_t boundaryEdges;
};

std::vector<Fixture> makeFixtures();
dicomnav::MeshInspectionGeometry writeAndCheckPly(const std::filesystem::path& path,
                                                 const Fixture& fixture, bool colored);

}  // namespace mesh_benchmark
