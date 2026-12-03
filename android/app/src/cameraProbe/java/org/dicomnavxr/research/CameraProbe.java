package org.dicomnavxr.research;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CameraMetadata;
import android.hardware.camera2.CaptureFailure;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.CaptureResult;
import android.hardware.camera2.TotalCaptureResult;
import android.hardware.camera2.params.OutputConfiguration;
import android.hardware.camera2.params.SessionConfiguration;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.util.Size;

import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.function.IntConsumer;

/** One camera burst. AprilTag detection runs separately from camera and lifecycle callbacks. */
final class CameraProbe {
    static final String TAG = "DicomNavXR-Camera";
    private static final CameraCharacteristics.Key<Integer> SOURCE =
            new CameraCharacteristics.Key<>("com.meta.extra_metadata.camera_source", int.class);
    private static final CameraCharacteristics.Key<Integer> POSITION =
            new CameraCharacteristics.Key<>("com.meta.extra_metadata.position", int.class);
    private static final int PASSTHROUGH_RGB = 0;
    private static final int LEFT = 0;
    private static final int RIGHT = 1;
    private static final int FRAME_COUNT = 8;
    private static final long TIMEOUT_MS = 10_000;
    private static final int FRAME_FORMAT = ImageFormat.YUV_420_888;
    private static final int MIN_MARKER_DIMENSION = 32;
    private static final int MAX_MARKER_WIDTH = 1280;
    private static final int MAX_MARKER_HEIGHT = 960;
    private static final int VALUES_PER_TAG = 9;
    private static final long MARKER_POLL_MS = 10;

    private record CameraSource(String id, int position, CameraCharacteristics characteristics,
                                Size outputSize) {}
    private record SensorTimestampNs(long value) {}
    private record MarkerJob(int imageIndex, SensorTimestampNs timestamp, Future<double[]> result) {}

    private final CameraManager manager;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Executor callbacks = handler::post;
    private final Set<SensorTimestampNs> imageTimestamps = new HashSet<>();
    private final Set<SensorTimestampNs> resultTimestamps = new HashSet<>();
    private final Runnable timeout = () -> finish(R.string.camera_probe_failed, "timeout");
    private final Runnable finishAfterMarker = this::finishIfComplete;
    private final ExecutorService markerWorker = Executors.newSingleThreadExecutor();
    private IntConsumer onFinished;
    private CameraSource source;
    private CameraDevice device;
    private CameraCaptureSession session;
    private ImageReader reader;
    private Integer timestampSource;
    private int imageCount;
    private int resultCount;
    private long previousImageTimestampNs;
    private boolean increasingImageTimestamps = true;
    private ByteBuffer markerLuma;
    private MarkerJob markerJob;
    private int markerFrames;
    private int markerSkippedBusy;
    private int markerUnsupported;
    private int markerErrors;
    private int markerDetectedFrames;
    private boolean markerUnavailable;

    CameraProbe(Context context, IntConsumer onFinished) {
        manager = context.getSystemService(CameraManager.class);
        this.onFinished = onFinished;
    }

    // CameraProbeActivity checks Meta's documented HEADSET_CAMERA permission before entry.
    @SuppressLint("MissingPermission")
    void start() {
        Log.i(TAG, "start android_sdk=" + Build.VERSION.SDK_INT
                + " build_incremental=" + Build.VERSION.INCREMENTAL);
        if (manager == null) {
            finish(R.string.camera_probe_failed, "camera_service_unavailable");
            return;
        }
        handler.postDelayed(timeout, TIMEOUT_MS);
        try {
            source = findSource();
            if (source == null) {
                finish(R.string.camera_probe_failed, "no_verified_passthrough_yuv_source");
                return;
            }
            timestampSource = source.characteristics.get(CameraCharacteristics.SENSOR_INFO_TIMESTAMP_SOURCE);
            logCharacteristics(source);
            manager.openCamera(source.id, callbacks, deviceCallback);
        } catch (CameraAccessException error) {
            finish(R.string.camera_probe_failed, "camera_access_reason_" + error.getReason());
        } catch (SecurityException error) {
            finish(R.string.camera_probe_failed, "camera_access_denied");
        } catch (IllegalArgumentException error) {
            finish(R.string.camera_probe_failed, "camera_configuration_invalid");
        } catch (IllegalStateException error) {
            finish(R.string.camera_probe_failed, "camera_service_invalid_state");
        }
    }

