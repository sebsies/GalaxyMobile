package com.galaxy.installer;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.util.Log;

public class UpdateStatusReceiver extends BroadcastReceiver {
    private static final String TAG = "UpdateStatusReceiver";

    @Override
    public void onReceive(Context context, Intent intent) {
        if (context == null || intent == null) return;
        String action = intent.getAction();
        if (Intent.ACTION_MY_PACKAGE_REPLACED.equals(action)) {
            Log.i(TAG, "App updated in-place; cleaning up cached update APK");
            AppUpdater.cleanupAfterSuccess(context);
            return;
        }
        if (AppUpdater.actionInstallStatus(context).equals(action)) {
            int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            String msg = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
            if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                Intent confirmIntent = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirmIntent != null) {
                    confirmIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    try {
                        context.startActivity(confirmIntent);
                        AppUpdater.onInstallPromptShown();
                    } catch (Throwable t) {
                        Log.e(TAG, "Failed to launch install confirm prompt", t);
                        AppUpdater.onInstallError("Could not open system installer");
                    }
                } else {
                    AppUpdater.onInstallError("Installer confirmation intent missing");
                }
            } else if (status == PackageInstaller.STATUS_SUCCESS) {
                Log.i(TAG, "In-app update installed successfully");
                AppUpdater.cleanupAfterSuccess(context);
            } else if (status == PackageInstaller.STATUS_FAILURE_ABORTED) {
                Log.i(TAG, "User cancelled update install");
                AppUpdater.onInstallCancelled();
            } else {
                String friendly;
                switch (status) {
                    case PackageInstaller.STATUS_FAILURE_STORAGE:
                        friendly = "Not enough storage space to install";
                        break;
                    case PackageInstaller.STATUS_FAILURE_CONFLICT:
                        friendly = "Signature mismatch - uninstall old version first";
                        break;
                    case PackageInstaller.STATUS_FAILURE_INVALID:
                        friendly = "Update APK is invalid or corrupted";
                        break;
                    case PackageInstaller.STATUS_FAILURE_INCOMPATIBLE:
                        friendly = "Update is incompatible with this device";
                        break;
                    case PackageInstaller.STATUS_FAILURE_BLOCKED:
                        friendly = "Install blocked by device policy";
                        break;
                    default:
                        friendly = (msg != null && !msg.isEmpty()) ? ("Install failed: " + msg) : "Install failed";
                        break;
                }
                Log.w(TAG, "Install failed (" + status + "): " + friendly);
                AppUpdater.onInstallError(friendly);
            }
        }
    }
}
