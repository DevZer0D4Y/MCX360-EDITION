package com.devz.mc360;

import android.Manifest;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.system.Os;
import android.util.Log;
import android.widget.Toast;

import java.io.File;

import org.libsdl.app.SDLActivity;

/**
 * Entry activity for the recompiled Minecraft: Xbox 360 Edition.
 *
 * SDL3 is linked statically into librexruntime.so, so there is no libSDL3.so.
 * librexruntime.so must still be loaded through System.loadLibrary (not just
 * as libmain.so's DT_NEEDED): Java resolves SDL's native methods and calls
 * JNI_OnLoad only for libraries it loaded itself. The last entry is the one
 * whose SDL_main runs. librexgpu-xenos.so is dlopen'd by the runtime.
 *
 * Game files: Internal storage/MCX360/game and /tu. A plain folder any file
 * manager can write to; files a file manager puts into Android/data/<package>
 * belong to that file manager and this app gets "permission denied" on them.
 * Reading a shared folder needs "All files access" (Android 11+) or the
 * storage permissions (older). Until it is granted the app keeps using its
 * own Android/data folder. The folder is handed to the native side through
 * MCX360_DATA_DIR, which it reads once at startup: granting the permission
 * restarts the app.
 */
public class MC360Activity extends SDLActivity {
    private static final String TAG = "MC360";
    private static final int REQUEST_STORAGE = 360;

    @Override
    protected String[] getLibraries() {
        return new String[] { "rexruntime", "main" };
    }

    // Panel on the second display of dual-screen handhelds (none on phones).
    private BottomScreen bottomScreen;
    private boolean storageAsked;
    private boolean sharedFolderInUse;

    static File sharedFolder() {
        return new File(Environment.getExternalStorageDirectory(), "MCX360");
    }

    private boolean hasStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED
            && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    /** Before the native side starts: use Internal storage/MCX360 if we may. */
    private void chooseDataFolder() {
        if (!hasStorageAccess()) return;
        File dir = sharedFolder();
        new File(dir, "game").mkdirs();
        new File(dir, "tu").mkdirs();
        try {
            Os.setenv("MCX360_DATA_DIR", dir.getAbsolutePath(), true);
            sharedFolderInUse = true;
            Log.i(TAG, "data folder " + dir);
        } catch (Exception e) {
            Log.w(TAG, "cannot set MCX360_DATA_DIR", e);
        }
    }

