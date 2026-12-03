# Project status as of November 26, 2026

All files in the starter package were reviewed. The working directory is a local Git repository on `main`. Local commit `3c155ee` records work through M2. At this stage the C++20 host core contained only checked memory arithmetic. The M1 sources are in `android/`, `native/xr/`, and `shaders/`. The app is designed to operate offline. Milestone 1 passed functional acceptance testing. Device installation received separate approval.

| Check | Result |
| --- | --- |
| Host | Apple M4, 24 GB, arm64, macOS 27.2.1 per `sw_vers`, approximately 85 GiB free |
| Build tools | AppleClang 21.0.0.21000401, Command Line Tools, CMake 4.5.1, Ninja 1.13.2, glslangValidator 16.6.0 |
| Java | Android Studio is installed and its bundled OpenJDK 25.0.4.1 launches directly. System Java finds no runtime. JDK 17 still needs to be installed for the proposed build. |
| Android SDK | The default path is absent, SDK environment variables are empty, and `sdkmanager` is missing from PATH. Check for an alternate Studio SDK path in M1. |
| ADB | The Homebrew binary is installed. The version check fails when the sandbox attempts to create `~/.android`, even with a temporary `ANDROID_USER_HOME`. The device connection is unverified. |
| Shell | `~/.zshenv` references the missing `~/.cargo/env`. The host build ran despite the startup message. |
| Host tests | 1/1 passed, including 500 MiB for the reference volume, a zero dimension, and overflow. |
| Android build | The local build succeeded. The ARM64 debug APK, signature, and merged manifest were verified. |
| Quest hardware | The user confirmed startup, stereo, the research notice, passthrough, resuming after switching apps, the forced opaque cold start, and the visible fallback. Device logs confirm the simulated failure and opaque frame submission. The cold-start log records the device build, runtime, and first passthrough stereo frame. |

## Reproduce the host test

```bash
build_dir=$(mktemp -d /tmp/dicomnav-host.XXXXXX)
cmake -S . -B "$build_dir" -G Ninja
cmake --build "$build_dir"
ctest --test-dir "$build_dir" --output-on-failure
```

## Resume work

Read AGENTS.md, MASTER_PROMPT.md, ROADMAP.md, and this status record first. Add each work package's architectural decisions to ARCHITECTURE.md or a linked decision record. Record dates, changes, commands, results, and remaining issues in STATUS.md. Document dependency versions, sources, and licenses. Record device status and test results according to VALIDATION.md. Obtain approval before installing on Quest. Check the Git state before resuming.

## Plan review

The findings from the Astra review at high reasoning effort are incorporated. The [roadmap](ROADMAP.md) covers acceptance criteria for immersive cold start, forced VR fallback, passthrough failures, local DICOM sources, and XR reference space changes. At the time of review, DICOM support was limited to synthetic series and phantom scans. The expanded scope for local CT research took effect on December 1, 2026. The review updated the plan. Host, build, and device results appear above.

## M1 · Host recheck and build environment

- Configured and built the host again with Ninja in a fresh temporary directory. CTest reported 1/1 passed.
- The shell could not resolve the download hosts `dl.google.com`, `services.gradle.org`, `raw.githubusercontent.com`, and `api.adoptium.net`. The Android SDK, NDK, and a local JDK 17 were absent from the standard paths checked.
- The Gradle wrapper from the installed Android Studio template was checked against Gradle's official checksum list. The wrapper JAR and the Gradle distribution it launches are versioned separately. [Gradle checksums](https://gradle.org/release-checksums/)
- The [M1 acceptance procedure](VALIDATION.md) covers static artifact checks, device runs, and the simulated passthrough failure.

## M1 · Implementation and verification

- The Android app configures an immersive Quest 3 launcher, JNI error display, the Khronos loader through Prefab, and C++20 for `arm64-v8a`. The native scene uses an OpenXR session, two Vulkan swapchains, asymmetric stereo geometry, and a visible research notice.
- After checking the extension and the system, the app adds passthrough as an underlay. The `force_opaque` launch option forces VR. `simulate_passthrough_failure` takes the runtime error path to switch to VR after 180 submitted passthrough stereo frames.
- Both GLSL shaders compiled on the host with `glslangValidator -V --target-env vulkan1.0` and passed `spirv-val --target-env vulkan1.0`. These checks validate the host-compiled modules. NDK shader compilation and the graphics pipeline on Quest remain unverified at this stage.
- The syntax of `android/gradlew` was checked. The APK verifier accepted a synthetic archive and manifest with the expected structure and rejected a manifest with Internet permission. Checking the actual APK requires the build.
- The wrapper was tested with `./android/gradlew --project-dir android --no-daemon :app:assembleDebug` using Android Studio's JBR and a temporary Gradle cache. It reported `UnknownHostException: services.gradle.org` before configuring the project. The intended build toolchain uses JDK 17 and requires the pinned Android packages.
- Build commands, versions, licenses, and ADB and logging commands are in the [Android guide](../android/README.md). The next step is a build with the required packages and download access or a prefilled cache, followed by APK verification and approval before installation.

## M1 · Code review fixes

- After `XR_FRAME_DISCARDED`, the frame loop renders the newly begun frame if `shouldRender` and the other conditions are met. The return value refers to the previous frame, which was still open. [Khronos `xrBeginFrame`](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrBeginFrame.html)
- The stereo renderer uses distinct transform types for local XR, eye, head, and clip spaces. Composition requires a matching intermediate space. The GLSL push constant layout stays at 64 bytes.
- Host CTest reported 1/1 passed. A separate C++20 compiler check confirmed valid composition and inversion and rejected reversed or incompatible transforms. The Android build and Quest acceptance testing remain pending at this stage.

## M1 · Toolchain recheck

- JDK 17, the default SDK path, and a local Gradle cache were still missing on the next build attempt. Shell requests to `services.gradle.org` and `dl.google.com` again failed DNS resolution. The Android build remained blocked pending the toolchain and build dependencies.

## M1 · Android Studio installed the base SDK packages

The default SDK path contains platform `android-37.0`, Build Tools 36.0.0, and Platform-Tools. The pinned M1 build still requires platform 34, Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1, and a discoverable JDK 17. The documented APK checks require Command-Line Tools. The wrapper again exited before project configuration with `UnknownHostException: services.gradle.org` when run with Android Studio's JBR.

## M1 · Additional SDK packages installed

Android API 34 and the SDK Command-Line Tools are present, as are NDK 30.0.16248370 and Build Tools 36.0.0. M1 still requires Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1, and JDK 17. DNS still blocks the Gradle download from this session.

## M1 · Pinned Android packages available

API 34, Build Tools 35.0.0, NDK 27.0.12077973, CMake 3.22.1, and the Command-Line Tools are present in the default SDK path. JDK 17 was absent from the paths checked. The Gradle download host still fails to resolve in this session. The first APK build requires a local JDK 17 and a terminal run with download access.

## M1 · Debug APK built and verified

The local terminal build produced
`android/app/build/outputs/apk/debug/app-debug.apk` (3,303,376 bytes) on
November 26, 2026 at 09:17. The installed macOS JDK is Homebrew OpenJDK
17.0.21.1. `apksigner verify --verbose` confirmed APK Signature Scheme v2.
`android/verify_apk.py` confirmed the ARM64 ELF libraries, OpenXR loader,
both SPIR-V assets, and the immersive launcher entry with runtime queries.
The merged manifest has no Internet permission. The verified APK's SHA-256 is
`b5d87a70669ad3642e5bdbe25e640055c94ffd51f49774ef7d65577555acce6b`.

Installation received separate approval. The Codex sandbox blocked the
ADB service. The user installed the app locally and confirmed it launched
on Quest. The user also confirmed stereo parallax during head movement,
the visible research notice, passthrough, return to the scene after switching
apps, the forced opaque cold start, and the visible transition from
passthrough to the opaque stereo scene during the simulated failure test.

### Quest 3 · Simulated passthrough failure

On November 26, 2026, `am start -W` reported a cold-start `Status: ok` for
`simulate_passthrough_failure=true`. The supplied device log shows the
simulated failure event after 180 passthrough stereo frames at 11:53:30.395,
the switch to opaque VR, and the first successful submission of an opaque
stereo frame at 11:53:30.406. The excerpt then shows `STOPPING` and
destruction of the OpenXR instance. It omits the Horizon OS and runtime
versions.

The Quest reports `UP1A.231005.007.A1` for `ro.build.display.id`. The
subsequent log capture returned no lines for the OpenXR runtime or enabled
extensions. The Horizon OS version and OpenXR startup diagnostics were
still unrecorded at this stage.

### Quest 3 · Cold start and M1 acceptance

