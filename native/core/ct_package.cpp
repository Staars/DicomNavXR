#include "ct_package.hpp"

#include "dicom_reduction.hpp"
#include "viewer_voi.hpp"
#include "volume.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace dicomnav {
namespace {

// All supported host and headset targets use these representations.
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);

constexpr std::array magic{'L', 'V', 'R', 'C', 'T', '\r', '\n', '\x1a'};
constexpr std::uint32_t integral_hu_version = 1;
constexpr std::uint32_t affine_hu_version = 2;
constexpr std::uint64_t header_bytes = 184;
constexpr std::uint64_t affine_hu_bytes = 3 * sizeof(std::int64_t);
constexpr std::uint64_t checksum_bytes = sizeof(std::uint32_t);
constexpr std::uint64_t vertex_bytes = 3 * sizeof(double);
constexpr std::uint64_t triangle_bytes = 3 * sizeof(std::uint32_t);
constexpr std::size_t chunk_samples = 128 * 1024;

struct Layout {
    DicomSeriesGeometry source{};
    CtVoxelBox crop{};
    std::uint32_t factor{};
    CtPackageFilter filter{};
    std::uint32_t vertices{};
    std::uint32_t triangles{};
    DicomHuTransform hu_transform{};
};

std::runtime_error invalid_package() {
    return std::runtime_error("The CT package is invalid or unsupported.");
}

constexpr auto crc_table = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t value = 0; value < table.size(); ++value) {
        std::uint32_t crc = value;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        table[value] = crc;
    }
    return table;
}();

class Crc32 {
public:
    void add(std::span<const std::byte> bytes) {
        for (auto byte : bytes) {
            value_ = (value_ >> 8) ^ crc_table[(value_ ^ std::to_integer<std::uint32_t>(byte)) & 0xff];
        }
    }

    std::uint32_t value() const { return ~value_; }

private:
    std::uint32_t value_ = ~std::uint32_t{0};
};

class Reader {
public:
    explicit Reader(const std::filesystem::path& path) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) {
            throw invalid_package();
        }
        stream_.open(path, std::ios::binary | std::ios::ate);
        const auto end = stream_.tellg();
        if (end < static_cast<std::streamoff>(header_bytes + checksum_bytes) ||
            end > static_cast<std::streamoff>(max_ct_package_bytes)) {
            throw invalid_package();
        }
        size = static_cast<std::uint64_t>(end);
        stream_.seekg(0);
    }

    template <class T>
    void read(std::span<T> values, bool checksum = true) {
        const auto bytes = std::as_writable_bytes(values);
        if (!stream_.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
            throw invalid_package();
        }
        if (checksum) {
            crc_.add(bytes);
        }
    }

    template <class T>
    T scalar(bool checksum = true) {
        T value{};
        read(std::span(&value, 1), checksum);
        return value;
    }

    template <class T, std::size_t N>
    std::array<T, N> array() {
        std::array<T, N> values{};
        read(std::span<T>(values));
        return values;
    }

    void finish() {
        if (scalar<std::uint32_t>(false) != crc_.value() ||
            stream_.peek() != std::char_traits<char>::eof() || stream_.bad()) {
            throw invalid_package();
        }
    }

    std::uint64_t size{};

private:
    std::ifstream stream_;
    Crc32 crc_;
};

class Writer {
public:
    explicit Writer(const std::filesystem::path& path) : stream_(path, std::ios::binary) {
        stream_.exceptions(std::ios::failbit | std::ios::badbit);
    }

    template <class T>
    void write(std::span<const T> values, bool checksum = true) {
        const auto bytes = std::as_bytes(values);
        stream_.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (checksum) {
            crc_.add(bytes);
        }
    }

    template <class T>
    void scalar(T value, bool checksum = true) {
        write(std::span<const T>(&value, 1), checksum);
    }

    template <class T, std::size_t N>
    void array(const std::array<T, N>& values) {
        write(std::span<const T>(values));
    }

    void finish() {
        scalar(crc_.value(), false);
        stream_.close();
    }

private:
    std::ofstream stream_;
    Crc32 crc_;
};

