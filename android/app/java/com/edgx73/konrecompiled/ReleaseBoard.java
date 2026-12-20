package com.edgx73.konrecompiled;

import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.LocalDate;
import java.time.OffsetDateTime;
import java.time.format.DateTimeFormatter;
import java.time.format.DateTimeParseException;
import java.util.ArrayList;
import java.util.Base64;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;

/**
 * Pure model and local cache for the release history screen.
 *
 * <p>GitHub responses are untrusted text: every field is bounded, control
 * characters are removed and only https links on github.com are accepted for
 * opening. No Android imports, so the host tests can exercise it.
 */
final class ReleaseBoard {
    static final int MAX_RELEASES = 60;
    static final int MAX_BODY_CHARS = 60_000;
    static final int MAX_FIELD_CHARS = 512;
    static final int MAX_CACHE_CHARS = 8 * 1024 * 1024;
    static final String CACHE_HEADER = "KONRELEASES1";

    static final class Entry {
        final String tag;
        final String name;
        final String publishedAt;
        final String url;
        final String body;
        final boolean prerelease;
        final boolean draft;

        Entry(String tag, String name, String publishedAt, String url, String body,
              boolean prerelease, boolean draft) {
            this.tag = cleanField(tag, 120).trim();
            this.name = cleanField(name, 200).trim();
            this.publishedAt = cleanField(publishedAt, 64).trim();
            this.url = cleanField(url, MAX_FIELD_CHARS).trim();
            this.body = cleanField(body, MAX_BODY_CHARS);
            this.prerelease = prerelease;
            this.draft = draft;
        }
    }

    private ReleaseBoard() {
    }

    /** Removes control characters, bounds the length and keeps plain text. */
    static String cleanField(String value, int max) {
        if (value == null || value.isEmpty() || max <= 0) {
            return "";
        }
        final StringBuilder out = new StringBuilder(Math.min(value.length(), max));
        for (int i = 0; i < value.length() && out.length() < max; i++) {
            final char c = value.charAt(i);
            if (c == '\r') {
                if (i + 1 < value.length() && value.charAt(i + 1) == '\n') {
                    i++;
                }
                out.append('\n');
            } else if (c == '\n' || c == '\t') {
                out.append(c == '\t' ? ' ' : c);
            } else if (c == '\uFEFF' || Character.isISOControl(c)) {
                // Drop NUL and other non-printing controls; keep the text readable.
            } else {
                out.append(c);
            }
        }
        return out.toString();
    }

    static List<Entry> selectPublished(List<Entry> entries) {
        final List<Entry> result = new ArrayList<>();
        if (entries == null) {
            return result;
        }
        for (final Entry entry : entries) {
            if (entry != null && !entry.draft && !entry.tag.isEmpty()) {
                result.add(entry);
            }
        }
        Collections.sort(result, new Comparator<Entry>() {
            @Override
            public int compare(Entry left, Entry right) {
                final long a = timestamp(left.publishedAt);
                final long b = timestamp(right.publishedAt);
                if (a != b) {
                    return Long.compare(b, a);
                }
                return 0;
            }
        });
        if (result.size() > MAX_RELEASES) {
            return new ArrayList<>(result.subList(0, MAX_RELEASES));
        }
        return result;
    }

    private static long timestamp(String iso) {
        if (iso == null || iso.isEmpty()) {
            return Long.MIN_VALUE;
        }
        try {
            return OffsetDateTime.parse(iso).toInstant().toEpochMilli();
        } catch (DateTimeParseException ignored) {
        }
        try {
            return Instant.parse(iso).toEpochMilli();
        } catch (DateTimeParseException ignored) {
        }
        try {
            return LocalDate.parse(iso.length() >= 10 ? iso.substring(0, 10) : iso)
                    .atStartOfDay(java.time.ZoneOffset.UTC).toInstant().toEpochMilli();
        } catch (DateTimeParseException ignored) {
            return Long.MIN_VALUE;
        }
    }

    /** True when github release tag is the installed version (accepts a leading v). */
    static boolean isInstalledTag(String tag, String installedVersion) {
        if (tag == null || installedVersion == null) {
            return false;
        }
        return normalizeVersion(tag).equalsIgnoreCase(normalizeVersion(installedVersion));
    }

    private static String normalizeVersion(String value) {
        String text = value.trim();
        if (text.length() > 1 && (text.charAt(0) == 'v' || text.charAt(0) == 'V')
                && Character.isDigit(text.charAt(1))) {
            text = text.substring(1);
        }
        return text;
    }

