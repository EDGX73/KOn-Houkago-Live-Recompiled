package com.edgx73.konrecompiled;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.TreeSet;

/**
 * Pure decisions for automatic video settings (config/settings.ini contract).
 *
 * <p>No Android imports: the host tests run it with javac/java. Android classes
 * only read the screen metrics and the system's peak refresh rate, then hand
 * the plain values to this class.
 */
final class VideoAuto {
    static final String VIDEO_AUTO = "video_auto";
    static final String LOGIC_FPS = "logic_fps";
    static final String INTERNAL_SCALE = "internal_scale";
    static final String AUTO_FPS = "auto_fps";
    static final String AUTO_SCALE = "auto_scale";
    static final String AUTO_HZ = "auto_hz";
    static final String SCREEN_HZ = "screen_hz";
    static final String SCREEN_HEIGHT = "screen_height";
    /** Refresh the panel really kept in the last game when it was below screen_hz. */
    static final String PANEL_HZ = "panel_hz";
    static final String PEAK_REFRESH_RATE = "peak_refresh_rate";

    static final int MIN_FPS = 30;
    static final int MAX_FPS = 240;
    static final int MIN_SCALE = 1;
    static final int MAX_SCALE = 4;
    static final int BASE_HEIGHT = 272;
    /** Screen short side may be up to 5 % smaller than the output height. */
    static final double SCALE_TOLERANCE = 0.05;
    static final double LIMIT_TOLERANCE_HZ = 5.0;
    private static final int[] BASE_FPS = {30, 60, 120};

    private VideoAuto() {
    }

    static final class Prediction {
        final int fps;
        final int scale;

        Prediction(int fps, int scale) {
            this.fps = fps;
            this.scale = scale;
        }
    }

    /**
     * Effective mode: explicit video_auto wins. When absent (or empty), a clean
     * installation with neither logic_fps nor internal_scale starts automatic;
     * any of those keys means the player already chose a manual value.
     */
    static boolean isAutomatic(String videoAuto, String logicFps, String internalScale) {
        if (videoAuto != null && !videoAuto.trim().isEmpty()) {
            return "1".equals(videoAuto.trim());
        }
        return isBlank(logicFps) && isBlank(internalScale);
    }

    static boolean isAutomatic(File root) {
        return isAutomatic(GameSettings.get(root, VIDEO_AUTO),
                GameSettings.get(root, LOGIC_FPS),
                GameSettings.get(root, INTERNAL_SCALE));
    }

    /** Predicted values from the screen metrics and the learned per-Hz pair. */
    static Prediction predict(double screenHz, int screenHeight,
                              int autoFps, int autoScale, int autoHz) {
        final int roundedHz = Double.isFinite(screenHz) && screenHz > 0.0
                ? Math.round((float) screenHz) : 60;
        final int hz = clamp(roundedHz, MIN_FPS, MAX_FPS);
        int fps = hz;
        int scale = scaleForHeight(screenHeight);
        // Both values or neither, as the engine reads them (AutoVideo::start).
        if (autoHz == hz && autoFps >= MIN_FPS && autoScale > 0) {
            fps = Math.min(autoFps, hz);
            scale = Math.min(autoScale, scale);
        }
        return new Prediction(fps, scale);
    }

    static Prediction predict(File root, double screenHz, int screenHeight) {
        return predict(screenHz, screenHeight,
                positiveInt(GameSettings.get(root, AUTO_FPS)),
                positiveInt(GameSettings.get(root, AUTO_SCALE)),
                positiveInt(GameSettings.get(root, AUTO_HZ)));
    }

    /**
     * Smallest scale 1..4 whose 272-line output covers the screen short side
     * minus the 5 % tolerance. Integer arithmetic avoids rounding drift.
     */
    static int scaleForHeight(int screenHeight) {
        if (screenHeight <= 0) {
            return MIN_SCALE;
        }
        final long needed = (long) screenHeight * 95L;
        for (int scale = MIN_SCALE; scale <= MAX_SCALE; scale++) {
            if ((long) scale * BASE_HEIGHT * 100L >= needed) {
                return scale;
            }
        }
        return MAX_SCALE;
    }

    static int clampedFps(double screenHz) {
        if (!Double.isFinite(screenHz) || screenHz <= 0.0) {
            return 0;
        }
        return clamp(Math.round((float) screenHz), MIN_FPS, MAX_FPS);
    }

