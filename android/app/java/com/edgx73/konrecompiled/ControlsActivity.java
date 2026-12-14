package com.edgx73.konrecompiled;

import android.app.Activity;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.view.Gravity;
import android.view.View;
import android.widget.SeekBar;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;

/** Separate touch layout and physical controller settings. */
public final class ControlsActivity extends Activity {
    private static final int COLOR_PRIMARY = 0xFF880E4F;
    private static final int COLOR_TEXT = 0xFF2B2B2B;
    private static final int COLOR_MUTED = 0xFF666666;

    private File gameRoot;
    private ScrollView controlsScroll;
    private FrameLayout touchDemo;
    private final Map<String, Spinner> spinners = new LinkedHashMap<>();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        gameRoot = new File(getFilesDir(), "root");
        setContentView(buildUi());
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (controlsScroll != null) controlsScroll.requestApplyInsets();
        updateDemoSize();
    }

    private void updateDemoSize() {
        if (touchDemo == null) return;
        final int width = getResources().getDisplayMetrics().widthPixels;
        final int height = getResources().getDisplayMetrics().heightPixels;
        final float aspect = Math.max(width, height) / (float) Math.min(width, height);
        final int contentW = Math.min(width - dp(40), dp(680));
        final int targetH = Math.min(Math.round(contentW / aspect), dp(260));
        touchDemo.setLayoutParams(new LinearLayout.LayoutParams(-1, Math.max(dp(160), targetH)));
    }

    private ViewGroup buildUi() {
        final int pad = dp(20);
        final ScrollView scroll = new ScrollView(this);
        controlsScroll = scroll;
        scroll.setFillViewport(true);
        scroll.setClipToPadding(false);
        final LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        Glass.backdrop(scroll);
        scroll.addView(root);
        scroll.setOnApplyWindowInsetsListener((view, insets) -> {
            final int left = insets.getSystemWindowInsetLeft();
            final int right = insets.getSystemWindowInsetRight();
            final int width = getResources().getDisplayMetrics().widthPixels - left - right;
            final int side = Math.max(pad, (width - dp(680)) / 2);
            view.setPadding(left + side, pad + insets.getSystemWindowInsetTop(),
                    right + side, pad + insets.getSystemWindowInsetBottom());
            return insets;
        });

        final TextView title = new TextView(this);
        title.setText(R.string.controls_remap_title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(COLOR_PRIMARY);
        root.addView(title);

        LinearLayout tabs = new LinearLayout(this);
        tabs.setBackground(panel(0xFFF4E4ED, 16));
        tabs.setPadding(dp(4), dp(4), dp(4), dp(4));
        LinearLayout.LayoutParams tabParams = new LinearLayout.LayoutParams(-1, -2);
        tabParams.setMargins(0, dp(18), 0, dp(16));
        root.addView(tabs, tabParams);
        Button screenTab = tab(tabs, R.string.touch_tab);
        Button gamepadTab = tab(tabs, R.string.controller_tab);
        LinearLayout screen = column(root);
        LinearLayout gamepad = column(root);
        buildTouch(screen);
        buildGamepad(gamepad);
        View.OnClickListener select = selected -> {
            boolean touch = selected == screenTab;
            screen.setVisibility(touch ? View.VISIBLE : View.GONE);
            gamepad.setVisibility(touch ? View.GONE : View.VISIBLE);
            for (Button button : new Button[]{screenTab, gamepadTab}) {
                button.setSelected(button == selected);
                button.setTextColor(button == selected ? COLOR_PRIMARY : COLOR_MUTED);
                button.setBackground(panel(button == selected ? 0xFFFFFFFF : 0x00000000, 13));
            }
        };
        screenTab.setOnClickListener(select);
        gamepadTab.setOnClickListener(select);
        select.onClick(screenTab);
        return scroll;
    }

    private GradientDrawable panel(int color, int radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        return drawable;
    }

    private LinearLayout column(LinearLayout parent) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        parent.addView(box, new LinearLayout.LayoutParams(-1, -2));
        return box;
    }

    private Button tab(LinearLayout tabs, int label) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(14);
        b.setElevation(0);
        b.setStateListAnimator(null);
        b.setMinHeight(dp(48));
        tabs.addView(b, new LinearLayout.LayoutParams(0, -2, 1));
        return b;
    }

    private void styleAction(Button button, boolean primary) {
        Glass.style(button,primary);
    }

    private void buildTouch(LinearLayout parent) {
        SharedPreferences prefs = getSharedPreferences("touch", MODE_PRIVATE);
        TouchControlsView preview = new TouchControlsView(this);
        GradientDrawable backdrop = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                new int[]{0xFF20172C, 0xFF63485B, 0xFF22172E});
        backdrop.setCornerRadius(dp(18));
        FrameLayout demo = new FrameLayout(this);
        touchDemo = demo;
        demo.setBackground(backdrop);
        demo.addView(preview, new FrameLayout.LayoutParams(-1, -1));
        TextView pressed = new TextView(this);
        pressed.setTextColor(0xFFFFFFFF);
        pressed.setTypeface(Typeface.DEFAULT_BOLD);
        pressed.setTextSize(17);
        pressed.setGravity(Gravity.CENTER);
        demo.addView(pressed, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        preview.setContentDescription(getString(R.string.touch_hint));
        preview.setCallback((buttons, x, y, active) -> {
            preview.getParent().requestDisallowInterceptTouchEvent(active);
            pressed.setText(pressedLabels(buttons));
        });
        parent.addView(demo, new LinearLayout.LayoutParams(-1, dp(200)));
        updateDemoSize();
        addText(parent, getString(R.string.touch_hint), 13, COLOR_MUTED);
        LinearLayout sliders = column(parent);
        sliders.setPadding(dp(16), dp(8), dp(16), dp(10));
        sliders.setBackground(Glass.surface(sliders,22,false));
        ((LinearLayout.LayoutParams)sliders.getLayoutParams()).setMargins(0,dp(16),0,dp(14));
        SeekBar size = slider(sliders, R.string.touch_size, 80, 115, prefs.getInt("size", 100));
        SeekBar vertical = slider(sliders, R.string.touch_position, 0, 100, prefs.getInt("height", 50));
        SeekBar opacity = slider(sliders, R.string.touch_opacity, 35, 100, prefs.getInt("opacity", 85));
        Runnable refresh = () -> preview.configure(size.getProgress(), vertical.getProgress(), opacity.getProgress());
        for (SeekBar bar : new SeekBar[]{size, vertical, opacity}) {
            bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                public void onProgressChanged(SeekBar b, int value, boolean user) {
                    updateValue(b, b == vertical);
                    refresh.run();
                }
                public void onStartTrackingTouch(SeekBar b) {}
                public void onStopTrackingTouch(SeekBar b) {}
            });
            updateValue(bar, bar == vertical);
        }
        refresh.run();
        Button save = new Button(this);
        styleAction(save, true);
        save.setText(R.string.touch_save);
        save.setOnClickListener(v -> {
            prefs.edit().putInt("size", size.getProgress()).putInt("height", vertical.getProgress())
                    .putInt("opacity", opacity.getProgress()).apply();
            Toast.makeText(this, R.string.touch_saved, Toast.LENGTH_SHORT).show();
            setResult(RESULT_OK);
            finish();
        });
        LinearLayout.LayoutParams saveLp = new LinearLayout.LayoutParams(-1, -2);
        saveLp.topMargin = dp(4);
        parent.addView(save, saveLp);
        Button reset = new Button(this);
        styleAction(reset, false);
        reset.setText(R.string.touch_default);
        reset.setOnClickListener(v -> {
            size.setProgress(100);
            vertical.setProgress(50);
            opacity.setProgress(85);
        });
        LinearLayout.LayoutParams resetLp = new LinearLayout.LayoutParams(-1, -2);
        resetLp.topMargin = dp(10);
        parent.addView(reset, resetLp);
    }

    private static String pressedLabels(int buttons) {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < PREVIEW_BITS.length; ++i) {
            if ((buttons & PREVIEW_BITS[i]) == 0) continue;
            if (text.length() > 0) text.append(" + ");
            text.append(PREVIEW_LABELS[i]);
        }
        return text.toString();
    }

    private static final int[] PREVIEW_BITS = {TouchLayout.UP, TouchLayout.RIGHT, TouchLayout.DOWN,
            TouchLayout.LEFT, TouchLayout.L, TouchLayout.R, TouchLayout.TRIANGLE, TouchLayout.CIRCLE,
            TouchLayout.CROSS, TouchLayout.SQUARE, TouchLayout.SELECT, TouchLayout.START};
    private static final String[] PREVIEW_LABELS = {"↑","→","↓","←","L","R","△","○","×","□","SELECT","START"};

    private SeekBar slider(LinearLayout box, int label, int min, int max, int value) {
        LinearLayout row = new LinearLayout(this);
        box.addView(row, new LinearLayout.LayoutParams(-1, -2));
        TextView title = addText(row, getString(label), 15, COLOR_TEXT);
        title.setLayoutParams(new LinearLayout.LayoutParams(0, -2, 1));
        TextView readout = addText(row, "", 14, COLOR_PRIMARY);
        readout.setLayoutParams(new LinearLayout.LayoutParams(-2, -2));
        readout.setTypeface(Typeface.DEFAULT_BOLD);
        SeekBar bar = new SeekBar(this);
        bar.setContentDescription(getString(label));
        bar.setTag(readout);
        bar.setMin(min);
        bar.setMax(max);
        bar.setProgress(value);
        bar.setProgressTintList(ColorStateList.valueOf(COLOR_PRIMARY));
        bar.setThumbTintList(ColorStateList.valueOf(COLOR_PRIMARY));
        box.addView(bar, new LinearLayout.LayoutParams(-1, dp(46)));
        return bar;
    }

    private void updateValue(SeekBar bar, boolean vertical) {
        int n = bar.getProgress();
        TextView value = (TextView) bar.getTag();
        if (!vertical) value.setText(n + " %");
        else if (n == 50) value.setText(R.string.touch_center);
        else value.setText(getString(n < 50 ? R.string.touch_top : R.string.touch_bottom)
                + " " + Math.abs(n-50) * 2 + " %");
    }

    private void buildGamepad(LinearLayout root) {
        addText(root, getString(R.string.controls_remap_description), 14, COLOR_TEXT);
        final Map<String, String> values = ControlsConfig.readXbox(gameRoot);

        for (String action : ControlsConfig.ACTIONS) {
            LinearLayout row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            row.setPadding(dp(14), 0, dp(8), 0);
            row.setBackground(panel(0xFFFFFFFF, 12));
            LinearLayout.LayoutParams rowParams = new LinearLayout.LayoutParams(-1, -2);
            rowParams.topMargin = dp(6);
            root.addView(row, rowParams);
            final TextView label = addText(row, getString(actionLabel(action)), 15, COLOR_TEXT);
            label.setPadding(0,0,0,0);
            label.setLayoutParams(new LinearLayout.LayoutParams(0,-2,1));
            label.setTypeface(Typeface.DEFAULT_BOLD);
            final Spinner spinner = new Spinner(this);
            final ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
                    android.R.layout.simple_spinner_item, ControlsConfig.VALUES);
            adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
            spinner.setAdapter(adapter);
            final int index = java.util.Arrays.asList(ControlsConfig.VALUES)
                    .indexOf(values.get(action));
            spinner.setSelection(index < 0 ? 0 : index);
            spinner.setContentDescription(label.getText());
            row.addView(spinner, new LinearLayout.LayoutParams(dp(124), dp(50)));
            spinners.put(action, spinner);
        }

        final Button save = new Button(this);
        save.setText(R.string.controls_save);
        styleAction(save, true);
        save.setOnClickListener(view -> save());
        final LinearLayout.LayoutParams saveLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        saveLp.topMargin = dp(14);
        root.addView(save, saveLp);

        final Button reset = new Button(this);
        reset.setText(R.string.controls_reset);
        styleAction(reset, false);
        reset.setOnClickListener(view -> reset());
        final LinearLayout.LayoutParams resetLp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        resetLp.topMargin = dp(10);
        root.addView(reset, resetLp);

        addText(root, getString(R.string.controls_remap_note), 12, COLOR_MUTED);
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
