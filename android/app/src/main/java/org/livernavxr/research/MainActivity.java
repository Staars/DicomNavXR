package org.livernavxr.research;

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
import android.widget.Toast;

import java.io.IOException;
import java.nio.file.Path;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends NativeActivity {
    private static final int PICK_DICOM_FOLDER = 1;
    // A recreated Activity must not remove staging files while its predecessor is importing.
    private static final ExecutorService DICOM_WORKER = Executors.newSingleThreadExecutor();

    static {
        // Register the library with this class loader for Java-to-native JNI lookup.
        System.loadLibrary("livernavxr");
    }

    private AlertDialog startupErrorDialog;
    private boolean pickerOpen;
    private CancellationSignal dicomImport;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Path stage = LocalDicomFiles.stagingDirectory(this);
        DICOM_WORKER.execute(() -> {
            try {
                LocalDicomFiles.clearStage(stage);
            } catch (IOException | SecurityException error) {
                showDicomUploadError(getString(R.string.dicom_staging_cleanup_failed));
            }
        });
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
                showDicomUploadError(getString(R.string.dicom_picker_unavailable));
                return;
            }
            picker.setComponent(new ComponentName(handler.activityInfo.packageName,
                    handler.activityInfo.name));
            try {
                pickerOpen = true;
                startActivityForResult(picker, PICK_DICOM_FOLDER);
            } catch (ActivityNotFoundException | SecurityException error) {
                pickerOpen = false;
                showDicomUploadError(getString(R.string.dicom_picker_unavailable));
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
        if (resultCode != RESULT_OK || isFinishing() || isDestroyed() || dicomImport != null) {
            return;
        }
        if (data == null || (data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0) {
            showDicomUploadError(getString(R.string.dicom_unverified_source));
            return;
        }
        Uri tree = data.getData();
        CancellationSignal cancellation = new CancellationSignal();
        dicomImport = cancellation;
        DICOM_WORKER.execute(() -> {
            try (LocalDicomFiles staged = LocalDicomFiles.stage(this, tree, cancellation)) {
                cancellation.throwIfCanceled();
                String diagnostic = importDicomSeries(staged.paths());
                if (diagnostic != null) {
                    showDicomUploadError(diagnostic);
                }
            } catch (OperationCanceledException ignored) {
                // Activity destruction cancels directory reads and staging.
            } catch (LocalDicomFiles.ImportProblem error) {
                showDicomUploadError(getString(error.messageId));
            } catch (IOException | SecurityException | IllegalArgumentException error) {
                showDicomUploadError(getString(R.string.dicom_folder_unreadable));
            } finally {
                runOnUiThread(() -> dicomImport = null);
            }
        });
    }

    // The paths are valid only for the duration of this call.
    private native String importDicomSeries(String[] paths);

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
