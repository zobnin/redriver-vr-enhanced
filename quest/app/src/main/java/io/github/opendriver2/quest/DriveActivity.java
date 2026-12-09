package io.github.opendriver2.quest;

import org.libsdl.app.SDLActivity;

public final class DriveActivity extends SDLActivity {
    @Override
    protected String[] getArguments() {
        String route = getIntent().getStringExtra("questBenchmark");
        if (route == null) return new String[] { "-nointro" };
        String effect = getIntent().getStringExtra("questBenchmarkEffect");
        return new String[] { "-nointro", "-quest-benchmark", route, effect == null ? "full" : effect };
    }
}
