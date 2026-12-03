# Implementation roadmap

The [verified starting point](STATUS.md) is documented. Milestone 1 is approved for implementation. Report interim results and complete its acceptance checks before starting volume rendering.

## M1 · Native Quest app with a stereo test scene

| Work package | Implementation and acceptance |
| --- | --- |
| 1. Toolchain and APK | Find the SDK path and pin a compatible toolchain. The build pins AGP 8.9.2, Gradle 8.11.1, NDK 27.0.12077973 and Android SDK values 32/34/34 for minSdk, targetSdk and compileSdk. Build with JDK 17. Verify the NDK, SDK and selected CMake version locally and in the documented build. Create a checksummed Gradle wrapper and a CMake NDK project for `arm64-v8a`. Build the debug APK reproducibly and verify the ABI and OpenXR loader in the APK. In the merged manifest, verify the launcher entry with `com.oculus.intent.category.VR`, the NativeActivity mapping to the included library, the selected loader's runtime and broker queries, and the absence of `android.permission.INTERNET`. |
| 2. OpenXR and Vulkan | Investigate Android lifecycle handling with NativeActivity and add a small Android bridge if needed. Initialize the Android loader before creating the instance and verify Android instance configuration against the pinned loader. Query extensions and Vulkan requirements and establish the graphics binding through `XR_KHR_vulkan_enable2`. Create reference space, stereo view configuration and swapchains using runtime data. Show a clear diagnostic when required features are missing or startup fails and log technical details. |
| 3. Stereo test geometry | Draw asymmetric 3D geometry for each eye using its pose and projection data. Use `xrWaitFrame`, `xrBeginFrame` and `xrEndFrame` with synchronized swapchain access. Handle `shouldRender`, invalid views, session transitions and teardown. Start with per-eye rendering and evaluate multiview later against measured costs. |
| 4. Optional passthrough | Query `XR_FB_passthrough` and system support. Use `XR_ENVIRONMENT_BLEND_MODE_OPAQUE` on Quest after querying the runtime. Control passthrough background transparency with the projection layer's source alpha. Switch to the opaque stereo scene and log the cause if support is absent, initialization fails or a runtime error reports passthrough unavailable. Provide a test switch for the opaque path. |
| 5. Verification | Record host CTest and the Android build separately. Document build and ADB commands with the actual package and activity names. After separate approval to install on Quest 3, test immersive cold start from the launcher to the first visible stereo frame, visible research status, stereo parallax and head motion, background and foreground transitions, exit and restart, passthrough, and the VR fallback forced by a test switch. Test passthrough failure after successful startup through a reproducible runtime event or targeted simulation and record which method was used. Record Horizon OS version, runtime, extensions and sanitized logs. M1 device acceptance requires running the Quest tests. |

### M1 sources and decisions