template <class T>
T read_xyz(Reader& reader) {
    const auto [x, y, z] = reader.array<decltype(T::x), 3>();
    return {x, y, z};
}

void write_xyz(Writer& writer, const auto& xyz) {
    writer.array(std::array{xyz.x, xyz.y, xyz.z});
}

constexpr bool valid_filter(std::uint32_t factor, CtPackageFilter filter) {
    return factor == 1 ? filter == CtPackageFilter::Native
                       : filter == CtPackageFilter::Maximum || filter == CtPackageFilter::Mean;
}

Layout read_layout(Reader& reader) {
    if (reader.array<char, magic.size()>() != magic) {
        throw invalid_package();
    }
    const auto version = reader.scalar<std::uint32_t>();
    if (version != integral_hu_version && version != affine_hu_version) {
        throw invalid_package();
    }
    Layout layout;
    layout.factor = reader.scalar<std::uint32_t>();
    layout.filter = static_cast<CtPackageFilter>(reader.scalar<std::uint32_t>());
    if (!valid_filter(layout.factor, layout.filter)) {
        throw invalid_package();
    }
    layout.source.dimensions = read_xyz<Extent3u>(reader);
    layout.crop.first = read_xyz<Extent3u>(reader);
    layout.crop.past_last = read_xyz<Extent3u>(reader);
    layout.source.spacing = read_xyz<DicomSpacingMillimeters>(reader);
    layout.source.first_voxel_center = read_xyz<DicomLpsMillimeters>(reader);
    layout.source.column_direction = read_xyz<DicomLpsDirection>(reader);
    layout.source.row_direction = read_xyz<DicomLpsDirection>(reader);
    layout.source.slice_direction = read_xyz<DicomLpsDirection>(reader);
    layout.vertices = reader.scalar<std::uint32_t>();
    layout.triangles = reader.scalar<std::uint32_t>();
    if (version == affine_hu_version) {
        const auto [slope, intercept, denominator] = reader.array<std::int64_t, 3>();
        layout.hu_transform = {slope, intercept, denominator};
        if (layout.hu_transform == DicomHuTransform{} || !layout.hu_transform.valid_for_int16()) {
            throw invalid_package();
        }
    }
    return layout;
}

void write_layout(Writer& writer, const Layout& layout) {
    const bool affine_hu = layout.hu_transform != DicomHuTransform{};
    writer.array(magic);
    writer.scalar(affine_hu ? affine_hu_version : integral_hu_version);
    writer.scalar(layout.factor);
    writer.scalar(static_cast<std::uint32_t>(layout.filter));
    write_xyz(writer, layout.source.dimensions);
    write_xyz(writer, layout.crop.first);
    write_xyz(writer, layout.crop.past_last);
    write_xyz(writer, layout.source.spacing);
    write_xyz(writer, layout.source.first_voxel_center);
    write_xyz(writer, layout.source.column_direction);
    write_xyz(writer, layout.source.row_direction);
    write_xyz(writer, layout.source.slice_direction);
    writer.scalar(layout.vertices);
    writer.scalar(layout.triangles);
    if (affine_hu) {
        const auto& [slope, intercept, denominator] = layout.hu_transform;
        writer.array(std::array{slope, intercept, denominator});
    }
}

bool finite(const auto& xyz) {
    return std::isfinite(xyz.x) && std::isfinite(xyz.y) && std::isfinite(xyz.z);
}