The November 26, 2026 cold start on Meta Quest 3 reported incremental
device build `53145330026600520`, display ID `UP1A.231005.007.A1`,
and OpenXR runtime `Oculus 210.137.0`. The separate Horizon OS version
display was not recorded. Enabled extensions were
`XR_KHR_android_create_instance`, `XR_KHR_vulkan_enable2`, and
`XR_FB_passthrough`. The app initialized Vulkan 1.0 on Adreno 740
and created a 1680 × 1760 swapchain with three images and format ID 43
for each eye. The log shows `READY` at 11:56:01.001 and
`First stereo frame submitted (passthrough)` at 11:56:01.095.

M1 passed functional acceptance testing with a simulated passthrough
runtime failure. A real runtime failure and the XR initialization error
dialog were not deliberately triggered on this device. M2 covers
synthetic 16-bit CT, Vulkan ray casting, orthogonal MPR, and a GPU
performance baseline.

## M2 · Synthetic CT, ray casting, and MPR

- The Android sources for version 0.2.0 contain the deterministic
  16-bit HU phantom, stereoscopic Vulkan ray casting with perspective
  maximum intensity projection, and three orthogonal MPR slices.
  Preview (128 × 128 × 250) and benchmark (512 × 512 × 1000) use the
  same 384 × 320 × 500 mm physical extent.
- The benchmark profile logs image format, texture limits, memory
  allocations, timing, and thermal status. The runtime counter for
  dropped compositor frames is optional and is logged separately
  from estimated gaps in OpenXR display times.
- **Host.** CTest passed 2/2 tests. The host test compares all 4,096,000
  preview voxels with an independent reference. The reference export
  produced six PGM files. The [M2 acceptance procedure](VALIDATION.md)
  defines the commands and axes.
- **Native Android.** CMake 3.22.1 and NDK 27.0.12077973 compiled and
  linked the ARM64 library with the cached OpenXR loader 1.1.54.
  All four GLSL shaders compiled with the NDK's `glslc` for Vulkan
  1.0 and passed `spirv-val`.
- **Android APK.** Gradle 8.11.1 launched from a temporary offline cache.
  The Gradle daemon failed to bind the local socket with
  `Operation not permitted`. The debug output directory still held
  the M1 artifact (0.1.0). The updated APK verifier detected its missing
  phantom shaders. The next run uses the [Android build command](../android/README.md)
  in the local terminal.
- **Quest.** M2 was not installed at this stage. Comparing GPU output
  with the reference and measuring runtime, memory, and thermal data
  for the 500 MiB baseline remain pending. Obtain approval before
  installing the M2 APK.

### M2 · Maximum intensity projection review fix

The fragment shader traverses voxel boundaries toward the eye from the
rasterized exit point. It evaluates voxels with a visible ray segment
of positive length. For equal HU, the segment closest to the eye sets
the depth. Each MPR plane continues to use its original sampling path.

The targeted oblique preview ray through voxel `(60,67,100)` returns
1200 HU. The previous sampling returned 50 HU. Sol at high reasoning
effort compared a CPU implementation with independent voxel intersection
calculations using edge cases and 10,000 random rays. Astra at high
reasoning effort independently confirmed the intersection calculation
for the regression case and reported no blocking findings. The volume
box must still provide a rasterizable exit point before the far clipping
plane.

Host CTest passed 2/2 tests. The corrected shader passed the NDK shader
compiler and `spirv-val` for Vulkan 1.0. The APK build, shader execution,
and GPU timing on Quest remain pending at this stage.

### M2 · Debug APK built and verified

The local build produced `android/app/build/outputs/apk/debug/app-debug.apk`,
version 0.2.0 (code 2), on November 26, 2026 at 12:16. The APK v2 signature
is valid. `verify_apk.py` confirmed ARM64, the OpenXR loader, all four
shaders, and the immersive manifest without Internet permission.
The embedded phantom fragment shader matched the shader compiled from
the corrected source byte for byte and passed Vulkan 1.0 SPIR-V
validation. APK SHA-256
`ecba86cc26b96755ac2794ea09cf92c68dd55045552ec5b412b97c52952c0d58`.
Local installation on Quest reported `Success`. `dumpsys package`
confirmed version 0.2.0, code 2, minSdk 32 and targetSdk 34.
Visual inspection and benchmarking were pending at this stage.

The user confirmed the visible CT projection and all three labeled MPR
slices in the preview on Quest 3. Visual comparison with the host
references remains pending. The first 500 MiB measurement follows below.

### M2 · First 500 MiB baseline on Quest 3

On November 26, 2026, verified APK 0.2.0 launched with
`baseline_500mib=true` and passthrough. The device supported the
`R16_SINT` image of 512 × 512 × 1000 voxels. The 500 MiB payload used
507.8 MiB of Vulkan image memory. The staging buffer used 16 MiB.
Generation and upload took approximately 2.78 s. The runtime reported
90 Hz and a frame budget of 11.111 ms.

| Measurement window | Submitted frames | GPU mean / maximum | Mean CPU thread time | Estimated gaps | Reported compositor counter at window end |
| --- | ---: | ---: | ---: | ---: | ---: |
| Through 10.1 s | 102 | 94.290 / 214.961 ms | 0.793 ms | 820 | 142 |
| Through 20.1 s | 392 | 15.079 / 269.876 ms | 0.608 ms | 513 | 220 |

Android reported thermal status 0 and headroom 0.501 in both windows.
The user observed severe stuttering. Mean GPU time exceeded the 90 Hz
budget in both windows. The device loaded the full-resolution volume,
and rendering missed the performance target.

### M2 · Accelerated rendering path in 0.2.1

MIP now traverses 8 × 8 × 8 voxel blocks in the viewing direction.
An additional texture holds exact block maxima. In the large profile
it measures 64 × 64 × 125 texels (1,024,000 bytes of texel data).
The shader skips blocks that cannot exceed the current visible
maximum and traverses voxel boundaries in the remaining blocks.
The optimization applies to volume traversal.

- CTest passed 2/2 tests, including signed block maxima and partial
  boundary blocks.
- A CPU comparison of both traversal methods found matching visible
  HU and depth for 300,000 random and edge-case rays and 25,929 rays
  from the large dataset. In the large dataset sample, texture accesses
  dropped from approximately 16.26 million to 2.20 million. These
  counts come from the CPU comparison.
- The Android ARM64 cross-build and the four shaders' SPIR-V
  validation passed. Local APK 0.2.1 (code 3) was built. Signature,
  ARM64, four shaders, and the immersive manifest were verified.
  SHA-256 is `35dbfd4013083453fe71d22ad0e743aa2daf66f5ee1e06d9256a4092fb3034a8`.
- The user reported a substantial visual improvement on Quest with
  possible slight residual stuttering. A repeat measurement was
  pending. The log entry `M2 mip traversal=brick_dda` identifies the
  optimized path.

### M2 · Further Quest measurement with version 0.2.0

The user reported considerably smoother rendering with possible
residual stuttering. In the supplied log the runtime switched briefly
to 90 Hz and returned to 72 Hz after about 0.1 s. The following
windows used a frame period of 13.889 ms.

| Measurement window | Submitted frames | GPU mean / maximum | Mean CPU thread time | Estimated gaps | Compositor counter at window end |
| --- | ---: | ---: | ---: | ---: | ---: |
| Through 10 s | 507 | 17.550 / 25.522 ms | 0.700 ms | 218 | 230 |
| Through 20 s | 591 | 12.376 / 22.217 ms | 0.665 ms | 129 | 361 |
| Through 30 s | 720 | 0.229 / 0.433 ms | 0.614 ms | 0 | 361 |

Thermal status 0 and headroom 0.488 held throughout this excerpt.
The reduction in rendering work in the third window is unexplained.
The excerpt lacks startup lines for the rendering path and dataset
and gives no viewing direction. Process ID 982 corresponds to the
run before the update. The subsequent package query confirmed
version 0.2.0 (code 2). For comparison, capture another 500 MiB
cold start with the rendering path and resolution in the log and
keep the full volume in view. The 90 Hz target remains open.

### M2 · Second Quest run at 72 Hz

The user supplied another 30 s run. The active refresh rate was
72 Hz (13.889 ms) in all three windows. Thermal status 0 and
headroom 0.463 held.

| Measurement window | Submitted frames | GPU mean / maximum | Mean CPU thread time | Estimated gaps | Compositor counter at window end |
| --- | ---: | ---: | ---: | ---: | ---: |
| Through 10 s | 519 | 14.436 / 27.147 ms | 0.676 ms | 191 | 184 |
| Through 20 s | 549 | 17.034 / 23.662 ms | 0.688 ms | 172 | 357 |
| Through 30 s | 523 | 17.905 / 24.528 ms | 0.691 ms | 198 | 563 |

