#!/usr/bin/env python3
"""Check the exact local Mac preview, export and failure paths with synthetic CT."""

import json
import struct
import subprocess
import sys
import tempfile
from math import prod
from pathlib import Path
from zlib import crc32

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import make_dicom_fixture as fixture


MAGIC = b"LVRCT\r\n\x1a"
HEADER = struct.Struct("<8s12I15d2I")
HU_TRANSFORM = struct.Struct("<3q")


def run(tool, *args, rejected=False):
    result = subprocess.run([tool, *args], capture_output=True, text=True)
    if (result.returncode != 0) != rejected:
        raise RuntimeError(f"Unexpected synthetic CLI result: {result.returncode}, {result.stderr}")
    return result.stdout


def load_package(path, dimensions, transform=None):
    data = path.read_bytes()
    header = HEADER.unpack_from(data)
    assert header[:2] == (MAGIC, 1 if transform is None else 2)
    assert crc32(data[:-4]) == struct.unpack_from("<I", data, len(data) - 4)[0]
    offset = HEADER.size
    if transform is not None:
        assert HU_TRANSFORM.unpack_from(data, offset) == transform
        offset += HU_TRANSFORM.size
    width, height, depth = dimensions
    hu = struct.unpack_from(f"<{width * height * depth}h", data, offset)
    mesh = data[offset + len(hu) * 2:-4]
    assert len(mesh) == header[-2] * 24 + header[-1] * 12
    return data, header, hu, mesh


def with_field(data, offset, fmt, value):
    damaged = bytearray(data)
    struct.pack_into(fmt, damaged, offset, value)
    struct.pack_into("<I", damaged, len(damaged) - 4, crc32(damaged[:-4]))
    return damaged


