package org.dicomnavxr.research;

import android.app.AlertDialog;
import android.app.NativeActivity;
import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.OperationCanceledException;
import android.util.Log;
import android.widget.Toast;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends NativeActivity {
    private static final String LOG_TAG = "DicomNavXR";
    private static final String MESH_BENCHMARK = "mesh_benchmark";
    private static final String STANDALONE_MESH = "standalone_mesh";
    private static final String PAIRED_PACKAGE = "paired_package";
    private static final int PICK_DICOM_FOLDER = 1;
    private static final int REQUEST_ROOM_DATA = 2;
    private static final String ROOM_DATA_PERMISSION = "com.oculus.permission.USE_SCENE";
    // These values match DicomImportStatus in dicom_bridge.hpp.
    private static final int DICOM_IDLE = 0;
    private static final int DICOM_SELECTING = 1;
    private static final int DICOM_STAGING = 2;
    private static final int DICOM_PICKER_FAILED = 3;
    private static final int DICOM_STAGE_FAILED = 4;
    // These values match CtPackageRequest and CtPackageImportResult in dicom_bridge.hpp.
    private static final int PACKAGE_STARTUP = 0;
    private static final int PACKAGE_RELOAD_OR_PICKER = 1;
    private static final int PACKAGE_RELOAD = 2;
    private static final int PACKAGE_RESTORE_CURRENT = 3;
    private static final int PACKAGE_RESTORE_PREVIOUS = 4;
    private static final int PACKAGE_OPEN_PAIR = 5;
    private static final int PACKAGE_INVALID = 1;
    // These values match CtPackageProfile in dicom_bridge.hpp.
    private static final int PACKAGE_INITIAL_PROFILE = -1;
    private static final int PACKAGE_BASELINE = 0;
    private static final int PACKAGE_FAST = 1;
    private static final int PACKAGE_FASTEST = 2;
    // A recreated Activity must not remove staging files while its predecessor is importing.
    private static final ExecutorService DICOM_WORKER = Executors.newSingleThreadExecutor();
    private enum ImportSource {
        PICKER(R.string.dicom_folder_unreadable),
        TRIAL_ROI(R.string.dicom_trial_roi_unreadable),
        TRIAL_HYBRID(R.string.dicom_trial_hybrid_unreadable);

        final int readError;

        ImportSource(int readError) {
            this.readError = readError;
        }
    }

    static {
        // Register the library with this class loader for Java-to-native JNI lookup.
        System.loadLibrary("dicomnavxr");
    }

    private AlertDialog startupErrorDialog;
    private boolean pickerOpen;
    private volatile boolean roomDataRequestPending;
    private CancellationSignal dicomImport;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (getIntent().getBooleanExtra(MESH_BENCHMARK, false)) {
            return;
        }
        requestViewerMode(getIntent().getBooleanExtra(STANDALONE_MESH, false), false);
        Path stage = LocalDicomFiles.stagingDirectory(this);
        DICOM_WORKER.execute(() -> {
            try {
                LocalDicomFiles.clearStage(stage);
            } catch (IOException | SecurityException error) {
                Log.w(LOG_TAG, "DICOM startup staging cleanup failed");
                showDicomUploadError(getString(R.string.dicom_staging_cleanup_failed));
            }
        });
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        if (getIntent().getBooleanExtra(MESH_BENCHMARK, false)
                || (!intent.hasExtra(STANDALONE_MESH) && !intent.hasExtra(PAIRED_PACKAGE))) {
            return;
        }
        requestViewerMode(intent.getBooleanExtra(STANDALONE_MESH, false),
                intent.getBooleanExtra(PAIRED_PACKAGE, false));
    }

    private native void requestViewerMode(boolean mesh, boolean pair);

    // Called by the OpenXR thread. Status values match RoomDataPermission in main.cpp.
    private int roomDataPermission(boolean request) {
        if (checkSelfPermission(ROOM_DATA_PERMISSION) == PackageManager.PERMISSION_GRANTED) {
            return 2;
        }
        if (request && !roomDataRequestPending) {
            roomDataRequestPending = true;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) {
                    roomDataRequestPending = false;
                    return;
                }
                try {
                    requestPermissions(new String[]{ROOM_DATA_PERMISSION}, REQUEST_ROOM_DATA);
                } catch (IllegalStateException | SecurityException error) {
                    roomDataRequestPending = false;
                }
            });
        }
        return roomDataRequestPending ? 1 : 0;
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQUEST_ROOM_DATA) {
            roomDataRequestPending = false;
        }
    }

    // Called by the OpenXR thread when the Mesh view opens.
    private String[] selectMeshPackage(int origin) throws IOException {
        var store = new LocalPackageStore(this, LocalPackageStore.Kind.MESH);
        var source = LocalPackageStore.Origin.values()[origin];
        var selection = source == LocalPackageStore.Origin.INCOMING
                ? store.incoming() : store.committed(source);
        if (selection == null) {
            return null;
        }
        return new String[]{selection.id(), selection.path().toString()};
    }

    private void finishMeshPackage(String id, int origin, String failure) throws IOException {
        var store = new LocalPackageStore(this, LocalPackageStore.Kind.MESH);
        if (failure == null) {
            store.activate(id, origin);
        } else if (origin == LocalPackageStore.Origin.INCOMING.nativeValue) {
            store.reject(id, failure);
        }
    }

    // Called from the OpenXR thread on an explicit user action.
    public void startDicomPicker() {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || pickerOpen || dicomImport != null) {
                return;
            }
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                    .putExtra(Intent.EXTRA_LOCAL_ONLY, true)
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            ResolveInfo handler = getPackageManager().resolveActivity(picker,
                    PackageManager.MATCH_DEFAULT_ONLY | PackageManager.MATCH_SYSTEM_ONLY);
            if (handler == null || handler.activityInfo == null) {
                showDicomPickerError(DICOM_PICKER_FAILED, R.string.dicom_picker_unavailable);
                return;
            }
            picker.setComponent(new ComponentName(handler.activityInfo.packageName,
                    handler.activityInfo.name));
            try {
                pickerOpen = true;
                reportDicomPickerStatus(DICOM_SELECTING);
                startActivityForResult(picker, PICK_DICOM_FOLDER);
                Log.i(LOG_TAG, "DICOM picker opened");
            } catch (ActivityNotFoundException | SecurityException error) {
                pickerOpen = false;
                showDicomPickerError(DICOM_PICKER_FAILED, R.string.dicom_picker_unavailable);
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_DICOM_FOLDER) {
            return;
        }
        pickerOpen = false;
        Log.i(LOG_TAG, "DICOM picker returned: result=" + resultCode);
        if (isFinishing() || isDestroyed() || dicomImport != null) {
            return;
        }
        if (resultCode != RESULT_OK) {
            reportDicomPickerStatus(DICOM_IDLE);
            return;
        }
        if (data == null || (data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0) {
            showDicomPickerError(DICOM_PICKER_FAILED, R.string.dicom_unverified_source);
            return;
        }
        beginDicomImport(data.getData(), ImportSource.PICKER);
    }

    // Called only by the opt-in native CT Trial startup, after the DICOM inbox is ready.
    private void startStagedDicomRoi() {
        startStagedImport(ImportSource.TRIAL_ROI);
    }

    private void startStagedHybrid() {
        startStagedImport(ImportSource.TRIAL_HYBRID);
    }

    // Called by the OpenXR thread at startup or through the existing load action.
    private void startCtPackage(int request, boolean pair) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) {
                return;
            }
            DICOM_WORKER.execute(() -> loadCtPackage(request, pair));
        });
    }

    private void loadCtPackage(int request, boolean pair) {
        try {
            if (pair || request <= PACKAGE_RELOAD) {
                var store = new LocalPackageStore(this, LocalPackageStore.Kind.PAIR);
                if (loadPackages(store, request, true)) {
                    return;
                }
            }
            if (request != PACKAGE_OPEN_PAIR) {
                var store = new LocalPackageStore(this, LocalPackageStore.Kind.CT);
                if (loadPackages(store, request, false)) {
                    return;
                }
            }
            reportDicomPickerStatus(DICOM_IDLE);
        } catch (IOException | SecurityException error) {
            reportCtPackageStorageError();
            showDicomUploadError("CT package storage could not be accessed.");
        }
    }

    private boolean loadPackages(LocalPackageStore store, int request, boolean pair) throws IOException {
        boolean attempted = false;
        if (request <= PACKAGE_RELOAD || request == PACKAGE_OPEN_PAIR) {
            var incoming = store.incoming();
            if (incoming != null) {
                attempted = true;
                if (decodeCtPackage(store, incoming, pair) || request == PACKAGE_RELOAD_OR_PICKER) {
                    return true;
                }
            }
        }
        if (request == PACKAGE_OPEN_PAIR) {
            return attempted;
        }
        if (request == PACKAGE_RELOAD_OR_PICKER && !pair) {
            startDicomPicker();
            return true;
        }
        if (request == PACKAGE_STARTUP || request == PACKAGE_RELOAD || request == PACKAGE_RESTORE_CURRENT) {
            var current = store.committed(LocalPackageStore.Origin.CURRENT);
            if (current != null) {
                attempted = true;
                if (decodeCtPackage(store, current, pair)) {
                    return true;
                }
            }
        }
        var previous = store.committed(LocalPackageStore.Origin.PREVIOUS);
        if (previous != null) {
            return decodeCtPackage(store, previous, pair) || !pair;
        }
        return attempted && !pair;
    }

    private boolean decodeCtPackage(LocalPackageStore store, LocalPackageStore.Selection selection, boolean pair)
            throws IOException {
        var files = pair ? LocalPackageStore.pairFiles(selection.path(), PACKAGE_BASELINE) : null;
        Path volume = files != null ? files.volume() : selection.path();
        boolean filesPresent = files != null ? files.available() : Files.isRegularFile(volume, LinkOption.NOFOLLOW_LINKS);
        boolean speedAvailable = pair && (LocalPackageStore.hasSharedVolumeMeshes(selection.path())
                || LocalPackageStore.pairFiles(selection.path(), PACKAGE_FASTEST).available()
                || LocalPackageStore.pairFiles(selection.path(), PACKAGE_FAST).available());
        int result = importCtPackage(filesPresent ? volume.toString() : null,
                filesPresent && files != null ? files.mesh().toString() : null,
                selection.id(), selection.origin().nativeValue, speedAvailable, PACKAGE_INITIAL_PROFILE);
        if (result != PACKAGE_INVALID) {
            return true;
        }
        if (selection.origin() == LocalPackageStore.Origin.INCOMING) {
            store.reject(selection.id(), "invalid");
        }
        showDicomUploadError("The CT package could not be verified and opened.");
        return false;
    }

    // Called with the active generation ID. Switching profiles never claims a new transfer.
    private void startCtPackageProfile(String id, int profile) {
        runOnUiThread(() -> {
            if (!isFinishing() && !isDestroyed()) {
                DICOM_WORKER.execute(() -> loadCtPackageProfile(id, profile));
            }
        });
    }

    private void loadCtPackageProfile(String id, int profile) {
        try {
            var store = new LocalPackageStore(this, LocalPackageStore.Kind.PAIR);
            var selection = store.committed(LocalPackageStore.Origin.CURRENT);
            if (selection != null && id.equals(selection.id())) {
                int lastProfile = profile == PACKAGE_BASELINE ? PACKAGE_BASELINE : PACKAGE_FAST;
                for (int candidate = profile; candidate >= lastProfile; --candidate) {
                    if (LocalPackageStore.hasSharedVolumeMeshes(selection.path())) {
                        Path mesh = LocalPackageStore.sharedVolumeMesh(selection.path(), candidate);
                        if (Files.isRegularFile(mesh, LinkOption.NOFOLLOW_LINKS)
                                && importCtPackage(null, mesh.toString(), id, selection.origin().nativeValue,
                                        true, candidate) != PACKAGE_INVALID) {
                            return;
                        }
                        continue;
                    }
                    var files = LocalPackageStore.pairFiles(selection.path(), candidate);
                    if (files.available() && importCtPackage(files.volume().toString(), files.mesh().toString(),
                            id, selection.origin().nativeValue, true, candidate) != PACKAGE_INVALID) {
                        return;
                    }
                }
            }
        } catch (IOException | SecurityException error) {
            Log.w(LOG_TAG, "CT speed profile storage could not be accessed");
        }
        reportCtPackageProfileError();
    }

    // Called only after candidate textures and display geometry are ready on the OpenXR thread.
    private boolean activateCtPackage(String id, int origin, boolean pair) {
        try {
            var kind = pair ? LocalPackageStore.Kind.PAIR : LocalPackageStore.Kind.CT;
            new LocalPackageStore(this, kind).activate(id, origin);
            return true;
        } catch (IOException | SecurityException error) {
            return false;
        }
    }

    private boolean rejectCtPackage(String id, boolean storageFailed, boolean pair) {
        try {
            var kind = pair ? LocalPackageStore.Kind.PAIR : LocalPackageStore.Kind.CT;
            new LocalPackageStore(this, kind).reject(id, storageFailed ? "storage_failed" : "upload_failed");
            return true;
        } catch (IOException | SecurityException error) {
            return false;
        }
    }

    private void startStagedImport(ImportSource source) {
        runOnUiThread(() -> {
            if (!isFinishing() && !isDestroyed() && dicomImport == null) {
                beginDicomImport(null, source);
            }
        });
    }

    private void beginDicomImport(Uri tree, ImportSource source) {
        CancellationSignal cancellation = new CancellationSignal();
        dicomImport = cancellation;
        reportDicomPickerStatus(DICOM_STAGING);
        DICOM_WORKER.execute(() -> {
            try {
                switch (source) {
                    case TRIAL_ROI -> decodeDicom(LocalDicomFiles.trialRoiPaths(this, cancellation,
                            this::reportDicomStagingProgress), cancellation, true, null);
                    case TRIAL_HYBRID -> {
                        LocalDicomFiles.HybridPaths paths = LocalDicomFiles.trialHybridPaths(
                                this, cancellation, this::reportDicomStagingProgress);
                        decodeDicom(paths.dicom(), cancellation, false, paths.envelope());
                    }
                    case PICKER -> {
                        try (LocalDicomFiles staged = LocalDicomFiles.stage(this, tree, cancellation,
                                this::reportDicomStagingProgress)) {
                            decodeDicom(staged.paths(), cancellation, false, null);
                        }
                    }
                }
            } catch (OperationCanceledException ignored) {
                Log.i(LOG_TAG, "DICOM stage cancelled");
            } catch (LocalDicomFiles.ImportProblem error) {
                if (error.messageId == R.string.dicom_staging_cleanup_failed) {
                    Log.w(LOG_TAG, "DICOM staging cleanup failed");
                    showDicomUploadError(getString(error.messageId));
                } else {
                    showDicomPickerError(DICOM_STAGE_FAILED, error.messageId);
                }
            } catch (IOException | SecurityException | IllegalArgumentException error) {
                Log.w(LOG_TAG, "DICOM staging exception: " + error.getClass().getSimpleName());
                showDicomPickerError(DICOM_STAGE_FAILED, source.readError);
            } finally {
                runOnUiThread(() -> dicomImport = null);
            }
        });
    }

    private void decodeDicom(String[] paths, CancellationSignal cancellation, boolean trialRoi,
                             String envelopePath) {
        cancellation.throwIfCanceled();
        String diagnostic = importDicomSeries(paths, trialRoi, envelopePath);
        if (diagnostic != null) {
            showDicomUploadError(diagnostic);
        }
    }

    // The paths are valid only for the duration of this call.
    private native String importDicomSeries(String[] paths, boolean trialRoi, String envelopePath);
    private native int importCtPackage(String path, String meshPath, String generation, int origin,
                                       boolean speedAvailable, int profile);
    private native void reportCtPackageProfileError();
    private native void reportCtPackageStorageError();
    private native void reportDicomPickerStatus(int status);
    private native void reportDicomStagingProgress(int percent);

    private void showDicomPickerError(int status, int messageId) {
        String message = getString(messageId);
        Log.w(LOG_TAG, "DICOM " + (status == DICOM_PICKER_FAILED ? "picker" : "stage")
                + " failed: " + message);
        reportDicomPickerStatus(status);
        showDicomUploadError(message);
    }

    // Called from the import worker or the OpenXR thread after a recoverable failure.
    public void showDicomUploadError(String message) {
        runOnUiThread(() -> {
            if (!isFinishing() && !isDestroyed()) {
                Toast.makeText(this, message, Toast.LENGTH_LONG).show();
            }
        });
    }

    // Called from the OpenXR thread after native initialization fails.
    public void showStartupError(String message) {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed() || startupErrorDialog != null) {
                return;
            }
            startupErrorDialog = new AlertDialog.Builder(this)
                    .setTitle(R.string.startup_error_title)
                    .setMessage(message)
                    .setCancelable(false)
                    .setPositiveButton(R.string.close_app, (dialog, which) -> finish())
                    .show();
        });
    }

    @Override
    protected void onDestroy() {
        if (dicomImport != null) {
            dicomImport.cancel();
        }
        if (startupErrorDialog != null) {
            startupErrorDialog.dismiss();
        }
        super.onDestroy();
    }
}
