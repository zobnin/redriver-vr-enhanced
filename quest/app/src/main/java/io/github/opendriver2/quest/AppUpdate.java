package io.github.opendriver2.quest;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageInstaller;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;

// Checks the latest GitHub release, downloads its APK and hands it to the system installer.
// Like DiscImportJob, the download outlives activity instances and reports to one observer.
final class AppUpdate {
    static final AppUpdate INSTANCE = new AppUpdate();
    private static final String TAG = "REDRIVER2-VR";
    private static final String LATEST = "https://api.github.com/repos/zobnin/redriver-vr-enhanced/releases/latest";
    private static final String INSTALL_STATUS = "io.github.opendriver2.quest.UPDATE_STATUS";
    private static final String PREFS = "update", SKIPPED = "skipped";

    static final class Release {
        final String version, apkUrl, sha256;
        final long size;

        Release(String version, String apkUrl, long size, String sha256) {
            this.version = version;
            this.apkUrl = apkUrl;
            this.size = size;
            this.sha256 = sha256;
        }
    }

    private final Handler ui = new Handler(Looper.getMainLooper());
    private Runnable observer;
    private String message = "";
    private int percent = -1;
    private boolean busy, receiverRegistered;

    void observe(Runnable callback) {
        observer = callback;
        callback.run();
    }

    void removeObserver(Runnable callback) {
        if (observer == callback) observer = null;
    }

    boolean isBusy() { return busy; }
    String message() { return message; }
    /** Download progress 0–100, or -1 when the step has no measurable progress. */
    int percent() { return percent; }

    private void update(String text, int progress, boolean working) {
        message = text;
        percent = progress;
        busy = working;
        if (observer != null) observer.run();
    }

    static String installedVersion(Context context) {
        try {
            String name = context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName;
            return name == null ? "0" : name;
        } catch (PackageManager.NameNotFoundException e) {
            return "0";
        }
    }

    /**
     * Calls back on the UI thread with a newer release the player has not skipped, or null when
     * there is none, the network is unavailable or no answer arrives within timeoutMs.
     */
    void check(Context context, int timeoutMs, Consumer<Release> callback) {
        Context app = context.getApplicationContext();
        AtomicBoolean answered = new AtomicBoolean();
        Consumer<Release> once = release -> {
            if (answered.compareAndSet(false, true)) callback.accept(release);
        };
        ui.postDelayed(() -> once.accept(null), timeoutMs);
        if (!busy) new File(app.getCacheDir(), "update.apk").delete();
        String installed = installedVersion(app);
        String skipped = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getString(SKIPPED, "");
        new Thread(() -> {
            Release found = null;
            try {
                Release latest = fetchLatest(timeoutMs);
                if (latest != null && compareVersions(latest.version, installed) > 0
                        && compareVersions(latest.version, skipped) != 0) found = latest;
            } catch (IOException | JSONException | RuntimeException e) {
                Log.i(TAG, "Update check failed: " + e);
            }
            Release result = found;
            ui.post(() -> once.accept(result));
        }, "Check for updates").start();
    }

    static void skip(Context context, Release release) {
        context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putString(SKIPPED, release.version).apply();
    }

