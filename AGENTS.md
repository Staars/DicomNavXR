# DicomNavXR rules for Codex

The local research viewer on macOS and Meta Quest 3 may process synthetic CT series, phantom scans, and real CT series that have been anonymized beforehand and approved for research. Real CT series and derived image data must stay on the Mac and Quest. CT files from real scans, derived image data, and patient information must stay out of Codex, Git, logs, and the cloud. Restrict experimental tracking, registered overlays, and procedural experiments to phantoms. Clinical use and patient decisions are prohibited.

Use C++20, Android arm64-v8a, Vulkan, and OpenXR, without a game engine. Use an ARM64 macOS host. The app must run without network permission. Document dependency versions and licenses. Check official SDK documentation before making changes and use only documented SDK APIs. Make small, reviewable commits and avoid destructive commands. Report host tests and the Android build separately. Report hardware tests as passed only after running them successfully.

Keep DICOM LPS coordinates in millimeters explicitly separate from XR coordinates in meters. Use distinct types for transforms and timestamps. Flag inconsistent image geometry without silently correcting it. Preserve HU values. Keep rendering separate from experimental tracking. Suppress registered overlays when tracking is invalid or unknown. Avoid clinical accuracy claims. Marker tracking alone must never trigger automatic approval. Establish safety limits only after documented validation.

Delegate implementation changes to subagents using Sol with the `high` reasoning setting. The lead agent can coordinate, verify, and report the work.
