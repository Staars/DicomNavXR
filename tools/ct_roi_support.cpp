#include <dcmtk/config/osconfig.h>
#include <dcmtk/dcmdata/dctk.h>

#include "ct_roi_support.hpp"
#include "hybrid_envelope.hpp"
#include "viewer_voi.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <stdexcept>
#include <string>
#include <utility>
#include <uuid/uuid.h>

namespace dicomnav::roi {
namespace {

namespace fs = std::filesystem;

std::vector<fs::path> series_files(const fs::path& directory) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.is_regular_file() && !entry.path().filename().native().starts_with('.')) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

std::string decimal(double value) {
    if (std::isfinite(value)) {
        // DICOM DS allows 16 characters per value. Use the shortest round-tripping string where possible.
        char buffer[16];
        const auto shortest = std::to_chars(buffer, buffer + sizeof(buffer), value);
        if (shortest.ec == std::errc{}) {
            return {buffer, shortest.ptr};
        }
        for (int digits = 16; digits > 0; --digits) {
            const auto formatted = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                                 std::chars_format::general, digits);
            if (formatted.ec == std::errc{}) {
                return {buffer, formatted.ptr};
            }
        }
    }
    throw std::runtime_error("A crop coordinate cannot be encoded as a DICOM Decimal String.");
}

template <typename... T>
std::string decimals(double first, T... next) {
    return (decimal(first) + ... + ('\\' + decimal(next)));
}

std::string new_uid() {
    uuid_t uuid;
    uuid_generate_random(uuid);
    // Convert the UUID's big-endian value to the decimal representation defined by DICOM PS3.5 B.2.
    __uint128_t number = 0;
    for (const auto byte : uuid) {
        number = (number << 8) | byte;
    }
    std::string digits;
    do {
        digits.push_back(static_cast<char>('0' + number % 10));
        number /= 10;
    } while (number);
    std::ranges::reverse(digits);
    return "2.25." + digits;
}

class StagingDirectory {
public:
    explicit StagingDirectory(const fs::path& parent) {
        auto pattern = (parent / ".ct-roi-XXXXXX").native();
        if (!mkdtemp(pattern.data())) {
            throw std::runtime_error("Cannot create a staging directory beside the output.");
        }
        staged_ = std::move(pattern);
    }

    StagingDirectory(const StagingDirectory&) = delete;
    StagingDirectory& operator=(const StagingDirectory&) = delete;

    ~StagingDirectory() {
        if (!staged_.empty()) {
            std::error_code ignored;
            fs::remove_all(staged_, ignored);
        }
    }

    const fs::path& staged() const { return staged_; }

    void publish(const fs::path& output) {
        if (renamex_np(staged_.c_str(), output.c_str(), RENAME_EXCL) != 0) {
            throw std::runtime_error("Cannot publish the crop to the new output directory.");
        }
        staged_.clear();
    }

private:
    fs::path staged_;
};

StagingDirectory stage_new_output(const fs::path& output) {
    if (output.filename().empty() || fs::exists(fs::symlink_status(output))) {
        throw std::runtime_error("Use a new output directory with an existing parent directory.");
    }
    return StagingDirectory(output.parent_path());
}

void check(OFCondition result) {
    if (result.bad()) {
        throw std::runtime_error("DCMTK could not write a derived CT slice.");
    }
}

std::size_t row_offset(Extent3u size, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    return (static_cast<std::size_t>(z) * size.y + y) * size.x + x;
}

void require_crop_fits(Extent3u dimensions, VoxelBox box) {
    const auto [width, height, depth] = dimensions;
    const auto& [first, size] = box;
    if (!size.x || !size.y || size.z < 2 || first.x >= width || first.y >= height || first.z >= depth ||
        size.x > width - first.x || size.y > height - first.y || size.z > depth - first.z) {
        throw std::runtime_error("The voxel box must fit inside the source grid and retain at least two slices.");
    }
}

