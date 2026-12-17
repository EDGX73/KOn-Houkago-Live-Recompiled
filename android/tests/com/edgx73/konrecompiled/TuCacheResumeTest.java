package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.List;

/** PC-only cache/resume decision test; mirrors the condition in GameBuilder. */
public final class TuCacheResumeTest {
    public static void main(String[] args) throws Exception {
        if (args.length < 5) {
            throw new IllegalArgumentException(
                    "usage: TuCacheResumeTest <compiler> <flags> <source> <depfile> <expectedKey>");
        }
        final File compiler = new File(args[0]);
        final String flags = args[1];
        final File source = new File(args[2]);
        final File dependency = new File(args[3]);
        final String expected = args[4];
        final String compilerHash = TuCache.sha256(compiler);
        final List<String> deps = TuCache.parseDepfile(dependency);
        final String key = TuCache.key(compilerHash, flags, source, deps);
        if (!key.equals(expected)) {
            throw new AssertionError("key differs from tu_cache.py");
        }

        final File temp = Files.createTempDirectory("kon-tucache-resume").toFile();
        final File object = new File(temp, "unit.o");
        final File keyFile = new File(temp, "unit.key");
        Files.write(object.toPath(), new byte[]{1, 2, 3});
        TuCache.atomicWrite(keyFile, (key + "\n").getBytes(StandardCharsets.UTF_8));
        final boolean cached = object.isFile()
                && key.equals(new String(Files.readAllBytes(keyFile.toPath()),
                StandardCharsets.UTF_8).trim());
        Files.delete(keyFile.toPath());
        final boolean pending = object.isFile()
                && key.equals(readOrEmpty(keyFile));
        if (!cached || pending) {
            throw new AssertionError("resume decision is wrong");
        }
        File blocked = new File(temp, "blocked.key");
        Files.createDirectories(blocked.toPath());
        Files.write(blocked.toPath().resolve("keep"), new byte[]{42});
        try {
            TuCache.atomicWrite(blocked, new byte[]{1});
            throw new AssertionError("replaced a nonempty directory");
        } catch (java.io.IOException expectedFailure) {
            String[] leftovers = temp.list((dir, name) -> name.contains(".tmp-"));
            if (leftovers == null || leftovers.length != 0 || !new File(blocked, "keep").isFile()) {
                throw new AssertionError("failed cache write left temporary files or changed the target");
            }
        }
        final String changedFlags = flags + " -O0";
        if (key.equals(TuCache.key(compilerHash, changedFlags, source, deps))) {
            throw new AssertionError("flags do not invalidate the key");
        }
        if (TuCache.autoJobs(16, 4096) != 8
                || TuCache.autoJobs(2, 4096) != 2
                || TuCache.autoJobs(16, 300) != 1) {
            throw new AssertionError("auto jobs");
        }
        System.out.println("PASS TuCache: key=tu_cache.py, cached=1 pending=1, flags invalidate, jobs auto");
    }

    private static String readOrEmpty(File file) {
        try {
            return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8).trim();
        } catch (Exception ignored) {
            return "";
        }
    }
}
