package com.edgx73.konrecompiled;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

/** Adds errors of the app itself to the game log, since Android does not give them back later. */
final class CrashLog {
    private static final int FRAMES = 8;
    private static final int CAUSES = 4;
    private static boolean installed;

    private CrashLog() {
    }

    /** The system handler still runs afterwards, so the app closes as usual. */
    static synchronized void install(File gameRoot) {
        if (installed || gameRoot == null) return;
        installed = true;
        final File log = BugReport.currentLog(gameRoot);
        final Thread.UncaughtExceptionHandler next = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, error) -> {
            try (OutputStream out = new FileOutputStream(log, true)) {
                out.write(describe(error).getBytes(StandardCharsets.UTF_8));
            } catch (Throwable ignored) {
                // Nothing may hide the original error.
            }
            if (next != null) next.uncaughtException(thread, error);
        });
    }

    static String describe(Throwable error) {
        final StringBuilder out = new StringBuilder();
        int causes = 0;
        for (Throwable t = error; t != null && causes < CAUSES; t = t.getCause(), causes++) {
            out.append(causes == 0 ? "app crash " : "caused by ").append(BugReport.prefix(t.toString(), 400)).append('\n');
            final StackTraceElement[] stack = t.getStackTrace();
            for (int i = 0; i < stack.length && i < FRAMES; i++) {
                out.append("  at ").append(stack[i]).append('\n');
            }
        }
        return out.toString();
    }
}