Six stereo views were also invalid in the first window. Mean GPU time
exceeded the budget in every window. The log excerpt begins after
initialization and omits the dataset and rendering path. The process
ID was again 982. The package query confirmed version 0.2.0 (code 2).
Both follow-up measurements therefore use the version before block
maxima. Quest measurement for 0.2.1 remained pending at this stage.
A second block level was investigated only as a temporary CPU prototype.

### M2 · ADB restored and version 0.2.1 launch confirmed

The user disabled and re-enabled Quest developer mode, which restored
USB debugging authorization. The user confirmed that version 0.2.1
ran on Quest. The 500 MiB measurement for this version was still
pending. The previous measurements use 0.2.0.

### M2 · Confirmed 90 Hz measurement with version 0.2.1

On November 26, 2026, the Quest log confirmed the 512 × 512 × 1000
dataset and `traversal=brick_dda`. Both windows ran at 90 Hz with
an 11.111 ms frame period. The volume texture used 532,480,000 bytes.
The block texture used 2,560,000 bytes of GPU memory for 1,024,000 bytes
of texel data. Generation and upload took 3.10 s.

| Measurement window | Submitted frames | GPU mean / maximum | Mean CPU thread time | Estimated gaps | Compositor counter at window end |
| --- | ---: | ---: | ---: | ---: | ---: |
| Through 10 s | 897 | 8.236 / 12.339 ms | 0.645 ms | 6 | 9 |
| Through 20 s | 896 | 8.352 / 12.055 ms | 0.630 ms | 5 | 15 |

Thermal status 0 and headroom 0.512 held throughout the excerpt.
Mean GPU time was within the 90 Hz budget in both windows. Individual
spikes and reported frame gaps remained. The 20 s sample leaves
sustained 90 Hz rendering unverified. The user declined the longer run.
Visual comparison of MPR with the host reference images was also
unconfirmed.

The preview references were additionally exported as PNGs in
`build/m2-reference/` for visual MPR acceptance testing. Each of the
three PNGs uses its plane's physical aspect ratio. CTest passed 2/2
when the references were re-exported. The user ended M2 device
testing after the 20 s measurement. Long-term stability was untested.

## M3 · Implementation and verification

The sources for APK 0.3.0 include a local folder picker using Android's
Storage Access Framework, a DCMTK importer for classic uncompressed CT
series, a transfer function, and volume-local clipping. The importer
validates LPS geometry, sorts slices spatially, and preserves HU values
exactly representable in signed 16-bit integers. All test data are
synthetic. The [Android guide](../android/README.md) documents formats,
controls, and build variants.

- The host CMake build without DCMTK succeeded. CTest passed 3/3 tests,
  including DICOM geometry and HU validation. The independent Python
  generator produced regular, shifted, and incomplete synthetic series.
- Android resources and the JNI bridge compiled with API 34 and JDK 17.
  The native Android ARM64 library with the DCMTK decoder disabled
  linked with NDK 27.0.12077973. Four shaders passed NDK compilation
  and SPIR-V validation for Vulkan 1.0.
- Eight pixel-exact tests passed with Android SDK SwiftShader on the Mac.
  They check MIP, the transfer function, partial-voxel clipping, and MPR,
  among other cases, with a directly generated HU test volume. The
  software tests exercise the rendering path without a Quest or DICOM
  file import.
- The full DCMTK archive was unavailable in this session. Shell downloads
  failed DNS resolution. The full host decoder test and APK with import
  enabled remained pending. The picker, offline import, and rejection
  of other sources still needed Quest testing. No M3 APK had been installed.

### M3 · Full build with a local DCMTK source tree

At the user's explicit request, the existing extracted `dcmtk-3.7.0.tar`
was used as a local source tree. This run skipped verification against
the official archive. The standard download configuration still uses
the published hash. The local TAR's identifying SHA-256 is
`877722c22e791597e019cb3252f0b40508ceac63aeddf4f27863e6cd9202f29f`.

The first full build exposed a required link dependency from `ofstd`
to `oficonv` and a missing Android constant for DCMTK's default temporary
directory. After correcting both issues, **7/7 CTests** passed on macOS.
These include reading the synthetic CT series with LPS and HU reference
values and rejecting missing or shifted slices, mixed series, and
duplicate instances. The direct Android NDK build with DCMTK enabled
linked the native library as AArch64 ELF. The Gradle APK and Quest import
tests were pending. The local Gradle build can use the prepared source
tree with `-PdcmtkSourceDir`.

The manifest merge was checked directly with Android Gradle Plugin
8.9.2 (Manifest Merger 31.9.2) and the OpenXR loader AAR 1.1.54.
The merged manifest contains the local folder picker, the document
provider, both OpenXR broker authorities, and both OpenXR service
queries. It requests no Internet permission.

### M3 · APK 0.3.0 built and verified

The local Gradle build with DCMTK from the prepared source tree
succeeded. The SDK XML and CTest emulation messages were warnings.
APK signature and manifest queries for OpenXR and the local folder
picker were verified. The ARM64 payload contains the DCMTK file
objects and JNI import function. The manifest requests no Internet
permission. APK SHA-256
`6d21a1d2a7c5a5b6fe83d6d2f02513b09bda8c50a1bd5f5641c25f0ba31a1bd0`.
The three synthetic series were generated in `build/m3-fixtures`.
Installation and Quest import were pending at this stage.

### M3 · Manual launch on Quest 3

On November 27, 2026, the user confirmed manual installation and
operation of v0.3.0 on Quest 3. In response to the DICOM test instructions,
the user reported that it worked. This response is recorded as
confirmation of standard DICOM import. The user then confirmed
Quest rejected both synthetic negative cases, `irregular` and
`missing`, as expected.

## M4 · Camera feasibility

The connected Quest 3 reported Android 14 and incremental build
`53145330026600520` over ADB. The package manager lists
`horizonos.permission.HEADSET_CAMERA`. Camera access and available
metadata require device verification.

The initial diagnostic is a separate debug package, now named
`org.dicomnavxr.research.cameraprobe`, with version `0.3.0-camera-probe`.
It requests headset camera permission and opens an RGB camera identified
by Meta vendor tags when the user explicitly starts a measurement. It
matches up to eight YUV frame timestamps per burst to Camera2 capture
results. It logs metadata only and keeps camera and marker poses separate
from the XR display.

- **Host.** 7/7 CTests passed with local DCMTK.
- **Android.** Both offline debug builds and APK checks passed. The
  standard build requests no camera permission. The signed diagnostic APK
  is at `build/m4/camera-probe.apk`.
- **Quest.** The ADB device query succeeded. After approval, the diagnostic
  APK installation reported `Success`. ADB reported `Status: ok` for
  the cold start of `CameraProbeActivity`.

### M4 · First camera burst on Quest 3

On November 27, 2026, the app logged that `HEADSET_CAMERA` was granted
and identified both passthrough RGB cameras via Meta vendor tags (ID 50
on the left and ID 51 on the right on this device). The left camera
returned eight `YUV_420_888` frames at 1280 × 960. All eight frame
timestamps matched their capture results and increased strictly
monotonically.

- Sensor intrinsics `fx, fy, cx, cy, skew` in pixels were
  `[1164.7283, 1164.7283, 870.2019, 868.0207, 0.0]`.
  Sensor area was 1728 × 1728, reported stream crop was
  `Rect(0, 216 - 1728, 1512)`, and sensor orientation was 0°.
  The camera provided no distortion value. Projection to stream pixels
  needs verification against a calibration pattern.
- Lens pose reference was `1`. Rotation in XYZW order was
  `[-0.9953617, 0.0026193936, -0.0036621147, 0.09609781]`.
  Translation in meters was `[-0.031976625, -0.017738238, -0.06278466]`.
  A transform to OpenXR view space remains unverified.
- The time base was `UNKNOWN_sensor_only`. The timestamps match the
  capture results for that camera. Capture-to-XR latency is undetermined.

Device checks for denied permission, pausing and restarting, and marker
and reference measurements remain pending.

### M4 · Passive 2D marker detection

Diagnostic version `0.3.0-camera-probe-apriltag` processes YUV luma using
AprilTag 3.4.5 and the `tag36h11` family. It logs the ID and four corners
in source image pixels with the sensor timestamp. It counts skipped frames
separately when the worker is busy. The [A4 template](fixtures/apriltag-tag36h11-id0-a4.pdf)
contains ID 0 with a nominal 80 mm outer black side. Pose and registration
are reserved for later experiments.

