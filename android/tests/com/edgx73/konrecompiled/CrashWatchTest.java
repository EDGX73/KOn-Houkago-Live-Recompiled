package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Collections;

/** Host test for the pure crash-notice decision and its mark file. */
public final class CrashWatchTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    private static CrashWatch.Exit exit(long timestamp, int reason) {
        return new CrashWatch.Exit(timestamp, reason);
    }

    public static void main(String[] args) throws Exception {
        check(CrashWatch.isCrashReason(CrashWatch.REASON_CRASH), "REASON_CRASH counts");
        check(CrashWatch.isCrashReason(CrashWatch.REASON_CRASH_NATIVE), "REASON_CRASH_NATIVE counts");
        check(CrashWatch.isCrashReason(CrashWatch.REASON_ANR), "REASON_ANR counts");
        for (final int ignored : new int[]{CrashWatch.REASON_LOW_MEMORY,
                CrashWatch.REASON_USER_REQUESTED, CrashWatch.REASON_USER_STOPPED,
                CrashWatch.REASON_PACKAGE_UPDATED, 0, 1, 2}) {
            check(!CrashWatch.isCrashReason(ignored), "reason ignored: " + ignored);
        }

        // First run of this version stores the mark and warns about nothing old.
        final CrashWatch.Decision first = CrashWatch.decide(null, 10_000L, 9_000L,
                Arrays.asList(exit(8_000L, CrashWatch.REASON_CRASH),
                        exit(8_500L, CrashWatch.REASON_ANR)));
        check(first.firstRun, "first run flagged");
        check(!first.alert, "first run does not alert for old failures");
        check(first.mark >= 10_000L && first.mark >= 9_000L && first.mark >= 8_500L,
                "first run mark covers old events and file");
        check(first.newCrashes == 0, "first run reports no new crashes");

        // New crash after the mark alerts once and advances the mark.
        final CrashWatch.Decision crash = CrashWatch.decide(10_000L, 20_000L, 0L,
                Arrays.asList(exit(15_000L, CrashWatch.REASON_CRASH)));
        check(crash.alert && !crash.firstRun && crash.newCrashes == 1, "new crash alerts");
        check(crash.mark >= 20_000L && crash.mark >= 15_000L, "mark advances");
        final CrashWatch.Decision repeated = CrashWatch.decide(crash.mark, 30_000L, 0L,
                Arrays.asList(exit(15_000L, CrashWatch.REASON_CRASH)));
        check(!repeated.alert, "same crash is not reported twice");

        // Native crash and ANR count; multiple old events are one prompt.
        check(CrashWatch.decide(1_000L, 2_000L, 0L,
                Collections.singletonList(exit(1_500L, CrashWatch.REASON_CRASH_NATIVE))).alert,
                "native crash alerts");
        check(CrashWatch.decide(1_000L, 2_000L, 0L,
                Collections.singletonList(exit(1_500L, CrashWatch.REASON_ANR))).alert,
                "ANR alerts");
        final CrashWatch.Decision both = CrashWatch.decide(1_000L, 2_000L, 0L,
                Arrays.asList(exit(1_500L, CrashWatch.REASON_CRASH),
                        exit(1_700L, CrashWatch.REASON_ANR)));
        check(both.alert && both.newCrashes == 2 && both.mark >= 1_700L,
                "two new crashes produce one alert and advance past both");

        // Normal exits, package update and low memory are not failures.
        for (final int ignored : new int[]{CrashWatch.REASON_LOW_MEMORY,
                CrashWatch.REASON_USER_REQUESTED, CrashWatch.REASON_USER_STOPPED,
                CrashWatch.REASON_PACKAGE_UPDATED, 1}) {
            final CrashWatch.Decision decision = CrashWatch.decide(1_000L, 2_000L, 0L,
                    Collections.singletonList(exit(1_500L, ignored)));
            check(!decision.alert, "ignored reason does not alert: " + ignored);
            check(decision.mark == 1_000L, "unchanged mark when no alert");
        }
        check(!CrashWatch.decide(1_000L, 2_000L, 0L,
                Collections.singletonList(exit(1_000L, CrashWatch.REASON_CRASH))).alert,
                "timestamp equal to mark is old");
        check(!CrashWatch.decide(1_000L, 2_000L, 0L,
                Collections.singletonList(exit(900L, CrashWatch.REASON_CRASH))).alert,
                "timestamp before mark is old");

        // New engine ultimo_fallo.txt alerts even without exit reasons.
        final CrashWatch.Decision file = CrashWatch.decide(1_000L, 2_000L, 1_500L,
                Collections.<CrashWatch.Exit>emptyList());
        check(file.alert && file.newFailureFile && file.newCrashes == 0,
                "new failure file alerts");
        check(file.mark >= 2_000L && file.mark >= 1_500L, "failure file advances mark");
        check(!CrashWatch.decide(1_000L, 2_000L, 900L,
                Collections.<CrashWatch.Exit>emptyList()).alert,
                "old failure file ignored");
        check(!CrashWatch.decide(1_000L, 2_000L, 1_000L,
                Collections.<CrashWatch.Exit>emptyList()).alert,
                "failure file equal to mark ignored");
        final CrashWatch.Decision combo = CrashWatch.decide(1_000L, 2_000L, 1_500L,
                Collections.singletonList(exit(1_600L, CrashWatch.REASON_CRASH)));
        check(combo.alert && combo.newCrashes == 1 && combo.newFailureFile,
                "file and crash combine into one prompt");

        // Marker file roundtrip and corrupt handling.
        final Path dir = Files.createTempDirectory("kon-crash-watch");
        final File marker = new File(dir.toFile(), CrashWatch.MARK_FILE);
        check(CrashWatch.readMark(marker) == null, "missing marker is null");
        CrashWatch.writeMark(marker, 123_456L);
        final Long read = CrashWatch.readMark(marker);
        check(read != null && read == 123_456L, "marker roundtrip");
        Files.write(marker.toPath(), "bad\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
        check(CrashWatch.readMark(marker) == null, "corrupt marker is null");
        Files.write(marker.toPath(), "last_alert_ms=-5\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
        check(CrashWatch.readMark(marker) == null, "negative marker is null");

        final File inProgress = new File(dir.toFile(), CrashWatch.IN_PROGRESS_FILE);
        check(!CrashWatch.gameInProgress(inProgress), "running marker starts absent");
        CrashWatch.writeGameInProgress(inProgress);
        check(CrashWatch.gameInProgress(inProgress), "running marker written before start");
        CrashWatch.writeGameInProgress(inProgress);
        check(CrashWatch.gameInProgress(inProgress), "running marker rewritten on start");
        CrashWatch.clearGameInProgress(inProgress);
        check(!CrashWatch.gameInProgress(inProgress), "running marker cleared on stop or exit");

        System.out.println("PASS CrashWatch: first run, crash/ANR only, once per failure, failure file, mark file, running marker");
    }
}
