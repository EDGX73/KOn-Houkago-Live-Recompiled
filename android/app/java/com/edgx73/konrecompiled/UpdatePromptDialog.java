package com.edgx73.konrecompiled;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.Locale;

/** Clear, scrollable new-version notice with summary, notes and update actions. */
final class UpdatePromptDialog {
    static final class Info {
        final String installedVersionName;
        final int installedVersionCode;
        final String newVersionName;
        final int newVersionCode;
        final String tag;
        final long sizeBytes;
        final String summary;
        final String detail;
        final boolean autoUpdates;

        Info(String installedVersionName, int installedVersionCode,
             String newVersionName, int newVersionCode, String tag, long sizeBytes,
             String summary, String detail, boolean autoUpdates) {
            this.installedVersionName = installedVersionName;
            this.installedVersionCode = installedVersionCode;
            this.newVersionName = newVersionName;
            this.newVersionCode = newVersionCode;
            this.tag = tag;
            this.sizeBytes = sizeBytes;
            this.summary = summary == null ? "" : summary;
            this.detail = detail == null ? "" : detail;
            this.autoUpdates = autoUpdates;
        }
    }

    interface Listener {
        void onInstall();

        void onLater();

        void onSkip();

        void onAutoUpdatesChanged(boolean enabled);

        void onClosed();
    }

    private UpdatePromptDialog() {
    }

    static Dialog show(Activity activity, Info info, Listener listener) {
        final Dialog dialog = new Dialog(activity);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);

        final LinearLayout frame = new LinearLayout(activity);
        frame.setOrientation(LinearLayout.VERTICAL);
        Glass.backdrop(frame);
        final int pad = dp(activity, 20);
        frame.setPadding(pad, pad, pad, pad);

        final ScrollView scroll = new ScrollView(activity);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        scroll.setFocusable(true);
        scroll.setFocusableInTouchMode(false);
        final int scrollPad = dp(activity, 10);
        scroll.setPadding(scrollPad, scrollPad, scrollPad, scrollPad);
        scroll.setBackground(Glass.surfaceStates(frame, 18, false));
        final LinearLayout content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(content, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        addText(activity, content, activity.getString(R.string.update_available_title),
                24, Glass.INK, true, 0);
        addText(activity, content, activity.getString(R.string.update_available_versions,
                        info.installedVersionName, info.installedVersionCode,
                        info.newVersionName, info.newVersionCode),
                15, Glass.INK, false, 10);
        addText(activity, content, activity.getString(R.string.update_available_size,
                        formatSize(info.sizeBytes)),
                14, Glass.BERRY, true, 8);

        if (!info.summary.isEmpty()) {
            addText(activity, content, activity.getString(R.string.update_available_summary_title),
                    16, Glass.INK, true, 16);
            addText(activity, content, info.summary, 15, Glass.INK, false, 6);
        }
        addText(activity, content, activity.getString(R.string.update_available_details_title),
                16, Glass.INK, true, 16);
        addText(activity, content,
                info.detail.isEmpty() ? activity.getString(R.string.update_available_no_notes)
                        : info.detail,
                15, Glass.INK, false, 6);
        final LinearLayout.LayoutParams scrollParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
        frame.addView(scroll, scrollParams);

        final CheckBox notifyOnOpen = new CheckBox(activity);
        notifyOnOpen.setText(R.string.update_notify_on_open);
        notifyOnOpen.setChecked(info.autoUpdates);
        Glass.styleCheck(notifyOnOpen);
        final LinearLayout.LayoutParams checkParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        checkParams.topMargin = dp(activity, 10);
        frame.addView(notifyOnOpen, checkParams);

        final boolean horizontal = activity.getResources().getConfiguration().screenWidthDp >= 560
                && activity.getResources().getConfiguration().fontScale <= 1.35f;
        final LinearLayout buttons = new LinearLayout(activity);
        buttons.setOrientation(horizontal ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        buttons.setBaselineAligned(false);
        final LinearLayout.LayoutParams buttonsParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        buttonsParams.topMargin = dp(activity, 6);
        frame.addView(buttons, buttonsParams);

        final Button update = addButton(activity, buttons, R.string.update_button_update, true, horizontal, 0);
        final Button later = addButton(activity, buttons, R.string.update_button_later, false, horizontal, 1);
        final Button skip = addButton(activity, buttons, R.string.update_button_skip, false, horizontal, 2);

        notifyOnOpen.setOnCheckedChangeListener((button, checked) ->
                listener.onAutoUpdatesChanged(checked));
        update.setOnClickListener(view -> {
            listener.onInstall();
            dialog.dismiss();
        });
        later.setOnClickListener(view -> {
            listener.onLater();
            dialog.dismiss();
        });
        skip.setOnClickListener(view -> {
            listener.onSkip();
            dialog.dismiss();
        });

        dialog.setContentView(frame);
        dialog.setOnDismissListener(ignored -> listener.onClosed());
        dialog.show();
        final Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            window.setLayout(WindowManager.LayoutParams.MATCH_PARENT,
                    WindowManager.LayoutParams.MATCH_PARENT);
        }
        update.requestFocus();
        return dialog;
    }

    private static TextView addText(Activity activity, LinearLayout parent, String text,
                                    float sizeSp, int color, boolean bold, int topMarginDp) {
        final TextView view = new TextView(activity);
        view.setText(text);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        if (bold) {
            view.setTypeface(Typeface.DEFAULT_BOLD);
        }
        view.setLineSpacing(0f, 1.12f);
        final LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(activity, topMarginDp);
        parent.addView(view, params);
        return view;
    }

    private static Button addButton(Activity activity, LinearLayout parent, int text,
                                    boolean primary, boolean horizontal, int order) {
        final Button button = new Button(activity);
        button.setText(text);
        button.setAllCaps(false);
        button.setSingleLine(false);
        button.setGravity(Gravity.CENTER);
        Glass.style(button, primary);
        final LinearLayout.LayoutParams params;
        if (horizontal) {
            params = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            params.topMargin = dp(activity, 8);
            if (order == 0) {
                params.setMarginEnd(dp(activity, 5));
            } else if (order == 1) {
                params.setMarginStart(dp(activity, 5));
                params.setMarginEnd(dp(activity, 5));
            } else {
                params.setMarginStart(dp(activity, 5));
            }
        } else {
            params = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            params.topMargin = dp(activity, primary ? 14 : 8);
        }
        parent.addView(button, params);
        return button;
    }

    private static int dp(Activity activity, int value) {
        return Math.round(value * activity.getResources().getDisplayMetrics().density);
    }

    static String formatSize(long bytes) {
        if (bytes <= 0) {
            return "?";
        }
        if (bytes >= 1024L * 1024L) {
            return String.format(Locale.ROOT, "%.1f MB", bytes / 1048576.0);
        }
        return String.format(Locale.ROOT, "%d KB", Math.max(1L, bytes / 1024L));
    }
}
