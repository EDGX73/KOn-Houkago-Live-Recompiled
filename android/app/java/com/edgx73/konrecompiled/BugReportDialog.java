package com.edgx73.konrecompiled;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.MediaStore;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.lang.ref.WeakReference;

/** "Report a bug" form, shared by the launcher and the in-game menu. */
final class BugReportDialog {
    private BugReportDialog() {
    }

    static AlertDialog show(Activity activity, File gameRoot, boolean afterCrash) {
        final BugReport base = new BugReport();
        base.system = system(activity);
        base.settings = BugReport.settings(gameRoot);
        final ExitInfo exit = afterCrash ? exitReason(activity) : ExitInfo.EMPTY;
        final String engineFailure = BugReport.failure(new File(gameRoot, "ultimo_fallo.txt"));
        base.failure = (exit.issue + engineFailure).trim();
        base.logFailure = (exit.log + engineFailure).trim();
        // Writing Downloads without permissions is only available from Android 10.
        final boolean hasLog = Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q
                && BugReport.hasGameLog(gameRoot);
        base.logName = hasLog ? BugReport.logFileName(System.currentTimeMillis()) : "";
        base.gameLog = hasLog ? BugReport.gameLogSnippet(gameRoot) : "";

        final int pad = Math.round(16 * activity.getResources().getDisplayMetrics().density);
        final LinearLayout box = new LinearLayout(activity);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(pad, pad / 2, pad, 0);
        box.addView(label(activity, UiText.tr(
                "Se abrirá GitHub con el informe ya escrito y lo envías tú desde tu cuenta. Será público: "
                        + "revisa abajo el contenido exacto.",
                "GitHub will open with the report already written and you send it from your own account. "
                        + "It will be public: check the exact text below.")));
        final EditText title = field(activity, UiText.tr("Título", "Title"), false);
        title.setFilters(new InputFilter[]{new InputFilter.LengthFilter(120)});
        if (afterCrash) title.setText(UiText.tr("El juego se cerró solo", "The game closed by itself"));
        box.addView(title);
        final EditText happened = field(activity,
                UiText.tr("¿Qué ha pasado y qué estabas haciendo?", "What happened and what were you doing?"), true);
        box.addView(happened);
        final CheckBox attach = new CheckBox(activity);
        attach.setText(UiText.tr("Incluir el informe del último fallo", "Include the last failure report"));
        attach.setEnabled(!base.failure.isEmpty());
        attach.setChecked(afterCrash && !base.failure.isEmpty());
        box.addView(attach);
        final CheckBox saveLog = new CheckBox(activity);
        if (hasLog) {
            saveLog.setText(UiText.tr("Guardar el registro de la partida para adjuntarlo",
                    "Save the game log to attach it"));
            saveLog.setChecked(true);
            box.addView(saveLog);
            final TextView help = label(activity, UiText.tr(
                    "Se guarda en Descargas para que puedas abrirlo y revisarlo. En GitHub se añade con el botón de adjuntar archivo.",
                    "It is saved in Downloads so you can open and review it. On GitHub, add it with the attach file button."));
            help.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
            box.addView(help);
        } else {
            saveLog.setVisibility(View.GONE);
        }
        box.addView(label(activity, UiText.tr("Esto es lo que se publicará:", "This is what will be published:")));
        final TextView preview = label(activity, "");
        preview.setTypeface(Typeface.MONOSPACE);
        preview.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        box.addView(preview);

        final Runnable refresh = () -> preview.setText(
                current(base, title, happened, attach, saveLog).link(BugReport.URL_LIMIT).body);
        final TextWatcher watcher = new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) { }
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) { }
            @Override public void afterTextChanged(Editable s) { refresh.run(); }
        };
        title.addTextChangedListener(watcher);
        happened.addTextChangedListener(watcher);
        attach.setOnCheckedChangeListener((view, on) -> refresh.run());
        saveLog.setOnCheckedChangeListener((view, on) -> refresh.run());
        refresh.run();

        final ScrollView scroll = new ScrollView(activity);
        scroll.addView(box);
        final AlertDialog dialog = new AlertDialog.Builder(activity)
                .setTitle(UiText.tr("Reportar un fallo", "Report a bug"))
                .setView(scroll)
                .setPositiveButton(UiText.tr("Abrir GitHub", "Open GitHub"), null)
                .setNegativeButton(UiText.tr("Cancelar", "Cancel"), null)
                .create();
        if (dialog.getWindow() != null) {
            // In landscape the keyboard leaves no room to shrink the form: move it instead.
            dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN
                    | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_PAN);
        }
        // Not closed by the button itself: without a title it stays open.
        dialog.setOnShowListener(shown -> dialog.getButton(AlertDialog.BUTTON_POSITIVE)
                .setOnClickListener(view -> {
                    if (title.getText().toString().trim().isEmpty()) {
                        title.setError(UiText.tr("Escribe un título", "Write a title"));
                        title.requestFocus();
                        return;
                    }
                    final BugReport report = current(base, title, happened, attach, saveLog);
                    final String logName = report.logName;
                    if (!logName.isEmpty()) {
                        final BugReport noLog = current(base, title, happened, attach, null);
                        final String systemText = report.system;
                        final String settingsText = report.settings;
                        final String failureText = report.logFailure;
                        final File root = gameRoot;
                        final Context app = activity.getApplicationContext();
                        final WeakReference<Activity> activityRef = new WeakReference<>(activity);
                        final WeakReference<AlertDialog> dialogRef = new WeakReference<>(dialog);
                        final WeakReference<EditText> titleRef = new WeakReference<>(title);
                        final WeakReference<EditText> happenedRef = new WeakReference<>(happened);
                        final WeakReference<CheckBox> attachRef = new WeakReference<>(attach);
                        final WeakReference<CheckBox> saveLogRef = new WeakReference<>(saveLog);
                        final Handler main = new Handler(Looper.getMainLooper());
                        final Button positive = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
                        title.setEnabled(false);
                        happened.setEnabled(false);
                        attach.setEnabled(false);
                        saveLog.setEnabled(false);
                        positive.setEnabled(false);
                        positive.setText(UiText.tr("Guardando…", "Saving…"));
                        new Thread(() -> {
                            boolean saved = false;
                            try {
                                saveGameLog(app, root, logName, systemText, settingsText, failureText);
                                saved = true;
                            } catch (Exception | LinkageError ignored) {
                                saved = false;
                            }
                            final boolean success = saved;
                            main.post(() -> {
                                final Activity live = activityRef.get();
                                final AlertDialog liveDialog = dialogRef.get();
                                if (live == null || live.isFinishing() || live.isDestroyed()
                                        || liveDialog == null || !liveDialog.isShowing()) {
                                    return;
                                }
                                final EditText liveTitle = titleRef.get();
                                final EditText liveHappened = happenedRef.get();
                                final CheckBox liveAttach = attachRef.get();
                                final CheckBox liveSaveLog = saveLogRef.get();
                                if (liveTitle != null) liveTitle.setEnabled(true);
                                if (liveHappened != null) liveHappened.setEnabled(true);
                                if (liveAttach != null) liveAttach.setEnabled(!base.failure.isEmpty());
                                if (liveSaveLog != null) liveSaveLog.setEnabled(true);
                                final Button button = liveDialog.getButton(AlertDialog.BUTTON_POSITIVE);
                                if (button != null) {
                                    button.setEnabled(true);
                                    button.setText(UiText.tr("Abrir GitHub", "Open GitHub"));
                                }
                                if (success) {
                                    if (send(live, report)) liveDialog.dismiss();
                                } else {
                                    showLogSaveFailed(live, liveDialog, noLog);
                                }
                            });
                        }, "kon-bug-log").start();
                        return;
                    }
                    if (send(activity, report)) dialog.dismiss();
                }));
        dialog.show();
        return dialog;
    }

    private static BugReport current(BugReport base, EditText title, EditText happened,
                                     CheckBox attach, CheckBox saveLog) {
        final BugReport out = new BugReport();
        out.title = title.getText().toString().trim();
        out.happened = happened.getText().toString().trim();
        out.system = base.system;
        out.settings = base.settings;
        final boolean keepFailure = attach.isChecked();
        out.failure = keepFailure ? base.failure : "";
        out.logFailure = keepFailure ? base.logFailure : "";
        final boolean save = saveLog != null && saveLog.isChecked() && !base.logName.isEmpty();
        out.logName = save ? base.logName : "";
        out.gameLog = save ? base.gameLog : "";
        return out.cleaned();
    }

    private static void showLogSaveFailed(Activity activity, AlertDialog reportDialog, BugReport noLog) {
        new AlertDialog.Builder(activity)
                .setTitle(UiText.tr("No se pudo guardar el registro", "The log could not be saved"))
                .setMessage(UiText.tr(
                        "No se pudo guardar el archivo en Descargas. Puedes abrir GitHub sin adjuntarlo.",
                        "The file could not be saved to Downloads. You can open GitHub without it."))
                .setPositiveButton(UiText.tr("Abrir sin archivo", "Open without file"),
                        (dialog, which) -> {
                            if (activity.isFinishing() || activity.isDestroyed()) return;
                            if (send(activity, noLog) && reportDialog != null && reportDialog.isShowing()) {
                                reportDialog.dismiss();
                            }
                        })
                .setNegativeButton(UiText.tr("Cancelar", "Cancel"), null)
                .show();
    }

    private static boolean send(Activity activity, BugReport report) {
        final BugReport.Link link = report.link(BugReport.URL_LIMIT);
        if (link.clipboard) {
            final ClipboardManager clipboard =
                    (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard == null) return false;
            clipboard.setPrimaryClip(ClipData.newPlainText("K-On! report", link.body));
            toast(activity, UiText.tr(
                    "El informe es largo y se ha copiado. En GitHub, borra el texto del cuadro y pégalo.",
                    "The report is long and has been copied. On GitHub, clear the text box and paste it."));
        }
        try {
            openInBrowser(activity, Uri.parse(link.url));
            return true;
        } catch (ActivityNotFoundException error) {
            toast(activity, UiText.tr("No hay ningún navegador para abrir GitHub.",
                    "There is no browser to open GitHub."));
            return false;
        }
    }

    /**
     * The GitHub app also takes this link, but it asks for a template first and
     * may drop the text. Only the website is known to fill in the form.
     */
    private static void openInBrowser(Activity activity, Uri url) {
        final Intent view = new Intent(Intent.ACTION_VIEW, url);
        final Intent browser = new Intent(view);
        // A web address without a site is only handled by browsers, the default one first.
        browser.setSelector(new Intent(Intent.ACTION_VIEW, Uri.fromParts("https", "", null))
                .addCategory(Intent.CATEGORY_BROWSABLE));
        try {
            activity.startActivity(browser);
        } catch (ActivityNotFoundException noBrowser) {
            activity.startActivity(view);
        }
    }

    /**
     * Saves the attachment with MediaStore.Downloads (API 29+): no permission is
     * needed and IS_PENDING hides the file until it is complete.
     */
    private static void saveGameLog(Context app, File gameRoot, String fileName,
                                    String system, String settings, String failure) throws IOException {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            throw new IOException("Downloads require Android 10");
        }
        DownloadStore.write(app, gameRoot, fileName, system, settings, failure);
    }

    private static final class DownloadStore {
        static void write(Context app, File gameRoot, String fileName,
                          String system, String settings, String failure) throws IOException {
            final ContentResolver resolver = app.getContentResolver();
            final ContentValues values = new ContentValues();
            values.put(MediaStore.Downloads.DISPLAY_NAME, fileName);
            values.put(MediaStore.Downloads.MIME_TYPE, "text/plain");
            values.put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS);
            values.put(MediaStore.Downloads.IS_PENDING, 1);
            final Uri uri;
            try {
                uri = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
            } catch (RuntimeException error) {
                throw new IOException("Could not create the Downloads file", error);
            }
            if (uri == null) throw new IOException("Downloads returned no file");
            boolean complete = false;
            try {
                try (OutputStream output = resolver.openOutputStream(uri, "w")) {
                    if (output == null) throw new IOException("Could not open the Downloads file");
                    BugReport.writeLogAttachment(gameRoot, system, settings, failure, output);
                    output.flush();
                }
                final ContentValues done = new ContentValues();
                done.put(MediaStore.Downloads.IS_PENDING, 0);
                final int updated = resolver.update(uri, done, null, null);
                if (updated <= 0) throw new IOException("Could not finish the Downloads file");
                complete = true;
            } finally {
                if (!complete) {
                    try {
                        resolver.delete(uri, null, null);
                    } catch (RuntimeException ignored) {
                    }
                }
            }
        }
    }

    private static void toast(Context context, String text) {
        Toast.makeText(context, text, Toast.LENGTH_LONG).show();
    }

    /** Model names only: the name its owner gave to the device is never read. */
    private static String system(Context context) {
        String version = "?";
        try {
            version = context.getPackageManager().getPackageInfo(context.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException ignored) {
            // Cannot happen for the app itself.
        }
        String out = "K-On! Houkago Live!! Recompiled " + version
                + "\nAndroid " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")"
                + "\n" + Build.MANUFACTURER + " " + Build.MODEL;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            out += "\nSoC: " + Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL;
        }
        final ActivityManager manager = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        if (manager != null) {
            final ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
            manager.getMemoryInfo(memory);
            out += "\nRAM: " + Math.round(memory.totalMem / 1073741824.0) + " GB";
        }
        final String renderer = GameActivity.rendererNameOrNull();
        return renderer == null || "unknown".equals(renderer) ? out : out + "\nRenderer: " + renderer;
    }

    private static final class ExitInfo {
        static final ExitInfo EMPTY = new ExitInfo("", "");
        final String issue;
        final String log;

        ExitInfo(String issue, String log) {
            this.issue = issue;
            this.log = log;
        }
    }

    /** What the system noted about the last crash, for those the engine could not write down. */
    private static ExitInfo exitReason(Context context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return ExitInfo.EMPTY;
        final ActivityManager manager = (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
        if (manager == null) return ExitInfo.EMPTY;
        final java.util.List<ApplicationExitInfo> reasons;
        try {
            reasons = manager.getHistoricalProcessExitReasons(context.getPackageName(), 0, 5);
        } catch (RuntimeException ignored) {
            return ExitInfo.EMPTY;
        }
        if (reasons == null) return ExitInfo.EMPTY;
        for (ApplicationExitInfo info : reasons) {
            if (info == null) continue;
            final int reason = info.getReason();
            final String name = reason == ApplicationExitInfo.REASON_CRASH ? "java crash"
                    : reason == ApplicationExitInfo.REASON_CRASH_NATIVE ? "native crash"
                    : reason == ApplicationExitInfo.REASON_ANR ? "not responding" : null;
            if (name == null) continue;
            final String detail = info.getDescription();
            final String summary = "android: " + name + " status=" + info.getStatus()
                    + (detail == null ? "" : " " + BugReport.prefix(detail, 240));
            String issue = summary;
            String log = summary;
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                if (reason == ApplicationExitInfo.REASON_CRASH_NATIVE) {
                    try (InputStream trace = info.getTraceInputStream()) {
                        if (trace != null) {
                            final TombstoneReader.Tombstone tombstone = TombstoneReader.read(trace);
                            final String shortText = tombstone.shortText();
                            final String fullText = tombstone.fullText();
                            if (!shortText.isEmpty()) issue = summary + "\n" + shortText;
                            if (!fullText.isEmpty()) log = summary + "\n" + fullText;
                        }
                    } catch (IOException | RuntimeException ignored) {
                        // Keep the summary when the trace is unavailable or corrupt.
                    }
                } else if (reason == ApplicationExitInfo.REASON_ANR) {
                    try (InputStream trace = info.getTraceInputStream()) {
                        if (trace != null) {
                            final String main = TombstoneReader.anrMainThread(trace);
                            if (!main.isEmpty()) log = summary + "\n" + main;
                        }
                    } catch (IOException | RuntimeException ignored) {
                        // Keep the summary when the trace is unavailable or corrupt.
                    }
                }
            }
            return new ExitInfo(issue + "\n", log + "\n");
        }
        return ExitInfo.EMPTY;
    }

    private static EditText field(Context context, String hint, boolean multiline) {
        final EditText field = new EditText(context);
        field.setHint(hint);
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES
                | (multiline ? InputType.TYPE_TEXT_FLAG_MULTI_LINE : 0));
        // In landscape the keyboard would replace the whole form.
        field.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        if (multiline) field.setMinLines(2);
        return field;
    }

    private static TextView label(Context context, String text) {
        final TextView view = new TextView(context);
        view.setText(text);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        return view;
    }
}
