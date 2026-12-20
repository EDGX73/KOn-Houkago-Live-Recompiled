package com.edgx73.konrecompiled;

import java.util.ArrayList;
import java.util.List;

/**
 * Parser for the Markdown release notes published in docs/RELEASE_X.Y.Z.md.
 *
 * <p>Pure Java (no Android types) so the host tests can exercise it. Notes use
 * top-level language sections ({@code ## English} / {@code ## Español}) with
 * {@code ###} subsections inside. For the interface language it returns a short
 * summary (paragraphs before the first subsection, or the first points of the
 * first list when there are no paragraphs) and the complete readable text with
 * Markdown marks removed. A missing language falls back to the other language
 * and then to the whole document.
 */
final class ReleaseNotes {
    static final int SUMMARY_LIMIT = 480;

    static final class Notes {
        final String summary;
        final String detail;

        Notes(String summary, String detail) {
            this.summary = summary == null ? "" : summary;
            this.detail = detail == null ? "" : detail;
        }
    }

    private ReleaseNotes() {
    }

    static Notes parse(String markdown, String language) {
        if (markdown == null) {
            return new Notes("", "");
        }
        final String text = normalize(markdown);
        final String requested = "en".equalsIgnoreCase(language) ? "en" : "es";
        final String other = "en".equals(requested) ? "es" : "en";
        final String requestedBody = section(text, requested);
        final String otherBody = section(text, other);
        final String body;
        if (requestedBody != null && hasContent(requestedBody)) {
            body = requestedBody;
        } else if (otherBody != null && hasContent(otherBody)) {
            body = otherBody;
        } else {
            body = text;
        }
        final String detail = render(body);
        String summary = summaryOf(body);
        if (summary.isEmpty() && !detail.isEmpty()) {
            summary = truncate(detail, SUMMARY_LIMIT);
        }
        return new Notes(summary, detail);
    }

    static String summary(String markdown, String language) {
        return parse(markdown, language).summary;
    }

    static String detail(String markdown, String language) {
        return parse(markdown, language).detail;
    }

    private static String normalize(String text) {
        final int n = text.length();
        final StringBuilder out = new StringBuilder(n);
        int start = 0;
        if (n > 0 && text.charAt(0) == '\uFEFF') {
            start = 1;
        }
        for (int i = start; i < n; i++) {
            final char c = text.charAt(i);
            if (c == '\r') {
                out.append('\n');
                if (i + 1 < n && text.charAt(i + 1) == '\n') {
                    i++;
                }
            } else if (c == '\0') {
                // Ignore NUL characters from truncated or binary-like input.
            } else {
                out.append(c);
            }
        }
        return out.toString();
    }

    private static String section(String text, String language) {
        final int n = text.length();
        int start = 0;
        boolean active = false;
        int bodyStart = 0;
        while (start <= n) {
            int end = text.indexOf('\n', start);
            if (end < 0) {
                end = n;
            }
            final String raw = text.substring(start, end);
            final String line = raw.trim();
            if (line.startsWith("## ") && !line.startsWith("### ")) {
                if (active) {
                    return text.substring(bodyStart, start);
                }
                if (language.equals(headingLanguage(line.substring(3)))) {
                    active = true;
                    bodyStart = end < n ? end + 1 : n;
                }
            }
            if (end >= n) {
                break;
            }
            start = end + 1;
        }
        return active ? text.substring(bodyStart) : null;
    }

    private static String headingLanguage(String heading) {
        final String lower = heading.toLowerCase(java.util.Locale.ROOT);
        if (lower.contains("english") || lower.contains("ingl\u00e9s")
                || lower.contains("ingles")) {
            return "en";
        }
        if (lower.contains("espa\u00f1ol") || lower.contains("espanol")
                || lower.contains("spanish") || lower.contains("castellano")) {
            return "es";
        }
        return "";
    }

    private static boolean hasContent(String section) {
        for (final String line : lines(section)) {
            final String trim = line.trim();
            if (!trim.isEmpty() && !trim.startsWith("#")) {
                return true;
            }
        }
        return false;
    }

