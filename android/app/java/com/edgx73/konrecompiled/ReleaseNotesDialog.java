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
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Full notes of the installed version. Shown once per version after an update;
 * offers "Prepare game" when the game module must be prepared again.
 */
final class ReleaseNotesDialog {
    private ReleaseNotesDialog() {
    }

    static Dialog show(Activity activity, String versionName, String detail,
                       boolean needsPrepare, Runnable onPrepare, Runnable onClosed) {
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

        final TextView title = new TextView(activity);
        title.setText(activity.getString(R.string.notes_seen_title, versionName));
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 23);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(Glass.INK);
        content.addView(title, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        final TextView subtitle = new TextView(activity);
        subtitle.setText(R.string.notes_seen_subtitle);
        subtitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        subtitle.setTextColor(Glass.MUTED);
        final LinearLayout.LayoutParams subtitleParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        subtitleParams.topMargin = dp(activity, 8);
        content.addView(subtitle, subtitleParams);

        final TextView body = new TextView(activity);
        body.setText(detail == null || detail.isEmpty()
                ? activity.getString(R.string.release_board_notes_empty) : detail);
        body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        body.setTextColor(Glass.INK);
        body.setLineSpacing(0f, 1.12f);
        final LinearLayout.LayoutParams bodyParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        bodyParams.topMargin = dp(activity, 14);
        content.addView(body, bodyParams);
        final LinearLayout.LayoutParams scrollParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
        frame.addView(scroll, scrollParams);

        final boolean horizontal = activity.getResources().getConfiguration().screenWidthDp >= 560
                && activity.getResources().getConfiguration().fontScale <= 1.35f;
        final LinearLayout buttons = new LinearLayout(activity);
        buttons.setOrientation(horizontal ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        buttons.setBaselineAligned(false);
        final LinearLayout.LayoutParams buttonsParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        buttonsParams.topMargin = dp(activity, 8);
        frame.addView(buttons, buttonsParams);

        Button primary;
        if (needsPrepare) {
            final Button close = addButton(activity, buttons, R.string.notes_seen_close,
                    false, horizontal, 0);
            close.setOnClickListener(view -> dialog.dismiss());
            primary = addButton(activity, buttons, R.string.launcher_prepare_game,
                    true, horizontal, 1);
            primary.setOnClickListener(view -> {
                if (onPrepare != null) {
                    onPrepare.run();
                }
                dialog.dismiss();
            });
        } else {
            primary = addButton(activity, buttons, R.string.notes_seen_close,
                    true, horizontal, 0);
            primary.setOnClickListener(view -> dialog.dismiss());
        }

        dialog.setContentView(frame);
        dialog.setOnDismissListener(ignored -> {
            if (onClosed != null) {
                onClosed.run();
            }
        });
        dialog.show();
        final Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            window.setLayout(WindowManager.LayoutParams.MATCH_PARENT,
                    WindowManager.LayoutParams.MATCH_PARENT);
        }
        primary.requestFocus();
        return dialog;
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
}
