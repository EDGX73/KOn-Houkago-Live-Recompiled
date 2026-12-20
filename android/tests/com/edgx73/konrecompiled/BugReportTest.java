package com.edgx73.konrecompiled;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Locale;

/** Host-side test of the public bug report: what it hides, keeps and how it fits in a link. */
public final class BugReportTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) throws Exception {
        UiText.use(UiText.EN);
        check(BugReport.hidePaths("open /data/user/0/app/my files/x.ini").equals("open [...]/x.ini"), "app path");
        check(BugReport.hidePaths("at /storage/emulated/0/Some One/a.iso").equals("at [...]/a.iso"), "storage path");
        check(BugReport.hidePaths("C:\\Us" + "ers\\Some One\\a.cpp:12").equals("[...]/a.cpp:12"), "PC path");
        check(BugReport.hidePaths("3/4, https://github.com/a").equals("3/4, https://github.com/a"), "other slashes");
        check(BugReport.hidePaths("open content://com.example/doc/secret.txt").equals("open [...]/"), "content URI");
        check(BugReport.hidePaths("file:///storage/emulated/0/secret.txt").equals("[...]/"), "file URI");
        check(BugReport.hidePaths("%2Fstorage%2Femulated%2F0%2Fsecret.txt").equals("[...]/"), "encoded path");
        check(BugReport.hidePaths("primary%3Akon%2Fconfig%2Fsettings.ini").equals("[...]/"), "primary encoded path");
        check(BugReport.hidePaths("//servidor/recurso/archivo.txt").equals("[...]/"), "UNC forward path");
        check(BugReport.hidePaths("/sdcard/Download/a.txt").equals("[...]/a.txt"), "sdcard path");
        final String hle = "HLE: OnlineUpnp mapped=1 external=203.0.113.45 error=0\n"
                + "HLE: OnlineJoin host=ejemplo.org port=41700\n"
                + "HLE: NetAdhocPdpSend id=1 to=peer port=41700 size=8 data=deadbeef\n"
                + "peer 2001:db8::1 mac AA:BB:CC:DD:EE:FF ip 203.0.113.45";
        final String cleanHle = BugReport.hidePaths(hle);
        check(!cleanHle.contains("203.0.113.45") && !cleanHle.contains("ejemplo.org")
                && !cleanHle.contains("deadbeef") && !cleanHle.contains("2001:db8::1")
                && !cleanHle.contains("AA:BB:CC:DD:EE:FF"), "network values removed");
        check(cleanHle.contains("external=[...]") && cleanHle.contains("host=[...]")
                && cleanHle.contains("data=[...]"), "network keys kept with placeholder");
        check(BugReport.hidePaths("Vulkan 1.3.250.0 and 0.8.0").equals("Vulkan 1.3.250.0 and 0.8.0"),
                "version numbers preserved");
        check(BugReport.hidePaths("[2001:db8::1]:41700").equals("[[...]]:41700"), "bracketed IPv6");
        final String frame = "function=android::Looper::pollOnce(int) art::Thread* std::__va_list kon::add::Bad";
        check(BugReport.hidePaths(frame).equals(frame), "C++ names are not addresses");
        check(BugReport.hidePaths("from ::1 to fe80::1%wlan0, host 2001:db8::1.").equals("from [...] to [...], host [...]."), "short IPv6");
        final String crash = CrashLog.describe(new IllegalStateException("a", new RuntimeException("b")));
        check(crash.startsWith("app crash java.lang.IllegalStateException: a\n  at ")
                && crash.contains("caused by java.lang.RuntimeException: b\n"), "app crash in the log");
        check(BugReport.encode("ñ #&").equals("%C3%B1%20%23%26"), "encoding");
        check(BugReport.prefix("ab\uD83C\uDFB8", 3).equals("ab"), "whole characters");

        final BugReport report = new BugReport();
        report.title = "Title";
        report.system = "Android";
        report.failure = "motivo=x";
        BugReport.Link link = report.link(BugReport.URL_LIMIT);
        check(!link.clipboard && link.url.contains("motivo%3Dx"), "short report in the link");
        check(link.url.startsWith("https://github.com/EDGX73/"), "repository");
        report.failure = "a".repeat(9000);
        link = report.link(BugReport.URL_LIMIT);
        check(link.clipboard && link.url.length() <= BugReport.URL_LIMIT, "long report copied");
        report.happened = "ñ".repeat(4000);
        link = report.link(BugReport.URL_LIMIT);
        check(link.clipboard && link.url.length() <= BugReport.URL_LIMIT, "long description cut");