bool matches_exported_crop(const DicomVolume& source, VoxelBox box, const DicomVolume& written) {
    const auto& [first, size] = box;
    const auto& [x, y, z] = written.geometry.dimensions;
    if (x != size.x || y != size.y || z != size.z) {
        return false;
    }
    constexpr double position_tolerance_mm = 1e-6;  // DICOM Decimal String round-trip.
    for (const auto& corner : {Extent3u{0, 0, 0}, Extent3u{x - 1, 0, 0},
                               Extent3u{0, y - 1, 0}, Extent3u{0, 0, z - 1}}) {
        const auto expected = source.geometry.voxel_center_mm(first.x + corner.x, first.y + corner.y,
                                                               first.z + corner.z);
        const auto actual = written.geometry.voxel_center_mm(corner.x, corner.y, corner.z);
        if (std::abs(expected.x - actual.x) > position_tolerance_mm ||
            std::abs(expected.y - actual.y) > position_tolerance_mm ||
            std::abs(expected.z - actual.z) > position_tolerance_mm) {
            return false;
        }
    }
    for (std::uint32_t slice = 0; slice < z; ++slice) {
        for (std::uint32_t row = 0; row < y; ++row) {
            const auto offset = row_offset(source.geometry.dimensions, first.x, first.y + row, first.z + slice);
            const auto output = row_offset(size, 0, row, slice);
            if (!std::equal(source.hu.data() + offset, source.hu.data() + offset + x,
                            written.hu.data() + output)) {
                return false;
            }
        }
    }
    return true;
}

std::string write_crop(const fs::path& directory, const dicomnav::DicomVolume& source, VoxelBox box,
                       const char* derivation_description) {
    const auto& [first, size] = box;
    const auto& geometry = source.geometry;
    const auto [sx, sy, sz] = geometry.spacing;
    const auto [cx, cy, cz] = geometry.column_direction;
    const auto [rx, ry, rz] = geometry.row_direction;
    const auto study = new_uid();
    const auto series = new_uid();
    const auto frame = new_uid();
    const auto orientation = decimals(cx, cy, cz, rx, ry, rz);
    const auto pixel_spacing = decimals(sy, sx);
    const auto slice_spacing = decimal(sz);

    std::vector<Uint16> pixels(static_cast<std::size_t>(size.x) * size.y);
    for (std::uint32_t z = 0; z < size.z; ++z) {
        DcmFileFormat file;
        auto& dataset = *file.getDataset();
        const auto instance_uid = new_uid();
        const auto instance_number = std::to_string(z + 1);
        const auto [px, py, pz] = geometry.voxel_center_mm(first.x, first.y, first.z + z);
        const auto position = decimals(px, py, pz);

        const std::pair<DcmTagKey, const char*> text_attributes[]{
            {DCM_SOPClassUID, UID_CTImageStorage}, {DCM_SOPInstanceUID, instance_uid.c_str()},
            {DCM_ImageType, "DERIVED\\SECONDARY\\AXIAL"}, {DCM_Modality, "CT"},
            {DCM_Manufacturer, "DicomNavXR"}, {DCM_DerivationDescription, derivation_description},
            {DCM_StudyInstanceUID, study.c_str()}, {DCM_SeriesInstanceUID, series.c_str()},
            {DCM_FrameOfReferenceUID, frame.c_str()}, {DCM_SeriesNumber, "1"},
            {DCM_InstanceNumber, instance_number.c_str()}, {DCM_StudyID, ""},
            {DCM_StudyDate, ""}, {DCM_StudyTime, ""}, {DCM_AccessionNumber, ""},
            {DCM_ReferringPhysicianName, ""}, {DCM_PatientName, ""}, {DCM_PatientID, ""},
            {DCM_PatientBirthDate, ""}, {DCM_PatientSex, ""}, {DCM_PositionReferenceIndicator, ""},
            {DCM_AcquisitionNumber, ""}, {DCM_PatientPosition, ""}, {DCM_KVP, ""}, {DCM_SliceThickness, ""},
            {DCM_ImagePositionPatient, position.c_str()}, {DCM_ImageOrientationPatient, orientation.c_str()},
            {DCM_PixelSpacing, pixel_spacing.c_str()}, {DCM_SpacingBetweenSlices, slice_spacing.c_str()},
            {DCM_PhotometricInterpretation, "MONOCHROME2"}, {DCM_RescaleType, "HU"},
            {DCM_RescaleIntercept, "0"}, {DCM_RescaleSlope, "1"},
        };
        for (const auto& [tag, value] : text_attributes) {
            check(dataset.putAndInsertString(tag, value));
        }
        const std::pair<DcmTagKey, Uint16> unsigned_attributes[]{
            {DCM_Columns, static_cast<Uint16>(size.x)}, {DCM_Rows, static_cast<Uint16>(size.y)},
            {DCM_SamplesPerPixel, 1}, {DCM_BitsAllocated, 16}, {DCM_BitsStored, 16},
            {DCM_HighBit, 15}, {DCM_PixelRepresentation, 1},
        };
        for (const auto& [tag, value] : unsigned_attributes) {
            check(dataset.putAndInsertUint16(tag, value));
        }
        // Preserve every signed HU as its two's-complement DICOM word.
        for (std::uint32_t y = 0; y < size.y; ++y) {
            const auto offset = row_offset(geometry.dimensions, first.x, first.y + y, first.z + z);
            std::transform(source.hu.data() + offset, source.hu.data() + offset + size.x,
                           pixels.data() + static_cast<std::size_t>(y) * size.x,
                           [](std::int16_t hu) { return static_cast<Uint16>(hu); });
        }
        check(dataset.putAndInsertUint16Array(DCM_PixelData, pixels.data(), pixels.size()));
        const auto path = directory / ("slice-" + instance_number + ".dcm");
        check(file.saveFile(path.c_str(), EXS_LittleEndianExplicit));
    }
    return series;
}

