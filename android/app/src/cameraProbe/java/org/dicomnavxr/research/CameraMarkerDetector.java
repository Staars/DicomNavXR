package org.dicomnavxr.research;

import java.nio.ByteBuffer;

/** Probe-only native detector. The input is a private, tightly packed luma buffer. */
final class CameraMarkerDetector {
    static {
        System.loadLibrary("dicomnav_camera_markers");
    }

    private CameraMarkerDetector() {}

    // Total detection count, then up to 16 groups of (ID, x0, y0, ..., x3, y3).
    static native double[] detect(ByteBuffer luma, int width, int height);
}