bool same_extent(Extent3u a, Extent3u b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

void validate_geometry(const DicomSeriesGeometry& geometry) {
    const auto [width, height, depth] = geometry.dimensions;
    const auto [sx, sy, sz] = geometry.spacing;
    if (!width || !height || !depth || !finite(geometry.spacing) ||
        sx <= 0.0 || sy <= 0.0 || sz <= 0.0 ||
        !finite(geometry.first_voxel_center) || !finite(geometry.voxel_center_mm(width - 1, height - 1, depth - 1))) {
        throw invalid_package();
    }
    for (const double mm : {width * sx, height * sy, depth * sz}) {
        const double metres = mm / 1000.0;
        if (metres > std::numeric_limits<float>::max() || static_cast<float>(metres) <= 0.0f) {
            throw invalid_package();
        }
    }

    // Match the source importer's unit-direction and orthogonality tolerance.
    constexpr double tolerance = 1e-6;
    const auto& c = geometry.column_direction;
    const auto& r = geometry.row_direction;
    const auto& s = geometry.slice_direction;
    const DicomLpsDirection cross{c.y * r.z - c.z * r.y, c.z * r.x - c.x * r.z, c.x * r.y - c.y * r.x};
    const double cross_length = std::hypot(cross.x, cross.y, cross.z);
    if (!finite(c) || !finite(r) || !finite(s) || cross_length == 0.0 ||
        std::abs(std::hypot(c.x, c.y, c.z) - 1.0) > tolerance ||
        std::abs(std::hypot(r.x, r.y, r.z) - 1.0) > tolerance ||
        std::abs(c.x * r.x + c.y * r.y + c.z * r.z) > tolerance ||
        std::hypot(s.x - cross.x / cross_length, s.y - cross.y / cross_length,
                   s.z - cross.z / cross_length) > tolerance) {
        throw invalid_package();
    }
}

std::uint64_t voxel_bytes(Extent3u dimensions) {
    const auto bytes = volume_bytes(dimensions.x, dimensions.y, dimensions.z, sizeof(std::int16_t));
    if (!bytes) {
        throw invalid_package();
    }
    return *bytes;
}

std::uint64_t package_bytes(const Layout& layout, std::uint64_t hu_bytes) {
    if (!valid_dicom_reduction_factor(layout.factor) ||
        layout.vertices > dicomnav::xr::maxEnvelopeVertices || layout.triangles > dicomnav::xr::maxEnvelopeTriangles ||
        (layout.vertices == 0) != (layout.triangles == 0)) {
        throw invalid_package();
    }
    const auto transform_bytes = layout.hu_transform == DicomHuTransform{} ? 0 : affine_hu_bytes;
    const auto overhead = header_bytes + transform_bytes + checksum_bytes +
        layout.vertices * vertex_bytes + layout.triangles * triangle_bytes;
    if (hu_bytes > max_ct_package_bytes - overhead) {
        throw std::runtime_error("The CT package exceeds the size limit. Crop or reduce the CT.");
    }
    return overhead + hu_bytes;
}

std::optional<dicomnav::xr::HybridSourceCrop> envelope_crop(const Layout& layout, Extent3u retained) {
    if (same_extent(retained, layout.source.dimensions)) {
        return std::nullopt;
    }
    return dicomnav::xr::HybridSourceCrop{layout.source.dimensions, layout.crop.first, retained};
}

void validate_envelope(const dicomnav::xr::HybridEnvelope& envelope, const DicomSeriesGeometry& prepared,
                       const std::optional<dicomnav::xr::HybridSourceCrop>& crop) {
    const auto coordinates = [&](const DicomLpsMillimeters& point) {
        return dicomnav::xr::envelopePointInVolume(point, prepared, crop);
    };
    for (const auto& point : envelope.vertices) {
        coordinates(point);
    }
    for (const auto& [a, b, c] : envelope.triangles) {
        if (a == b || a == c || b == c || std::max({a, b, c}) >= envelope.vertices.size()) {
            throw invalid_package();
        }
    }
}

CtPackage read_package(const std::filesystem::path& path, bool keep_voxels, const DicomProgressCallback& progress) {
    Reader reader(path);
    const auto layout = read_layout(reader);
    if (!valid_dicom_reduction_factor(layout.factor)) {
        throw invalid_package();
    }
    validate_geometry(layout.source);
    const auto cropped = cropped_ct_geometry(layout.source, layout.crop);
    const auto prepared = reduced_dicom_geometry(cropped, layout.factor);
    validate_geometry(prepared);
    const auto hu_bytes = voxel_bytes(prepared.dimensions);
    if (package_bytes(layout, hu_bytes) != reader.size) {
        throw invalid_package();
    }

    CtPackage package{{prepared, {}, layout.hu_transform}, {.synthetic = false}, layout.factor, layout.filter};
    auto& hu = package.volume.hu;
    const auto samples = static_cast<std::size_t>(hu_bytes / sizeof(std::int16_t));
    hu.resize(keep_voxels ? samples : 0);
    std::vector<std::int16_t> scratch(keep_voxels ? 0 : std::min(samples, chunk_samples));
    for (std::size_t offset = 0; offset < samples;) {
        const auto count = std::min(chunk_samples, samples - offset);
        auto* destination = keep_voxels ? hu.data() + offset : scratch.data();
        reader.read(std::span(destination, count));
        offset += count;
        if (progress) {
            progress(offset * sizeof(std::int16_t), hu_bytes);
        }
    }

    auto& envelope = package.envelope;
    envelope.crop = envelope_crop(layout, cropped.dimensions);
    envelope.vertices.resize(layout.vertices);
    envelope.triangles.resize(layout.triangles);
    for (auto& vertex : envelope.vertices) {
        vertex = read_xyz<DicomLpsMillimeters>(reader);
    }
    for (auto& triangle : envelope.triangles) {
        const auto [a, b, c] = reader.array<std::uint32_t, 3>();
        triangle = {a, b, c};
    }
    reader.finish();
    validate_envelope(envelope, prepared, envelope.crop);
    return package;
}

}  // namespace

