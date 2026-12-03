#!/usr/bin/env python3
"""Write a deterministic synthetic classic CT fixture for DicomNavXR tests."""

import argparse
from math import ceil, cos, floor, isqrt, pi, sin, sqrt
from pathlib import Path
import struct
import uuid


WIDTH, HEIGHT, DEPTH = 96, 80, 64
BASELINE_SIZE = 512, 512, 1000
# Sixteenths of a millimetre along X, Y and Z.
BASELINE_SPACING = 12, 10, 8
BASELINE_SERIES = "baseline-500mib"
HYBRID_SERIES = "hybrid"
HYBRID_SIZE = 112, 88, 128
HYBRID_SPACING_MM = 3, 3, 4
HYBRID_CENTER_Z = 63.5
HYBRID_HALF_LENGTH = 59
DICOM_ORIGIN_LPS_MM = 30, -80, 12.5
DICOM_ORIENTATION = r"0\1\0\-1\0\0"
CT_IMAGE_STORAGE = "1.2.840.10008.5.1.4.1.1.2"
EXPLICIT_VR_LITTLE_ENDIAN = "1.2.840.10008.1.2.1"


def uid(name):
    # Keep deterministic fixture UIDs stable for previously staged synthetic data.
    return f"2.25.{uuid.uuid5(uuid.NAMESPACE_URL, 'urn:livernavxr:fixture:' + name).int}"


def element(group, tag, vr, value):
    if isinstance(value, str):
        value = value.encode("ascii")
        if len(value) % 2:
            value += b"\0" if vr == "UI" else b" "
    elif isinstance(value, int):
        value = struct.pack("<H" if vr == "US" else "<I", value)
    header = struct.pack("<HH2s", group, tag, vr.encode("ascii"))
    if vr in ("OB", "OW"):
        return header + struct.pack("<HI", 0, len(value)) + value
    return header + struct.pack("<H", len(value)) + value


def phantom_hu(x, y, z):
    if ((x - 48) / 39) ** 2 + ((y - 40) / 33) ** 2 + ((z - 32) / 27) ** 2 > 1:
        return -1000
    if 46 <= x <= 50 and 38 <= y <= 43 and 22 <= z <= 47:
        return 1200
    if (x - 24) ** 2 + (y - 48) ** 2 + (z - 18) ** 2 <= 81:
        return 180
    if (x - 70) ** 2 + (y - 23) ** 2 + (z - 40) ** 2 <= 64:
        return -140
    return 50


