# DicomNavXR

Standalone research prototype for inspecting CT volumes and bone meshes on Meta Quest 3, with local CT preparation on macOS. Experiments involving tracking, registered overlays, and mixed reality-guided liver puncture are limited to phantoms. The prototype is for research use only. Clinical use and patient decisions are prohibited.

## Get started on macOS (M4, 24 GB)

1. Extract the ZIP and open a terminal in the project directory.
2. Run `bash setup_macos.sh` to check the required tools. Run `bash setup_macos.sh --install` to explicitly opt in to installing packages through Homebrew, which must already be installed.
3. Open Android Studio and install the SDK, NDK, and CMake through SDK Manager. Verify compatible versions with Codex using official documentation.
4. Run `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure`.
5. Open the project in Codex and use [MASTER_PROMPT.md](MASTER_PROMPT.md) as the task.
6. Enable Quest developer mode and USB debugging. Check the connection with `adb devices`.

The host build checks the C++20 core. The standard OpenXR and Vulkan app displays companion CT volumes and their bone meshes transferred from the Mac. Volume and Mesh share placement and hand controls. Direct DICOM import is disabled by default. [Android build and transfer guide](android/README.md) · [Hand controls](docs/HAND_CONTROLS.md) · [Project status](docs/STATUS.md)

The research viewer supports synthetic CT series, phantom scans, and real CT series that have been anonymized beforehand and approved for research. Real CT series and derived image data stay on the Mac and Quest. Keep these data and any patient information out of Codex, Git, logs, and the cloud. The Quest app runs without network permission.

Check the available APIs and versions before implementing changes. [Khronos OpenXR](https://registry.khronos.org/OpenXR/) · [Khronos Vulkan](https://registry.khronos.org/vulkan/) · [Android NDK](https://developer.android.com/ndk) · [Meta Horizon](https://developers.meta.com/horizon/)

## Project progress

The [implementation roadmap](docs/ROADMAP.md) defines the acceptance criteria. [Project status](docs/STATUS.md) records the verified toolchain, test results, and remaining work for the next session.
