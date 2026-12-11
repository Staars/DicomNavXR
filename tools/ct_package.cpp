#include "ct_package.hpp"
#include "ct_roi_support.hpp"
#include "dicom_reduction.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <stdexcept>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace {

namespace fs = std::filesystem;
using dicomnav::CtPackageFilter;
using dicomnav::CtVoxelBox;
using dicomnav::DicomReductionFilter;
using dicomnav::DicomSeriesGeometry;
using dicomnav::DicomVolume;
using dicomnav::Extent3u;
using Arguments = std::span<char* const>;

class StagingFile {
public:
    explicit StagingFile(const fs::path& output) {
        if (output.filename().empty() || fs::exists(fs::symlink_status(output))) {
            throw std::runtime_error("Use a new output file with an existing parent directory.");
        }
        auto pattern = (output.parent_path() / ".ct-package-XXXXXX").native();
        const auto fd = mkstemp(pattern.data());
        if (fd < 0) {
            throw std::runtime_error("Cannot create a local staging file beside the output.");
        }
        close(fd);
        path_ = std::move(pattern);
    }

    ~StagingFile() {
        if (!path_.empty()) {
            std::error_code ignored;
            fs::remove(path_, ignored);
        }
    }

    StagingFile(const StagingFile&) = delete;
    StagingFile& operator=(const StagingFile&) = delete;

    const fs::path& path() const { return path_; }

    void publish(const fs::path& output) {
        if (renamex_np(path_.c_str(), output.c_str(), RENAME_EXCL) != 0) {
            throw std::runtime_error("Cannot publish the new local output file.");
        }
        path_.clear();
    }

private:
    fs::path path_;
};

struct Options {
    std::uint32_t factor;
    CtVoxelBox crop;
    CtPackageFilter filter = CtPackageFilter::Mean;
    bool envelope = true;
};

template <class Number>
Number number(std::string_view argument) {
    Number value{};
    const auto end = argument.data() + argument.size();
    const auto [ptr, error] = std::from_chars(argument.data(), end, value);
    if (error != std::errc{} || ptr != end) {
        throw std::runtime_error("Invalid numeric CT package argument.");
    }
    return value;
}

Extent3u index_triplet(Arguments values) {
    return {number<std::uint32_t>(values[0]), number<std::uint32_t>(values[1]),
            number<std::uint32_t>(values[2])};
}

Options options(const DicomSeriesGeometry& geometry, Arguments args) {
    Options result{args.empty() ? 1u : number<std::uint32_t>(args.front()), {{}, geometry.dimensions}};
    if (!dicomnav::valid_dicom_reduction_factor(result.factor)) {
        throw std::runtime_error("The volume factor must be 1, 2, 4, 8, 16, 32 or 64.");
    }
    if (!args.empty()) {
        args = args.subspan(1);
    }
    if (!args.empty() && std::string_view(args.front()) == "--filter") {
        const std::string_view filter = args.size() < 2 ? "" : args[1];
        if (filter == "max") {
            result.filter = CtPackageFilter::Maximum;
        } else if (filter != "mean") {
            throw std::runtime_error("The volume filter must be mean or max.");
        }
        args = args.subspan(2);
    }
    if (!args.empty() && std::string_view(args.back()) == "--no-envelope") {
        result.envelope = false;
        args = args.first(args.size() - 1);
    }
    if (args.empty()) {
        return result;
    }
    const std::string_view flag(args.front());
    if (flag == "--crop-voxels" && args.size() == 7) {
        result.crop = {index_triplet(args.subspan(1, 3)), index_triplet(args.subspan(4, 3))};
    } else if (flag == "--center-mm" && args.size() == 4) {
        const auto [first, size] = dicomnav::roi::centered_box(
            geometry, {number<double>(args[1]), number<double>(args[2]), number<double>(args[3])});
        result.crop = {first, {first.x + size.x, first.y + size.y, first.z + size.z}};
    } else {
        throw std::runtime_error("Specify one half-open voxel crop or centered physical size after the factor.");
    }
    return result;
}

DicomVolume load(const fs::path& directory) {
    auto input = dicomnav::roi::import_directory(directory, {}, dicomnav::DicomHuStorage::AllowAffine);
    if (!input.volume) {
        throw std::runtime_error(input.diagnostic);
    }
    return std::move(*input.volume);
}

void crop_in_place(DicomVolume& volume, const DicomSeriesGeometry& cropped, Extent3u first) {
    const auto [source_width, source_height, source_depth] = volume.geometry.dimensions;
    const auto [width, height, depth] = cropped.dimensions;
    if (width == source_width && height == source_height && depth == source_depth) {
        return;
    }
    std::size_t next = 0;
    for (std::uint32_t z = 0; z < depth; ++z) {
        for (std::uint32_t y = 0; y < height; ++y) {
            const auto offset = ((std::size_t{first.z} + z) * source_height + first.y + y) * source_width + first.x;
            std::memmove(volume.hu.data() + next, volume.hu.data() + offset, width * sizeof(std::int16_t));
            next += width;
        }
    }
    volume.hu.resize(next);
    volume.geometry = cropped;
}

