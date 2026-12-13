package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;

/** Plain-Java test for the settings file format; run with javac/java, no Android. */
public final class GameSettingsTest {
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

    private static void locale(Path root, String language) throws Exception {
        final Path file = root.resolve("assets/locales/" + language
                + "/PSP_GAME/USRDIR/std.cpk");
        Files.createDirectories(file.getParent());
        Files.write(file, new byte[]{1});
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-settings-test");
        final File root = rootPath.toFile();
        final Path settings = rootPath.resolve("config/settings.ini");
        Files.createDirectories(settings.getParent());
        Files.write(settings, ("# keep this comment\nlogic_fps=60\nlanguage=ja\n"
                + "internal_scale=3\naudio_block_ms=46\n").getBytes(StandardCharsets.UTF_8));

        disc(rootPath, "ja");
        disc(rootPath, "en");
        check("ja".equals(GameSettings.language(root)), "read language");
        check(GameSettings.installedLanguages(root).size() == 2, "both discs");

        GameSettings.set(root, "show_fps", "0");
        GameSettings.set(root, "fullscreen", "1");
        check("3".equals(GameSettings.get(root, "internal_scale")), "scale key");
        check("0".equals(GameSettings.get(root, "show_fps")), "show_fps key");
        check("1".equals(GameSettings.get(root, "fullscreen")), "fullscreen key");
        GameSettings.set(root, "logic_fps", "30");
        check("30".equals(GameSettings.get(root, "logic_fps")), "fps 30");
        GameSettings.set(root, "logic_fps", "60");
        check("60".equals(GameSettings.get(root, "logic_fps")), "fps 60");

        check(GameSettings.setLanguage(root, "en"), "write language");
        check("en".equals(GameSettings.language(root)), "round-trip language");
        final List<String> lines = Files.readAllLines(settings, StandardCharsets.UTF_8);
        check(lines.contains("logic_fps=60"), "preserve logic_fps");
        check(lines.contains("# keep this comment"), "preserve comment");
        check(lines.contains("audio_block_ms=46"), "preserve audio");
        check(lines.stream().filter(line -> line.startsWith("language=")).count() == 1,
                "one language line");

        GameSettings.set(root, "language", "ja");
        check("ja".equals(GameSettings.ensureLanguage(root, "en")), "keep installed current");
        Files.deleteIfExists(settings);
        check("en".equals(GameSettings.ensureLanguage(root, "en")), "write fallback when absent");
        check("en".equals(GameSettings.language(root)), "fallback saved");

        check(!GameSettings.setLanguage(root, "fr"), "reject unknown language");
        locale(rootPath, "pt-br");
        check(GameSettings.installedLanguages(root).contains("pt-br"), "locale detection");
        check(GameSettings.setLanguage(root, "pt-br"), "locale selection");
        check("pt-br".equals(GameSettings.language(root)), "locale round-trip");
        check(GameSettings.hasDisc(root, GameSettings.JA), "jp folder is language ja");
        check(GameSettings.hasDisc(root, GameSettings.EN), "en folder is language en");
        final Path sound = rootPath.resolve("analysis/extracted/jp/PSP_GAME/USRDIR/snd.cpk");
        Files.delete(sound);
        check(GameSettings.installedLanguages(root).isEmpty(), "missing shared sound disables every language");
        Files.write(sound, new byte[0]);
        check(!GameSettings.hasDisc(root, "ja"), "empty shared sound is incomplete");
        disc(rootPath, "ja");
        final Path eboot = rootPath.resolve("analysis/extracted/jp/PSP_GAME/SYSDIR/EBOOT.BIN");
        Files.delete(eboot);
        check(!GameSettings.hasDisc(root, "ja"), "missing EBOOT disables disc");
        System.out.println("PASS GameSettings: jp/en/locale, read/write, preserve keys, video/fps validation");
    }
}
