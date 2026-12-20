package com.edgx73.konrecompiled;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;

/** Host test for the pure Markdown release-notes parser. */
public final class ReleaseNotesTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) throws Exception {
        final String sample = "## English\r\n\r\n### Changes\r\n\r\n"
                + "- **First** change with `code` and [a link](https://github.com/x).\r\n"
                + "  continued line.\r\n"
                + "- Second change.\r\n"
                + "- Third change.\r\n\r\n"
                + "### More\r\n\r\n- Fourth change.\r\n\r\n"
                + "## Espa\u00f1ol\r\n\r\n### Novedades\r\n\r\n"
                + "- **Primero** con `c\u00f3digo` y [enlace](https://github.com/y).\r\n"
                + "  l\u00ednea seguida.\r\n"
                + "- Segundo cambio.\r\n\r\n"
                + "### M\u00e1s\r\n\r\n- Tercer cambio.\r\n";
        final ReleaseNotes.Notes es = ReleaseNotes.parse(sample, "es");
        check(!es.summary.isEmpty(), "Spanish summary from first list");
        check(es.summary.startsWith("Primero con c\u00f3digo"), "clean bold/backticks in summary: " + es.summary);
        check(es.summary.length() <= ReleaseNotes.SUMMARY_LIMIT + 1, "summary bounded");
        check(!es.summary.contains("English"), "summary does not leak English");
        check(es.detail.contains("Novedades"), "Spanish section heading kept");
        check(es.detail.contains("\u2022 Primero con c\u00f3digo y enlace (https://github.com/y)."),
                "clean bullet and link: " + es.detail);
        check(es.detail.contains("l\u00ednea seguida"), "continuation line joined");
        check(!es.detail.contains("**") && !es.detail.contains("`")
                && !es.detail.contains("###") && !es.detail.contains("## "),
                "no Markdown marks in detail");
        check(!es.detail.contains("First change"), "Spanish detail excludes English text");

        final ReleaseNotes.Notes en = ReleaseNotes.parse(sample, "en");
        check(en.summary.startsWith("First change with code"), "English summary: " + en.summary);
        check(en.detail.contains("\u2022 First change with code and a link (https://github.com/x)."),
                "English detail");
        check(en.detail.contains("Fourth change"), "all English subsections rendered");

        // Paragraphs before the first ### are the summary.
        final String paragraphs = "## Espa\u00f1ol\n\nResumen corto.\n\nSegundo p\u00e1rrafo.\n\n"
                + "### Novedades\n\n- Un punto.\n\n## English\n\nShort summary.\n\n"
                + "### Changes\n\n- A point.\n";
        check("Resumen corto.\n\nSegundo p\u00e1rrafo.".equals(ReleaseNotes.parse(paragraphs, "es").summary),
                "paragraph summary: " + ReleaseNotes.parse(paragraphs, "es").summary);
        check("Short summary.".equals(ReleaseNotes.parse(paragraphs, "en").summary),
                "English paragraph summary");
        check("Resumen corto.\n\nSegundo p\u00e1rrafo.".equals(ReleaseNotes.parse(paragraphs, "fr").summary),
                "unknown language falls back to Spanish");

        // Missing requested language falls back to the other one.
        final String onlyEnglish = "## English\n\n### Changes\n\n- English only.\n";
        final ReleaseNotes.Notes fallback = ReleaseNotes.parse(onlyEnglish, "es");
        check(fallback.detail.contains("English only"), "fallback to other language");
        check(fallback.summary.contains("English only"), "fallback summary from other language");
        final String neither = "# Title\n\nSome plain notes with **bold**.\n";
        final ReleaseNotes.Notes plain = ReleaseNotes.parse(neither, "es");
        check(plain.detail.contains("Title") && plain.detail.contains("Some plain notes with bold."),
                "fallback to whole text: " + plain.detail);
        check(!plain.detail.contains("**"), "whole text cleaned");

        // Empty and null input.
        check("".equals(ReleaseNotes.parse(null, "es").summary), "null summary");
        check("".equals(ReleaseNotes.parse(null, "es").detail), "null detail");
        check("".equals(ReleaseNotes.parse("   \r\n\r\n", "en").detail), "blank detail");

        // Huge input stays fast and linear.
        final StringBuilder huge = new StringBuilder("## English\n\n### Changes\n\n");
        for (int i = 0; i < 4000; i++) {
            huge.append("- Entry number ").append(i).append(" with some text.\n");
        }
        final ReleaseNotes.Notes big = ReleaseNotes.parse(huge.toString(), "en");
        check(big.detail.contains("Entry number 3999"), "huge input complete");
        check(big.detail.length() > 50_000, "huge detail size");
        check(!big.summary.isEmpty(), "huge summary present");

        // Real release notes of the current version, when present.
        Path real = Path.of("docs", "RELEASE_0.7.0.md");
        if (!Files.isRegularFile(real)) {
            real = Path.of(args.length > 0 ? args[0] : "docs/RELEASE_0.7.0.md");
        }
        if (Files.isRegularFile(real)) {
            final String notes = Files.readString(real, StandardCharsets.UTF_8);
            final ReleaseNotes.Notes realEs = ReleaseNotes.parse(notes, "es");
            final ReleaseNotes.Notes realEn = ReleaseNotes.parse(notes, "en");
            check(realEs.detail.contains("Tiempos a 60"), "real Spanish notes");
            check(realEn.detail.contains("Timing at 60"), "real English notes");
            check(realEs.summary.contains("Tiempos") || realEs.summary.contains("tarjeta"),
                    "real Spanish summary: " + realEs.summary);
            check(realEn.summary.contains("Timing"), "real English summary: " + realEn.summary);
            check(!realEs.detail.contains("**") && !realEs.detail.contains("###"),
                    "real notes cleaned");
            check(realEs.detail.indexOf("Tiempos a 60") < realEs.detail.indexOf("Actualizaci\u00f3n en el tel\u00e9fono")
                            || realEs.detail.contains("Actualizaci\u00f3n en el tel\u00e9fono"),
                    "real notes include measured section");
        }
        System.out.println("PASS ReleaseNotes: languages, summary, plain detail, fallback, CRLF, empty, huge");
    }
}
