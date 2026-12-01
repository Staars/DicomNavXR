#!/usr/bin/env python3
"""Exercise the macOS ROI CLI and re-import both result series."""

from pathlib import Path
import subprocess
import sys
import tempfile


def rejected(tool, expected, *args):
    result = subprocess.run([tool, *args], capture_output=True, text=True)
    if result.returncode == 0 or expected not in result.stderr:
        raise RuntimeError(f"Expected {expected!r}. {result.stdout} {result.stderr}")


def main():
    tool, verifier, fixtures = map(Path, sys.argv[1:])
    with tempfile.TemporaryDirectory(prefix="livernav-roi-test-") as temporary:
        work = Path(temporary)
        manual = work / "manual"
        centered = work / "centered"
        regular = fixtures / "regular"
        subprocess.run([tool, regular, manual, "--voxels", "20", "21", "22", "40", "35", "26"], check=True)
        subprocess.run([tool, regular, centered, "--center-mm", "93", "91", "119"], check=True)
        subprocess.run([verifier, fixtures, manual, centered], check=True)

        rejected(tool, "new output directory", regular, manual, "--center-mm", "40", "40", "40")
        rejected(tool, "at least two slices", regular, work / "invalid", "--voxels", "5", "5", "5", "2", "2", "1")
        rejected(tool, "inside the source grid", regular, work / "invalid", "--voxels", "95", "0", "0", "2", "2", "2")
        rejected(tool, "requested physical size", regular, work / "invalid", "--center-mm", "nan", "40", "40")
        rejected(tool, "irregular spacing", fixtures / "irregular", work / "invalid", "--center-mm", "40", "40", "40")
        if set(work.iterdir()) != {manual, centered}:
            raise RuntimeError("A rejected crop left files in the destination parent.")
        if len(list(manual.iterdir())) != 26 or len(list(centered.iterdir())) != 24:
            raise RuntimeError("The output does not contain exactly one DICOM file per crop slice.")


if __name__ == "__main__":
    main()