    private void askForStorageAccess() {
        storageAsked = true;
        Toast.makeText(this,
            "Allow file access so the game can read Internal storage/MCX360",
            Toast.LENGTH_LONG).show();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (Exception e) {
                try {
                    startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                } catch (Exception e2) {
                    Log.w(TAG, "no settings screen for all files access", e2);
                }
            }
        } else {
            requestPermissions(new String[] {
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE }, REQUEST_STORAGE);
        }
    }

    /** The native side reads the data folder once, so start over. */
    private void restartApp() {
        // The native side already started with the app-private folder; start
        // over in a fresh process so it picks up Internal storage/MCX360.
        Intent restart = new Intent(this, RestartActivity.class);
        restart.putExtra(RestartActivity.EXTRA_PID, android.os.Process.myPid());
        restart.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(restart);
    }

    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        // The game is landscape only: SDL would otherwise unlock rotation
        // (FULL_USER) for a resizable window and show it small in portrait.
        super.setOrientationBis(w, h, resizable, "LandscapeLeft LandscapeRight");
    }

    /**
     * Logs go to Download/MCX360-logs: a folder every file manager shows (on
     * Android 11+ Android/data is hidden), so players can always send them.
     * Holds Android's own log for the app, the game log, and startup.txt, a
     * line per startup step so even a crash before any log names its step.
     */
    private static File logsDir;

    static File logsDir(android.content.Context c) {
        if (logsDir != null) return logsDir;
        File dir = new File(Environment.getExternalStoragePublicDirectory(
                Environment.DIRECTORY_DOWNLOADS), "MCX360-logs");
        if (!dir.mkdirs() && !dir.isDirectory()) {
            File priv = c.getExternalFilesDir(null);
            dir = new File(priv != null ? priv : c.getFilesDir(), "userdata/logs");
            dir.mkdirs();
        }
        logsDir = dir;
        return dir;
    }

    // Startup status, also drawn over the game for the first minute so a
    // player can read it even when no log file can be written.
    private static final StringBuilder statusText = new StringBuilder();
    private static android.widget.TextView statusView;

    static void breadcrumb(android.content.Context c, String step) {
        Log.i(TAG, "step: " + step);
        String line = new java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.US)
                .format(new java.util.Date()) + "  " + step;
        try (java.io.FileWriter w = new java.io.FileWriter(new File(logsDir(c), "startup.txt"), true)) {
            w.write(line + "\n");
        } catch (Exception e) {
            line += "   [log file NOT written: " + e.getMessage() + "]";
        }
        synchronized (statusText) {
            statusText.append(line).append('\n');
        }
        final android.widget.TextView v = statusView;
        if (v != null) v.post(() -> {
            synchronized (statusText) { v.setText(statusText.toString()); }
        });
    }

    private void showStatusOverlay() {
        if (mLayout == null) return;
        android.widget.TextView v = new android.widget.TextView(this);
        v.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 11);
        v.setTextColor(0xFFFFFFFF);
        v.setBackgroundColor(0xAA000000);
        v.setPadding(16, 8, 16, 8);
        synchronized (statusText) { v.setText(statusText.toString()); }
        mLayout.addView(v, new android.widget.RelativeLayout.LayoutParams(
                android.view.ViewGroup.LayoutParams.WRAP_CONTENT,
                android.view.ViewGroup.LayoutParams.WRAP_CONTENT));
        statusView = v;
        final android.os.Handler h = new android.os.Handler(android.os.Looper.getMainLooper());
        for (int t = 5; t <= 60; t += 5) {
            final int secs = t;
            h.postDelayed(() -> breadcrumb(this, "alive " + secs + " s"), t * 1000L);
        }
        h.postDelayed(() -> { v.setVisibility(android.view.View.GONE); statusView = null; },
                65000L);
    }

    private void startAndroidLog() {
        File logs = logsDir(this);
        rotate(new File(logs, "startup.txt"), new File(logs, "startup_previous.txt"));
        rotate(new File(logs, "android_log.txt"), new File(logs, "android_log_previous.txt"));
        rotate(new File(logs, "mc360.log"), new File(logs, "mc360_previous.log"));
        breadcrumb(this, "start: Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT
                + "), " + Build.MANUFACTURER + " " + Build.MODEL + ", " + Build.HARDWARE
                + ", storage access " + hasStorageAccess() + ", data folder "
                + (sharedFolderInUse ? sharedFolder() : "app-private"));
        stopOldLogcat();
        try {
            Runtime.getRuntime().exec(new String[] {
                "logcat", "-v", "time", "-r", "8192", "-n", "1", "-f",
                new File(logs, "android_log.txt").getAbsolutePath()});
        } catch (Exception e) {
            breadcrumb(this, "logcat failed: " + e);
        }
        final Thread.UncaughtExceptionHandler previous = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            java.io.StringWriter sw = new java.io.StringWriter();
            error.printStackTrace(new java.io.PrintWriter(sw));
            breadcrumb(this, "JAVA CRASH in " + thread.getName() + ": " + sw);
            if (previous != null) previous.uncaughtException(thread, error);
        });
    }

    /** A logcat left running by a run that crashed would keep writing. */
    private static void stopOldLogcat() {
        try {
            Process ps = Runtime.getRuntime().exec(new String[] {"ps", "-A", "-o", "PID=,NAME="});
            java.io.BufferedReader r = new java.io.BufferedReader(
                    new java.io.InputStreamReader(ps.getInputStream()));
            String line;
            while ((line = r.readLine()) != null) {
                String[] f = line.trim().split("\\s+");
                if (f.length == 2 && f[1].equals("logcat")) {
                    android.os.Process.killProcess(Integer.parseInt(f[0]));
                }
            }
        } catch (Exception ignored) {
        }
    }

    private static void rotate(File current, File previous) {
        if (current.exists()) {
            previous.delete();
            current.renameTo(previous);
        }
    }

    @Override
    protected String[] getArguments() {
        // The game log next to Android's, in Download/MCX360-logs.
        return new String[] {"--log_file=" + new File(logsDir(this), "mc360.log").getAbsolutePath()};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        chooseDataFolder();
        startAndroidLog();
        super.onCreate(savedInstanceState);
        breadcrumb(this, "activity created (native libraries loaded)");
        breadcrumb(this, "logs: " + logsDir(this));
        showStatusOverlay();
        if (!sharedFolderInUse) askForStorageAccess();
        bottomScreen = new BottomScreen(this);
        if (getIntent() != null && getIntent().getBooleanExtra("mc360_panel_inline", false)) {
            bottomScreen.showInline();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        breadcrumb(this, "resumed (on screen)");
        if (storageAsked && !sharedFolderInUse && hasStorageAccess()) restartApp();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions,
                                           int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQUEST_STORAGE && !sharedFolderInUse && hasStorageAccess()) {
            restartApp();
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (bottomScreen != null) bottomScreen.start();
    }

    @Override
    protected void onStop() {
        if (bottomScreen != null) bottomScreen.stop();
        super.onStop();
    }
}
