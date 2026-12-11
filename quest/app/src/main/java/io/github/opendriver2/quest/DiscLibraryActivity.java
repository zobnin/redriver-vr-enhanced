package io.github.opendriver2.quest;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.text.format.Formatter;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.Locale;

public final class DiscLibraryActivity extends Activity {
    private static final int PICK_DRIVER = 1, PICK_DRIVER2 = 2;
    // Longest wait for GitHub before an installed game starts without the update check.
    private static final int LAUNCH_CHECK_TIMEOUT_MS = 4000;
    private File inbox;
    private TextView status, message, updateText;
    private ProgressBar progress, updateProgress;
    private Button driver, driver2, play;
    private final DiscImportJob job = DiscImportJob.INSTANCE;
    private final AppUpdate updater = AppUpdate.INSTANCE;
    private final Runnable refresh = this::render;
    private boolean prompted;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Once every disc is imported the library has nothing left to do: go straight to the
        // game, unless the update check finds a newer release first.
        boolean autoStart = state == null && !job.isRunning() && !updater.isBusy() && allDiscsInstalled();
        File[] media = getExternalMediaDirs();
        if (media.length > 0 && media[0] != null) {
            File dir = new File(media[0], "Discs");
            if (dir.isDirectory() || dir.mkdirs()) inbox = dir;
        }

