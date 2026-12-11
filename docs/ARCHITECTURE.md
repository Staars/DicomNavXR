# Architecture

The app uses Android NativeActivity with a small Java bridge where needed, a C++20 core, and Vulkan through the OpenXR graphics binding. OpenXR manages the XR frame loop and swapchains. The app queries feature support, including multiview. Rendering uses 16-bit volume data with verified HU mapping, a transfer function, ray casting and MPR. Min/max bricks and early termination are later optimizations. DCMTK imports DICOM. Validate geometry using Image Position Patient, Image Orientation Patient and Pixel Spacing. Reject irregular slices and unsupported formats unless explicitly resampling. Tracking is a separate experimental module. Verify camera access, intrinsics, timestamps and extrinsics first. The Depth API provides no established medical surface measurement. The app uses Android's Storage Access Framework for file selection and only imports from verified local sources. It has no network permission. Measure CPU and GPU time separately.

The viewer processes synthetic CT series, phantom scans, and real CT series anonymized in advance and approved for research. Real CT series and images generated from them stay on the Mac and Quest during preparation, import, display and export. Keep these data and patient information out of Codex, Git, logs and cloud services. Experimental tracking, registered overlays and intervention trials are restricted to phantoms. The viewer is for research only.

The [roadmap](ROADMAP.md) covers the planned architecture and acceptance decisions for runtime discovery, passthrough and reference-space changes.

## M1 · Android and rendering

The debug app targets Quest 3 and Android ARM64. Its Android SDK settings,
`minSdk 32` and `targetSdk 34`, follow Meta's guidance for Quest devices.
The build uses Android platform 37.0 with `compileSdk 37`. A small
NativeActivity subclass reports native errors on the Android UI thread.
The Khronos loader ships as a Prefab AAR with manifest entries for runtime
discovery. [Meta manifest requirements](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) · [Meta OpenXR support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/)

The OpenXR frame loop manages one Vulkan color swapchain and depth
attachments per eye. Frame submission in M1 waits for a GPU fence, which
simplifies verification of frame submission and provides a baseline for
later GPU measurements. The scene displays a visible research notice.
Passthrough is a compositor layer below the projection layer and uses
the projection layer's source alpha. Forced VR mode and simulated
passthrough failure can be tested independently. [OpenXR specification](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html)

## M2 · Volume rendering and synthetic reference

The synthetic M2 reference serves as a host fixture and can be generated
as a DICOM series for viewer and offscreen benchmarks. The source voxel
geometry and extents are in millimeters. The renderer uses XR meters for
the 3D volume. The offscreen benchmark also draws three orthogonal slices
in XR meters.