def max_bins(hu, source, output):
    def bins(axis):
        size = source[axis]
        steps = output[axis]
        return [range(i * size // steps, ((i + 1) * size + steps - 1) // steps) for i in range(steps)]

    width, height, _ = source
    return tuple(
        max(hu[(z * height + y) * width + x] for z in zs for y in ys for x in xs)
        for zs in bins(2) for ys in bins(1) for xs in bins(0)
    )


def mean_bins(hu, source, output):
    def overlaps(size, steps):
        for start in range(0, size * steps, size):
            end = start + size
            yield [(i, min(end, (i + 1) * steps) - max(start, i * steps))
                   for i in range(start // steps, (end + steps - 1) // steps)]

    width, height, _ = source
    weight = prod(source)
    x_bins, y_bins, z_bins = [list(overlaps(size, steps)) for size, steps in zip(source, output)]
    result = []
    for zs in z_bins:
        for ys in y_bins:
            for xs in x_bins:
                numerator = sum(hu[(z * height + y) * width + x] * wx * wy * wz
                                for z, wz in zs for y, wy in ys for x, wx in xs)
                rounded = (2 * abs(numerator) + weight) // (2 * weight)
                result.append(-rounded if numerator < 0 else rounded)
    return tuple(result)


def test_export(tool, fixtures, output):
    raw = output / "float32-preview.raw"
    source = fixtures / "regular"
    preview = json.loads(run(tool, "--preview", source, raw))
    expected_geometry = {
        "dimensions": [96, 80, 64], "spacing": [4, 3, 5],
        "firstVoxelCenter": [30, -80, 12.5], "columnDirection": [0, 1, 0],
        "rowDirection": [-1, 0, 0], "sliceDirection": [0, 0, 1],
    }
    assert preview == {"source": expected_geometry, "output": expected_geometry, "factor": 1}
    samples = raw.read_bytes()
    assert len(samples) == 96 * 80 * 64 * 4
    assert struct.unpack_from("<f", samples, 0)[0] == -1000
    assert struct.unpack_from("<f", samples, ((32 * 80 + 40) * 96 + 48) * 4)[0] == 1200
    assert preview == json.loads(run(tool, "--inspect", source))

    first, end, size = (21, 33, 17), (56, 49, 40), (35, 16, 23)
    crop = ("--crop-voxels", *(str(value) for value in (*first, *end)))
    native, reduced, meshless, maximum = [output / f"{name}.lvrct" for name in
                                          ("native", "reduced", "meshless", "maximum")]
    run(tool, source, native, "1", *crop)
    run(tool, source, reduced, "2", *crop)
    run(tool, source, meshless, "2", "--filter", "mean", *crop, "--no-envelope")
    run(tool, source, maximum, "2", "--filter", "max", *crop)
    assert run(tool, "--verify", reduced).strip() == "Local CT package verified."
    run(tool, "--verify", meshless)
    run(tool, "--verify", maximum)
    native_data, native_header, native_hu, mesh = load_package(native, size)
    output_size = (18, 8, 12)
    reduced_data, reduced_header, reduced_hu, reduced_mesh = load_package(reduced, output_size)
    _, _, meshless_hu, meshless_mesh = load_package(meshless, output_size)
    _, max_header, max_hu, max_mesh = load_package(maximum, output_size)
    assert native_header[2:13] == (1, 0, 96, 80, 64, *first, *end)
    assert reduced_header[2:13] == (2, 2, 96, 80, 64, *first, *end)
    assert max_header[2:13] == (2, 1, 96, 80, 64, *first, *end)
    assert native_hu == tuple(fixture.phantom_hu(x, y, z) for z in range(first[2], end[2])
                              for y in range(first[1], end[1]) for x in range(first[0], end[0]))
    assert reduced_hu == mean_bins(native_hu, size, output_size) == meshless_hu
    assert max_hu == max_bins(native_hu, size, output_size) and max_hu != reduced_hu
    assert mesh == reduced_mesh == max_mesh and mesh and not meshless_mesh
    for token in ("DICM", "SYNTHETIC^PHANTOM", "DICOMNAVXR-TEST", fixture.uid("regular")):
        assert token.encode("ascii") not in native_data and token.encode("ascii") not in reduced_data
    inspection = json.loads(run(tool, "--inspect", source, "2", *crop))
    assert inspection == json.loads(run(tool, "--inspect", source, "2", "--filter", "max", *crop))
    assert inspection["output"]["dimensions"] == list(output_size)
    for index, spacing in enumerate(inspection["output"]["spacing"]):
        assert abs(spacing * output_size[index] - size[index] * expected_geometry["spacing"][index]) < 1e-12

    speed_end, speed_size = (86, 49, 40), (65, 16, 23)
    speed_crop = ("--crop-voxels", *(str(value) for value in (*first, *speed_end)))
    speed_hu = tuple(fixture.phantom_hu(x, y, z) for z in range(first[2], speed_end[2])
                     for y in range(first[1], speed_end[1]) for x in range(first[0], speed_end[0]))
    for factor, width in ((16, 5), (32, 3), (64, 2)):
        path = output / f"speed-factor-{factor}.lvrct"
        run(tool, source, path, str(factor), *speed_crop)
        run(tool, "--verify", path)
        dims = (width, 1, (speed_size[2] + factor - 1) // factor)
        _, header, hu, speed_mesh = load_package(path, dims)
        assert header[2:13] == (factor, 2, 96, 80, 64, *first, *speed_end)
        assert header[13:] == native_header[13:]
        assert hu == mean_bins(speed_hu, speed_size, dims) and speed_mesh == mesh

    run(tool, source, native, "1", *crop, rejected=True)
    assert native.read_bytes() == native_data
    for invalid in ("irregular", "missing-position"):
        invalid_raw = output / f"{invalid}.raw"
        assert not run(tool, "--preview", fixtures / invalid, invalid_raw, rejected=True)
        assert not invalid_raw.exists()
    invalid_crop = output / "invalid-crop.lvrct"
    run(tool, source, invalid_crop, "1", "--crop-voxels", "0", "0", "0", "97", "80", "64", rejected=True)
    assert not invalid_crop.exists()
    invalid_filter = output / "invalid-filter.lvrct"
    run(tool, source, invalid_filter, "2", "--filter", "unknown", *crop, rejected=True)
    assert not invalid_filter.exists()

    broken = output / "broken.lvrct"
    for damaged in (reduced_data[:-1], reduced_data + b"\0",
                    reduced_data[:-1] + bytes([reduced_data[-1] ^ 1]),
                    with_field(reduced_data, 8, "<I", 2), with_field(native_data, 16, "<I", 2),
                    with_field(reduced_data, 16, "<I", 0), with_field(reduced_data, 16, "<I", 3),
                    with_field(reduced_data, 44, "<I", 97),
                    with_field(reduced_data, 56, "<d", float("nan")),
                    with_field(reduced_data, 176, "<I", 16_385),
                    with_field(reduced_data, len(reduced_data) - 8, "<I", 16_384)):
        broken.write_bytes(damaged)
        run(tool, "--verify", broken, rejected=True)
    assert not list(output.glob(".ct-package-*"))


def test_affine_export(tool, fixtures, output):
    source = output / "fractional-hu"
    source.mkdir()
    original_slope = fixture.element(0x0028, 0x1053, "DS", "2")
    fractional_slope = fixture.element(0x0028, 0x1053, "DS", "2.5")
    original_intercept = fixture.element(0x0028, 0x1052, "DS", "-1024")
    fractional_intercept = fixture.element(0x0028, 0x1052, "DS", "-1024.125")
    for path in sorted((fixtures / "regular").glob("*.dcm")):
        data = path.read_bytes().replace(original_slope, fractional_slope, 1)
        data = data.replace(original_intercept, fractional_intercept, 1)
        for tag, old, new in ((0x0101, 12, 16), (0x0102, 11, 15)):
            data = data.replace(fixture.element(0x0028, tag, "US", old),
                                fixture.element(0x0028, tag, "US", new), 1)
        (source / path.name).write_bytes(data)

    # Two unsigned 16-bit extremes must survive, even when physical HU exceed int16.
    edited = source / "slice-063.dcm"
    samples = bytearray(edited.read_bytes())
    struct.pack_into("<2H", samples, len(samples) - 96 * 80 * 2, 0, 65535)
    edited.write_bytes(samples)
    raw = output / "fractional-hu.raw"
    run(tool, "--preview", source, raw)
    assert struct.unpack_from("<2f", raw.read_bytes()) == (-1024.125, 162813.375)

    first, end, size = (21, 33, 17), (56, 49, 40), (35, 16, 23)
    crop = ("--crop-voxels", *(str(value) for value in (*first, *end)))
    native, reduced, maximum = [output / f"fractional-{name}.lvrct" for name in ("native", "reduced", "maximum")]
    run(tool, source, native, "1", "--filter", "max", *crop)
    run(tool, source, reduced, "2", *crop)
    run(tool, source, maximum, "2", "--filter", "max", *crop)
    run(tool, "--verify", native)
    run(tool, "--verify", reduced)
    run(tool, "--verify", maximum)
    # Signed samples are stored unsigned values minus 32768. Its contribution is in the intercept.
    transform = (20, 647167, 8)
    _, native_header, native_codes, mesh = load_package(native, size, transform)
    output_size = (18, 8, 12)
    reduced_data, reduced_header, reduced_codes, reduced_mesh = load_package(reduced, output_size, transform)
    _, max_header, max_codes, max_mesh = load_package(maximum, output_size, transform)
    assert native_header[2:4] == (1, 0)
    assert reduced_header[2:4] == (2, 2)
    assert max_header[2:4] == (2, 1)
    stored = tuple((fixture.phantom_hu(x, y, z) + 1024) // 2
                   for z in range(first[2], end[2]) for y in range(first[1], end[1])
                   for x in range(first[0], end[0]))
    assert native_codes == tuple(sample - 32768 for sample in stored)
    assert tuple(code * transform[0] + transform[1] for code in native_codes) == tuple(
        sample * 20 - 8193 for sample in stored)
    assert reduced_codes == mean_bins(native_codes, size, output_size)
    assert max_codes == max_bins(native_codes, size, output_size) and max_codes != reduced_codes
    assert mesh == reduced_mesh == max_mesh and mesh

    wide = output / "fractional-wide-mean.lvrct"
    run(tool, source, wide, "2", "--crop-voxels", "0", "0", "0", "2", "1", "1", "--no-envelope")
    _, wide_header, wide_codes, _ = load_package(wide, (1, 1, 1), transform)
    assert wide_header[2:4] == (2, 2)
    assert wide_codes == (-1,)  # The mean of the two extreme codes is -0.5.
    assert (wide_codes[0] * transform[0] + transform[1]) / transform[2] == 80893.375

    broken = output / "invalid-affine.lvrct"
    for offset, value in ((0, -1), (8, 2**63 - 1), (16, 0)):
        broken.write_bytes(with_field(reduced_data, HEADER.size + offset, "<q", value))
        run(tool, "--verify", broken, rejected=True)

    edited.write_bytes(samples.replace(fractional_slope, fixture.element(0x0028, 0x1053, "DS", "2.75"), 1))
    mixed = subprocess.run([tool, "--inspect", source], capture_output=True, text=True)
    assert mixed.returncode == 1 and not mixed.stdout
    assert mixed.stderr.strip() == (
        "ct_package: Fractional or out-of-range HU require one shared positive rescale across the CT series."
    )


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="dicomnav-ct-package-test-") as directory:
        test_export(Path(sys.argv[1]), Path(sys.argv[2]), Path(directory))
        test_affine_export(Path(sys.argv[1]), Path(sys.argv[2]), Path(directory))
