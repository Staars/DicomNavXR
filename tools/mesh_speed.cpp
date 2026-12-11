#include "mesh_ply.hpp"
#include "meshoptimizer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;
using dicomnav::MeshPlyLpsGeometry;
using dicomnav::MeshPlyLpsVertex;
using LpsPoint = std::array<float, 3>;
using Rgb = std::array<float, 3>;

constexpr std::array errorLimitsMm{0.75f, 1.5f};
constexpr float relativeErrorLimit = 0.02f;
constexpr float colorWeightMm = 3.0f;

struct Bounds {
    LpsPoint minimum, maximum;
    bool operator==(const Bounds&) const = default;
};

Bounds bounds(const std::vector<MeshPlyLpsVertex>& vertices) {
    Bounds result{vertices.front().positionLpsMm, vertices.front().positionLpsMm};
    for (const auto& vertex : vertices) {
        for (std::size_t axis = 0; axis < vertex.positionLpsMm.size(); ++axis) {
            result.minimum[axis] = std::min(result.minimum[axis], vertex.positionLpsMm[axis]);
            result.maximum[axis] = std::max(result.maximum[axis], vertex.positionLpsMm[axis]);
        }
    }
    return result;
}

bool lockBounds(const MeshPlyLpsGeometry& mesh, const Bounds& source, std::vector<unsigned char>& locks) {
    const auto missing = mesh.vertices.size();
    std::array lower{missing, missing, missing};
    std::array upper{missing, missing, missing};
    for (const auto index : mesh.indices) {
        const auto& position = mesh.vertices[index].positionLpsMm;
        for (std::size_t axis = 0; axis < position.size(); ++axis) {
            if (lower[axis] == missing && position[axis] == source.minimum[axis]) {
                lower[axis] = index;
            }
            if (upper[axis] == missing && position[axis] == source.maximum[axis]) {
                upper[axis] = index;
            }
        }
    }
    // Quest centers each mesh using its stored bounds, including paired imports.
    for (std::size_t axis = 0; axis < lower.size(); ++axis) {
        if (lower[axis] == missing || upper[axis] == missing) {
            return false;
        }
        if (source.minimum[axis] != source.maximum[axis]) {
            locks[lower[axis]] = locks[upper[axis]] = meshopt_SimplifyVertex_Lock;
        }
    }
    return true;
}

std::vector<Rgb> normalizedColors(const MeshPlyLpsGeometry& mesh) {
    std::vector<Rgb> colors;
    if (mesh.hasColors) {
        colors.reserve(mesh.vertices.size());
        for (const auto& vertex : mesh.vertices) {
            colors.push_back({vertex.rgb[0] / 255.0f, vertex.rgb[1] / 255.0f, vertex.rgb[2] / 255.0f});
        }
    }
    return colors;
}

void writeWord(unsigned char* destination, std::uint32_t word) {
    for (unsigned byte = 0; byte < 4; ++byte) {
        destination[byte] = static_cast<unsigned char>(word >> (8 * byte));
    }
}

template <std::size_t maxRecordBytes, class WriteRecord>
void writeRecords(std::ofstream& output, std::size_t count, std::size_t recordBytes, WriteRecord writeRecord) {
    constexpr std::size_t batchSize = 4096;
    std::array<unsigned char, batchSize * maxRecordBytes> buffer;
    for (std::size_t first = 0; first < count;) {
        const auto batch = std::min(batchSize, count - first);
        for (std::size_t i = 0; i < batch; ++i) {
            writeRecord(first + i, buffer.data() + i * recordBytes);
        }
        output.write(reinterpret_cast<const char*>(buffer.data()), batch * recordBytes);
        first += batch;
    }
}

void writePly(const fs::path& path, const MeshPlyLpsGeometry& mesh) {
    std::ofstream output;
    output.exceptions(std::ios::failbit | std::ios::badbit);
    output.open(path, std::ios::binary);
    output << "ply\nformat binary_little_endian 1.0\n"
           << "comment vertex coordinates: DICOM patient LPS, millimeters\n"
           << "element vertex " << mesh.vertices.size() << "\n"
           << "property float x\nproperty float y\nproperty float z\n";
    if (mesh.hasColors) {
        output << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    }
    output << "element face " << mesh.indices.size() / 3 << "\n"
           << "property list uchar int vertex_indices\nend_header\n";

    writeRecords<15>(output, mesh.vertices.size(), mesh.hasColors ? 15 : 12, [&](std::size_t i, auto* record) {
        const auto& vertex = mesh.vertices[i];
        for (std::size_t axis = 0; axis < vertex.positionLpsMm.size(); ++axis) {
            writeWord(record + axis * 4, std::bit_cast<std::uint32_t>(vertex.positionLpsMm[axis]));
        }
        if (mesh.hasColors) {
            std::copy(vertex.rgb.begin(), vertex.rgb.end(), record + 12);
        }
    });
    writeRecords<13>(output, mesh.indices.size() / 3, 13, [&](std::size_t i, auto* record) {
        record[0] = 3;
        for (std::size_t corner = 0; corner < 3; ++corner) {
            writeWord(record + 1 + corner * 4, mesh.indices[3 * i + corner]);
        }
    });
    output.close();
}