        final BugReport noFailure = new BugReport();
        noFailure.title = "Title";
        noFailure.system = "Android";
        noFailure.happened = "long text ".repeat(1000);
        link = noFailure.link(BugReport.URL_LIMIT);
        check(link.clipboard && link.url.length() <= BugReport.URL_LIMIT, "long report without failure");
        check(!link.url.contains("Last%20failure") && !link.url.contains("%C3%9Altimo%20fallo"),
                "no invented failure section");
        check(link.url.contains(BugReport.encode("The full report has been copied. Paste it here.")),
                "paste phrase matches the clipboard report");

        final BugReport raw = new BugReport();
        raw.failure = "HLE: OnlineJoin host=ejemplo.org port=1\n"
                + "HLE: OnlineUpnp external=203.0.113.45\n";
        final BugReport redacted = raw.cleaned();
        check(!redacted.failure.contains("ejemplo.org") && !redacted.failure.contains("203.0.113.45"),
                "cleaned redacts the failure report");

        final File root = Files.createTempDirectory("kon-report").toFile();
        final File config = new File(root, "config");
        check(config.mkdirs(), "folder");
        Files.write(new File(config, "settings.ini").toPath(),
                "logic_fps=60\ndiscord_app_id=123\n".getBytes(StandardCharsets.UTF_8));
        check(BugReport.settings(root).equals("logic_fps=60"), "only known settings");
        final StringBuilder log = new StringBuilder("motivo=x\n");
        for (int i = 0; i < 100; i++) log.append("HLE: ").append(i).append('\n');
        final File failure = new File(root, "ultimo_fallo.txt");
        Files.write(failure.toPath(), log.toString().getBytes(StandardCharsets.UTF_8));
        final String text = BugReport.failure(failure);
        check(text.startsWith("motivo=x\nHLE: 60") && text.endsWith("HLE: 99"), "reason and last calls");
        check(BugReport.failure(new File(root, "missing")).isEmpty(), "no report");

        check(failure.delete() && new File(config, "settings.ini").delete() && config.delete() && root.delete(),
                "cleanup");

        // Game log: current + last 300 KB of the previous one, cleaned, bounded.
        final File gameRoot = Files.createTempDirectory("kon-report-log").toFile();
        final File analysis = new File(gameRoot, "analysis");
        check(analysis.mkdirs(), "analysis folder");
        check(!BugReport.hasGameLog(gameRoot), "no game log initially");
        check(BugReport.gameLogSnippet(gameRoot).isEmpty(), "empty snippet without log");
        final String fileName = BugReport.logFileName(0L);
        check(fileName.matches("kon-registro-\\d{8}-\\d{4}\\.txt"), "log file name format");
        final StringBuilder currentLog = new StringBuilder("[+0000.000] current first line\n");
        for (int i = 1; i <= 20; i++) {
            currentLog.append(String.format(Locale.US, "[+%04d.000] line %d", i, i));
            if (i == 10) currentLog.append(" open /storage/emulated/0/My Games/K-On Save/game.sav");
            if (i == 11) currentLog.append(" peer 203.0.113.45 mac AA:BB:CC:DD:EE:FF");
            currentLog.append('\n');
        }
        currentLog.append("[+0099.000] current last line\n");
        final File current = BugReport.currentLog(gameRoot);
        Files.write(current.toPath(), currentLog.toString().getBytes(StandardCharsets.UTF_8));
        check(BugReport.hasGameLog(gameRoot), "current log detected");
        final String snippet = BugReport.gameLogSnippet(gameRoot);
        check(snippet.contains("current last line") && !snippet.contains("current first line"),
                "last lines of current log");
        check(!snippet.contains("My Games") && !snippet.contains("203.0.113.45")
                && !snippet.contains("AA:BB:CC:DD:EE:FF"), "snippet cleaned");
        check(snippet.contains("[...]/game.sav"), "snippet keeps file name only");
        check(snippet.split("\n", -1).length <= BugReport.LOG_SNIPPET_LINES, "snippet lines bounded");

