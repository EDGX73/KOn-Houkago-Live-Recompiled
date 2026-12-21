package com.edgx73.konrecompiled;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.List;
import java.util.zip.CRC32;

public final class SaveUnlockTest {
    private static final int UNLOCK_BASE = 2108;
    private static final String GOLDEN_INPUT_SHA256 =
            "58e5d3f8fbaeda947f6996c6604f6229dfaffedc6192f9ce5aaaab3545be0dee";
    private static final String GOLDEN_OUTPUT_SHA256 =
            "a32f15e4b27c865cbb60ef72d56cb5c2f704e728c39222c024d686c5b71a499f";
    private static final String SELECT_OUTPUT_SHA256 =
            "3b028708366ffd468b59d265ad48790cd2037f260cb23eefef94b342a833babb";

    private interface IOCall {
        void run() throws Exception;
    }

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void rejects(IOCall call, String message) {
        try {
            call.run();
        } catch (IOException expected) {
            return;
        } catch (Exception other) {
            throw new AssertionError(message + " (" + other + ")", other);
        }
        throw new AssertionError(message);
    }

    private static void putU32(byte[] bytes, int offset, int value) {
        bytes[offset] = (byte) value;
        bytes[offset + 1] = (byte) (value >>> 8);
        bytes[offset + 2] = (byte) (value >>> 16);
        bytes[offset + 3] = (byte) (value >>> 24);
    }

    private static void writeU32(ByteArrayOutputStream out, int value) {
        out.write(value & 0xFF);
        out.write((value >>> 8) & 0xFF);
        out.write((value >>> 16) & 0xFF);
        out.write((value >>> 24) & 0xFF);
    }

    private static byte[] makeBlock(int flags, int seed) {
        byte[] block = new byte[SaveUnlock.SLOT_SIZE];
        putU32(block, 0, flags);
        putU32(block, 4 + 20 + 4, 12345 + seed);
        for (int n = 0; n < 8; n++) block[0x22F0 + n] = (byte) (n + 1);
        block[0x2700] = 0x72;
        block[0x2701] = 0x7F;
        block[0x2702] = (byte) 0xEB;
        block[0x2703] = 0x3F;
        for (int n = 0; n < 12; n++) block[2200 + n] = (byte) (0x40 + seed);
        return block;
    }

