package com.devz.mc360;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;

/**
 * Restarts the game after storage access was granted. Runs in its own process
 * (":restart") and is started while the game is still in the foreground, so
 * Android allows it to open the game again; a restart scheduled with an alarm
 * from a process that has already exited is blocked on Android 10 and later.
 */
public class RestartActivity extends Activity {
    static final String EXTRA_PID = "mc360_pid";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        int pid = getIntent().getIntExtra(EXTRA_PID, -1);
        if (pid > 0) Process.killProcess(pid);
        Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (launch != null) {
            launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            startActivity(launch);
        }
        finish();
        Runtime.getRuntime().exit(0);
    }
}
