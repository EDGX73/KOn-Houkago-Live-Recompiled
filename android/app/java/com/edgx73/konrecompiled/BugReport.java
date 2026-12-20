package com.edgx73.konrecompiled;

import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.OutputStreamWriter;
import java.io.RandomAccessFile;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * A GitHub issue that the player sends from their own account: the app only
 * opens the browser with the form filled in. No token and no server. Issues are
 * public, so the text comes from an allow-list of settings, loses its folders,
 * and is shown in full before it leaves the app. No Android imports.
 */
final class BugReport {
    /** GitHub refuses links that are much longer than this. */
    static final int URL_LIMIT = 6000;
    private static final String NEW_ISSUE =
            "https://github.com/EDGX73/KOn-Houkago-Live-Recompiled/issues/new?title=";
    private static final String[] SETTINGS = {"language", "ui_language", "logic_fps", "internal_scale",
            "renderer", "audio_block_ms", "adaptive_scale"};
    // Whole URI or encoded path: the complete token is removed.
    private static final Pattern URIS = Pattern.compile(
            "(?i)\\b(?:content|file)://[^\\r\\n\"'<>|]*");
    private static final Pattern ENCODED_PATHS = Pattern.compile(
            "(?i)(?:%2f|%5c)(?:storage|data|sdcard|mnt|home|users)(?:%2f|%5c)[^\\r\\n\"'<>|]*"
                    + "|\\bprimary%3a[^\\r\\n\"'<>|]*");
    // //server/share, but never the // of a URL scheme such as https://.
    private static final Pattern UNC_PATHS = Pattern.compile(
            "(?<![A-Za-z0-9:/])//[^\\r\\n\"'<>|]*");
    // Runs to the last separator of the line: folder names may contain spaces.
    private static final Pattern PATHS = Pattern.compile(
            "(?<![A-Za-z0-9])(?:/data/|/storage/|/sdcard/|/mnt/|/home/|/Users/|[A-Za-z]:[\\\\/]|\\\\\\\\)"
                    + "(?:[^\\r\\n\"'<>|]*[\\\\/])?");
    // Network identifiers that HLE calls can leave in ultimo_fallo.txt.
    private static final Pattern NETWORK_VALUES = Pattern.compile(
            "(?i)(?<![A-Za-z0-9_])(external|host)=(?:\"[^\"]*\"|'[^']*'|[^\\s,;)\"']+)");
    private static final Pattern DATA_HEX = Pattern.compile(
            "(?i)(?<![A-Za-z0-9_])(data)=(?:0x)?[0-9a-f]+");
    // Android reads "[:" as the start of a POSIX class: the colon never goes first.
    private static final Pattern MAC_ADDRESS = Pattern.compile(
            "(?i)(?<![0-9a-f:])(?:[0-9a-f]{2}[-:]){5}[0-9a-f]{2}(?![0-9a-f:])"
                    + "|(?<![0-9a-f.])(?:[0-9a-f]{4}\\.){2}[0-9a-f]{4}(?![0-9a-f.])");
    // Not inside a word: "android::Looper" in a crash report is not an address.
    private static final Pattern IPV6 = Pattern.compile(
            "(?i)(?<![0-9a-z_:])(?:"
                    + "(?:[0-9a-f]{1,4}:){7}[0-9a-f]{1,4}"
                    + "|(?:[0-9a-f]{1,4}:){1,7}:"
                    + "|(?:[0-9a-f]{1,4}:){1,6}:[0-9a-f]{1,4}"
                    + "|(?:[0-9a-f]{1,4}:){1,5}(?::[0-9a-f]{1,4}){1,2}"
                    + "|(?:[0-9a-f]{1,4}:){1,4}(?::[0-9a-f]{1,4}){1,3}"
                    + "|(?:[0-9a-f]{1,4}:){1,3}(?::[0-9a-f]{1,4}){1,4}"
                    + "|(?:[0-9a-f]{1,4}:){1,2}(?::[0-9a-f]{1,4}){1,5}"
                    + "|[0-9a-f]{1,4}:(?:(?::[0-9a-f]{1,4}){1,6})"
                    + "|:(?:(?::[0-9a-f]{1,4}){1,7}|:)"
                    + ")(?:%[0-9a-z_.-]+)?(?![0-9a-z_:])");
    private static final Pattern IPV4 = Pattern.compile(
            "(?<![0-9A-Za-z.])(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)"
                    + "(?:\\.(?:25[0-5]|2[0-4]\\d|1\\d\\d|[1-9]?\\d)){3}(?![0-9A-Za-z.])");
    private static final Pattern VERSION_CONTEXT = Pattern.compile(
            "(?i)(?:^|[^a-z0-9])(?:vulkan|version|versi[oó]n|release|runtime|driver|android|api|kon|app|build|v)"
                    + "[\\s:=_-]*$");