- **Host.** 7/7 existing CTests passed with local DCMTK. A JNI smoke test
  using the rasterized A4 template detected ID 0 and four corners within
  0.5 mm of the vector edges. An empty field produced zero detections.
  Invalid buffers were rejected.
- **Android.** Offline builds and APK checks passed for both variants.
  The signed diagnostic APK at `build/m4/camera-probe-apriltag.apk`
  contains the ARM64 detector and its BSD-2-Clause license. The standard
  build omits the detector and camera permission.
- **Quest.** The positive AprilTag run and marker-free run were deferred.
  The updated AprilTag diagnostic APK was not installed. Performance
  verification for large imported CT volumes has priority.

### CT performance · Unattended OpenXR launch

The ADB cold start of v0.3.0 with `baseline_500mib=true` initialized
OpenXR and Vulkan on Quest 3. Android then immediately reported
`paused/stopped`. The log contained no submitted stereo frame or GPU
frame timing for the new process.

### CT performance · Offscreen comparison on Quest 3

The separately built NDK benchmark imported both series with the app
importer and used the app renderer and byte-identical SPIR-V shaders.
It measured 60 fixed stereo pairs per mode after twelve warm-up pairs
on the Adreno 740. The results are the sum of GPU times for both views,
including MPR, expressed in milliseconds (p95). These offscreen
measurements cover only rendering, outside OpenXR, passthrough, and
compositing.

| Dataset | Resolution per view | MIP | MIP with clipping | Transfer | Transfer with clipping |
| --- | ---: | ---: | ---: | ---: | ---: |
| Synthetic, 512 × 512 × 1000 | 1680 × 1760 | 7.43 | 2.89 | 31.15 | 12.82 |
| Approved de-identified CT series, 512 × 512 × 1482 | 1680 × 1760 | 71.08 | 32.34 | 162.52 | 83.31 |
| Same CT series | 840 × 880 | 23.26 | 10.97 | 44.90 | 22.82 |
| Same CT series | 420 × 440 | 10.27 | 3.14 | 12.65 | 6.03 |
| Same CT series | 336 × 352 | 6.98 | 2.47 | 8.25 | 3.77 |

The local CT series uses 741 MiB for Int16 HU and has a voxel size of
0.696 × 0.696 × 0.400 mm. Import took 3.76 s and GPU upload took 0.60 s
on the first run. Both series generated offscreen images in all four
modes. The data stayed on the Mac and Quest. The record contains only
technical volume and timing metrics.

The real series exceeded the 11.11 ms budget at 90 Hz in all modes
at full resolution. At half resolution, unclipped MIP and transfer
rendering still exceeded the budget. These GPU measurements used fixed
views. Immersive frame acceptance and visual inspection remain pending.

Host verification passed 7/7 CTests. Comparing 262,144,000 HU values
in the synthetic DICOM series with the built-in M2 phantom showed an
exact match. Eight reference pixel checks passed on software Vulkan.

### CT performance · Combined render and volume reduction

The same local CT series was measured with the same offscreen views and
60 stereo pairs per mode. Factor 2 produces 256 × 256 × 741 voxels
(92.625 MiB of HU), and factor 4 produces 128 × 128 × 371 voxels
(11.594 MiB of HU). Both preserve the physical extent. MIP uses the
maximum among overlapping source voxels. Transfer rendering uses the
overlap-weighted mean. Downsampling also applies to MPR and changes
image detail.

| Factor | Resolution per view | MIP | MIP with clipping | Transfer | Transfer with clipping |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 840 × 880 | 15.49 | 5.43 | 20.75 | 10.67 |
| 4 | 840 × 880 | 12.86 | 3.54 | 14.32 | 6.33 |
| 4 | 672 × 704 | 8.94 | 2.63 | 14.36 | 4.38 |
| 2 | 504 × 528 | 7.64 | 2.77 | 11.97 | 4.25 |
| 4 | 504 × 528 | 7.24 | 2.39 | 9.90 | 2.60 |
| 2 | 420 × 440 | 6.89 | 2.49 | 8.85 | 2.95 |

The first headset comparison uses factor 2 at 25% resolution, with both
GPU p95 measurements below 11.11 ms. Maximums for transfer rendering were
10.27 ms GPU time and 10.89 ms for the offscreen stereo pair including
wait time. Use factor 4 at 30% for a visual comparison. Both settings
still need an immersive test.

Host tests passed 3/3 without DCMTK and 7/7 with it. Android build
`0.3.0-ct-trial` was signed and verified and is stored locally at
`build/ct-trial/app-ct-trial.apk`. The CT series was in the local
`ct-preview` folder for the Quest file picker. After approval, ADB
installation of the trial APK reported `Success`. The MIP cold start with
`dicom_volume_factor=2` and `render_scale_percent=25` reported
`Status: ok`. The user reported no stuttering while visually testing
with `ct-preview` selected. Available OpenXR logs show 72 Hz and 716–721
submitted frames per 10 s window. The final window reported zero predicted
gaps. The available log excerpt lacks import confirmation, so the frame
measurements cannot be attributed to loaded CT. The next cold start used
the transfer function with the same reduction settings and reported
`Status: ok`. The user reported seeing only the schematic images and
no vessels. Anatomical rendering in the immersive app remained unconfirmed
in both runs. ADB counted 1482 files in the Quest folder. The separate
offscreen import verified that DCMTK could read the series. In the
immersive run the path from the picker to replacement of the GPU texture
remained unverified.

The diagnostic build adds technical status messages for the picker,
staging, decoding, and upload. The displayed data type stays visible in
the scene (`SYNTHETIC PHANTOM` or `DICOM CT LOADED`). The display identifies
failure phases as well. Host tests passed 3/3 without DCMTK and 7/7 with
it. The verified ARM64 APK is at `build/ct-trial/app-ct-diagnostics.apk`.
A repeat Quest run was pending.

### CT viewer · Start without a phantom

The standard XR scene starts without a CT volume and displays
`NO DICOM LOADED` and `PRESS A TO LOAD DICOM`. After a successful
DICOM upload, it shows `DICOM CT LOADED` with MPR. The built-in
phantom generator and its `baseline_500mib` launch path were removed
from the viewer. The explicit stereo test and synthetic host import
fixtures support regression testing.

Host tests passed 3/3 without DCMTK and 7/7 with it. The offscreen NDK
build and full Android debug build passed. The signed and verified
`0.3.0-ct-viewer` APK is at `build/ct-trial/app-ct-viewer.apk`. After
approval, installation on Quest reported `Success`. The MIP cold start
with volume factor 2 and 25% render resolution reported `Status: ok`.
Visual inspection and a confirmed DICOM upload were pending at this stage.

For the first import in the viewer, the Quest log confirmed folder
selection, staging of all 1482 files, valid geometry, and complete
decoding. Approximately 41 s after the folder was confirmed, the
256 × 256 × 741 voxels were ready to upload. Android had paused the
XR session during decoding, and the log showed the work queued.
Upload and rendering still needed verification after resuming the
same session.

After resuming the same session, the user confirmed the imported CT was
visible in the headset. The Quest log shows passthrough stereo frames
at 72 Hz. In one 10 s window, 712 frames were submitted with a mean
GPU time of 6.62 ms, a maximum of 11.53 ms, and ten predicted gaps.
The confirmation covers import and visibility. User feedback about
the extra slice panels prompted their removal from the immersive view.

### CT viewer · Immersive view without slice panels

The immersive view draws the imported 3D volume centered horizontally
and omits the MPR panels and their labels. The separate offscreen
benchmark uses the original layout for comparisons. The Android build,
signature verification, and APK checks passed. The APK is at
`build/ct-trial/app-ct-volume-only.apk`. After approval, ADB reported
`Success` for installation and `Status: ok` for the cold start with
volume factor 2 and 25% resolution. The user confirmed the imported
CT was visible without slice panels. The Quest log confirmed upload
began for 256 × 256 × 741 voxels. In the second 10 s window that
followed, the app submitted 717 frames at 72 Hz. Mean GPU time was
8.48 ms, the maximum was 18.97 ms, and four frame gaps were predicted.

### CT viewer · Volume on a virtual table

The viewer defaults to direct transfer function rendering. On the first
valid head pose, it aligns the table and volume once with the viewer's
horizontal viewing direction. DICOM axes map to the table with a
right-handed transform. The importer estimates the contact surface from
the original HU values. The surface is hidden if no connected reference
is found. Volume rays terminate at the first intersection with the
opaque box.

- **Host.** 4/4 CTests passed, including table geometry.
- **Android.** ARM64 build, SPIR-V checks, signature verification, and
  APK checks passed. The APK is at `build/ct-trial/app-ct-table.apk`.
