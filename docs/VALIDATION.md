# Verification and validation

On the host, verify memory-size calculations, followed by coordinates, HU,
geometry, and error cases. On Android, verify the build, lifecycle, XR
session loss, permissions, and low-storage behavior. Compare the renderer's
synthetic reference volumes, MPR, and scaling against an independent
reference. Record CPU and GPU timings, missed frames, memory, and
temperature over longer sessions. Use independent ground truth to measure
visible overlay error and target registration error (TRE) on phantoms.
Test different viewing angles, distances, occlusions, and motion. Report
error distributions and failures. Avoid inventing clinical thresholds.
Hardware tests remain open until they are performed. Document test data
and versions.

## M1 · Acceptance protocol

For each run, record the date, source revision, toolchain, outcome, and
sanitized log excerpts where applicable. For Quest tests, also record the
Horizon OS version, OpenXR runtime, and detected extensions. Obtain
separate approval before installation.

| Check | Expected result |
| --- | --- |
| Host | CMake configures and builds the C++20 core. CTest reports all existing tests separately from the Android build. |
| Android artifact | Gradle produces a debug APK with ARM64 libraries and both SPIR-V assets. The APK manifest includes the immersive launcher entry point, native library mapping, and loader runtime queries. The APK requests no internet permission. |
| Quest cold start | The immersive scene opens from the launcher with a visible research notice and correct stereo parallax. Head movements change the perspective consistently. |
| Lifecycle | The scene returns when the app returns to the foreground. Terminating and cold-starting the app produces the same view. An initialization failure displays a clear error message. |
| Passthrough | When supported and available, the real surroundings appear behind the test scene. Forced opaque mode displays the same stereo geometry against an opaque background. |
| Passthrough failure | After passthrough starts, a terminal or simulated failure switches to the opaque scene. The log shows the cause. Report simulations and actual runtime events separately. |

Record Android artifact and Quest run results as separate entries in
[STATUS.md](STATUS.md).

## M2 · Volume, MPR, and GPU baseline

The Quest preview in this table refers to the historical M2 build.
M3 describes the verification procedure for the current immersive viewer.

| Check | Expected result |
| --- | --- |
| Host phantom | Reproducible signed HU values, separate millimeter and XR units, correct voxel order, and an independent reference for all three central slices. |
| Android artifact | An ARM64 library and four SPIR-V assets. The APK verifier also confirms the immersive manifest and absence of internet permission. |
| Quest preview | A cold start displays the perspective MIP and the labeled axial, coronal, and sagittal MPR planes. Compare the slices against the host reference for axis orientation, asymmetric structures, and aspect ratios. A pixel-exact MIP comparison requires the reference to use the same eye pose and projection. |
| Quest baseline | At 512 × 512 × 1000 voxels, use the log to record allocated GPU bytes, CPU and GPU timings, reported frame period, estimated frame gaps, and thermal status. Record the measurement window, run duration, and conditions. The target is 90 Hz. |
| M1 regression | Run the M1 test scene and its passthrough fallback again with the updated APK. |

Report device runs and reference image comparisons separately from host
tests and the Android cross-build. Record GPU and thermal measurements
after an actual Quest run.

