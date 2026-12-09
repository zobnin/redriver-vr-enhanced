package io.github.opendriver2.quest;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;

import java.io.IOException;
import java.util.List;

// Activity instances can change while a large disc is being copied. Keep the job
// and its last update in-process, and attach the visible library on the UI thread.
final class DiscImportJob {
    static final DiscImportJob INSTANCE = new DiscImportJob();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private Runnable observer;
    private String message = "";
    private boolean running;

    void observe(Runnable callback) {
        observer = callback;
        callback.run();
    }

    void removeObserver(Runnable callback) {
        if (observer == callback) observer = null;
    }

    boolean isRunning() { return running; }
    String message() { return message; }

    private void update(String text, boolean busy) {
        message = text;
        running = busy;
        if (observer != null) observer.run();
    }

    private static String displayName(Context app, Uri uri) {
        if ("content".equals(uri.getScheme())) {
            try (Cursor c = app.getContentResolver().query(uri,
                    new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                if (c != null && c.moveToFirst() && !c.isNull(0)) return c.getString(0);
            } catch (RuntimeException ignored) {
                // Some readable document providers do not return display metadata.
            }
        }
        return uri.getLastPathSegment();
    }

    void start(Context context, boolean driver2, List<Uri> files) {
        if (running || files.isEmpty()) return;
        Context app = context.getApplicationContext();
        update("", true);
        new Thread(() -> {
            String result = "";
            for (int i = 0; i < files.size(); i++) {
                Uri uri = files.get(i);
                String name = displayName(app, uri);
                try {
                    String progress = driver2
                            ? app.getString(R.string.importing, name, i + 1, files.size())
                            : app.getString(R.string.converting_driver, name);
                    ui.post(() -> update(progress, true));
                    if (driver2) {
                        int number = Driver2Import.fromUri(app, uri);
                        result = app.getString(R.string.disc_done, number);
                    } else {
                        Driver1Import.fromUri(app, uri);
                        result = app.getString(R.string.driver_done);
                    }
                } catch (IOException | RuntimeException e) {
                    result = app.getString(R.string.failed, name, e.getLocalizedMessage());
                    break;
                }
            }
            String done = result;
            ui.post(() -> update(done, false));
        }, "Import game discs").start();
    }
}