    private static List<String> lines(String text) {
        final List<String> result = new ArrayList<>();
        int start = 0;
        final int n = text.length();
        while (start <= n) {
            int end = text.indexOf('\n', start);
            if (end < 0) {
                end = n;
            }
            result.add(text.substring(start, end));
            if (end >= n) {
                break;
            }
            start = end + 1;
        }
        return result;
    }

    private static String render(String body) {
        final List<String> lines = lines(body);
        final StringBuilder out = new StringBuilder(body.length());
        boolean paragraphOpen = false;
        boolean bulletOpen = false;
        boolean codeOpen = false;
        for (final String line : lines) {
            final String trimmed = line.trim();
            if (codeOpen) {
                if (trimmed.startsWith("```")) {
                    codeOpen = false;
                } else {
                    if (out.length() > 0 && out.charAt(out.length() - 1) != '\n') {
                        out.append('\n');
                    }
                    out.append(line);
                    out.append('\n');
                }
                continue;
            }
            if (trimmed.startsWith("```")) {
                paragraphOpen = false;
                bulletOpen = false;
                beginBlock(out);
                codeOpen = true;
                continue;
            }
            if (trimmed.isEmpty()) {
                paragraphOpen = false;
                bulletOpen = false;
                continue;
            }
            if (isHeading(trimmed)) {
                paragraphOpen = false;
                bulletOpen = false;
                beginBlock(out);
                out.append(cleanInline(stripHeading(trimmed)));
                continue;
            }
            if (isHorizontalRule(trimmed)) {
                paragraphOpen = false;
                bulletOpen = false;
                continue;
            }
            if (isBullet(trimmed)) {
                paragraphOpen = false;
                if (!bulletOpen) {
                    beginBlock(out);
                } else {
                    out.append('\n');
                }
                out.append("\u2022 ");
                out.append(cleanInline(trimmed.substring(2).trim()));
                bulletOpen = true;
                continue;
            }
            final String numbered = numberedPrefix(trimmed);
            if (numbered != null) {
                paragraphOpen = false;
                if (!bulletOpen) {
                    beginBlock(out);
                } else {
                    out.append('\n');
                }
                out.append(numbered);
                out.append(cleanInline(trimmed.substring(numbered.length()).trim()));
                bulletOpen = true;
                continue;
            }
            if (trimmed.startsWith(">")) {
                final String quote = trimmed.substring(1).trim();
                if (quote.isEmpty()) {
                    paragraphOpen = false;
                    bulletOpen = false;
                } else {
                    appendText(out, cleanInline(quote), paragraphOpen, bulletOpen);
                    paragraphOpen = true;
                    bulletOpen = false;
                }
                continue;
            }
            appendText(out, cleanInline(trimmed), paragraphOpen, bulletOpen);
            paragraphOpen = true;
            if (bulletOpen) {
                // A continuation line belongs to the current bullet.
                paragraphOpen = false;
            }
        }
        return trimBlank(out.toString());
    }

    private static void appendText(StringBuilder out, String text, boolean paragraphOpen,
                                   boolean bulletOpen) {
        if (text.isEmpty()) {
            return;
        }
        if (paragraphOpen) {
            out.append(' ').append(text);
        } else if (bulletOpen) {
            out.append(' ').append(text);
        } else {
            beginBlock(out);
            out.append(text);
        }
    }

    private static void beginBlock(StringBuilder out) {
        final int n = out.length();
        if (n == 0) {
            return;
        }
        if (n >= 2 && out.charAt(n - 1) == '\n' && out.charAt(n - 2) == '\n') {
            return;
        }
        if (out.charAt(n - 1) == '\n') {
            out.append('\n');
        } else {
            out.append("\n\n");
        }
    }

    private static String trimBlank(String text) {
        int start = 0;
        int end = text.length();
        while (start < end && Character.isWhitespace(text.charAt(start))) {
            start++;
        }
        while (end > start && Character.isWhitespace(text.charAt(end - 1))) {
            end--;
        }
        return text.substring(start, end);
    }

