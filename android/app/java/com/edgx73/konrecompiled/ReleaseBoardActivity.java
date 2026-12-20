package com.edgx73.konrecompiled;

import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * "What's new and releases": all published GitHub releases (newest first),
 * notes in the interface language, the installed version marked, and a local
 * cache for offline reading. The response is untrusted: fields are bounded
 * plain text and only https links on github.com are opened.
 */
public final class ReleaseBoardActivity extends LocalizedActivity {
    private static final String CACHE_FILE = "release_board_cache.txt";
    private static final int MAX_CACHE_BYTES = 16 * 1024 * 1024;

    private ScrollView boardScroll;
    private TextView statusView;
    private LinearLayout listView;
    private Button refreshButton;
    private String installedVersionName = "?";
    private volatile boolean destroyed;
    private boolean loading;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        readInstalledVersion();
        setContentView(buildUi());
        loadReleases();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (languageChanged()) {
            recreate();
        }
    }

    @Override
    protected void onDestroy() {
        destroyed = true;
        super.onDestroy();
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration config) {
        super.onConfigurationChanged(config);
        if (boardScroll != null) {
            boardScroll.requestApplyInsets();
        }
    }

    private void readInstalledVersion() {
        try {
            final PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            installedVersionName = info.versionName == null ? "?" : info.versionName;
        } catch (PackageManager.NameNotFoundException error) {
            installedVersionName = "?";
        }
    }

    private View buildUi() {
        final ScrollView scroll = new ScrollView(this);
        boardScroll = scroll;
        final LinearLayout root = Glass.settingsPage(scroll);

        final TextView title = new TextView(this);
        title.setText(R.string.release_board_title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(Glass.INK);
        root.addView(title, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        refreshButton = new Button(this);
        refreshButton.setText(R.string.release_board_refresh);
        refreshButton.setAllCaps(false);
        refreshButton.setSingleLine(false);
        refreshButton.setGravity(Gravity.CENTER);
        Glass.style(refreshButton, true);
        refreshButton.setOnClickListener(view -> loadReleases());
        final LinearLayout.LayoutParams refreshParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        refreshParams.topMargin = dp(14);
        root.addView(refreshButton, refreshParams);

        statusView = new TextView(this);
        statusView.setText(R.string.release_board_loading);
        statusView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        statusView.setTextColor(Glass.MUTED);
        final LinearLayout.LayoutParams statusParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = dp(10);
        root.addView(statusView, statusParams);

        listView = new LinearLayout(this);
        listView.setOrientation(LinearLayout.VERTICAL);
        root.addView(listView, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return scroll;
    }

    private void loadReleases() {
        if (loading || destroyed) {
            return;
        }
        loading = true;
        refreshButton.setEnabled(false);
        final List<ReleaseBoard.Entry> cached = readCache();
        if (!cached.isEmpty()) {
            render(cached);
        }
        statusView.setVisibility(View.VISIBLE);
        statusView.setText(R.string.release_board_loading);
        new Thread(() -> {
            List<ReleaseBoard.Entry> fresh = null;
            try {
                fresh = GithubReleases.fetchReleaseBoard();
                writeCache(fresh);
            } catch (Exception ignored) {
                fresh = null;
            }
            final List<ReleaseBoard.Entry> incoming = fresh;
            final List<ReleaseBoard.Entry> fallback = cached;
            runOnUiThread(() -> {
                if (destroyed || isFinishing() || isDestroyed()) {
                    return;
                }
                loading = false;
                refreshButton.setEnabled(true);
                if (incoming != null) {
                    statusView.setVisibility(View.GONE);
                    render(incoming);
                } else if (!fallback.isEmpty()) {
                    statusView.setVisibility(View.VISIBLE);
                    statusView.setText(R.string.release_board_cached);
                    render(fallback);
                } else {
                    statusView.setVisibility(View.VISIBLE);
                    statusView.setText(R.string.release_board_error);
                    listView.removeAllViews();
                }
            });
        }, "kon-release-board").start();
    }

    private void render(List<ReleaseBoard.Entry> entries) {
        final List<ReleaseBoard.Entry> ordered = ReleaseBoard.selectPublished(entries);
        listView.removeAllViews();
        if (ordered.isEmpty()) {
            statusView.setVisibility(View.VISIBLE);
            statusView.setText(R.string.release_board_empty);
            return;
        }
        final String language = UiText.language();
        for (final ReleaseBoard.Entry entry : ordered) {
            final LinearLayout card = Glass.panel(listView, 14, 16);
            final TextView heading = new TextView(this);
            heading.setText(entry.name.isEmpty() ? entry.tag : entry.name);
            heading.setTextSize(TypedValue.COMPLEX_UNIT_SP, 19);
            heading.setTypeface(Typeface.DEFAULT_BOLD);
            heading.setTextColor(Glass.INK);
            card.addView(heading, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

            final LinearLayout metaRow = new LinearLayout(this);
            metaRow.setOrientation(LinearLayout.HORIZONTAL);
            metaRow.setBaselineAligned(false);
            metaRow.setGravity(Gravity.CENTER_VERTICAL);
            final TextView meta = new TextView(this);
            final StringBuilder metaText = new StringBuilder(entry.tag);
            final String date = ReleaseBoard.formatDate(entry.publishedAt, language);
            if (!date.isEmpty()) {
                metaText.append(" \u00b7 ").append(date);
            }
            if (entry.prerelease) {
                metaText.append(" \u00b7 ").append(getString(R.string.release_board_prerelease));
            }
            meta.setText(metaText.toString());
            meta.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
            meta.setTextColor(Glass.MUTED);
            final LinearLayout.LayoutParams metaParams = new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            metaRow.addView(meta, metaParams);

            final boolean installed = ReleaseBoard.isInstalledTag(entry.tag, installedVersionName);
            if (installed) {
                final TextView badge = new TextView(this);
                badge.setText("\u2713 " + getString(R.string.release_board_installed));
                badge.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
                badge.setTypeface(Typeface.DEFAULT_BOLD);
                badge.setTextColor(0xffffffff);
                badge.setBackground(Glass.surface(badge, 12, true));
                badge.setPadding(dp(10), dp(4), dp(10), dp(4));
                final LinearLayout.LayoutParams badgeParams = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                badgeParams.setMarginStart(dp(8));
                metaRow.addView(badge, badgeParams);
            }
            final LinearLayout.LayoutParams metaRowParams = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            metaRowParams.topMargin = dp(4);
            card.addView(metaRow, metaRowParams);

            final ReleaseNotes.Notes notes = ReleaseNotes.parse(entry.body, language);
            final TextView body = new TextView(this);
            body.setText(notes.detail.isEmpty()
                    ? getString(R.string.release_board_notes_empty) : notes.detail);
            body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            body.setTextColor(Glass.INK);
            body.setLineSpacing(0f, 1.12f);
            final LinearLayout.LayoutParams bodyParams = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            bodyParams.topMargin = dp(10);
            card.addView(body, bodyParams);

            if (ReleaseBoard.safeGithubUrl(entry.url)) {
                final Button open = new Button(this);
                open.setText(R.string.release_board_open_github);
                open.setAllCaps(false);
                open.setSingleLine(false);
                open.setGravity(Gravity.CENTER);
                Glass.style(open, false);
                open.setOnClickListener(view -> openGithub(entry.url));
                final LinearLayout.LayoutParams openParams = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                openParams.topMargin = dp(12);
                card.addView(open, openParams);
            }
        }
    }

    private void openGithub(String url) {
        if (!ReleaseBoard.safeGithubUrl(url)) {
            return;
        }
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url.trim())));
        } catch (ActivityNotFoundException | SecurityException error) {
            Toast.makeText(this, R.string.release_board_no_browser, Toast.LENGTH_LONG).show();
        }
    }

    private File cacheFile() {
        return new File(getFilesDir(), CACHE_FILE);
    }

    private List<ReleaseBoard.Entry> readCache() {
        final File file = cacheFile();
        if (!file.isFile() || file.length() <= 0 || file.length() > MAX_CACHE_BYTES) {
            return new ArrayList<>();
        }
        try (InputStream in = new FileInputStream(file)) {
            final ByteArrayOutputStream out = new ByteArrayOutputStream();
            final byte[] buffer = new byte[8192];
            int read;
            int total = 0;
            while ((read = in.read(buffer)) > 0) {
                total += read;
                if (total > MAX_CACHE_BYTES) {
                    return new ArrayList<>();
                }
                out.write(buffer, 0, read);
            }
            return ReleaseBoard.selectPublished(
                    ReleaseBoard.decodeCache(new String(out.toByteArray(), StandardCharsets.UTF_8)));
        } catch (Exception error) {
            return new ArrayList<>();
        }
    }

    private void writeCache(List<ReleaseBoard.Entry> entries) {
        final String text = ReleaseBoard.encodeCache(entries);
        if (text.length() > ReleaseBoard.MAX_CACHE_CHARS) {
            return;
        }
        final File target = cacheFile();
        final File temporary = new File(target.getParentFile(), target.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(temporary)) {
            out.write(text.getBytes(StandardCharsets.UTF_8));
            out.flush();
            out.getFD().sync();
            if (!temporary.renameTo(target)) {
                target.delete();
                if (!temporary.renameTo(target)) {
                    temporary.delete();
                }
            }
        } catch (Exception error) {
            temporary.delete();
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
