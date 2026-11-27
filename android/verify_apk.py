#!/usr/bin/env python3
"""Check the packaged manifest and native XR payload."""

import argparse
import subprocess
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path


ANDROID = "{http://schemas.android.com/apk/res/android}"
NAME = ANDROID + "name"
PACKAGE = "org.livernavxr.research"
LAUNCHER = PACKAGE + ".MainActivity"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify_manifest(manifest):
    require(manifest.get("package") == PACKAGE, f"Unexpected package ID (expected {PACKAGE})")
    permissions = {
        node.get(NAME) for node in manifest if node.tag.startswith("uses-permission")
    }
    require("android.permission.INTERNET" not in permissions, "APK requests internet access")
    require("org.khronos.openxr.permission.OPENXR_SYSTEM" in permissions,
            "Missing OpenXR system broker permission")

    providers = {
        authority
        for node in manifest.findall("queries/provider")
        for authority in node.get(ANDROID + "authorities", "").split(";")
    }
    require({"org.khronos.openxr.runtime_broker", "org.khronos.openxr.system_runtime_broker"}
            <= providers, "Missing OpenXR runtime broker queries")
    require("com.android.externalstorage.documents" in providers,
            "Missing local documents provider query")
    actions = {node.get(NAME) for node in manifest.findall("queries/intent/action")}
    require({"org.khronos.openxr.OpenXRRuntimeService", "org.khronos.openxr.OpenXRApiLayerService"}
            <= actions, "Missing OpenXR runtime or API-layer service query")
    require("android.intent.action.OPEN_DOCUMENT_TREE" in actions,
            "Missing document tree picker query")

    activities = [node for node in manifest.findall("application/activity")
                  if node.get(NAME) in {".MainActivity", LAUNCHER}]
    require(len(activities) == 1, f"Missing or duplicate {LAUNCHER}")
    activity = activities[0]
    require(activity.get(ANDROID + "exported") == "true", "Immersive activity is not exported")
    categories = {"android.intent.category.LAUNCHER", "com.oculus.intent.category.VR",
                  "org.khronos.openxr.intent.category.IMMERSIVE_HMD"}
    require(any(
        "android.intent.action.MAIN" in {node.get(NAME) for node in filter_node.findall("action")}
        and categories <= {node.get(NAME) for node in filter_node.findall("category")}
        for filter_node in activity.findall("intent-filter")
    ), "Missing immersive launcher intent filter")
    metadata = activity.find(f"meta-data[@{NAME}='android.app.lib_name']")
    require(metadata is not None and metadata.get(ANDROID + "value") == "livernavxr",
            "NativeActivity must load liblivernavxr.so")


def verify_payload(apk):
    with zipfile.ZipFile(apk) as archive:
        library_entries = [path for path in archive.namelist()
                           if path.startswith("lib/") and path.endswith(".so")]
        libraries = set(library_entries)
        require(len(library_entries) == len(libraries), "Duplicate native library entries")
        require({path.split("/")[1] for path in libraries} == {"arm64-v8a"},
                "Expected only arm64-v8a native libraries")
        require({"lib/arm64-v8a/liblivernavxr.so", "lib/arm64-v8a/libopenxr_loader.so",
                 "lib/arm64-v8a/libc++_shared.so"} <= libraries,
                "Missing app shared library, OpenXR loader, or shared C++ runtime")
        for path in sorted(libraries):
            with archive.open(path) as library:
                header = library.read(20)
            require(header[:6] == b"\x7fELF\x02\x01" and header[18:20] == b"\xb7\x00",
                    f"Expected little-endian ELF64/AArch64 in {path}")

        for scene in ("stereo", "phantom"):
            for stage in ("vert", "frag"):
                path = f"assets/shaders/{scene}.{stage}.spv"
                with archive.open(path) as shader:
                    magic = shader.read(4)
                require(magic == b"\x03\x02\x23\x07", f"Expected SPIR-V in {path}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    parser.add_argument("--apkanalyzer", default="apkanalyzer")
    args = parser.parse_args()

    try:
        verify_payload(args.apk)
        manifest_xml = subprocess.check_output([args.apkanalyzer, "manifest", "print", args.apk])
        verify_manifest(ET.fromstring(manifest_xml))
    except (OSError, ValueError, KeyError, zipfile.BadZipFile, ET.ParseError,
            subprocess.CalledProcessError) as error:
        print(f"APK verification failed: {error}", file=sys.stderr)
        return 1

    print("APK verified: arm64-v8a, OpenXR loader, shaders, immersive launcher, "
          "OpenXR and local picker queries, and no internet permission")
    return 0


if __name__ == "__main__":
    sys.exit(main())