        ScrollView scroll = new ScrollView(this);
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        int margin = Math.round(16 * getResources().getDisplayMetrics().density);
        list.setPadding(margin, margin, margin, margin);
        scroll.addView(list);
        ImageView banner = new ImageView(this);
        banner.setImageResource(R.drawable.quest_banner);
        banner.setContentDescription(getString(R.string.app_name));
        banner.setScaleType(ImageView.ScaleType.FIT_CENTER);
        LinearLayout.LayoutParams bannerLayout = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, Math.round(112 * getResources().getDisplayMetrics().density));
        bannerLayout.bottomMargin = margin;
        list.addView(banner, bannerLayout);
        addText(list, 16).setText(R.string.instructions);
        status = addText(list, 18);
        driver2 = button(list, R.string.pick_d2, () -> choose(PICK_DRIVER2));
        driver = button(list, R.string.pick_d1, () -> choose(PICK_DRIVER));
        play = button(list, R.string.play_game, this::startGame);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setIndeterminate(true);
        list.addView(progress);
        message = addText(list, 16);
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        updateProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        updateProgress.setMax(100);
        list.addView(updateProgress);
        updateText = addText(list, 16);
        updateText.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        if (inbox != null) addText(list, 14).setText(getString(R.string.folder_hint, inboxPath()));
        setContentView(scroll);

        if (state != null || updater.isBusy()) return;
        if (autoStart) updateText.setText(R.string.update_checking);
        updater.check(this, LAUNCH_CHECK_TIMEOUT_MS, release -> {
            if (isFinishing() || isDestroyed()) return;
            if (release != null) offerUpdate(release, autoStart);
            else if (autoStart) startGame();
        });
    }

    private void offerUpdate(AppUpdate.Release release, boolean thenPlay) {
        if (prompted) return;
        prompted = true;
        updateText.setText("");
        String size = release.size > 0 ? Formatter.formatShortFileSize(this, release.size) : "?";
        Runnable decline = () -> { if (thenPlay) startGame(); };
        new AlertDialog.Builder(this).setTitle(R.string.update_title)
                .setMessage(getString(R.string.update_offer, release.version, AppUpdate.installedVersion(this), size))
                .setPositiveButton(R.string.update_now, (dialog, which) -> updater.download(this, release))
                .setNegativeButton(R.string.update_later, (dialog, which) -> decline.run())
                .setNeutralButton(R.string.update_skip, (dialog, which) -> {
                    AppUpdate.skip(this, release);
                    decline.run();
                })
                .setOnCancelListener(dialog -> decline.run())
                .show();
    }

    private void startGame() {
        Intent game = new Intent(this, DriveActivity.class);
        game.setAction(Intent.ACTION_MAIN).addCategory("com.oculus.intent.category.VR");
        game.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(game);
        finishAndRemoveTask();
    }

    // Both imports publish their files only after a complete, verified copy.
    private boolean allDiscsInstalled() {
        File root = DiscSource.dataRoot(this);
        return new File(root, "install/Driver2CD1.bin").isFile()
                && new File(root, "install/Driver2CD2.bin").isFile()
                && new File(root, "DRIVER2/D1PACK1/MLADDER.PSX").isFile();
    }

    private TextView addText(LinearLayout list, int size) {
        TextView text = new TextView(this);
        text.setTextSize(size);
        list.addView(text);
        return text;
    }

    private Button button(LinearLayout list, int label, Runnable action) {
        Button button = new Button(this);
        button.setText(label);
        button.setOnClickListener(view -> action.run());
        list.addView(button);
        return button;
    }

    @Override protected void onStart() {
        super.onStart();
        job.observe(refresh);
        updater.observe(refresh);
    }

    @Override protected void onStop() {
        job.removeObserver(refresh);
        updater.removeObserver(refresh);
        super.onStop();
    }

    private void render() {
        File root = DiscSource.dataRoot(this);
        boolean first = new File(root, "install/Driver2CD1.bin").isFile();
        boolean second = new File(root, "install/Driver2CD2.bin").isFile();
        boolean chicago = new File(root, "DRIVER2/LEVELS/CHICAGO.LEV").isFile();
        boolean campaign = new File(root, "DRIVER2/D1PACK1/MLADDER.PSX").isFile();
        status.setText(getString(R.string.disc_status, state(first), state(second), state(campaign)));
        boolean idle = !job.isRunning() && !updater.isBusy();
        driver2.setEnabled(idle);
        driver.setEnabled(idle && (first || chicago));
        // Existing PC installs can use loose levels or custom image paths in config.ini.
        boolean existingInstall = new File(root, "config.ini").isFile()
                && !new File(root, "install/.driver2-import.lock").exists();
        play.setEnabled(idle && (first || chicago || existingInstall));
        progress.setVisibility(job.isRunning() ? View.VISIBLE : View.GONE);
        message.setText(job.message());
        if (updater.isBusy() || !updater.message().isEmpty()) updateText.setText(updater.message());
        int percent = updater.percent();
        updateProgress.setVisibility(updater.isBusy() ? View.VISIBLE : View.GONE);
        updateProgress.setIndeterminate(percent < 0);
        if (percent >= 0) updateProgress.setProgress(percent);
        if (idle) getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private String state(boolean installed) {
        return getString(installed ? R.string.installed : R.string.missing);
    }

    private String inboxPath() {
        return "Android/media/" + getPackageName() + "/Discs";
    }

    private void choose(int request) {
        File[] images = inbox == null ? null : inbox.listFiles(file -> {
            String name = file.getName().toLowerCase(Locale.ROOT);
            return file.isFile() && (name.endsWith(".bin") || name.endsWith(".img") || name.endsWith(".iso"));
        });
        if (images == null || images.length == 0) {
            browse(request);
            return;
        }
        Arrays.sort(images, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        String[] labels = new String[images.length + 1];
        for (int i = 0; i < images.length; i++) labels[i] = images[i].getName();
        labels[images.length] = getString(R.string.browse);
        new AlertDialog.Builder(this).setTitle(R.string.choose_source)
                .setItems(labels, (dialog, index) -> {
                    if (index == images.length) browse(request);
                    else job.start(this, request == PICK_DRIVER2,
                            Collections.singletonList(Uri.fromFile(images[index])));
                }).show();
    }

    private void browse(int request) {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, request == PICK_DRIVER2);
        picker.putExtra(DocumentsContract.EXTRA_INITIAL_URI, DocumentsContract.buildDocumentUri(
                "com.android.externalstorage.documents", "primary:" + Environment.DIRECTORY_DOWNLOADS));
        try {
            startActivityForResult(picker, request);
        } catch (ActivityNotFoundException e) {
            message.setText(getString(R.string.picker_missing, inboxPath()));
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if ((request != PICK_DRIVER && request != PICK_DRIVER2) || result != RESULT_OK || data == null) return;
        LinkedHashSet<Uri> files = new LinkedHashSet<>();
        if (data.getData() != null) files.add(data.getData());
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int i = 0; i < clip.getItemCount(); i++) files.add(clip.getItemAt(i).getUri());
        }
        files.remove(null);
        if (!files.isEmpty()) job.start(this, request == PICK_DRIVER2, new ArrayList<>(files));
    }

    @Override public void onBackPressed() {
        if (!job.isRunning() && !updater.isBusy()) super.onBackPressed();
    }
}
