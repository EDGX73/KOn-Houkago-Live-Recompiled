package com.edgx73.konrecompiled;

import android.app.AlertDialog;
import android.content.Context;
import android.util.TypedValue;
import android.widget.ScrollView;
import android.widget.TextView;

/** In-app controls guide, shared by the launcher and the fullscreen game. */
final class HelpDialog {
    private HelpDialog() {
    }

    static void show(Context context) {
        final TextView text = new TextView(context);
        text.setText(R.string.controls_help);
        text.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        text.setTextIsSelectable(true);
        final int pad = Math.round(16 * context.getResources().getDisplayMetrics().density);
        text.setPadding(pad, pad, pad, pad);

        final ScrollView scroll = new ScrollView(context);
        scroll.addView(text);
        new AlertDialog.Builder(context)
                .setTitle(R.string.controls_title)
                .setView(scroll)
                .setPositiveButton(android.R.string.ok, null)
                .show();
    }
}
