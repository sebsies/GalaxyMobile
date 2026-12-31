package com.galaxy.installer;

import android.app.Activity;
import android.app.DownloadManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;

public class AppUpdater {
    private static final String TAG = "AppUpdater";
    public static final String VERSION_JSON_URL =
            "https://github.com/sebsies/GalaxyMobile/releases/latest/download/version.json";
    private static final String PREFS_NAME = "galaxy_updater";
    private static final String KEY_DOWNLOAD_ID = "download_id";
    private static final String KEY_APK_URL = "apk_url";
    private static final String KEY_APK_SHA256 = "apk_sha256";
    private static final String KEY_APK_SIZE = "apk_size";
    private static final String KEY_VER_CODE = "ver_code";
    private static final String KEY_VER_NAME = "ver_name";
    private static final String KEY_CHANGELOG = "changelog";
    private static final String KEY_VERIFIED = "verified";
    private static final String APK_FILE_NAME = "galaxymobile_update.apk";

    // State codes shared with native UI
    public static final int STATE_IDLE = 0;
    public static final int STATE_CHECKING = 1;
    public static final int STATE_UP_TO_DATE = 2;
    public static final int STATE_AVAILABLE = 3;
    public static final int STATE_DOWNLOADING = 4;
    public static final int STATE_VERIFYING = 5;
    public static final int STATE_READY = 6;
    public static final int STATE_INSTALLING = 7;
    public static final int STATE_ERROR = 8;

    private static volatile boolean sInitialized = false;
    private static volatile int sState = STATE_IDLE;
    private static volatile int sPercent = 0;
    private static volatile int sRemoteCode = 0;
    private static volatile String sRemoteName = "";
    private static volatile String sChangelog = "";
    private static volatile String sMessage = "";
    private static volatile String sApkUrl = "";
    private static volatile String sExpectedSha256 = "";
    private static volatile long sExpectedSize = 0;
    private static volatile long sDownloadId = -1;
    private static volatile long sBytesDone = 0;
    private static volatile long sBytesTotal = 0;
    private static volatile long sLastPollMs = 0;
    private static BroadcastReceiver sDownloadReceiver = null;
    private static Context sAppCtx = null;

    public static String actionInstallStatus(Context ctx) {
        return ctx.getPackageName() + ".ACTION_INSTALL_STATUS";
    }

    private static String sanitize(String s) {
        if (s == null) return "";
        return s.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ').trim();
    }

    private static File getUpdateApkFile(Context ctx) {
        File dir = ctx.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
        if (dir == null) {
            dir = ctx.getCacheDir();
        }
        if (dir != null && !dir.exists()) {
            dir.mkdirs();
        }
        return new File(dir, APK_FILE_NAME);
    }