### Independent host reference

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
build/phantom_tests --references build/m2-reference
```

The six PGM files show the center slice (`*-mpr.pgm`) and an orthographic
maximum intensity projection (`*-mip.pgm`) for each plane of the preview
phantom. The independent reference uses an integer coordinate grid. The
positive horizontal and vertical axes run right and up. The linear
grayscale window spans −200 to +400 HU.

| Plane | Right / up | Pixel spacing, right × up |
| --- | --- | --- |
| Axial | +X / +Y | 3 × 2.5 mm |
| Coronal | +X / +Z | 3 × 2 mm |
| Sagittal | +Y / +Z | 2.5 × 2 mm |

Account for pixel spacing when comparing physical aspect ratios. Both the
preview and the 500 MiB dataset cover 384 × 320 × 500 mm.

## M3 · DICOM import, transfer function, and clipping

The reference series comes from synthetic geometry. The generator requires
Python 3 and uses its standard library.

```bash
python3 tools/make_dicom_fixture.py build/m3-fixtures/regular
python3 tools/make_dicom_fixture.py build/m3-fixtures/irregular --irregular
python3 tools/make_dicom_fixture.py build/m3-fixtures/missing --missing-position
```

The regular series has 64 classic single-frame CT images of 96 × 80
pixels. Unsigned 16-bit words store 12 bits, and
`HU = 2 × StoredValue − 1024`. The information objects use Explicit VR
Little Endian. File names and instance numbers reverse the spatial order.
The expected first pixel center is (30, −80, 12.5) mm in DICOM LPS. The
voxel grid's X axis points toward +P, Y toward −L, and Z toward +S. The grid
is 96 × 80 × 64 with 4 × 3 × 5 mm voxel spacing. The second series has
one slice offset by 1 mm. A slice in the third series has no Image Position.
The importer must reject both series.
[DICOM file format](https://dicom.nema.org/medical/dicom/current/output/chtml/part10/chapter_7.html) · [DICOM CT module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.8.2.html)

| Voxel index (X, Y, Z) | Expected HU |
| --- | ---: |
| (0, 0, 0) | −1000 |
| (48, 40, 32) | 1200 |
| (24, 48, 18) | 180 |
| (70, 23, 40) | −140 |
| (45, 35, 24) | 50 |

After installation has been approved, cold-start the app on the Quest
and check the empty viewer and the **NO DICOM LOADED** and **PRESS A TO
LOAD DICOM** prompts. Press **A** on the right Touch controller, cancel
the dialog, and confirm the viewer is still empty on return. Select the
irregular series before the first successful import and check that the
rejection message is clear. Then load the regular series from a local
subfolder while offline. Check the loading indicator and turn your head to
a different horizontal direction before loading completes. After upload,
check that the foot end is in front of you, the top of the table is below
eye level, and the scale and visible orientation are correct. Turn your
head and confirm that the scene remains at its placed location. The
research status shows `DICOM CT LOADED` and `PRESS A TO LOAD DICOM`.
Translate horizontally in all four directions with the right thumbstick.
Turn your head and translate sideways again. Rotate left and right with
the left stick, then tilt it up to zoom in and down to zoom out. Check
that the table center stays fixed, the CT and table rotate and scale
together, and the table still occludes the volume correctly in both eyes.
Release both sticks and turn your head or move sideways. The CT and table
retain their pose and zoom. The direction arrow points to the volume when
needed. Press **A** to open the folder picker and check that translation,
rotation, and zoom pause. At the next successful import, verify the
initial 1:1 scale.

Select the irregular series again and verify that the viewer rejects it
while keeping the regular series visible. Check that the prompts remain
legible with `--ei render_scale_percent 25`. If the system dialog offers a
source outside the permitted local providers, test that source as well.
Verify the transfer function and clipping with the same volume. Compare
timings against the existing M2 benchmark.

For the immersive table trial, launch the trial APK from the Quest
library and view the same approved series with the transfer function.
Record `OpenXR render_scale_percent=100`, the recommended pixel dimensions
per eye, `M3 dicom_volume_factor=16`, and the confirmed refresh rate from
the startup log. Cold-start separately with `--ei dicom_volume_factor 8`
and check the selected factor, resulting voxel grid, and 100 percent eye
resolution in the log. Start the app separately with
`--ei render_scale_percent 35` and confirm the selected value in the log.

Evaluate the first measurement interval at the trial defaults after
`M3 unregistered DICOM volume ready`. The `M2 frame` entries show CPU and
GPU timings, delivered frames, runtime gaps, and discarded frames. View
the series from the foot end, from the side, and from slightly above.
Record occlusion and loss of detail at factor 16 for each perspective.
For the MIP comparison, restart with the same parameters and
`--ez volume_mip true`.

To compare with historical M2 measurements, generate the M2 reference
phantom's CT geometry and HU values as a classic DICOM series.

```bash
python3 tools/make_dicom_fixture.py build/m3-fixtures/baseline-500mib --baseline-500mib
```

The 1000 slices with 512 × 512 pixels each contain 500 MiB of pixel data
in addition to DICOM metadata. X × Y × Z voxel spacing is
0.75 × 0.625 × 0.5 mm. The first pixel center and DICOM LPS orientation
match the regular M3 series. The app sorts slices by spatial position.

The host geometry and HU tests run without DCMTK. Use the pinned decoder
for the additional decoding check.

```bash
cmake -S . -B build/m3-host -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DDICOMNAV_ENABLE_DICOM=ON \
  -DDICOMNAV_DCMTK_ARCHIVE=/absolute/path/dcmtk-3.7.0.tar.gz
