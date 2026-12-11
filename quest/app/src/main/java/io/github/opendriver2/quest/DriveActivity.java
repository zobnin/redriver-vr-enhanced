package io.github.opendriver2.quest;

import android.os.Process;
import android.util.Log;

import org.libsdl.app.SDLActivity;

public final class DriveActivity extends SDLActivity {
    // Time the game thread gets to save and release OpenXR after the headset closes the app.
    private static final long SHUTDOWN_TIMEOUT_MS = 5000;

    @Override
    protected String[] getArguments() {
        String stage = getIntent().getStringExtra("questDriver1Stage");
        if (stage != null) {
            // Testing aid: a Driver 1 story script, optionally followed by the car's X, Z and heading.
            String[] values = stage.trim().split("\\s+");
            String[] arguments = new String[values.length + 2];
            arguments[0] = "-nointro";
            arguments[1] = "-driver1-stage";
            System.arraycopy(values, 0, arguments, 2, values.length);
            return arguments;
        }
        String route = getIntent().getStringExtra("questBenchmark");
        if (route == null) return new String[] { "-nointro" };
        String effect = getIntent().getStringExtra("questBenchmarkEffect");
        return new String[] { "-nointro", "-quest-benchmark", route, effect == null ? "full" : effect };
    }

    @Override
    protected void onDestroy() {
        // The engine keeps its state in native globals that SDL_main does not reset, so a
        // second run in the same process starts from stale state. The disc library runs in
        // its own :library process (see AndroidManifest.xml), so the app's main process holds
        // only the game; end it once the activity is gone. The game stays in the main
        // process because Horizon OS identifies the immersive app by a process named like
        // the package.
        final boolean closing = isFinishing();
        if (closing) {
            Thread watchdog = new Thread(() -> {
                try {
                    Thread.sleep(SHUTDOWN_TIMEOUT_MS);
                } catch (InterruptedException e) {
                    return;
                }
                Log.w("REDRIVER2-VR", "Game thread did not stop, ending the process");
                Process.killProcess(Process.myPid());
            }, "ShutdownWatchdog");
            watchdog.setDaemon(true);
            watchdog.start();
        }
        super.onDestroy(); // Sends SDL_QUIT and waits for SDL_main to return.
        if (closing) {
            Log.i("REDRIVER2-VR", "Game closed, ending the process");
            Process.killProcess(Process.myPid());
        }
    }
}