fs::path unusedDestination(const fs::path& path) {
    if (path.filename().empty() || path.filename() == "." || path.filename() == "..") {
        throw std::runtime_error("Invalid output file name");
    }
    const auto directory = fs::canonical(path.has_parent_path() ? path.parent_path() : fs::path("."));
    const auto destination = directory / path.filename();
    if (fs::exists(fs::symlink_status(destination))) {
        throw std::runtime_error("Output already exists");
    }
    return destination;
}

class StagedPly {
public:
    explicit StagedPly(fs::path destination) : destination_(std::move(destination)) {}
    StagedPly(const StagedPly&) = delete;
    StagedPly& operator=(const StagedPly&) = delete;

    ~StagedPly() {
        std::error_code error;
        if (published_ && fs::equivalent(staged_, destination_, error)) {
            fs::remove(destination_, error);
        }
        if (!staged_.empty()) {
            fs::remove(staged_, error);
        }
        if (!temporaryDirectory_.empty()) {
            fs::remove(temporaryDirectory_, error);
        }
    }

    const fs::path& stage() {
        auto name = (destination_.parent_path() / ".mesh-speed.XXXXXX").string();
        if (!mkdtemp(name.data())) {
            throw std::runtime_error("Could not stage the exported PLY");
        }
        temporaryDirectory_ = name;
        staged_ = temporaryDirectory_ / "mesh.ply";
        return staged_;
    }

    void publish() {
        if (ready) {
            // The complete file becomes visible atomically. An existing name causes the link to fail.
            fs::create_hard_link(staged_, destination_);
            published_ = true;
        }
    }

    void keepPublished() { published_ = false; }

    bool ready = false;

private:
    fs::path destination_;
    fs::path temporaryDirectory_;
    fs::path staged_;
    bool published_ = false;
};

void compactMesh(const fs::path& sourcePath, const std::array<fs::path, 2>& destinationPaths) {
    const auto firstDestination = unusedDestination(destinationPaths[0]);
    const auto secondDestination = unusedDestination(destinationPaths[1]);
    if (firstDestination == secondDestination) {
        throw std::runtime_error("Mesh output paths must be distinct");
    }

    const auto source = dicomnav::readMeshPlyLps(sourcePath);
    const auto faceCount = source.indices.size() / 3;
    if (faceCount < 2) {
        return;
    }
    const auto* positions = source.vertices.front().positionLpsMm.data();
    const auto vertexStride = sizeof(MeshPlyLpsVertex);
    const auto scaleMm = meshopt_simplifyScale(positions, source.vertices.size(), vertexStride);
    if (scaleMm < std::numeric_limits<float>::min() || !std::isfinite(scaleMm)) {
        return;
    }
    const auto sourceBounds = bounds(source.vertices);
    std::vector<unsigned char> locks(source.vertices.size());
    if (!lockBounds(source, sourceBounds, locks)) {
        return;
    }

    const auto colors = normalizedColors(source);
    const float colorWeight = std::min(1.0f, colorWeightMm / scaleMm);
    const std::array weights{colorWeight, colorWeight, colorWeight};
    std::array staged{StagedPly(firstDestination), StagedPly(secondDestination)};
    auto smallestSize = fs::file_size(sourcePath);
    auto smallestIndexCount = source.indices.size();
    for (std::size_t level = 0; level < staged.size(); ++level) {
        MeshPlyLpsGeometry candidate;
        candidate.hasColors = source.hasColors;
        candidate.indices.resize(source.indices.size());
        const auto targetIndices = 3 * std::max<std::size_t>(1, faceCount >> (level + 1));
        const float targetError = std::min(relativeErrorLimit, errorLimitsMm[level] / scaleMm);
        float error = 0;
        const auto indexCount = meshopt_simplifyWithAttributes(
            candidate.indices.data(), source.indices.data(), source.indices.size(), positions, source.vertices.size(),
            vertexStride, colors.empty() ? nullptr : colors.front().data(), sizeof(Rgb), weights.data(),
            colors.empty() ? 0 : weights.size(), locks.data(), targetIndices, targetError, meshopt_SimplifyLockBorder,
            &error);
        if (indexCount > source.indices.size() || indexCount % 3 != 0 || !std::isfinite(error) || error < 0) {
            throw std::runtime_error("Invalid simplification result");
        }
        if (indexCount == 0 || indexCount >= smallestIndexCount || error > targetError) {
            continue;
        }
        candidate.indices.resize(indexCount);
        candidate.vertices.resize(source.vertices.size());
        const auto compactCount = meshopt_optimizeVertexFetch(candidate.vertices.data(), candidate.indices.data(),
                                                             candidate.indices.size(), source.vertices.data(),
                                                             source.vertices.size(), vertexStride);
        candidate.vertices.resize(compactCount);
        if (candidate.vertices.empty() || bounds(candidate.vertices) != sourceBounds) {
            continue;
        }

        const auto& temporary = staged[level].stage();
        writePly(temporary, candidate);
        const auto size = fs::file_size(temporary);
        if (size < smallestSize) {
            staged[level].ready = true;
            smallestSize = size;
            smallestIndexCount = indexCount;
        }
    }
    for (auto& level : staged) {
        level.publish();
    }
    for (auto& level : staged) {
        level.keepPublished();
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::cerr << "Usage: mesh_speed <selected.ply> <speed-1.ply> <speed-2.ply>\n";
        return 2;
    }
    try {
        compactMesh(argv[1], {argv[2], argv[3]});
    } catch (const std::exception&) {
        std::cerr << "Mesh speed export failed. Check the source PLY and output destinations.\n";
        return 1;
    }
}
