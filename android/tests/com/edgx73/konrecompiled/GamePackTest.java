package com.edgx73.konrecompiled;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class GamePackTest {
    public static void main(String[] args) throws IOException {
        Path root = Files.createTempDirectory("kon-pack-test");
        Path module = root.resolve("modules/libkon_game.so");
        Path elf = root.resolve("analysis/executables/pkon.elf");
        Path metadata = root.resolve("modules/libkon_game.json");
        Files.createDirectories(module.getParent());
        Files.createDirectories(elf.getParent());
        GamePack.installBundled(root.toFile(), name -> {
            throw new java.io.FileNotFoundException(name);
        }, "arm64-v8a");
        try {
            GamePack.installBundled(root.toFile(), name -> new ByteArrayInputStream(new byte[8]), "arm64-v8a");
            throw new AssertionError("invalid embedded executable installed");
        } catch (IOException expected) {
            if (Files.exists(elf) || Files.exists(module)) throw new AssertionError("partial installation");
        }
        Files.writeString(module, "old module");
        Files.writeString(elf, "old executable");
        Files.writeString(metadata, "old metadata");
        byte[] sample = new byte[1 << 20];
        sample[0] = 127; sample[1] = 'E'; sample[2] = 'L'; sample[3] = 'F';
        sample[4] = 2; sample[5] = 1; sample[18] = (byte) 0xb7;
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            for (String name : new String[]{"libkon_game.so", "pkon.elf"}) {
                zip.putNextEntry(new ZipEntry(name));
                zip.write(sample);
            }
        }
        for (String abi : new String[]{"arm64-v8a", "x86_64"}) {
            try {
                GamePack.importFrom(new ByteArrayInputStream(bytes.toByteArray()), root.toFile(), abi);
                throw new AssertionError("invalid game pack installed");
            } catch (IOException expected) {
                if (!Files.readString(module).equals("old module") || !Files.readString(elf).equals("old executable")
                        || !Files.readString(metadata).equals("old metadata")
                        || Files.exists(root.resolve(".game-import"))) throw new AssertionError("old game changed");
            }
        }
        if (args.length == 2) {
            try (InputStream input = Files.newInputStream(Path.of(args[0]))) {
                if (GamePack.importFrom(input, root.toFile(), args[1]) != 2 || Files.exists(metadata)
                        || !GamePack.matchesAbi(module.toFile(), args[1])
                        || !GamePack.ELF_SHA256.equals(TuCache.sha256(elf.toFile()))) {
                    throw new AssertionError("local pack did not install");
                }
            }
            Path built = Files.copy(module, root.resolve("linked.so"));
            GamePack.installBuilt(root.toFile(), built.toFile(), args[1], "new metadata");
            if (Files.exists(built) || !Files.readString(metadata).equals("new metadata")
                    || !GamePack.matchesAbi(module.toFile(), args[1])) {
                throw new AssertionError("built module and metadata not installed together");
            }
        }
        System.out.println("PASS GamePack: wrong ABI, invalid executable, previous installation preserved");
    }
}
