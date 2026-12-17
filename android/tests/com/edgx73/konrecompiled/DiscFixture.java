package com.edgx73.konrecompiled;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;

/** Minimal on-disk layout for settings tests. Both languages share one sound bank. */
final class DiscFixture {
    private DiscFixture() {}

    static void disc(Path root, String language) throws IOException {
        Path extracted = root.resolve("analysis/extracted");
        Path game = extracted.resolve(GameSettings.discFolder(language)).resolve("PSP_GAME");
        write(game.resolve("USRDIR/std.cpk"), 1);
        write(game.resolve("SYSDIR/EBOOT.BIN"), 2);
        write(extracted.resolve("jp/PSP_GAME/USRDIR/snd.cpk"), 3);
    }

    private static void write(Path file, int marker) throws IOException {
        Files.createDirectories(file.getParent());
        Files.write(file, new byte[]{(byte) marker});
    }
}
