#!/usr/bin/env python3
"""Verify the local CT skin export and mesh-only refresh with synthetic DICOM."""

from collections import Counter
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import make_dicom_fixture as fixture


def write_series(directory, hollow):
    directory.mkdir()
    size = (64, 56, 32)
    width, height, depth = size

    def pixels(z, _size, _resolution):
        samples = []
        for y in range(height):
            for x in range(width):
                body = ((x - 32) / 24) ** 2 + ((y - 24) / 19) ** 2 <= 1
                lung = hollow and z >= 8 and ((x - 19) / 8) ** 2 + ((y - 24) / 10) ** 2 <= 1
                table = y >= 49
                samples.append(550 if (body and not lung) or table else 12)
        return struct.pack(f"<{len(samples)}H", *samples)

    with patch.object(fixture, "hybrid_pixels", pixels):
        for z in range(depth):
            (directory / f"slice-{z}.dcm").write_bytes(fixture.dicom_slice(z, fixture.HYBRID_SERIES, size, 1))


def mesh(path):
    return [line for line in path.read_text().splitlines() if not line.startswith("#")]


def verify_mesh(lines):
    vertices = [tuple(map(float, line.split()[1:])) for line in lines if line.startswith("v ")]
    faces = [tuple(map(int, line.split()[1:])) for line in lines if line.startswith("f ")]
    if len(vertices) != 96 * 34 + 2 or len(faces) != 2 * len(vertices) - 4:
        raise RuntimeError("The skin mesh did not use all scan planes and both caps.")
    edges = Counter(edge for a, b, c in faces for edge in ((a, b), (b, c), (c, a)))
    if any(n != 1 or edges[b, a] != 1 for (a, b), n in edges.items()):
        raise RuntimeError("The skin mesh has open or inconsistently wound edges.")
    # LPS x is -row, and the synthetic table starts at row 49.
    table_edge = fixture.lps_mm(0, 48.5 * fixture.HYBRID_SPACING_MM[1], 0)[0]
    if min(x for x, _, _ in vertices) <= table_edge:
        raise RuntimeError("Disconnected table samples became part of the skin mesh.")


def verify_refresh(tool, source, wrong_source, directory, factor):
    obj = directory / "envelope.obj"
    expected = obj.read_bytes()
    headers = [line for line in expected.splitlines() if line.startswith(b"#")]
    if not headers[0].startswith(b"# DicomNavXR local CT "):
        raise RuntimeError("The exported envelope is missing the current project name.")
    headers[0] = headers[0].replace(b"DicomNavXR", b"LiverNavXR")
    old_envelope = b"\n".join([*headers, b"v 0 0 0", b"v 1 0 0", b"v 0 1 0", b"f 1 2 3", b""])
    obj.write_bytes(old_envelope)
    dicom = directory / "dicom"

    def fingerprints():
        return {f.name: sha256(f.read_bytes()).digest() for f in dicom.iterdir()}

    before = fingerprints()
    denied = subprocess.run([tool, "--refresh-envelope", wrong_source, directory, factor],
                            capture_output=True, text=True)
    if denied.returncode == 0 or "do not match" not in denied.stderr or obj.read_bytes() != old_envelope:
        raise RuntimeError("A mismatched source was allowed to replace a bound envelope.")
    subprocess.run([tool, "--refresh-envelope", source, directory, factor], check=True)
    if obj.read_bytes() != expected or fingerprints() != before:
        raise RuntimeError("The mesh refresh failed to preserve the package descriptor or the DICOM bytes.")


def main():
    tool = Path(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="dicomnav-hybrid-test-") as temporary:
        work = Path(temporary)
        solid_source, hollow_source = work / "solid", work / "hollow"
        write_series(solid_source, hollow=False)
        write_series(hollow_source, hollow=True)
        solid, hollow, cropped = work / "solid-hybrid", work / "hollow-hybrid", work / "cropped-hybrid"
        subprocess.run([tool, solid_source, solid, "2"], check=True)
        subprocess.run([tool, hollow_source, hollow, "2"], check=True)
        result = mesh(hollow / "envelope.obj")
        if result != mesh(solid / "envelope.obj"):
            raise RuntimeError("A cavity connected to the scan boundary altered the skin mesh.")
        verify_mesh(result)
        verify_refresh(tool, hollow_source, solid_source, hollow, "2")
        subprocess.run([tool, hollow_source, cropped, "1", "--center-mm", "60", "60", "40"], check=True)
        if result != mesh(cropped / "envelope.obj"):
            raise RuntimeError("The DICOM crop changed the mesh from the full scan.")
        verify_refresh(tool, hollow_source, solid_source, cropped, "1")


if __name__ == "__main__":
    main()