    private static boolean isHeading(String trimmed) {
        int hashes = 0;
        while (hashes < trimmed.length() && trimmed.charAt(hashes) == '#') {
            hashes++;
        }
        return hashes >= 1 && hashes <= 6
                && (hashes == trimmed.length() || trimmed.charAt(hashes) == ' ');
    }

    private static String stripHeading(String trimmed) {
        int hashes = 0;
        while (hashes < trimmed.length() && trimmed.charAt(hashes) == '#') {
            hashes++;
        }
        return trimmed.substring(hashes).trim();
    }

    private static boolean isHorizontalRule(String trimmed) {
        if (trimmed.length() < 3) {
            return false;
        }
        final char c = trimmed.charAt(0);
        if (c != '-' && c != '*' && c != '_') {
            return false;
        }
        int count = 0;
        for (int i = 0; i < trimmed.length(); i++) {
            final char ch = trimmed.charAt(i);
            if (ch == c) {
                count++;
            } else if (!Character.isWhitespace(ch)) {
                return false;
            }
        }
        return count >= 3;
    }

    private static boolean isBullet(String trimmed) {
        if (trimmed.length() < 2) {
            return false;
        }
        final char c = trimmed.charAt(0);
        return (c == '-' || c == '*' || c == '+') && Character.isWhitespace(trimmed.charAt(1));
    }

    private static String numberedPrefix(String trimmed) {
        int i = 0;
        while (i < trimmed.length() && trimmed.charAt(i) >= '0' && trimmed.charAt(i) <= '9') {
            i++;
        }
        if (i == 0 || i + 1 >= trimmed.length() || trimmed.charAt(i) != '.'
                || !Character.isWhitespace(trimmed.charAt(i + 1))) {
            return null;
        }
        return trimmed.substring(0, i + 1) + " ";
    }

    private static String summaryOf(String body) {
        final List<String> lines = lines(body);
        final StringBuilder before = new StringBuilder();
        boolean afterFirstSubsection = false;
        for (final String line : lines) {
            final String trimmed = line.trim();
            if (!afterFirstSubsection && trimmed.startsWith("### ")) {
                afterFirstSubsection = true;
            }
            if (!afterFirstSubsection) {
                before.append(line).append('\n');
            }
        }
        final List<String> paragraphs = paragraphs(before.toString());
        if (!paragraphs.isEmpty()) {
            return truncate(join(paragraphs, "\n\n"), SUMMARY_LIMIT);
        }
        final List<String> list = firstListPoints(body);
        if (!list.isEmpty()) {
            return truncate(join(list, "\n"), SUMMARY_LIMIT);
        }
        return "";
    }

    private static List<String> paragraphs(String text) {
        final List<String> result = new ArrayList<>();
        final StringBuilder current = new StringBuilder();
        for (final String line : lines(text)) {
            final String trimmed = line.trim();
            if (trimmed.isEmpty() || isHeading(trimmed) || isHorizontalRule(trimmed)
                    || trimmed.startsWith("```")) {
                flushParagraph(result, current);
                continue;
            }
            if (isBullet(trimmed) || numberedPrefix(trimmed) != null) {
                flushParagraph(result, current);
                continue;
            }
            final String cleaned = cleanInline(trimmed);
            if (cleaned.isEmpty()) {
                continue;
            }
            if (current.length() > 0) {
                current.append(' ');
            }
            current.append(cleaned);
        }
        flushParagraph(result, current);
        return result;
    }

    private static void flushParagraph(List<String> result, StringBuilder current) {
        if (current.length() > 0) {
            result.add(current.toString());
            current.setLength(0);
        }
    }