- **Quest.** The synthetic Vulkan offscreen occlusion test passed for
  both eyes (`viewer_table_occlusion=passed eyes=2`). Immersive testing
  with the approved CT series remained pending.

After approval, ADB installation succeeded. The cold start with transfer
rendering, factor 2, and 25% render resolution reported `Status: ok`.
The host run with DCMTK passed 8/8 tests.

GPU upload for the first immersive transfer function rendering completed
after approximately 41 s. The user confirmed that the scene became
visible, reported a placement problem when the app used the pose at
startup, and requested a loading display.

### CT viewer · Loading display and orientation

After each successful upload, the viewer aligns the table to the current
tracked head pose. The foot edge is 90 cm in front of the viewer, and
the tabletop is approximately 50 cm below eye level. The CT and table
are then anchored in LOCAL space at 1:1 scale.

The in-view display identifies staging, decoding, downsampling, upload,
and placement. Staging and upload also report progress. A directional
arrow appears when the volume and table are both entirely outside both
eye frusta. It disappears when either object enters either eye's view.

Android build, APK checks, and signature verification passed. Host tests
passed 5/5 without DCMTK and 9/9 with it, including placement and the
arrow. The NDK offscreen build also passed. The APK is at
`build/ct-trial/app-ct-table-guided.apk`. Immersive testing of the new
features was pending.

On November 30, 2026, Quest installation reported `Success` and the
transfer function cold start with factor 2 at 25% resolution reported
`Status: ok`. The user confirmed the build worked and reported that
the table still appeared too far away. The next requested change was
manual movement toward the viewer.

### CT viewer · Adjust distance with the controller

The foot edge starts 60 cm in front of the viewer. After import, moving
the right thumbstick down moves both the table and CT horizontally
toward the viewer. Moving it up pushes both away. The distance to the
nearest edge is adjustable from 25 cm to 2.5 m. Releasing the stick
anchors the scene at that position in LOCAL space with its orientation
and 1:1 scale.

The host run without DCMTK passed 5/5 tests, including movement and
limits. The NDK offscreen build, Android build, APK checks, and signature
verification passed. The APK is at `build/ct-trial/app-ct-table-move.apk`.
Quest controller input was pending verification.

A launch from the Quest library reported 100% render resolution
(1680 × 1760 per eye). The user reported severe stuttering. The app
was relaunched with ADB at 25% and factor 2. The updated trial build
uses these settings by default. Android build, APK checks, and
signature verification passed. After approval, installation of the
updated build reported `Success`. The ADB cold start without extras
reported `Status: ok`. Confirmation of the active resolution in the
XR log and visual testing were pending at this stage.

After DICOM upload in the corrected trial, the user reported reduced
but still noticeable stuttering. At 72 Hz (13.89 ms), the five following
measurement windows had mean GPU times ranging from 12.60 to 38.86 ms
and a maximum of 49.13 ms. One 10 s window recorded 249 submitted frames
and 472 predicted gaps. A comparison run with transfer rendering, 20%
render resolution, and factor 4 was cold-started over ADB. Device
measurements for that run remained pending.

### CT viewer · Native resolution and two thumbsticks

The user found the view at 20% render resolution too blurry and requested
native pixel resolution with reduction applied only to the CT volume.
The trial uses 100% render resolution and volume factor 16. The right
stick moves the table sideways and in depth. The left stick rotates it
around its center. Physical scale remains 1:1.

With transfer rendering at 1680 × 1760 per eye for 30 stereo pairs, the
Quest offscreen benchmark measured 18.39 ms GPU p95 at factor 8
(64 × 64 × 186) and 13.98 ms at factor 16 (32 × 32 × 93, GPU maximum
14.49 ms) from a side view at 25 cm. Both p95 values exceed the 72 Hz
budget of 13.89 ms. The heavily reduced factor 16 profile is for testing
interaction. Vessel rendering and immersive frame rate remain unverified.

Host CTest passed 5/5 without DCMTK and 9/9 with DCMTK. NDK offscreen,
Android APK, signature and package verification passed.
APK `build/ct-trial/app-ct-native-controls.apk`.

After approval, the APK installed with `Success` and cold-started without
intent extras with `Status: ok`. The immersive test at native resolution
and thumbstick checks are pending.

### CT viewer · Locally prepared volume crop

The macOS tool `ct_roi` exported a geometrically centered crop from the
approved de-identified series. The crop measured 138 × 138 × 300 voxels
over approximately 96 × 96 × 120 mm. Export preserved HU, voxel dimensions,
and the position of the cropped cells. The derived DICOM files stayed local.
Suitability of the crop as an aortic ROI remains unverified.

At 1680 × 1760 pixels per eye over 60 offscreen stereo pairs in the
`viewer-close` profile, the transfer pass took 25.25 ms GPU p95 with
the original voxels and 3.74 ms GPU p95 at factor 2 (69 × 69 × 150 voxels
at roughly 1.39 × 1.39 × 0.80 mm). The earlier reference for the whole volume
at factor 16 was 13.98 ms. Viewpoints are generated
from each volume's geometry and the timings apply to the measured load.

The 300 cropped files were copied to `Documents/DicomNavXR/ct-roi` for the
Quest file picker. An ADB cold start used 100% pixel resolution, factor 2
and transfer rendering. The immersive test remained pending at that point.

The user reported that the view looked like the whole volume and stuttered
severely. The available log showed up to 327 ms of GPU time, with no import
lines available to establish the cause.

The verified ARM64 APK `build/ct-trial/app-ct-roi-direct.apk` provides an
explicit trial launch from a fixed private app folder containing the 300
cropped files. It checks the 138 × 138 × 300 source voxels before upload and
reports `ROI 69X69X150` in the headset at factor 2. Native pixel resolution remains the default. Installation
and device verification were pending at this stage.

After approval, the ROI APK installed via ADB with `Success`. Cold start
with `load_staged_roi=true`, factor 2 and 100% render resolution reported
`Status: ok`. Import and display still required confirmation in the active
headset.

The user confirmed the automatic ROI visual test. Quest reported 72 Hz.
GPU means across six 10 s windows from 20 to 80 s were 6.75–7.15 ms,
with peaks no higher than 11.30 ms. Five windows reported zero predicted
gaps. The anatomical suitability of the geometrically centered crop
remains unverified. A vessel crop selected on the Mac was planned for
the next comparison.

### CT preparation · Local crop selection on Mac

The AppKit viewer `ct_roi_ui` loads a local DICOM series in the background.
It offers three slice orientations, window width and level, zoom, an
editable voxel box and DICOM export through the shared `ct_roi` path.
The exporter reads the cropped dataset back for verification.

The arm64 build and 10/10 host tests with DCMTK passed. The local bundle
`build/ct-trial/ct_roi_ui.app` was ad hoc signed and verified. The app
started with the approved series and the process ran. The interactive
selection and export test was pending.

The user completed interactive export and verified it with
`ct_roi --describe`. The selected crop had 162 × 172 × 944 voxels at the
original spacing. In the fixed offscreen close view at 1680 × 1760 per eye
over 60 stereo pairs each, GPU p95 was 32.09 ms at factor 2 and 4.08 ms at
factor 4. At factor 4 the app loads 41 × 43 × 236 voxels spaced approximately
2.75 × 2.78 × 1.60 mm.

The 944 exported files were copied locally to
`Documents/DicomNavXR/ct-roi-auswahl` on Quest. The viewer cold-started with
transfer rendering, 100% resolution and factor 4. Immersive detail and
frame timing verification are pending.

### CT viewer · Thumbstick zoom and local hybrid path

The left thumbstick zooms vertically from 0.5× to 2× and rotates
horizontally. The display scales around the shared table origin and starts
at 1× after a new upload. DICOM geometry and exported data are preserved.
The right stick, table, CT and direction arrow use the zoomed pose
consistently.

Host CTest passed 5/5. Android ARM64 APK, signature and package checks
passed. The local APK is `build/ct-trial/app-ct-zoom.apk`. ADB showed no
Quest at verification time. Installation and a controller visual test are
pending.

The first hybrid test calls for a shared synthetic package containing the
body surface and HU volume. The development transfer uses Wi-Fi ADB. The
APK has no network permission.

### Hybrid viewer · First synthetic build

With `load_staged_hybrid=true`, the CT trial loads the Mac-prepared
package from a fixed private app directory. It contains a synthetic DICOM
volume (112 × 88 × 128 voxels) and a matching OBJ shell in LPS millimeters.
Holding the right trigger allows the 120 mm window to move along three
axes. The shell is semitransparent and excluded in the active window.

