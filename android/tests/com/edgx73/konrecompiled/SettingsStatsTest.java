package com.edgx73.konrecompiled;

import static com.edgx73.konrecompiled.DiscFixture.disc;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashMap;
import java.util.Map;

/** Host test for the independent on-screen statistics settings and labels. */
public final class SettingsStatsTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) throws Exception {
        final String[] keys = {
                "stat_speed", "stat_resolution", "stat_temperature", "stat_frametime",
                "stat_cpu", "stat_memory", "stat_battery"
        };
        final Path rootPath = Files.createTempDirectory("kon-stats-settings");
        final File root = rootPath.toFile();
        disc(rootPath, GameSettings.JA);
        for (final String key : keys) {
            check(GameSettings.get(root, key) == null, "missing stats key defaults to off: " + key);
        }
        final Map<String, String> values = new LinkedHashMap<>();
        values.put("show_fps", "1");
        for (final String key : keys) {
            values.put(key, "0");
        }
        GameSettings.setAll(root, values);
        check("1".equals(GameSettings.get(root, "show_fps")), "show_fps remains its own switch");
        for (final String key : keys) {
            check("0".equals(GameSettings.get(root, key)), "saved 0 for " + key);
        }
        for (final String key : keys) {
            GameSettings.set(root, key, "1");
            check("1".equals(GameSettings.get(root, key)), "saved 1 for " + key);
            GameSettings.set(root, key, "0");
            check("0".equals(GameSettings.get(root, key)), "independent roundtrip for " + key);
        }
        check("1".equals(GameSettings.get(root, "show_fps")), "toggling stats preserves show_fps");

        final String activity = Files.readString(
                Path.of("android/app/java/com/edgx73/konrecompiled/SettingsActivity.java"),
                StandardCharsets.UTF_8);
        check(activity.contains("\"stat_speed\"") && activity.contains("\"stat_resolution\"")
                        && activity.contains("\"stat_temperature\"") && activity.contains("\"stat_frametime\"")
                        && activity.contains("\"stat_cpu\"") && activity.contains("\"stat_memory\"")
                        && activity.contains("\"stat_battery\""),
                "SettingsActivity handles every stat key");
        check(activity.contains("booleanSetting(STAT_KEYS[i], false)"),
                "stat switches default to off");
        check(activity.contains("selection.put(STAT_KEYS[i]"), "stat switches are saved");
        check(activity.contains("R.string.settings_show_fps"), "FPS switch still present");
        check(activity.contains("Glass.styleCheck"), "switches have visible focus style");

        final String english = Files.readString(Path.of("android/app/res/values/strings.xml"),
                StandardCharsets.UTF_8);
        final String spanish = Files.readString(Path.of("android/app/res/values-es/strings.xml"),
                StandardCharsets.UTF_8);
        final String[][] expected = {
                {"settings_stat_speed", "Game speed", "Velocidad del juego"},
                {"settings_stat_resolution", "Resolution", "Resoluci\u00f3n"},
                {"settings_stat_temperature", "Temperature", "Temperatura"},
                {"settings_stat_frametime", "Frame time", "Tiempo por fotograma"},
                {"settings_stat_cpu", "CPU usage", "Uso de CPU"},
                {"settings_stat_memory", "Memory", "Memoria"},
                {"settings_stat_battery", "Battery", "Bater\u00eda"},
        };
        for (final String[] row : expected) {
            check(english.contains("name=\"" + row[0] + "\">" + row[1] + "<"),
                    "English label " + row[0]);
            check(spanish.contains("name=\"" + row[0] + "\">" + row[2] + "<"),
                    "Spanish label " + row[0]);
        }
        System.out.println("PASS SettingsStats: 7 independent switches, defaults 0, labels ES/EN, focus style");
    }
}