void export_package(const fs::path& output, DicomVolume& volume, const Options& request) {
    if (output.extension() != ".lvrct") {
        throw std::runtime_error("Use the .lvrct extension for the CT package.");
    }
    StagingFile staged(output);
    const auto source_geometry = volume.geometry;
    const auto cropped = dicomnav::cropped_ct_geometry(source_geometry, request.crop);
    const auto envelope = request.envelope ? dicomnav::roi::make_envelope(volume) : dicomnav::xr::HybridEnvelope{};
    crop_in_place(volume, cropped, request.crop.first);
    const auto filter = request.factor == 1 ? CtPackageFilter::Native : request.filter;
    if (filter != CtPackageFilter::Native) {
        const auto reduction = filter == CtPackageFilter::Maximum ? DicomReductionFilter::Maximum
                                                                  : DicomReductionFilter::Mean;
        volume = dicomnav::reduce_dicom_volume(volume, request.factor, reduction);
    }
    dicomnav::write_ct_package(staged.path(), source_geometry, request.crop, request.factor, filter,
                            volume.hu, envelope, volume.hu_transform);
    dicomnav::verify_ct_package(staged.path());
    staged.publish(output);
    std::cout << "Local CT package verified.\n";
}

void preview(const fs::path& output, const DicomVolume& volume) {
    static_assert(std::endian::native == std::endian::little &&
                  sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
    StagingFile staged(output);
    std::ofstream file(staged.path(), std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    std::array<float, 16 * 1024> buffer{};
    for (std::size_t offset = 0; offset < volume.hu.size();) {
        const auto count = std::min(buffer.size(), volume.hu.size() - offset);
        std::transform(volume.hu.data() + offset, volume.hu.data() + offset + count, buffer.data(),
                       [&](std::int16_t sample) { return static_cast<float>(volume.hu_transform.to_hu(sample)); });
        file.write(reinterpret_cast<const char*>(buffer.data()), count * sizeof(float));
        offset += count;
    }
    file.close();
    staged.publish(output);
}

void write_xyz(const auto& xyz) {
    std::cout << '[' << xyz.x << ',' << xyz.y << ',' << xyz.z << ']';
}

void write_geometry(const DicomSeriesGeometry& geometry) {
    std::cout << "{\"dimensions\":";
    write_xyz(geometry.dimensions);
    std::cout << ",\"spacing\":";
    write_xyz(geometry.spacing);
    std::cout << ",\"firstVoxelCenter\":";
    write_xyz(geometry.first_voxel_center);
    std::cout << ",\"columnDirection\":";
    write_xyz(geometry.column_direction);
    std::cout << ",\"rowDirection\":";
    write_xyz(geometry.row_direction);
    std::cout << ",\"sliceDirection\":";
    write_xyz(geometry.slice_direction);
    std::cout << '}';
}

void write_inspection(const DicomSeriesGeometry& source, const Options& request) {
    const auto cropped = dicomnav::cropped_ct_geometry(source, request.crop);
    const auto prepared = dicomnav::reduced_dicom_geometry(cropped, request.factor);
    std::cout.imbue(std::locale::classic());
    std::cout << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"source\":";
    write_geometry(source);
    std::cout << ",\"output\":";
    write_geometry(prepared);
    std::cout << ",\"factor\":" << request.factor << "}\n";
}

int run(Arguments args) {
    const std::string_view command = args.empty() ? "" : args.front();
    if (command == "--inspect" && args.size() >= 2) {
        const auto volume = load(args[1]);
        write_inspection(volume.geometry, options(volume.geometry, args.subspan(2)));
    } else if (command == "--preview" && args.size() == 3) {
        const auto volume = load(args[1]);
        preview(args[2], volume);
        write_inspection(volume.geometry, options(volume.geometry, {}));
    } else if (command == "--verify" && args.size() == 2) {
        dicomnav::verify_ct_package(args[1]);
        std::cout << "Local CT package verified.\n";
    } else if (!command.starts_with('-') && args.size() >= 3) {
        auto volume = load(args[0]);
        export_package(args[1], volume, options(volume.geometry, args.subspan(2)));
    } else {
        std::cerr << "Usage: ct_package <local-series-dir> <new-local-package.lvrct> <factor>"
                     " [--filter mean|max] [--crop-voxels X0 Y0 Z0 X1 Y1 Z1 | --center-mm SX SY SZ] [--no-envelope]\n"
                     "       ct_package --inspect <local-series-dir> [<factor> [--filter mean|max]"
                     " [--crop-voxels X0 Y0 Z0 X1 Y1 Z1 | --center-mm SX SY SZ]]\n"
                     "       ct_package --preview <local-series-dir> <new-local.raw>\n"
                     "       ct_package --verify <local-package.lvrct>\n";
        return 2;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(Arguments(argv + 1, argc - 1));
    } catch (const std::filesystem::filesystem_error&) {
        std::cerr << "ct_package: Cannot read or write local CT files.\n";
    } catch (const std::ios_base::failure&) {
        std::cerr << "ct_package: Cannot write the local CT output.\n";
    } catch (const std::exception& error) {
        std::cerr << "ct_package: " << error.what() << '\n';
    }
    return 1;
}