    private static HttpURLConnection open(String url, int timeoutMs) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(timeoutMs);
        c.setReadTimeout(timeoutMs);
        c.setInstanceFollowRedirects(true); // Release assets redirect to GitHub's object storage.
        c.setRequestProperty("User-Agent", "REDRIVER-VR-Enhanced-updater");
        return c;
    }

    private static String readText(String url, int timeoutMs, String accept) throws IOException {
        HttpURLConnection c = open(url, timeoutMs);
        if (accept != null) c.setRequestProperty("Accept", accept);
        try {
            if (c.getResponseCode() != HttpURLConnection.HTTP_OK) throw new IOException("HTTP " + c.getResponseCode());
            try (InputStream in = c.getInputStream()) {
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] buffer = new byte[8192];
                for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                return out.toString(StandardCharsets.UTF_8.name());
            }
        } finally {
            c.disconnect();
        }
    }

    private static Release fetchLatest(int timeoutMs) throws IOException, JSONException {
        // "latest" never returns drafts or pre-releases.
        JSONObject json = new JSONObject(readText(LATEST, timeoutMs, "application/vnd.github+json"));
        String version = json.getString("tag_name").replaceFirst("^[vV]", "");
        JSONArray assets = json.getJSONArray("assets");
        JSONObject apk = null;
        String checksumUrl = null;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject asset = assets.getJSONObject(i);
            String name = asset.getString("name").toLowerCase(Locale.ROOT);
            if (name.endsWith(".apk") && apk == null) apk = asset;
            else if (name.endsWith(".apk.sha256")) checksumUrl = asset.getString("browser_download_url");
        }
        if (apk == null) return null;
        String sha256 = "";
        String digest = apk.optString("digest", "");
        if (digest.startsWith("sha256:")) sha256 = digest.substring(7);
        else if (checksumUrl != null) sha256 = readText(checksumUrl, timeoutMs, null).trim().split("\\s+")[0];
        return new Release(version, apk.getString("browser_download_url"), apk.optLong("size", -1),
                sha256.toLowerCase(Locale.ROOT));
    }

    /** Compares dotted numeric versions such as 0.2.0 and 0.10.1; missing parts count as zero. */
    static int compareVersions(String a, String b) {
        String[] x = a.replaceFirst("^[vV]", "").split("[^0-9]+");
        String[] y = b.replaceFirst("^[vV]", "").split("[^0-9]+");
        for (int i = 0; i < Math.max(x.length, y.length); i++) {
            long p = part(x, i), q = part(y, i);
            if (p != q) return p < q ? -1 : 1;
        }
        return 0;
    }

    private static long part(String[] parts, int i) {
        if (i >= parts.length || parts[i].isEmpty()) return 0;
        try {
            return Long.parseLong(parts[i]);
        } catch (NumberFormatException e) {
            return Long.MAX_VALUE;
        }
    }

    void download(Context context, Release release) {
        if (busy) return;
        Context app = context.getApplicationContext();
        update(app.getString(R.string.update_downloading, release.version, 0), 0, true);
        new Thread(() -> {
            File apk = new File(app.getCacheDir(), "update.apk");
            File part = new File(app.getCacheDir(), "update.apk.part");
            try {
                fetchApk(app, release, part);
                if (!part.renameTo(apk)) throw new IOException("Cannot store the downloaded APK");
                ui.post(() -> update(app.getString(R.string.update_installing), -1, true));
                install(app, apk);
            } catch (IOException | RuntimeException e) {
                part.delete();
                apk.delete();
                Log.w(TAG, "Update failed", e);
                String text = app.getString(R.string.update_failed, e.getLocalizedMessage());
                ui.post(() -> update(text, -1, false));
            }
        }, "Download update").start();
    }

    private void fetchApk(Context app, Release release, File target) throws IOException {
        MessageDigest sha;
        try {
            sha = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
        HttpURLConnection c = open(release.apkUrl, 30000);
        try {
            if (c.getResponseCode() != HttpURLConnection.HTTP_OK) throw new IOException("HTTP " + c.getResponseCode());
            long total = c.getContentLengthLong() > 0 ? c.getContentLengthLong() : release.size;
            long done = 0;
            int shown = 0;
            try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(target)) {
                byte[] buffer = new byte[64 * 1024];
                for (int n; (n = in.read(buffer)) > 0; ) {
                    out.write(buffer, 0, n);
                    sha.update(buffer, 0, n);
                    done += n;
                    int now = total > 0 ? (int) Math.min(100, done * 100 / total) : -1;
                    if (now != shown) {
                        shown = now;
                        String text = app.getString(R.string.update_downloading, release.version, Math.max(now, 0));
                        ui.post(() -> update(text, now, true));
                    }
                }
            }
            if (release.size > 0 && done != release.size) throw new IOException("Incomplete download");
        } finally {
            c.disconnect();
        }
        if (!release.sha256.isEmpty()) {
            StringBuilder hex = new StringBuilder();
            for (byte b : sha.digest()) hex.append(String.format(Locale.ROOT, "%02x", b));
            if (!hex.toString().equals(release.sha256)) throw new IOException(app.getString(R.string.update_bad_checksum));
        }
    }

    private void install(Context app, File apk) throws IOException {
        registerStatusReceiver(app);
        PackageInstaller installer = app.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams params = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        params.setAppPackageName(app.getPackageName());
        params.setSize(apk.length());
        int id = installer.createSession(params);
        try (PackageInstaller.Session session = installer.openSession(id)) {
            try (InputStream in = new FileInputStream(apk); OutputStream out = session.openWrite("base.apk", 0, apk.length())) {
                byte[] buffer = new byte[64 * 1024];
                for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                session.fsync(out);
            }
            Intent status = new Intent(INSTALL_STATUS).setPackage(app.getPackageName());
            // The installer fills in the result, so the PendingIntent must stay mutable.
            PendingIntent result = PendingIntent.getBroadcast(app, id, status,
                    PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_MUTABLE);
            session.commit(result.getIntentSender());
        } catch (IOException | RuntimeException e) {
            installer.abandonSession(id);
            throw e;
        }
        apk.delete(); // The session holds its own copy.
    }

    private void registerStatusReceiver(Context app) {
        if (receiverRegistered) return;
        receiverRegistered = true;
        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                onInstallStatus(app, intent);
            }
        };
        IntentFilter filter = new IntentFilter(INSTALL_STATUS);
        if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED);
        else app.registerReceiver(receiver, filter);
    }

    private void onInstallStatus(Context app, Intent intent) {
        int status = intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
        switch (status) {
            case PackageInstaller.STATUS_PENDING_USER_ACTION: {
                @SuppressWarnings("deprecation") // The typed overload needs API 33.
                Intent confirm = intent.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirm == null) {
                    update(app.getString(R.string.update_failed, "No installer confirmation"), -1, false);
                    return;
                }
                confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                try {
                    app.startActivity(confirm);
                    update(app.getString(R.string.update_confirm), -1, true);
                } catch (RuntimeException e) {
                    update(app.getString(R.string.update_failed, e.getLocalizedMessage()), -1, false);
                }
                return;
            }
            case PackageInstaller.STATUS_SUCCESS:
                // The system normally ends this process before the result arrives.
                update(app.getString(R.string.update_done), -1, false);
                return;
            case PackageInstaller.STATUS_FAILURE_ABORTED:
                update(app.getString(R.string.update_cancelled), -1, false);
                return;
            case PackageInstaller.STATUS_FAILURE_CONFLICT:
            case PackageInstaller.STATUS_FAILURE_INCOMPATIBLE:
                update(app.getString(R.string.update_conflict), -1, false);
                return;
            default: {
                String detail = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE);
                update(app.getString(R.string.update_failed, detail == null ? "status " + status : detail), -1, false);
            }
        }
    }
}