Host CTest with DCMTK passed 13/13. Android ARM64 build, APK signature
and permission checks, and SPIR-V validation passed. The APK is
`build/ct-trial/app-ct-hybrid.apk` and the package is `build/ct-hybrid`.
ADB detected the USB-connected Quest as `unauthorized`. Installation and
device testing were pending at that point.

After USB debugging was authorized again and approval received, the hybrid
APK installed with `Success`. The synthetic package was staged in the
private app directory. Cold start with `load_staged_hybrid=true` and 100%
render resolution reported `Status: ok`. Immersive output, interaction
and GPU time still required verification.

The user confirmed that the synthetic hybrid mode worked on Quest 3.
Logs show `HYBRID 112X88X128` and 72 Hz. In the five full 10 s windows
after upload, GPU means were 0.74–1.08 ms, with a peak of 10.74 ms.
Four windows reported zero predicted gaps and one reported two.

### Hybrid viewer · Wi-Fi transfer of the 1× package

After USB authorization, Quest 3 connected over Wi-Fi using
`adb tcpip 5555` and `adb connect` with its Wi-Fi address. ADB showed a
separate Wi-Fi transport in the `device` state. The synthetic 1× package
(2.7 MiB) was copied over that transport to the app's private
`no_backup` directory. `sha256sum` on Quest and `shasum -a 256` on the
Mac produced the same hash. This verified package transfer. The earlier
1× visual test used the USB-staged package. The APK requires no network
permission for ADB transfer.

### Hybrid viewer · Higher-resolution synthetic test data

At the same physical size (336 × 264 × 512 mm), the Mac additionally
generates 224 × 176 × 256 voxels (2×) and 448 × 352 × 512 voxels (4×).
Shell geometry and movable VOI size remain fixed. The 15/15 host tests
and separate 4× import test passed. The Android ARM64 build with local
DCMTK sources, APK signature and verification of no network permission
passed.

After approval, the new APK was installed over Wi-Fi. The 2× package
(about 20 MiB) arrived with a matching SHA-256 checksum. Quest extracted
256 DICOM files and activated the package. The 1× package remains at
`ct-hybrid-1x`. Cold start at 100% eye resolution reported `Status: ok`.
The activity paused during startup. The user then confirmed smooth 2×
rendering. At 72 Hz (13.89 ms per frame), GPU means in four 10 s windows
were 0.84–2.56 ms. The peak was 15.37 ms, with three predicted frame
gaps across the windows.

The 4× package (155 MiB, 512 DICOM files) was transferred over Wi-Fi
and passed SHA-256 comparison on Mac and Quest before extraction. It
became active as `ct-hybrid`, with comparison packages at `ct-hybrid-1x`
and `ct-hybrid-2x`. Cold start at 100% eye resolution reported
`Status: ok`. The activity paused immediately after startup. The user
reported a positive visual impression after putting on the headset.
Logs confirm import of 448 × 352 × 512 voxels at 0.75 × 0.75 × 1.0 mm
without reduction. The Vulkan volume texture used 180 MiB. At 72 Hz, GPU
means in three 10 s windows were 10.45 / 11.90 / 13.29 ms, with a peak
of 24.51 ms. The windows reported 58 / 42 / 34 predicted frame gaps.
The 4× run repeatedly exceeded the 13.89 ms frame budget. The previously
confirmed smooth 2× run remains the reference.

## December 1, 2026 · Real CT data in the research viewer

The local macOS and Meta Quest 3 research viewer may process real CT
series anonymized in advance and approved for research. Real CT series
and images generated from them stay local. Keep these data and patient
information out of Codex, Git, logs and cloud services. The Quest app
runs without network permission. Experimental tracking, registered
overlays and intervention trials are restricted to phantoms. The viewer
is for research only and must not inform patient decisions. [Project rules](../AGENTS.md) · [Requirements](REQUIREMENTS.md) · [Architecture](ARCHITECTURE.md)

The approved real CT series serves as the reference for further local
visual and performance checks. Automated regression tests continue using
reproducible synthetic fixtures. For the first measurement the existing
crop was copied into private storage on Quest and opened with the existing
APK at volume factor 2 and 100% eye resolution. Import and upload
completed. At 72 Hz, GPU means in the first three 10 s windows were
2.21 / 5.13 / 5.84 ms, with a 16.88 ms peak and three predicted frame
gaps in total. This measured the standalone volume viewer. Hybrid mode
and the original grid need separate measurements.

For the hybrid trial, `ct_hybrid` generated a coarse LPS shell and a
factor 4 maximum-reduced volume from the same series on the Mac. The
export with a new series ID was imported again locally. Verification
confirmed that the shell and volume matched and checked every HU value
in the exported grid. The package is in the ignored local build
directory. The Quest app logs import and upload status and timings
without DICOM geometry values.

