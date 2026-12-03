#include "dicom_validation.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <numeric>

namespace dicomnav::detail {
namespace {

// Tolerances for DICOM decimal-string rounding of synthetic image geometry.
constexpr double kDirectionTolerance = 1e-6;
constexpr double kDistanceToleranceMm = 1e-4;
constexpr double kRelativeSpacingTolerance = 1e-4;
constexpr auto kRescaleOffsetLimit = std::numeric_limits<std::int64_t>::max() / 2;
constexpr auto kRescaleSlopeLimit = kRescaleOffsetLimit / std::numeric_limits<std::uint16_t>::max();

double dot(DicomLpsDirection a, DicomLpsDirection b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

DicomLpsDirection difference(DicomLpsMillimeters a, DicomLpsMillimeters b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double norm(DicomLpsDirection direction) {
    return std::hypot(direction.x, direction.y, direction.z);
}

bool same_direction(DicomLpsDirection a, DicomLpsDirection b) {
    return norm({a.x - b.x, a.y - b.y, a.z - b.z}) <= kDirectionTolerance;
}

bool unit_direction(DicomLpsDirection direction) {
    return std::abs(norm(direction) - 1.0) <= kDirectionTolerance;
}

DicomLpsDirection slice_normal(DicomLpsDirection column, DicomLpsDirection row) {
    const DicomLpsDirection normal{column.y * row.z - column.z * row.y,
                                   column.z * row.x - column.x * row.z,
                                   column.x * row.y - column.y * row.x};
    const double length = norm(normal);
    return {normal.x / length, normal.y / length, normal.z / length};
}

bool positive_finite(double value) {
    return std::isfinite(value) && value > 0.0;
}

bool same_spacing(double a, double b) {
    const double tolerance = std::min(kDistanceToleranceMm, a * kRelativeSpacingTolerance);
    return std::abs(a - b) <= tolerance;
}

struct Decimal {
    std::int64_t coefficient;
    int power_of_ten;
};

std::optional<Decimal> parse_decimal(std::string_view value) {
    const auto first = value.find_first_not_of(' ');
    if (first == std::string_view::npos || value.size() > 16) {
        return std::nullopt;
    }
    value = value.substr(first, value.find_last_not_of(' ') - first + 1);
    const bool negative = value.front() == '-';
    if (value.front() == '+' || negative) {
        value.remove_prefix(1);
    }

    const auto exponent_position = value.find_first_of("eE");
    int exponent = 0;
    if (exponent_position != std::string_view::npos) {
        auto exponent_text = value.substr(exponent_position + 1);
        if (exponent_text.starts_with('+')) {
            exponent_text.remove_prefix(1);
            if (exponent_text.starts_with('-')) {
                return std::nullopt;
            }
        }
        const auto end = exponent_text.data() + exponent_text.size();
        const auto result = std::from_chars(exponent_text.data(), end, exponent);
        if (result.ec != std::errc{} || result.ptr != end || exponent < -32 || exponent > 32) {
            return std::nullopt;
        }
        value = value.substr(0, exponent_position);
    }

    std::int64_t coefficient = 0;
    unsigned digits = 0;
    bool decimal_point = false;
    for (const char character : value) {
        if (character == '.' && !decimal_point) {
            decimal_point = true;
        } else if (character >= '0' && character <= '9') {
            coefficient = coefficient * 10 + (character - '0');
            ++digits;
            exponent -= decimal_point;
        } else {
            return std::nullopt;
        }
    }
    if (digits == 0) {
        return std::nullopt;
    }
    if (coefficient == 0) {
        return Decimal{0, 0};
    }
    while (coefficient % 10 == 0) {
        coefficient /= 10;
        ++exponent;
    }
    return Decimal{negative ? -coefficient : coefficient, exponent};
}

std::optional<std::int64_t> scale_decimal(std::int64_t coefficient, int power, std::int64_t limit) {
    if (coefficient < -limit || coefficient > limit) {
        return std::nullopt;
    }
    for (int digit = 0; digit < power; ++digit) {
        if (coefficient < -limit / 10 || coefficient > limit / 10) {
            return std::nullopt;
        }
        coefficient *= 10;
    }
    return coefficient;
}

std::int32_t unpack_sample(std::uint16_t stored, std::int32_t sample_range, bool signed_samples) {
    const std::int32_t sample = stored & (sample_range - 1);
    return signed_samples && sample >= sample_range / 2 ? sample - sample_range : sample;
}

std::int32_t code_offset(unsigned bits_stored, bool signed_samples) {
    return !signed_samples && bits_stored == 16 ? 32768 : 0;
}

}  // namespace

DicomGeometryResult validate_dicom_geometry(std::span<const DicomSliceGeometry> slices) {
    if (slices.size() < 2 || slices.size() > std::numeric_limits<std::uint32_t>::max()) {
        return {.diagnostic = "A CT series requires at least two slice files and a supported slice count."};
    }
    const auto& reference = slices.front();
    const auto& column = reference.column_direction;
    const auto& row = reference.row_direction;
    if (!unit_direction(column) || !unit_direction(row) ||
        std::abs(dot(column, row)) > kDirectionTolerance) {
        return {.diagnostic = "Image Orientation (Patient) must specify orthogonal unit directions."};
    }
    const auto reference_normal = slice_normal(column, row);

    struct SliceProjection {
        std::size_t index;
        double millimeters;
    };
    std::vector<SliceProjection> projected;
    projected.reserve(slices.size());
    for (std::size_t index = 0; index < slices.size(); ++index) {
        const auto& slice = slices[index];
        if (!slice.columns || !slice.rows || slice.columns != reference.columns ||
            slice.rows != reference.rows) {
            return {.diagnostic = "The CT series has missing or inconsistent Rows or Columns."};
        }
        if (!positive_finite(slice.column_spacing_mm) || !positive_finite(slice.row_spacing_mm)) {
            return {.diagnostic = "The CT series has invalid Pixel Spacing."};
        }
        if (!unit_direction(slice.column_direction) || !unit_direction(slice.row_direction) ||
            std::abs(dot(slice.column_direction, slice.row_direction)) > kDirectionTolerance) {
            return {.diagnostic = "Image Orientation (Patient) must specify orthogonal unit directions."};
        }
        const double projection = dot(reference_normal, difference(slice.position, reference.position));
        if (!std::isfinite(projection)) {
            return {.diagnostic = "The CT series has an invalid Image Position (Patient)."};
        }
        projected.push_back({index, projection});
    }
    std::ranges::sort(projected, {}, &SliceProjection::millimeters);

    const auto& first = slices[projected.front().index];
    const auto& last = slices[projected.back().index];
    const auto normal = slice_normal(first.column_direction, first.row_direction);
    const double spacing = dot(normal, difference(last.position, first.position)) /
                           static_cast<double>(slices.size() - 1);
    if (!positive_finite(spacing)) {
        return {.diagnostic = "The CT series has duplicate or invalid slice positions."};
    }

    DicomGeometryResult result;
    result.geometry = {{first.columns, first.rows, static_cast<std::uint32_t>(slices.size())},
                       {first.column_spacing_mm, first.row_spacing_mm, spacing},
                       first.position, first.column_direction, first.row_direction, normal};
    result.order.reserve(slices.size());
    for (std::size_t sorted_index = 0; sorted_index < slices.size(); ++sorted_index) {
        const auto& entry = projected[sorted_index];
        const auto& slice = slices[entry.index];
        if (sorted_index > 0) {
            const auto& previous = slices[projected[sorted_index - 1].index];
            const double gap = dot(normal, difference(slice.position, previous.position));
            if (!(gap > 0.0)) {
                return {.diagnostic = "The CT series has duplicate slice positions."};
            }
            if (!same_spacing(spacing, gap)) {
                return {.diagnostic = "The CT series has irregular spacing between slice positions."};
            }
        }
        if (!same_direction(slice.column_direction, first.column_direction) ||
            !same_direction(slice.row_direction, first.row_direction)) {
            return {.diagnostic = "The CT series has inconsistent Image Orientation (Patient)."};
        }
        if (!same_spacing(first.column_spacing_mm, slice.column_spacing_mm) ||
            !same_spacing(first.row_spacing_mm, slice.row_spacing_mm)) {
            return {.diagnostic = "The CT series has inconsistent Pixel Spacing."};
        }
        if (slice.spacing_between_slices_mm &&
            (!positive_finite(*slice.spacing_between_slices_mm) ||
             !same_spacing(spacing, *slice.spacing_between_slices_mm))) {
            return {.diagnostic = "Spacing Between Slices disagrees with Image Position (Patient)."};
        }
        const auto expected = result.geometry.voxel_center_mm(0, 0, static_cast<std::uint32_t>(sorted_index));
        if (!(norm(difference(slice.position, expected)) <= kDistanceToleranceMm)) {
            return {.diagnostic = "The CT slice positions do not form a regular orthogonal grid."};
        }
        result.order.push_back(entry.index);
    }
    return result;
}

std::optional<DicomHuRescale> dicom_hu_rescale(std::string_view slope, std::string_view intercept) {
    const auto multiplier = parse_decimal(slope);
    const auto offset = parse_decimal(intercept);
    if (!multiplier || !offset || multiplier->coefficient == 0) {
        return std::nullopt;
    }

    // Compute the decimal transform exactly. Reserve half of the int64 range for each addend
    // and allow every possible 16-bit stored sample without overflow.
    const int denominator_power = -std::min({0, multiplier->power_of_ten, offset->power_of_ten});
    const auto denominator = scale_decimal(1, denominator_power, std::numeric_limits<std::int64_t>::max());
    const auto scaled_slope = scale_decimal(multiplier->coefficient,
        multiplier->power_of_ten + denominator_power, kRescaleSlopeLimit);
    const auto scaled_offset = scale_decimal(offset->coefficient,
        offset->power_of_ten + denominator_power, kRescaleOffsetLimit);
    if (!denominator || !scaled_slope || !scaled_offset) {
        return std::nullopt;
    }
    return DicomHuRescale{*scaled_slope, *scaled_offset, *denominator};
}

bool decode_dicom_hu(std::span<const std::uint16_t> stored, unsigned bits_stored,
                     bool signed_samples, DicomHuRescale rescale, std::span<std::int16_t> hu) {
    if (stored.size() != hu.size() || bits_stored < 1 || bits_stored > 16 ||
        rescale.denominator <= 0 || rescale.slope < -kRescaleSlopeLimit ||
        rescale.slope > kRescaleSlopeLimit || rescale.intercept < -kRescaleOffsetLimit ||
        rescale.intercept > kRescaleOffsetLimit) {
        return false;
    }
    const std::int32_t sample_range = std::int32_t{1} << bits_stored;
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const auto sample = unpack_sample(stored[index], sample_range, signed_samples);
        const std::int64_t numerator = rescale.slope * sample + rescale.intercept;
        const std::int64_t hounsfield = numerator / rescale.denominator;
        if (numerator % rescale.denominator != 0 || hounsfield < std::numeric_limits<std::int16_t>::min() ||
            hounsfield > std::numeric_limits<std::int16_t>::max()) {
            return false;
        }
        hu[index] = static_cast<std::int16_t>(hounsfield);
    }
    return true;
}

DicomHuTransform packed_dicom_hu_transform(unsigned bits_stored, bool signed_samples,
                                           DicomHuRescale rescale) {
    rescale.intercept += code_offset(bits_stored, signed_samples) * rescale.slope;
    const auto divisor = std::gcd(std::gcd(rescale.slope, rescale.intercept), rescale.denominator);
    return {rescale.slope / divisor, rescale.intercept / divisor, rescale.denominator / divisor};
}

void decode_dicom_samples(std::span<const std::uint16_t> stored, unsigned bits_stored,
                          bool signed_samples, std::span<std::int16_t> decoded) {
    const auto sample_range = std::int32_t{1} << bits_stored;
    const auto offset = code_offset(bits_stored, signed_samples);
    std::ranges::transform(stored, decoded.begin(), [&](std::uint16_t sample) {
        return static_cast<std::int16_t>(unpack_sample(sample, sample_range, signed_samples) - offset);
    });
}

bool materialize_integral_dicom_hu(std::span<std::int16_t> samples, DicomHuTransform transform) {
    if (transform == DicomHuTransform{}) {
        return true;
    }
    if (std::ranges::any_of(samples, [&](std::int16_t sample) {
        const auto numerator = transform.hu_numerator(sample);
        const auto value = numerator / transform.denominator;
        return numerator % transform.denominator != 0 || value < std::numeric_limits<std::int16_t>::min() ||
            value > std::numeric_limits<std::int16_t>::max();
    })) {
        return false;
    }
    for (auto& sample : samples) {
        sample = static_cast<std::int16_t>(transform.hu_numerator(sample) / transform.denominator);
    }
    return true;
}

}  // namespace dicomnav::detail