    void cancel() {
        finish(R.string.camera_probe_canceled, "paused");
    }

    private CameraSource findSource() throws CameraAccessException {
        CameraSource selected = null;
        for (String id : manager.getCameraIdList()) {
            CameraCharacteristics characteristics = manager.getCameraCharacteristics(id);
            Integer sourceType = vendorValue(characteristics, SOURCE);
            Integer position = vendorValue(characteristics, POSITION);
            Log.i(TAG, "camera id=" + id + " source=" + sourceType + " position=" + position);
            if (!Integer.valueOf(PASSTHROUGH_RGB).equals(sourceType)
                    || position == null || (position != LEFT && position != RIGHT)) {
                continue;
            }
            StreamConfigurationMap streams = characteristics.get(
                    CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            Size[] sizes = streams == null ? null : streams.getOutputSizes(FRAME_FORMAT);
            if (sizes == null || sizes.length == 0) {
                Log.w(TAG, "camera id=" + id + " yuv_output_unavailable");
                continue;
            }
            Log.i(TAG, "camera id=" + id + " yuv_sizes=" + Arrays.toString(sizes));
            if (selected == null || position < selected.position) {
                selected = new CameraSource(id, position, characteristics, chooseSize(sizes));
            }
        }
        return selected;
    }

    private static Integer vendorValue(CameraCharacteristics characteristics,
                                       CameraCharacteristics.Key<Integer> key) {
        try {
            return characteristics.get(key);
        } catch (IllegalArgumentException error) {
            // Camera2 can reject a custom key that the camera provider does not recognize.
            return null;
        }
    }

    private static Size chooseSize(Size[] sizes) {
        for (Size size : sizes) {
            if (size.getWidth() == 1280 && size.getHeight() == 960) {
                return size;
            }
        }
        return Collections.min(Arrays.asList(sizes),
                Comparator.comparingLong(size -> (long) size.getWidth() * size.getHeight()));
    }

    private void logCharacteristics(CameraSource selected) {
        CameraCharacteristics c = selected.characteristics;
        String timeBase = timestampSource == null ? "unavailable"
                : switch (timestampSource) {
                    case CameraMetadata.SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME ->
                            "REALTIME_elapsedRealtimeNanos";
                    case CameraMetadata.SENSOR_INFO_TIMESTAMP_SOURCE_UNKNOWN -> "UNKNOWN_sensor_only";
                    default -> "unrecognized_" + timestampSource;
                };
        Log.i(TAG, "selected id=" + selected.id + " position=" + selected.position
                + " format=YUV_420_888 size=" + selected.outputSize
                + " sensor_timestamp_source=" + timeBase);
        Log.i(TAG, "intrinsics_sensor_px_fx_fy_cx_cy_skew="
                + Arrays.toString(c.get(CameraCharacteristics.LENS_INTRINSIC_CALIBRATION))
                + " distortion=" + Arrays.toString(c.get(CameraCharacteristics.LENS_DISTORTION))
                + " pre_correction_active_array="
                + c.get(CameraCharacteristics.SENSOR_INFO_PRE_CORRECTION_ACTIVE_ARRAY_SIZE)
                + " active_array=" + c.get(CameraCharacteristics.SENSOR_INFO_ACTIVE_ARRAY_SIZE)
                + " sensor_orientation_deg=" + c.get(CameraCharacteristics.SENSOR_ORIENTATION));
        Log.i(TAG, "android_lens_pose_reference=" + c.get(CameraCharacteristics.LENS_POSE_REFERENCE)
                + " rotation_xyzw=" + Arrays.toString(c.get(CameraCharacteristics.LENS_POSE_ROTATION))
                + " translation_m=" + Arrays.toString(c.get(CameraCharacteristics.LENS_POSE_TRANSLATION)));
    }

    private final CameraDevice.StateCallback deviceCallback = new CameraDevice.StateCallback() {
        @Override
        public void onOpened(CameraDevice openedDevice) {
            if (onFinished == null) {
                openedDevice.close();
                return;
            }
            device = openedDevice;
            configureSession();
        }

        @Override
        public void onDisconnected(CameraDevice disconnectedDevice) {
            disconnectedDevice.close();
            finish(R.string.camera_probe_failed, "camera_disconnected");
        }

        @Override
        public void onError(CameraDevice failedDevice, int error) {
            failedDevice.close();
            finish(R.string.camera_probe_failed, "camera_device_error_" + error);
        }
    };

    private void configureSession() {
        try {
            Size size = source.outputSize;
            reader = ImageReader.newInstance(size.getWidth(), size.getHeight(), FRAME_FORMAT, 2);
            reader.setOnImageAvailableListener(this::onImageAvailable, handler);
            OutputConfiguration output = new OutputConfiguration(reader.getSurface());
            if (Build.VERSION.SDK_INT >= 33) {
                output.setTimestampBase(OutputConfiguration.TIMESTAMP_BASE_SENSOR);
            }
            if (Build.VERSION.SDK_INT >= 34) {
                output.setReadoutTimestampEnabled(false);
            }
            device.createCaptureSession(new SessionConfiguration(SessionConfiguration.SESSION_REGULAR,
                    List.of(output), callbacks, sessionCallback));
        } catch (CameraAccessException error) {
            finish(R.string.camera_probe_failed, "session_access_reason_" + error.getReason());
        } catch (IllegalStateException | IllegalArgumentException | SecurityException error) {
            finish(R.string.camera_probe_failed, "session_setup_failed");
        }
    }

    private final CameraCaptureSession.StateCallback sessionCallback =
            new CameraCaptureSession.StateCallback() {
                @Override
                public void onConfigured(CameraCaptureSession configured) {
                    if (onFinished == null) {
                        configured.close();
                        return;
                    }
                    session = configured;
                    capture();
                }

                @Override
                public void onConfigureFailed(CameraCaptureSession failed) {
                    failed.close();
                    finish(R.string.camera_probe_failed, "session_configuration_failed");
                }
            };

    private void capture() {
        try {
            CaptureRequest.Builder request = device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
            request.addTarget(reader.getSurface());
            session.captureBurstRequests(Collections.nCopies(FRAME_COUNT, request.build()),
                    callbacks, captureCallback);
        } catch (CameraAccessException error) {
            finish(R.string.camera_probe_failed, "capture_access_reason_" + error.getReason());
        } catch (IllegalStateException | IllegalArgumentException | SecurityException error) {
            finish(R.string.camera_probe_failed, "capture_submit_failed");
        }
    }

    private void onImageAvailable(ImageReader availableReader) {
        if (onFinished == null) {
            return;
        }
        SensorTimestampNs timestamp;
        int width;
        int height;
        int format;
        long receivedElapsedRealtimeNs;
        try (Image image = availableReader.acquireNextImage()) {
            if (image == null) {
                return;
            }
            receivedElapsedRealtimeNs = SystemClock.elapsedRealtimeNanos();
            timestamp = new SensorTimestampNs(image.getTimestamp());
            width = image.getWidth();
            height = image.getHeight();
            format = image.getFormat();
            if (timestamp.value > 0 && format == FRAME_FORMAT
                    && width == source.outputSize.getWidth() && height == source.outputSize.getHeight()) {
                submitMarker(image, imageCount + 1, timestamp);
            }
        } catch (IllegalStateException | UnsupportedOperationException error) {
            finish(R.string.camera_probe_failed, "image_read_failed");
            return;
        }
        if (timestamp.value <= 0 || format != FRAME_FORMAT
                || width != source.outputSize.getWidth() || height != source.outputSize.getHeight()) {
            Log.w(TAG, "unexpected_image size=" + width + "x" + height + " format=" + format
                    + " image_timestamp_ns=" + timestamp.value);
            finish(R.string.camera_probe_failed, "invalid_image_metadata");
            return;
        }
        imageCount++;
        increasingImageTimestamps &= timestamp.value > previousImageTimestampNs;
        previousImageTimestampNs = timestamp.value;
        imageTimestamps.add(timestamp);
        String receiveTiming = Integer.valueOf(CameraMetadata.SENSOR_INFO_TIMESTAMP_SOURCE_REALTIME)
                .equals(timestampSource) ? " receive_after_exposure_ns="
                + (receivedElapsedRealtimeNs - timestamp.value) : "";
        Log.i(TAG, "image index=" + imageCount + " size=" + width + "x" + height
                + " format=YUV_420_888 image_timestamp_ns=" + timestamp.value + receiveTiming);
        finishIfComplete();
    }

    private void submitMarker(Image image, int imageIndex, SensorTimestampNs timestamp) {
        collectMarkerResult();
        if (markerJob != null) {
            markerSkippedBusy++;
            return;
        }
        if (markerUnavailable) {
            return;
        }
        int width = image.getWidth();
        int height = image.getHeight();
        if (width < MIN_MARKER_DIMENSION || width > MAX_MARKER_WIDTH
                || height < MIN_MARKER_DIMENSION || height > MAX_MARKER_HEIGHT
                || !image.getCropRect().equals(new Rect(0, 0, width, height))) {
            markerUnsupported++;
            Log.w(TAG, "marker_skipped image_index=" + imageIndex + " reason=unsupported_image_bounds");
            return;
        }
        Image.Plane[] planes = image.getPlanes();
        if (planes.length != 3 || planes[0].getPixelStride() != 1) {
            markerUnsupported++;
            Log.w(TAG, "marker_skipped image_index=" + imageIndex + " reason=unsupported_luma_plane");
            return;
        }
        Image.Plane luma = planes[0];
        ByteBuffer pixels = luma.getBuffer();
        int stride = luma.getRowStride();
        int start = pixels.position();
        if (stride < width || (long) (height - 1) * stride + width > pixels.remaining()) {
            markerUnsupported++;
            Log.w(TAG, "marker_skipped image_index=" + imageIndex + " reason=invalid_luma_stride_or_size");
            return;
        }
        if (markerLuma == null) {
            markerLuma = ByteBuffer.allocateDirect(width * height);
        }
        ByteBuffer packed = markerLuma;
        packed.clear();
        for (int row = 0; row < height; row++) {
            int rowStart = start + row * stride;
            pixels.limit(rowStart + width).position(rowStart);
            packed.put(pixels);
        }
        // The worker captures only this private buffer and the dimensions.
        Future<double[]> result = markerWorker.submit(() -> CameraMarkerDetector.detect(packed, width, height));
        markerJob = new MarkerJob(imageIndex, timestamp, result);
    }

    private void collectMarkerResult() {
        if (markerJob == null || !markerJob.result.isDone()) {
            return;
        }
        MarkerJob completed = markerJob;
        markerJob = null;
        double[] detections;
        try {
            detections = completed.result.get();
        } catch (ExecutionException error) {
            markerUnavailable = true;
            detections = null;
        } catch (InterruptedException error) {
            Thread.currentThread().interrupt();
            detections = null;
        }
        if (detections == null) {
            markerErrors++;
            Log.w(TAG, "marker_failed image_index=" + completed.imageIndex + " reason=detector_error");
            return;
        }
        markerFrames++;
        int count = (int) detections[0];
        if (count > 0) {
            markerDetectedFrames++;
        }
        String frame = " image_index=" + completed.imageIndex + " image_timestamp_ns=" + completed.timestamp.value;
        Log.i(TAG, "marker_frame" + frame + " detections=" + count
                + " reported=" + (detections.length - 1) / VALUES_PER_TAG);
        for (int i = 1; i < detections.length; i += VALUES_PER_TAG) {
            Log.i(TAG, "marker" + frame + " family=tag36h11 id=" + (int) detections[i]
                    + " corners_image_px=" + Arrays.toString(Arrays.copyOfRange(detections, i + 1, i + VALUES_PER_TAG)));
        }
    }

    private final CameraCaptureSession.CaptureCallback captureCallback =
            new CameraCaptureSession.CaptureCallback() {
                @Override
                public void onCaptureCompleted(CameraCaptureSession active, CaptureRequest request,
                                               TotalCaptureResult result) {
                    if (onFinished == null) {
                        return;
                    }
                    resultCount++;
                    Long timestampNs = result.get(CaptureResult.SENSOR_TIMESTAMP);
                    if (timestampNs != null && timestampNs > 0) {
                        resultTimestamps.add(new SensorTimestampNs(timestampNs));
                    }
                    Log.i(TAG, "capture frame_number=" + result.getFrameNumber()
                            + " sensor_timestamp_ns=" + timestampNs
                            + " exposure_ns=" + result.get(CaptureResult.SENSOR_EXPOSURE_TIME)
                            + " sensitivity_iso=" + result.get(CaptureResult.SENSOR_SENSITIVITY)
                            + " focus_diopters=" + result.get(CaptureResult.LENS_FOCUS_DISTANCE)
                            + " crop=" + result.get(CaptureResult.SCALER_CROP_REGION)
                            + " rotate_and_crop=" + result.get(CaptureResult.SCALER_ROTATE_AND_CROP));
                    finishIfComplete();
                }

                @Override
                public void onCaptureFailed(CameraCaptureSession active, CaptureRequest request,
                                            CaptureFailure failure) {
                    finish(R.string.camera_probe_failed, "capture_failure_" + failure.getReason());
                }

                @Override
                public void onCaptureSequenceAborted(CameraCaptureSession active, int sequenceId) {
                    finish(R.string.camera_probe_failed, "capture_sequence_aborted");
                }
            };

    private long matchedTimestamps() {
        return imageTimestamps.stream().filter(resultTimestamps::contains).count();
    }

    private void finishIfComplete() {
        if (imageCount == FRAME_COUNT && resultCount == FRAME_COUNT) {
            collectMarkerResult();
            if (markerJob != null) {
                handler.removeCallbacks(finishAfterMarker);
                handler.postDelayed(finishAfterMarker, MARKER_POLL_MS);
                return;
            }
            boolean matched = increasingImageTimestamps && matchedTimestamps() == FRAME_COUNT;
            int message = markerFrames > 0 ? R.string.camera_probe_complete : R.string.camera_probe_marker_unavailable;
            finish(matched ? message : R.string.camera_probe_failed,
                    matched ? "complete" : "timestamp_mismatch");
        }
    }

    private void finish(int message, String reason) {
        IntConsumer callback = onFinished;
        if (callback == null) {
            return;
        }
        onFinished = null;
        handler.removeCallbacks(timeout);
        handler.removeCallbacks(finishAfterMarker);
        if (markerJob != null) {
            markerJob.result.cancel(true);
            markerJob = null;
        }
        markerWorker.shutdownNow();
        markerLuma = null;
        if (session != null) {
            session.close();
        }
        if (device != null) {
            device.close();
        }
        if (reader != null) {
            reader.setOnImageAvailableListener(null, null);
            reader.close();
        }
        Log.i(TAG, "end reason=" + reason + " images=" + imageCount
                + " results=" + resultCount + " matched_timestamps=" + matchedTimestamps()
                + " image_timestamps_increasing=" + increasingImageTimestamps
                + " marker_frames=" + markerFrames + " marker_detected_frames=" + markerDetectedFrames
                + " marker_skipped_busy=" + markerSkippedBusy + " marker_unsupported=" + markerUnsupported
                + " marker_errors=" + markerErrors);
        callback.accept(message);
    }
}
