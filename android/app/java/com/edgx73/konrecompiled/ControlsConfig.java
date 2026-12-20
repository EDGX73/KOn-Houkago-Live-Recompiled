package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Reader/writer for config/controls.ini, the exact file the native ButtonMap
 * reads at startup. Only the [xbox] section is edited by the Android UI; other
 * sections/comments are preserved. Values are physical Xbox-style names
 * (A/B/X/Y/LB/RB/MENU/VIEW), as in src/native_button_map.hpp.
 */
final class ControlsConfig {
    static final String FILE = "config/controls.ini";
    static final String SECTION = "xbox";
    static final String[] ACTIONS = {
            "cross", "circle", "square", "triangle", "l", "r", "start", "select"
    };
    static final String[] VALUES = {
            "A", "B", "X", "Y", "LB", "RB", "MENU", "VIEW"
    };

    private ControlsConfig() {
    }

    static File file(File root) {
        return new File(root, FILE);
    }

    static Map<String, String> defaults() {
        final Map<String, String> values = new LinkedHashMap<>();
        values.put("cross", "B");
        values.put("circle", "A");
        values.put("square", "X");
        values.put("triangle", "Y");
        values.put("l", "LB");
        values.put("r", "RB");
        values.put("start", "MENU");
        values.put("select", "VIEW");
        return values;
    }

    static Map<String, String> readXbox(File root) {
        final Map<String, String> values = defaults();
        final File file = file(root);
        if (!file.isFile()) {
            return values;
        }
        try {
            boolean inXbox = false;
            for (String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                final int comment = firstComment(line);
                if (comment >= 0) {
                    line = line.substring(0, comment);
                }
                line = line.trim();
                if (line.isEmpty()) {
                    continue;
                }
                if (line.startsWith("[") && line.endsWith("]")) {
                    inXbox = SECTION.equals(line.substring(1, line.length() - 1)
                            .trim().toLowerCase(Locale.ROOT));
                    continue;
                }
                if (!inXbox) {
                    continue;
                }
                final int equals = line.indexOf('=');
                if (equals <= 0) {
                    continue;
                }
                final String action = line.substring(0, equals).trim().toLowerCase(Locale.ROOT);
                final String value = normalize(line.substring(equals + 1).trim());
                if (Arrays.asList(ACTIONS).contains(action) && validValue(value)) {
                    values.put(action, value);
                }
            }
        } catch (IOException ignored) {
        }
        return values;
    }

    static boolean writeXbox(File root, Map<String, String> values) throws IOException {
        final File file = file(root);
        final File parent = file.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException(UiText.tr("no se pudo crear config/", "could not create config/"));
        }
        final List<String> lines = new ArrayList<>();
        boolean inXbox = false;
        boolean hasSection = false;
        int insertion = -1;
        final Map<String, Boolean> written = new LinkedHashMap<>();
        for (String action : ACTIONS) {
            written.put(action, false);
        }
        if (file.isFile()) {
            for (String original : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                final String trimmed = original.trim();
                if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                    inXbox = SECTION.equals(trimmed.substring(1, trimmed.length() - 1)
                            .trim().toLowerCase(Locale.ROOT));
                    if (inXbox) {
                        hasSection = true;
                    }
                    lines.add(original);
                    if (inXbox) {
                        insertion = lines.size();
                    }
                    continue;
                }
                if (inXbox) {
                    final String active = stripComment(original).trim();
                    final int equals = active.indexOf('=');
                    if (equals > 0) {
                        final String action = active.substring(0, equals).trim()
                                .toLowerCase(Locale.ROOT);
                        if (written.containsKey(action)) {
                            if (!written.get(action)) {
                                lines.add(action + "=" + value(values, action));
                                written.put(action, true);
                            }
                            continue;
                        }
                    }
                }
                lines.add(original);
            }
        }
        if (!hasSection) {
            if (!lines.isEmpty() && !lines.get(lines.size() - 1).trim().isEmpty()) {
                lines.add("");
            }
            lines.add("[xbox]");
            insertion = lines.size();
        }
        if (insertion < 0) {
            insertion = lines.size();
        }
        for (String action : ACTIONS) {
            if (!written.get(action)) {
                lines.add(insertion++, action + "=" + value(values, action));
            }
        }
        Files.write(file.toPath(), lines, StandardCharsets.UTF_8);
        return true;
    }

    /** Remove active [xbox] assignments; the native defaults then apply. */
    static boolean resetXbox(File root) throws IOException {
        final File file = file(root);
        if (!file.isFile()) {
            return true;
        }
        final List<String> lines = new ArrayList<>();
        boolean inXbox = false;
        for (String original : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
            final String trimmed = original.trim();
            if (trimmed.startsWith("[") && trimmed.endsWith("]")) {
                inXbox = SECTION.equals(trimmed.substring(1, trimmed.length() - 1)
                        .trim().toLowerCase(Locale.ROOT));
                lines.add(original);
                continue;
            }
            if (inXbox) {
                final String active = stripComment(original).trim();
                final int equals = active.indexOf('=');
                if (equals > 0 && Arrays.asList(ACTIONS).contains(active.substring(0, equals)
                        .trim().toLowerCase(Locale.ROOT))) {
                    continue;
                }
            }
            lines.add(original);
        }
        Files.write(file.toPath(), lines, StandardCharsets.UTF_8);
        return true;
    }

    private static String value(Map<String, String> values, String action) {
        final String value = normalize(values.get(action));
        return validValue(value) ? value : defaults().get(action);
    }

    private static boolean validValue(String value) {
        return Arrays.asList(VALUES).contains(value);
    }

    private static String normalize(String value) {
        if (value == null) {
            return "";
        }
        final String upper = value.trim().toUpperCase(Locale.ROOT);
        if ("START".equals(upper)) {
            return "MENU";
        }
        if ("BACK".equals(upper)) {
            return "VIEW";
        }
        return upper;
    }

    private static int firstComment(String line) {
        final int hash = line.indexOf('#');
        final int semicolon = line.indexOf(';');
        if (hash < 0) {
            return semicolon;
        }
        return semicolon < 0 ? hash : Math.min(hash, semicolon);
    }

    private static String stripComment(String line) {
        final int comment = firstComment(line);
        return comment < 0 ? line : line.substring(0, comment);
    }
}
