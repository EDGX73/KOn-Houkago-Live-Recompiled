package com.edgx73.konrecompiled;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class SaveArchiveTest {
    private static void check(boolean value, String message) {
        if (!value) throw new AssertionError(message);
    }

    private static byte[] archive(String... names) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            for (String name : names) {
                zip.putNextEntry(new ZipEntry(name));
                if (!name.endsWith("/")) zip.write(new byte[]{8, 9});
                zip.closeEntry();
            }
        }
        return bytes.toByteArray();
    }

    private static SaveArchive.ImportResult restore(Path root, Path cache, byte[] bytes) throws IOException {
        return SaveArchive.importFrom(root.toFile(), cache.toFile(), new ByteArrayInputStream(bytes));
    }

    public static void main(String[] args) throws Exception {
        Path files = Files.createTempDirectory("kon-save-test");
        Path root = Files.createDirectory(files.resolve("root"));
        Path cache = Files.createDirectory(files.resolve("cache"));
        Path data = root.resolve("userdata/ms0/PSP/SAVEDATA/test.konpc");
        Path ini = root.resolve("config/settings.ini");
        Path other = files.resolve("config/settings.ini");
        Files.createDirectories(data.getParent());
        Files.createDirectories(ini.getParent());
        Files.createDirectories(other.getParent());
        Files.writeString(data, "save");
        Files.writeString(ini, "language=ja");
        Files.writeString(other, "unrelated");
        ByteArrayOutputStream exported = new ByteArrayOutputStream();
        try {
            SaveArchive.exportDocument(root.resolve("empty").toFile(), cache.toFile(), () -> {
                throw new AssertionError("opened destination for empty backup");
            });
            throw new AssertionError("empty export accepted");
        } catch (IOException expected) {
            check(exported.size() == 0, "existing document changed");
        }
        check(SaveArchive.exportDocument(root.toFile(), cache.toFile(), () -> exported) == 2, "wrong game root");
        byte[] zip = exported.toByteArray();
        byte[] damaged = zip.clone();
        for (int i = 0; i < damaged.length - 20; i++) {
            if (damaged[i] == 80 && damaged[i + 1] == 75 && damaged[i + 2] == 1 && damaged[i + 3] == 2) {
                damaged[i + 16] ^= 1; // central directory CRC
                break;
            }
        }
        for (byte[] bad : new byte[][]{new byte[0], archive("config/"), archive("userdata"),
                archive("config/settings.ini", "other/keep"), archive("userdata/../keep"),
                archive("config/a", "config\\a"), Arrays.copyOf(zip, zip.length - 10), damaged}) {
            try {
                restore(root, cache, bad);
                throw new AssertionError("invalid backup accepted");
            } catch (IOException expected) {
                check(Files.readString(data).equals("save") && Files.readString(ini).equals("language=ja"),
                        "live files changed during validation");
                check(!Files.exists(root.resolve(".save-import")), "staging left behind");
            }
        }
        Files.writeString(ini, "language=en");
        Files.writeString(data, "newer");
        SaveArchive.ImportResult result = restore(root, cache, zip);
        check(result.files == 2 && Files.readString(data).equals("save")
                && Files.readString(ini).equals("language=ja"), "round trip");
        restore(root, cache, Files.readAllBytes(result.backup.toPath()));
        check(Files.readString(data).equals("newer") && Files.readString(ini).equals("language=en"),
                "safety backup incomplete");
        restore(root, cache, archive("config/controls.ini"));
        check(!Files.exists(ini) && Files.readString(data).equals("newer"), "partial restore deleted saves");
        check(Files.readString(other).equals("unrelated"), "unrelated files changed");

        // Simulate process death after the first directory was swapped.
        Path pending = root.resolve(".save-import");
        Files.createDirectory(pending);
        Files.writeString(pending.resolve("private"), "keep");
        try {
            SaveArchive.recover(root.toFile());
            throw new AssertionError("unrecognized directory accepted");
        } catch (IOException expected) {
            check(Files.readString(pending.resolve("private")).equals("keep"), "unknown files removed");
        }
        Files.delete(pending.resolve("private"));
        Files.delete(pending);
        new InstallTransaction(root.toFile(), ".save-import", "userdata", "config").staging();
        Files.createDirectories(pending.resolve("old"));
        Files.move(root.resolve("userdata"), pending.resolve("old/userdata"));
        Files.createDirectories(data.getParent());
        Files.writeString(data, "not committed");
        SaveArchive.recover(root.toFile());
        check(Files.readString(data).equals("newer"), "interrupted import was not rolled back");
        // Force a real filesystem failure after a successful first replacement.
        Files.writeString(root.resolve("blocked"), "preserve");
        try (InstallTransaction tx = new InstallTransaction(root.toFile(), ".test-swap",
                "userdata", "blocked/file")) {
            Files.createDirectories(tx.staging().resolve("userdata"));
            Files.createDirectories(tx.staging().resolve("blocked"));
            Files.writeString(tx.staging().resolve("blocked/file"), "bad");
            tx.commit();
            throw new AssertionError("second replacement should have failed");
        } catch (IOException expected) {
            check(Files.readString(data).equals("newer"), "first replacement lost on rollback");
            check(Files.readString(root.resolve("blocked")).equals("preserve"), "unrelated target changed");
        }
        System.out.println("PASS SaveArchive: export, restore, CRC, partial backups, interruption and rollback");
    }
}