def baseline_pixels(z):
    """Rasterize the exact M2 phantom in native voxel order."""
    width, height, depth = BASELINE_SIZE
    # Use sixteenths of a millimetre, which represent every M2 voxel centre exactly.
    step_x, step_y, step_z = BASELINE_SPACING
    first_x = (1 - width) * (step_x // 2)
    pz = (2 * z + 1 - depth) * (step_z // 2)

    def span(low, high):
        return (max(0, (low - first_x + step_x - 1) // step_x),
                min(width, (high - first_x) // step_x + 1))

    def ellipsoid_span(center, factors, radius, py):
        cx, cy, cz = center
        fx, fy, fz = factors
        squared_x = (16 * radius) ** 2 - ((py - 16 * cy) * fy) ** 2 - ((pz - 16 * cz) * fz) ** 2
        if squared_x < 0:
            return 0, 0
        dx = isqrt(squared_x) // fx
        return span(16 * cx - dx, 16 * cx + dx)

    def sample(hu):
        return struct.pack("<H", (hu + 1024) // 2)

    # Paint in reverse order of the matching rules in native/core/phantom.hpp.
    inclusions = (
        ((-8, -47, -38), (6, 8, 3), 168, sample(0)),
        ((-44, 22, -35), (4, 6, 3), 216, sample(-140)),
        ((32, -18, 28), (10, 15, 6), 480, sample(180)),
    )
    vessel_start, vessel_end = span(-13 * 16, 8 * 16 - 1)
    body, vessel = sample(50), sample(1200)
    pixels = bytearray(sample(-1000) * width * height)
    for y in range(height):
        py = (2 * y + 1 - height) * (step_y // 2)
        start, end = ellipsoid_span((-18, 8, -20), (15, 20, 12), 2040, py)
        if start >= end:
            continue
        row = 2 * y * width
        pixels[row + 2 * start:row + 2 * end] = body * (end - start)
        for center, factors, radius, value in inclusions:
            left, right = ellipsoid_span(center, factors, radius, py)
            left, right = max(left, start), min(right, end)
            if left < right:
                pixels[row + 2 * left:row + 2 * right] = value * (right - left)
        if -8 * 16 <= py < 10 * 16 and -68 * 16 <= pz < 92 * 16:
            left, right = max(vessel_start, start), min(vessel_end, end)
            if left < right:
                pixels[row + 2 * left:row + 2 * right] = vessel * (right - left)
    return pixels


def hybrid_body_section(z):
    # The voxel raster and the tessellated envelope sample this same surface.
    longitudinal = (z - HYBRID_CENTER_Z) / HYBRID_HALF_LENGTH
    taper = sqrt(max(0, 1 - longitudinal ** 2))
    cx = 55.5 + 2.5 * longitudinal
    cy = 43.5 - 2 * sin(pi * longitudinal)
    rx = 44 * taper * (1 + 0.12 * longitudinal + 0.09 * cos(pi * longitudinal))
    ry = 34 * taper * (1 - 0.15 * longitudinal)
    return cx, cy, rx, ry


def hybrid_first_center(resolution):
    # In baseline voxel coordinates, the first fine voxel shares the lower cell boundary.
    return (1 / resolution - 1) / 2


def hybrid_series(resolution):
    return HYBRID_SERIES if resolution == 1 else f"{HYBRID_SERIES}-{resolution}x"


def hybrid_pixels(z, size, resolution):
    width, height, _ = size
    first_center = hybrid_first_center(resolution)
    z = first_center + z / resolution

    def sample(hu):
        return struct.pack("<H", (hu + 1024) // 2)

    pixels = bytearray(sample(-1000) * width * height)
    body = hybrid_body_section(z)
    if body[2] <= 0 or body[3] <= 0:
        return pixels

    def paint(section, hu):
        cx, cy, rx, ry = section
        cx, cy = (cx - first_center) * resolution, (cy - first_center) * resolution
        rx, ry = rx * resolution, ry * resolution
        value = sample(hu)
        for y in range(max(0, ceil(cy - ry)), min(height, floor(cy + ry) + 1)):
            half_span = rx * sqrt(max(0, 1 - ((y - cy) / ry) ** 2))
            start = max(0, ceil(cx - half_span))
            end = min(width, floor(cx + half_span) + 1)
            row = y * width
            pixels[2 * (row + start):2 * (row + end)] = value * (end - start)

    cx, cy, rx, ry = body
    paint(body, -90)
    paint((cx, cy, 0.94 * rx, 0.94 * ry), 44)

    for (cx, cy, cz), (rx, ry, rz), hu in (
        ((70, 32, 32), (11, 12, 10), 280),
        ((37, 56, 57), (12, 8, 12), -150),
        ((70, 34, 73), (14, 11, 13), 186),
        ((37, 46, 96), (6, 8, 7), 860),
    ):
        if abs(z - cz) < rz:
            taper = sqrt(1 - ((z - cz) / rz) ** 2)
            paint((cx, cy, rx * taper, ry * taper), hu)

    # Waypoints are (column, row, slice, radius in pixels). Branches meet the main tube
    # at selected slices and diverge longitudinally to distinguish nearby VOIs.
    for hu, path in (
        (680, ((53, 44, 13, 3.4), (57, 42, 37, 3.2), (51, 46, 61, 3),
               (54, 41, 85, 2.8), (58, 44, 112, 2.2))),
        (1000, ((30, 30, 22, 2), (39, 34, 30, 2.5), (57, 42, 37, 3))),
        (1060, ((51, 46, 61, 3), (40, 54, 69, 2.6), (27, 55, 79, 1.8))),
        (920, ((40, 54, 69, 2.6), (34, 65, 76, 2), (40, 66, 85, 1.7))),
        (1160, ((54, 41, 85, 3), (65, 49, 93, 2.6), (77, 55, 102, 2))),
    ):
        for (x0, y0, z0, r0), (x1, y1, z1, r1) in zip(path, path[1:]):
            if z0 <= z <= z1:
                t = (z - z0) / (z1 - z0)
                radius = r0 + t * (r1 - r0)
                paint((x0 + t * (x1 - x0), y0 + t * (y1 - y0), radius, radius), hu)
                break
    return pixels


def lps_mm(column_mm, row_mm, slice_mm):
    # Image Orientation maps +column to +P and +row to -L, so +slice is +S.
    l, p, s = DICOM_ORIGIN_LPS_MM
    return l - row_mm, p + column_mm, s + slice_mm


def hybrid_envelope(resolution):
    """Return a closed, outward-wound triangulation in DICOM LPS millimetres."""
    lines = ["# DicomNavXR synthetic envelope; DICOM LPS mm",
             f"# SeriesInstanceUID {uid(hybrid_series(resolution))}"]
    dx, dy, dz = HYBRID_SPACING_MM
    latitudes, longitudes = 24, 36
    angles = [2 * pi * step / longitudes for step in range(longitudes)]

    def vertex(x, y, z):
        position = lps_mm(x * dx, y * dy, z * dz)
        lines.append("v " + " ".join(f"{coordinate:.5f}" for coordinate in position))

    bottom_z = HYBRID_CENTER_Z - HYBRID_HALF_LENGTH
    bottom_x, bottom_y, _, _ = hybrid_body_section(bottom_z)
    vertex(bottom_x, bottom_y, bottom_z)
    for latitude in range(1, latitudes):
        z = HYBRID_CENTER_Z - HYBRID_HALF_LENGTH * cos(pi * latitude / latitudes)
        cx, cy, rx, ry = hybrid_body_section(z)
        for angle in angles:
            vertex(cx + rx * cos(angle), cy + ry * sin(angle), z)
    top_z = HYBRID_CENTER_Z + HYBRID_HALF_LENGTH
    top_x, top_y, _, _ = hybrid_body_section(top_z)
    vertex(top_x, top_y, top_z)

    last_ring_offset = (latitudes - 2) * longitudes
    top = 2 + last_ring_offset + longitudes
    for step in range(longitudes):
        first = 2 + step
        next_first = 2 + (step + 1) % longitudes
        lines.append(f"f 1 {next_first} {first}")
        for ring in range(latitudes - 2):
            a, b = first + ring * longitudes, next_first + ring * longitudes
            c, d = a + longitudes, b + longitudes
            lines.extend((f"f {a} {b} {c}", f"f {b} {d} {c}"))
        lines.append(f"f {first + last_ring_offset} {next_first + last_ring_offset} {top}")
    return ("\n".join(lines) + "\n").encode("ascii")


def dicom_slice(z, series, size, resolution):
    width, height, depth = size
    identity = hybrid_series(resolution) if series == HYBRID_SERIES else series
    sop = uid(f"{identity}:slice:{z}")
    meta = b"".join(element(0x0002, tag, vr, value) for tag, vr, value in (
        (0x0001, "OB", b"\x00\x01"),
        (0x0002, "UI", CT_IMAGE_STORAGE),
        (0x0003, "UI", sop),
        (0x0010, "UI", EXPLICIT_VR_LITTLE_ENDIAN),
        (0x0012, "UI", uid("implementation")),
        (0x0013, "SH", "DICOMNAVXR_TEST"),
    ))
    slice_spacing, pixel_spacing = 5, r"3\4"
    column_offset, row_offset, slice_origin = 0, 0, 0
    if series == BASELINE_SERIES:
        dx, dy, dz = BASELINE_SPACING
        slice_spacing = dz / 16
        pixel_spacing = f"{dy / 16:g}\\{dx / 16:g}"
        pixels = baseline_pixels(z)
    elif series == HYBRID_SERIES:
        dx, dy, slice_spacing = (spacing / resolution for spacing in HYBRID_SPACING_MM)
        pixel_spacing = f"{dy:g}\\{dx:g}"
        column_offset, row_offset, slice_origin = (
            spacing * hybrid_first_center(resolution) for spacing in HYBRID_SPACING_MM)
        pixels = hybrid_pixels(z, size, resolution)
    else:
        samples = [(phantom_hu(x, y, z) + 1024) // 2
                   for y in range(height) for x in range(width)]
        pixels = struct.pack(f"<{len(samples)}H", *samples)
    slice_offset = slice_origin + slice_spacing * z + (1 if series == "irregular" and z == 31 else 0)
    position = "\\".join(f"{coordinate:g}" for coordinate in
                         lps_mm(column_offset, row_offset, slice_offset))
    attributes = (
        (0x0008, 0x0008, "CS", r"ORIGINAL\PRIMARY\AXIAL"),
        (0x0008, 0x0016, "UI", CT_IMAGE_STORAGE),
        (0x0008, 0x0018, "UI", sop),
        (0x0008, 0x0020, "DA", "20000101"),
        (0x0008, 0x0030, "TM", "000000"),
        (0x0008, 0x0050, "SH", ""),
        (0x0008, 0x0060, "CS", "CT"),
        (0x0008, 0x0070, "LO", "DicomNavXR synthetic fixture"),
        (0x0008, 0x0090, "PN", ""),
        (0x0010, 0x0010, "PN", "SYNTHETIC^PHANTOM"),
        (0x0010, 0x0020, "LO", "DICOMNAVXR-TEST"),
        (0x0010, 0x0030, "DA", ""),
        (0x0010, 0x0040, "CS", ""),
        (0x0012, 0x0062, "CS", "YES"),
        (0x0012, 0x0063, "LO", "Generated synthetic data"),
        (0x0018, 0x0050, "DS", f"{slice_spacing:g}"),
        (0x0018, 0x0060, "DS", ""),
        (0x0018, 0x5100, "CS", "HFS"),
        (0x0020, 0x000D, "UI", uid("study")),
        (0x0020, 0x000E, "UI", uid(identity)),
        (0x0020, 0x0010, "SH", "SYNTHETIC"),
        (0x0020, 0x0011, "IS", "1"),
        (0x0020, 0x0012, "IS", ""),
        (0x0020, 0x0013, "IS", str(depth - z)),
        (0x0020, 0x0032, "DS", position),
        (0x0020, 0x0037, "DS", DICOM_ORIENTATION),
        (0x0020, 0x0052, "UI", uid("frame")),
        (0x0020, 0x1040, "LO", ""),
        (0x0028, 0x0002, "US", 1),
        (0x0028, 0x0004, "CS", "MONOCHROME2"),
        (0x0028, 0x0010, "US", height),
        (0x0028, 0x0011, "US", width),
        (0x0028, 0x0030, "DS", pixel_spacing),
        (0x0028, 0x0100, "US", 16),
        (0x0028, 0x0101, "US", 12),
        (0x0028, 0x0102, "US", 11),
        (0x0028, 0x0103, "US", 0),
        (0x0028, 0x1052, "DS", "-1024"),
        (0x0028, 0x1053, "DS", "2"),
        (0x0028, 0x1054, "LO", "HU"),
        (0x7FE0, 0x0010, "OW", pixels),
    )
    if series == "missing-position" and z == 31:
        attributes = tuple(attribute for attribute in attributes
                           if attribute[:2] != (0x0020, 0x0032))
    return (bytes(128) + b"DICM" + element(0x0002, 0x0000, "UL", len(meta)) + meta
            + b"".join(element(*attribute) for attribute in attributes))


def write_fixture_file(path, data, parser):
    if path.exists():
        if path.read_bytes() != data:
            parser.error(f"refusing to overwrite {path}")
    else:
        with path.open("xb") as output:
            output.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    variants = parser.add_mutually_exclusive_group()
    variants.add_argument("--irregular", dest="series", action="store_const", const="irregular",
                          help="offset one slice by 1 mm to exercise import rejection")
    variants.add_argument("--missing-position", dest="series", action="store_const",
                          const="missing-position", help="omit Image Position from one slice")
    variants.add_argument("--baseline-500mib", dest="series", action="store_const",
                          const=BASELINE_SERIES, help="write the 512 x 512 x 1000 M2 phantom as CT")
    variants.add_argument("--hybrid", dest="series", action="store_const", const=HYBRID_SERIES,
                          help="write a branched synthetic CT in dicom/ and its LPS envelope.obj")
    parser.add_argument("--hybrid-resolution", type=int, choices=(1, 2, 4),
                        help="multiply the --hybrid grid per axis at the same physical extent (default: 1)")
    parser.set_defaults(series="regular")
    args = parser.parse_args()
    if args.hybrid_resolution is not None and args.series != HYBRID_SERIES:
        parser.error("--hybrid-resolution requires --hybrid")
    resolution = args.hybrid_resolution or 1
    args.directory.mkdir(parents=True, exist_ok=True)
    size = BASELINE_SIZE if args.series == BASELINE_SERIES else (WIDTH, HEIGHT, DEPTH)
    dicom_directory = args.directory
    if args.series == HYBRID_SERIES:
        size = tuple(dimension * resolution for dimension in HYBRID_SIZE)
        dicom_directory = args.directory / "dicom"
        envelope = args.directory / "envelope.obj"
        for path in args.directory.iterdir():
            if (path.is_symlink() or
                    not ((path == dicom_directory and path.is_dir()) or
                         (path == envelope and path.is_file()))):
                parser.error("use a directory containing only files produced by this generator")
        envelope_data = hybrid_envelope(resolution)
        if envelope.exists():
            write_fixture_file(envelope, envelope_data, parser)
        dicom_directory.mkdir(exist_ok=True)
    depth = size[2]
    paths = [dicom_directory / f"slice-{depth - 1 - z:03d}.dcm" for z in range(depth)]
    known_paths = set(paths)
    existing_paths = set(dicom_directory.iterdir())
    if any(path not in known_paths or not path.is_file() or path.is_symlink()
           for path in existing_paths):
        parser.error("use a directory containing only files produced by this generator")
    # Verify existing files before adding slices to a partially generated package.
    for z, path in sorted(enumerate(paths), key=lambda entry: entry[1] not in existing_paths):
        data = dicom_slice(z, args.series, size, resolution)
        write_fixture_file(path, data, parser)
    if args.series == HYBRID_SERIES:
        write_fixture_file(envelope, envelope_data, parser)
    print(f"{depth} synthetic CT slices in {dicom_directory}")
    if args.series == HYBRID_SERIES:
        print(f"Synthetic envelope in {envelope}")


if __name__ == "__main__":
    main()
