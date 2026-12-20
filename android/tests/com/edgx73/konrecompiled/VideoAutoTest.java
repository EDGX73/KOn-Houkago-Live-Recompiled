package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Map;

/** Host test for the pure automatic video decisions. No Android runtime needed. */
public final class VideoAutoTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    private static void checkChoices(int[] choices, int... expected) {
        if (!Arrays.equals(choices, expected)) {
            throw new AssertionError("choices " + Arrays.toString(choices)
                    + " != " + Arrays.toString(expected));
        }
    }

    public static void main(String[] args) throws Exception {
        // Mode detection contract.
        check(VideoAuto.isAutomatic(null, null, null), "new install is automatic");
        check(VideoAuto.isAutomatic("", " ", ""), "blank keys are absent");
        check(!VideoAuto.isAutomatic("0", null, null), "video_auto=0 is manual");
        check(VideoAuto.isAutomatic("1", "60", "3"), "video_auto=1 wins over saved values");
        check(!VideoAuto.isAutomatic(null, "60", null), "existing logic_fps is manual");
        check(!VideoAuto.isAutomatic(null, null, "3"), "existing internal_scale is manual");

        // Predicted values: screen Hz and scale from the short side.
        VideoAuto.Prediction p = VideoAuto.predict(120, 1080, 0, 0, 0);
        check(p.fps == 120 && p.scale == 4, "120 Hz 1080p -> 120 fps 4x");
        p = VideoAuto.predict(60, 720, 0, 0, 0);
        check(p.fps == 60 && p.scale == 3, "60 Hz 720p -> 60 fps 3x");
        p = VideoAuto.predict(90, 1080, 0, 0, 0);
        check(p.fps == 90 && p.scale == 4, "90 Hz 1080p -> 90 fps 4x");
        p = VideoAuto.predict(143.7, 720, 0, 0, 0);
        check(p.fps == 144 && p.scale == 3, "Hz rounded to nearest");
        p = VideoAuto.predict(20, 272, 0, 0, 0);
        check(p.fps == 30 && p.scale == 1, "low Hz clamped to 30 and 272p -> 1x");
        p = VideoAuto.predict(300, 1440, 0, 0, 0);
        check(p.fps == 240 && p.scale == 4, "high Hz clamped to 240");
        check(VideoAuto.scaleForHeight(0) == 1, "unknown height falls back to 1x");
        check(VideoAuto.scaleForHeight(544) == 2, "544p fits 2x");
        check(VideoAuto.scaleForHeight(816) == 3, "816p fits 3x");
        check(VideoAuto.scaleForHeight(1088) == 4, "1088p fits 4x");
        check(VideoAuto.scaleForHeight(2400) == 4, "large screens cap at 4x");

        // Learned values apply only for the same screen Hz.
        p = VideoAuto.predict(120, 1080, 60, 2, 120);
        check(p.fps == 60 && p.scale == 2, "learned pair for 120 Hz is used");
        p = VideoAuto.predict(90, 1080, 60, 2, 120);
        check(p.fps == 90 && p.scale == 4, "learned pair ignored for another Hz");
        p = VideoAuto.predict(120, 1080, 60, 0, 120);
        check(p.fps == 120 && p.scale == 4, "learned fps needs its scale, as in the engine");
        p = VideoAuto.predict(120, 1080, 0, 2, 120);
        check(p.fps == 120 && p.scale == 4, "learned scale needs its fps");
        p = VideoAuto.predict(120, 720, 120, 4, 120);
        check(p.scale == 3, "learned scale never exceeds what the screen needs");
        check(VideoAuto.limitedPeakHz(120, VideoAuto.effectiveLimit(120, 60)) == 60
                && VideoAuto.limitedPeakHz(120, VideoAuto.effectiveLimit(Double.NaN, 0)) == 0
                && VideoAuto.limitedPeakHz(120, VideoAuto.effectiveLimit(Double.NaN, 60)) == 60,
                "a panel that stayed at 60 is announced even if the system says 120");

        // Saved changes: manual, auto from manual, auto staying auto, recalculate.
        Map<String, String> changes = VideoAuto.manualChanges();
        check(changes.size() == 1 && "0".equals(changes.get(VideoAuto.VIDEO_AUTO)),
                "manual writes only video_auto=0");
        changes = VideoAuto.automaticChanges(true);
        check("1".equals(changes.get(VideoAuto.VIDEO_AUTO))
                && "0".equals(changes.get(VideoAuto.AUTO_FPS))
                && "0".equals(changes.get(VideoAuto.AUTO_SCALE))
                && changes.size() == 3, "manual -> auto resets learned values");
        changes = VideoAuto.automaticChanges(false);
        check("1".equals(changes.get(VideoAuto.VIDEO_AUTO))
                && !changes.containsKey(VideoAuto.AUTO_FPS)
                && !changes.containsKey(VideoAuto.AUTO_SCALE)
                && !changes.containsKey(VideoAuto.LOGIC_FPS)
                && !changes.containsKey(VideoAuto.INTERNAL_SCALE),
                "staying auto keeps learned values and never writes logic/scale");
        changes = VideoAuto.automaticResetChanges();
        check("1".equals(changes.get(VideoAuto.VIDEO_AUTO))
                && "0".equals(changes.get(VideoAuto.AUTO_FPS))
                && "0".equals(changes.get(VideoAuto.AUTO_SCALE)),
                "menu auto resets learned values");
        changes = VideoAuto.recalculateChanges();
        check("0".equals(changes.get(VideoAuto.AUTO_FPS))
                && "0".equals(changes.get(VideoAuto.AUTO_SCALE))
                && changes.size() == 2, "recalculate resets only learned values");

        // Manual FPS choices keep 30/60/120 and add the real screen rate.
        checkChoices(VideoAuto.fpsChoices(120), 30, 60, 120);
        checkChoices(VideoAuto.fpsChoices(90), 30, 60, 90, 120);
        checkChoices(VideoAuto.fpsChoices(144), 30, 60, 120, 144);
        checkChoices(VideoAuto.fpsChoices(0), 30, 60, 120);
        checkChoices(VideoAuto.fpsChoices(300), 30, 60, 120, 240);
        checkChoices(VideoAuto.fpsChoices(20), 30, 60, 120);

        // SettingsSelection overload accepts the screen Hz when offered.
        int[] choices = VideoAuto.fpsChoices(90);
        check(SettingsSelection.normalFps(90, 60, choices) == 90, "90 Hz accepted");
        check(SettingsSelection.normalFps(45, 60, choices) == 60, "45 not offered keeps current");
        SettingsSelection.Choice selected = SettingsSelection.choose(true, "en", 90, 60, choices);
        check(!selected.languageMissing && "en".equals(selected.language) && selected.fps == 90,
                "SettingsSelection uses the screen Hz choices");

        // Physical-resolution mode filtering and rounding.
        check(VideoAuto.maxRefreshRateForCurrent(1080, 2400,
                new int[]{1080, 1080, 720}, new int[]{2400, 2400, 1600},
                new float[]{60f, 119.6f, 144f}) == 120,
                "max supported rate at current resolution, rounded");
        check(VideoAuto.maxRefreshRateForCurrent(1080, 2400,
                new int[]{720}, new int[]{1600}, new float[]{144f}) == 0,
                "no matching resolution means unreadable");
        check(VideoAuto.maxRefreshRateForCurrent(0, 2400,
                new int[]{1080}, new int[]{2400}, new float[]{120f}) == 0,
                "invalid current size means unreadable");

        // System peak_refresh_rate parsing and the >5 Hz limit notice.
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate(null)), "missing peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("")), "empty peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("0")), "zero peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("0.0")), "0.0 peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("Infinity")), "infinite peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("-60")), "negative peak is NaN");
        check(Double.isNaN(VideoAuto.parsePeakRefreshRate("fast")), "invalid peak is NaN");
        check(Math.abs(VideoAuto.parsePeakRefreshRate(" 60.0 ") - 60.0) < 1e-9,
                "peak 60 parsed");
        check(VideoAuto.screenLimited(120, 60), "120 vs 60 is limited");
        check(!VideoAuto.screenLimited(120, 115), "exactly 5 Hz difference is not limited");
        check(VideoAuto.screenLimited(120, 114.9), "more than 5 Hz difference is limited");
        check(!VideoAuto.screenLimited(120, Double.NaN), "absent peak is not limited");
        check(!VideoAuto.screenLimited(120, 0), "zero peak is not limited");
        check(!VideoAuto.screenLimited(120, Double.POSITIVE_INFINITY),
                "infinite peak is not limited");
        check(VideoAuto.limitedPeakHz(120, 59.6) == 60, "peak rounded for the notice");
        check(VideoAuto.limitedPeakHz(120, 115) == 0, "no notice at 5 Hz");

        // File-backed reading through GameSettings.
        final Path rootPath = Files.createTempDirectory("kon-video-auto");
        final File root = rootPath.toFile();
        final Path settings = rootPath.resolve("config/settings.ini");
        Files.createDirectories(settings.getParent());
        check(VideoAuto.isAutomatic(root), "file new install is automatic");
        Files.write(settings, "logic_fps=60\ninternal_scale=3\n".getBytes(StandardCharsets.UTF_8));
        check(!VideoAuto.isAutomatic(root), "file with manual values is manual");
        Files.write(settings, ("video_auto=1\nauto_fps=60\nauto_scale=2\nauto_hz=120\n"
                + "screen_hz=120\nscreen_height=1080\n").getBytes(StandardCharsets.UTF_8));
        check(VideoAuto.isAutomatic(root), "file video_auto=1 is automatic");
        p = VideoAuto.predict(root, 119.9, 1080);
        check(p.fps == 60 && p.scale == 2, "file learned values used for matching Hz");
        check(VideoAuto.predict(root, 90, 1080).fps == 90, "file learned values ignored at 90 Hz");

        System.out.println("PASS VideoAuto: mode, prediction, choices, changes, screen limit");
    }
}
