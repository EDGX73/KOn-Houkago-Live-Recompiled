package com.edgx73.konrecompiled;

import java.io.File;
import java.util.List;

/** PC-only oracle helper: prints the Java key and auto-jobs for a fixture. */
public final class TuCacheKeyTest {
    public static void main(String[] args) throws Exception {
        if (args.length < 4) {
            throw new IllegalArgumentException(
                    "usage: TuCacheKeyTest <compiler> <flags> <source> <depfile> [cores] [freeMb]");
        }
        final String compilerHash = TuCache.sha256(new File(args[0]));
        final List<String> deps = TuCache.parseDepfile(new File(args[3]));
        System.out.println("key=" + TuCache.key(compilerHash, args[1], new File(args[2]), deps));
        System.out.println("deps=" + deps.size());
        if (args.length >= 6) {
            System.out.println("jobs=" + TuCache.autoJobs(Integer.parseInt(args[4]),
                    Long.parseLong(args[5])));
        }
    }
}
