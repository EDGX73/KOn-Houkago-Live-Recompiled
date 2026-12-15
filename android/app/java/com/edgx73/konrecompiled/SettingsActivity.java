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
 * reads, and passed to the game activity. The launcher saves the complete
 * selection before starting the game. The runtime accepts rates above 30 only when the generated module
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
    private RadioGroup fpsPosGroup;
    private RadioGroup fpsSizeGroup;
    private RadioGroup fpsStyleGroup;
    private LinearLayout fpsCustomBox;
    private ScrollView settingsScroll;
    private CheckBox showFps;
    private CheckBox adaptiveScale;
    private CheckBox fullscreen;
    private String currentLanguage;
    private String currentRenderer;
    private int currentScale;
    private int currentFps;
    private boolean currentShowFps;
    private String currentFpsPos;
    private String currentFpsSize;
    private String currentFpsStyle;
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
        currentFpsPos = GameSettings.fpsPosition(gameRoot);
        currentFpsSize = GameSettings.fpsSize(gameRoot);
        currentFpsStyle = GameSettings.fpsStyle(gameRoot);
        currentFullscreen = booleanSetting("fullscreen", true);
        setContentView(buildUi());
    }

    @Override
    public void onConfigurationChanged(android.content.res.Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        if (settingsScroll != null) settingsScroll.requestApplyInsets();
    }

    private ViewGroup buildUi() {
        final int pad = dp(20);
        final ScrollView scroll = new ScrollView(this);
        settingsScroll = scroll;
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
        title.setText(R.string.settings_title);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextColor(COLOR_PRIMARY);
        root.addView(title);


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
        Glass.panel(root,8,10).addView(languages);

        if (installed.isEmpty()) {
            addText(root, getString(R.string.settings_no_disc), 14, 0xFFB00020);
        } else if (installed.size() == 1) {
            addText(root, getString(R.string.settings_one_disc), 13, COLOR_MUTED);
        }

        final TextView videoHeading = addText(root, getString(R.string.settings_video_title),
                18, COLOR_PRIMARY);
        videoHeading.setTypeface(Typeface.DEFAULT_BOLD);
        videoHeading.setPadding(0, dp(18), 0, 0);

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
        Glass.panel(root,8,10).addView(rendererGroup);
        addText(root, getString(R.string.settings_renderer_note), 12, COLOR_MUTED);

        final TextView fpsTitle = addText(root, getString(R.string.settings_fps_title),
                15, COLOR_TEXT);
        fpsTitle.setTypeface(Typeface.DEFAULT_BOLD);
        fpsGroup = new RadioGroup(this);
        configureSegments(fpsGroup);
        for (int fps : new int[]{30, 60, 120}) {
            final RadioButton button = new RadioButton(this);
            button.setId(View.generateViewId());
            button.setText(Integer.toString(fps));
            button.setTag(fps);
            addSegment(fpsGroup,button);
        }
        checkTag(fpsGroup, currentFps);
        Glass.panel(root,8,10).addView(fpsGroup);
        addText(root, getString(R.string.settings_fps_note), 12, COLOR_MUTED);

        if (vulkanBuildAvailable || internalScaleAvailable) {
            final TextView scaleTitle = addText(root, getString(R.string.settings_scale_title),
                    15, COLOR_TEXT);
            scaleTitle.setTypeface(Typeface.DEFAULT_BOLD);
            scales = new RadioGroup(this);
            configureSegments(scales);
            for (int scale = 1; scale <= 4; scale++) {
                final RadioButton button = new RadioButton(this);
                button.setId(View.generateViewId());
                button.setText(scale + "×\n" + (272*scale) + "p");
                button.setTag(scale);
                addSegment(scales,button);
            }
            checkTag(scales, currentScale);
            setGroupEnabled(scales, !"cpu".equals(currentRenderer));
            Glass.panel(root,8,10).addView(scales);
            adaptiveScale = new CheckBox(this);
            adaptiveScale.setText("Resolución adaptable");
            adaptiveScale.setChecked(booleanSetting("adaptive_scale", true));
            adaptiveScale.setEnabled(!"cpu".equals(currentRenderer));
            root.addView(adaptiveScale);
            addText(root, "Baja la resolución si caen los FPS y vuelve a subirla cuando se estabilizan. El valor elegido es el máximo.", 14, COLOR_MUTED);
            rendererGroup.setOnCheckedChangeListener((group, checkedId) -> {
                final Object tag = checkedTag(rendererGroup);
                setGroupEnabled(scales, !"cpu".equals(tag));
                adaptiveScale.setEnabled(!"cpu".equals(tag));
            });
        }

        showFps = new CheckBox(this);
        showFps.setText(R.string.settings_show_fps);
        showFps.setChecked(currentShowFps);
        LinearLayout options = Glass.panel(root,14,10);
        options.addView(showFps);

        fpsCustomBox = new LinearLayout(this);
        fpsCustomBox.setOrientation(LinearLayout.VERTICAL);
        fpsCustomBox.setPadding(dp(4), dp(4), dp(4), dp(8));

        final TextView posTitle = addText(fpsCustomBox, getString(R.string.settings_fps_pos_title), 14, COLOR_TEXT);
        posTitle.setTypeface(Typeface.DEFAULT_BOLD);
        fpsPosGroup = new RadioGroup(this);
        configureSegments(fpsPosGroup);
        addTaggedSegment(fpsPosGroup, getString(R.string.settings_fps_pos_tl), "top_left");
        addTaggedSegment(fpsPosGroup, getString(R.string.settings_fps_pos_tr), "top_right");
        addTaggedSegment(fpsPosGroup, getString(R.string.settings_fps_pos_bl), "bottom_left");
        addTaggedSegment(fpsPosGroup, getString(R.string.settings_fps_pos_br), "bottom_right");
        checkTag(fpsPosGroup, currentFpsPos);
        fpsCustomBox.addView(fpsPosGroup, new LinearLayout.LayoutParams(-1, -2));

        final TextView sizeTitle = addText(fpsCustomBox, getString(R.string.settings_fps_size_title), 14, COLOR_TEXT);
        sizeTitle.setTypeface(Typeface.DEFAULT_BOLD);
        fpsSizeGroup = new RadioGroup(this);
        configureSegments(fpsSizeGroup);
        addTaggedSegment(fpsSizeGroup, getString(R.string.settings_fps_size_small), "small");
        addTaggedSegment(fpsSizeGroup, getString(R.string.settings_fps_size_medium), "medium");
        addTaggedSegment(fpsSizeGroup, getString(R.string.settings_fps_size_large), "large");
        checkTag(fpsSizeGroup, currentFpsSize);
        fpsCustomBox.addView(fpsSizeGroup, new LinearLayout.LayoutParams(-1, -2));

        final TextView styleTitle = addText(fpsCustomBox, getString(R.string.settings_fps_style_title), 14, COLOR_TEXT);
        styleTitle.setTypeface(Typeface.DEFAULT_BOLD);
        fpsStyleGroup = new RadioGroup(this);
        configureSegments(fpsStyleGroup);
        addTaggedSegment(fpsStyleGroup, getString(R.string.settings_fps_style_clean), "clean");
        addTaggedSegment(fpsStyleGroup, getString(R.string.settings_fps_style_pill), "pill");
        checkTag(fpsStyleGroup, currentFpsStyle);
        fpsCustomBox.addView(fpsStyleGroup, new LinearLayout.LayoutParams(-1, -2));

        fpsCustomBox.setVisibility(currentShowFps ? View.VISIBLE : View.GONE);
        options.addView(fpsCustomBox, new LinearLayout.LayoutParams(-1, -2));
        showFps.setOnCheckedChangeListener((buttonView, isChecked) ->
                fpsCustomBox.setVisibility(isChecked ? View.VISIBLE : View.GONE));

        fullscreen = new CheckBox(this);
        fullscreen.setText(R.string.settings_fullscreen);
        fullscreen.setChecked(currentFullscreen);
        options.addView(fullscreen);

        final Button save = new Button(this);
        save.setText(R.string.settings_save);
        Glass.style(save,true);
        save.setOnClickListener(view -> saveSettings());
        root.addView(save,buttonLayout());

        final Button controls = new Button(this);
        controls.setText(R.string.button_controls_help);
        Glass.style(controls,false);
        controls.setOnClickListener(view -> HelpDialog.show(this));
        root.addView(controls,buttonLayout());

        final Button remap = new Button(this);
        remap.setText(R.string.button_controls_remap);
        Glass.style(remap,false);
        remap.setOnClickListener(view -> startActivity(new Intent(this, ControlsActivity.class)));
        root.addView(remap,buttonLayout());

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

    private LinearLayout.LayoutParams buttonLayout() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1,-2);
        lp.topMargin = dp(12);
        return lp;
    }

    private void configureSegments(RadioGroup group) {
        android.content.res.Configuration config = getResources().getConfiguration();
        group.setOrientation(config.screenWidthDp < 350 || config.fontScale > 1.22f
                ? RadioGroup.VERTICAL : RadioGroup.HORIZONTAL);
    }

    private void addTaggedSegment(RadioGroup group, String label, String tag) {
        final RadioButton button = new RadioButton(this);
        button.setId(View.generateViewId());
        button.setText(label);
        button.setTag(tag);
        addSegment(group, button);
    }

    private void addSegment(RadioGroup group, RadioButton button) {
        boolean vertical = group.getOrientation() == RadioGroup.VERTICAL;
        if (vertical) button.setText(button.getText().toString().replace('\n',' '));
        button.setButtonDrawable((android.graphics.drawable.Drawable)null);
        button.setGravity(android.view.Gravity.CENTER);
        button.setTextSize(15);
        button.setMinHeight(dp(52));
        button.setPadding(dp(2),dp(6),dp(2),dp(6));
        int checked = android.R.attr.state_checked, disabled = -android.R.attr.state_enabled;
        android.graphics.drawable.StateListDrawable bg = new android.graphics.drawable.StateListDrawable();
        bg.addState(new int[]{disabled},new android.graphics.drawable.ColorDrawable(0x00000000));
        bg.addState(new int[]{checked},Glass.surface(button,15,true));
        bg.addState(new int[]{android.R.attr.state_pressed},Glass.surface(button,15,false));
        button.setBackground(bg);
        button.setTextColor(new android.content.res.ColorStateList(
                new int[][]{{disabled},{checked},{}},new int[]{0xff807b8a,0xffffffff,Glass.INK}));
        group.addView(button,new RadioGroup.LayoutParams(vertical?-1:0,-2,vertical?0:1));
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
            java.util.Map<String,String> selection = new java.util.LinkedHashMap<>();
            if (choice.language != null) selection.put(GameSettings.LANGUAGE,choice.language);
            final int fps = choice.fps;
            final Object rendererTag = checkedTag(rendererGroup);
            final String rendererChoice = "cpu".equals(rendererTag) ? "cpu" : "auto";
            selection.put("renderer",rendererChoice);
            selection.put("logic_fps",String.valueOf(fps));
            final int scale;
            if ((vulkanBuildAvailable || internalScaleAvailable) && !"cpu".equals(rendererChoice)
                    && scales != null) {
                final Object scaleTag = checkedTag(scales);
                scale = scaleTag instanceof Integer ? (Integer) scaleTag : currentScale;
                selection.put("internal_scale",String.valueOf(scale));
            } else {
                scale = 0; // no change: Android CPU renderer ignores internal scale
            }
            selection.put("show_fps",showFps.isChecked() ? "1" : "0");
            if (adaptiveScale != null) selection.put("adaptive_scale", adaptiveScale.isChecked() ? "1" : "0");
            final Object posTag = checkedTag(fpsPosGroup);
            if (posTag != null) selection.put(GameSettings.FPS_POSITION, String.valueOf(posTag));
            final Object sizeTag = checkedTag(fpsSizeGroup);
            if (sizeTag != null) selection.put(GameSettings.FPS_SIZE, String.valueOf(sizeTag));
            final Object styleTag = checkedTag(fpsStyleGroup);
            if (styleTag != null) selection.put(GameSettings.FPS_STYLE, String.valueOf(styleTag));
            selection.put("fullscreen",fullscreen.isChecked() ? "1" : "0");
            GameSettings.setAll(gameRoot,selection);
            Toast.makeText(this, R.string.settings_saved_next_start, Toast.LENGTH_SHORT).show();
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
