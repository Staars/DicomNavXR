#pragma once

#include "dicom_series.hpp"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace dicomnav::xr {

inline constexpr auto syntheticEnvelopeHeader = "# DicomNavXR synthetic envelope; DICOM LPS mm";
inline constexpr auto localEnvelopeHeader = "# DicomNavXR local CT envelope; DICOM LPS mm";
inline constexpr auto localCropEnvelopeHeader = "# DicomNavXR local CT crop envelope; DICOM LPS mm";
inline constexpr auto sourceVoxelBoxPrefix = "# SourceVoxelBox ";
inline constexpr std::size_t maxEnvelopeVertices = 16'384;
inline constexpr std::size_t maxEnvelopeTriangles = 32'768;

struct HybridSourceCrop {
    dicomnav::Extent3u sourceDimensions;
    dicomnav::Extent3u firstVoxel;
    std::optional<dicomnav::Extent3u> retainedDimensions;
};

struct HybridEnvelope {
    std::string seriesUid;
    bool synthetic = true;
    std::optional<HybridSourceCrop> crop;
    std::vector<dicomnav::DicomLpsMillimeters> vertices;
    std::vector<std::array<std::size_t, 3>> triangles;

    dicomnav::DicomSeriesMatch seriesMatch() const { return {seriesUid, synthetic}; }
};

HybridEnvelope readHybridEnvelope(const std::filesystem::path& path);

// Index of the closed skin mesh, in the unscaled volume coordinate system (metres).
class HybridEnvelopeSurface {
public:
    using Point = std::array<float, 3>;

    explicit HybridEnvelopeSurface(std::span<const Point> vertices);
    float visibility(std::span<const Point> vertices, const Point& head, float zoom) const;

private:
    struct Node {
        Point minimum;
        Point maximum;
        std::size_t first;
        std::size_t end;
        std::size_t left = 0;
        std::size_t right = 0;
    };

    std::size_t build(std::span<const Point> vertices, std::size_t first, std::size_t end);
    std::vector<std::size_t> triangles_;
    std::vector<Node> nodes_;
};

}  // namespace dicomnav::xr