    private static byte[] makeSection0(byte[][] blocks) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] header = {0x4E, 0x4F, 0x4B, 0x50, 0x00, 0x00, 0x0A, 0x00,
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        out.write(header, 0, header.length);
        for (byte[] block : blocks) {
            check(block.length == SaveUnlock.SLOT_SIZE, "Synthetic block size");
            out.write(block, 0, block.length);
        }
        return out.toByteArray();
    }

    private static byte[] encodeContainer(String game, String slot, String file, byte[][] blocks,
                                          byte[] section0) throws IOException {
        byte[][] sections = {section0, "icon0".getBytes(StandardCharsets.US_ASCII),
                "pic1".getBytes(StandardCharsets.US_ASCII), "snd0".getBytes(StandardCharsets.US_ASCII),
                "extra".getBytes(StandardCharsets.US_ASCII)};
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        putName(body, game, 13);
        putName(body, slot, 20);
        putName(body, file, 13);
        for (byte[] section : sections) writeU32(body, section.length);
        byte[] metadata = new byte[1284];
        Arrays.fill(metadata, (byte) 0x11);
        body.write(metadata, 0, metadata.length);
        for (int i = 0; i < 16; i++) body.write(i);
        writeU32(body, 7);
        for (byte[] section : sections) body.write(section, 0, section.length);
        byte[] bodyBytes = body.toByteArray();
        CRC32 crc = new CRC32();
        crc.update(bodyBytes);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write("KONPCSV1".getBytes(StandardCharsets.US_ASCII), 0, 8);
        writeU32(out, 1);
        writeU32(out, bodyBytes.length);
        writeU32(out, (int) crc.getValue());
        out.write(bodyBytes, 0, bodyBytes.length);
        return out.toByteArray();
    }

    private static void putName(ByteArrayOutputStream out, String value, int limit) {
        for (int i = 0; i < value.length(); i++) out.write(value.charAt(i));
        for (int i = value.length(); i < limit; i++) out.write(0);
    }

    private static byte[] container(byte[][] blocks) throws IOException {
        return encodeContainer(SaveUnlock.EXPECTED_GAME, SaveUnlock.EXPECTED_SLOT,
                SaveUnlock.EXPECTED_FILE, blocks, makeSection0(blocks));
    }

    private static String sha256(byte[] data) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        byte[] hash = digest.digest(data);
        StringBuilder hex = new StringBuilder();
        for (byte b : hash) hex.append(String.format("%02x", b & 0xFF));
        return hex.toString();
    }

    private static byte[] goldenInput() throws IOException {
        byte[] first = makeBlock(0x0C, 0);
        putU32(first, UNLOCK_BASE + 196, 1 | (1 << 4) | (1 << 8));
        byte[] second = makeBlock(0x09, 1);
        putU32(second, UNLOCK_BASE + 24, 0x0007FFFF);
        byte[] third = makeBlock(0x0A, 2);
        putU32(third, UNLOCK_BASE + 232, 0xFFFFFFFF);
        return container(new byte[][]{first, second, third});
    }

    private static FileResultHolder unlockFile(File save, File backupRoot, String stamp) throws IOException {
        SaveUnlock.FileResult result = SaveUnlock.unlockFile(save, backupRoot, stamp);
        return new FileResultHolder(result);
    }

    private static final class FileResultHolder {
        final SaveUnlock.FileResult result;

        FileResultHolder(SaveUnlock.FileResult result) {
            this.result = result;
        }
    }

    public static void main(String[] args) throws Exception {
        byte[] raw = goldenInput();
        check(sha256(raw).equals(GOLDEN_INPUT_SHA256), "Synthetic input differs from Python vector");
        SaveUnlock.Outcome outcome = SaveUnlock.transform(raw);
        check(outcome.modified, "Used slot must report modified");
        check(sha256(outcome.encoded).equals(GOLDEN_OUTPUT_SHA256),
                "Java and Python unlocked bytes differ");
        check(outcome.slots.size() == 3, "Three slot reports");
        SaveUnlock.SlotReport slot1 = outcome.slots.get(0);
        check(slot1.slot == 1 && slot1.flags == 0x0C && slot1.used && slot1.modified,
                "Slot 1 report");
        check(slot1.markersBefore == 2 && slot1.markersAfter == 924,
                "Slot 1 marker counts");
        check(slot1.percentBefore == 0 && slot1.percentAfter == 100,
                "Slot 1 percentages");
        check(outcome.slots.get(1).slot == 2 && !outcome.slots.get(1).used
                && !outcome.slots.get(1).modified, "Slot 2 empty report");
        check(outcome.slots.get(2).slot == 3 && !outcome.slots.get(2).used
                && !outcome.slots.get(2).modified, "Slot 3 empty report");

        // Idempotence.
        SaveUnlock.Outcome twice = SaveUnlock.transform(outcome.encoded);
        check(!twice.modified, "Second pass must not modify");
        check(Arrays.equals(twice.encoded, outcome.encoded), "Second pass changed bytes");
        check(twice.slots.get(0).markersBefore == 924 && twice.slots.get(0).markersAfter == 924
                && twice.slots.get(0).percentBefore == 100 && twice.slots.get(0).percentAfter == 100,
                "Second pass report");

        // Inspect reports 100 % and the preserved baseline.
        List<SaveUnlock.SlotReport> inspected = SaveUnlock.inspect(outcome.encoded);
        check(inspected.size() == 3 && inspected.get(0).used
                && inspected.get(0).markersAfter == 924 && inspected.get(0).percentAfter == 100,
                "Inspect unlocked slot");
        check(inspected.get(0).baselinePercent > 1.8398f
                && inspected.get(0).baselinePercent < 1.8399f, "Baseline float preserved");
        check(!inspected.get(1).used && !inspected.get(2).used, "Inspect empty slots");

        // Resolved bytes outside counted marker words and unused slots.
        // Decode output manually and check slot 1 reserved bit stays set, empty
        // slots untouched, and other sections preserved.
        check(outcome.encoded.length == raw.length, "Container length changed");
        byte[] originalSection0 = Arrays.copyOfRange(raw, 20 + 1370, 20 + 1370 + 29992);
        byte[] newSection0 = Arrays.copyOfRange(outcome.encoded, 20 + 1370, 20 + 1370 + 29992);
        check(originalSection0.length == 29992, "Section 0 size");
        boolean[] markerBytes = new boolean[29992];
        int[] offsets = {0, 4, 8, 12, 16, 24, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80,
                132, 136, 140, 144, 148, 152, 156, 160, 164, 168, 172, 176, 180, 184, 188, 192, 196,
                200, 204, 208, 212, 232, 236};
        for (int offset : offsets) {
            int absolute = 16 + UNLOCK_BASE + offset;
            for (int n = 0; n < 4; n++) markerBytes[absolute + n] = true;
        }
        for (int i = 0; i < 29992; i++) {
            if (i >= 16 + SaveUnlock.SLOT_SIZE) {
                check(originalSection0[i] == newSection0[i], "Unused slot bytes changed");
            } else if (i >= 16 && !markerBytes[i]) {
                check(originalSection0[i] == newSection0[i], "Byte outside marker words changed");
            }
        }
        int reserved = (newSection0[16 + UNLOCK_BASE + 196] & 0xFF)
                | ((newSection0[16 + UNLOCK_BASE + 196 + 1] & 0xFF) << 8)
                | ((newSection0[16 + UNLOCK_BASE + 196 + 2] & 0xFF) << 16)
                | ((newSection0[16 + UNLOCK_BASE + 196 + 3] & 0xFF) << 24);
        check(reserved == 0x1F9, "Reserved bit inside marker word was not preserved");
        check(SaveUnlock.markerCount(Arrays.copyOfRange(newSection0, 16, 16 + SaveUnlock.SLOT_SIZE))
                == 924, "Slot 1 marker count after unlock");
        check(SaveUnlock.displayedPercent(Arrays.copyOfRange(newSection0, 16, 16 + SaveUnlock.SLOT_SIZE))
                == 100, "Slot 1 displayed percent after unlock");
        byte[] originalMetadata = Arrays.copyOfRange(raw, 20 + 13 + 20 + 13 + 20, 20 + 66 + 1284);
        byte[] newMetadata = Arrays.copyOfRange(outcome.encoded, 20 + 66, 20 + 66 + 1284);
        check(Arrays.equals(originalMetadata, newMetadata), "Metadata changed");
        byte[] originalKey = Arrays.copyOfRange(raw, 20 + 66 + 1284, 20 + 66 + 1284 + 16);
        byte[] newKey = Arrays.copyOfRange(outcome.encoded, 20 + 66 + 1284, 20 + 66 + 1284 + 16);
        check(Arrays.equals(originalKey, newKey), "Key changed");
        byte[] originalTail = Arrays.copyOfRange(raw, 20 + 1370 + 29992, raw.length);
        byte[] newTail = Arrays.copyOfRange(outcome.encoded, 20 + 1370 + 29992, outcome.encoded.length);
        check(Arrays.equals(originalTail, newTail), "Other sections changed");

        // Slot selection vector.
        byte[][] selectBlocks = {makeBlock(0x0C, 0), makeBlock(0x0D, 1), makeBlock(0x0E, 2)};
        byte[] selectRaw = container(selectBlocks);
        SaveUnlock.Outcome selected = SaveUnlock.transform(selectRaw, 2);
        check(sha256(selected.encoded).equals(SELECT_OUTPUT_SHA256),
                "Selected-slot bytes differ from Python");
        check(!selected.slots.get(0).modified && selected.slots.get(1).modified
                && !selected.slots.get(2).modified, "Slot selection report");
        byte[] selectedSection = Arrays.copyOfRange(selected.encoded, 20 + 1370, 20 + 1370 + 29992);
        check(SaveUnlock.markerCount(Arrays.copyOfRange(selectedSection, 16, 16 + SaveUnlock.SLOT_SIZE)) == 0,
                "Slot 1 changed despite selection");
        check(SaveUnlock.markerCount(Arrays.copyOfRange(selectedSection, 16 + SaveUnlock.SLOT_SIZE,
                16 + 2 * SaveUnlock.SLOT_SIZE)) == 924, "Slot 2 not unlocked");
        check(SaveUnlock.markerCount(Arrays.copyOfRange(selectedSection, 16 + 2 * SaveUnlock.SLOT_SIZE,
                16 + 3 * SaveUnlock.SLOT_SIZE)) == 0, "Slot 3 changed despite selection");

        // Rejections.
        byte[] bad = raw.clone();
        bad[0] = 'X';
        final byte[] badMagic = bad;
        rejects(() -> SaveUnlock.transform(badMagic), "Bad magic accepted");
        bad = raw.clone();
        bad[bad.length - 1] ^= 1;
        final byte[] badCrc = bad;
        rejects(() -> SaveUnlock.transform(badCrc), "Bad CRC accepted");
        bad = raw.clone();
        putU32(bad, 8, 2);
        final byte[] badVersion = bad;
        rejects(() -> SaveUnlock.transform(badVersion), "Bad version accepted");
        bad = raw.clone();
        bad[20 + 12] = 1; // Non-zero padding after the game name.
        CRC32 nameCrc = new CRC32();
        nameCrc.update(bad, 20, bad.length - 20);
        putU32(bad, 16, (int) nameCrc.getValue());
        final byte[] badName = bad;
        rejects(() -> SaveUnlock.transform(badName), "Trailing name bytes accepted");
        final byte[] truncated = Arrays.copyOf(raw, raw.length - 1);
        rejects(() -> SaveUnlock.transform(truncated), "Truncated accepted");
        byte[][] goldenBlocks = new byte[3][];
        goldenBlocks[0] = makeBlock(0x0C, 0);
        putU32(goldenBlocks[0], UNLOCK_BASE + 196, 0x111);
        goldenBlocks[1] = makeBlock(0x09, 1);
        putU32(goldenBlocks[1], UNLOCK_BASE + 24, 0x0007FFFF);
        goldenBlocks[2] = makeBlock(0x0A, 2);
        putU32(goldenBlocks[2], UNLOCK_BASE + 232, 0xFFFFFFFF);
        byte[] wrongGame = encodeContainer("ULJM00000", SaveUnlock.EXPECTED_SLOT,
                SaveUnlock.EXPECTED_FILE, goldenBlocks, makeSection0(goldenBlocks));
        rejects(() -> SaveUnlock.transform(wrongGame), "Wrong game identity accepted");
        byte[] wrongSlot = encodeContainer(SaveUnlock.EXPECTED_GAME, "SYSTEM01",
                SaveUnlock.EXPECTED_FILE, goldenBlocks, makeSection0(goldenBlocks));
        rejects(() -> SaveUnlock.transform(wrongSlot), "Wrong slot identity accepted");
        byte[] badHeader = makeSection0(goldenBlocks);
        badHeader[0] ^= 1;
        byte[] unknownHeader = encodeContainer(SaveUnlock.EXPECTED_GAME, SaveUnlock.EXPECTED_SLOT,
                SaveUnlock.EXPECTED_FILE, goldenBlocks, badHeader);
        rejects(() -> SaveUnlock.transform(unknownHeader), "Unknown section header accepted");
        byte[] badSection = Arrays.copyOf(makeSection0(goldenBlocks), 29992 - 1);
        byte[] unknownSize = encodeContainer(SaveUnlock.EXPECTED_GAME, SaveUnlock.EXPECTED_SLOT,
                SaveUnlock.EXPECTED_FILE, goldenBlocks, badSection);
        rejects(() -> SaveUnlock.transform(unknownSize), "Unknown section size accepted");

        rejects(() -> SaveUnlock.transform(flagsContainer(0x0D)), "Mismatched slot id accepted");
        rejects(() -> SaveUnlock.transform(flagsContainer(0x04)), "Missing fixed bit accepted");
        rejects(() -> SaveUnlock.transform(flagsContainer(0x1C)), "Unknown high flag bit accepted");

        byte[][] emptyBlocks = {makeBlock(0x08, 0), makeBlock(0x09, 1), makeBlock(0x0A, 2)};
        byte[] emptyRaw = container(emptyBlocks);
        boolean noUsed = false;
        try {
            SaveUnlock.transform(emptyRaw);
        } catch (SaveUnlock.NoUsedSlotException expected) {
            noUsed = true;
        }
        check(noUsed, "Empty save accepted or wrong exception");

        // File workflow: backup before write, atomic replacement, idempotence,
        // missing save and damaged file protection.
        Path temp = Files.createTempDirectory("kon-unlock-test");
        try {
            File backupRoot = new File(temp.toFile(), "userdata/backups");
            File save = new File(temp.toFile(), "userdata/ms0/PSP/SAVEDATA/ULJM05709SYSTEM00/SYSTEM.DAT.konpc");
            Files.createDirectories(save.getParentFile().toPath());
            Files.write(save.toPath(), raw);
            SaveUnlock.FileResult result = SaveUnlock.unlockFile(save, backupRoot, "20261220-120000");
            check(result.modified && result.backup != null && result.backup.isFile(), "Backup missing");
            check(result.backup.getParentFile().getName().equals("unlock-20261220-120000"),
                    "Backup folder name");
            check(Arrays.equals(Files.readAllBytes(result.backup.toPath()), raw),
                    "Backup does not match original bytes");
            check(Arrays.equals(Files.readAllBytes(save.toPath()), outcome.encoded),
                    "Save does not match unlocked bytes");
            FileResultHolder again = unlockFile(save, backupRoot, "20261220-120000");
            check(!again.result.modified && again.result.backup == null, "Second unlock wrote again");
            check(Arrays.equals(Files.readAllBytes(save.toPath()), outcome.encoded),
                    "Second unlock changed save");

            // Same stamp with an existing backup gets a unique folder.
            Files.write(save.toPath(), raw);
            SaveUnlock.FileResult second = SaveUnlock.unlockFile(save, backupRoot, "20261220-120000");
            check(second.backup.getParentFile().getName().equals("unlock-20261220-120000-2"),
                    "Backup folder collision not avoided");

            File missing = new File(temp.toFile(), "missing/SYSTEM.DAT.konpc");
            boolean missingError = false;
            try {
                SaveUnlock.prepare(missing);
            } catch (SaveUnlock.MissingSaveException expected) {
                missingError = true;
            }
            check(missingError, "Missing save did not raise MissingSaveException");

            File emptyFile = new File(temp.toFile(), "empty.konpc");
            Files.write(emptyFile.toPath(), emptyRaw);
            boolean emptyError = false;
            try {
                SaveUnlock.prepare(emptyFile);
            } catch (SaveUnlock.NoUsedSlotException expected) {
                emptyError = true;
            }
            check(emptyError, "Empty save did not raise NoUsedSlotException");

            File damaged = new File(temp.toFile(), "damaged.konpc");
            byte[] damagedBytes = {1, 2, 3, 4};
            Files.write(damaged.toPath(), damagedBytes);
            rejects(() -> SaveUnlock.unlockFile(damaged, backupRoot, "20261220-120001"),
                    "Damaged save accepted");
            check(Arrays.equals(Files.readAllBytes(damaged.toPath()), damagedBytes),
                    "Damaged save modified");
        } finally {
            deleteTree(temp);
        }

        System.out.println("PASS SaveUnlock: 924 markers/100%, exact masks, idempotence, slot selection, "
                + "rejections, backup-before-write, atomic replacement and Python golden vectors");
    }

    private static byte[] flagsContainer(int slot1Flags) throws IOException {
        byte[][] blocks = {makeBlock(slot1Flags, 0), makeBlock(0x09, 1), makeBlock(0x0A, 2)};
        return container(blocks);
    }

    private static void deleteTree(Path root) throws IOException {
        if (Files.notExists(root)) return;
        Files.walk(root).sorted(java.util.Comparator.reverseOrder()).forEach(path -> {
            try {
                Files.deleteIfExists(path);
            } catch (IOException ignored) {
            }
        });
    }
}
