package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

/**
 * Pure crash-notice decision for the Android launcher.
 *
 * <p>Android 11+ exposes historical process exits without any permission
 * ({@code ActivityManager.getHistoricalProcessExitReasons}); the launcher only
 * passes the timestamps and reasons here. Only REASON_CRASH (4),
 * REASON_CRASH_NATIVE (5) and REASON_ANR (6) count. A new engine
 * {@code ultimo_fallo.txt} also counts. Normal exits (menu, Back, recents),
 * package updates and low memory are ignored. On the first run of this version
 * the mark is saved without warning about older failures, so a prompt appears
 * once per new failure and never for history from before the upgrade.
 */
final class CrashWatch {
    static final int REASON_LOW_MEMORY = 3;
    static final int REASON_CRASH = 4;
    static final int REASON_CRASH_NATIVE = 5;
    static final int REASON_ANR = 6;
    static final int REASON_USER_REQUESTED = 10;
    static final int REASON_USER_STOPPED = 11;
    static final int REASON_PACKAGE_UPDATED = 16;

    static final String MARK_FILE = "crash_watch.ini";
    static final String MARK_KEY = "last_alert_ms";
    /**
     * Game running marker for Android 8-10, which lack ApplicationExitInfo.
     * Written before nativeStart, cleared in onStop (and rewritten in onStart)
     * so a background memory kill is not mistaken for a crash.
     */
    static final String IN_PROGRESS_FILE = "partida_en_curso.ini";
    private static final String IN_PROGRESS_TEXT = "en_curso=1\n";

    static final class Exit {
        final long timestamp;
        final int reason;

        Exit(long timestamp, int reason) {
            this.timestamp = timestamp;
            this.reason = reason;
        }
    }

    static final class Decision {
        final boolean firstRun;
        final boolean alert;
        final long mark;
        final int newCrashes;
        final boolean newFailureFile;

        Decision(boolean firstRun, boolean alert, long mark, int newCrashes,
                 boolean newFailureFile) {
            this.firstRun = firstRun;
            this.alert = alert;
            this.mark = mark;
            this.newCrashes = newCrashes;
            this.newFailureFile = newFailureFile;
        }
    }

    private CrashWatch() {
    }

    static boolean isCrashReason(int reason) {
        return reason == REASON_CRASH || reason == REASON_CRASH_NATIVE || reason == REASON_ANR;
    }

    /**
     * @param lastMark             previous mark, or null on the first run
     * @param now                  current wall time in milliseconds
     * @param failureFileModified  lastModified of a non-empty ultimo_fallo.txt, or 0
     * @param exits                historical process exits (oldest/newest any order)
     */
    static Decision decide(Long lastMark, long now, long failureFileModified, List<Exit> exits) {
        final List<Exit> safe = exits == null ? new ArrayList<Exit>() : exits;
        long latestAny = Long.MIN_VALUE;
        long latestCrash = Long.MIN_VALUE;
        int crashes = 0;
        if (lastMark == null) {
            for (final Exit exit : safe) {
                if (exit == null) {
                    continue;
                }
                if (exit.timestamp > latestAny) {
                    latestAny = exit.timestamp;
                }
            }
            long mark = Math.max(now, failureFileModified > 0 ? failureFileModified : 0L);
            if (latestAny != Long.MIN_VALUE) {
                mark = Math.max(mark, latestAny);
            }
            return new Decision(true, false, mark, 0, false);
        }
        final long previous = lastMark;
        for (final Exit exit : safe) {
            if (exit == null || exit.timestamp <= previous) {
                continue;
            }
            if (exit.timestamp > latestAny) {
                latestAny = exit.timestamp;
            }
            if (isCrashReason(exit.reason)) {
                crashes++;
                if (exit.timestamp > latestCrash) {
                    latestCrash = exit.timestamp;
                }
            }
        }
        final boolean newFile = failureFileModified > previous;
        final boolean alert = crashes > 0 || newFile;
        long mark = previous;
        if (alert) {
            mark = Math.max(now, latestCrash != Long.MIN_VALUE ? latestCrash : 0L);
            if (newFile) {
                mark = Math.max(mark, failureFileModified);
            }
            if (latestAny != Long.MIN_VALUE) {
                mark = Math.max(mark, latestAny);
            }
        }
        return new Decision(false, alert, mark, crashes, newFile);
    }

    /** Reads the saved mark, or null when absent or invalid. */
    static Long readMark(File file) {
        if (file == null || !file.isFile()) {
            return null;
        }
        try {
            for (final String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                if (line.startsWith(MARK_KEY + "=")) {
                    final String value = line.substring(MARK_KEY.length() + 1).trim();
                    final long parsed = Long.parseLong(value);
                    return parsed >= 0 ? parsed : null;
                }
            }
        } catch (IOException | NumberFormatException ignored) {
        }
        return null;
    }

    /** True when a game-running marker survived; the launcher alerts on API<30. */
    static boolean gameInProgress(File file) {
        return file != null && file.isFile();
    }

    static void writeGameInProgress(File file) throws IOException {
        if (file == null) {
            return;
        }
        final Path target = file.toPath();
        final Path parent = target.getParent();
        if (parent != null && !Files.isDirectory(parent)) {
            Files.createDirectories(parent);
        }
        final Path temporary = target.resolveSibling(target.getFileName() + ".tmp");
        Files.write(temporary, IN_PROGRESS_TEXT.getBytes(StandardCharsets.UTF_8));
        try {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE);
        } catch (java.nio.file.AtomicMoveNotSupportedException unsupported) {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
        }
    }

    static void clearGameInProgress(File file) {
        if (file == null) {
            return;
        }
        try {
            Files.deleteIfExists(file.toPath());
        } catch (IOException ignored) {
            // Best effort: the next normal exit retries.
        }
    }

    static void writeMark(File file, long mark) throws IOException {
        if (file == null) {
            return;
        }
        final Path target = file.toPath();
        final Path parent = target.getParent();
        if (parent != null && !Files.isDirectory(parent)) {
            Files.createDirectories(parent);
        }
        final String line = MARK_KEY + "=" + Math.max(0L, mark) + "\n";
        final Path temporary = target.resolveSibling(target.getFileName() + ".tmp");
        Files.write(temporary, line.getBytes(StandardCharsets.UTF_8));
        try {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE);
        } catch (java.nio.file.AtomicMoveNotSupportedException unsupported) {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
        }
    }
}