    /** Current game log size limit from the engine contract. */
    static final int LOG_CURRENT_LIMIT = 1024 * 1024;
    /** Only the newest part of the previous game log is attached. */
    static final int LOG_PREVIOUS_TAIL = 300 * 1024;
    /** Number of clean lines shown in the issue body when they fit in the URL. */
    static final int LOG_SNIPPET_LINES = 15;
    private static final int LOG_SNIPPET_READ = 128 * 1024;
    private static final int LOG_SNIPPET_LINE = 240;

    String title = "";
    String happened = "";
    String system = "";
    String settings = "";
    String failure = "";
    /** Full failure detail for the attached file (tombstone/ANR trace); issue uses failure. */
    String logFailure = "";
    /** File name in Downloads referenced by the issue, or empty when no log is attached. */
    String logName = "";
    /** Cleaned last lines of the game log for the issue body. */
    String gameLog = "";

    static final class Link {
        final String url;
        /** The complete report does not fit in the link and must be pasted. */
        final boolean clipboard;
        /** Exact text published: the URL body, or the clipboard body when clipboard is true. */
        final String body;

        Link(String url, boolean clipboard) {
            this(url, clipboard, "");
        }

        Link(String url, boolean clipboard, String body) {
            this.url = url;
            this.clipboard = clipboard;
            this.body = body;
        }
    }

    static String hidePaths(String text) {
        String out = URIS.matcher(text).replaceAll("[...]/");
        out = ENCODED_PATHS.matcher(out).replaceAll("[...]/");
        out = UNC_PATHS.matcher(out).replaceAll("[...]/");
        out = PATHS.matcher(out).replaceAll("[...]/");
        return redactNetwork(out);
    }

    private static String redactNetwork(String text) {
        String out = NETWORK_VALUES.matcher(text).replaceAll("$1=[...]");
        out = DATA_HEX.matcher(out).replaceAll("$1=[...]");
        out = MAC_ADDRESS.matcher(out).replaceAll("[...]");
        out = IPV6.matcher(out).replaceAll("[...]");
        return redactIpv4(out);
    }

    private static String redactIpv4(String text) {
        final Matcher matcher = IPV4.matcher(text);
        final StringBuilder out = new StringBuilder();
        int last = 0;
        while (matcher.find()) {
            if (looksLikeVersion(text, matcher.start())) {
                continue;
            }
            out.append(text, last, matcher.start()).append("[...]");
            last = matcher.end();
        }
        if (last == 0) {
            return text;
        }
        return out.append(text, last, text.length()).toString();
    }

    private static boolean looksLikeVersion(String text, int start) {
        int from = Math.max(0, start - 32);
        int line = start;
        while (line > from && text.charAt(line - 1) != '\n' && text.charAt(line - 1) != '\r') {
            line--;
        }
        from = Math.max(from, line);
        return VERSION_CONTEXT.matcher(text.substring(from, start)
                .toLowerCase(Locale.ROOT)).find();
    }

    BugReport cleaned() {
        final BugReport out = new BugReport();
        out.title = hidePaths(title);
        out.happened = hidePaths(happened);
        out.system = hidePaths(system);
        out.settings = hidePaths(settings);
        out.failure = hidePaths(failure);
        out.logFailure = hidePaths(logFailure);
        out.logName = logName == null ? "" : logName;
        out.gameLog = hidePaths(gameLog == null ? "" : gameLog);
        return out;
    }

    private static String pasteNotice() {
        return UiText.tr("El informe completo está copiado. Pégalo aquí.",
                "The full report has been copied. Paste it here.");
    }

    String body(boolean withFailure) {
        return body(withFailure, true);
    }

