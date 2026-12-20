package com.edgx73.konrecompiled;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Host test for the pure release board model and local cache. */
public final class ReleaseBoardTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) {
        check(ReleaseBoard.safeGithubUrl(
                "https://github.com/EDGX73/KOn-Houkago-Live-Recompiled/releases/tag/v0.8.0"),
                "https github.com release link accepted");
        check(ReleaseBoard.safeGithubUrl("https://github.com"), "bare github.com accepted");
        for (final String bad : new String[]{
                null, "", "http://github.com/x", "https://gitlab.com/x",
                "https://github.com.evil.com/x", "https://evil.com/https://github.com/x",
                "https://github.com@evil.com/x", "javascript:alert(1)",
                "https://github.com:8443/x", "ftp://github.com/x"}) {
            check(!ReleaseBoard.safeGithubUrl(bad), "rejected link: " + bad);
        }
        check(!ReleaseBoard.safeGithubUrl("https://github.com/" + "a".repeat(600)),
                "overlong link rejected");

        check(ReleaseBoard.isInstalledTag("v0.7.0", "0.7.0"), "installed tag with v prefix");
        check(ReleaseBoard.isInstalledTag("0.7.0", "0.7.0"), "exact tag");
        check(ReleaseBoard.isInstalledTag("V0.7.0", "0.7.0"), "capital V prefix");
        check(!ReleaseBoard.isInstalledTag("v0.7.1", "0.7.0"), "different version not installed");
        check(!ReleaseBoard.isInstalledTag(null, "0.7.0"), "null tag not installed");

        final String enDate = ReleaseBoard.formatDate("2026-12-16T12:34:56Z", "en");
        final String esDate = ReleaseBoard.formatDate("2026-12-16T12:34:56Z", "es");
        check(enDate.contains("16") && enDate.contains("2026") && enDate.contains("Dec"),
                "English date: " + enDate);
        check(esDate.contains("16") && esDate.contains("2026") && esDate.toLowerCase().contains("dic"),
                "Spanish date: " + esDate);
        check("not-a-date".equals(ReleaseBoard.formatDate("not-a-date", "en")),
                "invalid date is plain fallback");
        check("".equals(ReleaseBoard.formatDate("", "en")), "empty date");

        final String cleaned = ReleaseBoard.cleanField("a\u0000b\u0001c\r\nd\te", 100);
        check("abc\nd e".equals(cleaned), "controls removed: " + cleaned);
        check(ReleaseBoard.cleanField("abcdef", 3).length() == 3, "field bounded");

        final List<ReleaseBoard.Entry> entries = new ArrayList<>(Arrays.asList(
                new ReleaseBoard.Entry("v0.6.0", "Old", "2026-01-01T00:00:00Z",
                        "https://github.com/x/y/releases/tag/v0.6.0", "old body", false, false),
                new ReleaseBoard.Entry("v0.8.0-draft", "Draft", "2026-12-20T00:00:00Z",
                        "https://github.com/x/y", "draft", false, true),
                new ReleaseBoard.Entry("v0.8.0", "New", "2026-12-16T00:00:00Z",
                        "https://github.com/x/y/releases/tag/v0.8.0", "new body", false, false),
                new ReleaseBoard.Entry("v0.7.0", "Middle", "2026-08-01T00:00:00Z",
                        "https://github.com/x/y/releases/tag/v0.7.0", "middle body", false, false)));
        final List<ReleaseBoard.Entry> sorted = ReleaseBoard.selectPublished(entries);
        check(sorted.size() == 3, "draft excluded");
        check("v0.8.0".equals(sorted.get(0).tag), "newest first");
        check("v0.7.0".equals(sorted.get(1).tag), "then previous");
        check("v0.6.0".equals(sorted.get(2).tag), "then oldest");

        final List<ReleaseBoard.Entry> many = new ArrayList<>();
        for (int i = 0; i < 80; i++) {
            many.add(new ReleaseBoard.Entry("v1.0." + i, "N" + i,
                    String.format(java.util.Locale.ROOT, "2026-01-%02dT00:00:00Z", (i % 28) + 1),
                    "https://github.com/x/y", "body " + i, i % 2 == 0, false));
        }
        check(ReleaseBoard.selectPublished(many).size() == ReleaseBoard.MAX_RELEASES,
                "release count bounded");

        final ReleaseBoard.Entry tricky = new ReleaseBoard.Entry("v1|2", "Name|Pipe\nLine",
                "2026-12-16T00:00:00Z", "https://github.com/x/y", "Body with | and\nnew lines \u00f1",
                true, false);
        final String cache = ReleaseBoard.encodeCache(sorted);
        final List<ReleaseBoard.Entry> decoded = ReleaseBoard.decodeCache(cache);
        check(decoded.size() == 3, "cache roundtrip count");
        final ReleaseBoard.Entry first = decoded.get(0);
        check("v0.8.0".equals(first.tag) && "new body".equals(first.body),
                "cache roundtrip fields");
        final String trickyCache = ReleaseBoard.encodeCache(Arrays.asList(tricky));
        final List<ReleaseBoard.Entry> trickyDecoded = ReleaseBoard.decodeCache(trickyCache);
        check(trickyDecoded.size() == 1 && "v1|2".equals(trickyDecoded.get(0).tag)
                && trickyDecoded.get(0).name.equals("Name|Pipe\nLine")
                && trickyDecoded.get(0).body.equals("Body with | and\nnew lines \u00f1")
                && trickyDecoded.get(0).prerelease, "cache preserves separators and unicode");
        check(ReleaseBoard.decodeCache("").isEmpty(), "empty cache");
        check(ReleaseBoard.decodeCache("KONRELEASES1\nbroken\n").isEmpty(), "corrupt cache line ignored");
        final List<ReleaseBoard.Entry> partial = ReleaseBoard.decodeCache(
                "KONRELEASES1\nbroken line\n" + trickyCache.substring(cacheHeaderLength()));
        check(partial.size() == 1, "corrupt line skipped while valid lines survive");

        System.out.println("PASS ReleaseBoard: safe URLs, installed tag, dates, sorting, draft filter, cache");
    }

    private static int cacheHeaderLength() {
        return (ReleaseBoard.CACHE_HEADER + "\n").length();
    }
}