Host CTest with DCMTK passed 15/15. The ARM64 APK built successfully
and passed signature and no-network-permission checks. The APK was
installed on Quest, the package transferred to private app storage and
selected as the active hybrid package. Cold start at 100% eye resolution
reported `Status: ok`. The activity initially paused. The user then
confirmed that the hybrid viewer worked well. In seven available 10 s
windows at 72 Hz, GPU means were 0.58–2.27 ms, with a 3.12 ms peak.
The runtime reported zero predicted frame gaps in those windows. The
VOI position was not logged. [Local hybrid validation](VALIDATION.md#hybrid-viewer-with-a-local-research-series)

The locally prepared factor 2 package uses the same shell geometry as
the factor 4 run. Reimport checked series correspondence and the HU
values of the finer grid. Host CTest passed 15/15. The ARM64 APK with a
higher local hybrid file limit passed build, signature and package
verification.

The factor 2 APK was installed. The validated package was transferred
over Wi-Fi to private Quest app storage and activated. The factor 4
package remains separately in private storage. The factor 2 cold start
at 100% eye resolution reported `Status: ok`. The user reported a
positive visual impression. At 72 Hz, GPU means in three 10 s windows
were 6.08 / 9.61 / 3.36 ms, with a peak of 12.78 ms. The runtime
reported 13 / 3 / 0 predicted frame gaps. VOI position was not recorded.
Head and VOI movements were not standardized for the factor 2 and 4
runs.

After a successful host export, the original-grid hybrid package was
activated on Quest over Wi-Fi with the new APK. Factor 2 and factor 4
remain separately available in private app storage. Cold start at
100% eye resolution reported `Status: ok`. The user reported more
stutter and limited VOI movement. GPU means in the first four 10 s
windows at 72 Hz were 13.98–20.64 ms against a budget of 13.89 ms.
Across five windows, the runtime reported 1,036 predicted frame gaps
and a 59.76 ms GPU peak. Factor 2 was reactivated and cold-started at
100% eye resolution. The original-grid package remains available
separately for comparison.

For comparison on the original grid, a geometrically centered box with
target dimensions of 160 × 160 × 200 mm was exported. Reimport confirmed LPS placement and HU values. The shell
geometry matches the factor 4 run. The CT window moves within the crop.
Host CTest with DCMTK passed 15/15. Android ARM64 build, signature and
no-network-permission checks passed.

### Hybrid viewer · Wi-Fi repeat test at factor 2

ADB used only the authorized Wi-Fi connection to Quest 3. A small synthetic
text file was byte-identical after transfer back. The viewer used the factor
2 hybrid package already staged on Quest. Cold start at 100% eye resolution
reported `Status: ok`. The user reported a positive visual impression.

At 72 Hz, GPU means in three 10 s windows of the restarted process were
4.554 / 6.947 / 0.662 ms. Peak GPU time was 16.057 ms. The runtime
reported 0 / 3 / 0 predicted frame gaps. Head and VOI movement were
unrestricted for this run.

For a throughput measurement, the Mac streamed 97 MiB (101,711,872 bytes)
of incompressible synthetic random data over Wi-Fi ADB to the standard
input of `sha256sum` on Quest. The SHA-256 hash matched the Mac result.
The measured time of 8 s, recorded in whole seconds, corresponds to about
12 MiB/s including ADB shell and hashing overhead on Quest.

### Hybrid viewer · Grabbing the VOI with a controller

Both Touch controllers can aim at the VOI, grab it with the side grip
button and release it at a new position. Yellow marks a ray hit and green
marks a held grab. Movement is bounded by the loaded CT grid. The right
trigger with thumbsticks remains available as another control.

Host CTest passed 6/6 without DCMTK and 15/15 with locally extracted
DCMTK 3.7.0 and synthetic DICOM packages.

The Android ARM64 build with `:app:assembleDebug --offline -PwithCtTrial=true`
and locally patched DCMTK 3.7.0 succeeded. `android/verify_apk.py`
confirmed package properties including the absence of
`android.permission.INTERNET`. The new grab gesture still needs a Quest
visual test. [Visual check](VALIDATION.md#synthetic-hybrid-viewer)

### CT viewer · Aim rays, free rotation and HU preset

Both Touch controllers show an aim ray. Holding both grip buttons
rotates the CT freely around its center. When rotated relative to the
table, the table and its occlusion are skipped. **RESET** restores the
placement recorded on load, 1× zoom and the initial hybrid window.
**VESSELS HU** hides voxels at or below 150 HU and the hybrid body shell.

Host CTest passed 6/6 without DCMTK and 15/15 with DCMTK 3.7.0 and
synthetic DICOM packages.

The offline Android ARM64 build, package verification and APK signature
check passed. `build/ct-trial/app-ct-hybrid-controls.apk` was installed on
Quest. Cold start with a staged hybrid package and 100% render resolution
succeeded. Visual verification of the rays, rotation, buttons and preset
with the headset worn is pending. [Visual check](VALIDATION.md#rays-free-rotation-and-hu-presets)

### CT viewer · Initial placement, skin and interior view

**RESET** places the CT in front of the current head pose and restores
zoom, orientation, hybrid window, skin visibility and HU mode. Left
**X** with the right thumbstick raises or lowers the CT and table.
Translation can pass through the head position. **SKIN ON / SKIN OFF**
toggles the hybrid shell independently from the CT. When enabled, the
shell fades as the head approaches and disappears within the body model
for both eyes. Left **Y** cycles through three HU windows and returns to
the initial display mode.

Host CTest passed 6/6 without DCMTK and 15/15 with DCMTK 3.7.0 and
synthetic DICOM packages.

The offline Android ARM64 build, no-internet-permission check, signature
verification and NDK offscreen-tool build passed. ADB installed
`build/ct-trial/app-ct-hybrid-inside.apk` on Quest and launched it with
`load_staged_hybrid=true` at 100% render resolution. ADB reported
successful installation and launch. The controls, HU windows and
interior view still need testing with the headset worn.
[Visual check](VALIDATION.md#rays-free-rotation-and-hu-presets)

### CT viewer · VOI ONLY and SOLID 300+ HU

The hybrid viewer's **VOI ONLY** button presents the chosen crop upright,
facing the viewer, at 1.5×. Left **Y** also offers **SOLID 300+ HU**, a
shaded, opaque display at the first threshold hit.

- Host CTest with DCMTK and synthetic data passed 15/15. The new tests cover
  button hits, unchanged selection, upright orientation, scaling and
  distance with a tilted and turned head pose.
- Android ARM64 offline build, APK verification and signature check passed.
  APK `build/ct-trial/app-ct-hybrid-voi-only.apk`.
  SHA-256 `fab5cd2efe375846e2f7a2a33ad7a53503ae9f382f4d715dbd8e944cb3168a46`.
- Shader validation and the ARM64 offscreen-test build
  `ct_offscreen --verify-solid-vessels <shader-dir>` succeeded. GPU
  threshold verification and the Quest visual check are pending.
- Quest 3 USB ADB installation succeeded. Cold start with
  `load_staged_hybrid=true` and `render_scale_percent=100` reported `Status: ok`.

### CT viewer · Controller selection and direct reset

The user reported that the CT was visible and movable but controllers
could not select buttons. The revised OpenXR binding setup addresses
that case. Previously one rejected binding could remove all aim and
trigger bindings during startup. The viewer now retries each binding
individually, retains accepted bindings and logs rejections. Right **B**
places the CT in front of the current head pose without an aim ray.
The left menu button also invokes **B RESET** when OpenXR passes it to
the app. [Visual check](VALIDATION.md#rays-free-rotation-and-hu-presets)

- Host CTest passed 6/6 without DCMTK and 15/15 with DCMTK 3.7.0 and
  synthetic test data.
- Android ARM64 offline build, package and signature checks, and
  offscreen-tool build succeeded.
  APK `build/ct-trial/app-ct-hybrid-controller-fix.apk`.
  SHA-256 `f17d91ea90499b9c5981f91bcaeaa1a229d02a011562f69d60e9dfe2a2780234`.
- Quest 3 USB installation reported `Success`. Hybrid cold start
  reported `Status: ok` after 287 ms. Controller actions and the visual
  behavior with the headset worn still need confirmation.

### CT viewer · Upright VOI placement and SOFT 300+ HU

**VOI ONLY** places the selected upright grid window at eye level and 1.5×
scale. The frontmost boundary of the VOI box is 30 cm from the head along
the horizontal viewing direction. The button hides the skin. The VOI
outline and normal controls remain usable. **SOFT 300+ HU** gradually
increases opacity above 300 HU and uses an HU color gradient with shading.
[Visual check](VALIDATION.md#quest-visual-check-for-voi-only-and-soft-300-hu)

- Host CTest passed 6/6 without DCMTK and 15/15 with DCMTK 3.7.0 and
  synthetic test data.
- Android ARM64 offline build, package and signature checks, offscreen build
  and SPIR-V validation passed.
  APK `build/ct-trial/app-ct-hybrid-voi-shortcut-soft-vessels.apk`.
  SHA-256 `772780525c5e14470520aef0790369b40fe58a01df174bc28db93472e8d77fc9`.
- Quest 3 USB installation succeeded. Hybrid cold start at full render
  resolution reported `Status: ok` after 277 ms.
- The GPU offscreen check and in-headset visual test are pending.

### Smooth CT shell, HUD and idle state

The Mac builds a closed shell from smoothed convex contours of the largest
connected tissue region above −200 HU. This bridges air spaces that reach
the CT grid boundary and may bridge large exterior indentations. A table
connected to the body in the sampled data can affect the silhouette.
`ct_hybrid --refresh-envelope <source-series> <hybrid-package> <factor>`
checks series correspondence, geometry and HU before replacing
`envelope.obj`. The DICOM files remain byte-identical.

Clicking the right stick toggles the 3D HUD and its hit targets. When the
OpenXR runtime reports user absence, the viewer pauses input and frame
submission until the user returns. Quest Auto Sleep controls device sleep.
The [hand controls design](HAND_CONTROLS.md) describes later operation
without controllers.

- Host CTest passed 6/6 without DCMTK and 16/16 with DCMTK and synthetic
  data.
- Android ARM64 offline build, package and signature checks passed.
  APK `build/ct-trial/app-ct-hybrid-hud-sleep.apk`.
- The smooth shell was generated in a local copy of the factor 2 package.
  Series correspondence, geometry and HU were checked. File comparison
  confirmed byte-identical DICOM files.
- Quest 3 USB installation succeeded. The active shell was checked against
  the expected factor 2 shell and replaced after transfer verification.
  The previous shell remains in private app storage. Hybrid cold start
  at full render resolution reported `Status: ok`.
- The Quest visual check, HUD toggle and headset removal and rewear tests
  are pending. [Validation](VALIDATION.md#smooth-envelope-hud-and-quest-idle)

The [migration plan](ROADMAP.md#mac-preparation-and-local-quest-package-loading)
describes the gradual shift of DICOM processing to the Mac. The existing
Quest import remains available.

## December 2, 2026 · API 37 CT viewer test build

### Build with the standard Android SDK on the Mac

- **Android build.** After platform 34 was removed, the standard SDK
  contained only `platforms/android-37.0`. The offline build with OpenJDK
  17.0.21.1 (ARM64), Gradle 9.3.1 and AGP 9.1.1 completed all 39 tasks in
  28 seconds. Build cache and SDK download were disabled. DICOM import
  and the CT trial were enabled. The SDK metadata format warning recurred
  because the XML was version 4 and the parser supported up to version 3.
- **APK verification.** `build/ct-trial/app-ct-api37-mac-sdk.apk` is
  9,790,175 bytes. SHA-256
  `b3d39b663876751bde8830ee68b8a527dfb4eb9857ba11aef92d1ea3b134663d`.
  Package and signature verification (APK Signature Scheme v2) passed.
  Verification covered `0.3.0-ct-viewer`, ARM64, the OpenXR loader,
  shaders, immersive launcher, local folder selection, no internet
  permission and `compileSdk 37`, `minSdk 32` and `targetSdk 34`.
- **Quest 3 (device API 34).** USB installation reported `Success`.
  Cold start with a staged hybrid package at 100% recommended render
  resolution reported `Status: ok` after 296 ms. Stereo viewing in the
  headset still needs verification.

### Earlier isolated build

- **Android build.** A fresh build with OpenJDK 17.0.21.1 (ARM64),
  Gradle 9.3.1, AGP 9.1.1, Build Tools 36.0.0, NDK 27.0.12077973 and
  CMake 3.22.1 completed 39 tasks in 1:01. Build caching was disabled.
  Gradle used `platforms/android-37.0/android.jar` and `glslc` from the
  pinned NDK. The test SDK contained only platform 37.0 after the build.
  AGP warned that the SDK metadata was XML version 4 and the parser
  supported up to version 3.
- **APK verification.** `build/ct-trial/app-ct-api37.apk` is 9,790,175
  bytes. SHA-256
  `dce4481b37f7542672114d3a88cec1e05995148f6d88ad5ed53a1fd8ad28415a`.
  Signature verification confirmed APK Signature Scheme v2. The APK
  checker verified ARM64 ELF, the OpenXR loader, six SPIR-V assets,
  immersive launcher, broker and file picker queries and the absence of
  internet permission. The APK reported `0.3.0-ct-viewer`, `compileSdk 37`,
  `minSdk 32` and `targetSdk 34`. The native configuration confirmed
  the CT trial and DICOM import.

### Reproduce the isolated Android build

Run from the repository root. The [Android guide](../android/README.md)
lists required SDK packages and Java configuration. This test uses
DCMTK 3.7.0 from an already extracted local source tree. Platform 34 was
still installed in the standard SDK during the isolated test.

```bash
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
installed_sdk="$HOME/Library/Android/sdk"
dcmtk_source="$PWD/build/voi-grab-deps/dcmtk-3.7.0"
test_root=$(mktemp -d /tmp/dicomnavxr-api37.XXXXXX)
test_sdk="$test_root/sdk"
test_project="$test_root/source/android"
mkdir -p "$test_root/source" "$test_sdk/platforms" "$test_sdk/build-tools" \
  "$test_sdk/ndk" "$test_sdk/cmake"
git ls-files -z android native shaders | tar -c --null -T - -f - | \
  tar -xf - -C "$test_root/source"
for package in platforms/android-37.0 build-tools/36.0.0 ndk/27.0.12077973 \
  cmake/3.22.1 licenses platform-tools cmdline-tools; do
  ln -s "$installed_sdk/$package" "$test_sdk/$package"
done
printf 'sdk.dir=%s\nglslc.dir=%s\n' "$test_sdk" \
  "$test_sdk/ndk/27.0.12077973/shader-tools/darwin-x86_64" \
  > "$test_project/local.properties"
env -u ANDROID_SDK_ROOT ANDROID_HOME="$test_sdk" GRADLE_USER_HOME="$test_root/gradle-user-home" \
  "$test_project/gradlew" --project-dir "$test_project" --no-daemon --no-build-cache \
  --console=plain --info -Pandroid.builder.sdkDownload=false :app:assembleDebug \
  -PwithCtTrial=true -PdcmtkSourceDir="$dcmtk_source" > "$test_root/gradle.log" 2>&1
rg 'platforms/android-37\.0/android\.jar|BUILD SUCCESSFUL' "$test_root/gradle.log"
ls -1 "$test_sdk/platforms"
test ! -e "$test_sdk/platforms/android-34"
apk="$test_project/app/build/outputs/apk/debug/app-debug.apk"
apkanalyzer="$test_sdk/cmdline-tools/latest/bin/apkanalyzer"
"$test_sdk/build-tools/36.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py "$apk" --apkanalyzer "$apkanalyzer"
"$test_sdk/build-tools/36.0.0/aapt2" dump badging "$apk" | rg '^package:|^native-code:'
"$apkanalyzer" manifest min-sdk "$apk"
"$apkanalyzer" manifest target-sdk "$apk"
```

## M3 · Quest 3 hand controls on December 2, 2026

The viewer supports aim rays and pinches from both hands for DICOM import
and HUD input. The [controls guide](HAND_CONTROLS.md) covers VOI dragging,
two-handed rotation, one-handed rotation steps, scene translation, zoom
and reopening the HUD.

- **Host.** `cmake --build build/voi-grab-host -j 8` and
  `ctest --test-dir build/voi-grab-host --output-on-failure -j 8` succeeded.
  All 17 tests passed, including synthetic-pose tests of hand HUD hits,
  single pinch activation, VOI grid bounds, pose loss during a grab,
  two-handed rotation, scene translation and restoring HUD visibility.
- **Android.** The final SDK 37 build and APK verification succeeded.
  `build/ct-trial/app-ct-hands.apk` includes the native ARM64 build,
  a v2 signature and hand-tracking declarations. The APK has no internet
  permission. SHA-256
  `b7439b5613593037cc7ac1ad9abd55f796dec192a990d0afc19943c12048d911`.
- **Quest 3.** USB installation reported `Success`. Android confirmed cold
  start with a staged hybrid package at 100% render resolution
  (`Status: ok`, 282 ms). Interaction acceptance with the headset worn is
  pending. The [controls guide](HAND_CONTROLS.md) lists the planned tests.

### Extended hand gestures

The open left hand reveals the wrist menu after 350 ms. The right
index-finger pinch selects an entry. Other fingers select HU presets
directly. A two-handed grab rotates, translates and zooms from the hand
poses. The [controls guide](HAND_CONTROLS.md) lists all gestures.

- **Host.** All 17 CTests passed, including extended tests of the wrist
  menu, preset pinches and two-handed movement.
- **Android.** The offline SDK 37 build succeeded. ARM64, APK signature
  v2 and the absence of internet permission were verified. Test APK
  `build/ct-trial/app-ct-advanced-hands.apk`, SHA-256
  `1ee4c6b94eb42726f366cce5670e55b191581071839358d3522847c380894965`.
- **Quest 3.** USB installation succeeded. Android confirmed cold start
  with the local hybrid package at 100% render resolution
  (`Status: ok`, 271 ms). The user reported a positive overall experience
  with hand controls in the headset. Individual gesture results were not
  recorded in this test.

## M3 · Local CT package from the Mac

The Mac exporter `ct_package` creates `.lvrct` packages from a strictly
validated local CT series. The package path supports a half-open voxel ROI,
native resolution or maximum reduction, and an optional body shell from
the full series. The [package format](ARCHITECTURE.md#local-ct-package-from-the-mac)
describes the fields and CRC-32 check.

- **Host.** All 19 CTests with DCMTK passed. The export test uses a
  synthetic series to check the Float32 preview grid, unchanged HU in the
  native crop, maximum bins, shell placement, and rejection of invalid DICOM
  geometry and corrupted packages. The standalone package reader passed
  round-trip testing with signed HU and shell coordinates. All eight CTests
  with `DICOMNAV_ENABLE_DICOM=OFF` passed.
- **Android.** ARM64 builds with Android SDK 37 passed with and without
  DCMTK. The APK with DICOM import is `build/ct-trial/app-ct-companion.apk`.
  APK Signature Scheme v2 and the absence of internet permission in the
  manifest were verified.
- **MLX_DCM.** The production build and Metal import in the local research
  profile succeeded. The handoff test used the actual Mac exporter and
  simulated ADB.
- **Quest 3.** Device testing was pending for USB, Wi-Fi, offline cold
  start, recovery, stereo display and performance.

Start MLX_DCM in the neighboring repository with `./start.sh` and open
its usual interface at `http://127.0.0.1:5173`. **Send to Quest** is in the
existing 3D view. The separate research launcher and data category prompt
were removed. The default launch binds to the local machine. Quest export
is disabled in explicit LAN mode.

The production build and synthetic test through the regular MLX_DCM upload
passed. Two requests with 100 and 20 slices supplied all 120 slices to the
viewer and Quest package preview. The test also confirmed that the Quest
route rejects a foreign origin.

The package-based companion build without DICOM file selection
(`build/ct-trial/app-ct-companion-package-only.apk`) was installed on
Quest 3 by USB. Android confirmed cold start with `Status: ok` (326 ms).
The normal MLX_DCM API transferred a synthetic, 120-slice factor 2 series
over USB and verified the checksum on the device. The synthetic package
was removed after transfer verification and before activation. The Quest
dialog is in English. **Send** can be used immediately and preselects
the device when exactly one Quest is authorized. Package preview is
optional. A second test transferred a synthetic crop without preview
and verified the SHA-256 checksum on Quest.

### Fractional HU in Quest packages

The Mac exporter preserves fractional and out-of-range HU when the series
shares one positive rescale. The version 2 package keeps 16-bit texels and
stores the exact rational rescale separately. The Quest uses physical HU for
display and exact stored-sample bounds for preset thresholds. Integral
volumes still use version 1 when possible.

- Host: 19/19 tests passed, including synthetic export with fractional HU.
- Android: SDK 37 ARM64 package-only build and APK signature verification
  passed. `build/ct-trial/app-ct-companion-affine-hu.apk` was installed.
- Quest USB: a synthetic version 2 package transferred with matching SHA-256
  and was removed before activation. In-headset rendering is unverified.
