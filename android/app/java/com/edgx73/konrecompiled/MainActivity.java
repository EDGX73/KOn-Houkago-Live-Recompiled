package com.edgx73.konrecompiled;

import android.Manifest;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.app.Dialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * Launcher activity of K-On! Houkago Live!! Recompiled for Android.
 *
 * <p>It contains no game data: ISO extraction, on-device module preparation (or
 * game.kon import), settings, updater (GitHub releases, SHA-256 and signature
 * checks, PackageInstaller), SAF export/import of userdata/config, and the
 * native PSPRecomp decoder diagnostic.
 */
public final class MainActivity extends LocalizedActivity {
    private static final int REQUEST_EXPORT = 1001;
    private static final int REQUEST_IMPORT = 1002;
    private static final int REQUEST_ISO = 1003;
    private static final int REQUEST_GAME_PACK = 1004;
    private static final int REQUEST_NOTIFICATIONS = 1005;
    private static final int REQUEST_TEXTURES = 1006;
    private Button toggleTextures;
    private AlertDialog languageDialog;
    private Dialog updateDialog;
    private Dialog notesDialog;
    private AlertDialog crashDialog;
    private AlertDialog bugReportDialog;
    private boolean resumed;
    private boolean destroyed;
    private boolean notesFlowDone;
    private boolean pendingCrashAlert;
    private long pendingCrashMark;
    private boolean autoCheckStarted;
    private GithubReleases.Release pendingUpdateRelease;
    private UpdateManifest pendingUpdateManifest;
    private boolean pendingUpdateManual;
    private boolean hadPriorInstallation;
    private static final Set<String> UPDATE_SHOWN_THIS_SESSION = new HashSet<>();
    private static Boolean PRIOR_INSTALLATION_SNAPSHOT;
    private static final int COLOR_PRIMARY = 0xFF880E4F;
    private static final int COLOR_TEXT = 0xFF2B2B2B;
    private static final int COLOR_MUTED = 0xFF666666;
    private static final int COLOR_OK = 0xFF1B5E20;
    private static final int COLOR_FAIL = 0xFFB00020;

    private static final boolean gameLibraryLoaded;
    static {
        boolean loaded = false;
        try {
            System.loadLibrary("kon_runtime");
            loaded = true;
        } catch (UnsatisfiedLinkError error) {
            loaded = false;
        }
        gameLibraryLoaded = loaded;
    }

    private final List<Button> actionButtons = new ArrayList<>();

    private TextView statusView;
    private TextView diagnosticsView;
    private TextView playStatusView;
    private TextView settingsSummaryView;
    private TextView screenLimitView;
    private ProgressBar progressBar;
    private Button installIsoButton;
    private Button importGameButton;
    private Button prepareButton;
    private Button cancelBuildButton;
    private ProgressBar buildProgress;
    private TextView buildPhaseView;
    private TextView buildLogView;
    private Thread buildPoller;
    private volatile boolean pollingBuild;
    private volatile boolean buildRunning;
    private String elfHash;
    private long elfHashStamp = -1L;
    private File gameRoot;
    private boolean busy;
    private int installedVersionCode;
    private String installedVersionName;

