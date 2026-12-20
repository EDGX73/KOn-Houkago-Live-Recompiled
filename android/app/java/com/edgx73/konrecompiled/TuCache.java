package com.edgx73.konrecompiled;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Per-translation-unit object cache ported from Toolchain's tu_cache.py.
 *
 * <p>No Python is shipped in the APK: the key, dependency handling and atomic
 * writes follow the same contract in Java. The key is
 * sha256(compiler-hash + flags + source + sorted(previous .d path + header
 * hash)); a changed compiler, flag, source or header invalidates only that unit.
 */
final class TuCache {
    static final int MEM_PER_JOB_MB = 300;
    static final int MAX_JOBS = 8;

    private TuCache() {
    }

    static int autoJobs(int cores, long availableMb) {
        final int coreJobs = cores > 2 ? cores - 1 : Math.max(1, cores);
        final int memJobs = (int) Math.max(1L, availableMb / MEM_PER_JOB_MB);
        return Math.max(1, Math.min(Math.min(coreJobs, memJobs), MAX_JOBS));
    }

    static String sha256(File file) throws IOException {
        final MessageDigest digest = newDigest();
        try (java.io.InputStream input = new java.io.FileInputStream(file)) {
            final byte[] buffer = new byte[1 << 20];
            int read;
            while ((read = input.read(buffer)) > 0) {
                digest.update(buffer, 0, read);
            }
        }
        return hex(digest.digest());
    }

    /**
     * Same byte stream as tu_cache.py: compiler id, flags, source bytes, then
     * each dependency path and its hash (or "missing"), sorted by path.
     */
    static String key(String compilerHash, String flags, File source, List<String> deps)
            throws IOException {
        final MessageDigest digest = newDigest();
        update(digest, compilerHash);
        update(digest, flags);
        update(digest, sha256(source));
        final List<String> sorted = new ArrayList<>(deps);
        Collections.sort(sorted);
        for (String dependency : sorted) {
            update(digest, dependency);
            final File file = new File(dependency);
            update(digest, file.isFile() ? sha256(file) : "missing");
        }
        return hex(digest.digest());
    }

    /** Parse clang's -MD output, including escaped spaces and line continuations. */
    static List<String> parseDepfile(File file) {
        final List<String> result = new ArrayList<>();
        if (file == null || !file.isFile()) {
            return result;
        }
        try {
            String text = new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
            text = text.replace("\\\r\n", " ").replace("\\\n", " ");
            final int colon = text.indexOf(": ");
            if (colon >= 0) {
                text = text.substring(colon + 2);
            }
            text = text.replace("\\ ", "\u0000");
            for (String item : text.split("\\s+")) {
                final String path = item.replace("\u0000", " ").trim();
                if (!path.isEmpty()) {
                    result.add(path);
                }
            }
        } catch (IOException ignored) {
        }
        return result;
    }

    static void atomicMove(File source, File target) throws IOException {
        if (!source.isFile()) {
            throw new IOException("missing " + source.getName());
        }
        final Path from = source.toPath();
        final Path to = target.toPath();
        try {
            Files.move(from, to, StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE);
        } catch (AtomicMoveNotSupportedException error) {
            Files.move(from, to, StandardCopyOption.REPLACE_EXISTING);
        }
    }

    static void atomicWrite(File target, byte[] data) throws IOException {
        final Path parent = target.toPath().toAbsolutePath().getParent();
        Files.createDirectories(parent);
        final Path temporary = Files.createTempFile(parent, target.getName() + ".tmp-", null);
        try {
            try (FileOutputStream output = new FileOutputStream(temporary.toFile())) {
                output.write(data);
                output.getFD().sync();
            }
            atomicMove(temporary.toFile(), target);
        } finally {
            Files.deleteIfExists(temporary);
        }
    }

    /** Remove leftover .tmp-* files from a killed run. */
    static void cleanTemporary(File directory) {
        final File[] files = directory == null ? null : directory.listFiles();
        if (files == null) {
            return;
        }
        for (File file : files) {
            if (file.getName().contains(".tmp-")) {
                file.delete();
            }
        }
    }

    /** Append one completed unit to journal.jsonl; the journal is the resume log. */
    static synchronized void appendJournal(File journal, String name, String key,
                                           List<String> deps, String object) {
        final StringBuilder line = new StringBuilder();
        line.append("{\"name\":\"").append(escape(name)).append("\",\"key\":\"")
                .append(escape(key)).append("\",\"deps\":[");
        for (int i = 0; i < deps.size(); i++) {
            if (i > 0) {
                line.append(',');
            }
            line.append('"').append(escape(deps.get(i))).append('"');
        }
        line.append("],\"obj\":\"").append(escape(object)).append("\"}\n");
        try (FileOutputStream output = new FileOutputStream(journal, true)) {
            output.write(line.toString().getBytes(StandardCharsets.UTF_8));
        } catch (IOException ignored) {
            // The .o/.key/.d are the durable cache; journal is extra evidence.
        }
    }

    private static MessageDigest newDigest() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (java.security.NoSuchAlgorithmException error) {
            throw new IllegalStateException(UiText.tr("SHA-256 no disponible",
                    "SHA-256 not available"), error);
        }
    }

    private static void update(MessageDigest digest, String text) {
        digest.update(text.getBytes(StandardCharsets.UTF_8));
    }

    private static String hex(byte[] bytes) {
        final StringBuilder text = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) {
            text.append(String.format(java.util.Locale.ROOT, "%02x", value & 0xFF));
        }
        return text.toString();
    }

    private static String escape(String text) {
        final StringBuilder out = new StringBuilder(text.length() + 8);
        for (int i = 0; i < text.length(); i++) {
            final char c = text.charAt(i);
            switch (c) {
                case '\\': out.append("\\\\"); break;
                case '"': out.append("\\\""); break;
                case '\n': out.append("\\n"); break;
                case '\r': out.append("\\r"); break;
                default: out.append(c); break;
            }
        }
        return out.toString();
    }
}
