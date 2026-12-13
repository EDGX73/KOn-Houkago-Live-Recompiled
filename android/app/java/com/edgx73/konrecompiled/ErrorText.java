package com.edgx73.konrecompiled;

import android.content.Context;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Locale;

/** Turns the exceptions the app can hit into instructions the player can act on. */
final class ErrorText {
    private ErrorText() {
    }

    static String describe(Context context, Throwable error) {
        if (error == null) {
            return context.getString(R.string.error_unknown);
        }
        if (error instanceof SecurityException) {
            return context.getString(R.string.error_access);
        }
        if (error instanceof FileNotFoundException) {
            return context.getString(R.string.error_missing_file);
        }
        if (error instanceof OutOfMemoryError) {
            return context.getString(R.string.error_memory);
        }
        if (error instanceof UnsatisfiedLinkError) {
            return context.getString(R.string.error_runtime);
        }
        final String message = error.getMessage() == null ? "" : error.getMessage().trim();
        final String lower = message.toLowerCase(Locale.ROOT);
        if (lower.contains("no space") || lower.contains("enospc")
                || lower.contains("space left")) {
            return context.getString(R.string.error_no_space);
        }
        if (lower.contains("permission denied") || lower.contains("eacces")) {
            return context.getString(R.string.error_access);
        }
        if (lower.contains("read-only") || lower.contains("erofs")) {
            return context.getString(R.string.error_read_only);
        }
        if (!message.isEmpty()) {
            return message;
        }
        return context.getString(R.string.error_unknown);
    }
}