    String body(boolean withFailure, boolean withLogSnippet) {
        final StringBuilder out = new StringBuilder();
        out.append(UiText.tr("### Qué ha pasado\n", "### What happened\n"));
        out.append(happened.isEmpty() ? UiText.tr("(descríbelo aquí)", "(describe it here)") : happened);
        out.append(UiText.tr("\n\n### Equipo\n", "\n\n### System\n")).append(system);
        out.append(UiText.tr("\n\n### Ajustes\n", "\n\n### Settings\n")).append(settings);
        if (!failure.isEmpty()) {
            out.append(UiText.tr("\n\n### Último fallo\n", "\n\n### Last failure\n"));
            if (withFailure) out.append("```\n").append(failure).append("\n```");
            else out.append(pasteNotice());
        } else if (!withFailure) {
            // The link is cut: the complete report is what send() copies.
            out.append("\n\n").append(pasteNotice());
        }
        if (!logName.isEmpty()) {
            out.append(UiText.tr("\n\n### Registro de la partida\n", "\n\n### Game log\n"));
            out.append(UiText.tr("Adjunta aquí el archivo ", "Attach the file "))
                    .append(logName)
                    .append(UiText.tr(" (está en Descargas)", " here (it is in Downloads)"));
            if (withLogSnippet && !gameLog.isEmpty()) {
                out.append("\n\n```\n").append(gameLog).append("\n```");
            }
        }
        return out.toString();
    }

    Link link(int limit) {
        final String heading = prefix(title, 120);
        final boolean hasLog = !logName.isEmpty();
        final String full = body(true, true);
        String url = url(heading, full);
        if (url.length() <= limit) return new Link(url, false, full);
        // The log snippet is optional (the complete log goes in the attached file)
        // and is the first thing trimmed from the issue text.
        final String complete = hasLog ? body(true, false) : full;
        if (hasLog) {
            url = url(heading, complete);
            if (url.length() <= limit) return new Link(url, false, complete);
        }
        if (!failure.isEmpty()) {
            url = url(heading, body(false, false));
            if (url.length() <= limit) return new Link(url, true, complete);
        }
        final BugReport small = new BugReport();
        small.system = system;
        small.failure = failure;
        small.logName = logName;
        for (int size = Math.min(happened.length(), 1500); ; size = size * 3 / 4) {
            small.happened = prefix(happened, size) + (size < happened.length() ? "..." : "");
            url = url(heading, small.body(false, false));
            if (url.length() <= limit || size == 0) return new Link(url, true, complete);
        }
    }

    private static String url(String title, String body) {
        return NEW_ISSUE + encode(title) + "&body=" + encode(body);
    }

    static String encode(String text) {
        final StringBuilder out = new StringBuilder();
        for (byte value : text.getBytes(StandardCharsets.UTF_8)) {
            final int c = value & 0xFF;
            if (c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9'
                    || c == '-' || c == '_' || c == '.' || c == '~') {
                out.append((char) c);
            } else {
                out.append('%').append("0123456789ABCDEF".charAt(c >> 4))
                        .append("0123456789ABCDEF".charAt(c & 15));
            }
        }
        return out.toString();
    }

    /** Never splits a character made of two Java chars. */
    static String prefix(String text, int length) {
        if (text.length() <= length) return text;
        if (length > 0 && Character.isHighSurrogate(text.charAt(length - 1))) length--;
        return text.substring(0, length);
    }

    static String settings(File root) {
        final StringBuilder out = new StringBuilder();
        for (String key : SETTINGS) {
            final String value = GameSettings.get(root, key);
            if (value == null || value.isEmpty()) continue;
            if (out.length() > 0) out.append('\n');
            out.append(key).append('=').append(prefix(value, 60));
        }
        return out.toString();
    }

