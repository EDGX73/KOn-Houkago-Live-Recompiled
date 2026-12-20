package com.edgx73.konrecompiled;

import java.io.File;
import java.util.Locale;

/**
 * Interface language of the app (es/en), independent from the disc language.
 *
 * <p>No Android imports: the host tests use it. {@code ui_language} is absent in
 * config/settings.ini until the player answers the first-run question; the
 * system language is used meanwhile.
 */
final class UiText {
    static final String KEY = "ui_language";
    static final String ES = "es";
    static final String EN = "en";
    private static volatile String language = ES;

    private UiText() {
    }

    /** The player's saved choice, or null when they have not been asked. */
    static String saved(File root) {
        final String value = GameSettings.get(root, KEY);
        return ES.equals(value) || EN.equals(value) ? value : null;
    }

    static String systemDefault(Locale locale) {
        return "es".equals(locale.getLanguage()) ? ES : EN;
    }

    static String load(File root, Locale system) {
        final String value = saved(root);
        language = value != null ? value : systemDefault(system);
        return language;
    }

    static String language() {
        return language;
    }

    static void use(String value) {
        language = EN.equals(value) ? EN : ES;
    }

    /** Pick a text when it is shown; never keep the result in a static field. */
    static String tr(String es, String en) {
        return EN.equals(language) ? en : es;
    }
}