    static boolean safeGithubUrl(String value) {
        if (value == null) {
            return false;
        }
        final String text = value.trim();
        if (text.isEmpty() || text.length() > MAX_FIELD_CHARS) {
            return false;
        }
        try {
            final URI uri = new URI(text);
            if (!"https".equalsIgnoreCase(uri.getScheme())) {
                return false;
            }
            if (uri.getRawUserInfo() != null) {
                return false;
            }
            if (uri.getPort() != -1 && uri.getPort() != 443) {
                return false;
            }
            final String host = uri.getHost();
            if (host == null || !host.equalsIgnoreCase("github.com")) {
                return false;
            }
            final String path = uri.getRawPath();
            return path == null || path.isEmpty() || path.startsWith("/");
        } catch (Exception error) {
            return false;
        }
    }

    static String formatDate(String iso, String language) {
        if (iso == null || iso.trim().isEmpty()) {
            return "";
        }
        final Locale locale = "en".equalsIgnoreCase(language) ? Locale.ENGLISH : new Locale("es");
        try {
            final LocalDate date;
            if (iso.length() >= 10) {
                final String day = iso.substring(0, 10);
                if (day.matches("\\d{4}-\\d{2}-\\d{2}")) {
                    date = LocalDate.parse(day);
                } else {
                    date = OffsetDateTime.parse(iso).toLocalDate();
                }
            } else {
                date = LocalDate.parse(iso);
            }
            return DateTimeFormatter.ofPattern("d MMM yyyy", locale).format(date);
        } catch (Exception error) {
            return cleanField(iso, 32);
        }
    }

    static String encodeCache(List<Entry> entries) {
        final StringBuilder out = new StringBuilder(CACHE_HEADER).append('\n');
        if (entries == null) {
            return out.toString();
        }
        int count = 0;
        for (final Entry entry : entries) {
            if (entry == null || count >= MAX_RELEASES || out.length() > MAX_CACHE_CHARS) {
                break;
            }
            out.append(b64(entry.tag)).append('|')
                    .append(b64(entry.name)).append('|')
                    .append(b64(entry.publishedAt)).append('|')
                    .append(b64(entry.url)).append('|')
                    .append(entry.prerelease ? '1' : '0').append('|')
                    .append(entry.draft ? '1' : '0').append('|')
                    .append(b64(entry.body)).append('\n');
            count++;
        }
        return out.toString();
    }

    static List<Entry> decodeCache(String text) {
        final List<Entry> result = new ArrayList<>();
        if (text == null || text.isEmpty() || text.length() > MAX_CACHE_CHARS) {
            return result;
        }
        final int n = text.length();
        int start = 0;
        boolean first = true;
        while (start < n && result.size() < MAX_RELEASES) {
            int end = text.indexOf('\n', start);
            if (end < 0) {
                end = n;
            }
            String line = text.substring(start, end);
            if (line.endsWith("\r")) {
                line = line.substring(0, line.length() - 1);
            }
            start = end < n ? end + 1 : n;
            if (first) {
                first = false;
                if (CACHE_HEADER.equals(line)) {
                    continue;
                }
            }
            if (line.isEmpty()) {
                continue;
            }
            final String[] fields = splitFields(line);
            if (fields == null || fields.length != 7) {
                continue;
            }
            try {
                final String tag = unb64(fields[0]);
                final String name = unb64(fields[1]);
                final String published = unb64(fields[2]);
                final String url = unb64(fields[3]);
                final boolean prerelease = "1".equals(fields[4]);
                final boolean draft = "1".equals(fields[5]);
                final String body = unb64(fields[6]);
                result.add(new Entry(tag, name, published, url, body, prerelease, draft));
            } catch (IllegalArgumentException ignored) {
                // Corrupt cache line: skip it and keep the others.
            }
        }
        return result;
    }

    private static String[] splitFields(String line) {
        final String[] fields = new String[7];
        int count = 0;
        int start = 0;
        while (count < 6) {
            final int bar = line.indexOf('|', start);
            if (bar < 0) {
                return null;
            }
            fields[count++] = line.substring(start, bar);
            start = bar + 1;
        }
        if (line.indexOf('|', start) >= 0) {
            return null;
        }
        fields[6] = line.substring(start);
        return fields;
    }

    private static String b64(String value) {
        return Base64.getEncoder().encodeToString(
                (value == null ? "" : value).getBytes(StandardCharsets.UTF_8));
    }

    private static String unb64(String value) {
        return new String(Base64.getDecoder().decode(value), StandardCharsets.UTF_8);
    }
}
