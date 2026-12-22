package com.galaxy.installer;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

public class AppInstaller {
    private static final String TAG = "AppInstaller";
    public static final String PLUS_PACKAGE = "com.galaxy.mobile.plus";
    private static volatile int sWindowLeftPx = 0;
    private static volatile boolean sLayoutListenerAttached = false;

    public static int getContentLeftOffset(Activity activity) {
        return sWindowLeftPx;
    }

    public static boolean hasGamepadConnected(Activity activity) {
        try {
            int[] ids = InputDevice.getDeviceIds();
            if (ids == null) return false;
            for (int id : ids) {
                InputDevice dev = InputDevice.getDevice(id);
                if (dev == null) continue;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && dev.isVirtual()) {
                    continue;
                }
                int sources = dev.getSources();
                boolean isGamepad = (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD;
                boolean isJoystick = (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                        && dev.getMotionRange(MotionEvent.AXIS_X) != null
                        && dev.getMotionRange(MotionEvent.AXIS_Y) != null;
                if (isGamepad || isJoystick) {
                    return true;
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "hasGamepadConnected check failed", e);
        }
        return false;
    }

    private static void updateWindowLeftPx(View view) {
        if (view == null) return;
        int[] loc = new int[2];
        view.getLocationOnScreen(loc);
        sWindowLeftPx = loc[0];
    }

    public static void setDisplayCutoutMode(Activity activity, boolean extendIntoCutout) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            try {
                android.view.Window window = activity.getWindow();
                if (window == null) return;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                    window.setDecorFitsSystemWindows(false);
                }
                android.view.WindowManager.LayoutParams lp = window.getAttributes();
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                    if (extendIntoCutout) {
                        lp.layoutInDisplayCutoutMode = (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
                                ? android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                                : android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                    } else {
                        lp.layoutInDisplayCutoutMode = android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_NEVER;
                    }
                    window.setAttributes(lp);
                }
                android.view.View decorView = window.getDecorView();
                if (decorView != null) {
                    if (!sLayoutListenerAttached) {
                        sLayoutListenerAttached = true;
                        decorView.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> updateWindowLeftPx(v));
                    }
                    decorView.setSystemUiVisibility(
                            android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                            | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                            | android.view.View.SYSTEM_UI_FLAG_FULLSCREEN
                    );
                    decorView.requestLayout();
                    decorView.post(() -> updateWindowLeftPx(decorView));
                }
            } catch (Exception e) {
                Log.e(TAG, "Failed to set display cutout mode", e);
            }
        });
    }

    public static void openUrl(Activity activity, String url) {
        if (activity == null || url == null) return;
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(url));
                intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                activity.startActivity(intent);
            } catch (Exception e) {
                Log.e(TAG, "Failed to open URL: " + url, e);
            }
        });
    }

    public static boolean isPlusInstalled(Context context) {
        if (context == null) return false;
        try {
            context.getPackageManager().getPackageInfo(PLUS_PACKAGE, 0);
            return true;
        } catch (PackageManager.NameNotFoundException e) {
            return false;
        } catch (Exception ignored) {
            return false;
        }
    }

    public static void installOrOpenPlus(Activity activity) {
        if (activity == null) return;

        if (isPlusInstalled(activity)) {
            Intent launchIntent = activity.getPackageManager().getLaunchIntentForPackage(PLUS_PACKAGE);
            if (launchIntent != null) {
                activity.startActivity(launchIntent);
                return;
            }
        }

        // Install bundled GalaxyMobilePlus.apk
        new Thread(() -> {
            try {
                // Check if unknown sources permission is granted on Android 8+
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    if (!activity.getPackageManager().canRequestPackageInstalls()) {
                        activity.runOnUiThread(() -> {
                            Toast.makeText(activity, "Please allow GalaxyMobile to install apps", Toast.LENGTH_LONG).show();
                            try {
                                Intent permIntent = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES);
                                permIntent.setData(Uri.parse("package:" + activity.getPackageName()));
                                permIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                                activity.startActivity(permIntent);
                            } catch (Exception e) {
                                Intent generic = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES);
                                activity.startActivity(generic);
                            }
                        });
                        return;
                    }
                }

                activity.runOnUiThread(() -> 
                    Toast.makeText(activity, "Preparing GalaxyMobile+ installation...", Toast.LENGTH_SHORT).show()
                );

                // 1. Extract APK from assets to cache
                File cacheDir = activity.getExternalCacheDir();
                if (cacheDir == null) cacheDir = activity.getCacheDir();
                File outApk = new File(cacheDir, "GalaxyMobilePlus.apk");

                try (InputStream in = activity.getAssets().open("GalaxyMobilePlus.apk");
                     OutputStream out = new FileOutputStream(outApk)) {
                    byte[] buf = new byte[65536];
                    int len;
                    while ((len = in.read(buf)) > 0) {
                        out.write(buf, 0, len);
                    }
                }

                // 2. Also copy to Downloads folder as convenient backup
                try {
                    File dlDir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS);
                    if (dlDir != null && dlDir.exists()) {
                        File dlApk = new File(dlDir, "GalaxyMobilePlus.apk");
                        try (InputStream in = new FileInputStream(outApk);
                             OutputStream out = new FileOutputStream(dlApk)) {
                            byte[] buf = new byte[65536];
                            int len;
                            while ((len = in.read(buf)) > 0) {
                                out.write(buf, 0, len);
                            }
                        }
                    }
                } catch (Exception ignored) {}

                // 3. Launch package installer using GalaxyFileProvider
                activity.runOnUiThread(() -> {
                    try {
                        Uri apkUri = Uri.parse("content://" + activity.getPackageName() + ".fileprovider/" + outApk.getName());
                        Intent installIntent = new Intent(Intent.ACTION_VIEW);
                        installIntent.setDataAndType(apkUri, "application/vnd.android.package-archive");
                        installIntent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
                        activity.startActivity(installIntent);
                    } catch (Exception e) {
                        Log.e(TAG, "Failed to launch package installer", e);
                        Toast.makeText(activity, "Installer error: " + e.getMessage(), Toast.LENGTH_LONG).show();
                    }
                });

            } catch (Exception e) {
                Log.e(TAG, "Failed to extract GalaxyMobilePlus.apk", e);
                activity.runOnUiThread(() -> 
                    Toast.makeText(activity, "Failed to load GalaxyMobile+ APK: " + e.getMessage(), Toast.LENGTH_LONG).show()
                );
            }
        }).start();
    }

    public static void openSaveTransfer(Activity activity, String mode, String saveRoot, boolean gameBooted, boolean isPlus, int mainPid) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(activity, SaveTransferActivity.class);
                intent.putExtra(SaveTransferActivity.EXTRA_MODE, mode != null ? mode : SaveTransferActivity.MODE_EXPORT);
                if (saveRoot != null) {
                    intent.putExtra(SaveTransferActivity.EXTRA_SAVE_ROOT, saveRoot);
                }
                intent.putExtra(SaveTransferActivity.EXTRA_GAME_BOOTED, gameBooted);
                intent.putExtra(SaveTransferActivity.EXTRA_IS_PLUS, isPlus);
                intent.putExtra(SaveTransferActivity.EXTRA_MAIN_PID, mainPid);
                activity.startActivity(intent);
            } catch (Exception e) {
                Log.e(TAG, "Failed to launch SaveTransferActivity", e);
                Toast.makeText(activity, "Failed to open save manager: " + e.getMessage(), Toast.LENGTH_LONG).show();
            }
        });
    }

    public static void shareLogFile(Activity activity) {
        if (activity == null) return;
        new Thread(() -> {
            try {
                File extFiles = activity.getExternalFilesDir(null);
                File intFiles = activity.getFilesDir();
                File extCache = activity.getExternalCacheDir();
                File cacheDir = activity.getCacheDir();

                File[] candidates = new File[] {
                    extFiles != null ? new File(extFiles, "petari_mobile_log.txt") : null,
                    intFiles != null ? new File(intFiles, "petari_mobile_log.txt") : null,
                    new File("/sdcard/GalaxyData", "petari_mobile_log.txt"),
                    new File("/sdcard/Android/data/" + activity.getPackageName() + "/files", "petari_mobile_log.txt"),
                    extFiles != null ? new File(extFiles, "petari_mobile_log.txt.prev") : null,
                    intFiles != null ? new File(intFiles, "petari_mobile_log.txt.prev") : null
                };

                File sourceLog = null;
                for (File c : candidates) {
                    if (c != null && c.exists() && c.length() > 0) {
                        sourceLog = c;
                        break;
                    }
                }

                File targetDir = extCache != null ? extCache : cacheDir;
                if (!targetDir.exists()) {
                    targetDir.mkdirs();
                }
                File targetLog = new File(targetDir, "petari_mobile_log.txt");

                if (sourceLog != null) {
                    try (InputStream in = new FileInputStream(sourceLog);
                         OutputStream out = new FileOutputStream(targetLog)) {
                        byte[] buf = new byte[65536];
                        int len;
                        while ((len = in.read(buf)) > 0) {
                            out.write(buf, 0, len);
                        }
                    }
                }

                if (!targetLog.exists() || targetLog.length() < 64) {
                    try {
                        Process process = Runtime.getRuntime().exec(new String[]{"logcat", "-d", "-v", "time"});
                        try (InputStream in = process.getInputStream();
                             OutputStream out = new FileOutputStream(targetLog, targetLog.exists())) {
                            byte[] buf = new byte[65536];
                            int len;
                            while ((len = in.read(buf)) > 0) {
                                out.write(buf, 0, len);
                            }
                        }
                    } catch (Exception e) {
                        Log.e(TAG, "Failed to run logcat fallback", e);
                    }
                }

                if (!targetLog.exists() || targetLog.length() == 0) {
                    try (FileOutputStream fos = new FileOutputStream(targetLog)) {
                        String info = "Device: " + Build.MANUFACTURER + " " + Build.MODEL + "\n"
                                    + "Android: " + Build.VERSION.RELEASE + " (SDK " + Build.VERSION.SDK_INT + ")\n"
                                    + "Package: " + activity.getPackageName() + "\n"
                                    + "No log file found on disk.\n";
                        fos.write(info.getBytes("UTF-8"));
                    }
                }

                activity.runOnUiThread(() -> {
                    try {
                        Uri logUri = Uri.parse("content://" + activity.getPackageName() + ".fileprovider/" + targetLog.getName());
                        Intent shareIntent = new Intent(Intent.ACTION_SEND);
                        shareIntent.setType("text/plain");
                        shareIntent.putExtra(Intent.EXTRA_STREAM, logUri);
                        shareIntent.putExtra(Intent.EXTRA_SUBJECT, "GalaxyMobile Debug Log (" + Build.MODEL + ")");
                        shareIntent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);

                        Intent chooser = Intent.createChooser(shareIntent, "Share GalaxyMobile Debug Log");
                        chooser.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                        activity.startActivity(chooser);
                    } catch (Exception e) {
                        Log.e(TAG, "Failed to share log file", e);
                        Toast.makeText(activity, "Failed to share log: " + e.getMessage(), Toast.LENGTH_LONG).show();
                    }
                });
            } catch (Exception e) {
                Log.e(TAG, "Error preparing log file for sharing", e);
                activity.runOnUiThread(() -> 
                    Toast.makeText(activity, "Error preparing log: " + e.getMessage(), Toast.LENGTH_SHORT).show()
                );
            }
        }).start();
    }

    public static void triggerInstallerService(
            Activity activity, String action, String arg1, String arg2, boolean flag,
            String packId, String optionsJson) {
        if (activity == null) return;
        try {
            Intent svc = new Intent(activity, InstallerService.class);
            svc.putExtra(InstallerService.EXTRA_ACTION, action != null ? action : InstallerService.ACTION_SCAN);
            if (arg1 != null && !arg1.isEmpty()) {
                svc.putExtra(InstallerService.EXTRA_SOURCE_PATH, arg1);
                svc.putExtra(InstallerService.EXTRA_MOD_ID, arg1);
            }
            if (arg2 != null && !arg2.isEmpty()) {
                svc.putExtra(InstallerService.EXTRA_SOURCE_LABEL, arg2);
                svc.putExtra(InstallerService.EXTRA_MODE, arg2);
            }
            svc.putExtra(InstallerService.EXTRA_WITH_MOVIES, flag);
            if (packId != null && !packId.isEmpty()) {
                svc.putExtra(InstallerService.EXTRA_PACK_ID, packId);
            }
            if (optionsJson != null && !optionsJson.isEmpty()) {
                svc.putExtra(InstallerService.EXTRA_OPTIONS_JSON, optionsJson);
            }
            activity.startService(svc);
        } catch (Exception e) {
            Log.e(TAG, "Failed to start InstallerService", e);
        }
    }

    public static void openSystemPicker(Activity activity, String pickerAction) {
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(activity, PickerBridgeActivity.class);
                intent.putExtra(PickerBridgeActivity.EXTRA_ACTION, pickerAction != null ? pickerAction : PickerBridgeActivity.ACT_PICK_DISC_FILE);
                activity.startActivity(intent);
                activity.overridePendingTransition(0, 0);
            } catch (Exception e) {
                Log.e(TAG, "Failed to launch PickerBridgeActivity", e);
            }
        });
    }
}