cmake --build build/m3-host
ctest --test-dir build/m3-host --output-on-failure
```

## CT performance · Unattended Vulkan run on Quest

`tools/ct_offscreen` is a separate NDK benchmark that uses the app's DICOM
importer, volume upload, renderer, and shaders. The default profile places
two fixed views 1.45 m from the volume center and renders the CT and
three orthogonal MPR slices. `viewer-close` uses the immersive viewer's
transfer function and geometry, including the table. The camera looks at
the volume center from the middle of its right side. Its horizontal
distance to the nearest edge of the table or CT is 25 cm. In both profiles,
the interpupillary distance is 64 mm and the half field of view is
0.65 rad. Each mode runs twelve warm-up frame pairs, followed by 60
measurement pairs by default. Import and upload timings are measured
separately. `stereo_gpu_sum` sums Vulkan timings for both render passes.
Immersive OpenXR measurement includes the compositor, runtime fields of
view, and head movement.

Configure with NDK 27.0.12077973 and SDK CMake 3.22.1. Set
`openxr_headers` to `prefab/modules/headers/include` in the unpacked
OpenXR Loader 1.1.54 AAR. For a local offline build, set `dcmtk_src` to
the prepared DCMTK 3.7.0 source tree.

```bash
ndk="$ANDROID_HOME/ndk/27.0.12077973"
cmake_bin="$ANDROID_HOME/cmake/3.22.1/bin"
"$cmake_bin/cmake" -S tools/ct_offscreen -B build/ct-offscreen -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$cmake_bin/ninja" \
  -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-32 \
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
  -DDICOMNAV_OPENXR_HEADERS="$openxr_headers" \
  -DFETCHCONTENT_SOURCE_DIR_DCMTK="$dcmtk_src"
"$cmake_bin/cmake" --build build/ct-offscreen --target ct_offscreen
adb shell mkdir -p /data/local/tmp/dicomnav-ct
adb push build/ct-offscreen/ct_offscreen build/ct-offscreen/shaders \
  build/m3-fixtures/baseline-500mib /data/local/tmp/dicomnav-ct/
adb shell 'cd /data/local/tmp/dicomnav-ct && chmod 755 ct_offscreen && ./ct_offscreen baseline-500mib shaders 1680 1760 60'
```

The separate command `./ct_offscreen --verify-viewer-table shaders`
generates an asymmetric synthetic volume in memory. It verifies for
each eye that the transfer function shows tissue above the table, bright
voxels inside the table remain invisible, and the table occludes the
tissue when viewed from below. On the host, `viewer_table_tests` checks
orientation, contact position, and fallback with sparsely populated voxel
data. The test also checks horizontal and vertical translation, movement
through the viewer position, rotation around the table center, dead zones,
long frame intervals, zoom limits, scaling together around the fixed table
center, and retention of pose and zoom after release.

Width and height specify the RGBA8 sRGB image size in pixels per eye. After
the number of measurement pairs, specify an optional reduction factor of
`1`, `2`, `4`, `8`, or `16`. Factor `1` is the default and uses the
full voxel grid. An example close-up comparison at 1680 × 1760 pixels
per eye is `./ct_offscreen baseline-500mib shaders 1680 1760 60 8 viewer-close`.
With a reduction factor, the benchmark logs grid dimensions, voxel spacing,
HU payload bytes, and reduction time. The MIP modes take the maximum of
overlapping source voxels for each output cell. The transfer modes use
overlap-weighted averages rounded to whole HU. Both grids have the physical
LPS extent of the original series.

Use the same parameters for a local comparison with an explicitly approved,
de-identified series. Record only aggregate timings and technical volume
dimensions in the project log. Files and image outputs stay local.

### CT crop on the native voxel grid

#### Select an ROI on a Mac

`ct_roi_ui` uses the DICOM importer and exporter from `ct_roi`. The app
loads the series in the background and reports progress for headers and
pixel data. It requires no additional libraries or services.

```bash
cmake --build build/m3-host --target ct_roi_ui
ctest --test-dir build/m3-host -R '^dicom_fixture_regular$'
open -n build/m3-host/ct_roi_ui.app --args "$PWD/build/m3-host/dicom-test-fixtures/regular"
```

If no path is specified, choose the series with **Open DICOM Folder…**.
The preview shows axial, coronal, and sagittal slices of the original
grid. Select the slice with the slider, index field, or plus and minus
buttons. Use the zoom controls to magnify the preview and the scroll
bars to pan it. Window width and level adjust the grayscale display.

Drag a rectangle to set the bounds along the two visible axes. Set the
bounds along the depth axis by drawing in another view or by choosing
the relevant slices with **First = Slice** and **Last = Slice**. The three
rows under **ROI bounds** show inclusive, zero-based start and end indices.
When the displayed slice is outside the ROI, a dashed outline shows its
projection.

**Export ROI…** writes the selected voxels as a classic DICOM series in a
new local folder. The dialog opens in `Downloads`. The export retains the
original HU values and voxel grid.

#### Select an ROI on the command line

Build `ct_roi` on a Mac with `DICOMNAV_ENABLE_DICOM=ON`. The input folder
must contain the files from exactly one supported classic CT series at
its top level. The exporter accepts any file extension. The output folder
must be new and have an existing parent directory.

```bash
cmake --build build/m3-host --target ct_roi
ctest --test-dir build/m3-host -R '^dicom_fixture_regular$'
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular --describe
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular /private/tmp/dicomnav-ct-roi \
  --center-mm 96 96 120