- Use the official compatibility table to select Gradle, AGP and the NDK. Before the first build, record all pins, including the OpenXR loader and shader compiler, with sources and licenses. [Android Gradle Plugin 8.9](https://developer.android.com/build/releases/agp-8-9-0-release-notes)
- Use Khronos `hello_xr` as a reference for the Android loader, graphics binding and frame lifecycle. Use Meta's `XrPassthrough` for layer and runtime behavior. Check the manifest and runtime discovery against Meta's requirements and the Khronos loader documentation. Verify the installed Horizon OS version and extensions on the headset. [Khronos OpenXR SDK Source](https://github.com/KhronosGroup/OpenXR-SDK-Source) · [Meta OpenXR support](https://developers.meta.com/vr/documentation/native/android/mobile-openxr/) · [Meta OpenXR samples](https://developers.meta.com/vr/documentation/native/native-openxr-sdk-sample/) · [Meta manifest requirements](https://developers.meta.com/vr/documentation/native/android/mobile-native-manifest/) · [Khronos loader documentation](https://github.com/KhronosGroup/OpenXR-SDK-Source/blob/main/specification/loader/runtime.adoc) · [OpenXR specification](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html)

### Planned toolchain test · Android 17 (API 37.0)

The goal is a reproducible Quest build with the installed SDK platform 37.0. Removing platform 34 could then free about 126 MiB on this Mac. The trial starts with `compileSdk 37`, `minSdk 32` and `targetSdk 34`. The latter two control device compatibility and runtime behavior and work without a separate platform 34 installation when building with API 37. Test any later move to `targetSdk 37` separately. [Set up the Android 17 SDK](https://developer.android.com/about/versions/17/setup-sdk)

1. Use AGP 9.1.1, a checksummed Gradle 9.3.1 wrapper, Build Tools 36.0.0 and JDK 17 for the trial. Build Tools 35.0.0 and 36.0.0 are installed locally. Keep NDK 27.0.12077973 and CMake 3.22.1 pinned. Set `glslc.dir` in the local build settings to locate the Vulkan shader compiler. [API and AGP compatibility](https://developer.android.com/build/releases/about-agp) · [AGP 9.1.1](https://developer.android.com/build/releases/agp-9-1-0-release-notes) · [Shader configuration in AGP 9](https://developer.android.com/build/releases/agp-9-0-0-release-notes)
2. In a separate SDK directory, provide the installed `platforms;android-37.0` package as the only platform. Build the viewer with `:app:assembleDebug -PwithCtTrial=true` from a fresh build directory with no build cache. Verify that Gradle uses `platforms/android-37.0/android.jar` for `compileSdk 37` and that the test SDK still has no `platforms/android-34` after the build.
3. Check the APK signature, `arm64-v8a` libraries with the OpenXR loader, compiled shaders, and manifest minSdk 32, targetSdk 34, VR launcher and absence of internet permission. On Quest 3, test immersive cold start through the first stereo frame and display a synthetic phantom. Record the Horizon OS version and outcome. Report host CTest, the Android build and Quest tests separately.
4. After acceptance, update the build guide and toolchain pins. Check whether other local projects still require platform 34. If none do, remove `platforms;android-34` with the SDK manager and record the space freed.

## M2 · Synthetic CT and GPU baseline

Implement a deterministic 16-bit phantom as a 3D texture, GPU ray casting and orthogonal MPR. Check voxel selection, scale and projections against independent reference images. Determine supported formats, texture dimensions and GPU memory on Quest. Measure CPU and GPU timings, dropped frames and thermal behavior for 512 × 512 × 1000 voxels. Raw voxel data occupies 500 MiB. The measurement target of 90 Hz corresponds to about 11.1 ms per frame.

## M3 · DICOM, transfer function and clipping

Evaluate and pin DCMTK for Android and document its license. Limit file selection through the Storage Access Framework to local sources. Reject cloud providers and sources that cannot be verified as local before opening them. Verify a successful offline import and rejection of a cloud provider. Use synthetic DICOM series to test Rescale Slope and Intercept, ordering, orientation, slice spacing and missing or inconsistent geometry. Give DICOM LPS millimeters and XR meters distinct types. Reject irregular geometry with a diagnostic until an explicit resampling path is validated. Verify HU fidelity, 1:1 scale, transfer function and clipping against reference data. Measure optimizations such as early termination, min/max bricks and multiview against the same baseline. [Android Storage Access Framework](https://developer.android.com/guide/topics/providers/document-provider)

## Before M4 · Rendering performance for imported CT volumes

Generate a reproducible synthetic 512 × 512 × 1000 DICOM volume with
geometry comparable to M2. Measure import, GPU upload and rendering costs
separately. Compare MIP, transfer rendering and clipping using identical
view geometry. An offscreen Vulkan run on Quest can measure GPU cost
with the headset unworn. Stereo, passthrough, compositor behavior and
dropped frames require a later OpenXR run. Verify rendering performance
with the large imported dataset before testing markers on the headset.

### Next viewer test · CT on a table

1. Display the selected local CT series with direct volume rendering. Start
   at volume factor 2, 25% render resolution and 72 Hz. Prior immersive
   confirmation covers MIP. Evaluate the transfer function separately on
   the device. While loading, show only the imported volume and status.
2. Place the table and volume together in OpenXR LOCAL space at the first
   valid head pose. Use the horizontal viewing direction for orientation.
   The table stays fixed in space from then on. In the table view, DICOM L
   points right, A points up and S points forward away from the viewer.
   This yields the right-handed mapping `(L, -P, -S)`. Keep slice
   directions and conversion from millimeters to meters explicit. Moving
   and looking around changes the perspective.
3. Add the table as one opaque cuboid. Set its top using an explicit
   offset from the posterior body region. Use the body region to find the
   contact surface, since the CT box includes air. Draw the table first and
   limit volume rays at the first table intersection. The rasterized
   volume exit face alone can hide visible anatomy during the depth test.
   Check placement and occlusion with an asymmetric synthetic reference.
4. Inspect the same CT series in the headset from the foot end, from the
   side and slightly from above. Check anatomical placement, mutual
   occlusion of the body and table, and which vessel paths and branches
   can be identified. Start measuring after the GPU upload is confirmed.
   Record frame-time spikes and gaps during visual inspection. If details
   are missing, compare the transfer curve and resolution on the same
   crop first. Then evaluate the mesh path for the same viewing task.

### Hybrid viewer · Mac preparation and movable CT window

1. The Mac generates a validated, simplified skin mesh and a package of
   unchanged HU blocks, optional lower resolutions and occupancy data
   from the selected local series. The mesh and voxels share the same LPS
   geometry in millimeters and refer to the validated source grid. The
   separately exported DICOM crops currently receive new reference UIDs.
   For the hybrid path a shared package explicitly carries the transform
   and block positions.
2. Quest draws a subtle, semitransparent body outline and renders only the
   bounded, movable volume window from both current eye poses. The mesh,
   table and CT share a coordinate system as the window moves. Quest
   continues to use the OpenXR-recommended resolution per eye. For
   compositing, exclude the front skin surface within the active window
   or test depth order and transparency separately.
3. Use the [local package transfer](#mac-preparation-and-local-quest-package-loading).
   For future block-based loading, prefetch contiguous neighboring blocks.
   The view stays interactive with data already loaded if the connection
   drops. Missing blocks remain visibly empty until the correct data arrive.
4. Compare the same selected vessel segment for a clear path, identifiable
   branches, correct placement relative to the body surface as the window
   moves, smooth stereo and absence of visible block seams. Measure GPU
   time per stereo pair and time until the new window is visible for cache
   hits, cache misses and connection loss.

### Controller-free input

The [hand controls design](HAND_CONTROLS.md) describes gestures for moving
the VOI, orienting the CT, accessing the menu and resetting, along with
testing on the synthetic phantom.

### Mac preparation and local Quest package loading

1. The Mac handles strict DCMTK import, MPR crop selection, resolution
   level and body shell generation. `ct_package` bundles the prepared HU
   and optional shell into a versioned `.lvrct` file. Quest loads the
   package through the shared Vulkan upload path. The direct DICOM path
   remains available. [Package architecture](ARCHITECTURE.md#local-ct-package-from-the-mac)
2. Connect the Quest over USB, authorize ADB on the headset and send the
   first package from MLX_DCM. The first successful USB transfer enrolls
   that headset automatically for later wireless sends on the local
   Mac–Quest network. MLX_DCM sends complete packages through the Mac's ADB
   server to the Quest's system ADB daemon (`adbd`). The viewer APK needs
   no network permission.
   - When the headset supports Wireless debugging and is already paired
     with the Mac, use its TLS transport. ADB discovers the connection
     endpoint through mDNS. MLX_DCM checks that the wireless endpoint
     belongs to the enrolled headset and prefers USB when both links are
     available.
   - To use classic Wi-Fi ADB on a trusted local network, opt in while the
     enrolled Quest is connected over USB. MLX_DCM reads the headset's
     local Wi-Fi address through USB, tells `adbd` to listen on TCP port
     5555 and connects to that address. Classic ADB uses standard ADB
     authorization over an unencrypted transport. MLX_DCM verifies the
     enrolled headset's identity again after reconnecting. Repeat classic
     setup over USB if its local Wi-Fi address changes.
   - The app stores the active and previous package generations locally.
     Verify automatic enrollment on the first successful USB send and
     package delivery with the cable unplugged. Device acceptance also
     covers offline cold start, recovery, damaged packages and interrupted
     transfers that preserve the active generation.

   [Android Debug Bridge](https://developer.android.com/tools/adb#wireless)
   · [ADB Wi-Fi architecture](https://android.googlesource.com/platform/packages/modules/adb/+/refs/heads/main/docs/dev/adb_wifi.md)
   · [macOS local network privacy](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
3. Check HU, LPS orientation, physical scale, VOI and shell placement
   against synthetic references. Compare rendering performance with a local
   series at the same VOI size, preset and native eye resolution. Record
   time to a visible VOI, GPU time per stereo frame, dropped frames and
   memory use. Switching the default and adding a later release transfer
   follow documented device acceptance.

## M4 · Feasibility of Quest sensors

The existing camera probe is documented. AprilTag installation and device
marker testing are deferred until CT performance has been verified.

Check the camera API separately against the installed Horizon OS version.
Investigate access, intrinsics, extrinsics, time base, latency and occlusion
using passive phantom markers. Use an independent phantom reference for
evaluation. Adding camera tracking to the navigation path depends on
reproducible measurements and documented uncertainty.
[Meta Camera2 features on Horizon OS](https://developers.meta.com/vr/documentation/android-apps/features-overview/)

1. Start camera access separately and explicitly. On the device, verify
   the permission prompt, a passthrough RGB camera identified by Meta
   metadata and a short stream with format and timestamps. Test permission
   denial, interruption and restart. Process images in memory and log
   diagnostic values only. [Meta Passthrough Camera API](https://developers.meta.com/vr/documentation/native/android/pca-native-overview/)
2. Record intrinsics, distortion, sensor regions and the actual image crop.
   Verify the mapping to stream pixel coordinates with a measured passive
   calibration pattern. Log camera extrinsics and their reference frame.
   A camera or gyroscope reference alone cannot determine a transform to
   the OpenXR view space. [Android CameraCharacteristics](https://developer.android.com/reference/android/hardware/camera2/CameraCharacteristics)
3. Test 2D detection with AprilTag 3.4.5 (`tag36h11`, BSD-2-Clause) in the
   separate probe using the [printed marker](fixtures/apriltag-tag36h11-id0-a4.pdf)
   and a scene without a marker. Measure the physical edge of the black
   marker square. Measure the phantom mount independently for later pose
   trials. Estimate camera-relative pose only after verifying calibration,
   and record ambiguities for near-frontal views. Evaluate static repeats,
   movement sequences and scenes without a marker separately. Record
   format, resolution, distance, angle, lighting and reference uncertainty.
   Report failure and false detection rates, reacquisition time, distance
   and angle errors across several independent starts. [AprilTag release](https://github.com/AprilRobotics/apriltag/releases/tag/v3.4.5) · [License](https://github.com/AprilRobotics/apriltag/blob/v3.4.5/LICENSE.md)
4. Measure capture and callback times separately. When the source is
   `REALTIME`, compare the camera time base with `elapsedRealtimeNanos`.
   For OpenXR use a separately verified mapping to `CLOCK_MONOTONIC`,
   record uncertainty and recheck after suspend. For an unknown time base,
   limit analysis to time differences from the same camera. M4 marker
   detection and measurement stay separate from registered rendering.
   [Android CaptureResult](https://developer.android.com/reference/android/hardware/camera2/CaptureResult#SENSOR_TIMESTAMP) · [OpenXR time conversion](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrConvertTimespecTimeToTimeKHR.html)

## M5 · Experimental phantom registration

Connect tracking and rendering through a typed, timestamped registration
state. Suppress registered overlays when the state is unknown or invalid.
Record reference measurements and failure cases including occlusion,
reacquisition, drift and stale poses. Bind registration to the dataset
and the XR reference-space generation. When the active space changes,
hide the overlay for predicted display times at or after `changeTime`.
Acceptance testing includes recentering with a current marker timestamp.
Verify that the overlay returns only after valid registration in the new
space and renewed explicit authorization. Needle visualization is
restricted to phantom experiments and requires explicit authorization
independent of marker state. [OpenXR reference-space changes](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrEventDataReferenceSpaceChangePending.html)

## M6 · Dynamic phantom

Characterize motion, latency and uncertainty against an independent
reference. Document error distributions and failures. Any clinical
development would require a separate decision.