    /** The start of the engine's report (reason, address, thread) and its last calls. */
    static String failure(File file) {
        final List<String> head = new ArrayList<>();
        final ArrayDeque<String> calls = new ArrayDeque<>();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                new FileInputStream(file), StandardCharsets.UTF_8))) {
            int read = 0;
            for (String line; read < 4000 && (line = reader.readLine()) != null; read++) {
                if (line.startsWith("HLE:")) {
                    calls.addLast(prefix(line, 240));
                    if (calls.size() > 40) calls.removeFirst();
                } else if (head.size() < 40) {
                    head.add(prefix(line, 240));
                }
            }
        } catch (IOException ignored) {
            return "";
        }
        head.addAll(calls);
        return hidePaths(String.join("\n", head).trim());
    }

    static File currentLog(File gameRoot) {
        return new File(new File(gameRoot, "analysis"), "partida.log");
    }

    static File previousLog(File gameRoot) {
        return new File(new File(gameRoot, "analysis"), "partida_anterior.log");
    }

    static boolean hasGameLog(File gameRoot) {
        if (gameRoot == null) return false;
        final File current = currentLog(gameRoot);
        final File previous = previousLog(gameRoot);
        return (current.isFile() && current.length() > 0L)
                || (previous.isFile() && previous.length() > 0L);
    }

    /** Name of the file left in Downloads, e.g. kon-registro-20261219-1530.txt. */
    static String logFileName(long timeMillis) {
        return "kon-registro-" + new SimpleDateFormat("yyyyMMdd-HHmm", Locale.US)
                .format(new Date(timeMillis)) + ".txt";
    }

    /** Last clean lines of the current game log (or the previous one if absent). */
    static String gameLogSnippet(File gameRoot) {
        if (gameRoot == null) return "";
        File source = currentLog(gameRoot);
        if (!source.isFile() || source.length() == 0L) {
            source = previousLog(gameRoot);
        }
        if (!source.isFile() || source.length() == 0L) return "";
        final List<String> lines = new ArrayList<>();
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                new ByteArrayInputStream(readTail(source, LOG_SNIPPET_READ)),
                StandardCharsets.UTF_8))) {
            for (String line; (line = reader.readLine()) != null; ) {
                final String clean = cleanLine(line).trim();
                if (clean.isEmpty()) continue;
                lines.add(prefix(clean, LOG_SNIPPET_LINE));
                if (lines.size() > LOG_SNIPPET_LINES) lines.remove(0);
            }
        } catch (IOException ignored) {
            return "";
        }
        return String.join("\n", lines);
    }

    /**
     * Writes the attachment text to Downloads: cleaned header (system, allowed
     * settings, last failure), the complete current log and the last 300 KB of
     * the previous one. Every line goes through hidePaths and memory is bounded
     * by the file/tail limits, so this is safe off the UI thread.
     */
    static void writeLogAttachment(File gameRoot, String system, String settings,
                                   String failure, OutputStream output) throws IOException {
        final Writer out = new BufferedWriter(new OutputStreamWriter(output, StandardCharsets.UTF_8));
        out.write("K-On! Houkago Live!! Recompiled\n");
        writeHeaderSection(out, UiText.tr("== Equipo ==", "== System =="), system);
        writeHeaderSection(out, UiText.tr("== Ajustes ==", "== Settings =="), settings);
        writeHeaderSection(out, UiText.tr("== Último fallo ==", "== Last failure =="), failure);

        final File current = currentLog(gameRoot);
        if (current.isFile() && current.length() > 0L) {
            out.write(UiText.tr("== Registro actual ==\n", "== Current log ==\n"));
            writeCleanedLog(out, current, LOG_CURRENT_LIMIT);
        }
        final File previous = previousLog(gameRoot);
        if (previous.isFile() && previous.length() > 0L) {
            out.write(UiText.tr("== Registro anterior (últimos 300 KB) ==\n",
                    "== Previous log (last 300 KB) ==\n"));
            writeCleanedLog(out, previous, LOG_PREVIOUS_TAIL);
        }
        out.flush();
    }

    private static void writeHeaderSection(Writer out, String heading, String text) throws IOException {
        out.write(heading);
        out.write('\n');
        if (text != null && !text.isEmpty()) {
            for (String line : text.split("\\r?\\n", -1)) {
                out.write(cleanLine(line));
                out.write('\n');
            }
        }
        out.write('\n');
    }

    private static void writeCleanedLog(Writer out, File file, int maxBytes) throws IOException {
        final byte[] data = readTail(file, maxBytes);
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                new ByteArrayInputStream(data), StandardCharsets.UTF_8))) {
            for (String line; (line = reader.readLine()) != null; ) {
                out.write(cleanLine(line));
                out.write('\n');
            }
        }
    }

    private static String cleanLine(String line) {
        if (line == null) return "";
        return hidePaths(line.indexOf('\u0000') >= 0 ? line.replace("\u0000", "") : line);
    }

    /** Reads at most maxBytes from the end of the file, starting at a line boundary. */
    private static byte[] readTail(File file, int maxBytes) throws IOException {
        if (maxBytes <= 0) return new byte[0];
        final long length = file.length();
        if (length <= 0L) return new byte[0];
        final long start = Math.max(0L, length - maxBytes);
        final int size = (int) Math.min(length - start, Integer.MAX_VALUE);
        byte[] data = new byte[size];
        int read = 0;
        boolean partial = false;
        try (RandomAccessFile input = new RandomAccessFile(file, "r")) {
            if (start > 0L) {
                input.seek(start - 1L);
                partial = input.read() != '\n';
            }
            input.seek(start);
            while (read < size) {
                final int count = input.read(data, read, size - read);
                if (count < 0) break;
                read += count;
            }
        }
        if (read < data.length) data = Arrays.copyOf(data, read);
        if (!partial) return data;
        int first = 0;
        while (first < data.length && data[first] != '\n') first++;
        if (first >= data.length) return new byte[0];
        return Arrays.copyOfRange(data, first + 1, data.length);
    }
}