    private static List<String> firstListPoints(String body) {
        final List<String> points = new ArrayList<>();
        boolean inList = false;
        StringBuilder current = null;
        for (final String line : lines(body)) {
            final String trimmed = line.trim();
            final boolean bullet = isBullet(trimmed);
            final String numbered = numberedPrefix(trimmed);
            if (bullet || numbered != null) {
                if (inList && current != null && points.size() < 3) {
                    points.add(cleanInline(current.toString()));
                }
                if (points.size() >= 3) {
                    break;
                }
                inList = true;
                current = new StringBuilder(bullet ? trimmed.substring(2).trim()
                        : trimmed.substring(numbered.length()).trim());
                continue;
            }
            if (!inList) {
                continue;
            }
            if (trimmed.isEmpty()) {
                if (current != null && current.length() > 0) {
                    points.add(cleanInline(current.toString()));
                    current = null;
                }
                // A blank line ends the list; do not look for bullets further down.
                break;
            }
            if (isHeading(trimmed) || isHorizontalRule(trimmed) || trimmed.startsWith("```")) {
                if (current != null && current.length() > 0) {
                    points.add(cleanInline(current.toString()));
                    current = null;
                }
                break;
            }
            if (current != null) {
                if (current.length() > 0) {
                    current.append(' ');
                }
                current.append(trimmed);
            }
        }
        if (inList && current != null && current.length() > 0 && points.size() < 3) {
            points.add(cleanInline(current.toString()));
        }
        return points;
    }

    static String cleanInline(String text) {
        if (text == null || text.isEmpty()) {
            return "";
        }
        final StringBuilder out = new StringBuilder(text.length());
        final int n = text.length();
        for (int i = 0; i < n;) {
            final char c = text.charAt(i);
            if (c == '\\' && i + 1 < n && isMarkdownPunctuation(text.charAt(i + 1))) {
                out.append(text.charAt(i + 1));
                i += 2;
                continue;
            }
            if (c == '`') {
                while (i < n && text.charAt(i) == '`') {
                    i++;
                }
                continue;
            }
            if (c == '*' || c == '~') {
                if (i + 1 < n && text.charAt(i + 1) == c) {
                    while (i < n && text.charAt(i) == c) {
                        i++;
                    }
                } else {
                    i++;
                }
                continue;
            }
            if (c == '_') {
                final boolean beforeWord = i > 0 && Character.isLetterOrDigit(text.charAt(i - 1));
                final boolean afterWord = i + 1 < n && Character.isLetterOrDigit(text.charAt(i + 1));
                if (!beforeWord && !afterWord) {
                    i++;
                    continue;
                }
            }
            if (c == '!' && i + 1 < n && text.charAt(i + 1) == '[') {
                i++;
                continue;
            }
            if (c == '[') {
                final int close = text.indexOf(']', i + 1);
                if (close > i + 1 && close + 1 < n && text.charAt(close + 1) == '(') {
                    final int paren = text.indexOf(')', close + 2);
                    if (paren > close + 1) {
                        final String label = cleanInline(text.substring(i + 1, close));
                        final String url = text.substring(close + 2, paren).trim();
                        if (!label.isEmpty()) {
                            out.append(label);
                        }
                        if (!url.isEmpty()) {
                            if (out.length() > 0 && !Character.isWhitespace(out.charAt(out.length() - 1))) {
                                out.append(' ');
                            }
                            out.append('(').append(url).append(')');
                        }
                        i = paren + 1;
                        continue;
                    }
                }
            }
            out.append(c);
            i++;
        }
        return out.toString().trim();
    }

    private static boolean isMarkdownPunctuation(char c) {
        return c == '\\' || c == '`' || c == '*' || c == '_' || c == '{' || c == '}'
                || c == '[' || c == ']' || c == '(' || c == ')' || c == '#'
                || c == '+' || c == '-' || c == '.' || c == '!' || c == '|'
                || c == '>' || c == '~';
    }

    static String truncate(String text, int limit) {
        if (text == null || text.length() <= limit) {
            return text == null ? "" : text;
        }
        int cut = Math.max(1, limit);
        if (Character.isHighSurrogate(text.charAt(cut - 1))) {
            cut--;
        }
        int space = cut;
        while (space > limit * 3 / 5 && !Character.isWhitespace(text.charAt(space - 1))) {
            space--;
        }
        if (space > limit * 3 / 5) {
            cut = space;
        }
        final String head = text.substring(0, cut).trim();
        return head + "\u2026";
    }

    private static String join(List<String> items, String separator) {
        final StringBuilder out = new StringBuilder();
        for (final String item : items) {
            if (out.length() > 0) {
                out.append(separator);
            }
            out.append(item);
        }
        return out.toString();
    }
}
