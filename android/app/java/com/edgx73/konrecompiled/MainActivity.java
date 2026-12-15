package com.edgx73.konrecompiled;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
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

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.security.MessageDigest;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;

/**
 * Launcher activity of K-On! Houkago Live!! Recompiled for Android.
 *
 * <p>It contains no game data: ISO extraction, on-device module preparation (or
 * game.kon import), settings, updater (GitHub releases, SHA-256 and signature
 * checks, PackageInstaller), SAF export/import of userdata/config, and the
 * native PSPRecomp decoder diagnostic.
 */
public final class MainActivity extends Activity {
    private static final int REQUEST_EXPORT = 1001;
    private static final int REQUEST_IMPORT = 1002;
    private static final int REQUEST_ISO = 1003;
    private static final int REQUEST_GAME_PACK = 1004;
    private static final int REQUEST_NOTIFICATIONS = 1005;
    private static final int REQUEST_TEXTURES = 1006;
    private Button toggleTextures;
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
        prepareGameRoot();
        setContentView(buildUi());
        handleIntentAction(getIntent());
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
        refreshBuildState();
        if (buildRunning) {
            startBuildPolling();
        }
        refreshPlayState();
    }

    @Override
    protected void onPause() {
        pollingBuild = false;
        super.onPause();
    }

    /** Allows the emulator/CI to trigger an action with ``--es action diagnostics|update``. */
    private void handleIntentAction(Intent intent) {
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
        primary = action(hero,"Jugar",Glass.PLAY,true,v -> startGame());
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
        Button settings = action(quick,"Ajustes",Glass.SLIDERS,false,v -> openSettings());
        Button controls = action(quick,"Controles",Glass.PAD,false,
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
        LinearLayout libraryPanel = section(list,"Archivos del juego",Glass.DISC);
        addText(libraryPanel,getString(R.string.compatible_roms_note),13,Glass.MUTED,false);
        installIsoButton = action(libraryPanel,"Elegir ISO / CSO",Glass.DISC,false,v -> pickIso());
        prepareButton = action(libraryPanel,"Preparar juego",Glass.PLAY,false,v -> startPrepare());
        importGameButton = action(libraryPanel,"Importar game.kon",-1,false,v -> pickGamePack());
        action(libraryPanel,"Importar texturas HD (ZIP)",Glass.DISC,false,v -> {
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip"), REQUEST_TEXTURES);
            } catch (ActivityNotFoundException e) {
                setStatus("Necesitas un selector de archivos para elegir el ZIP.");
            }
        });
        addText(libraryPanel,"Opcional. El ZIP debe contener textures.ini y la carpeta textures con los PNG. Solo se aplican las coincidencias en Vulkan a partir de 2×.",14,Glass.MUTED,false);
        toggleTextures = action(libraryPanel,"", -1,false,v -> {
            try {
                TexturePack.toggle(gameRoot);
                refreshTextureButton();
            } catch (java.io.IOException e) { setStatus(describe(e)); }
        });
        refreshTextureButton();
        LinearLayout saves = section(list,"Partidas guardadas",Glass.SAVE);
        action(saves,"Exportar partidas",-1,false,v -> startExport());
        action(saves,"Importar partidas",-1,false,v -> startImportPicker());
        row(list,"Buscar actualizaciones",Glass.UPDATE,v -> checkForUpdates());
        LinearLayout help = section(list,"Ayuda y diagnóstico",Glass.HELP);
        action(help,"Guía de controles",Glass.PAD,false,v -> HelpDialog.show(this));
        action(help,"Ejecutar diagnóstico",-1,false,v -> runDiagnostics());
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
                android.content.res.ColorStateList.valueOf(0x20ae3776),null,Glass.surface(b,18,false)));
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
            v.setContentDescription(text + (open ? ", desplegado" : ", plegado"));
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

    // ---------------------------------------------------------------- updates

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
                    throw new IllegalStateException("el manifiesto pertenece a otra aplicación");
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
                    showUpdateDialog(release, manifest);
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

    private void showUpdateDialog(GithubReleases.Release release, UpdateManifest manifest) {
        setStatus(getString(R.string.update_title, manifest.versionName));
        new AlertDialog.Builder(this)
                .setTitle(getString(R.string.update_title, manifest.versionName))
                .setMessage(getString(R.string.update_message, release.tag,
                        manifest.versionName, manifest.versionCode, formatSize(manifest.size)))
                .setPositiveButton(R.string.button_download_install,
                        (dialog, which) -> downloadAndInstall(release, manifest))
                .setNegativeButton(R.string.cancel, null)
                .show();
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
                    "no hay ninguna app para elegir el archivo de destino"));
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
                    "no hay ninguna app para elegir el archivo de partidas"));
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
            setStatus("Comprobando texturas HD…");
            new Thread(() -> {
                try (java.io.InputStream input = getContentResolver().openInputStream(uri)) {
                    if (input == null) throw new java.io.IOException("No se pudo abrir el ZIP.");
                    int count = TexturePack.install(gameRoot, input);
                    ui(() -> {
                        setBusy(false);
                        refreshTextureButton();
                        setStatus("Paquete activo. Se han importado " + count + " PNG. El juego usará los que coincidan.");
                    });
                } catch (Exception e) {
                    ui(() -> { setBusy(false); setStatus("Revisa el paquete HD. " + describe(e)); });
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
        toggleTextures.setText(enabled ? "Desactivar texturas HD" : "Activar texturas HD");
    }

    private void runExport(Uri uri) {
        setBusy(true);
        setStatus(R.string.status_exporting);
        new Thread(() -> {
            try {
                final int files = SaveArchive.exportTo(this, uri);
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
            try {
                final SaveArchive.ImportResult result = SaveArchive.importFrom(this, uri);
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
                report = "FAIL: no se pudo cargar libkon_probe.so\n" + describe(error);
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
        final File executables = new File(gameRoot, "analysis/executables");
        executables.mkdirs();
        final File elf = new File(executables, "pkon.elf");
        if (!elf.isFile()) {
            try (InputStream in = getAssets().open("pkon.elf");
                 OutputStream out = new FileOutputStream(elf)) {
                final byte[] buffer = new byte[1 << 20];
                int read;
                while ((read = in.read(buffer)) > 0) {
                    out.write(buffer, 0, read);
                }
            } catch (IOException ignored) {
                // Public APK: the module and the executable arrive in game.kon.
            }
        }
        final File modules = new File(gameRoot, "modules");
        modules.mkdirs();
        final File module = new File(modules, "libkon_game.so");
        if (!module.isFile()) {
            try (InputStream in = getAssets().open("libkon_game.so");
                 OutputStream out = new FileOutputStream(module)) {
                final byte[] buffer = new byte[1 << 20];
                int read;
                while ((read = in.read(buffer)) > 0) {
                    out.write(buffer, 0, read);
                }
            } catch (IOException ignored) {
                // Public APK: the module arrives in game.kon.
            }
        }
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

    private void refreshSettingsSummary() {
        if (settingsSummaryView == null) {
            return;
        }
        final String savedRenderer = GameSettings.get(gameRoot, "renderer");
        final boolean cpu = "cpu".equals(savedRenderer);
        int scale = 1;
        try {
            final String s = GameSettings.get(gameRoot, "internal_scale");
            if (s != null) scale = Math.max(1, Math.min(4, Integer.parseInt(s.trim())));
        } catch (NumberFormatException ignored) {
        }
        int fps = cpu ? 30 : 60;
        try {
            final String f = GameSettings.get(gameRoot, "logic_fps");
            if (f != null) fps = Math.max(30, Math.min(120, Integer.parseInt(f.trim())));
        } catch (NumberFormatException ignored) {
        }
        final String videoLabel = cpu ? "CPU" : ("Vulkan " + scale + "×");
        String language = gameLanguage();
        String label = GameSettings.EN.equals(language) ? "Inglés"
                : GameSettings.JA.equals(language) ? "Japonés" : languageLabel(language);
        settingsSummaryView.setText(label + "   ·   " + fps + " FPS   ·   " + videoLabel);
    }

    private void openSettings() {
        startActivity(new Intent(this, SettingsActivity.class));
    }

    private void refreshPlayState() {
        if (playStatusView == null) return;
        refreshSettingsSummary();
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
        } else if (buildRunning) {
            playStatusView.setText("Preparando el juego…");
        } else if (!iso) {
            playStatusView.setText("Elige tu ISO o CSO de PSP (ULJM05709)");
            settingsSummaryView.setText(R.string.compatible_roms_short);
            primary.setText("Elegir ISO / CSO");
            Glass.symbol(primary,Glass.DISC,0xffffffff);
            primary.setOnClickListener(v -> pickIso());
        } else if (!module || problem != null) {
            playStatusView.setText(problem == null ? "Ya puedes preparar el juego" : problem);
            primary.setText("Preparar juego");
            Glass.symbol(primary,Glass.PLAY,0xffffffff);
            primary.setOnClickListener(v -> startPrepare());
        } else {
            playStatusView.setText("Listo para jugar");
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
        try (InputStream in = new FileInputStream(elf)) {
            final MessageDigest digest = MessageDigest.getInstance("SHA-256");
            final byte[] buffer = new byte[1 << 20];
            int read;
            while ((read = in.read(buffer)) > 0) {
                digest.update(buffer, 0, read);
            }
            final StringBuilder text = new StringBuilder();
            for (byte value : digest.digest()) {
                text.append(String.format(Locale.ROOT, "%02x", value & 0xFF));
            }
            elfHash = text.toString();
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
                ui(() -> renderBuild(status, tail));
                if (!active) {
                    pollingBuild = false;
                }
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
            setStatus(getString(R.string.iso_error, "no hay selector de archivos"));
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
            setStatus(getString(R.string.game_pack_error, "no hay selector de archivos"));
        }
    }

    private void installGamePack(Uri uri) {
        setBusy(true);
        setStatus(R.string.game_pack_importing);
        new Thread(() -> {
            try {
                final int files = GamePack.importFrom(this, uri, gameRoot);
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
                throw new IOException("no se pudo abrir la ISO");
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
