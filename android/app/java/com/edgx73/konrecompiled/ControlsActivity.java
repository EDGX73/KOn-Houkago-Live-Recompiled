package com.edgx73.konrecompiled;

import android.app.Activity;
import android.graphics.Typeface;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Reassigns the Xbox-style controller buttons. It writes the [xbox] section of
 * config/controls.ini, which the native ButtonMap reads at game startup.
 *
 * <p>The touch overlay is deliberately not edited: Android's touch path uses
 * PlayStation style positions and the native map applies its own section.
 */
public final class ControlsActivity extends Activity {
    private static final int COLOR_PRIMARY = 0xFF880E4F;
    private static final int COLOR_TEXT = 0xFF2B2B2B;
    private static final int COLOR_MUTED = 0xFF666666;

    private File gameRoot;
    private final Map<String, Spinner> spinners = new LinkedHashMap<>();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        gameRoot = new File(getFilesDir(), "root");
        setContentView(buildUi());
    }

    private ViewGroup buildUi() {
        final int pad = dp(20);
        final ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        final LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);
        root.setBackgroundColor(0xFFFFF7FA);
        scroll.addView(root);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(pad, pad + insets.getSystemWindowInsetTop(),
                    pad, pad + insets.getSystemWindowInsetBottom());
            return insets;
        });

        final TextView title = new TextView(this);
        title.setText(R.string.controls_remap_title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(COLOR_PRIMARY);
        root.addView(title);

        addText(root, getString(R.string.controls_remap_description), 14, COLOR_TEXT);
        final Map<String, String> values = ControlsConfig.readXbox(gameRoot);

        for (String action : ControlsConfig.ACTIONS) {
            final TextView label = addText(root, getString(actionLabel(action)), 15, COLOR_TEXT);
            label.setTypeface(Typeface.DEFAULT_BOLD);
            final Spinner spinner = new Spinner(this);
            final ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
                    android.R.layout.simple_spinner_item, ControlsConfig.VALUES);
            adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
            spinner.setAdapter(adapter);
            final int index = java.util.Arrays.asList(ControlsConfig.VALUES)
                    .indexOf(values.get(action));
            spinner.setSelection(index < 0 ? 0 : index);
            root.addView(spinner, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            spinners.put(action, spinner);
        }

        final Button save = new Button(this);
        save.setText(R.string.controls_save);
        save.setAllCaps(false);
        save.setOnClickListener(view -> save());
        root.addView(save, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        final Button reset = new Button(this);
        reset.setText(R.string.controls_reset);
        reset.setAllCaps(false);
        reset.setOnClickListener(view -> reset());
        root.addView(reset, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        addText(root, getString(R.string.controls_remap_note), 12, COLOR_MUTED);
        return scroll;
    }

    private void save() {
        final Map<String, String> values = new LinkedHashMap<>();
        for (String action : ControlsConfig.ACTIONS) {
            final Spinner spinner = spinners.get(action);
            values.put(action, spinner == null ? null
                    : String.valueOf(spinner.getSelectedItem()));
        }
        try {
            ControlsConfig.writeXbox(gameRoot, values);
            Toast.makeText(this, R.string.controls_saved, Toast.LENGTH_LONG).show();
            setResult(RESULT_OK);
            finish();
        } catch (Exception error) {
            Toast.makeText(this, getString(R.string.controls_save_error,
                    error.getMessage() == null ? "" : error.getMessage()),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void reset() {
        try {
            ControlsConfig.resetXbox(gameRoot);
            final Map<String, String> values = ControlsConfig.defaults();
            for (String action : ControlsConfig.ACTIONS) {
                final Spinner spinner = spinners.get(action);
                if (spinner != null) {
                    final int index = java.util.Arrays.asList(ControlsConfig.VALUES)
                            .indexOf(values.get(action));
                    spinner.setSelection(index < 0 ? 0 : index);
                }
            }
            Toast.makeText(this, R.string.controls_reset_done, Toast.LENGTH_LONG).show();
        } catch (Exception error) {
            Toast.makeText(this, getString(R.string.controls_save_error,
                    error.getMessage() == null ? "" : error.getMessage()),
                    Toast.LENGTH_LONG).show();
        }
    }

    private int actionLabel(String action) {
        switch (action) {
            case "cross": return R.string.controls_action_cross;
            case "circle": return R.string.controls_action_circle;
            case "square": return R.string.controls_action_square;
            case "triangle": return R.string.controls_action_triangle;
            case "l": return R.string.controls_action_l;
            case "r": return R.string.controls_action_r;
            case "start": return R.string.controls_action_start;
            default: return R.string.controls_action_select;
        }
    }

    private TextView addText(LinearLayout parent, String text, float sizeSp, int color) {
        final TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        view.setPadding(0, dp(8), 0, 0);
        parent.addView(view, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return view;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
