package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.file.Files;
import java.util.Collections;

public final class CorpusPatchTest {
    public static void main(String[] args) throws Exception {
        StringBuilder order = new StringBuilder("codegen>");
        CorpusPatch.patchThenInstall(() -> order.append("patch>"), () -> order.append("install"));
        if (!"codegen>patch>install".equals(order.toString())) throw new AssertionError(order);
        boolean[] installed = {false};
        try {
            CorpusPatch.patchThenInstall(() -> { throw new java.io.IOException("exit 1"); },
                    () -> installed[0] = true);
            throw new AssertionError("failure accepted");
        } catch (java.io.IOException expected) {
            if (installed[0]) throw new AssertionError("installed after failure");
        }
        File source = File.createTempFile("kon-patch-test", ".cpp");
        try {
            Files.write(source.toPath(), new byte[]{1, 2, 3});
            String a = CorpusPatch.identity("compiler", "", "v1");
            String b = CorpusPatch.identity("compiler", "", "v2");
            if (TuCache.key(a, "flags", source, Collections.emptyList()).equals(
                    TuCache.key(b, "flags", source, Collections.emptyList()))) throw new AssertionError("cache key");
        } finally { source.delete(); }
        System.out.println("PASS CorpusPatchTest");
    }
}
