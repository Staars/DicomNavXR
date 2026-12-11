#include "ct_roi_support.hpp"
#include "dicom_reduction.hpp"
#include "hybrid_envelope.hpp"

#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

template <typename Number>
Number number(std::string_view argument) {
    Number value{};
    const auto end = argument.data() + argument.size();
    const auto [ptr, error] = std::from_chars(argument.data(), end, value);
    if (error != std::errc{} || ptr != end) {
        throw std::runtime_error("Invalid numeric hybrid export argument.");
    }
    return value;
}

int run(int argc, char** argv) {
    const bool refresh = argc == 5 && std::string_view(argv[1]) == "--refresh-envelope";
    const bool centered = argc == 8 && std::string_view(argv[4]) == "--center-mm";
    if (argc != 4 && !centered && !refresh) {
        std::cerr << "Usage: ct_hybrid <local-series-dir> <new-local-package-dir> <volume-factor>\n"
                     "       ct_hybrid <local-series-dir> <new-local-package-dir> 1 --center-mm SX SY SZ\n"
                     "       ct_hybrid --refresh-envelope <local-series-dir> <local-package-dir> <volume-factor>\n";
        return 2;
    }
    const auto inputs = argv + (refresh ? 2 : 1);
    const auto factor = number<std::uint32_t>(inputs[2]);
    if (!dicomnav::valid_dicom_preview_reduction_factor(factor)) {
        throw std::runtime_error("The volume factor must be 1, 2, 4, 8 or 16.");
    }
    if (centered && factor != 1) {
        throw std::runtime_error("A native-raster crop requires volume factor 1.");
    }
    auto input = dicomnav::roi::import_directory(inputs[0]);
    if (!input.volume) {
        throw std::runtime_error(input.diagnostic);
    }
    std::optional<dicomnav::roi::VoxelBox> crop;
    if (centered) {
        crop = dicomnav::roi::centered_box(input.volume->geometry,
                                       {number<double>(argv[5]), number<double>(argv[6]), number<double>(argv[7])});
    }
    const auto envelope = dicomnav::roi::make_envelope(*input.volume);
    if (factor != 1) {
        *input.volume = dicomnav::reduce_dicom_volume(*input.volume, factor, dicomnav::DicomReductionFilter::Maximum);
    }
    if (refresh) {
        dicomnav::roi::refresh_hybrid_envelope(inputs[1], *input.volume, envelope, factor != 1);
        std::cout << "Local hybrid envelope refreshed.\n";
    } else {
        dicomnav::roi::export_hybrid(inputs[1], *input.volume, envelope, factor != 1, crop);
        std::cout << "Local hybrid package verified.\n";
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "ct_hybrid: Cannot read or write the local series or package directory.\n";
    } catch (const std::ios_base::failure&) {
        std::cerr << "ct_hybrid: Cannot write the local envelope.\n";
    } catch (const std::exception& error) {
        std::cerr << "ct_hybrid: " << error.what() << '\n';
    }
    return 1;
}
