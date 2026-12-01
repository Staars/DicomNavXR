package org.livernavxr.research;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

public final class CameraProbeActivity extends Activity {
    private static final String PERMISSION = "horizonos.permission.HEADSET_CAMERA";
    private static final int REQUEST_ACCESS = 1;

    private Button startButton;
    private TextView status;
    private CameraProbe probe;
    private boolean requestingPermission;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setTitle(R.string.camera_probe_title);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        int padding = Math.round(24 * getResources().getDisplayMetrics().density);
        panel.setPadding(padding, padding, padding, padding);
        TextView scope = new TextView(this);
        scope.setText(R.string.camera_probe_scope);
        status = new TextView(this);
        status.setAccessibilityLiveRegion(TextView.ACCESSIBILITY_LIVE_REGION_POLITE);
        startButton = new Button(this);
        startButton.setOnClickListener(view -> startOrRequestAccess());
        panel.addView(scope);
        panel.addView(startButton);
        panel.addView(status);
        setContentView(panel);
    }

    @Override
    protected void onResume() {
        super.onResume();
        updateButton();
    }

    private void startOrRequestAccess() {
        if (probe != null || requestingPermission) {
            return;
        }
        if (checkSelfPermission(PERMISSION) != PackageManager.PERMISSION_GRANTED) {
            try {
                getPackageManager().getPermissionInfo(PERMISSION, 0);
            } catch (PackageManager.NameNotFoundException error) {
                Log.w(CameraProbe.TAG, "permission_unavailable");
                status.setText(R.string.camera_probe_permission_unavailable);
                return;
            }
            requestingPermission = true;
            updateButton();
            requestPermissions(new String[]{PERMISSION}, REQUEST_ACCESS);
            return;
        }
        probe = new CameraProbe(this, this::showOutcome);
        status.setText(R.string.camera_probe_running);
        updateButton();
        probe.start();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grants) {
        super.onRequestPermissionsResult(requestCode, permissions, grants);
        if (requestCode != REQUEST_ACCESS) {
            return;
        }
        requestingPermission = false;
        boolean granted = checkSelfPermission(PERMISSION) == PackageManager.PERMISSION_GRANTED;
        Log.i(CameraProbe.TAG, granted ? "permission_granted" : "permission_denied");
        status.setText(granted ? R.string.camera_probe_permission_granted
                : R.string.camera_probe_permission_denied);
        updateButton();
    }

    @Override
    protected void onPause() {
        if (probe != null) {
            probe.cancel();
        }
        super.onPause();
    }

    private void showOutcome(int message) {
        probe = null;
        status.setText(message);
        updateButton();
    }

    private void updateButton() {
        boolean granted = checkSelfPermission(PERMISSION) == PackageManager.PERMISSION_GRANTED;
        startButton.setText(granted ? R.string.camera_probe_begin : R.string.camera_probe_request);
        startButton.setEnabled(probe == null && !requestingPermission);
    }
}
