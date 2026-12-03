# Bare-hand controls

The Quest 3 research viewer supports bare-hand controls alongside controllers. Enable hand tracking in system settings and set the controllers aside. Phantom registration and authorization of registered overlays use a separate tracking path. Seated and standing headset tests are pending.

## Controls

Bring the thumb and index finger together to point and grab. Either hand can aim the ray. A visible hit point marks the target before the pinch. Visible HUD buttons take precedence over the VOI behind them. Closing the fingers locks the target for that gesture. Holding a pinch triggers the action once.

Open the left hand, turn the palm up and hold it for about a third of a second. A menu appears above the wrist and follows the hand while facing the head. Aim at an entry with the right hand, then close the thumb and index finger. Lower the left palm to close the menu. The menu works with the HUD hidden and accepts right-hand pinches while open.

| Task | Gesture and feedback |
| --- | --- |
| Load CT | Select **LOAD DICOM** in the HUD or wrist menu. The local folder picker uses Quest controls. When the hybrid trial is running, **LOAD HYBRID** reloads the supplied local package. |
| Move the VOI | Point at the volume window, pinch and move the hand sideways, up or in depth. The highlighted frame follows the displacement from the start of the grab. Open the fingers to release. The existing VOI calculation bounds its center to the grid and preserves the window's size and orientation. |
| Rotate CT | Aim both hands at the CT and pinch, including while holding a VOI grab. The second pinch captures the current zoom, placement and orientation. The line between the hands and an axis of the right palm determine the rotation around the CT center. The shell and VOI move together. Opening either hand ends the two-hand grab. |
| Reposition the scene | Move both hands together during a two-hand grab. Their midpoint determines the displacement along all three axes. For one-handed movement, select **MOVE**, close the wrist menu if needed, pinch the CT and move the hand. Release to end the grab. |
| Change zoom | Move the hands apart or together during a two-hand grab. Zoom follows the distance between hands. Symmetric movement keeps the CT center fixed. **+** and **−** change zoom in 0.1× steps. Both methods support 0.5× to 2.0×. |
| Hide and show the HUD | **HUD OFF** and **HUD ON** toggle visibility from the wrist menu. With the HUD hidden, turn the open right palm up and hold it for 350 ms to show **HUD ON** on the right for four seconds. |
| Restore the initial view | **RESET** places the CT in front of the current head pose with the initial VOI, orientation and 1× zoom. |

**ROTATE X**, **ROTATE Y** and **ROTATE Z** rotate the CT by 15° about the respective grid axis per pinch. **SKIN ON / SKIN OFF** toggles the shell when one is present. **VOI ONLY** places the cropped VOI upright. The controls remain available. The HU menu entry cycles through the same intensity windows as the controller's Y button. [Controller behavior and viewer geometry](ARCHITECTURE.md) · [Meta guidance for indirect hand interaction](https://developers.meta.com/vr/design/indirect_interactions_bp/)

### Paired bone mesh

Select **MESH** in the HUD or wrist menu after a paired transfer. Point at the
mesh and use the same one-handed **MOVE** and two-handed move, rotate and
zoom gestures. The HUD retains **RESET**, **MOVE**, zoom, rotation and HUD
visibility controls. Select **VOLUME** to return at the same placement,
orientation and scale. HU and VOI controls are available in Volume.

### Direct HU selection

With the wrist menu closed and the aim ray visible, briefly pinch the specified finger against the thumb to select an HU window. Repeating the same pinch disables the active window and restores the original display mode. The viewer ignores ambiguous pinches.

| Finger to thumb | Intensity window |
| --- | --- |
| Left or right middle finger | 120–500 HU |
| Left or right ring finger | 180–650 HU |
| Right little finger | 250–1200 HU |
| Left little finger | 300+ HU, shaded |

## OpenXR integration and interruptions

1. The viewer enables `XR_EXT_hand_tracking` and `XR_FB_hand_tracking_aim` when both are available and checks `supportsHandTracking`. It requests OpenXR 1.1.54 for this path. Meta ties the corrected aim and joint flags to version 1.1.49 or newer. If the XR runtime rejects the API version, the viewer starts with OpenXR 1.0 and controller input. The Android manifest declares hand tracking optional. [Khronos system property](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSystemHandTrackingPropertiesEXT.html) · [Meta OpenXR SDK and runtime notes](https://developers.meta.com/vr/downloads/package/oculus-openxr-mobile-sdk/) · [Meta manifest declarations](https://developers.meta.com/vr/essentials/app-compatibility/)
2. The viewer locates both hands with `xrLocateHandJointsEXT` in the same LOCAL space at the predicted display time. If `XR_EXT_hand_tracking_data_source` is available, the viewer requests camera tracking for bare hands. Active bare hands then take precedence over controller actions. Without that extension, active controllers take precedence. `XrHandTrackingAimStateFB` supplies the aim pose and discrete pinch signals for four fingers. The palm pose and wrist position must be both tracked and valid. Grab movement uses XR meters. One-handed movement uses the existing inverse transform into the VOI grid. [Khronos joint state](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandJointLocationsEXT.html) · [Khronos aim state](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandTrackingAimStateFB.html) · [Meta data sources](https://developers.meta.com/vr/documentation/native/android/native-capsense/)
3. A grab ends if the required pose or focus is lost, the LOCAL reference space changes, or the two-hand rotation frame is geometrically indeterminate. The view holds its last valid position and the grab highlight disappears. After reacquisition a hand must be open with a valid aim ray before another pinch can take effect. A hand performing a system gesture pauses app actions. Switching input sources ends active gestures. Opening or closing the wrist menu while holding a pinch does not register another click. [Khronos pinch and system gesture flags](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrHandTrackingAimFlagBitsFB.html)

## Planned testing

| Stage | Case and expected outcome |
| --- | --- |
| Host with synthetic poses | Hold a pinch and move from the HUD to the VOI to verify that it generates one click. Verify that a one-hand grab keeps the VOI within the grid. Test the transition to a two-hand pose for jumps, then check rotation, midpoint displacement and both zoom limits. A held pinch remains inactive on tracking reacquisition. Further cases cover the wrist menu's activation delay, hit tests and clicks as well as unambiguous and ambiguous finger pinches. |
| Android build | Build native arm64 with the pinned OpenXR loader and check the merged manifest for the intended hand-tracking declarations and offline operation without network permission. Record this result separately from host and device tests. |
| Quest 3 worn with an asymmetric synthetic phantom | Use the VOI to locate a known branch on each side, then rotate, move and zoom the phantom with both hands. While seated, target the same branch with one hand. Hide the HUD, grab through its former position and reopen it at the wrist. With the controllers set aside, test reset and all four direct HU windows. Check initial placement, grid bounds and menu hits in both eyes. |
| Interruptions with the phantom | Occlude a hand during a grab, cross the hands, open the system menu and return. Verify that the scene stays in place when tracking resumes with a held pinch. Record misclicks, unexpected HUD openings, aborted grabs, time until input resumes and frame times compared with the controller run. |

Record the build, runtime, input source and task in the test notes. A local synthetic phantom is sufficient for these tests.