    private native String nativeInstallIso(int fd, String root);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (!isTaskRoot() && getIntent() != null
                && Intent.ACTION_MAIN.equals(getIntent().getAction())
                && getIntent().hasCategory(Intent.CATEGORY_LAUNCHER)) {
            finish();
            return;
        }
        readInstalledVersion();
        gameRoot = new File(getFilesDir(), "root");
        CrashLog.install(gameRoot);
        // Snapshot before this version writes anything (settings, bundled module,
        // recovery): an upgrade from 0.7.0 shows the installed notes once.
        if (PRIOR_INSTALLATION_SNAPSHOT == null) {
            PRIOR_INSTALLATION_SNAPSHOT = UpdatePolicy.hadPriorInstallation(gameRoot);
        }
        hadPriorInstallation = PRIOR_INSTALLATION_SNAPSHOT;
        try {
            SaveArchive.recover(gameRoot);
            GamePack.installBundled(gameRoot, getAssets()::open, GamePack.supportedAbi(Build.SUPPORTED_ABIS));
            TexturePack.recover(gameRoot);
        } catch (IOException error) {
            android.widget.Toast.makeText(this, getString(R.string.status_error, describe(error)),
                    android.widget.Toast.LENGTH_LONG).show();
            finish();
            return;
        }
        prepareGameRoot();
        setContentView(buildUi());
        if (!showLanguageChooserIfNeeded()) {
            onLauncherReady();
        }
        handleIntentAction(getIntent());
    }

    private void onLauncherReady() {
        if (isFinishing() || UiText.saved(gameRoot) == null) {
            return;
        }
        checkCrashOnOpen();
        if (!autoCheckStarted) {
            autoCheckStarted = true;
            if (UpdatePolicy.autoUpdatesEnabled(gameRoot)) {
                autoCheckForUpdates();
            }
        }
        showNextStartupDialog();
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIntentAction(intent);
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (isFinishing()) return;
        if (languageChanged()) {
            recreate();
            return;
        }
        refreshBuildState();
        if (buildRunning) {
            startBuildPolling();
        }
        refreshPlayState();
        if (UiText.saved(gameRoot) != null) {
            // The game runs in this process and can finish on an engine failure
            // while the launcher stays alive: check again with the same mark.
            checkCrashOnOpen();
            if (pendingCrashAlert) {
                showNextStartupDialog();
            } else {
                maybeShowPendingUpdate();
            }
        } else {
            maybeShowPendingUpdate();
        }
    }

    @Override
    protected void onPause() {
        resumed = false;
        pollingBuild = false;
        super.onPause();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            showNextStartupDialog();
        }
    }

    @Override
    protected void onDestroy() {
        destroyed = true;
        if (languageDialog != null) {
            if (languageDialog.isShowing()) {
                languageDialog.dismiss();
            }
            languageDialog = null;
        }
        if (updateDialog != null) {
            if (updateDialog.isShowing()) {
                updateDialog.dismiss();
            }
            updateDialog = null;
        }
        if (notesDialog != null) {
            if (notesDialog.isShowing()) {
                notesDialog.dismiss();
            }
            notesDialog = null;
        }
        if (crashDialog != null) {
            if (crashDialog.isShowing()) {
                crashDialog.dismiss();
            }
            crashDialog = null;
        }
        if (bugReportDialog != null) {
            if (bugReportDialog.isShowing()) {
                bugReportDialog.dismiss();
            }
            bugReportDialog = null;
        }
        super.onDestroy();
    }

    private boolean showLanguageChooserIfNeeded() {
        if (UiText.saved(gameRoot) != null) {
            return false;
        }
        if (languageDialog != null && languageDialog.isShowing()) {
            return true;
        }
        final AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle(R.string.first_run_language_title)
                .setMessage(R.string.first_run_language_message)
                .setCancelable(false)
                .setNegativeButton(R.string.app_language_es, null)
                .setPositiveButton(R.string.app_language_en, null)
                .create();
        dialog.setCanceledOnTouchOutside(false);
        dialog.setOnShowListener(ignored -> {
            dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setOnClickListener(
                    view -> chooseLanguage(dialog, UiText.ES));
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(
                    view -> chooseLanguage(dialog, UiText.EN));
        });
        dialog.setOnDismissListener(ignored -> {
            if (languageDialog == dialog) {
                languageDialog = null;
            }
        });
        languageDialog = dialog;
        dialog.show();
        return true;
    }

    private void chooseLanguage(AlertDialog dialog, String id) {
        try {
            GameSettings.set(gameRoot, UiText.KEY, id);
            if (!hadPriorInstallation
                    && GameSettings.get(gameRoot, UpdatePolicy.KEY_NOTES_SEEN) == null) {
                // Clean first install: remember this version without showing notes,
                // even if the process is killed before the next onCreate.
                UpdatePolicy.markNotesSeen(gameRoot, installedVersionName);
            }
        } catch (IOException error) {
            android.widget.Toast.makeText(this,
                    getString(R.string.settings_save_error, describe(error)),
                    android.widget.Toast.LENGTH_LONG).show();
            return;
        }
        if (dialog != null && dialog.isShowing()) {
            dialog.dismiss();
        }
        if (languageDialog == dialog) {
            languageDialog = null;
        }
        UiText.use(id);
        recreate();
    }

    /** Allows the emulator/CI to trigger an action with ``--es action diagnostics|update``. */
    private void handleIntentAction(Intent intent) {
        if (UiText.saved(gameRoot) == null) {
            return;
        }
        final String action = intent == null ? null : intent.getStringExtra("action");
        if ("diagnostics".equals(action)) {
            diagnosticsView.post(this::runDiagnostics);
        } else if ("update".equals(action)) {
            statusView.post(this::checkForUpdates);
        }
    }

    private void readInstalledVersion() {
        try {
            final PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            installedVersionName = info.versionName == null ? "?" : info.versionName;
            installedVersionCode = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P
                    ? (int) info.getLongVersionCode()
                    : info.versionCode;
        } catch (PackageManager.NameNotFoundException error) {
            installedVersionName = "?";
            installedVersionCode = 0;
        }
    }

    private Button primary;
    private ScrollView launcherScroll;

    @Override public void onConfigurationChanged(android.content.res.Configuration config) {
        super.onConfigurationChanged(config);
        if (launcherScroll != null) {
            launcherScroll.scrollTo(0, 0);
            launcherScroll.requestApplyInsets();
        }
    }

    private View buildUi() {
        final ScrollView scroll = new ScrollView(this);
        launcherScroll = scroll;
        scroll.setFillViewport(true);
        scroll.setClipToPadding(false);
        scroll.setVerticalScrollBarEnabled(false);
        Glass.backdrop(scroll);
        LinearLayout root = new LinearLayout(this);
        root.setBaselineAligned(false);
        LinearLayout intro = new LinearLayout(this);
        LinearLayout menu = new LinearLayout(this);
        intro.setOrientation(LinearLayout.VERTICAL);
        menu.setOrientation(LinearLayout.VERTICAL);
        root.addView(intro);
        root.addView(menu);
        scroll.addView(root);
        LinearLayout header = new LinearLayout(this);
        header.setGravity(android.view.Gravity.CENTER_VERTICAL);
        intro.addView(header, new LinearLayout.LayoutParams(-1,-2));
        LinearLayout brand = new LinearLayout(this);
        brand.setOrientation(LinearLayout.VERTICAL);
        brand.setPadding(dp(6),0,0,dp(8));
        header.addView(brand,new LinearLayout.LayoutParams(0,-2,1));
        TextView heading = addText(brand,"K-On!",43,Glass.INK,true);
        heading.setTypeface(Typeface.create("sans-serif-black",Typeface.ITALIC));
        heading.setLetterSpacing(-0.055f);
        heading.setIncludeFontPadding(false);
        TextView sub = addText(brand,"Houkago Live!!",18,Glass.INK,true);
        sub.setIncludeFontPadding(false);
        TextView version = addText(brand,"RECOMPILED   /   " + installedVersionName,11,Glass.BERRY,true);
        version.setLetterSpacing(0.06f);
        Glass.Record record = new Glass.Record(this);
        header.addView(record);

        LinearLayout hero = Glass.panel(intro,4,16);
        playStatusView = addText(hero,"",17,Glass.INK,true);
        playStatusView.setGravity(android.view.Gravity.CENTER);
        settingsSummaryView = addText(hero,"",14,Glass.MUTED,false);
        settingsSummaryView.setGravity(android.view.Gravity.CENTER);
        screenLimitView = addText(hero,"",12,Glass.MUTED,false);
        screenLimitView.setGravity(android.view.Gravity.CENTER);
        screenLimitView.setVisibility(View.GONE);
        primary = action(hero,getString(R.string.button_play),Glass.PLAY,true,v -> startGame());
        primary.setPadding(dp(18),dp(10),dp(52),dp(10));
        buildProgress = new ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal);
        buildProgress.setMax(100);
        buildProgress.setVisibility(View.GONE);
        hero.addView(buildProgress,new LinearLayout.LayoutParams(-1,-2));
        buildPhaseView = addText(hero,"",15,Glass.INK,false);
        buildPhaseView.setVisibility(View.GONE);
        cancelBuildButton = action(hero,getString(R.string.button_cancel_build),-1,false,v -> cancelPrepare());
        actionButtons.remove(cancelBuildButton);
        cancelBuildButton.setVisibility(View.GONE);
        progressBar = new ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal);
        progressBar.setIndeterminate(true);
        progressBar.setVisibility(View.GONE);
        hero.addView(progressBar,new LinearLayout.LayoutParams(-1,-2));
        statusView = addText(hero,"",14,Glass.MUTED,false);
        statusView.setVisibility(View.GONE);

        LinearLayout quick = new LinearLayout(this);
        quick.setBaselineAligned(false);
        menu.addView(quick,new LinearLayout.LayoutParams(-1,-2));
        Button settings = action(quick,getString(R.string.section_settings),Glass.SLIDERS,false,v -> openSettings());
        Button controls = action(quick,getString(R.string.controls_title),Glass.PAD,false,
                v -> startActivity(new Intent(this,ControlsActivity.class)));
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            int left = insets.getSystemWindowInsetLeft();
            int right = insets.getSystemWindowInsetRight();
            int width = getResources().getDisplayMetrics().widthPixels - left - right;
            boolean wide = width >= dp(700);
            int side = Math.max(dp(18), (width - dp(wide ? 960 : 560)) / 2);
            view.setPadding(left + side, insets.getSystemWindowInsetTop() + dp(wide ? 0 : 12),
                    right + side, insets.getSystemWindowInsetBottom() + dp(wide ? 8 : 24));
            root.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
            intro.setLayoutParams(new LinearLayout.LayoutParams(wide ? 0 : -1, -2, wide ? 1 : 0));
            LinearLayout.LayoutParams column = new LinearLayout.LayoutParams(wide ? 0 : -1, -2, wide ? 1 : 0);
            column.setMarginStart(wide ? dp(18) : 0);
            menu.setLayoutParams(column);
            int content = wide ? (width - 2 * side - dp(18)) / 2 : width - 2 * side;
            float font = getResources().getConfiguration().fontScale;
            boolean stack = content < dp(304) || font > 1.24f;
            int recordWidth = Math.min(dp(145), content - dp(Math.round(196 * font)));
            record.setVisibility(recordWidth >= dp(72) ? View.VISIBLE : View.GONE);
            record.setLayoutParams(new LinearLayout.LayoutParams(Math.max(0, recordWidth), dp(wide ? 128 : 152)));
            quick.setOrientation(stack ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
            for (Button b : new Button[]{settings,controls}) {
                LinearLayout.LayoutParams lp = stack ? new LinearLayout.LayoutParams(-1, -2)
                        : new LinearLayout.LayoutParams(0, -1, 1);
                lp.topMargin = dp(wide ? 8 : 14);
                if (!stack) {
                    if (b == settings) lp.setMarginEnd(dp(6));
                    else lp.setMarginStart(dp(6));
                }
                b.setLayoutParams(lp);
                b.setPadding(dp(12),dp(15),dp(12),dp(15));
                b.setGravity(android.view.Gravity.CENTER);
            }
            return insets;
        });

        LinearLayout list = Glass.panel(menu,14,7);
        row(list,getString(R.string.button_check_updates),Glass.UPDATE,v -> checkForUpdates());
        row(list,getString(R.string.button_release_notes),Glass.NEWS,
                v -> startActivity(new Intent(this,ReleaseBoardActivity.class)));
        row(list,getString(R.string.button_report_bug),Glass.BUG,
                v -> bugReportDialog = BugReportDialog.show(this, gameRoot, false));
        LinearLayout libraryPanel = section(list,getString(R.string.launcher_game_files),Glass.DISC);
        addText(libraryPanel,getString(R.string.compatible_roms_note),13,Glass.MUTED,false);
        installIsoButton = action(libraryPanel,getString(R.string.launcher_choose_iso),Glass.DISC,false,v -> pickIso());
        prepareButton = action(libraryPanel,getString(R.string.launcher_prepare_game),Glass.PLAY,false,v -> startPrepare());
        importGameButton = action(libraryPanel,getString(R.string.launcher_import_game),-1,false,v -> pickGamePack());
        action(libraryPanel,getString(R.string.launcher_import_textures),Glass.DISC,false,v -> {
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip"), REQUEST_TEXTURES);
            } catch (ActivityNotFoundException e) {
                setStatus(R.string.launcher_no_file_picker);
            }
        });
        addText(libraryPanel,getString(R.string.launcher_textures_note),14,Glass.MUTED,false);
        toggleTextures = action(libraryPanel,"", -1,false,v -> {
            try {
                TexturePack.toggle(gameRoot);
                refreshTextureButton();
            } catch (java.io.IOException e) { setStatus(describe(e)); }
        });
        refreshTextureButton();
        LinearLayout saves = section(list,getString(R.string.launcher_section_saves),Glass.SAVE);
        action(saves,getString(R.string.launcher_export_saves),-1,false,v -> startExport());
        action(saves,getString(R.string.launcher_import_saves),-1,false,v -> startImportPicker());
        action(saves,getString(R.string.launcher_unlock_all),-1,false,v -> prepareUnlockSaves());
        LinearLayout help = section(list,getString(R.string.launcher_section_help),Glass.HELP);
        action(help,getString(R.string.button_controls_help),Glass.PAD,false,v -> HelpDialog.show(this));
        action(help,getString(R.string.button_diagnostics),-1,false,v -> runDiagnostics());
        final String abi = Build.SUPPORTED_ABIS.length == 0 ? "?" : Build.SUPPORTED_ABIS[0];
        addText(help,getString(R.string.version_format,installedVersionName,installedVersionCode,
                Build.VERSION.RELEASE,Build.VERSION.SDK_INT,abi),13,Glass.MUTED,false);
        addText(help,getString(R.string.footer_no_game_data),13,Glass.MUTED,false);
        buildLogView = addText(help,"",12,Glass.MUTED,false);
        buildLogView.setTypeface(Typeface.MONOSPACE);
        buildLogView.setTextIsSelectable(true);
        buildLogView.setVisibility(View.GONE);
        diagnosticsView = addText(menu,"",13,Glass.INK,false);
        diagnosticsView.setTypeface(Typeface.MONOSPACE);
        diagnosticsView.setTextIsSelectable(true);
        diagnosticsView.setPadding(dp(14),dp(14),dp(14),dp(14));
        diagnosticsView.setBackground(Glass.surface(root,18,false));
        diagnosticsView.setVisibility(View.GONE);
        refreshPlayState();
        return scroll;
    }

    private Button action(LinearLayout parent,String text,int icon,boolean prominent,View.OnClickListener click) {
        Button b = new Button(this);
        Glass.style(b,prominent);
        b.setText(text);
        if (icon >= 0) Glass.symbol(b,icon,prominent?0xffffffff:Glass.BERRY);
        b.setOnClickListener(click);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin = dp(prominent?16:8);
        parent.addView(b,lp);
        actionButtons.add(b);
        return b;
    }

    private Button row(LinearLayout parent,String text,int icon,View.OnClickListener click) {
        Button b = action(parent,text,icon,false,click);
        b.setGravity(android.view.Gravity.START | android.view.Gravity.CENTER_VERTICAL);
        b.setBackground(new android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(0x20ae3776),
                Glass.surfaceStates(b,18,false),null));
        b.setCompoundDrawablePadding(dp(15));
        b.setLayoutParams(new LinearLayout.LayoutParams(-1,-2));
        return b;
    }

    private LinearLayout section(LinearLayout parent,String text,int icon) {
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(10),0,dp(10),dp(10));
        body.setVisibility(View.GONE);
        Button toggle = row(parent,text,icon,v -> {
            boolean open = body.getVisibility() != View.VISIBLE;
            body.setVisibility(open ? View.VISIBLE : View.GONE);
            Glass.disclosure((Button)v,open);
            v.setContentDescription(text
                    + getString(open ? R.string.section_expanded : R.string.section_collapsed));
        });
        Glass.disclosure(toggle,false);
        parent.addView(body,new LinearLayout.LayoutParams(-1,-2));
        return body;
    }

    private TextView addText(LinearLayout parent, String text, float sizeSp, int color, boolean bold) {
        final TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        if (bold) {
            view.setTypeface(Typeface.DEFAULT_BOLD);
        }
        final LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(6);
        parent.addView(view, params);
        return view;
    }

    private void setBusy(boolean value) {
        busy = value;
        for (Button button : actionButtons) {
            button.setEnabled(!value);
        }
        progressBar.setVisibility(value ? View.VISIBLE : View.GONE);
        progressBar.setIndeterminate(value);
        progressBar.setProgress(0);
        if (!value) {
            refreshPlayState();
            maybeShowPendingUpdate();
        }
    }

    private void setStatus(int text) {
        setStatus(getString(text));
    }

    private void setStatus(CharSequence text) {
        statusView.setVisibility(View.VISIBLE);
        statusView.setText(text);
        statusView.setTextColor(COLOR_TEXT);
        statusView.announceForAccessibility(text);
    }

    private void ui(Runnable action) {
        runOnUiThread(action);
    }

    // ------------------------------------------------------ startup dialogs

    private boolean anyDialogShowing() {
        return (languageDialog != null && languageDialog.isShowing())
                || (updateDialog != null && updateDialog.isShowing())
                || (notesDialog != null && notesDialog.isShowing())
                || (crashDialog != null && crashDialog.isShowing())
                || (bugReportDialog != null && bugReportDialog.isShowing());
    }

    /** Release notes once per version, then crash notice, then update notice. */
    private void showNextStartupDialog() {
        if (destroyed || isFinishing() || anyDialogShowing()) {
            return;
        }
        if (!notesFlowDone) {
            maybeShowReleaseNotes();
            return;
        }
        if (pendingCrashAlert) {
            pendingCrashAlert = false;
            showCrashDialog();
            return;
        }
        maybeShowPendingUpdate();
    }

    private void maybeShowReleaseNotes() {
        if (notesFlowDone || destroyed || isFinishing() || anyDialogShowing()
                || UiText.saved(gameRoot) == null) {
            return;
        }
        final boolean shouldShow = UpdatePolicy.shouldShowInstalledNotes(
                gameRoot, installedVersionName, hadPriorInstallation);
        if (!shouldShow) {
            if (GameSettings.get(gameRoot, UpdatePolicy.KEY_NOTES_SEEN) == null) {
                try {
                    UpdatePolicy.markNotesSeen(gameRoot, installedVersionName);
                } catch (IOException ignored) {
                    // The next launch retries; the clean-install marker is harmless.
                }
            }
            notesFlowDone = true;
            showNextStartupDialog();
            return;
        }
        String markdown = "";
        try {
            markdown = readAssetText("release_notes.md", 2 * 1024 * 1024);
        } catch (IOException ignored) {
        }
        final ReleaseNotes.Notes notes = ReleaseNotes.parse(markdown, UiText.language());
        if (notes.detail.isEmpty()) {
            try {
                UpdatePolicy.markNotesSeen(gameRoot, installedVersionName);
            } catch (IOException ignored) {
            }
            notesFlowDone = true;
            showNextStartupDialog();
            return;
        }
        try {
            UpdatePolicy.markNotesSeen(gameRoot, installedVersionName);
        } catch (IOException ignored) {
        }
        notesFlowDone = true;
        final boolean needsPrepare = UpdatePolicy.needsGamePrepare(
                isoInstalled(), moduleInstalled(), moduleProblem() != null);
        final boolean[] prepareAfterNotes = {false};
        notesDialog = ReleaseNotesDialog.show(this, installedVersionName, notes.detail,
                needsPrepare,
                () -> prepareAfterNotes[0] = true,
                () -> {
                    notesDialog = null;
                    if (destroyed) {
                        return;
                    }
                    if (prepareAfterNotes[0]) {
                        prepareAfterNotes[0] = false;
                        startPrepare();
                        return;
                    }
                    showNextStartupDialog();
                });
    }

    private String readAssetText(String name, int maxBytes) throws IOException {
        try (InputStream in = getAssets().open(name)) {
            final ByteArrayOutputStream out = new ByteArrayOutputStream();
            final byte[] buffer = new byte[8192];
            int read;
            int total = 0;
            while ((read = in.read(buffer)) > 0) {
                total += read;
                if (total > maxBytes) {
                    throw new IOException(UiText.tr("archivo de recursos demasiado grande",
                            "asset file too large"));
                }
                out.write(buffer, 0, read);
            }
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    private void checkCrashOnOpen() {
        final File marker = new File(getFilesDir(), CrashWatch.MARK_FILE);
        final Long lastMark = CrashWatch.readMark(marker);
        final File failure = new File(gameRoot, "ultimo_fallo.txt");
        final long failureModified = failure.isFile() && failure.length() > 0
                ? failure.lastModified() : 0L;
        final List<CrashWatch.Exit> exits = new ArrayList<>();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                final ActivityManager manager =
                        (ActivityManager) getSystemService(ACTIVITY_SERVICE);
                if (manager != null) {
                    final List<ApplicationExitInfo> reasons =
                            manager.getHistoricalProcessExitReasons(getPackageName(), 0, 10);
                    if (reasons != null) {
                        for (final ApplicationExitInfo info : reasons) {
                            if (info != null) {
                                exits.add(new CrashWatch.Exit(info.getTimestamp(), info.getReason()));
                            }
                        }
                    }
                }
            } catch (RuntimeException ignored) {
                // Older/restricted implementations: no historical exits available.
            }
        }
        final CrashWatch.Decision decision = CrashWatch.decide(
                lastMark, System.currentTimeMillis(), failureModified, exits);
        if (decision.firstRun) {
            try {
                CrashWatch.writeMark(marker, decision.mark);
            } catch (IOException ignored) {
            }
        }
        if (decision.alert) {
            pendingCrashAlert = true;
            pendingCrashMark = decision.mark;
        }
        // Android 8-10 have no ApplicationExitInfo: a marker left by a game
        // that never exited normally means it was killed while playing.
        final File inProgress = new File(getFilesDir(), CrashWatch.IN_PROGRESS_FILE);
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R && CrashWatch.gameInProgress(inProgress)) {
            pendingCrashAlert = true;
            pendingCrashMark = Math.max(pendingCrashMark,
                    Math.max(decision.mark, System.currentTimeMillis()));
        }
    }

    private void showCrashDialog() {
        if (crashDialog != null && crashDialog.isShowing()) {
            return;
        }
        if (pendingCrashMark > 0L) {
            try {
                CrashWatch.writeMark(new File(getFilesDir(), CrashWatch.MARK_FILE), pendingCrashMark);
            } catch (IOException ignored) {
            }
            pendingCrashMark = 0L;
        }
        CrashWatch.clearGameInProgress(new File(getFilesDir(), CrashWatch.IN_PROGRESS_FILE));
        final AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle(R.string.crash_title)
                .setMessage(R.string.crash_message)
                .setPositiveButton(R.string.crash_report,
                        (ignored, which) -> bugReportDialog = BugReportDialog.show(this, gameRoot, true))
                .setNegativeButton(R.string.crash_later, null)
                .create();
        dialog.setOnDismissListener(ignored -> {
            if (crashDialog == dialog) {
                crashDialog = null;
                showNextStartupDialog();
            }
        });
        crashDialog = dialog;
        dialog.show();
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).requestFocus();
    }

    // ---------------------------------------------------------------- updates

    /** Manual check: always reports its result and also shows skipped versions. */
    private void checkForUpdates() {
        if (busy) {
            return;
        }
        // The shared runtime is also present in public APKs; loading it must not block updates.
        setBusy(true);
        setStatus(R.string.status_checking);
        new Thread(() -> {
            try {
                final GithubReleases.Release release = GithubReleases.findLatest();
                if (release == null) {
                    ui(() -> {
                        setBusy(false);
                        setStatus(R.string.status_no_release);
                    });
                    return;
                }
                final UpdateManifest manifest = GithubReleases.fetchManifest(release.manifestUrl);
                if (!getPackageName().equals(manifest.applicationId)) {
                    throw new IllegalStateException(UiText.tr(
                            "el manifiesto pertenece a otra aplicación",
                            "the manifest belongs to another application"));
                }
                if (manifest.versionCode <= installedVersionCode) {
                    ui(() -> {
                        setBusy(false);
                        setStatus(getString(R.string.status_up_to_date,
                                installedVersionCode, release.tag, manifest.versionCode));
                    });
                    return;
                }
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.update_title, manifest.versionName));
                    pendingUpdateRelease = release;
                    pendingUpdateManifest = manifest;
                    pendingUpdateManual = true;
                    maybeShowPendingUpdate();
                });
            } catch (Exception error) {
                final String detail = describe(error);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_error, detail));
                });
            }
        }, "kon-update-check").start();
    }

    /** Background check at launcher open: never blocks and stays silent offline. */
    private void autoCheckForUpdates() {
        new Thread(() -> {
            try {
                final GithubReleases.Release release = GithubReleases.findLatest();
                if (release == null) {
                    return;
                }
                final UpdateManifest manifest = GithubReleases.fetchManifest(release.manifestUrl);
                if (!getPackageName().equals(manifest.applicationId)) {
                    return;
                }
                if (manifest.versionCode <= installedVersionCode) {
                    return;
                }
                ui(() -> {
                    // Busy/buildRunning only delay the prompt: keep it pending
                    // and maybeShowPendingUpdate() shows it once free.
                    if (!UpdatePolicy.shouldAutoShowUpdate(
                            UpdatePolicy.autoUpdatesEnabled(gameRoot),
                            installedVersionCode, manifest.versionCode, release.tag,
                            UpdatePolicy.skippedVersion(gameRoot),
                            UPDATE_SHOWN_THIS_SESSION.contains(release.tag),
                            false)) {
                        return;
                    }
                    if (pendingUpdateRelease == null) {
                        pendingUpdateRelease = release;
                        pendingUpdateManifest = manifest;
                        pendingUpdateManual = false;
                    }
                    maybeShowPendingUpdate();
                });
            } catch (Exception ignored) {
                // No connection or GitHub unavailable: an automatic check shows no error.
            }
        }, "kon-auto-update-check").start();
    }

    private void maybeShowPendingUpdate() {
        if (pendingUpdateRelease == null || pendingUpdateManifest == null) {
            return;
        }
        if (busy || buildRunning || destroyed || isFinishing() || !resumed || !hasWindowFocus()) {
            return;
        }
        if (anyDialogShowing()) {
            return;
        }
        final GithubReleases.Release release = pendingUpdateRelease;
        final UpdateManifest manifest = pendingUpdateManifest;
        final boolean manual = pendingUpdateManual;
        if (!manual && !UpdatePolicy.shouldAutoShowUpdate(
                UpdatePolicy.autoUpdatesEnabled(gameRoot),
                installedVersionCode, manifest.versionCode, release.tag,
                UpdatePolicy.skippedVersion(gameRoot),
                UPDATE_SHOWN_THIS_SESSION.contains(release.tag), false)) {
            pendingUpdateRelease = null;
            pendingUpdateManifest = null;
            pendingUpdateManual = false;
            return;
        }
        pendingUpdateRelease = null;
        pendingUpdateManifest = null;
        pendingUpdateManual = false;
        UPDATE_SHOWN_THIS_SESSION.add(release.tag);
        final ReleaseNotes.Notes notes = ReleaseNotes.parse(release.body, UiText.language());
        final UpdatePromptDialog.Info info = new UpdatePromptDialog.Info(
                installedVersionName, installedVersionCode,
                manifest.versionName, manifest.versionCode, release.tag, manifest.size,
                notes.summary, notes.detail, UpdatePolicy.autoUpdatesEnabled(gameRoot));
        updateDialog = UpdatePromptDialog.show(this, info, new UpdatePromptDialog.Listener() {
            @Override
            public void onInstall() {
                downloadAndInstall(release, manifest);
            }

            @Override
            public void onLater() {
                // Remembered for this process session; next launch may ask again.
            }

            @Override
            public void onSkip() {
                try {
                    UpdatePolicy.setSkippedVersion(gameRoot, release.tag);
                } catch (IOException error) {
                    setStatus(getString(R.string.status_error, describe(error)));
                }
            }

            @Override
            public void onAutoUpdatesChanged(boolean enabled) {
                try {
                    UpdatePolicy.setAutoUpdatesEnabled(gameRoot, enabled);
                } catch (IOException error) {
                    setStatus(getString(R.string.status_error, describe(error)));
                }
            }

            @Override
            public void onClosed() {
                updateDialog = null;
                showNextStartupDialog();
            }
        });
    }

    private void downloadAndInstall(GithubReleases.Release release, UpdateManifest manifest) {
        setBusy(true);
        progressBar.setIndeterminate(false);
        progressBar.setProgress(0);
        setStatus(getString(R.string.status_downloading, manifest.versionName));
        new Thread(() -> {
            try {
                final File apk = GithubReleases.downloadApk(this, release, manifest,
                        percent -> ui(() -> progressBar.setProgress(percent)));
                ui(() -> setStatus(R.string.status_verifying));
                GithubReleases.verifyApk(this, apk, manifest);
                ui(() -> {
                    setBusy(false);
                    setStatus(R.string.status_verified);
                    installVerifiedApk(apk);
                });
            } catch (Exception error) {
                final String detail = describe(error);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_error, detail));
                });
            }
        }, "kon-update-download").start();
    }

    private void installVerifiedApk(File apk) {
        if (!getPackageManager().canRequestPackageInstalls()) {
            setStatus(R.string.status_install_permission);
            new AlertDialog.Builder(this)
                    .setTitle(R.string.install_permission_title)
                    .setMessage(R.string.install_permission_message)
                    .setPositiveButton(R.string.button_open_settings, (dialog, which) -> {
                        try {
                            startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                                    Uri.parse("package:" + getPackageName())));
                        } catch (ActivityNotFoundException error) {
                            setStatus(getString(R.string.status_error, describe(error)));
                        }
                    })
                    .setNegativeButton(R.string.cancel, null)
                    .show();
            return;
        }
        try {
            UpdateInstaller.install(this, apk);
            setStatus(R.string.status_install_prompt);
        } catch (Exception error) {
            setStatus(getString(R.string.status_error, describe(error)));
        }
    }

    // ----------------------------------------------------------- saves (SAF)

    private void startExport() {
        if (busy) {
            return;
        }
        final String stamp = new SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(new Date());
        final Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("application/zip");
        intent.putExtra(Intent.EXTRA_TITLE, "kon-houkago-saves-" + stamp + ".zip");
        try {
            startActivityForResult(intent, REQUEST_EXPORT);
        } catch (ActivityNotFoundException error) {
            setStatus(getString(R.string.status_error,
                    UiText.tr("no hay ninguna app para elegir el archivo de destino",
                            "there is no app to choose the destination file")));
        }
    }

    private void startImportPicker() {
        if (busy) {
            return;
        }
        final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{
                "application/zip", "application/x-zip-compressed", "application/octet-stream"});
        try {
            startActivityForResult(intent, REQUEST_IMPORT);
        } catch (ActivityNotFoundException error) {
            setStatus(getString(R.string.status_error,
                    UiText.tr("no hay ninguna app para elegir el archivo de partidas",
                            "there is no app to choose the saves file")));
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            if (requestCode == REQUEST_IMPORT) {
                setStatus(R.string.status_import_cancelled);
            }
            return;
        }
        final Uri uri = data.getData();
        if (requestCode == REQUEST_EXPORT) {
            runExport(uri);
        } else if (requestCode == REQUEST_GAME_PACK) {
            installGamePack(uri);
        } else if (requestCode == REQUEST_ISO) {
            installIso(uri);
        } else if (requestCode == REQUEST_TEXTURES) {
            setBusy(true);
            setStatus(R.string.textures_checking);
            new Thread(() -> {
                try (java.io.InputStream input = getContentResolver().openInputStream(uri)) {
                    if (input == null) throw new java.io.IOException(
                            UiText.tr("No se pudo abrir el ZIP.", "Could not open the ZIP."));
                    int count = TexturePack.install(gameRoot, input);
                    ui(() -> {
                        setBusy(false);
                        refreshTextureButton();
                        setStatus(getString(R.string.textures_installed, count));
                    });
                } catch (Exception e) {
                    ui(() -> { setBusy(false); setStatus(getString(R.string.textures_failed, describe(e))); });
                }
            }, "kon-textures").start();
        } else if (requestCode == REQUEST_IMPORT) {
            new AlertDialog.Builder(this)
                    .setTitle(R.string.import_confirm_title)
                    .setMessage(R.string.import_confirm_message)
                    .setPositiveButton(R.string.button_import_confirm,
                            (dialog, which) -> runImport(uri))
                    .setNegativeButton(R.string.cancel,
                            (dialog, which) -> setStatus(R.string.status_import_cancelled))
                    .show();
        }
    }

    private void refreshTextureButton() {
        boolean enabled = TexturePack.folder(gameRoot,true).isDirectory();
        toggleTextures.setVisibility(enabled || TexturePack.folder(gameRoot,false).isDirectory()
                ? View.VISIBLE : View.GONE);
        toggleTextures.setText(enabled ? R.string.textures_disable : R.string.textures_enable);
    }

    private void runExport(Uri uri) {
        setBusy(true);
        setStatus(R.string.status_exporting);
        new Thread(() -> {
            try {
                final int files = SaveArchive.exportDocument(gameRoot, getCacheDir(),
                        () -> getContentResolver().openOutputStream(uri, "wt"));
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_export_done, files));
                });
            } catch (Exception error) {
                final String detail = describe(error);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_error, detail));
                });
            }
        }, "kon-export").start();
    }

    private void runImport(Uri uri) {
        setBusy(true);
        setStatus(R.string.status_importing);
        new Thread(() -> {
            try (InputStream input = getContentResolver().openInputStream(uri)) {
                if (input == null) throw new IOException(
                        UiText.tr("No se pudo abrir la copia de seguridad.",
                                "Could not open the backup."));
                final SaveArchive.ImportResult result = SaveArchive.importFrom(gameRoot, getCacheDir(), input);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_import_done, result.files,
                            result.backup.getAbsolutePath()));
                });
            } catch (Exception error) {
                final String detail = describe(error);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.status_error, detail));
                });
            }
        }, "kon-import").start();
    }

    // GameActivity runs in this same process: while the game is in front this
    // activity is paused (resumed == false), so the unlock action can only run
    // when the game is stopped. All file work happens on background threads.
    private File saveDataFile() {
        return new File(gameRoot,
                "userdata/ms0/PSP/SAVEDATA/ULJM05709SYSTEM00/SYSTEM.DAT.konpc");
    }

    private void showSaveMessage(int titleRes, CharSequence message) {
        if (isFinishing() || isDestroyed()) {
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(titleRes)
                .setMessage(message)
                .setPositiveButton(android.R.string.ok, null)
                .show();
    }

    private void prepareUnlockSaves() {
        if (busy || buildRunning || !resumed || isFinishing()) {
            return;
        }
        setBusy(true);
        setStatus(R.string.unlock_status_checking);
        final File save = saveDataFile();
        new Thread(() -> {
            SaveUnlock.Prepared prepared = null;
            boolean missing = false;
            String error = null;
            try {
                prepared = SaveUnlock.prepare(save);
            } catch (SaveUnlock.MissingSaveException | SaveUnlock.NoUsedSlotException absent) {
                missing = true;
            } catch (Exception failure) {
                error = describe(failure);
            }
            final SaveUnlock.Prepared ready = prepared;
            final boolean noSave = missing;
            final String detail = error;
            ui(() -> {
                setBusy(false);
                // The check is over: its status line must not stay behind the answer.
                statusView.setVisibility(View.GONE);
                if (noSave) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_no_save));
                } else if (detail != null) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_failed, detail));
                } else if (ready == null) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_failed, "?"));
                } else if (!ready.outcome.modified) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_already_complete));
                } else {
                    confirmUnlockSaves(ready);
                }
            });
        }, "kon-unlock-check").start();
    }

    private void confirmUnlockSaves(SaveUnlock.Prepared prepared) {
        new AlertDialog.Builder(this)
                .setTitle(R.string.unlock_confirm_title)
                .setMessage(R.string.unlock_confirm_message)
                .setPositiveButton(R.string.unlock_confirm_action,
                        (dialog, which) -> applyUnlockSaves(prepared))
                .setNegativeButton(R.string.cancel, null)
                .show();
    }

    private void applyUnlockSaves(SaveUnlock.Prepared prepared) {
        if (busy || buildRunning || !resumed || isFinishing()) {
            return;
        }
        setBusy(true);
        setStatus(R.string.unlock_status_working);
        final String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        new Thread(() -> {
            SaveUnlock.FileResult result = null;
            String error = null;
            try {
                result = SaveUnlock.apply(prepared, new File(gameRoot, "userdata/backups"), stamp);
            } catch (Exception failure) {
                error = describe(failure);
            }
            final SaveUnlock.FileResult done = result;
            final String detail = error;
            ui(() -> {
                setBusy(false);
                statusView.setVisibility(View.GONE);
                if (detail != null) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_failed, detail));
                } else if (done == null) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_failed, "?"));
                } else if (!done.modified || done.backup == null) {
                    showSaveMessage(R.string.launcher_unlock_all,
                            getString(R.string.unlock_already_complete));
                } else {
                    final String message = getString(R.string.unlock_done,
                            gameRoot.toPath().relativize(done.backup.toPath()).toString());
                    setStatus(message);
                    showSaveMessage(R.string.unlock_done_title, message);
                }
            });
        }, "kon-unlock-write").start();
    }

    // ----------------------------------------------------------- diagnostics

    private void runDiagnostics() {
        if (busy) {
            return;
        }
        setBusy(true);
        setStatus(R.string.status_diagnostics_running);
        diagnosticsView.setVisibility(View.VISIBLE);
        diagnosticsView.setText("…");
        new Thread(() -> {
            String report;
            try {
                report = KonProbe.run(getCacheDir().getAbsolutePath());
            } catch (Throwable error) {
                report = "FAIL: " + UiText.tr("no se pudo cargar libkon_probe.so",
                        "could not load libkon_probe.so") + "\n" + describe(error);
            }
            final String text = report;
            final boolean failed = text.contains("FAIL");
            ui(() -> {
                diagnosticsView.setText(text);
                diagnosticsView.setTextColor(failed ? COLOR_FAIL : COLOR_OK);
                setBusy(false);
                setStatus(failed ? R.string.status_diagnostics_fail
                        : R.string.status_diagnostics_pass);
            });
        }, "kon-diagnostics").start();
    }

    // ---------------------------------------------------------------- game

    private void prepareGameRoot() {
        new File(gameRoot, "config").mkdirs();
        new File(gameRoot, "userdata/ms0").mkdirs();
        new File(gameRoot, "analysis/executables").mkdirs();
        new File(gameRoot, "modules").mkdirs();
    }

    private boolean elfInstalled() {
        final File elf = new File(gameRoot, "analysis/executables/pkon.elf");
        return elf.isFile() && elf.length() > 1024L * 1024L;
    }

    private boolean isoInstalled() {
        return !GameSettings.installedLanguages(gameRoot).isEmpty();
    }

    private boolean moduleInstalled() {
        final File module = new File(gameRoot, "modules/libkon_game.so");
        return module.isFile() && module.length() > 1024L * 1024L;
    }

    private String modulePath() {
        return new File(gameRoot, "modules/libkon_game.so").getAbsolutePath();
    }

    private String gameLanguage() {
        final String saved = GameSettings.language(gameRoot);
        final List<String> installed = GameSettings.installedLanguages(gameRoot);
        if (saved != null && installed.contains(saved)) {
            return saved;
        }
        if (installed.contains(GameSettings.EN)) {
            return GameSettings.EN;
        }
        return installed.isEmpty() ? GameSettings.JA : installed.get(0);
    }

    private String languageLabel(String language) {
        if (GameSettings.JA.equals(language)) {
            return getString(R.string.settings_language_ja);
        }
        if (GameSettings.EN.equals(language)) {
            return getString(R.string.settings_language_en);
        }
        return language;
    }

    private int detectedScreenHz() {
        final int detected = VideoDisplay.maxRefreshHz(this);
        if (detected > 0) {
            return detected;
        }
        return VideoAuto.positiveInt(GameSettings.get(gameRoot, VideoAuto.SCREEN_HZ));
    }

    private int detectedScreenHeight() {
        final int detected = VideoDisplay.shortSidePx(this);
        if (detected > 0) {
            return detected;
        }
        return VideoAuto.positiveInt(GameSettings.get(gameRoot, VideoAuto.SCREEN_HEIGHT));
    }

    private void refreshSettingsSummary() {
        if (settingsSummaryView == null) {
            return;
        }
        final String savedRenderer = GameSettings.get(gameRoot, "renderer");
        final boolean cpu = "cpu".equals(savedRenderer);
        final boolean automatic = VideoAuto.isAutomatic(gameRoot);
        final VideoAuto.Prediction predicted = automatic
                ? VideoAuto.predict(gameRoot, detectedScreenHz(), detectedScreenHeight())
                : null;
        int scale = 1;
        if (automatic) {
            scale = predicted.scale;
        } else {
            try {
                final String s = GameSettings.get(gameRoot, "internal_scale");
                if (s != null) scale = Math.max(1, Math.min(4, Integer.parseInt(s.trim())));
            } catch (NumberFormatException ignored) {
            }
        }
        int fps;
        if (automatic) {
            fps = predicted.fps;
        } else {
            fps = cpu ? 30 : 60;
            try {
                final String f = GameSettings.get(gameRoot, "logic_fps");
                if (f != null) fps = Math.max(30, Math.min(240, Integer.parseInt(f.trim())));
            } catch (NumberFormatException ignored) {
            }
        }
        final String videoLabel = cpu ? "CPU" : ("Vulkan " + scale + "×");
        String language = gameLanguage();
        String label = GameSettings.EN.equals(language) ? getString(R.string.settings_summary_language_en)
                : GameSettings.JA.equals(language) ? getString(R.string.settings_summary_language_ja)
                : languageLabel(language);
        if (automatic) {
            settingsSummaryView.setText(label + "   ·   "
                    + getString(R.string.settings_summary_auto) + "   ·   "
                    + fps + " FPS   ·   " + videoLabel);
        } else {
            settingsSummaryView.setText(label + "   ·   " + fps + " FPS   ·   " + videoLabel);
        }
    }

    private void refreshScreenLimitNotice() {
        if (screenLimitView == null) {
            return;
        }
        final int displayHz = detectedScreenHz();
        final int peakHz = VideoAuto.limitedPeakHz(displayHz,
                VideoAuto.effectiveLimit(VideoDisplay.peakRefreshLimit(getContentResolver()),
                        VideoAuto.positiveInt(GameSettings.get(gameRoot, VideoAuto.PANEL_HZ))));
        if (peakHz <= 0) {
            screenLimitView.setVisibility(View.GONE);
            return;
        }
        screenLimitView.setText(getString(R.string.screen_limited_notice, displayHz, peakHz));
        screenLimitView.setVisibility(View.VISIBLE);
    }

    private void openSettings() {
        startActivity(new Intent(this, SettingsActivity.class));
    }

    private void refreshPlayState() {
        if (playStatusView == null) return;
        refreshSettingsSummary();
        refreshScreenLimitNotice();
        boolean available = gameLibraryLoaded && !busy && !buildRunning;
        boolean iso = gameLibraryLoaded && isoInstalled();
        boolean module = iso && moduleInstalled();
        String problem = module ? moduleProblem() : null;
        installIsoButton.setEnabled(available);
        importGameButton.setEnabled(available && iso);
        prepareButton.setEnabled(available && iso);
        primary.setEnabled(available);
        primary.setVisibility(buildRunning || !gameLibraryLoaded ? View.GONE : View.VISIBLE);
        settingsSummaryView.setVisibility(View.VISIBLE);
        playStatusView.setTextColor(Glass.INK);
        if (!gameLibraryLoaded) {
            playStatusView.setText(R.string.play_no_library);
            settingsSummaryView.setVisibility(View.GONE);
            if (screenLimitView != null) screenLimitView.setVisibility(View.GONE);
        } else if (buildRunning) {
            playStatusView.setText(R.string.prepare_started);
        } else if (!iso) {
            playStatusView.setText(R.string.iso_pick_title);
            settingsSummaryView.setText(R.string.compatible_roms_short);
            primary.setText(R.string.launcher_choose_iso);
            Glass.symbol(primary,Glass.DISC,0xffffffff);
            primary.setOnClickListener(v -> pickIso());
        } else if (!module || problem != null) {
            playStatusView.setText(problem == null ? getString(R.string.play_status_can_prepare) : problem);
            primary.setText(R.string.launcher_prepare_game);
            Glass.symbol(primary,Glass.PLAY,0xffffffff);
            primary.setOnClickListener(v -> startPrepare());
        } else {
            playStatusView.setText(R.string.play_status_ready);
            playStatusView.setTextColor(0xff126658);
            primary.setText(R.string.button_play);
            Glass.symbol(primary,Glass.PLAY,0xffffffff);
            primary.setOnClickListener(v -> startGame());
        }
    }

    /**
     * Why the installed module cannot be used, or null when it is fine.
     * A module imported as game.kon has no metadata and is accepted (legacy path);
     * a module built here records its ABI, ISO hash and toolchain.
     */
    private String moduleProblem() {
        final File metadata = new File(gameRoot, "modules/libkon_game.json");
        if (!metadata.isFile()) {
            return null;
        }
        try {
            if (metadata.length() > 64L * 1024L) {
                return getString(R.string.module_invalid);
            }
            final String text = new String(java.nio.file.Files.readAllBytes(metadata.toPath()), "UTF-8");
            final JSONObject json = new JSONObject(text);
            if (!GameBuilder.MODULE_ABI.equals(json.optString("abi", ""))) {
                return getString(R.string.module_abi_mismatch);
            }
            final String actual = currentElfHash();
            if (actual == null) {
                return getString(R.string.play_missing_elf);
            }
            if (!actual.equalsIgnoreCase(json.optString("elf_sha256", ""))) {
                return getString(R.string.module_stale);
            }
            if (!GameBuilder.LOGIC_PATCH_VERSION.equals(json.optString("fps_patch_version", ""))) {
                return getString(R.string.module_patch_stale);
            }
            return null;
        } catch (Exception error) {
            return getString(R.string.module_invalid);
        }
    }

    private String currentElfHash() {
        final File elf = new File(gameRoot, "analysis/executables/pkon.elf");
        if (!elf.isFile()) {
            return null;
        }
        final long stamp = elf.length() * 31L + elf.lastModified();
        if (elfHash != null && stamp == elfHashStamp) {
            return elfHash;
        }
        try {
            elfHash = TuCache.sha256(elf);
            elfHashStamp = stamp;
            return elfHash;
        } catch (Exception error) {
            return null;
        }
    }

    private void startGame() {
        if (!gameLibraryLoaded) {
            new AlertDialog.Builder(this).setMessage(R.string.play_no_library)
                    .setPositiveButton(android.R.string.ok, null).show();
            return;
        }
        if (!moduleInstalled() || !elfInstalled() || !isoInstalled()) {
            refreshPlayState();
            new AlertDialog.Builder(this)
                    .setMessage(!moduleInstalled() ? R.string.play_missing_module
                            : !elfInstalled() ? R.string.play_missing_elf : R.string.play_missing_iso)
                    .setPositiveButton(android.R.string.ok, null).show();
            return;
        }
        final String problem = moduleProblem();
        if (problem != null) {
            new AlertDialog.Builder(this).setTitle(R.string.button_play)
                    .setMessage(problem)
                    .setPositiveButton(android.R.string.ok, null).show();
            refreshPlayState();
            return;
        }
        final Intent intent = new Intent(this, GameActivity.class)
                .putExtra(GameActivity.EXTRA_ROOT, gameRoot.getAbsolutePath())
                .putExtra(GameActivity.EXTRA_LANGUAGE, gameLanguage())
                .putExtra(GameActivity.EXTRA_MODULE, modulePath());
        startActivity(intent);
    }

    // ------------------------------------------------------- prepare on device

    private File buildStatusFile() {
        return new File(gameRoot, "recomp_cache/status.json");
    }

    private File buildLogFile() {
        return new File(gameRoot, "recomp_cache/compilacion.log");
    }

    private void startPrepare() {
        if (busy || buildRunning) {
            return;
        }
        if (!isoInstalled()) {
            setStatus(R.string.play_missing_iso);
            return;
        }
        final String missing = GameBuilder.missingBinaries(this);
        if (missing != null) {
            new AlertDialog.Builder(this)
                    .setTitle(R.string.button_prepare_game)
                    .setMessage(getString(R.string.prepare_missing_tools, missing))
                    .setPositiveButton(android.R.string.ok, null)
                    .show();
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQUEST_NOTIFICATIONS);
        }
        setStatus(R.string.prepare_started);
        buildRunning = true;
        buildProgress.setIndeterminate(true);
        buildProgress.setProgress(0);
        buildProgress.setVisibility(View.VISIBLE);
        buildPhaseView.setText(R.string.build_phase_toolchain);
        buildPhaseView.setVisibility(View.VISIBLE);
        cancelBuildButton.setVisibility(View.VISIBLE);
        refreshPlayState();
        try {
            startForegroundService(BuildService.prepareIntent(this));
        } catch (RuntimeException error) {
            buildRunning = false;
            renderBuild(BuildStatus.read(buildStatusFile()), "");
            setStatus(getString(R.string.build_error, describe(error)));
            return;
        }
        startBuildPolling();
    }

    private void cancelPrepare() {
        startService(BuildService.cancelIntent(this));
        setStatus(R.string.build_cancelling);
    }

    private void refreshBuildState() {
        final BuildStatus status = BuildStatus.read(buildStatusFile());
        buildRunning = buildActive(status);
        renderBuild(status, BuildStatus.tail(buildLogFile(), 1200));
    }

    /** A status from a killed process is stale, not an active build. */
    private static boolean buildActive(BuildStatus status) {
        return status.active() && (GameBuilder.isRunning() || BuildService.isRunning());
    }

    private void startBuildPolling() {
        pollingBuild = true;
        if (buildPoller != null && buildPoller.isAlive()) {
            return;
        }
        buildPoller = new Thread(() -> {
            try {
                Thread.sleep(800L);
            } catch (InterruptedException interrupted) {
                return;
            }
            while (pollingBuild) {
                final BuildStatus status = BuildStatus.read(buildStatusFile());
                final String tail = BuildStatus.tail(buildLogFile(), 1200);
                final boolean active = buildActive(status);
                // Polling ends on the UI thread, after the last render: the
                // final status text is only shown while still polling.
                ui(() -> {
                    renderBuild(status, tail);
                    if (!active) {
                        pollingBuild = false;
                    }
                });
                try {
                    Thread.sleep(500L);
                } catch (InterruptedException interrupted) {
                    return;
                }
            }
        }, "kon-build-poll");
        buildPoller.setDaemon(true);
        buildPoller.start();
    }

    private void renderBuild(BuildStatus status, String tail) {
        final boolean active = buildActive(status);
        buildRunning = active;
        buildProgress.setIndeterminate(status.total <= 0);
        buildProgress.setVisibility(active ? View.VISIBLE : View.GONE);
        buildPhaseView.setVisibility(active ? View.VISIBLE : View.GONE);
        cancelBuildButton.setVisibility(active ? View.VISIBLE : View.GONE);
        if (active) {
            if (status.total > 0) {
                buildProgress.setProgress(status.percent());
            }
            buildPhaseView.setText(status.phaseLabel(this));
        }
        final boolean showLog = (active || BuildStatus.PHASE_ERROR.equals(status.phase)
                || status.active())
                && tail != null && !tail.trim().isEmpty();
        buildLogView.setVisibility(showLog ? View.VISIBLE : View.GONE);
        if (showLog) {
            buildLogView.setText(tail);
        }
        if (!active) {
            if (status.active()) {
                setStatus(R.string.build_interrupted);
            } else if (BuildStatus.PHASE_DONE.equals(status.phase)) {
                if (pollingBuild) setStatus(R.string.build_done);
            } else if (BuildStatus.PHASE_CANCELLED.equals(status.phase)) {
                setStatus(R.string.build_cancelled);
            } else if (BuildStatus.PHASE_ERROR.equals(status.phase)) {
                setStatus(getString(R.string.build_error,
                        status.error == null ? "" : status.error));
            }
        }
        refreshPlayState();
        if (!active) {
            showNextStartupDialog();
        }
    }

    private void pickIso() {
        if (!gameLibraryLoaded) {
            new AlertDialog.Builder(this).setMessage(R.string.play_no_library)
                    .setPositiveButton(android.R.string.ok, null).show();
            return;
        }
        final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, REQUEST_ISO);
        } catch (ActivityNotFoundException error) {
            setStatus(getString(R.string.iso_error,
                    UiText.tr("no hay selector de archivos", "there is no file picker")));
        }
    }

    private void pickGamePack() {
        if (!gameLibraryLoaded) {
            new AlertDialog.Builder(this).setMessage(R.string.play_no_library)
                    .setPositiveButton(android.R.string.ok, null).show();
            return;
        }
        final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        try {
            startActivityForResult(intent, REQUEST_GAME_PACK);
        } catch (ActivityNotFoundException error) {
            setStatus(getString(R.string.game_pack_error,
                    UiText.tr("no hay selector de archivos", "there is no file picker")));
        }
    }

    private void installGamePack(Uri uri) {
        setBusy(true);
        setStatus(R.string.game_pack_importing);
        new Thread(() -> {
            try (InputStream input = getContentResolver().openInputStream(uri)) {
                if (input == null) throw new IOException(
                        UiText.tr("No se pudo abrir el paquete de juego.",
                                "Could not open the game pack."));
                final String abi = GamePack.supportedAbi(Build.SUPPORTED_ABIS);
                final int files = GamePack.importFrom(input, gameRoot, abi);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.game_pack_done, files));
                    refreshPlayState();
                });
            } catch (Exception error) {
                final String detail = describe(error);
                ui(() -> {
                    setBusy(false);
                    setStatus(getString(R.string.game_pack_error, detail));
                });
            }
        }, "kon-game-pack").start();
    }

    // Called by android_iso.cpp on the installation worker. Native code
    // checks the resulting file's identity before publishing the directory.
    private boolean verifyStagedExecutable(String path) {
        File candidate = new File(path);
        File verified = new File(candidate.getParentFile(), "eboot.check");
        try {
            File tool = new File(getApplicationInfo().nativeLibraryDir,"libkon_pspdecrypt.so");
            if (verified.exists() && !verified.delete()) return false;
            Process p = new ProcessBuilder(tool.getPath(), path, "-o", verified.getPath())
                    .redirectErrorStream(true).redirectOutput(new File("/dev/null")).start();
            if (!p.waitFor(30, java.util.concurrent.TimeUnit.SECONDS)) {
                p.destroyForcibly();
                return false;
            }
            return p.exitValue()==0 && verified.isFile() && verified.renameTo(candidate);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        } catch (IOException e) {
            return false;
        } finally {
            verified.delete();
        }
    }

    private void installIso(Uri uri) {
        ParcelFileDescriptor descriptor = null;
        try {
            descriptor = getContentResolver().openFileDescriptor(uri, "r");
            if (descriptor == null) {
                throw new IOException(UiText.tr("no se pudo abrir la ISO", "could not open the ISO"));
            }
            final ParcelFileDescriptor handle = descriptor;
            final int fd = handle.getFd();
            setBusy(true);
            setStatus(R.string.iso_installing);
            new Thread(() -> {
                final String result;
                try {
                    result = nativeInstallIso(fd, gameRoot.getAbsolutePath());
                } finally {
                    try {
                        handle.close();
                    } catch (IOException ignored) {
                    }
                }
                ui(() -> {
                    setBusy(false);
                    if (result != null && result.startsWith("ERROR:")) {
                        final String detail = result.substring(6).trim();
                        setStatus(getString(R.string.iso_error, detail));
                        new AlertDialog.Builder(this)
                                .setTitle(R.string.iso_error_title)
                                .setMessage(detail)
                                .setPositiveButton(android.R.string.ok, null)
                                .show();
                    } else {
                        final String lang = (result == null || result.isEmpty()) ? GameSettings.EN : result;
                        if (!GameSettings.setLanguage(gameRoot, lang)) {
                            GameSettings.ensureLanguage(gameRoot, lang);
                        }
                        setStatus(getString(R.string.iso_installed, languageLabel(lang)));
                        refreshSettingsSummary();
                        refreshPlayState();
                    }
                });
            }, "kon-iso").start();
        } catch (Exception error) {
            if (descriptor != null) {
                try {
                    descriptor.close();
                } catch (IOException ignored) {
                }
            }
            setBusy(false);
            setStatus(getString(R.string.iso_error, describe(error)));
        }
    }

    // ---------------------------------------------------------------- helpers

    private int dp(int value) {
        return (int) (value * getResources().getDisplayMetrics().density + 0.5f);
    }

    private static String formatSize(long bytes) {
        if (bytes >= 1024L * 1024L) {
            return String.format(Locale.ROOT, "%.1f MB", bytes / 1048576.0);
        }
        return String.format(Locale.ROOT, "%d KB", Math.max(1L, bytes / 1024L));
    }

    private String describe(Throwable error) {
        return ErrorText.describe(this, error);
    }
}
