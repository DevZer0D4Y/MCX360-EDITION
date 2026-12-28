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

    /** The game's log, next to the game files: MCX360/logs. */
    private File logsDir() {
        File base = getFilesDir();
        if (sharedFolderInUse) {
            base = sharedFolder();
        } else if (getExternalFilesDir(null) != null) {
            base = getExternalFilesDir(null);
        }
        File dir = new File(base, "logs");
        dir.mkdirs();
        return dir;
    }

    /** If the last run crashed, keeps Android's report of it in MCX360/logs. */
    private void saveLastCrash() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return;
        try {
            android.app.ActivityManager am = getSystemService(android.app.ActivityManager.class);
            java.util.List<android.app.ApplicationExitInfo> exits =
                    am.getHistoricalProcessExitReasons(getPackageName(), 0, 1);
            if (exits.isEmpty()) return;
            android.app.ApplicationExitInfo exit = exits.get(0);
            int reason = exit.getReason();
            if (reason != android.app.ApplicationExitInfo.REASON_CRASH
                    && reason != android.app.ApplicationExitInfo.REASON_CRASH_NATIVE
                    && reason != android.app.ApplicationExitInfo.REASON_ANR) return;
            File out = new File(logsDir(), "crash.txt");
            if (out.lastModified() >= exit.getTimestamp()) return;
            try (java.io.FileOutputStream w = new java.io.FileOutputStream(out)) {
                w.write((exit + "\n").getBytes());
                java.io.InputStream trace = exit.getTraceInputStream();
                if (trace != null) {
                    byte[] buffer = new byte[65536];
                    for (int n; (n = trace.read(buffer)) > 0; ) w.write(buffer, 0, n);
                    trace.close();
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "last crash not saved", e);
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
        File log = new File(logsDir(), "mc360.log");
        rotate(log, new File(logsDir(), "mc360_previous.log"));
        return new String[] {"--log_file=" + log.getAbsolutePath()};
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        chooseDataFolder();
        super.onCreate(savedInstanceState);
        saveLastCrash();
        if (!sharedFolderInUse) askForStorageAccess();
        bottomScreen = new BottomScreen(this);
        if (getIntent() != null && getIntent().getBooleanExtra("mc360_panel_inline", false)) {
            bottomScreen.showInline();
        }
    }

    /**
     * Fullscreen, no bars. SDL asks for it once at startup, but Android brings
     * the bars back in some cases, such as when something opens or gets touched
     * on the second screen.
     */
    static void hideSystemBars(android.view.Window window) {
        if (window == null) return;
        android.view.View decor = window.getDecorView();
        // Android paints a black strip behind each bar, over the picture. If a
        // bar does show up, only the bar itself should be in the way.
        window.setStatusBarColor(android.graphics.Color.TRANSPARENT);
        window.setNavigationBarColor(android.graphics.Color.TRANSPARENT);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.setStatusBarContrastEnforced(false);
            window.setNavigationBarContrastEnforced(false);
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            android.view.WindowManager.LayoutParams params = window.getAttributes();
            int mode = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R
                ? android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                : android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            if (params.layoutInDisplayCutoutMode != mode) {
                params.layoutInDisplayCutoutMode = mode;
                window.setAttributes(params);
            }
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            window.setDecorFitsSystemWindows(false);
            android.view.WindowInsetsController bars = decor.getWindowInsetsController();
            if (bars != null) {
                bars.setSystemBarsBehavior(
                    android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                bars.hide(android.view.WindowInsets.Type.systemBars());
            }
        }
        decor.setSystemUiVisibility(android.view.View.SYSTEM_UI_FLAG_FULLSCREEN
            | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | android.view.View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }

    /** What the game gets to draw on, for the log: the display, and the window on it. */
    private void logScreen() {
        android.util.DisplayMetrics display = new android.util.DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(display);
        android.view.View decor = getWindow().getDecorView();
        Log.i(TAG, "display " + display.widthPixels + "x" + display.heightPixels
            + ", window " + decor.getWidth() + "x" + decor.getHeight());
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        hideSystemBars(getWindow());
        logScreen();
    }

    @Override
    protected void onResume() {
        super.onResume();
        hideSystemBars(getWindow());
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
