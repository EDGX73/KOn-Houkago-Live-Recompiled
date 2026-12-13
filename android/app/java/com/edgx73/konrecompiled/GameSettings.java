package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Reader/writer for the port's config/settings.ini.
 *
 * <p>The native runtime reads one {@code key=value} per line. This class keeps
 * every unknown line and replaces only the requested key, so the app can edit
 * one setting without losing values written by another screen or by the game.
 *
 * <p>The runtime's language value is {@code ja}, {@code en}, or a language-pack
 * id. The Japanese disc lives in {@code analysis/extracted/jp} (the installer
 * and ContentMount both use that folder); English uses {@code en}; additional
 * packs live in {@code assets/locales/<id>}.
 */
final class GameSettings {
    static final String FILE = "config/settings.ini";
    static final String LANGUAGE = "language";
    static final String JA = "ja";
    static final String EN = "en";

    private GameSettings() {
    }

    static File file(File root) {
        return new File(root, FILE);
    }

    /** Japanese disc folder is jp; English and locale ids use their own name. */
    static String discFolder(String language) {
        return JA.equals(language) ? "jp" : language;
    }

    static boolean validLanguageId(String language) {
        if (language == null || language.isEmpty() || language.length() > 63
                || language.charAt(0) == '-' || language.charAt(language.length() - 1) == '-') {
            return false;
        }
        for (int i = 0; i < language.length(); i++) {
            final char c = language.charAt(i);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
                return false;
            }
        }
        return true;
    }

    static List<String> installedLanguages(File root) {
        final List<String> result = new ArrayList<>();
        if (hasDisc(root, JA)) {
            result.add(JA);
        }
        if (hasDisc(root, EN)) {
            result.add(EN);
        }
        final List<String> locales = new ArrayList<>();
        final File directory = new File(root, "assets/locales");
        final File[] entries = directory.listFiles();
        if (entries != null) {
            for (File entry : entries) {
                final String id = entry.getName();
                if (!entry.isDirectory() || JA.equals(id) || EN.equals(id)
                        || !validLanguageId(id)) {
                    continue;
                }
                if (hasDisc(root, id)) {
                    locales.add(id);
                }
            }
        }
        Collections.sort(locales);
        result.addAll(locales);
        return result;
    }

    static boolean hasDisc(File root, String language) {
        if (!validLanguageId(language)) {
            return false;
        }
        if (JA.equals(language) || EN.equals(language)) {
            final File disc = new File(root, "analysis/extracted/" + discFolder(language));
            return nonEmpty(new File(disc, "PSP_GAME/USRDIR/std.cpk"))
                    && nonEmpty(new File(disc, "PSP_GAME/SYSDIR/EBOOT.BIN"))
                    && nonEmpty(new File(root, "analysis/extracted/jp/PSP_GAME/USRDIR/snd.cpk"));
        }
        return (hasDisc(root, JA) || hasDisc(root, EN))
                && nonEmpty(new File(root, "assets/locales/" + language + "/PSP_GAME/USRDIR/std.cpk"));
    }

    private static boolean nonEmpty(File file) { return file.isFile() && file.length() > 0; }

    /** The saved language when valid and installed; null otherwise. */
    static String language(File root) {
        final String value = get(root, LANGUAGE);
        if (validLanguageId(value) && hasDisc(root, value)) {
            return value;
        }
        return null;
    }

    /** Saved language if still valid, else the fallback when that disc exists. */
    static String ensureLanguage(File root, String fallback) {
        final String current = language(root);
        if (current != null) {
            return current;
        }
        if (validLanguageId(fallback) && hasDisc(root, fallback)) {
            setLanguage(root, fallback);
            return fallback;
        }
        return current;
    }

    static boolean setLanguage(File root, String language) {
        if (!validLanguageId(language) || !hasDisc(root, language)) {
            return false;
        }
        try {
            set(root, LANGUAGE, language);
            return true;
        } catch (IOException error) {
            return false;
        }
    }

    static String get(File root, String key) {
        final File file = file(root);
        if (!file.isFile()) {
            return null;
        }
        try {
            for (String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                if (line.startsWith(key + "=")) {
                    return line.substring(key.length() + 1).trim();
                }
            }
        } catch (IOException ignored) {
        }
        return null;
    }

    /**
     * Replace every line for this key (the runtime uses the first match) and
     * append it when absent. The write is atomic through a sibling temp file.
     */
    static void set(File root, String key, String value) throws IOException {
        if (key == null || key.isEmpty() || key.indexOf('=') >= 0
                || key.indexOf('\n') >= 0 || key.indexOf('\r') >= 0) {
            throw new IOException("clave de ajuste no válida");
        }
        if (value == null || value.indexOf('\n') >= 0 || value.indexOf('\r') >= 0) {
            throw new IOException("valor de ajuste no válido");
        }
        final File target = file(root);
        final File parent = target.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException("no se pudo crear config/");
        }
        final List<String> lines = new ArrayList<>();
        boolean replaced = false;
        if (target.isFile()) {
            for (String line : Files.readAllLines(target.toPath(), StandardCharsets.UTF_8)) {
                if (line.startsWith(key + "=")) {
                    if (!replaced) {
                        lines.add(key + "=" + value);
                        replaced = true;
                    }
                } else {
                    lines.add(line);
                }
            }
        }
        if (!replaced) {
            lines.add(key + "=" + value);
        }
        final Path temporary = target.toPath().resolveSibling(target.getName() + ".tmp");
        Files.write(temporary, lines, StandardCharsets.UTF_8);
        try {
            Files.move(temporary, target.toPath(),
                    StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
        } catch (java.nio.file.AtomicMoveNotSupportedException error) {
            Files.move(temporary, target.toPath(), StandardCopyOption.REPLACE_EXISTING);
        }
    }
}