void write_verified_envelope(const fs::path& path, const dicomnav::xr::HybridEnvelope& surface,
                             const dicomnav::xr::HybridEnvelope& descriptor, const DicomSeriesGeometry& geometry) {
    using namespace dicomnav::xr;
    {
        std::ofstream out(path);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.imbue(std::locale::classic());
        out << (descriptor.crop ? localCropEnvelopeHeader : localEnvelopeHeader) << '\n'
            << "# SeriesInstanceUID " << descriptor.seriesUid << '\n';
        if (descriptor.crop) {
            const auto& source = descriptor.crop->sourceDimensions;
            const auto& first = descriptor.crop->firstVoxel;
            out << sourceVoxelBoxPrefix << source.x << ' ' << source.y << ' ' << source.z << ' '
                << first.x << ' ' << first.y << ' ' << first.z << '\n';
        }
        out << std::setprecision(std::numeric_limits<double>::max_digits10);
        for (const auto& [x, y, z] : surface.vertices) {
            out << "v " << x << ' ' << y << ' ' << z << '\n';
        }
        for (const auto& [a, b, c] : surface.triangles) {
            out << "f " << a + 1 << ' ' << b + 1 << ' ' << c + 1 << '\n';
        }
        out.close();
    }
    constexpr std::uintmax_t maxObjBytes = 2 * 1024 * 1024;
    if (fs::file_size(path) > maxObjBytes) {
        throw std::runtime_error("The prepared envelope exceeds the staged hybrid byte limit.");
    }
    const auto parsed = readHybridEnvelope(path);
    for (const auto& vertex : parsed.vertices) {
        envelopePointInVolume(vertex, geometry, parsed.crop);
    }
}

}  // namespace

DicomImportResult import_directory(const fs::path& directory, const DicomProgressCallback& progress,
                                   DicomHuStorage hu_storage) {
    return import_dicom_series(series_files(directory), nullptr, progress, {}, hu_storage);
}

VoxelBox centered_box(const DicomSeriesGeometry& geometry, const std::array<double, 3>& size_mm) {
    const auto count_for = [](double requested, double spacing, std::uint32_t limit) {
        const double voxels = requested / spacing;
        // Avoid adding a voxel when binary division lands one ULP above an integer.
        const double count = std::max(1.0, std::ceil(std::nextafter(voxels, 0.0)));
        if (!std::isfinite(requested) || requested <= 0 || count > limit) {
            throw std::runtime_error("The requested physical size must fit inside the source grid.");
        }
        return static_cast<std::uint32_t>(count);
    };
    const auto [width, height, depth] = geometry.dimensions;
    const auto [sx, sy, sz] = geometry.spacing;
    const Extent3u size{count_for(size_mm[0], sx, width), count_for(size_mm[1], sy, height),
                        count_for(size_mm[2], sz, depth)};
    if (size.z < 2) {
        throw std::runtime_error("The crop must retain at least two slices for DICOM import.");
    }
    return {{(width - size.x) / 2, (height - size.y) / 2, (depth - size.z) / 2}, size};
}

