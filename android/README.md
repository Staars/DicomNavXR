# Android build for Meta Quest 3

The research prototype displays companion CT packages as centered 3D volumes and approved MLX_DCM meshes as standalone surfaces. A launch option opens the M1 stereo test scene. The debug APK uses the package ID `org.dicomnavxr.research` and `.MainActivity` as its immersive entry point.

Android treats the new package ID as a separate installation. Transfer CT packages again to populate the current app's private storage. Existing `.lvrct` files are compatible.

## Toolchain

| Component | Version | License and sources |
| --- | --- | --- |
| OpenJDK (macOS ARM64) | 17 | GPL-2.0 with the Classpath Exception. [OpenJDK 17](https://openjdk.org/projects/jdk/17/) |
| Gradle distribution | 9.3.1 | Apache-2.0. [Gradle checksums](https://gradle.org/release-checksums/) |
| Android Gradle Plugin | 9.1.1 | Apache-2.0. [Compatibility table](https://developer.android.com/build/releases/agp-9-1-0-release-notes) |
| Android SDK | Build Tools 36.0.0, Platform 37.0, minSdk 32, targetSdk 34, compileSdk 37 | Android SDK License Agreement. [Android SDK](https://developer.android.com/studio/) · [Meta manifest](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) |
| Android NDK and `glslc` | 27.0.12077973, including the shader compiler | Android SDK License Agreement and individual component licenses. Shaderc is Apache-2.0. [NDK installation](https://developer.android.com/studio/projects/install-ndk) · [NDK shader compiler](https://developer.android.com/ndk/guides/graphics/shader-compilers) · [Shaderc license](https://github.com/google/shaderc/blob/main/LICENSE) |
| Android SDK CMake | 3.22.1 | CMake BSD-3-Clause. [SDK package installation](https://developer.android.com/studio/projects/install-ndk) · [CMake license](https://gitlab.kitware.com/cmake/cmake/-/blob/v3.22.1/Copyright.txt) |
| OpenXR loader and headers | `org.khronos.openxr:openxr_loader_for_android:1.1.54`, Maven Central AAR/Prefab | Apache-2.0 or MIT for the loader sources and API headers. [Khronos release](https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/tag/release-1.1.54) · [Khronos licenses](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/COPYING.adoc) |

The wrapper scripts and bootstrap JAR come from the Android Studio project template. The JAR matches the official checksum published for Gradle 9.0.0 and 9.1.0 (`76805e32c009c0cf0dd5d206bddc9fb22ea42e84db904b764f3047de095493f3`). It downloads the distribution pinned separately to 9.3.1 and checks its SHA-256 against the wrapper configuration. The JAR includes its Apache-2.0 license. [Gradle checksums](https://gradle.org/release-checksums/)

Adjust the Android SDK path if your installation uses a different location. The SDK Command-Line Tools provide `sdkmanager` and `apkanalyzer`. The official macOS ARM64 download has build ID `15859902`. The build needs access to Google Maven, Maven Central, and the Gradle distribution if the packages are missing from the local cache. [Android SDK download](https://developer.android.com/studio/) · [sdkmanager](https://developer.android.com/tools/sdkmanager)

```bash
export JAVA_HOME="$(brew --prefix openjdk@17)/libexec/openjdk.jdk/Contents/Home"
export ANDROID_HOME="$HOME/Library/Android/sdk"
export PATH="$ANDROID_HOME/cmdline-tools/latest/bin:$ANDROID_HOME/platform-tools:$PATH"
sdkmanager --sdk_root="$ANDROID_HOME" --licenses
sdkmanager --sdk_root="$ANDROID_HOME" 'platforms;android-37.0' 'build-tools;36.0.0' \
  'ndk;27.0.12077973' 'cmake;3.22.1' 'platform-tools'
```

Set `glslc.dir` in `android/local.properties` to the shader tools directory in the pinned NDK. On macOS, the directory is named `darwin-x86_64` even on ARM64. Use an absolute path such as `/Users/name/Library/Android/sdk/ndk/27.0.12077973/shader-tools/darwin-x86_64`. [Shader configuration since AGP 9](https://developer.android.com/build/releases/agp-9-0-0-release-notes)

The optional Horizon OS attribute `uses-metavr-sdk` is undecided for M1. The app uses Android and OpenXR APIs. Record the installed Horizon OS version during device acceptance testing. Meta supports the Khronos loader on Quest 3 starting with Horizon OS v62. The app queries extension support at runtime. [Meta OS SDK versioning](https://developers.meta.com/vr/documentation/native/android/metavr-os-sdk-versioning/) · [Meta OpenXR support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/)

## Build and verify the debug APK

Run the following commands from the project root. Gradle uses the pinned NDK to compile the GLSL files into `assets/shaders/`. The app manifest combines the broker authorities required by the loader AAR with the local document provider authority and inherits the service queries from the AAR. APK verification checks the launcher, NativeActivity library, loader, ELF ABI, shaders, OpenXR and file picker queries, and the absence of Internet permission. [Khronos loader documentation](https://registry.khronos.org/OpenXR/specs/1.1/loader.html) · [Android package visibility](https://developer.android.com/training/package-visibility/declaring) · [APK Analyzer](https://developer.android.com/tools/apkanalyzer)

The standard APK disables direct DICOM import. Transfer companion CT packages
and their bone meshes from the Mac into the app's local storage.
For MLX_DCM exports at factors 2, 4, 8 or 16, update the Quest viewer to a
build that supports the new overlap-weighted mean filter. Existing native
and maximum-filter packages still load. To prepare a reduced package for an
earlier viewer from the command line, pass `--filter max` after the factor.

The app includes `libc++_shared.so` from the NDK. According to the SDK changelog, the Khronos loader links its own C++ runtime statically and declares `stl: none` in Prefab. Check the actual AAR and the merged output during the APK build. [Khronos changelog](https://github.com/KhronosGroup/OpenXR-SDK/blob/release-1.1.54/CHANGELOG.SDK.md) · [Android NDK C++ runtimes](https://developer.android.com/ndk/guides/cpp-support)

```bash
./android/gradlew --project-dir android --no-daemon :app:assembleDebug
apk=android/app/build/outputs/apk/debug/app-debug.apk
"$ANDROID_HOME/build-tools/36.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py "$apk"
```

## Paired CT and mesh view

Send from the local MLX_DCM viewer, then open the transfer when both files
have arrived. DicomNavXR opens the CT volume first. Select **MESH** in the
HUD or left wrist menu to inspect the bone surface and **VOLUME** to return.
With hand tracking active and the wrist menu closed, pinch the left middle
finger and thumb together to switch views. [Bare-hand controls](../docs/HAND_CONTROLS.md)
The views share model placement, rotation and zoom. Mesh uses the same
hand and controller gestures for those actions, with a HUD for mesh
inspection. The selected PLY keeps its original DICOM LPS coordinates and triangles.
[Hand controls](../docs/HAND_CONTROLS.md)

### Speed mode

Install the viewer with Android version code 5 or later to receive an
MLX_DCM transfer with optimized pairs. Each transfer opens with **SPEED OFF**
and uses the export selected in MLX_DCM. Select **SPEED OFF** in the HUD or
left wrist menu to load the smallest optimized CT and mesh pair. The viewer
tries the other optimized pair if the first fails to open. Select **SPEED ON**
to return to the selected export. Switching keeps the view, placement,
rotation, zoom and VOI window. The two speed profiles use coarser CT grids
and fewer mesh triangles. Legacy transfers open normally.

To check on Quest, send a synthetic series with all profiles, move and
rotate it, and toggle speed in volume and mesh view. Check that the view
and placement remain steady and that the CT grid label changes. With
`adb logcat -s DicomNavXR`, `Viewer speed profile active` reports `2` for
the smallest pair, `1` for the other optimized pair, and `0` for the
selected export. Repeat with only the first optimized pair and with the
baseline pair alone.

### Triangle LOD benchmark

Build the opt-in debug APK for comparisons with the synthetic PLY fixtures
from the [host mesh benchmark](../tools/mesh_benchmark/README.md). The debug
APK statically links meshoptimizer v1.3 at commit
`9e1f07b159d3cb777f1c67ed31fc11fd117986f4`. CMake verifies archive SHA-256
`e753b45fbc410031bd69cb278180ae31fa0d5430d0c3e662e3a3b100467ce0b3`.
The APK includes the upstream MIT notice at
`assets/licenses/meshoptimizer-MIT.txt`. [Pinned archive](https://codeload.github.com/zeux/meshoptimizer/tar.gz/9e1f07b159d3cb777f1c67ed31fc11fd117986f4) · [MIT license](https://github.com/zeux/meshoptimizer/blob/v1.3/LICENSE.md)

```sh
./android/gradlew --project-dir android --offline --no-daemon \
  -PwithMeshLod=true -PmeshoptimizerArchive=/absolute/path/to/the-pinned-commit.tar.gz :app:assembleDebug
python3 android/verify_apk.py --mesh-lod android/app/build/outputs/apk/debug/app-debug.apk
```

Cold start with `--ei mesh_lod 0` for full detail (the default), `1` for a
50% triangle target, `2` for a 25% target, or `-1` for adaptive detail.
A reduced level is only available when simplification reaches a strictly
smaller triangle count than the preceding available level. Fixed mode falls
back to the next available finer level. Reduced indices are generated during
import with open borders locked and a 1.5 mm meshoptimizer error setting.
All levels share the source vertices, original extent and placement. The
host CSV reports the simplifier estimate and sampled surface distances separately.

```sh
fixture=build/meshoptimizer-host/tools/mesh_benchmark/synthetic-results/uneven-sphere-oblique-rgb.ply
adb shell -T 'run-as org.dicomnavxr.research sh -c "mkdir -p files && cat > files/mesh-benchmark.ply"' < "$fixture"
adb shell am start -S -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n org.dicomnavxr.research/.MainActivity --ez mesh_benchmark true --ei mesh_lod 1
adb logcat -s DicomNavXR
```

Stage a synthetic fixture from the host benchmark in that private location.
The cold launch enables timing, opens the fixture in opaque VR, and skips CT
startup and transfer storage. A missing or unreadable fixture aborts startup.
The mesh appears 0.6 m in front of the initial gaze. Fixed modes lock viewer
controls and hide the HUD. Adaptive mode keeps mesh controls available.
Compare the fixed modes first with the same APK, fixture, initial gaze and render scale.
`Mesh LOD requested=1 active=1` identifies the first reduced index range
selected for both eyes. An `active` value of `0` means full detail. Use
`M2 frame` intervals with `view=mesh`, the expected `mesh_lod`, and a positive
`gpu_frame_samples` count. Each interval starts over when the submitted view
or active LOD changes. `view=mesh_idle` indicates the viewer submitted no
mesh draw. The full-detail baseline uploads only the original
indices. Reduced modes also upload the available reduced ranges, so compare
their resident index bytes and import time separately from draw timing.
Use `triangle_levels.csv` from the host benchmark for
the fixture's position-only triangle counts. For adaptive runs, check level
changes while approaching, backing away and zooming. Adaptive mode uses the
worse projected error estimate of the two eyes, coarsens at 0.75 pixels or less,
refines above 1 pixel, and selects full detail when the bounds reach or
pass either view's near plane.

### Place a local CT on a tabletop

Open the volume in a normal launch on Quest 3 with passthrough and hand
tracking. With a tabletop saved through Quest **Space Setup**, select
**PLACE ON TABLE** from the left wrist menu and grant optional spatial
data access if prompted. Confirmation uses the table pose once, then
returns to the regular manual controls with the CT in its new position.
[Placement controls](../docs/HAND_CONTROLS.md#place-on-table) · [Meta Space Setup](https://www.meta.com/en-gb/help/quest/853707093070890/)

## Quest tests after installation approval

```bash
adb devices -l
adb install -r android/app/build/outputs/apk/debug/app-debug.apk
adb shell am force-stop org.dicomnavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.dicomnavxr.research/.MainActivity
```

For the immersive cold-start test, also open the app from the Quest app launcher.
The app shows **NO CT LOADED** and **PRESS A TO LOAD DICOM**.
Press **A** on the right Touch controller to open the local folder picker.
Use the [host references and synthetic series](../docs/VALIDATION.md) for visual
comparison and performance tests.

### HUD and auto sleep

Press the **right thumbstick** to hide the HUD. Press it again to show it.
This hides the status display, direction arrow, buttons, HU label, and
pointer rays. Hidden buttons are inactive. The CT, table, VOI frame, and
direct controller input remain available. [Touch controllers in OpenXR](https://registry.khronos.org/OpenXR/specs/1.0-khr/html/xrspec.html#_oculus_touch_controller_profile) · [Touch Plus](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XR_META_touch_controller_plus.html)

After the headset is removed, Quest 3 uses the delay set in Horizon OS
under **Settings → Power → Auto Sleep**. If the OpenXR runtime reports
headset removal through `XR_EXT_user_presence`, the viewer suspends
input and rendering until the headset is worn again. The viewer also
follows the Android and OpenXR pause and resume states. [Meta Quest sleep behavior](https://developers.meta.com/vr/resources/vrc-quest-functional-2/) · [OpenXR presence event](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataUserPresenceChangedEXT.html)

For the Quest test, use a synthetic series and toggle the HUD off and on
while checking VOI controls and whether hidden buttons respond. Remove
the headset for longer than the configured delay and then put it back on.
Check that the CT, view, and HUD state are preserved.

Normal launches use the optimized native renderer with frame instrumentation off.
To benchmark the same renderer, start a fresh process with the ADB launch option:

```sh
adb shell am start -S -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n org.dicomnavxr.research/.MainActivity --ez render_benchmark true
adb logcat -s DicomNavXR
```

Launch again without `render_benchmark` to return to regular rendering.
Record the reported refresh rate, test duration, initial thermal status,
and viewing perspective during movement.
`DICOM image` reports the format, texture limits, and memory allocation.
`DICOM mip` records the traversal path and block texture. `M2 frame`
reports CPU thread time, wall-clock time, and Vulkan timestamps separately.
Wall-clock time after `xrWaitFrame` includes synchronization waits.
`M2 compositor` reports the actual runtime counter when available.
Estimated gaps based on OpenXR display times are a separate metric.
`M2 thermal` reports Android thermal status and headroom when available.
The viewer targets the runtime's active refresh rate, which also sets the frame budget.

### M1 regression modes

Use a separate cold start for each set of launch options.

```bash
adb shell am force-stop org.dicomnavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.dicomnavxr.research/.MainActivity \
  --ez stereo_test true --ez force_opaque true

adb shell am force-stop org.dicomnavxr.research
adb shell am start -W -a android.intent.action.MAIN \
  -c com.oculus.intent.category.VR -n org.dicomnavxr.research/.MainActivity \
  --ez stereo_test true --ez simulate_passthrough_failure true

adb logcat -d -s DicomNavXR OpenXR-Loader AndroidRuntime
```

After 180 successful passthrough submissions, `simulate_passthrough_failure`
triggers the same failure path as the corresponding OpenXR event.
Record this run as a simulated failure during acceptance testing.

See [ROADMAP.md](../docs/ROADMAP.md) and [STATUS.md](../docs/STATUS.md) for the acceptance criteria and current test status.

## M3 · Legacy direct DICOM importer testing

A legacy build with `-PwithDicom=true` enables direct import for existing
synthetic DICOM regression tests. CMake fetches the
official DCMTK 3.7.0 archive and verifies its SHA-256. The build uses
`ofstd`, `oflog`, `dcmdata`, and its link dependency `oficonv`, with a built-in
dictionary. Character set conversion is disabled. See the full upstream
`COPYRIGHT` notice for the BSD-style and component-specific licenses.
CMake copies the notice into the native build directory. [DCMTK 3.7.0](https://github.com/DCMTK/dcmtk/releases/tag/DCMTK-3.7.0) · [DCMTK COPYRIGHT](https://github.com/DCMTK/dcmtk/blob/DCMTK-3.7.0/COPYRIGHT)

For an offline build, pass an unmodified archive you have already downloaded.

```bash
./android/gradlew --project-dir android --offline --no-daemon \
  -PwithDicom=true -PdcmtkArchive=/absolute/path/dcmtk-3.7.0.tar.gz :app:assembleDebug
```

The expected SHA-256 is
`4158ecde05904b075204db1ce07b0f82922dd62ab79586a5ad50cea22e92be08`.
The standard `0.3.0-nodicom` build supports transferred CT packages,
standalone meshes, and the explicit M1 regression modes.

### Local synthetic series

Generate fixtures according to the [acceptance test procedure](../docs/VALIDATION.md).
After installation approval, copy the test folders to
`/sdcard/Documents/DicomNavXR/` over USB.

```bash
adb shell mkdir -p /sdcard/Documents/DicomNavXR
adb push build/m3-fixtures/regular /sdcard/Documents/DicomNavXR/
adb push build/m3-fixtures/irregular /sdcard/Documents/DicomNavXR/
```

In the headset, press **A** on the right Touch controller to open the local
folder picker. Select a subfolder containing exactly one series. When
launched with `load_staged_hybrid=true`, **A** reloads the staged hybrid
package. The import path accepts local folders from the verified system
provider and rejects cloud sources and other providers before accessing
the files. Files are copied temporarily to the private cache. The import
has technical resource limits of 4096 files and 768 MiB of source data per
folder.

The importer supports classic uncompressed single-frame CT images with
`MONOCHROME2`, 16-bit pixel storage, and linear HU conversion.
A folder must contain a regular orthogonal grid from one series and one
frame of reference. The importer issues a diagnostic and rejects compressed
data, multi-frame CT, and any HU values that cannot be represented exactly
as signed 16-bit integers.

### Display launch options

The immersive viewer uses front-to-back transfer function rendering by
default. For comparison, `--ez volume_mip true` enables maximum intensity
projection. `--ez volume_clip true --ei clip_offset_mm 0` hides the half
of the volume with negative local slice coordinates. `clip_offset_mm`
shifts the plane relative to the volume center. Stop the app before
launching with a different set of options.

During import, the head-relative status panel shows the current phase.
After each successful upload, the table appears in the current
horizontal viewing direction. Its foot end starts 60 cm in front of the
viewer, with the tabletop 50 cm below eye level.

- Move the CT and table together with the **right thumbstick**. Move down
  to pull them back or up to push them forward along the horizontal viewing
  direction. Move left or right to shift them sideways. You can move the
  scene through the viewer's position.
- Hold **X** on the left controller and move the **right thumbstick** up
  or down to raise or lower the CT and table together.
- Move the **left thumbstick** left or right to rotate the CT and table
  around their shared vertical axis. Move up to enlarge both or down
  to shrink them.
- Hold **both side grips** and rotate the controllers as if you were
  holding one object. The CT rotates freely around its center. The table
  is hidden while the CT is rotated relative to it. Release the grips to
  leave the CT in the chosen orientation.
- Press **B** on the right controller to reposition the scene in front
  of the current head position along the horizontal viewing direction.
  You can also aim either controller ray at **B RESET** and press the
  index-finger trigger. The left menu button also resets the view if
  OpenXR delivers the input to the app. A reset restores 1× zoom and
  resets the CT orientation, hybrid window, skin visibility, and HU mode.
- Select **VOI ONLY** next to **B RESET** to place the selected hybrid
  region upright and facing the viewer at eye level and 1.5× zoom.
  The front face of the VOI box is 30 cm away along the horizontal viewing
  direction. The upright orientation hides the table. The button hides
  the skin, and the VOI frame, grab controls, and other controls remain
  available. Select it again to center the current region in front of
  the current head position.
- Use **SKIN ON / SKIN OFF** to toggle the body surface in hybrid mode.
  The visible surface fades as you approach and stays hidden inside the
  body model. You can still interact with the CT and VOI frame.
- Each press of **Y** on the left controller cycles from the default
  rendering through the 120–500, 180–650, and 250–1200 HU windows, then
  through the shaded **300+ HU** preset and back to the default. It
  gradually introduces opacity above 300 HU and renders denser areas
  brighter. The current preset appears below the buttons. The selection
  applies to either the full CT or the hybrid VOI. The windows select by
  HU, so they can also include structures such as bone.

Every successful import starts at 1:1 scale. Display zoom ranges from
0.5× to 2× and scales around the center of the table. When you release
the controls, the position, orientation, and display zoom are preserved
in OpenXR LOCAL space.

In hybrid mode (`load_staged_hybrid=true`), aim either Touch controller
at the CT window (VOI). The frame turns yellow. Hold the side grip,
move the controller, and then release it to place the window. During
the drag the frame is green. The window stays aligned with and bounded
by the CT grid. If tracking is lost, release the grip and aim again.
You can also hold the right index-finger trigger while aiming away from
the buttons and move the window with the thumbsticks. This gesture takes
precedence even if you are holding **X**.

`--ei table_clearance_mm 5` sets the distance in millimeters between
the estimated posterior contact surface and the tabletop. The default
is 5 mm. If there are too few connected tissue samples, the viewer
displays the series without the table.

The standard APK and trial APK both default to the full per-eye OpenXR
swapchain resolution recommended by the runtime. For a separate comparison,
`--ei render_scale_percent 25` sets both dimensions to 25 percent of the
recommendation. Valid values are integers from 20 to 100. Pixel dimensions
are rounded down to a minimum of 1 pixel each. The projection still uses
the pose and field of view from `xrLocateViews`. The startup log records
`OpenXR render_scale_percent` and the actual per-eye pixel dimensions.
[OpenXR image dimensions](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrViewConfigurationView.html) · [OpenXR projection](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerProjectionView.html)

`--ei dicom_volume_factor` accepts `1`, `2`, `4`, `8`, or `16` for the
voxel grid of a series imported through the DICOM picker. The legacy importer
uses factor `1` for the full grid. The voxel count on each axis is divided
by the factor and rounded up. The physical LPS extent is preserved.
MIP uses the highest value in each output cell. The transfer function
uses an overlap-weighted mean rounded to whole HU.

The `0.3.0-ct-viewer` debug APK built with `-PwithDicom=true -PwithCtTrial=true` starts the
immersive DICOM viewer at volume factor `16` for a performance test,
including when launched from the Quest library. The coarser grid loses
fine detail. The Vulkan offscreen test with the approved series reported
13.98 ms at the 95th percentile of GPU time per stereo pair at
1680 × 1760 pixels per eye, from a fixed close-up view. At 72 Hz the
frame budget is 13.89 ms. Measure the immersive frame rate on the Quest.
Explicit launch parameters override the defaults for that run.

#### Launch with a staged CT region

The debug APK built with `-PwithDicom=true -PwithCtTrial=true` loads a staged region
from the fixed app-private directory `no_backup/ct-trial-roi` on a cold
start with `--ez load_staged_roi true`. The app expects 300 files named
`slice-<number>.dcm` and verifies the 138 × 138 × 300 source voxel grid
before downsampling and upload. With no additional launch parameters,
this run uses factor 2 and full per-eye resolution. After placing the
volume, the status display reads `ROI 69X69X150`. The numbers show the
actual uploaded grid. The standard folder picker remains available and
labels grids it loads as `DICOM`. [App-private storage without backup](https://developer.android.com/reference/android/content/Context#getNoBackupFilesDir()) · [Android run-as](https://android.googlesource.com/platform/system/core/+/master/run-as/run-as.cpp)

Set `roi_dir` to the directory containing the region produced by the Mac
tool `ct_roi`. The ADB command streams the archive via standard input
directly into the private app directory. The destination must be
available, and the command publishes it only after successful extraction.

```bash
COPYFILE_DISABLE=1 tar -C "$roi_dir" -cf - . | adb shell -T \
  'run-as org.dicomnavxr.research sh -c "set -e; umask 077; mkdir -p no_backup; test ! -e no_backup/ct-trial-roi; mkdir no_backup/ct-trial-roi.incoming; tar -xf - -C no_backup/ct-trial-roi.incoming; mv -T no_backup/ct-trial-roi.incoming no_backup/ct-trial-roi"'
adb shell am start -S -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n org.dicomnavxr.research/.MainActivity --ez load_staged_roi true --ei render_scale_percent 100
```

The startup log reports `M3 unregistered DICOM volume ready`. With
factor 1, the headset displays `ROI 138X138X300`. Evaluate the immersive
app's frame timings only after the volume is in place. The staged
region is a geometrically defined crop of the input series.

To select a local source tree explicitly, pass
`-PdcmtkSourceDir=/absolute/path/dcmtk-3.7.0` to the Gradle build.
This setting bypasses the archive download and checksum verification
for that build only. The source tree must already include the Android
build patch. If you extracted the sources yourself, apply the patch as follows.

```bash
project_dir="$PWD"
(cd /absolute/path/dcmtk-3.7.0 &&
  cmake -P "$project_dir/native/core/dcmtk_no_emulator.cmake")
```

### Launch the synthetic hybrid table trial

Build the debug trial with `-PwithDicom=true -PwithCtTrial=true`. Use a
Quest 3 with passthrough and hand tracking enabled. Save the test room
and at least one tabletop in Quest **Space Setup** before entering the
viewer. [Meta Space Setup](https://www.meta.com/en-gb/help/quest/853707093070890/)

After installation approval, stage the generated hybrid fixture over USB.
The import command requires an empty destination and preserves an existing
`no_backup/ct-hybrid` package.

```bash
python3 tools/make_dicom_fixture.py build/ct-hybrid --hybrid
COPYFILE_DISABLE=1 tar -C build/ct-hybrid -cf - . | adb shell -T \
  'run-as org.dicomnavxr.research sh -c "set -e; umask 077; mkdir -p no_backup; test ! -e no_backup/ct-hybrid; mkdir no_backup/ct-hybrid.incoming; tar -xf - -C no_backup/ct-hybrid.incoming; mv -T no_backup/ct-hybrid.incoming no_backup/ct-hybrid"'
adb shell am start -S -W -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n org.dicomnavxr.research/.MainActivity --ez load_staged_hybrid true --ei render_scale_percent 100
```

When the headset displays **HYBRID**, open the left wrist menu and choose
**PLACE ON TABLE**. The verified synthetic fixture supports tabletop
tracking after confirmation for this trial. [Placement controls and manual fallback](../docs/HAND_CONTROLS.md#place-on-table) · [Quest acceptance tests](../docs/VALIDATION.md#place-on-table-quest-acceptance)

## M4 · Camera probe on Quest 3

`-PwithCameraProbe=true` builds the `org.dicomnavxr.research.cameraprobe`
debug package with version `0.3.0-camera-probe-apriltag`. You can install
it alongside the standard app. The marker detector uses AprilTag v3.4.5
(`94be783`), licensed under BSD-2-Clause, with the `tag36h11` family.
The APK includes the unmodified license at `assets/licenses/AprilTag-BSD-2-Clause.txt`.
[AprilTag release](https://github.com/AprilRobotics/apriltag/releases/tag/v3.4.5) · [Upstream license](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/LICENSE.md)

CMake checks the same SHA-256 for downloaded and locally supplied
archives, `3749f48220db78c29c375a373861f4e1f4138e5dbae3c298584e96cfcc556515`.
This offline build uses the unmodified [AprilTag source archive](https://codeload.github.com/AprilRobotics/apriltag/tar.gz/refs/tags/v3.4.5).

```bash
./android/gradlew --project-dir android --offline --no-daemon \
  -PwithCameraProbe=true -PapriltagArchive=/absolute/path/apriltag-v3.4.5.tar.gz :app:assembleDebug
apk=android/app/build/outputs/apk/debug/app-debug.apk
"$ANDROID_HOME/build-tools/36.0.0/apksigner" verify --verbose "$apk"
python3 android/verify_apk.py --camera-probe "$apk"
```

Both debug builds write to the same output path. To keep both APKs,
save a copy of the first before building the second.

After approval to install on the device, install the verified probe
with ADB and open the 2D diagnostics directly.

```bash
adb install -r "$apk"
adb shell am start -W \
  -n org.dicomnavxr.research.cameraprobe/org.dicomnavxr.research.CameraProbeActivity
adb logcat -v threadtime -s DicomNavXR-Camera:I
```

Enable system passthrough and point the headset at an empty test area
or a phantom. In the diagnostics window, first select **Request headset
camera access** and confirm the Android permission prompt. Then select
**Start camera probe** to run a single burst. The log reports the device
build, detected camera sources, YUV format, frame timestamps, and any
available calibration metadata. `marker_frame` reports the number of 2D
detections in the analyzed frame. `marker` gives the ID and the four
corners as pixel coordinate pairs. `end` counts analyzed, skipped, and
failed frames. See the [acceptance test procedure](../docs/VALIDATION.md)
for individual device tests.

### Prepare a passive marker

1. Print the [A4 template for `tag36h11`, ID 0](../docs/fixtures/apriltag-tag36h11-id0-a4.pdf)
   in black and white at **100% / actual size**.
2. Measure the outer black square horizontally and vertically. Each side
   should be 80 mm. Leave the white border on the sheet and mount the
   printout flat.
3. Place the marker in an empty test area or on a phantom. Light it evenly
   and keep the entire marker in view. Run one burst with the marker and
   another in the empty test area. Look for `family=tag36h11 id=0` in
   the run with the marker.
