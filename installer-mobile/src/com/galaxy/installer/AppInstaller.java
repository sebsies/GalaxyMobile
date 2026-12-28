package com.galaxy.installer;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.CombinedVibration;
import android.os.Environment;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;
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
    private static volatile int sWindowWidthPx = 0;
    private static volatile boolean sLayoutListenerAttached = false;
    private static volatile int sLastVibDeviceId = -1;

    private static boolean isControllerInputDevice(InputDevice dev) {
        if (dev == null) return false;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q && dev.isVirtual()) {
            return false;
        }
        int sources = dev.getSources();
        boolean isGamepad = (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD;
        boolean isJoystick = (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                && dev.getMotionRange(MotionEvent.AXIS_X) != null
                && dev.getMotionRange(MotionEvent.AXIS_Y) != null;
        return isGamepad || isJoystick;
    }

    private static boolean deviceHasVibrator(InputDevice dev) {
        if (dev == null) return false;
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                VibratorManager vm = dev.getVibratorManager();
                if (vm != null) {
                    int[] ids = vm.getVibratorIds();
                    if (ids != null && ids.length > 0) return true;
                }
            }
            Vibrator v = dev.getVibrator();
            return v != null && v.hasVibrator();
        } catch (Throwable e) {
            return false;
        }
    }

    private static Vibrator getPhoneVibrator(Activity activity) {
        if (activity == null) return null;
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                VibratorManager vm = (VibratorManager) activity.getSystemService(Context.VIBRATOR_MANAGER_SERVICE);
                if (vm != null) {
                    Vibrator v = vm.getDefaultVibrator();
                    if (v != null && v.hasVibrator()) return v;
                }
            }
            Vibrator v = (Vibrator) activity.getSystemService(Context.VIBRATOR_SERVICE);
            return (v != null && v.hasVibrator()) ? v : null;
        } catch (Throwable e) {
            return null;
        }
    }

    private static InputDevice findControllerByIdOrName(int targetId, String targetName) {
        if (targetId > 0) {
            InputDevice exact = InputDevice.getDevice(targetId);
            if (exact != null && isControllerInputDevice(exact) && deviceHasVibrator(exact)) {
                return exact;
            }
        }
        if (targetName != null && !targetName.isEmpty()) {
            int[] ids = InputDevice.getDeviceIds();
            if (ids != null) {
                for (int id : ids) {
                    InputDevice dev = InputDevice.getDevice(id);
                    if (dev != null && isControllerInputDevice(dev) && deviceHasVibrator(dev)
                            && targetName.equals(dev.getName())) {
                        return dev;
                    }
                }
            }
        }
        return null;
    }

    private static InputDevice resolveControllerForAuto(int lastGamepadId) {
        if (lastGamepadId > 0) {
            InputDevice last = InputDevice.getDevice(lastGamepadId);
            if (last != null && isControllerInputDevice(last) && deviceHasVibrator(last)) {
                return last;
            }
        }
        int[] ids = InputDevice.getDeviceIds();
        if (ids != null) {
            for (int id : ids) {
                InputDevice dev = InputDevice.getDevice(id);
                if (dev != null && isControllerInputDevice(dev) && deviceHasVibrator(dev)) {
                    return dev;
                }
            }
        }
        return null;
    }

    public static String listVibrationDevices(Activity activity) {
        StringBuilder sb = new StringBuilder();
        try {
            int[] ids = InputDevice.getDeviceIds();
            if (ids != null) {
                for (int id : ids) {
                    InputDevice dev = InputDevice.getDevice(id);
                    if (dev == null || !isControllerInputDevice(dev) || !deviceHasVibrator(dev)) {
                        continue;
                    }
                    String name = dev.getName();
                    if (name == null || name.isEmpty()) {
                        name = "Controller " + id;
                    }
                    name = name.replace('\n', ' ').replace('\t', ' ').trim();
                    if (sb.length() > 0) sb.append('\n');
                    sb.append(id).append('\t').append(name);
                }
            }
        } catch (Throwable e) {
            Log.w(TAG, "listVibrationDevices failed", e);
        }
        return sb.toString();
    }

    private static void vibrateInputDevice(InputDevice dev, long durationMs, int amplitude) {
        if (dev == null) return;
        int amp = Math.max(1, Math.min(255, amplitude));
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                VibratorManager vm = dev.getVibratorManager();
                int[] ids = (vm != null) ? vm.getVibratorIds() : null;
                if (ids != null && ids.length > 0) {
                    VibrationEffect effect = VibrationEffect.createOneShot(durationMs, amp);
                    vm.vibrate(CombinedVibration.createParallel(effect));
                    return;
                }
            }
            Vibrator v = dev.getVibrator();
            if (v != null && v.hasVibrator()) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    v.vibrate(VibrationEffect.createOneShot(durationMs, amp));
                } else {
                    v.vibrate(durationMs);
                }
            }
        } catch (Throwable e) {
            Log.w(TAG, "vibrateInputDevice failed for " + dev.getName(), e);
        }
    }

    private static void cancelInputDevice(InputDevice dev) {
        if (dev == null) return;
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                VibratorManager vm = dev.getVibratorManager();
                if (vm != null) vm.cancel();
            }
            Vibrator v = dev.getVibrator();
            if (v != null) v.cancel();
        } catch (Throwable ignored) {}
    }

    public static void vibrateTarget(Activity activity, int targetId, String targetName,
                                     int lastGamepadId, int effectId, int durationMs, int amplitude) {
        if (activity == null) return;
        try {
            InputDevice pad = null;
            if (targetId == 0) {
                pad = null; // Explicitly forced to phone
            } else if (targetId > 0) {
                pad = findControllerByIdOrName(targetId, targetName);
                if (pad == null) {
                    pad = resolveControllerForAuto(lastGamepadId);
                }
            } else {
                // Auto: prefer active/connected vibrating controller, else phone
                pad = resolveControllerForAuto(lastGamepadId);
            }

            if (pad != null) {
                if (sLastVibDeviceId != pad.getId()) {
                    cancelVibration(activity);
                }
                sLastVibDeviceId = pad.getId();
                vibrateInputDevice(pad, durationMs, amplitude);
                return;
            }

            // Phone vibrator
            if (sLastVibDeviceId > 0) {
                cancelVibration(activity);
            }
            sLastVibDeviceId = 0;
            Vibrator pv = getPhoneVibrator(activity);
            if (pv == null) return;
            if (effectId >= 0 && Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                try {
                    pv.vibrate(VibrationEffect.createPredefined(effectId));
                    return;
                } catch (Exception ignored) {}
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                pv.vibrate(VibrationEffect.createOneShot(durationMs, Math.max(1, Math.min(255, amplitude))));
            } else {
                pv.vibrate(durationMs);
            }
        } catch (Throwable e) {
            Log.w(TAG, "vibrateTarget failed", e);
        }
    }

    public static void cancelVibration(Activity activity) {
        if (activity == null) return;
        try {
            if (sLastVibDeviceId > 0) {
                InputDevice dev = InputDevice.getDevice(sLastVibDeviceId);
                if (dev != null) cancelInputDevice(dev);
            }
            int[] ids = InputDevice.getDeviceIds();
            if (ids != null) {
                for (int id : ids) {
                    InputDevice dev = InputDevice.getDevice(id);
                    if (dev != null && isControllerInputDevice(dev) && deviceHasVibrator(dev)) {
                        cancelInputDevice(dev);
                    }
                }
            }
            Vibrator pv = getPhoneVibrator(activity);
            if (pv != null) pv.cancel();
            sLastVibDeviceId = -1;
        } catch (Throwable ignored) {}
    }

    public static int getContentLeftOffset(Activity activity) {
        // Return cached UI-thread metrics only; never touch View hierarchy from native thread.
        return sWindowLeftPx;
    }

    public static int getContentWidthPx(Activity activity) {
        return sWindowWidthPx;
    }

    public static int getBatteryTempTenths(Activity activity) {
        if (activity == null) return Integer.MIN_VALUE;
        try {
            android.content.IntentFilter filter = new android.content.IntentFilter(android.content.Intent.ACTION_BATTERY_CHANGED);
            android.content.Intent status = activity.registerReceiver(null, filter);
            if (status != null) {
                return status.getIntExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
            }
        } catch (Throwable ignored) {}
        return Integer.MIN_VALUE;
    }

    // Returns {tempTenths, levelPct (0..100 or -1), isCharging (0 or 1)} in one sticky read.
    public static int[] getBatteryInfo(Activity activity) {
        int[] out = new int[] { Integer.MIN_VALUE, -1, 0 };
        if (activity == null) return out;
        try {
            android.content.IntentFilter filter = new android.content.IntentFilter(android.content.Intent.ACTION_BATTERY_CHANGED);
            android.content.Intent status = activity.registerReceiver(null, filter);
            if (status != null) {
                out[0] = status.getIntExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
                int level = status.getIntExtra(android.os.BatteryManager.EXTRA_LEVEL, -1);
                int scale = status.getIntExtra(android.os.BatteryManager.EXTRA_SCALE, -1);
                if (level >= 0 && scale > 0) {
                    out[1] = Math.max(0, Math.min(100, Math.round((level * 100.0f) / scale)));
                }
                int st = status.getIntExtra(android.os.BatteryManager.EXTRA_STATUS, -1);
                if (st == android.os.BatteryManager.BATTERY_STATUS_CHARGING ||
                    st == android.os.BatteryManager.BATTERY_STATUS_FULL) {
                    out[2] = 1;
                }
            }
        } catch (Throwable ignored) {}
        return out;
    }

    public static float getCpuTempFallback(Activity activity) {
        if (activity == null || Build.VERSION.SDK_INT < Build.VERSION_CODES.N) return -1000.0f;
        try {
            android.os.HardwarePropertiesManager hpm =
                    (android.os.HardwarePropertiesManager) activity.getSystemService(Context.HARDWARE_PROPERTIES_SERVICE);
            if (hpm != null) {
                float[] temps = hpm.getDeviceTemperatures(
                        android.os.HardwarePropertiesManager.DEVICE_TEMPERATURE_CPU,
                        android.os.HardwarePropertiesManager.TEMPERATURE_CURRENT);
                if (temps != null && temps.length > 0) {
                    float best = -1000.0f;
                    for (float t : temps) {
                        if (!Float.isNaN(t) && t >= 5.0f && t <= 130.0f && t > best) {
                            best = t;
                        }
                    }
                    return best;
                }
            }
        } catch (Throwable ignored) {}
        return -1000.0f;
    }

    public static boolean hasGamepadConnected(Activity activity) {
        try {
            int[] ids = InputDevice.getDeviceIds();
            if (ids == null) return false;
            for (int id : ids) {
                InputDevice dev = InputDevice.getDevice(id);
                if (isControllerInputDevice(dev)) {
                    return true;
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "hasGamepadConnected check failed", e);
        }
        return false;
    }

    private static void updateWindowMetrics(View view) {
        if (view == null) return;
        int[] loc = new int[2];
        view.getLocationOnScreen(loc);
        sWindowLeftPx = loc[0];
        sWindowWidthPx = view.getWidth();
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
                    final android.view.View contentView = window.findViewById(android.R.id.content);
                    final android.view.View metricView = (contentView != null) ? contentView : decorView;
                    if (!sLayoutListenerAttached) {
                        sLayoutListenerAttached = true;
                        metricView.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> updateWindowMetrics(v));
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
                    metricView.post(() -> updateWindowMetrics(metricView));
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
