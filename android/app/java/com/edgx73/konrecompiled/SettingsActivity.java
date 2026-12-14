package com.edgx73.konrecompiled;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.util.List;

/**
 * Player settings that the app can apply without changing the runtime source.
 *
 * <p>The language is saved in config/settings.ini, the exact format the runtime
 * reads, and passed to the game activity. The G-RT contract also lets the app
 * request internal scale, fullscreen and the FPS overlay while the game is
 * running. The runtime accepts rates above 30 only when the generated module
 * exports the matching logic-rate symbols.
 */
public final class SettingsActivity extends Activity {
    private static final int COLOR_PRIMARY = 0xFF880E4F;
    private static final int COLOR_TEXT = 0xFF2B2B2B;
    private static final int COLOR_MUTED = 0xFF666666;
    /** True when the runtime APK includes the native Vulkan compute rasterizer. */
    private boolean vulkanBuildAvailable;
    /** True when Vulkan is currently active or selected. */
    private boolean internalScaleAvailable;

    private File gameRoot;
    private RadioGroup languages;
    private RadioGroup rendererGroup;
    private RadioGroup scales;
    private RadioGroup fpsGroup;
    private CheckBox showFps;
    private CheckBox fullscreen;
    private String currentLanguage;
    private String currentRenderer;
    private int currentScale;
    private int currentFps;
    private boolean currentShowFps;
    private boolean currentFullscreen;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        gameRoot = new File(getFilesDir(), "root");
        currentLanguage = GameSettings.language(gameRoot);
        final File runtimeLibrary = new File(getApplicationInfo().nativeLibraryDir,
                "libkon_runtime.so");
        vulkanBuildAvailable = RendererState.hasVulkanBuild(runtimeLibrary);
        final String savedRenderer = GameSettings.get(gameRoot, "renderer");
        currentRenderer = "cpu".equals(savedRenderer) ? "cpu" : "auto";
        internalScaleAvailable = (vulkanBuildAvailable && !"cpu".equals(currentRenderer))
                || RendererState.isVulkanResident(gameRoot, runtimeLibrary,
                        GameActivity.rendererNameOrNull());
        currentScale = intSetting("internal_scale", 1, 1, 4);
        final int defaultFps = internalScaleAvailable ? 60 : 30;
        final int rawFps = intSetting("logic_fps", defaultFps, 30, 120);
        currentFps = rawFps >= 120 ? 120 : rawFps >= 60 ? 60 : 30;
        currentShowFps = booleanSetting("show_fps", true);
        currentFullscreen = booleanSetting("fullscreen", true);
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
        title.setText(R.string.settings_title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(COLOR_PRIMARY);
        root.addView(title);

        addText(root, getString(R.string.settings_description), 14, COLOR_TEXT);
        addText(root, getString(R.string.settings_language_description), 14, COLOR_TEXT);

        final TextView languageHeading = addText(root,
                getString(R.string.settings_language_title), 18, COLOR_PRIMARY);
        languageHeading.setTypeface(Typeface.DEFAULT_BOLD);
        languageHeading.setPadding(0, dp(18), 0, 0);

        languages = new RadioGroup(this);
        languages.setOrientation(RadioGroup.VERTICAL);
        final List<String> installed = GameSettings.installedLanguages(gameRoot);
        final RadioButton english = radio(installed.contains(GameSettings.EN),
                getString(R.string.settings_language_en), GameSettings.EN);
        final RadioButton japanese = radio(installed.contains(GameSettings.JA),
                getString(R.string.settings_language_ja), GameSettings.JA);
        languages.addView(english);
        languages.addView(japanese);
        for (String language : installed) {
            if (!GameSettings.JA.equals(language) && !GameSettings.EN.equals(language)) {
                languages.addView(radio(true, languageLabel(language), language));
            }
        }
        checkTag(languages, currentLanguage != null ? currentLanguage
                : installed.size() == 1 ? installed.get(0) : null);
        root.addView(languages);

        if (installed.isEmpty()) {
            addText(root, getString(R.string.settings_no_disc), 14, 0xFFB00020);
        } else if (installed.size() == 1) {
            addText(root, getString(R.string.settings_one_disc), 13, COLOR_MUTED);
        }

        final TextView videoHeading = addText(root, getString(R.string.settings_video_title),
                18, COLOR_PRIMARY);
        videoHeading.setTypeface(Typeface.DEFAULT_BOLD);
        videoHeading.setPadding(0, dp(18), 0, 0);
        addText(root, getString(R.string.settings_video_description), 14, COLOR_TEXT);

        final TextView rendererTitle = addText(root, getString(R.string.settings_renderer_title),
                15, COLOR_TEXT);
        rendererTitle.setTypeface(Typeface.DEFAULT_BOLD);
        rendererGroup = new RadioGroup(this);
        rendererGroup.setOrientation(RadioGroup.VERTICAL);
        final RadioButton vkBtn = new RadioButton(this);
        vkBtn.setId(View.generateViewId());
        vkBtn.setText(R.string.settings_renderer_auto);
        vkBtn.setTag("auto");
        vkBtn.setEnabled(vulkanBuildAvailable || internalScaleAvailable);
        rendererGroup.addView(vkBtn);
        final RadioButton cpuBtn = new RadioButton(this);
        cpuBtn.setId(View.generateViewId());
        cpuBtn.setText(R.string.settings_renderer_cpu);
        cpuBtn.setTag("cpu");
        rendererGroup.addView(cpuBtn);
        checkTag(rendererGroup, (vulkanBuildAvailable || internalScaleAvailable)
                ? currentRenderer : "cpu");
        root.addView(rendererGroup);
        addText(root, getString(R.string.settings_renderer_note), 12, COLOR_MUTED);

        final TextView fpsTitle = addText(root, getString(R.string.settings_fps_title),
                15, COLOR_TEXT);
        fpsTitle.setTypeface(Typeface.DEFAULT_BOLD);
        fpsGroup = new RadioGroup(this);
        fpsGroup.setOrientation(RadioGroup.HORIZONTAL);
        for (int fps : new int[]{30, 60, 120}) {
            final RadioButton button = new RadioButton(this);
            button.setId(View.generateViewId());
            button.setText(fps == 30 ? R.string.settings_fps_30
                    : fps == 60 ? R.string.settings_fps_60 : R.string.settings_fps_120);
            button.setTag(fps);
            fpsGroup.addView(button);
        }
        checkTag(fpsGroup, currentFps);
        root.addView(fpsGroup);
        addText(root, getString(R.string.settings_fps_note), 12, COLOR_MUTED);

        if (vulkanBuildAvailable || internalScaleAvailable) {
            final TextView scaleTitle = addText(root, getString(R.string.settings_scale_title),
                    15, COLOR_TEXT);
            scaleTitle.setTypeface(Typeface.DEFAULT_BOLD);
            scales = new RadioGroup(this);
            scales.setOrientation(RadioGroup.HORIZONTAL);
            for (int scale = 1; scale <= 4; scale++) {
                final RadioButton button = new RadioButton(this);
                button.setId(View.generateViewId());
                button.setText(getString(scale == 1 ? R.string.settings_scale_1
                        : scale == 2 ? R.string.settings_scale_2
                        : scale == 3 ? R.string.settings_scale_3 : R.string.settings_scale_4));
                button.setTag(scale);
                scales.addView(button);
            }
            checkTag(scales, currentScale);
            setGroupEnabled(scales, !"cpu".equals(currentRenderer));
            root.addView(scales);
            rendererGroup.setOnCheckedChangeListener((group, checkedId) -> {
                final Object tag = checkedTag(rendererGroup);
                setGroupEnabled(scales, !"cpu".equals(tag));
            });
        }

        showFps = new CheckBox(this);
        showFps.setText(R.string.settings_show_fps);
        showFps.setChecked(currentShowFps);
        root.addView(showFps);

        fullscreen = new CheckBox(this);
        fullscreen.setText(R.string.settings_fullscreen);
        fullscreen.setChecked(currentFullscreen);
        root.addView(fullscreen);

        final Button save = new Button(this);
        save.setText(R.string.settings_save);
        save.setAllCaps(false);
        save.setOnClickListener(view -> saveSettings());
        root.addView(save, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        final Button controls = new Button(this);
        controls.setText(R.string.button_controls_help);
        controls.setAllCaps(false);
        controls.setOnClickListener(view -> HelpDialog.show(this));
        root.addView(controls, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        final Button remap = new Button(this);
        remap.setText(R.string.button_controls_remap);
        remap.setAllCaps(false);
        remap.setOnClickListener(view -> startActivity(new Intent(this, ControlsActivity.class)));
        root.addView(remap, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        return scroll;
    }

    private RadioButton radio(boolean installed, String label, String language) {
        final RadioButton button = new RadioButton(this);
        button.setId(View.generateViewId());
        button.setText(label + " " + getString(installed
                ? R.string.settings_language_installed : R.string.settings_language_missing));
        button.setTag(language);
        button.setEnabled(installed);
        return button;
    }

    private static void setGroupEnabled(RadioGroup group, boolean enabled) {
        if (group == null) {
            return;
        }
        for (int i = 0; i < group.getChildCount(); i++) {
            group.getChildAt(i).setEnabled(enabled);
        }
    }

    /** Selects the enabled child whose tag equals {@code tag}; none if there is no match. */
    private static void checkTag(RadioGroup group, Object tag) {
        if (tag == null) {
            return;
        }
        for (int i = 0; i < group.getChildCount(); i++) {
            final View child = group.getChildAt(i);
            if (child instanceof RadioButton && child.isEnabled() && tag.equals(child.getTag())) {
                group.check(child.getId());
                return;
            }
        }
    }

    /** Tag of the checked child in this group, or null. Never reads another group. */
    private static Object checkedTag(RadioGroup group) {
        if (group == null) {
            return null;
        }
        final int id = group.getCheckedRadioButtonId();
        if (id == View.NO_ID) {
            return null;
        }
        final View child = group.findViewById(id);
        return child == null ? null : child.getTag();
    }

    private void saveSettings() {
        final boolean hasDiscs = !GameSettings.installedLanguages(gameRoot).isEmpty();
        final Object languageTag = checkedTag(languages);
        final Object fpsTag = checkedTag(fpsGroup);
        final SettingsSelection.Choice choice = SettingsSelection.choose(hasDiscs,
                languageTag == null ? null : String.valueOf(languageTag),
                fpsTag instanceof Integer ? (Integer) fpsTag : -1,
                currentFps);
        if (choice.languageMissing) {
            Toast.makeText(this, R.string.settings_no_selection, Toast.LENGTH_SHORT).show();
            return;
        }
        try {
            if (choice.language != null) {
                if (!GameSettings.setLanguage(gameRoot, choice.language)) {
                    throw new IOException(getString(R.string.settings_write_error));
                }
            }
            final int fps = choice.fps;
            final Object rendererTag = checkedTag(rendererGroup);
            final String rendererChoice = "cpu".equals(rendererTag) ? "cpu" : "auto";
            GameSettings.set(gameRoot, "renderer", rendererChoice);
            GameSettings.set(gameRoot, "logic_fps", String.valueOf(fps));
            final int scale;
            if ((vulkanBuildAvailable || internalScaleAvailable) && !"cpu".equals(rendererChoice)
                    && scales != null) {
                final Object scaleTag = checkedTag(scales);
                scale = scaleTag instanceof Integer ? (Integer) scaleTag : currentScale;
                GameSettings.set(gameRoot, "internal_scale", String.valueOf(scale));
            } else {
                scale = 0; // no change: Android CPU renderer ignores internal scale
            }
            GameSettings.set(gameRoot, "show_fps", showFps.isChecked() ? "1" : "0");
            GameSettings.set(gameRoot, "fullscreen", fullscreen.isChecked() ? "1" : "0");
            final boolean applied = GameActivity.requestVideo(fps, scale,
                    fullscreen.isChecked() ? 1 : 0, showFps.isChecked() ? 1 : 0);
            Toast.makeText(this, applied ? R.string.settings_saved_applied
                    : R.string.settings_saved_next_start, Toast.LENGTH_LONG).show();
            setResult(RESULT_OK);
            finish();
        } catch (IOException error) {
            Toast.makeText(this, getString(R.string.settings_save_error,
                    error.getMessage() == null ? getString(R.string.settings_write_error)
                            : error.getMessage()), Toast.LENGTH_LONG).show();
        }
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

    private int intSetting(String key, int fallback, int min, int max) {
        try {
            final String value = GameSettings.get(gameRoot, key);
            if (value != null) {
                return Math.max(min, Math.min(max, Integer.parseInt(value.trim())));
            }
        } catch (NumberFormatException ignored) {
        }
        return fallback;
    }

    private boolean booleanSetting(String key, boolean fallback) {
        final String value = GameSettings.get(gameRoot, key);
        if ("0".equals(value)) {
            return false;
        }
        if ("1".equals(value)) {
            return true;
        }
        return fallback;
    }

    private TextView addText(LinearLayout parent, String text, float sizeSp, int color) {
        final TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        view.setPadding(0, dp(6), 0, 0);
        parent.addView(view, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return view;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