build/m3-host/ct_roi build/m3-host/dicom-test-fixtures/regular /private/tmp/dicomnav-ct-roi-box \
  --voxels 20 21 22 40 35 26
```

`--voxels` takes the zero-based start indices X, Y, Z, followed by the
number of voxels to keep along each axis. X counts DICOM columns, Y counts
rows, and Z counts slices sorted by LPS position. `--center-mm` selects
a crop around the center of the image grid. Dimensions in millimeters
refer to the three grid axes. The tool rounds each length up to whole
voxels. When the remaining margin has an odd voxel count, the margin
before the crop has one fewer voxel. The crop must fit within the series
and include at least two slices. Use predefined voxel indices to select
an anatomical region.

The exporter writes an uncompressed DICOM file for each slice with the
same integer HU values. Voxel centers retain their positions in the
validated LPS grid, subject to rounding in DICOM decimal fields. The
exporter generates new Study, Series, Frame of Reference, and SOP Instance
UIDs and omits source identifiers, free-text fields, and private attributes.
The same importer reads the derived series to verify it before export.
`ct_roi_tests` compares geometry and every HU value against the source
for two synthetic crops.
[DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html) · [DICOM Decimal String](https://dicom.nema.org/medical/dicom/current/output/chtml/part05/sect_6.2.html) · [DCMTK 3.7.0 dcmdata](https://support.dcmtk.org/docs/mod_dcmdata.html)

For a close-up comparison, transfer the full series and crop locally to
the Quest. `ct_offscreen` expects `.dcm` files for the full series. Both
runs measure the same transfer function at 1680 × 1760 pixels per eye
with 60 measurement pairs. The close-up view is calculated from each
dataset's volume and table geometry.

```bash
adb shell 'cd /data/local/tmp/dicomnav-ct && ./ct_offscreen full-series shaders 1680 1760 60 16 viewer-close'
adb shell 'cd /data/local/tmp/dicomnav-ct && ./ct_offscreen crop-series shaders 1680 1760 60 1 viewer-close'
```

For immersive measurement of the predefined ROI, use the debug launch
from the private app directory. At launch the viewer checks the
138 × 138 × 300 source grid and defaults to factor 2 at full eye
resolution. Record frame timings once the Quest places the ROI.
[Launch with a staged CT region](../android/README.md#launch-with-a-staged-ct-region)

## Synthetic hybrid viewer

The generator writes each package with a classic DICOM series under
`dicom/` and a matching LPS envelope in `envelope.obj`.

```bash
python3 tools/make_dicom_fixture.py build/ct-hybrid --hybrid
python3 tools/make_dicom_fixture.py build/ct-hybrid-2x --hybrid --hybrid-resolution 2
python3 tools/make_dicom_fixture.py build/ct-hybrid-4x --hybrid --hybrid-resolution 4
```

| Factor per axis | Grid (X × Y × Z) | Voxel spacing (mm) | Pixel data (MiB) |
| ---: | --- | --- | ---: |
| 1 | 112 × 88 × 128 | 3 × 3 × 4 | 2.41 |
| 2 | 224 × 176 × 256 | 1.5 × 1.5 × 2 | 19.25 |
| 4 | 448 × 352 × 512 | 0.75 × 0.75 × 1 | 154 |

All grids cover the same 336 × 264 × 512 mm in DICOM LPS. The generator
samples the analytical geometry at each grid's voxel centers. As the
spacing decreases, the first voxel center moves closer to the fixed
outer edge. The envelope's LPS coordinates are identical across variants.
Each variant has its own series UID, which matches in the OBJ and DICOM
files.
[DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html)

The host checks `hybrid_package_tests` and `hybrid_package_2x_tests`
verify DICOM import with the envelope, the 120 mm window size, and a
HU value in a side branch. For the 4× import, run the same test directly
with the package path and factor `4`. On the Quest, verify that the status
display reports the expected grid. Compare load and GPU timings at the
same viewpoint and render resolution.

`viewer_voi_tests` verifies grab behavior using synthetic controller
poses. Cases cover missed targets, grabbing without a jump, movement
along all three axes, a rotated and zoomed CT space, grid boundaries,
release, both hands, and interrupted tracking or inactive actions.

Start the synthetic hybrid package for the Quest visual check.

1. Aim at the VOI frame with each controller in turn. The frame turns
   yellow when aimed at. Aim just to the side and press grip. The window
   should stay in place.
2. Aim at the window and hold the side grip button. The frame turns
   green and the window follows the controller along all three axes.
   Use the envelope and table as fixed references. Release the grip and
   keep moving your hand or head. The window remains where you placed it.
3. Rotate and zoom in with the thumbsticks. Grab again, pull the window
   to a CT edge, and check that it stops at the boundary.
4. While dragging, open the system menu or interrupt controller
   tracking. Return with grip still held and confirm the window remains
   in its last position. Release, aim, and press again to move it.
   Also check the existing controls using the right trigger and thumbsticks.

### Rays, free rotation, and HU presets

`viewer_voi_tests` also uses synthetic poses to check button hits,
trigger transitions and click holds, two-controller rotation with the
table turned sideways, the fixed pivot, and behavior on tracking loss
and release. The tests cover distance to the surface, points inside the
envelope, how scaling affects fading, and ray hits from inside the VOI.
Synthetic cases check a triangulated cap and an interior point within
the body envelope outside a separately cropped CT grid.

1. Start the synthetic hybrid package in the headset. Use each
   controller separately to aim at **B RESET**, **SKIN ON**, and the VOI
   frame. The ray endpoint and highlight should follow the target.
2. Hold both grips and rotate the controllers around multiple axes.
   The envelope and VOI should rotate together around the CT center, and
   the table should disappear. Release one grip first. The CT retains its
   orientation, and the remaining grip leaves the VOI in place.
3. Release both grips and use the sticks to translate, rotate, and zoom
   the scene. Hold left **X** and use the right stick to check vertical
   movement in both directions. Take a few steps, change your viewing
   direction, and click **B RESET**. The initial placement should appear
   in front of your current head pose. Check the visible table, 1× zoom,
   initial VOI, default display, and enabled skin. After clicking, keep
   holding the trigger and move the ray away from the button. The VOI
   should stay in place. Move the scene again and press right **B**
   without aiming a ray. Check the same initial state. Check the left
   menu button too if the runtime delivers it to the app.
4. With the CT visible, alternate between **SKIN ON / SKIN OFF** and
   left **Y**. The skin button affects only the envelope. Five Y clicks
   should select 120–500 HU, 180–650 HU, 250–1200 HU, **SOFT 300+ HU**,
   and the default display. A long hold counts as one click.
   Synthetic soft tissue at 44 HU stays transparent in the HU windows.
   The bright vessel branches visible from the initial position appear
   in the third window. For the first two windows, move the VOI to the
   synthetic structures with 186 or 280 HU, for example. Check the HU
   windows with a synthetic CT-only volume as well.
5. With skin enabled, move slowly inside or use the stick to move the
   CT across your head position. The skin should fade together in both
   eyes and be invisible from inside. It should reappear as you move
   outside. The hybrid VOI CT should remain visible from inside when
   you look at the VOI. Repeat the transition at 2× zoom and after
   free rotation.

## Hybrid viewer with a local research series

Use an already approved, anonymized local CT series for manual comparison
and GPU tests. Automated regression tests use synthetic data.

```bash
cmake --build build/m3-host --target ct_hybrid
build/m3-host/ct_hybrid "$local_series_dir" "$new_local_package_dir" 4
```

`ct_hybrid` reads one series folder with the DICOM importer. The coarse
envelope follows the outer boundary of the largest connected region
above −200 HU on the sampled grid. It uses the volume's DICOM LPS
coordinates. The tool reduces the volume on the Mac using the maximum
per cell, with factor 4 in this example. For a comparison with a finer
grid, repeat the export with factor 2 to a new output directory. Local
hybrid packages may contain up to 1024 DICOM files totaling 160 MiB.
The export creates new Study, Series, Frame of Reference, and Instance
UIDs. On reimport, it checks the exported grid's HU values and the
envelope's series association.

Keep the package local and transfer it to the Quest's private app folder
`no_backup/ct-hybrid`. The CT trial starts the package with
`load_staged_hybrid=true` at 100% render resolution. Once the headset
displays `HYBRID`, check window movement, the envelope, and smoothness.
For performance measurements, record GPU timings and predicted frame
gaps after placement.

For the hybrid test on the original grid, export a bounded central crop
at native voxel resolution.

```bash
build/m3-host/ct_hybrid "$local_series_dir" "$new_native_roi_dir" 1 --center-mm 160 160 200
```

This box is centered in the source grid for the performance comparison.
The export retains native voxels with their spacing, orientation, and
HU values. The envelope represents the full source grid. The package
describes the crop by its first voxel index in the source grid. The
viewer checks the envelope and crop against this grid and uses the full
envelope to place the virtual table. In `HYBRID ROI` mode, the CT window
can move only within the available native crop.

## Place on Table Quest acceptance

Open a synthetic CT package via the [normal transfer and launch](../android/README.md#paired-ct-and-mesh-view)
for the manual viewer cases. Use the [staged synthetic hybrid fixture](../android/README.md#launch-the-synthetic-hybrid-table-trial)
for the tracked attachment case. Save a Quest tabletop large enough for
the phantom and, if available, a second tabletop smaller than its
footprint. Record the headset build, runtime, APK and each device result.
[Left wrist placement controls](HAND_CONTROLS.md#place-on-table)

| Case | Expected outcome |
| --- | --- |
| Saved room and optional permission | Open a local synthetic volume on a normal launch. Choose **PLACE ON TABLE**, grant spatial data access, and aim down at a saved tabletop. Its outline follows the physical tabletop in both eyes as you change viewpoint. Point off the table and verify that a pinch there cannot select it. |
| Missing or unusable floor | With a locally saved tabletop still locatable, test with a missing or ambiguous room floor. Aim at the tabletop and verify that its outline and footprint appear. Move the aim between targets and check that placement requires a tabletop pinch followed by a separate **CONFIRM** pinch. |
| One-time placement | Start from the default 1× manual view. Check the preview footprint, head end and long-axis alignment. Select the tabletop and separately confirm. Inspect the CT from both sides and move, rotate and zoom it using the regular controls. If tabletop tracking becomes unavailable, the CT remains in the manual viewer. |
| Reverse and overhang | Use **REVERSE** before confirming to swap the phantom's head and foot ends. Try a tabletop smaller than the phantom's footprint and check for the amber overhang indication. Repeat at a different manual zoom. The preview and confirmed display retain the chosen zoom at both sizes. |
| Manual fallback | Return to **MANUAL** during preview and repeat with **B**. Verify that the prior placement returns. Verify that manual placement remains usable with spatial data denied, with no usable tabletop and with passthrough disabled. |
| Tracked synthetic attachment | Launch the staged fixture, select a table and confirm. Check that the phantom follows its tabletop anchor. Interrupt tracking and verify that the phantom is hidden until tracking returns. Select **MANUAL** and verify that the prior pose and manual controls return. |
| Offline cold start | With the tabletop and synthetic CT already saved, turn off Wi-Fi and cold-start over USB. Repeat selection, confirmation and manual placement. Check the viewer APK's merged manifest for the Scene permission and the absence of `android.permission.INTERNET`. |

Keep room geometry and spatial identifiers out of validation records. The
Quest results for these cases remain pending until run in the headset.

## M4 · Camera2 probe device acceptance

The target device is the Meta Quest 3 with incremental build
`53145330026600520`. Record the device actually used, its incremental
build, displayed Horizon OS version, APK version, system passthrough,
and permission outcome. Begin with an explicit launch of the
[diagnostic activity](../android/README.md#m4--camera-probe-on-quest-3).
Use an empty test area or a phantom throughout the probe.

| Case | Expected observation |
| --- | --- |
| Open diagnostics without pressing Start | No runtime camera access or `start` line. |
| Deny permission | `permission_denied` and no burst. |
| Grant permission and start explicitly | At least one camera reports Meta source `0` and position `0` or `1`. The probe selects an advertised `YUV_420_888` stream. |
| Complete burst | Eight images at the selected size and eight capture results, with eight exactly matching sensor timestamps. The log ends with `end reason=complete`. |
| Unavailable or busy camera, or timeout | The log gives a clear end reason and counts for received images, capture results, and matches. You can manually restart the probe afterward. |
| Leave diagnostics during a burst | `end reason=paused`. A new burst requires a new button press. |
| Standard debug APK | The APK verifier confirms the camera permission, probe activity, and marker detector are absent. On Quest, the existing immersive launch and local synthetic DICOM import work. |

For a successful probe, record the reported intrinsics, distortion,
sensor areas, YUV output size, quaternion, translation, pose reference,
and time base. Record `null` values and an unknown time base as distinct
findings. For `REALTIME`, `receive_after_exposure_ns` reports Android
receive times. Measuring photon latency requires an independent reference.

### Passive AprilTag in image pixels

The [printing instructions](../android/README.md#prepare-a-passive-marker)
link to the `tag36h11` ID 0 template. The outer black square contains
8 × 8 modules and measures 80 mm per side at 100% print scale. The
template was generated with `apriltag_to_image` from AprilTag v3.4.5.
[AprilTag license](../android/app/src/cameraProbe/assets/licenses/AprilTag-BSD-2-Clause.txt)

| Case | Expected observation |
| --- | --- |
| Flat, fully visible marker | `marker_frames` > 0 and at least one `family=tag36h11 id=0` with four finite pixel coordinate pairs inside the image. The corners follow the contrasting edge of the outer black square. |
| Empty test area | `marker_frames` > 0 and `marker_detected_frames=0`. |
| Marker fully visible again | A manually restarted burst detects ID 0 again. |
| Pause during a burst | `end reason=paused`. No later marker lines from that burst. |

For positive and negative runs, record `images`, `matched_timestamps`,
`marker_frames`, `marker_detected_frames`, `marker_skipped_busy`,
`marker_unsupported`, and `marker_errors`. The `marker_frame` and
`marker` entries share the image index and sensor timestamp of the
corresponding `image` entry. The previously measured time base on this
device build is `UNKNOWN_sensor_only`. Corner coordinates are in the
supplied image pixels. They have no mapping to the XR clock, camera pose,
or display reference space.

## Quest visual check for VOI ONLY and SOFT 300+ HU

1. Load a hybrid package in normal mode, move the VOI away from the
   center, and select a HU preset. Use the controller to aim at
   **VOI ONLY** to the right of **B RESET** and press the trigger.
2. Check that the selected crop is upright, front-facing, at eye level,
   and at 1.5× scale. The frontmost boundary of the VOI box is 30 cm
   ahead of the head position along the horizontal viewing direction.
   The body envelope and table are hidden. The VOI frame remains
   visible, and the crop stays in place as you step sideways.
3. Move the window with the grip, then with the right trigger and
   thumbsticks. Check the skin toggle, zoom, and rotation. Activate
   **VOI ONLY** again and verify that the moved crop returns to 1.5×
   in front of the current head position. Press right **B** and verify
   the initial placement.
4. Cycle through all HU presets with left **Y**. The synthetic offscreen
   test `ct_offscreen --verify-shaded-vessels <shader-dir>` checks the
   smooth opacity ramp above 300 HU, the color change, and compositing
   of structures along the viewing direction in both eyes. Evaluate
   vessel paths, noise, and the appearance of shading locally with the
   approved research series.
5. With the same VOI size and native eye resolution, record GPU frame
   times and missed frames separately for **SOFT 300+ HU** and
   **250–1200 HU**. Move the headset outside the VOI and through its
   boundary into the VOI.

## Smooth envelope, HUD, and Quest idle

- With the synthetic envelope test, check a lung cavity open to the
  front of the scan and a separate table. The envelope should close
  across the cavity. Refreshing the envelope must preserve the DICOM
  files byte for byte.
- On the Quest, press the right stick. The HUD and its hit regions
  disappear. Grab the VOI through the previous HUD location. Press the
  right stick again and choose **RESET** on the visible HUD.
- While the Quest is running, take it off for the configured auto-sleep
  interval. On reported absence, the viewer should stop submitting a
  projection layer. Put the headset back on and check that the scene
  and placement return.
