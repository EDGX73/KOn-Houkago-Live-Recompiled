package com.edgx73.konrecompiled;

import static com.edgx73.konrecompiled.DiscFixture.disc;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;

/** Plain-Java test for the app interface language; no Android runtime needed. */
public final class UiTextTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-ui-text-test");
        final File root = rootPath.toFile();

        check(UiText.saved(root) == null, "no ui_language before first choice");
        check(UiText.ES.equals(UiText.systemDefault(new Locale("es"))), "Spanish system -> es");
        check(UiText.EN.equals(UiText.systemDefault(Locale.ENGLISH)), "English system -> en");
        check(UiText.EN.equals(UiText.systemDefault(Locale.FRENCH)), "other system -> en");
        check(UiText.EN.equals(UiText.load(root, Locale.ENGLISH)),
                "system default used when ui_language is absent");
        check("Hello".equals(UiText.tr("Hola", "Hello")), "tr follows default");
        UiText.use(UiText.ES);
        check(UiText.ES.equals(UiText.language()), "use es");
        check("Hola".equals(UiText.tr("Hola", "Hello")), "tr es");
        UiText.use(UiText.EN);
        check(UiText.EN.equals(UiText.language()), "use en");
        check("Hello".equals(UiText.tr("Hola", "Hello")), "tr en");
        UiText.use("fr");
        check(UiText.ES.equals(UiText.language()), "unknown value falls back to es");

        disc(rootPath, GameSettings.JA);
        final Map<String, String> existing = new LinkedHashMap<>();
        existing.put("logic_fps", "60");
        existing.put(GameSettings.LANGUAGE, GameSettings.JA);
        existing.put("renderer", "auto");
        existing.put("audio_block_ms", "46");
        GameSettings.setAll(root, existing);
        check(UiText.saved(root) == null, "other settings do not imply ui_language");

        GameSettings.set(root, UiText.KEY, UiText.EN);
        check(UiText.EN.equals(UiText.saved(root)), "saved en");
        check("60".equals(GameSettings.get(root, "logic_fps")), "other setting preserved: logic_fps");
        check(GameSettings.JA.equals(GameSettings.get(root, GameSettings.LANGUAGE)),
                "other setting preserved: language");
        check("auto".equals(GameSettings.get(root, "renderer")), "other setting preserved: renderer");
        check("46".equals(GameSettings.get(root, "audio_block_ms")),
                "other setting preserved: audio_block_ms");
        final String settings = Files.readString(rootPath.resolve(GameSettings.FILE),
                StandardCharsets.UTF_8);
        check(settings.contains("ui_language=en"), "settings.ini has ui_language=en");

        check(UiText.EN.equals(UiText.load(root, new Locale("es"))),
                "saved language wins over Spanish system");
        check("Hello".equals(UiText.tr("Hola", "Hello")), "tr en after load");

        GameSettings.set(root, UiText.KEY, UiText.ES);
        check(UiText.ES.equals(UiText.saved(root)), "saved es");
        check(UiText.ES.equals(UiText.load(root, Locale.ENGLISH)),
                "saved language wins over English system");
        check("Hola".equals(UiText.tr("Hola", "Hello")), "tr es after load");
        check("60".equals(GameSettings.get(root, "logic_fps")), "logic_fps survives language change");

        GameSettings.set(root, UiText.KEY, "fr");
        check(UiText.saved(root) == null, "invalid ui_language is ignored");
        check(UiText.EN.equals(UiText.load(root, Locale.ENGLISH)),
                "invalid ui_language falls back to the system language");
        System.out.println("PASS UiText: saved, system default, tr, preserves other keys");
    }
}