DicomSeriesGeometry export_crop(const fs::path& directory, const DicomVolume& source, VoxelBox box) {
    require_crop_fits(source.geometry.dimensions, box);
    auto output = stage_new_output(directory);
    write_crop(output.staged(), source, box, "Voxel crop");
    const auto written = import_directory(output.staged());
    if (!written.volume) {
        throw std::runtime_error("The derived CT series could not be re-imported: " + written.diagnostic);
    }
    output.publish(directory);
    return written.volume->geometry;
}

void export_hybrid(const fs::path& directory, const DicomVolume& source,
                   const dicomnav::xr::HybridEnvelope& envelope, bool reduced, std::optional<VoxelBox> crop) {
    using namespace dicomnav::xr;
    constexpr std::size_t maxSlices = 1024;
    constexpr std::uintmax_t maxDicomBytes = 160 * 1024 * 1024;
    const auto sourceSize = source.geometry.dimensions;
    const auto box = crop.value_or(VoxelBox{{0, 0, 0}, sourceSize});
    require_crop_fits(sourceSize, box);
    const auto size = box.size;
    if (size.z > maxSlices || std::uint64_t{size.x} * size.y * size.z > maxDicomBytes / sizeof(std::int16_t)) {
        throw std::runtime_error("The CT volume exceeds the staged hybrid DICOM limits. Reduce or crop the volume.");
    }

    auto output = stage_new_output(directory);
    const auto dicom = output.staged() / "dicom";
    fs::create_directory(dicom);
    const auto uid = write_crop(dicom, source, box, reduced ? "Maximum-bin reduction for local hybrid viewer" :
                                crop ? "Voxel crop for local hybrid viewer" : "Local hybrid viewer");
    const auto files = series_files(dicom);
    std::uintmax_t remaining = maxDicomBytes;
    for (const auto& file : files) {
        const auto bytes = fs::file_size(file);
        if (bytes > remaining) {
            throw std::runtime_error("The prepared DICOM series exceeds the staged hybrid byte limit.");
        }
        remaining -= bytes;
    }
    HybridEnvelope descriptor{.seriesUid = uid, .synthetic = false};
    if (crop) {
        descriptor.crop = HybridSourceCrop{sourceSize, box.first};
    }
    const auto written = import_dicom_series(files, nullptr, {}, descriptor.seriesMatch());
    if (!written.volume || !matches_exported_crop(source, box, *written.volume)) {
        throw std::runtime_error("The prepared hybrid series failed round-trip verification.");
    }
    write_verified_envelope(output.staged() / "envelope.obj", envelope, descriptor, written.volume->geometry);
    output.publish(directory);
}

void refresh_hybrid_envelope(const fs::path& directory, const DicomVolume& source,
                             const dicomnav::xr::HybridEnvelope& envelope, bool reduced) {
    const auto current = directory / "envelope.obj";
    const auto descriptor = dicomnav::xr::readHybridEnvelope(current);
    if (descriptor.synthetic) {
        throw std::runtime_error("Envelope refresh requires a package prepared by ct_hybrid.");
    }
    const auto written = import_dicom_series(series_files(directory / "dicom"), nullptr, {}, descriptor.seriesMatch());
    if (!written.volume) {
        throw std::runtime_error("The staged envelope and DICOM series do not match.");
    }

    const auto sourceSize = source.geometry.dimensions;
    VoxelBox box{{0, 0, 0}, sourceSize};
    if (descriptor.crop) {
        const auto dimensions = descriptor.crop->sourceDimensions;
        if (reduced || dimensions.x != sourceSize.x || dimensions.y != sourceSize.y || dimensions.z != sourceSize.z) {
            throw std::runtime_error("A cropped package requires the original source raster and volume factor 1.");
        }
        box = {descriptor.crop->firstVoxel, written.volume->geometry.dimensions};
        require_crop_fits(sourceSize, box);
    }
    if (!matches_exported_crop(source, box, *written.volume)) {
        throw std::runtime_error("The source raster and volume factor do not match the staged DICOM series.");
    }

    StagingDirectory output(directory);
    const auto replacement = output.staged() / "envelope.obj";
    write_verified_envelope(replacement, envelope, descriptor, written.volume->geometry);
    fs::rename(replacement, current);
}

}  // namespace dicomnav::roi
