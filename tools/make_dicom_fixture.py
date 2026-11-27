#!/usr/bin/env python3
"""Write a deterministic synthetic classic CT fixture for LiverNavXR tests."""

import argparse
from pathlib import Path
import struct
import uuid


WIDTH, HEIGHT, DEPTH = 96, 80, 64
CT_IMAGE_STORAGE = "1.2.840.10008.5.1.4.1.1.2"
EXPLICIT_VR_LITTLE_ENDIAN = "1.2.840.10008.1.2.1"


def uid(name):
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


def dicom_slice(z, series):
    sop = uid(f"{series}:slice:{z}")
    meta = b"".join(element(0x0002, tag, vr, value) for tag, vr, value in (
        (0x0001, "OB", b"\x00\x01"),
        (0x0002, "UI", CT_IMAGE_STORAGE),
        (0x0003, "UI", sop),
        (0x0010, "UI", EXPLICIT_VR_LITTLE_ENDIAN),
        (0x0012, "UI", uid("implementation")),
        (0x0013, "SH", "LIVERNAVXR_TEST"),
    ))
    position = 12.5 + 5 * z + (1 if series == "irregular" and z == 31 else 0)
    samples = [(phantom_hu(x, y, z) + 1024) // 2
               for y in range(HEIGHT) for x in range(WIDTH)]
    attributes = (
        (0x0008, 0x0008, "CS", r"ORIGINAL\PRIMARY\AXIAL"),
        (0x0008, 0x0016, "UI", CT_IMAGE_STORAGE),
        (0x0008, 0x0018, "UI", sop),
        (0x0008, 0x0020, "DA", "20000101"),
        (0x0008, 0x0030, "TM", "000000"),
        (0x0008, 0x0050, "SH", ""),
        (0x0008, 0x0060, "CS", "CT"),
        (0x0008, 0x0070, "LO", "LiverNavXR synthetic fixture"),
        (0x0008, 0x0090, "PN", ""),
        (0x0010, 0x0010, "PN", "SYNTHETIC^PHANTOM"),
        (0x0010, 0x0020, "LO", "LIVERNAVXR-TEST"),
        (0x0010, 0x0030, "DA", ""),
        (0x0010, 0x0040, "CS", ""),
        (0x0012, 0x0062, "CS", "YES"),
        (0x0012, 0x0063, "LO", "Generated synthetic data"),
        (0x0018, 0x0050, "DS", "5"),
        (0x0018, 0x0060, "DS", ""),
        (0x0018, 0x5100, "CS", "HFS"),
        (0x0020, 0x000D, "UI", uid("study")),
        (0x0020, 0x000E, "UI", uid(series)),
        (0x0020, 0x0010, "SH", "SYNTHETIC"),
        (0x0020, 0x0011, "IS", "1"),
        (0x0020, 0x0012, "IS", ""),
        (0x0020, 0x0013, "IS", str(DEPTH - z)),
        (0x0020, 0x0032, "DS", f"30\\-80\\{position:g}"),
        (0x0020, 0x0037, "DS", r"0\1\0\-1\0\0"),
        (0x0020, 0x0052, "UI", uid("frame")),
        (0x0020, 0x1040, "LO", ""),
        (0x0028, 0x0002, "US", 1),
        (0x0028, 0x0004, "CS", "MONOCHROME2"),
        (0x0028, 0x0010, "US", HEIGHT),
        (0x0028, 0x0011, "US", WIDTH),
        (0x0028, 0x0030, "DS", r"3\4"),
        (0x0028, 0x0100, "US", 16),
        (0x0028, 0x0101, "US", 12),
        (0x0028, 0x0102, "US", 11),
        (0x0028, 0x0103, "US", 0),
        (0x0028, 0x1052, "DS", "-1024"),
        (0x0028, 0x1053, "DS", "2"),
        (0x0028, 0x1054, "LO", "HU"),
        (0x7FE0, 0x0010, "OW", struct.pack(f"<{len(samples)}H", *samples)),
    )
    if series == "missing-position" and z == 31:
        attributes = tuple(attribute for attribute in attributes
                           if attribute[:2] != (0x0020, 0x0032))
    return (bytes(128) + b"DICM" + element(0x0002, 0x0000, "UL", len(meta)) + meta
            + b"".join(element(*attribute) for attribute in attributes))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    variants = parser.add_mutually_exclusive_group()
    variants.add_argument("--irregular", dest="series", action="store_const", const="irregular",
                          help="offset one slice by 1 mm to exercise import rejection")
    variants.add_argument("--missing-position", dest="series", action="store_const",
                          const="missing-position", help="omit Image Position from one slice")
    parser.set_defaults(series="regular")
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    names = {f"slice-{z:03d}.dcm" for z in range(DEPTH)}
    if any(path.name not in names or not path.is_file() or path.is_symlink()
           for path in args.directory.iterdir()):
        parser.error("use a directory containing only files produced by this generator")
    for z in range(DEPTH):
        path = args.directory / f"slice-{DEPTH-1-z:03d}.dcm"
        data = dicom_slice(z, args.series)
        if path.exists():
            if path.read_bytes() != data:
                parser.error(f"refusing to overwrite {path}")
        else:
            with path.open("xb") as output:
                output.write(data)
    print(f"{DEPTH} synthetic CT slices in {args.directory}")


if __name__ == "__main__":
    main()
