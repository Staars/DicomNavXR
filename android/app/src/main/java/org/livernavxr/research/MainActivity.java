package org.livernavxr.research;

import android.app.AlertDialog;
import android.app.NativeActivity;

public final class MainActivity extends NativeActivity {
    private AlertDialog startupErrorDialog;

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
        if (startupErrorDialog != null) {
            startupErrorDialog.dismiss();
        }
        super.onDestroy();
    }
}