The GPU uses the same 3D texture for both displays. The ray-casting
path searches for maximum intensity along a ray per eye and pixel
(Maximum Intensity Projection, MIP). Each orthogonal MPR plane reads a
middle voxel index from the 3D texture. HU windowing affects display.
The stored HU remain unchanged and can support a later transfer function.
[Vulkan image formats](https://docs.vulkan.org/spec/latest/chapters/formats.html)

Upload uses a reusable staging buffer of up to 16 MiB. The native thread
handles Android lifecycle events between batches. It waits for resume
while paused and aborts upload on destroy. CPU and GPU timings are
measured separately. Logs record Android Thermal and optional OpenXR
extension measurements with their scope. [Vulkan timestamp queries](https://docs.vulkan.org/spec/latest/chapters/queries.html) · [Android Thermal API](https://developer.android.com/ndk/reference/group/thermal)

For MIP, upload also computes the exact signed HU maximum for each block
of up to 8 × 8 × 8 voxels. The additional texture occupies 1,024,000 bytes
of raw texel data in the 500 MiB profile. The fragment shader traverses
blocks from the eye outward. It skips a block if its maximum cannot
exceed the visible value already found. In the remaining blocks, it
checks the intersected voxel boundaries. For equal maxima, the segment
nearest the eye wins. The MPR planes continue to read the HU texture
directly.

## M3 · Local import and visualization

The import path separates file selection, CT decoding, geometry validation
and GPU upload. The viewer starts with a status panel. Press **A** on the
right Touch controller to open the folder picker. The head-relative panel
reports the current import stage and shows progress during copying,
decoding and GPU upload. Each loaded series appears at 1:1 scale over a
virtual table. Upload temporarily hides any previously loaded series so
the viewer can update the progress display promptly. If replacement fails,
the previous series reappears. The Android Storage Access Framework
provides a folder URI. The app checks the local system provider before
reading and uses a private cache that it cleans up. The native layer
receives temporary local paths only. [Android Storage Access Framework](https://developer.android.com/guide/topics/providers/document-provider)

The importer validates a classic CT series as a regular, oriented voxel
grid in DICOM LPS millimeters. It sorts by the projection of Image Position
Patient onto the slice normal. The right-handed mapping `(L, -P, -S)`
to table coordinates preserves grid axes and physical spacing. CT LPS
coordinates remain distinct until explicitly converted to meters. Direct
DICOM import on Quest accepts exactly representable Int16 HU and validates
geometry and data format before upload. [DICOM Image Plane Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_C.7.6.2.html)

### Local CT package from the Mac

The Mac uses `ct_package` for preview and export. Both commands use the
same strict DCMTK importer. The preview supplies a local Float32 HU grid
and corresponding LPS geometry to the research interface. Export restricts
the grid to the optional half-open source ROI. Factor 1 preserves all HU
in the selected grid. Factors 2, 4, 8, 16, 32 and 64 use an overlap-weighted mean
in equal physical bins and preserve the outer voxel boundaries. Each bin
weights a source voxel by the fraction of its volume inside the bin.
`--filter max` after the factor selects the maximum intersecting value.
MLX_DCM uses the exporter default when sending a reduced CT. The optional
body shell is generated from the full source grid. When the grid is cropped,
the Quest keeps the shell centered in the same LPS space as the prepared
grid. [DCMTK 3.7.0](https://support.dcmtk.org/docs/mod_dcmdata.html)

Export writes package version 1 for HU values exactly representable as
Int16. For fractional or larger HU values, version 2 stores Int16 codes
and a shared positive HU transform expressed as an exact ratio of integers.
The exporter rounds each mean to the nearest HU value the source encoding
can represent. Ties round away from zero in stored code space. The step
size is 1 HU in version 1 and slope divided by denominator in version 2.
The maximum code also gives the maximum HU. Series with different transforms
can be exported as version 1 if all values fit the Int16 HU grid. Otherwise,
the exporter reports the missing shared transform. [DICOM CT Image Module](https://dicom.nema.org/medical/dicom/current/output/chtml/part03/sect_c.8.2.html)

The binary `.lvrct` format stores one resolution level per file and uses
little-endian encoding for all numbers. Its structure contains geometry
and technical fields only. The same rules for local data apply as for the
underlying approved CT series.

| Section | Fields |
|---|---|
| 184-byte header | 8-byte magic (`LVRCT` followed by `0d 0a 1a`), Uint32 version 1 or 2, Uint32 factor, Uint32 filter (0 for factor 1, 1 for maximum, 2 for overlap-weighted mean), source dimensions and both ROI corners as three Uint32 triples, five Float64 triples for source spacing, first center, and column, row and slice directions, then two Uint32 values for the number of shell vertices and triangles |
| HU transform in version 2 | Three Int64 values for slope, offset and denominator. `HU = (slope × code + offset) / denominator`. |
| Grid | Int16 HU in version 1, Int16 codes in version 2. X is the fastest index, followed by Y and Z. Source geometry, ROI and factor determine dimensions, spacing and origin. |
| Optional shell | Float64 LPS-mm triples for shell vertices, followed by Uint32 triples of zero-based vertex indices. A package without a shell has zero in both counts. |
| Checksum | Uint32 CRC-32 (IEEE) over the header and payload |

The exporter writes a private staging file, reads it back for validation,
and atomically publishes it under the selected new name. The package reader
operates independently. Native and maximum packages remain readable by
older Quest builds. Mean packages require a Quest build that supports
filter 2. Only the separate DICOM import path uses DCMTK.
The reader checks layout, expected length, geometry, mesh indices and
CRC-32. Packages are limited to 768 MiB. The HU grid and shell use
the existing Vulkan upload together.

The debug handoff uses ADB and a separate incoming file for each generation.
The app stores generations in its private `no_backup/ct-packages` directory.
It considers complete incoming files and marks a new generation active
after verified loading and successful GPU upload. The previous generation
remains available for recovery. Stored generations are accessible offline.
[Android Debug Bridge](https://developer.android.com/tools/adb)

### Placement and controls

After each successful upload, the first valid, actively tracked head
pose sets the common pose of the volume and table in OpenXR LOCAL space.
The foot end is initially 0.60 m along the horizontal viewing direction.
The top of the table sits 0.50 m below eye level. The right thumbstick
moves the shared pose relative to the horizontal head direction. Holding
left **X** makes the right stick's Y axis raise or lower the scene in
LOCAL space. The left stick's X axis turns the scene about its vertical
axis through the table center. Its Y axis scales the volume and table
uniformly around that point from 0.5× to 2×. The viewer stores zoom
separately from the rigid LOCAL pose and applies it to both eyes. Ray
sampling, clipping and table occlusion use the physical volume geometry.
Input uses a dead zone and the predicted frame interval. Placement can
pass through the head position. On release, pose and zoom remain anchored
in LOCAL space as the head moves. The direction arrow uses the same scaled
geometry as the display. Input pauses during import, on focus loss or
without an actively tracked head pose. After LOCAL space changes, the
viewer carries the pose forward using the runtime transform. If the
transform is unavailable, the viewer captures the pose again.
[OpenXR reference spaces](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrReferenceSpaceType.html) · [LOCAL space changes](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataReferenceSpaceChangePending.html) · [Touch controller bindings](https://registry.khronos.org/OpenXR/specs/1.1-khr/html/xrspec.html#_oculus_touch_controller_profile) · [Frame interval](https://registry.khronos.org/OpenXR/specs/1.0/man/html/XrFrameState.html)

The CT viewer binds `trigger/value`, `squeeze/value`, `aim/pose` and
`grip/pose` separately for both Touch controllers. If the runtime rejects
a batch of binding paths, the viewer proposes the paths one at a time
alongside those already accepted. It logs profiles, rejected paths and
changes in aim and trigger activity. In the Simple Controller profile,
right **Select** opens import and left **Select** chooses a button with
the aim ray. Poses are located in LOCAL at the predicted display time.
The visible ray follows the negative local Z axis of the aim pose. A
trigger click selects a button in the head-relative panel. Buttons take
priority in ray selection. In hybrid mode the ray otherwise hits the
visible, voxel-aligned VOI. For a one-hand grab, the viewer stores the
window center relative to the grip pose. While dragging, it maps the
center back into the CT grid using the current grip pose and the inverse
scaled volume transform. The viewer moves only the window center and
bounds it to the available grid. Window size and grid orientation remain
fixed. Both eyes use the same state to determine outline color and input
priority during a grab. Focus loss, loss of grip tracking or a LOCAL space
change ends the drag at its last position. Release before starting a new
grab. [OpenXR poses](https://registry.khronos.org/OpenXR/specs/1.1-khr/html/xrspec.html#_standard_pose_identifiers) · [OpenXR suggested bindings](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrSuggestInteractionProfileBindings.html) · [Meta Touch Plus](https://developers.meta.com/vr/documentation/native/pc/native-touch-plus-controllers/) · [Pose validity](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSpaceLocationFlagBits.html)

When both grip buttons are held, free CT rotation takes priority over VOI
grabbing. The line between the grip poses and one axis of the right grip
pose form the rotation frame. Rotation is about the CT center and is stored
as an offset in table space. The offset also applies to the hybrid shell,
VOI and ray hits. For a rotated CT, the viewer skips the table geometry and
the volume ray's intersection with the table. The left stick still rotates
the entire placement around the vertical axis. Right **B**, **B RESET**
and the left menu button reported by OpenXR invoke the same placement
function as import, using the current head pose. Zoom, CT rotation and
the VOI return to their initial configuration. When looking straight up
or down, the horizontal head-right axis determines orientation.

[Hand controls](HAND_CONTROLS.md) use the same hit test for HUD and wrist
buttons. The menu pose follows the tracked left hand and faces the button
grid toward the head. One-handed dragging measures palm displacement
from the start of the grab and transforms it into the VOI grid. Two-handed
grabbing uses the palms' orientation, distance and midpoint for rotation,
zoom and translation. Changing input source ends the current grab.
Hand controls operate the research viewer. Phantom registration has its
own tracking path.

Left **Y** cycles intensity windows for volume rays and restores the
startup MIP or transfer mode after the last window. These modes read the
same unchanged HU textures. **SKIN ON / SKIN OFF** controls drawing of the
hybrid mesh. Reset and import restore the shell and startup mode. An index
of closed shell triangles determines the distance of the head center
from the surface and whether it is inside, in volume coordinates. Both
eyes receive the same visibility factor for each frame. The shell reaches
its normal opacity at a viewing distance of 24 cm, fades steadily toward
the surface and is fully hidden inside. For a cropped hybrid view the
body shell remains the reference, even if it extends beyond the CT crop.
Inside the volume or VOI box, the volume ray starts at the near plane and
continues to the exit face. The VOI remains aligned to the voxel grid.

Before optional volume reduction, import estimates the contact surface
and centering from the largest 6-connected component above −200 HU on a
grid with up to 1,048,576 samples. The component center in L and S centers
the table. The most posterior sample boundary sets the reference height for
the top of the table. With fewer than four connected samples, the viewer
uses the CT box center and hides the table. This HU selection is a display
heuristic and can include connected foreign material.

The viewer defaults to front-to-back transfer rendering. MIP is available
as a launch option. The clipping plane is specified in millimeters relative
to the volume center and follows the local slice normal. See the [Android
guide](../android/README.md) for launch options and test steps.

### Place on Table

The viewer can place a local CT on a tabletop from Quest's saved Scene
Model. Passthrough and hand tracking provide the view and selection input.
The viewer requests `com.oculus.permission.USE_SCENE` when the user opens
table placement. OpenXR Scene queries system-managed anchors from local
storage. When one tracked floor boundary contains the head position, the
viewer looks for tables in that room. If the room or floor is missing,
unusable or ambiguous, the viewer queries locally saved bounded 2D scene
anchors. Candidates must be tracked and have the `TABLE` semantic label.
[Meta Scene API](https://developers.meta.com/vr/documentation/native/android/mobile-scene-api-ref/) · [Meta spatial data permission](https://developers.meta.com/vr/documentation/native/native-spatial-data-perm/) · [Khronos Scene extension](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XR_FB_scene.html)

The viewer locates the tabletop in OpenXR LOCAL space at the predicted
display time. The preview centers the footprint over the tabletop and
aligns its head-to-foot direction with the long axis. The overhang
indication compares the scaled footprint with the tabletop bounds. The user
aims at and selects the table, can reverse the orientation, and explicitly
confirms. For ordinary local CT, confirmation applies a single rigid pose
in XR meters and ends Scene tracking. The regular manual controls resume
at the new pose, preserving the previous zoom and the original grid in
DICOM LPS millimeters.

The staged trial enables a tabletop-tracked model only for a verified
synthetic hybrid fixture. Its preview shows the phantom, and the confirmed
model follows the tracked tabletop pose. The view hides the model when
that pose is unavailable. [Placement controls](HAND_CONTROLS.md#place-on-table)

### Upright VOI placement and shaded HU preset

**VOI ONLY** puts the viewer at 1.5× zoom with the VOI upright and the
anterior side facing the viewer. Placement uses the horizontal viewing
direction at activation. The frontmost boundary of the VOI box lies
0.30 m from the head in that direction, with the box center at eye level.
The normal rotation rule hides the table. The button sets **SKIN OFF**.
The VOI frame, crop movement, shell toggle and other controls remain
available. Each click repositions the currently selected grid window.

**SOFT 300+ HU** uses a front-to-back transfer function. Extinction
increases smoothly from 300 to 480 HU and color shifts from red to
light orange between 300 and 750 HU. When the ray reaches 20% accumulated
opacity, the shader computes lighting from local density changes relative
to grid spacing. Weak gradients stay near the base brightness. The HU
criterion can include bone and calcification.

## M4 · Separate camera diagnostics

The optional debug build includes a 2D activity with its own entry point.
The user requests the `horizonos.permission.HEADSET_CAMERA` runtime
permission and launches the probe separately. The probe uses Android
Camera2 from the existing SDK. It identifies passthrough RGB with Meta's
`camera_source=0` and requires the documented left/right identifier.
It prefers the left camera with advertised YUV output and uses 1280 × 960
when the selected camera advertises that size. [Meta Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/) · [Android Camera2](https://developer.android.com/reference/android/hardware/camera2/CameraManager)

An `ImageReader` receives up to eight `YUV_420_888` frames. The probe reads
the format, dimensions and timestamp and closes each buffer in the callback.
It closes the camera, capture session and reader on completion, error,
timeout or `onPause`. Camera callbacks and lifecycle handling share a looper.
[Android ImageReader](https://developer.android.com/reference/android/media/ImageReader)

The probe uses row stride to copy only the Y plane into a reusable, tightly
packed memory buffer. It processes complete image crops with dimensions of
at least 32 pixels and at most 1280 × 960. A background thread analyzes one
image at a time. When it is busy, the probe counts additional frames as
skipped analyses and uses them only for timestamp matching. The probe
discards pending results on cancellation. Image buffers stay in memory.
AprilTag v3.4.5 reports `tag36h11` IDs and four corners per marker in the
supplied image orientation, with x increasing right and y increasing down.
The probe reports up to 16 detections per image. The marker path performs
no pose calculation. [Android YUV_420_888](https://developer.android.com/reference/android/graphics/ImageFormat#YUV_420_888) · [AprilTag detection API](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/apriltag.h)

On API 33 and above, the probe requests the sensor time base for output.
On API 34 and above, it explicitly requests exposure start time. On API 32
it uses the default behavior of a YUV reader without a video encoder.
`Image.getTimestamp()` and `CaptureResult.SENSOR_TIMESTAMP` are matched
using nanosecond values from the same session. Only with a reported
`REALTIME` time base does the probe compute elapsed time to receipt on the
Android looper. The value includes processing before delivery and callback
scheduling. The XR clock, image-to-display latency and XR camera pose
require separate measurements. [Android OutputConfiguration](https://developer.android.com/reference/android/hardware/camera2/params/OutputConfiguration) · [Android CaptureResult](https://developer.android.com/reference/android/hardware/camera2/CaptureResult)

Intrinsics use sensor coordinates in pixels. The probe logs them with
sensor regions and crop metadata. Extrinsics use a quaternion and meters
in the reference frame named by Android's `LENS_POSE_REFERENCE` key.
Optional fields can be absent on the Quest build or with restricted
permission. Tracking and registration run independently of the probe.
[Android CameraCharacteristics](https://developer.android.com/reference/android/hardware/camera2/CameraCharacteristics)
