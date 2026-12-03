#if DICOMNAV_ENABLE_DICOM
#include <dcmtk/config/osconfig.h>
#include <dcmtk/dcmdata/dctk.h>
#include <dcmtk/dcmdata/dcvrui.h>
#include <dcmtk/oflog/oflog.h>
#endif

#include "dicom_series.hpp"

#if DICOMNAV_ENABLE_DICOM
#include "dicom_validation.hpp"
#include "volume.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace dicomnav {
namespace {

struct SeriesIdentity {
    std::string study;
    std::string series;
    std::string frame;

    bool operator==(const SeriesIdentity&) const = default;
};

struct Slice {
    std::unique_ptr<DcmFileFormat> file;
    detail::DicomHuRescale rescale{};
    unsigned bits_stored{};
    bool signed_samples{};
};

std::optional<DicomHuTransform> shared_packed_transform(std::span<const Slice> slices) {
    const auto packed = [](const Slice& slice) {
        return detail::packed_dicom_hu_transform(slice.bits_stored, slice.signed_samples, slice.rescale);
    };
    const auto transform = packed(slices.front());
    if (!transform.valid_for_int16() || !std::ranges::all_of(slices, [&](const Slice& slice) {
        return packed(slice) == transform;
    })) {
        return std::nullopt;
    }
    return transform;
}

DcmElement* element(DcmItem& item, const DcmTagKey& tag) {
    DcmElement* value = nullptr;
    return item.findAndGetElement(tag, value).good() ? value : nullptr;
}

std::optional<std::string> string_value(DcmItem& item, const DcmTagKey& tag, DcmEVR vr) {
    auto* value = element(item, tag);
    OFString text;
    if (!value || value->getVR() != vr || value->getVM() != 1 ||
        value->getOFString(text, 0).bad() || text.empty()) {
        return std::nullopt;
    }
    // getOFString removes the legal trailing NUL from a UID even with automatic correction off.
    const auto validity = vr == EVR_UI ? DcmUniqueIdentifier::checkStringValue(text, "1") : value->checkValue("1");
    if (validity.bad()) {
        return std::nullopt;
    }
    return std::string(text.c_str(), text.size());
}

bool is_synthetic_fixture(DcmItem& dataset) {
    const auto id = string_value(dataset, DCM_PatientID, EVR_LO);
    return (id == "DICOMNAVXR-TEST" || id == "LIVERNAVXR-TEST") &&
           string_value(dataset, DCM_PatientName, EVR_PN) == "SYNTHETIC^PHANTOM";
}

template <std::size_t N>
bool decimal_values(DcmItem& item, const DcmTagKey& tag, std::array<double, N>& output) {
    auto* value = element(item, tag);
    if (!value || value->getVR() != EVR_DS || value->getVM() != N || value->checkValue("1-n").bad()) {
        return false;
    }
    for (std::size_t index = 0; index < N; ++index) {
        if (value->getFloat64(output[index], index).bad() || !std::isfinite(output[index])) {
            return false;
        }
    }
    return true;
}

bool read_us(DcmItem& item, const DcmTagKey& tag, Uint16& output) {
    auto* value = element(item, tag);
    return value && value->getVR() == EVR_US && value->getVM() == 1 && value->getUint16(output).good();
}

bool supports_hu(DcmDataset& dataset) {
    auto* image_type = element(dataset, DCM_ImageType);
    OFString image_origin;
    OFString image_kind;
    if (!image_type || image_type->getVR() != EVR_CS || image_type->getVM() < 3 ||
        image_type->checkValue("3-n").bad() ||
        image_type->getOFString(image_origin, 0).bad() || image_type->getOFString(image_kind, 2).bad() ||
        image_kind != "AXIAL") {
        return false;
    }
    if (image_origin != "ORIGINAL" && image_origin != "DERIVED") {
        return false;
    }
    if (dataset.tagExists(DCM_RescaleType)) {
        return string_value(dataset, DCM_RescaleType, EVR_LO) == "HU";
    }
    return image_origin == "ORIGINAL" && (!dataset.tagExists(DCM_MultienergyCTAcquisition) ||
           string_value(dataset, DCM_MultienergyCTAcquisition, EVR_CS) == "NO");
}

std::string_view read_slice_geometry(DcmDataset& dataset, detail::DicomSliceGeometry& geometry) {
    if (dataset.tagExists(DCM_AnatomicalOrientationType) &&
        string_value(dataset, DCM_AnatomicalOrientationType, EVR_CS) != "BIPED") {
        return "Only BIPED DICOM LPS coordinates are supported.";
    }
    Uint16 columns{}, rows{};
    if (!read_us(dataset, DCM_Columns, columns) || !read_us(dataset, DCM_Rows, rows)) {
        return "Missing or invalid CT Rows or Columns.";
    }
    std::array<double, 2> spacing{};
    std::array<double, 3> position{};
    std::array<double, 6> orientation{};
    if (!decimal_values(dataset, DCM_PixelSpacing, spacing)) {
        return "Missing or invalid Pixel Spacing.";
    }
    if (!decimal_values(dataset, DCM_ImagePositionPatient, position)) {
        return "Missing or invalid Image Position (Patient).";
    }
    if (!decimal_values(dataset, DCM_ImageOrientationPatient, orientation)) {
        return "Missing or invalid Image Orientation (Patient).";
    }
    geometry = {columns, rows, spacing[1], spacing[0],
                {position[0], position[1], position[2]},
                {orientation[0], orientation[1], orientation[2]},
                {orientation[3], orientation[4], orientation[5]}, std::nullopt};
    if (dataset.tagExists(DCM_SpacingBetweenSlices)) {
        std::array<double, 1> slice_spacing{};
        if (!decimal_values(dataset, DCM_SpacingBetweenSlices, slice_spacing)) {
            return "Invalid Spacing Between Slices.";
        }
        geometry.spacing_between_slices_mm = slice_spacing.front();
    }
    return {};
}

std::string_view read_slice_pixels(DcmDataset& dataset, Slice& slice) {
    Uint16 samples{}, allocated{}, stored{}, high_bit{}, representation{};
    if (auto* frames = element(dataset, DCM_NumberOfFrames)) {
        Sint32 count{};
        if (frames->getVR() != EVR_IS || frames->getVM() != 1 || frames->checkValue("1").bad() ||
            frames->getSint32(count).bad() || count != 1) {
            return "Only single-frame CT images are supported.";
        }
    }
    if (string_value(dataset, DCM_PhotometricInterpretation, EVR_CS) != "MONOCHROME2" ||
        !read_us(dataset, DCM_SamplesPerPixel, samples) || samples != 1 ||
        !read_us(dataset, DCM_BitsAllocated, allocated) || allocated != 16 ||
        !read_us(dataset, DCM_BitsStored, stored) || stored < 12 || stored > 16 ||
        !read_us(dataset, DCM_HighBit, high_bit) || high_bit != stored - 1 ||
        !read_us(dataset, DCM_PixelRepresentation, representation) || representation > 1 ||
        dataset.tagExists(DCM_FloatPixelData) || dataset.tagExists(DCM_DoubleFloatPixelData)) {
        return "Only 16-bit monochrome CT pixel encoding is supported.";
    }
    if (!supports_hu(dataset) || dataset.tagExists(DCM_ModalityLUTSequence)) {
        return "The CT slice must declare a linear conversion to Hounsfield units.";
    }
    const auto slope = string_value(dataset, DCM_RescaleSlope, EVR_DS);
    const auto intercept = string_value(dataset, DCM_RescaleIntercept, EVR_DS);
    const auto rescale = slope && intercept ? detail::dicom_hu_rescale(*slope, *intercept) : std::nullopt;
    if (!rescale) {
        return "Missing, invalid or unsupported Rescale Slope or Rescale Intercept.";
    }
    slice.bits_stored = stored;
    slice.signed_samples = representation == 1;
    slice.rescale = *rescale;
    return {};
}

DicomImportResult failed(std::string_view diagnostic) {
    return {std::nullopt, std::string(diagnostic)};
}

DicomImportResult load_series(std::span<const std::filesystem::path> files,
                              DicomGeometryCallback on_geometry_validated,
                              const DicomProgressCallback& on_progress,
                              DicomSeriesMatch expected_series, DicomHuStorage hu_storage) {
    if (files.size() < 2 || files.size() > std::numeric_limits<std::uint32_t>::max()) {
        return failed("A CT series requires at least two slice files and a supported slice count.");
    }
    static const bool configured = [] {
        // Upstream diagnostics can include filenames and attribute values.
        OFLog::configure(OFLogger::OFF_LOG_LEVEL);
        dcmEnableAutomaticInputDataCorrection.set(OFFalse);
        return true;
    }();
    (void)configured;

    std::optional<SeriesIdentity> series_identity;
    std::unordered_set<std::string> instances;
    std::vector<detail::DicomSliceGeometry> slice_geometry;
    std::vector<Slice> slices;
    slice_geometry.reserve(files.size());
    slices.reserve(files.size());

    for (const auto& path : files) {
        Slice slice;
        slice.file = std::make_unique<DcmFileFormat>();
        // DCMTK defers large pixel values until findAndGetUint16Array below.
        constexpr Uint32 max_immediate_read = 1024;
        if (slice.file->loadFile(path.c_str(), EXS_Unknown, EGL_noChange, max_immediate_read,
                                ERM_fileOnly).bad()) {
            return failed("A slice is unreadable as a DICOM file with a Part 10 meta header.");
        }
        auto& dataset = *slice.file->getDataset();
        auto& meta = *slice.file->getMetaInfo();
        const auto transfer_syntax = string_value(meta, DCM_TransferSyntaxUID, EVR_UI);
        const auto xfer = dataset.getOriginalXfer();
        if (!transfer_syntax || DcmXfer(transfer_syntax->c_str()).getXfer() != xfer ||
            (xfer != EXS_LittleEndianExplicit && xfer != EXS_LittleEndianImplicit &&
             xfer != EXS_BigEndianExplicit)) {
            return failed("Only uncompressed implicit or explicit VR Little Endian and explicit VR Big Endian are supported.");
        }

        const auto instance = string_value(dataset, DCM_SOPInstanceUID, EVR_UI);
        const auto sop_class = string_value(dataset, DCM_SOPClassUID, EVR_UI);
        if (sop_class != UID_CTImageStorage || string_value(meta, DCM_MediaStorageSOPClassUID, EVR_UI) != sop_class ||
            !instance || string_value(meta, DCM_MediaStorageSOPInstanceUID, EVR_UI) != instance ||
            string_value(dataset, DCM_Modality, EVR_CS) != "CT") {
            return failed("Each file must identify a classic CT Image Storage instance consistently.");
        }
        const auto study = string_value(dataset, DCM_StudyInstanceUID, EVR_UI);
        const auto series = string_value(dataset, DCM_SeriesInstanceUID, EVR_UI);
        const auto frame = string_value(dataset, DCM_FrameOfReferenceUID, EVR_UI);
        if (!study || !series || !frame) {
            return failed("Missing or invalid Study, Series or Frame of Reference UID.");
        }
        if ((!expected_series.uid.empty() && *series != expected_series.uid) ||
            (expected_series.synthetic_only && !is_synthetic_fixture(dataset))) {
            return failed("The CT series does not match the hybrid envelope.");
        }
        const SeriesIdentity identity{*study, *series, *frame};
        if (series_identity && *series_identity != identity) {
            return failed("All CT slices must belong to one study, one series and one Frame of Reference.");
        }
        series_identity = identity;
        if (!instances.insert(*instance).second) {
            return failed("The CT series contains duplicate SOP instances.");
        }

        detail::DicomSliceGeometry geometry{};
        if (const auto diagnostic = read_slice_geometry(dataset, geometry); !diagnostic.empty()) {
            return failed(diagnostic);
        }
        if (const auto diagnostic = read_slice_pixels(dataset, slice); !diagnostic.empty()) {
            return failed(diagnostic);
        }
        const auto expected = volume_bytes(geometry.columns, geometry.rows, 1, sizeof(Uint16));
        auto* pixels = element(dataset, DCM_PixelData);
        if (!expected || !pixels || pixels->getVR() != EVR_OW || pixels->getLength() != *expected) {
            return failed("The CT Pixel Data length or representation disagrees with Rows and Columns.");
        }
        slice_geometry.push_back(geometry);
        slices.push_back(std::move(slice));
        if (on_progress) {
            on_progress(slices.size(), 2 * files.size());
        }
    }

    auto checked = detail::validate_dicom_geometry(slice_geometry);
    if (!checked.diagnostic.empty()) {
        return failed(checked.diagnostic);
    }
    if (on_geometry_validated) {
        on_geometry_validated(checked.geometry);
    }
    const auto& dims = checked.geometry.dimensions;
    const auto count = volume_bytes(dims.x, dims.y, dims.z, 1);
    DicomVolume result{checked.geometry, {}};
    if (!count || *count > result.hu.max_size()) {
        return failed("The CT series is too large for a contiguous HU volume.");
    }
    result.hu.resize(static_cast<std::size_t>(*count));
    const std::size_t slice_count = static_cast<std::size_t>(dims.x) * dims.y;
    const auto shared_transform = hu_storage == DicomHuStorage::AllowAffine
        ? shared_packed_transform(slices) : std::nullopt;
    for (std::size_t z = 0; z < checked.order.size(); ++z) {
        auto& slice = slices[checked.order[z]];
        const Uint16* pixels = nullptr;
        unsigned long pixel_count = 0;
        if (slice.file->getDataset()->findAndGetUint16Array(DCM_PixelData, pixels, &pixel_count).bad() ||
            !pixels || pixel_count != slice_count) {
            return failed("A CT pixel array could not be read completely.");
        }
        auto output = std::span{result.hu}.subspan(z * slice_count, slice_count);
        if (shared_transform) {
            detail::decode_dicom_samples({pixels, slice_count}, slice.bits_stored, slice.signed_samples, output);
        } else if (!detail::decode_dicom_hu({pixels, slice_count}, slice.bits_stored, slice.signed_samples,
                                            slice.rescale, output)) {
            return failed(hu_storage == DicomHuStorage::AllowAffine
                ? "Fractional or out-of-range HU require one shared positive rescale across the CT series."
                : "Rescaled HU must be exactly representable as signed 16-bit integers.");
        }
        slice.file.reset();
        if (on_progress) {
            on_progress(files.size() + z + 1, 2 * files.size());
        }
    }
    if (shared_transform && !detail::materialize_integral_dicom_hu(result.hu, *shared_transform)) {
        result.hu_transform = *shared_transform;
    }
    return {std::move(result), {}};
}

}  // namespace

DicomImportResult import_dicom_series(std::span<const std::filesystem::path> files,
                                     DicomGeometryCallback on_geometry_validated,
                                     const DicomProgressCallback& on_progress,
                                     DicomSeriesMatch expected_series, DicomHuStorage hu_storage) {
    try {
        return load_series(files, on_geometry_validated, on_progress, expected_series, hu_storage);
    } catch (const std::bad_alloc&) {
        return failed("There is insufficient memory to import the CT series.");
    } catch (const std::length_error&) {
        return failed("The CT series exceeds supported import sizes.");
    }
}

}  // namespace dicomnav
#else
namespace dicomnav {

DicomImportResult import_dicom_series(std::span<const std::filesystem::path>, DicomGeometryCallback,
                                     const DicomProgressCallback&, DicomSeriesMatch, DicomHuStorage) {
    return {std::nullopt, "DICOM import is unavailable in this build."};
}

}  // namespace dicomnav
#endif