    /** Manual FPS choices: 30/60/120 plus the real screen rate when different. */
    static int[] fpsChoices(double screenHz) {
        final TreeSet<Integer> values = new TreeSet<>();
        for (int base : BASE_FPS) {
            values.add(base);
        }
        final int real = clampedFps(screenHz);
        if (real > 0) {
            values.add(real);
        }
        final int[] result = new int[values.size()];
        int index = 0;
        for (int value : values) {
            result[index++] = value;
        }
        return result;
    }

    static Map<String, String> manualChanges() {
        final Map<String, String> changes = new LinkedHashMap<>();
        changes.put(VIDEO_AUTO, "0");
        return changes;
    }

    /**
     * Saving in automatic mode. Learned values are only reset when the player
     * comes from manual mode; staying automatic keeps what the engine learned.
     */
    static Map<String, String> automaticChanges(boolean wasManual) {
        final Map<String, String> changes = new LinkedHashMap<>();
        changes.put(VIDEO_AUTO, "1");
        if (wasManual) {
            changes.put(AUTO_FPS, "0");
            changes.put(AUTO_SCALE, "0");
        }
        return changes;
    }

    /** Menu "Automatic quality: Yes": enable and forget earlier learning. */
    static Map<String, String> automaticResetChanges() {
        final Map<String, String> changes = new LinkedHashMap<>();
        changes.put(VIDEO_AUTO, "1");
        changes.put(AUTO_FPS, "0");
        changes.put(AUTO_SCALE, "0");
        return changes;
    }

    /** Settings "Recalculate": forget learned values, keep the mode untouched. */
    static Map<String, String> recalculateChanges() {
        final Map<String, String> changes = new LinkedHashMap<>();
        changes.put(AUTO_FPS, "0");
        changes.put(AUTO_SCALE, "0");
        return changes;
    }

    /** Reads a positive integer setting, or returns 0 when absent/invalid. */
    static int positiveInt(String value) {
        if (value == null) {
            return 0;
        }
        try {
            final int parsed = Integer.parseInt(value.trim());
            return parsed > 0 ? parsed : 0;
        } catch (NumberFormatException error) {
            return 0;
        }
    }

    /**
     * Max refresh rate among supported modes sharing the current physical
     * resolution, rounded to whole Hz; 0 when it cannot be determined.
     */
    static int maxRefreshRateForCurrent(int currentWidth, int currentHeight,
                                        int[] widths, int[] heights, float[] rates) {
        if (widths == null || heights == null || rates == null
                || currentWidth <= 0 || currentHeight <= 0) {
            return 0;
        }
        final int count = Math.min(widths.length, Math.min(heights.length, rates.length));
        float best = 0f;
        for (int i = 0; i < count; i++) {
            if (widths[i] == currentWidth && heights[i] == currentHeight
                    && Float.isFinite(rates[i]) && rates[i] > best) {
                best = rates[i];
            }
        }
        if (!(best > 0f)) {
            return 0;
        }
        final int rounded = Math.round(best);
        return Math.max(0, rounded);
    }

    /**
     * Parses Settings.System "peak_refresh_rate". Missing, non-positive,
     * non-finite or invalid values return NaN and mean no usable system limit.
     */
    static double parsePeakRefreshRate(String raw) {
        if (raw == null) {
            return Double.NaN;
        }
        final String text = raw.trim();
        if (text.isEmpty()) {
            return Double.NaN;
        }
        try {
            final double value = Double.parseDouble(text);
            if (!Double.isFinite(value) || value <= 0.0) {
                return Double.NaN;
            }
            return value;
        } catch (NumberFormatException error) {
            return Double.NaN;
        }
    }

    /** True only when a usable system limit is more than 5 Hz below the screen. */
    static boolean screenLimited(double displayMaxHz, double peakHz) {
        return Double.isFinite(displayMaxHz) && displayMaxHz > 0.0
                && Double.isFinite(peakHz) && peakHz > 0.0
                && displayMaxHz - peakHz > LIMIT_TOLERANCE_HZ;
    }

    /** The lower of the system's setting and what the panel really did (0 = unknown). */
    static double effectiveLimit(double peakHz, int panelHz) {
        if (panelHz <= 0) {
            return peakHz;
        }
        return Double.isFinite(peakHz) ? Math.min(peakHz, panelHz) : panelHz;
    }

    /** Rounded system limit to show in the notice, or 0 when not limited. */
    static int limitedPeakHz(double displayMaxHz, double peakHz) {
        if (!screenLimited(displayMaxHz, peakHz)) {
            return 0;
        }
        return Math.max(1, Math.round((float) peakHz));
    }

    private static boolean isBlank(String value) {
        return value == null || value.trim().isEmpty();
    }

    private static int clamp(int value, int min, int max) {
        return Math.max(min, Math.min(max, value));
    }
}
