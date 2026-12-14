package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/**
 * PC test for the Settings save path (no Android runtime needed).
 *
 * <p>Covers the 020920 bug: with JP installed and checked, choosing 60 must
 * write {@code logic_fps=60} without the "choose an installed language" toast;
 * going back to 30 must write {@code logic_fps=30}. The language decision only
 * reads the language tag, never the FPS group. A source contract check keeps
 * every programmatic RadioButton on a unique id and checked through its group.
 */
public final class SettingsSelectionTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    private static void disc(Path root, String language) throws Exception {
        final Path file = root.resolve("analysis/extracted/" + GameSettings.discFolder(language)
                + "/PSP_GAME/USRDIR/std.cpk");
        Files.createDirectories(file.getParent());
        Files.write(file, new byte[]{1});
        final Path eboot = root.resolve("analysis/extracted/" + GameSettings.discFolder(language)
                + "/PSP_GAME/SYSDIR/EBOOT.BIN");
        Files.createDirectories(eboot.getParent());
        Files.write(eboot, new byte[]{2});
        final Path sound = root.resolve("analysis/extracted/jp/PSP_GAME/USRDIR/snd.cpk");
        Files.createDirectories(sound.getParent());
        Files.write(sound, new byte[]{3});
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-settings-selection");
        final File root = rootPath.toFile();
        final Path settings = rootPath.resolve("config/settings.ini");
        Files.createDirectories(settings.getParent());
        Files.write(settings, "language=ja\nlogic_fps=30\ninternal_scale=3\n"
                .getBytes(StandardCharsets.UTF_8));
        disc(rootPath, "ja");
        disc(rootPath, "en");
        check(GameSettings.installedLanguages(root).size() == 2, "jp+en installed");

        // JP checked, user picks 60: save 60, no language toast.
        SettingsSelection.Choice sixty = SettingsSelection.choose(true, "ja", 60, 30);
        check(!sixty.languageMissing, "jp+60 has no language toast");
        check("ja".equals(sixty.language), "jp is the saved language");
        check(sixty.fps == 60, "60 selected");
        GameSettings.set(root, "logic_fps", String.valueOf(sixty.fps));
        List<String> lines = Files.readAllLines(settings, StandardCharsets.UTF_8);
        check(lines.contains("logic_fps=60"), "settings.ini logic_fps=60");
        check(lines.contains("language=ja"), "settings.ini keeps language=ja");
        check(lines.contains("internal_scale=3"), "CPU save does not rewrite internal_scale");
        check(lines.stream().noneMatch(line -> line.startsWith("logic_rate_fps")),
                "logic_rate_fps is not a settings key");

        // Back to 30: save 30, still no toast.
        SettingsSelection.Choice thirty = SettingsSelection.choose(true, "ja", 30, 60);
        check(!thirty.languageMissing, "jp+30 has no language toast");
        check(thirty.fps == 30, "30 selected");
        GameSettings.set(root, "logic_fps", String.valueOf(thirty.fps));
        lines = Files.readAllLines(settings, StandardCharsets.UTF_8);
        check(lines.contains("logic_fps=30"), "settings.ini logic_fps=30");

        // Only a missing language selection with discs asks for a language, even
        // when the FPS group has a valid value.
        check(SettingsSelection.choose(true, null, 60, 30).languageMissing,
                "missing language with discs toasts");
        check(!SettingsSelection.choose(false, null, 60, 30).languageMissing,
                "no discs does not toast");
        check(SettingsSelection.choose(false, null, 60, 30).language == null,
                "no discs leaves language untouched");
        check(SettingsSelection.choose(true, "ja", -1, 30).fps == 30,
                "missing fps keeps current");
        check(SettingsSelection.choose(true, "ja", 120, 60).fps == 120,
                "120 fps supported");
        check(SettingsSelection.normalFps(45, 60) == 60, "invalid fps keeps current");

        // Source contract for the 020920 cause: unique ids and checked via group.
        final Path activity = Path.of(args.length > 0 ? args[0]
                : "android/app/java/com/edgx73/konrecompiled/SettingsActivity.java");
        final String source = Files.readString(activity, StandardCharsets.UTF_8);
        final int created = count(source, "new RadioButton(this)");
        final int ids = count(source, "setId(View.generateViewId())");
        check(created > 0 && ids == created,
                "every programmatic RadioButton has a generated id: " + ids + "/" + created);
        check(!source.contains("button.setChecked("),
                "no radio is checked before joining its RadioGroup");
        check(count(source, "getCheckedRadioButtonId()") == 1,
                "only checkedTag reads a group selection");
        check(source.contains("checkedTag(languages)"), "language reads the language group");
        check(source.contains("checkedTag(fpsGroup)"), "fps reads the fps group");

        System.out.println("PASS SettingsSelection: jp+60/jp+30 saves, language-only "
                + "validation, unique radio ids");
    }

    private static int count(String text, String needle) {
        int total = 0;
        int from = 0;
        while ((from = text.indexOf(needle, from)) >= 0) {
            total++;
            from += needle.length();
        }
        return total;
    }
}