        final StringBuilder previousLog = new StringBuilder("[+0000.000] OLDEST_SHOULD_NOT_APPEAR\n");
        for (int i = 0; i < 400; i++) {
            previousLog.append(String.format(Locale.US, "[+%04d.000] previous %s\n", i, "x".repeat(800)));
        }
        previousLog.append("[+9999.000] NEWEST_PREVIOUS_LINE\n");
        final File previous = BugReport.previousLog(gameRoot);
        Files.write(previous.toPath(), previousLog.toString().getBytes(StandardCharsets.UTF_8));
        final ByteArrayOutputStream attached = new ByteArrayOutputStream();
        BugReport.writeLogAttachment(gameRoot,
                "Android /storage/emulated/0/Private User/phone",
                "logic_fps=60\nsecret=/storage/emulated/0/My Folder/secret.ini",
                "motivo=x\npeer 203.0.113.45 mac AA:BB:CC:DD:EE:FF",
                attached);
        final String attachment = attached.toString(StandardCharsets.UTF_8);
        check(attachment.contains("== System ==") && attachment.contains("== Settings ==")
                && attachment.contains("== Last failure ==") && attachment.contains("== Current log ==")
                && attachment.contains("== Previous log (last 300 KB) =="), "attachment header");
        check(!attachment.contains("Private User") && !attachment.contains("My Folder")
                && !attachment.contains("My Games") && !attachment.contains("203.0.113.45")
                && !attachment.contains("AA:BB:CC:DD:EE:FF"), "attachment paths and network cleaned");
        check(attachment.contains("current first line") && attachment.contains("current last line"),
                "complete current log");
        check(attachment.contains("NEWEST_PREVIOUS_LINE")
                && !attachment.contains("OLDEST_SHOULD_NOT_APPEAR"), "previous log tail only");

        final BugReport logged = new BugReport();
        logged.title = "Title";
        logged.happened = "desc";
        logged.system = "Android";
        logged.settings = "logic_fps=60";
        logged.failure = "motivo=x";
        logged.logName = fileName;
        logged.gameLog = snippet;
        UiText.use(UiText.ES);
        final String spanish = logged.body(true);
        check(spanish.contains("### Registro de la partida")
                && spanish.contains("Adjunta aquí el archivo " + fileName + " (está en Descargas)"),
                "Spanish game log section");
        UiText.use(UiText.EN);
        final String body = logged.body(true);
        check(body.contains("### Game log")
                && body.contains("Attach the file " + fileName + " here (it is in Downloads)")
                && body.contains("```\n" + snippet + "\n```"), "English game log section");
        BugReport.Link logLink = logged.link(BugReport.URL_LIMIT);
        check(!logLink.clipboard && logLink.url.length() <= BugReport.URL_LIMIT,
                "short report with log fits");
        check(logLink.body.equals(logged.body(true, true)), "published body preview matches");

        // The snippet is the first thing trimmed when the URL is too long.
        final BugReport longLog = new BugReport();
        longLog.title = "Title";
        longLog.happened = "a".repeat(3000);
        longLog.system = "Android";
        longLog.logName = fileName;
        longLog.gameLog = "s".repeat(3000);
        logLink = longLog.link(BugReport.URL_LIMIT);
        check(logLink.url.length() <= BugReport.URL_LIMIT, "long log URL within limit");
        check(!logLink.clipboard, "still fits without snippet");
        check(!logLink.body.contains("ssssssss"), "snippet trimmed first");
        check(logLink.body.contains("### Game log") && logLink.body.contains("Attach the file " + fileName),
                "attach notice survives snippet trim");
        check(logLink.body.equals(longLog.body(true, false)), "trimmed preview matches published body");

        // If even without the snippet the report is too long, clipboard carries the full text.
        final BugReport huge = new BugReport();
        huge.title = "Title";
        huge.happened = "desc";
        huge.system = "Android";
        huge.failure = "a".repeat(9000);
        huge.logName = fileName;
        huge.gameLog = "s".repeat(3000);
        final BugReport.Link hugeLink = huge.link(BugReport.URL_LIMIT);
        check(hugeLink.clipboard && hugeLink.url.length() <= BugReport.URL_LIMIT, "huge log report copied");
        check(!hugeLink.body.contains("ssssssss"), "huge copied body drops snippet");
        check(hugeLink.body.contains("aaaa"), "huge copied body keeps full failure");
        check(huge.body(true, true).contains("```\n" + "s".repeat(3000) + "\n```"),
                "full body still available before trimming");

        System.out.println("PASS BugReportTest");
    }
}
