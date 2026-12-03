# Requirements

- R1 requires a standalone ARM64 APK on Quest 3 that runs without a PC.
- R2 requires stereo and mixed reality when the necessary extensions are supported.
- R3 requires local import of synthetic CT series, phantom scans, and real CT series anonymized in advance and approved for research. Verify geometry and preserve HU values for every series.
- R4 requires MPR, transfer functions, clipping and 1:1 scale.
- R5 benchmarks 512 × 512 × 1000 voxels at 16 bits, or 500 MiB of raw voxel data. The target is 90 Hz, with 120 Hz optional. Measure memory budget and thermal stability. Neither rate is guaranteed.
- R6 restricts experimental tracking, registered overlays and intervention trials to phantoms. Registered overlays default to off and require a valid experimental state.
- R7 restricts use to research and keeps data local.
- R8 requires clear diagnostics and explicit reporting of data loss or changes in quality.