    private static int getLocalVersionCode(Context ctx) {
        try {
            PackageInfo pi = ctx.getPackageManager().getPackageInfo(ctx.getPackageName(), 0);
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                return (int) pi.getLongVersionCode();
            }
            return pi.versionCode;
        } catch (Throwable t) {
            return 0;
        }
    }

    private static void saveState(Context ctx, boolean verified) {
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        sp.edit()
                .putLong(KEY_DOWNLOAD_ID, sDownloadId)
                .putString(KEY_APK_URL, sApkUrl)
                .putString(KEY_APK_SHA256, sExpectedSha256)
                .putLong(KEY_APK_SIZE, sExpectedSize)
                .putInt(KEY_VER_CODE, sRemoteCode)
                .putString(KEY_VER_NAME, sRemoteName)
                .putString(KEY_CHANGELOG, sChangelog)
                .putBoolean(KEY_VERIFIED, verified)
                .apply();
    }

    private static void clearSavedState(Context ctx) {
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        sp.edit().clear().apply();
        sDownloadId = -1;
        sExpectedSha256 = "";
        sVerifiedReset();
    }

    private static void sVerifiedReset() {
        sBytesDone = 0;
        sBytesTotal = 0;
        sPercent = 0;
    }

    public static synchronized void init(Activity activity) {
        if (activity == null) return;
        Context ctx = activity.getApplicationContext();
        sAppCtx = ctx;
        if (sInitialized) {
            pollDownloadProgress(ctx);
            return;
        }
        sInitialized = true;

        // Restore any in-progress background download or ready-to-install APK
        SharedPreferences sp = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
        long savedId = sp.getLong(KEY_DOWNLOAD_ID, -1);
        int savedCode = sp.getInt(KEY_VER_CODE, 0);
        int localCode = getLocalVersionCode(ctx);
        if (savedCode > 0 && savedCode <= localCode) {
            // Already updated to this version or newer; clean up leftover APK
            cleanupAfterSuccess(ctx);
        } else {
            sDownloadId = savedId;
            sApkUrl = sp.getString(KEY_APK_URL, "");
            sExpectedSha256 = sp.getString(KEY_APK_SHA256, "");
            sExpectedSize = sp.getLong(KEY_APK_SIZE, 0);
            sRemoteCode = savedCode;
            sRemoteName = sp.getString(KEY_VER_NAME, "");
            sChangelog = sp.getString(KEY_CHANGELOG, "");
            boolean verified = sp.getBoolean(KEY_VERIFIED, false);
            File apk = getUpdateApkFile(ctx);
            if (verified && savedCode > localCode && apk.exists() && apk.length() > 0) {
                sState = STATE_READY;
                sPercent = 100;
                sBytesDone = apk.length();
                sBytesTotal = apk.length();
                sMessage = "Ready to install";
            } else if (savedId >= 0) {
                sState = STATE_DOWNLOADING;
                pollDownloadProgress(ctx);
            }
        }

        // Register dynamic DownloadManager completion receiver (Android 14+ requires explicit flag)
        sDownloadReceiver = new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent intent) {
                if (intent == null) return;
                if (!DownloadManager.ACTION_DOWNLOAD_COMPLETE.equals(intent.getAction())) return;
                long id = intent.getLongExtra(DownloadManager.EXTRA_DOWNLOAD_ID, -1);
                if (id >= 0 && id == sDownloadId) {
                    Log.i(TAG, "Background download complete (id=" + id + ")");
                    verifyDownloadedApkAsync(c.getApplicationContext());
                }
            }
        };
        IntentFilter dlFilter = new IntentFilter(DownloadManager.ACTION_DOWNLOAD_COMPLETE);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            ctx.registerReceiver(sDownloadReceiver, dlFilter, Context.RECEIVER_EXPORTED);
        } else {
            ctx.registerReceiver(sDownloadReceiver, dlFilter);
        }
    }

    public static void checkForUpdate(Activity activity) {
        if (activity == null) return;
        init(activity);
        if (sState == STATE_CHECKING || sState == STATE_DOWNLOADING || sState == STATE_VERIFYING || sState == STATE_INSTALLING) {
            return;
        }
        final Context ctx = activity.getApplicationContext();
        sState = STATE_CHECKING;
        sPercent = 0;
        sMessage = "Checking for updates...";

        new Thread(() -> {
            HttpURLConnection conn = null;
            try {
                URL url = new URL(VERSION_JSON_URL);
                conn = (HttpURLConnection) url.openConnection();
                conn.setInstanceFollowRedirects(true);
                conn.setConnectTimeout(10000);
                conn.setReadTimeout(12000);
                conn.setUseCaches(false);
                conn.setRequestProperty("User-Agent", "GalaxyMobile-Updater");
                conn.setRequestProperty("Cache-Control", "no-cache");
                int code = conn.getResponseCode();
                if (code < 200 || code >= 300) {
                    sState = STATE_ERROR;
                    sMessage = (code == 404) ? "No release manifest published yet" : ("Server error (" + code + ")");
                    return;
                }
                BufferedReader br = new BufferedReader(new InputStreamReader(conn.getInputStream(), StandardCharsets.UTF_8));
                StringBuilder sb = new StringBuilder();
                String line;
                while ((line = br.readLine()) != null) {
                    sb.append(line).append('\n');
                }
                br.close();

                JSONObject root = new JSONObject(sb.toString());
                int remoteCode = root.optInt("versionCode", 0);
                String remoteName = root.optString("versionName", "");
                String changelog = root.optString("changelog", "");
                boolean isPlus = ctx.getPackageName().contains("plus");
                JSONObject flavor = root.optJSONObject(isPlus ? "plus" : "vanilla");
                if (flavor == null) {
                    sState = STATE_ERROR;
                    sMessage = "Missing APK entry in version.json";
                    return;
                }
                String apkUrl = flavor.optString("url", "");
                long apkSize = flavor.optLong("size", 0);
                String apkSha = flavor.optString("sha256", "");
                if (apkUrl.isEmpty()) {
                    sState = STATE_ERROR;
                    sMessage = "Missing download URL in version.json";
                    return;
                }

                sRemoteCode = remoteCode;
                sRemoteName = sanitize(remoteName);
                sChangelog = sanitize(changelog);
                sApkUrl = apkUrl;
                sExpectedSize = apkSize;
                sExpectedSha256 = apkSha.trim().toLowerCase();
                sBytesDone = 0;
                sBytesTotal = apkSize;

                int localCode = getLocalVersionCode(ctx);
                if (remoteCode > localCode) {
                    File existing = getUpdateApkFile(ctx);
                    SharedPreferences sp = ctx.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE);
                    if (sp.getBoolean(KEY_VERIFIED, false) && sp.getInt(KEY_VER_CODE, 0) == remoteCode && existing.exists()) {
                        sState = STATE_READY;
                        sPercent = 100;
                        sMessage = "Ready to install";
                    } else {
                        sState = STATE_AVAILABLE;
                        sPercent = 0;
                        sMessage = "Update available";
                    }
                    saveState(ctx, sState == STATE_READY);
                } else {
                    sState = STATE_UP_TO_DATE;
                    sPercent = 0;
                    sMessage = "You're up to date";
                }
            } catch (Throwable t) {
                Log.w(TAG, "Update check failed", t);
                sState = STATE_ERROR;
                sMessage = "Could not check for updates";
            } finally {
                if (conn != null) conn.disconnect();
            }
        }, "GalaxyUpdateCheck").start();
    }

    public static void startDownload(Activity activity) {
        if (activity == null) return;
        init(activity);
        if (sApkUrl == null || sApkUrl.isEmpty()) {
            checkForUpdate(activity);
            return;
        }
        if (sState == STATE_DOWNLOADING || sState == STATE_VERIFYING || sState == STATE_INSTALLING) {
            return;
        }
        Context ctx = activity.getApplicationContext();
        try {
            File apk = getUpdateApkFile(ctx);
            if (apk.exists()) apk.delete();

            DownloadManager dm = (DownloadManager) ctx.getSystemService(Context.DOWNLOAD_SERVICE);
            if (dm == null) {
                sState = STATE_ERROR;
                sMessage = "DownloadManager unavailable";
                return;
            }
            if (sDownloadId >= 0) {
                try { dm.remove(sDownloadId); } catch (Throwable ignored) {}
            }

            boolean isPlus = ctx.getPackageName().contains("plus");
            String title = (isPlus ? "GalaxyMobile+ " : "GalaxyMobile ") + (sRemoteName.isEmpty() ? "Update" : ("v" + sRemoteName));
            DownloadManager.Request req = new DownloadManager.Request(Uri.parse(sApkUrl))
                    .setTitle(title)
                    .setDescription("Downloading update in the background...")
                    .setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED)
                    .setDestinationInExternalFilesDir(ctx, Environment.DIRECTORY_DOWNLOADS, APK_FILE_NAME)
                    .setAllowedOverMetered(true)
                    .setAllowedOverRoaming(false);

            sDownloadId = dm.enqueue(req);
            sState = STATE_DOWNLOADING;
            sPercent = 0;
            sBytesDone = 0;
            sBytesTotal = sExpectedSize;
            sMessage = "Downloading in background...";
            saveState(ctx, false);
            Log.i(TAG, "Enqueued background APK download id=" + sDownloadId + " url=" + sApkUrl);
        } catch (Throwable t) {
            Log.e(TAG, "startDownload failed", t);
            sState = STATE_ERROR;
            sMessage = "Failed to start download";
        }
    }

    public static void cancelDownload(Activity activity) {
        if (activity == null) return;
        Context ctx = activity.getApplicationContext();
        if (sDownloadId >= 0) {
            try {
                DownloadManager dm = (DownloadManager) ctx.getSystemService(Context.DOWNLOAD_SERVICE);
                if (dm != null) dm.remove(sDownloadId);
            } catch (Throwable ignored) {}
            sDownloadId = -1;
        }
        File apk = getUpdateApkFile(ctx);
        if (apk.exists()) apk.delete();
        saveState(ctx, false);
        sBytesDone = 0;
        sPercent = 0;
        sState = (sRemoteCode > getLocalVersionCode(ctx)) ? STATE_AVAILABLE : STATE_IDLE;
        sMessage = (sState == STATE_AVAILABLE) ? "Download cancelled" : "";
    }

    private static void pollDownloadProgress(Context ctx) {
        if (sState != STATE_DOWNLOADING || sDownloadId < 0) return;
        long now = System.currentTimeMillis();
        if (now - sLastPollMs < 250) return;
        sLastPollMs = now;
        try {
            DownloadManager dm = (DownloadManager) ctx.getSystemService(Context.DOWNLOAD_SERVICE);
            if (dm == null) return;
            DownloadManager.Query q = new DownloadManager.Query().setFilterById(sDownloadId);
            Cursor c = dm.query(q);
            if (c == null) return;
            try {
                if (!c.moveToFirst()) {
                    sState = STATE_ERROR;
                    sMessage = "Download was removed";
                    sDownloadId = -1;
                    saveState(ctx, false);
                    return;
                }
                int statusIdx = c.getColumnIndex(DownloadManager.COLUMN_STATUS);
                int doneIdx = c.getColumnIndex(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR);
                int totalIdx = c.getColumnIndex(DownloadManager.COLUMN_TOTAL_SIZE_BYTES);
                int status = (statusIdx >= 0) ? c.getInt(statusIdx) : 0;
                long done = (doneIdx >= 0) ? c.getLong(doneIdx) : 0;
                long total = (totalIdx >= 0) ? c.getLong(totalIdx) : 0;
                if (total <= 0) total = sExpectedSize;
                sBytesDone = Math.max(0, done);
                sBytesTotal = Math.max(0, total);
                if (total > 0) {
                    sPercent = (int) Math.max(0, Math.min(99, (done * 100L) / total));
                }
                if (status == DownloadManager.STATUS_SUCCESSFUL) {
                    verifyDownloadedApkAsync(ctx);
                } else if (status == DownloadManager.STATUS_FAILED) {
                    sState = STATE_ERROR;
                    sMessage = "Download failed - tap Check to retry";
                    sDownloadId = -1;
                    saveState(ctx, false);
                } else if (status == DownloadManager.STATUS_PAUSED) {
                    sMessage = "Paused (waiting for network)...";
                } else {
                    sMessage = "Downloading in background...";
                }
            } finally {
                c.close();
            }
        } catch (Throwable t) {
            Log.w(TAG, "pollDownloadProgress failed", t);
        }
    }

    private static void verifyDownloadedApkAsync(final Context ctx) {
        if (sState == STATE_VERIFYING || sState == STATE_READY || sState == STATE_INSTALLING) return;
        sState = STATE_VERIFYING;
        sPercent = 100;
        sMessage = "Verifying update...";
        new Thread(() -> {
            try {
                File apk = getUpdateApkFile(ctx);
                if (!apk.exists() || apk.length() <= 0) {
                    sState = STATE_ERROR;
                    sMessage = "Downloaded APK file missing";
                    saveState(ctx, false);
                    return;
                }

                // 1. Strict SHA-256 verification when manifest provides a checksum
                if (sExpectedSha256 != null && !sExpectedSha256.isEmpty()) {
                    MessageDigest md = MessageDigest.getInstance("SHA-256");
                    FileInputStream fis = new FileInputStream(apk);
                    byte[] buf = new byte[65536];
                    int n;
                    while ((n = fis.read(buf)) != -1) {
                        md.update(buf, 0, n);
                    }
                    fis.close();
                    byte[] hash = md.digest();
                    StringBuilder hex = new StringBuilder(hash.length * 2);
                    for (byte b : hash) {
                        hex.append(String.format("%02x", b & 0xff));
                    }
                    if (!hex.toString().equalsIgnoreCase(sExpectedSha256)) {
                        Log.e(TAG, "SHA-256 mismatch! expected=" + sExpectedSha256 + " actual=" + hex);
                        apk.delete();
                        sState = STATE_ERROR;
                        sMessage = "Checksum mismatch - download rejected";
                        sDownloadId = -1;
                        saveState(ctx, false);
                        return;
                    }
                }

                // 2. Verify APK package name matches this app flavor (Vanilla vs Plus)
                PackageManager pm = ctx.getPackageManager();
                PackageInfo archive = pm.getPackageArchiveInfo(apk.getAbsolutePath(), 0);
                if (archive == null || !ctx.getPackageName().equals(archive.packageName)) {
                    apk.delete();
                    sState = STATE_ERROR;
                    sMessage = "Downloaded APK does not match this app";
                    sDownloadId = -1;
                    saveState(ctx, false);
                    return;
                }

                sBytesDone = apk.length();
                sBytesTotal = apk.length();
                sPercent = 100;
                sState = STATE_READY;
                sMessage = "Verified - ready to install";
                saveState(ctx, true);
                Log.i(TAG, "Update APK verified successfully: " + apk.getAbsolutePath());
            } catch (Throwable t) {
                Log.e(TAG, "verifyDownloadedApkAsync failed", t);
                sState = STATE_ERROR;
                sMessage = "Verification failed";
                saveState(ctx, false);
            }
        }, "GalaxyUpdateVerify").start();
    }

    public static void installUpdate(Activity activity) {
        if (activity == null) return;
        init(activity);
        final Context ctx = activity.getApplicationContext();
        final File apk = getUpdateApkFile(ctx);
        if (!apk.exists() || apk.length() <= 0) {
            sState = STATE_ERROR;
            sMessage = "Update file missing - download again";
            saveState(ctx, false);
            return;
        }

        // One-time unknown-apps permission check
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            if (!ctx.getPackageManager().canRequestPackageInstalls()) {
                try {
                    Intent perm = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                            Uri.parse("package:" + ctx.getPackageName()));
                    perm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                    activity.startActivity(perm);
                    sMessage = "Allow installs, then tap Install";
                } catch (Throwable t) {
                    sState = STATE_ERROR;
                    sMessage = "Enable 'Install unknown apps' in Settings";
                }
                return;
            }
        }

        sState = STATE_INSTALLING;
        sMessage = "Preparing installer...";
        new Thread(() -> {
            PackageInstaller.Session session = null;
            try {
                PackageInstaller pi = ctx.getPackageManager().getPackageInstaller();
                PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(
                        PackageInstaller.SessionParams.MODE_FULL_INSTALL);
                params.setAppPackageName(ctx.getPackageName());
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_NOT_REQUIRED);
                }
                int sessionId = pi.createSession(params);
                session = pi.openSession(sessionId);

                FileInputStream in = new FileInputStream(apk);
                OutputStream out = session.openWrite("galaxymobile_update", 0, apk.length());
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) != -1) {
                    out.write(buf, 0, n);
                }
                session.fsync(out);
                out.close();
                in.close();

                Intent cbIntent = new Intent(ctx, UpdateStatusReceiver.class);
                cbIntent.setAction(actionInstallStatus(ctx));
                int piFlags = PendingIntent.FLAG_UPDATE_CURRENT;
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    piFlags |= PendingIntent.FLAG_MUTABLE;
                }
                PendingIntent piCallback = PendingIntent.getBroadcast(ctx, sessionId, cbIntent, piFlags);
                session.commit(piCallback.getIntentSender());
                session.close();
                session = null;
                sMessage = "Confirm update popup...";
            } catch (Throwable t) {
                Log.e(TAG, "PackageInstaller commit failed", t);
                if (session != null) {
                    try { session.abandon(); } catch (Throwable ignored) {}
                    try { session.close(); } catch (Throwable ignored) {}
                }
                sState = STATE_ERROR;
                sMessage = "Could not start installer";
            }
        }, "GalaxyUpdateInstall").start();
    }

    static void onInstallPromptShown() {
        sState = STATE_INSTALLING;
        sMessage = "Tap Update to finish installing";
    }

    static void onInstallCancelled() {
        sState = STATE_READY;
        sMessage = "Install cancelled - tap Install to retry";
    }

    static void onInstallError(String message) {
        sState = STATE_ERROR;
        sMessage = (message != null && !message.isEmpty()) ? message : "Install failed";
    }

    static void cleanupAfterSuccess(Context ctx) {
        if (ctx != null) {
            try {
                File apk = getUpdateApkFile(ctx);
                if (apk.exists()) apk.delete();
            } catch (Throwable ignored) {}
            clearSavedState(ctx);
        }
        sState = STATE_UP_TO_DATE;
        sMessage = "Updated!";
    }

    public static String getStatus(Activity activity) {
        if (activity != null) {
            Context ctx = activity.getApplicationContext();
            if (!sInitialized) init(activity);
            if (sState == STATE_DOWNLOADING) {
                pollDownloadProgress(ctx);
            }
        }
        return sState + "\t"
                + sPercent + "\t"
                + sRemoteCode + "\t"
                + sanitize(sRemoteName) + "\t"
                + sBytesDone + "\t"
                + sBytesTotal + "\t"
                + sanitize(sMessage) + "\t"
                + sanitize(sChangelog);
    }
}