DicomSeriesGeometry cropped_ct_geometry(const DicomSeriesGeometry& source, CtVoxelBox crop) {
    const auto& [first, past_last] = crop;
    const auto& [width, height, depth] = source.dimensions;
    if (first.x >= past_last.x || first.y >= past_last.y || first.z >= past_last.z ||
        past_last.x > width || past_last.y > height || past_last.z > depth) {
        throw std::runtime_error("The nonempty voxel crop must fit inside the CT source grid.");
    }
    auto geometry = source;
    geometry.dimensions = {past_last.x - first.x, past_last.y - first.y, past_last.z - first.z};
    geometry.first_voxel_center = source.voxel_center_mm(first.x, first.y, first.z);
    return geometry;
}

CtPackage read_ct_package(const std::filesystem::path& path, const DicomProgressCallback& progress) {
    return read_package(path, true, progress);
}

void verify_ct_package(const std::filesystem::path& path) {
    read_package(path, false, {});
}

void write_ct_package(const std::filesystem::path& path, const DicomSeriesGeometry& source, CtVoxelBox crop,
                      std::uint32_t factor, CtPackageFilter filter, std::span<const std::int16_t> hu,
                      const dicomnav::xr::HybridEnvelope& envelope, DicomHuTransform hu_transform) {
    if (!valid_dicom_reduction_factor(factor) || !valid_filter(factor, filter) ||
        envelope.vertices.size() > dicomnav::xr::maxEnvelopeVertices ||
        envelope.triangles.size() > dicomnav::xr::maxEnvelopeTriangles || !hu_transform.valid_for_int16()) {
        throw invalid_package();
    }
    const Layout layout{source, crop, factor, filter, static_cast<std::uint32_t>(envelope.vertices.size()),
                        static_cast<std::uint32_t>(envelope.triangles.size()), hu_transform};
    validate_geometry(source);
    const auto cropped = cropped_ct_geometry(source, crop);
    const auto prepared = reduced_dicom_geometry(cropped, factor);
    validate_geometry(prepared);
    const auto hu_bytes = voxel_bytes(prepared.dimensions);
    package_bytes(layout, hu_bytes);
    if (hu_bytes / sizeof(std::int16_t) != hu.size()) {
        throw invalid_package();
    }
    validate_envelope(envelope, prepared, envelope_crop(layout, cropped.dimensions));

    Writer writer(path);
    write_layout(writer, layout);
    for (std::size_t offset = 0; offset < hu.size();) {
        const auto count = std::min(chunk_samples, hu.size() - offset);
        writer.write(hu.subspan(offset, count));
        offset += count;
    }
    for (const auto& vertex : envelope.vertices) {
        write_xyz(writer, vertex);
    }
    for (const auto& [a, b, c] : envelope.triangles) {
        writer.array(std::array{static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b),
                                static_cast<std::uint32_t>(c)});
    }
    writer.finish();
}

}  // namespace dicomnav
