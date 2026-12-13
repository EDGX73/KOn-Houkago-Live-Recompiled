package com.edgx73.konrecompiled;

/** Keeps installation after a successful in-place patch of disposable staging. */
final class CorpusPatch {
    interface Step { void run() throws Exception; }

    static String identity(String elf, String generator, String patchVersion) {
        return elf + " " + generator + " " + patchVersion;
    }

    static void patchThenInstall(Step patch, Step install) throws Exception {
        patch.run();
        install.run();
    }

    private CorpusPatch() { }
}
