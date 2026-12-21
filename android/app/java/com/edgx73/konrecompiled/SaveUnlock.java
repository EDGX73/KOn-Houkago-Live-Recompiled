package com.edgx73.konrecompiled;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.AtomicMoveNotSupportedException;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.zip.CRC32;

/**
 * Unlock every marker counted by the game's clear-rate screen (924 bits in the
 * three fixed 9,992-byte slots of SYSTEM.DAT.konpc). Mirrors tools/unlock_save.py
 * and src/native_save_unlock.hpp exactly: documented KONPCSV1 container only,
 * strict slot flag validation, only used slots' counted marker words change,
 * CRC32 recalculated, idempotent, backup before writing and atomic replacement.
 */
final class SaveUnlock {
    static final String EXPECTED_GAME = "ULJM05709";
    static final String EXPECTED_SLOT = "SYSTEM00";
    static final String EXPECTED_FILE = "SYSTEM.DAT";
    static final int MARKER_TOTAL = 924;
    static final int SLOT_SIZE = 9992;

    private static final byte[] MAGIC = {'K', 'O', 'N', 'P', 'C', 'S', 'V', '1'};
    private static final int VERSION = 1;
    private static final int BODY_PREFIX_SIZE = 13 + 20 + 13 + 5 * 4 + 1284 + 16 + 4;
    private static final byte[] SECTION0_HEADER = {
            0x4E, 0x4F, 0x4B, 0x50, 0x00, 0x00, 0x0A, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    private static final int SLOT_COUNT = 3;
    private static final int SECTION0_SIZE = 16 + SLOT_COUNT * SLOT_SIZE;
    private static final int UNLOCK_BASE = 2108;
    private static final int BASELINE_FLOAT_OFFSET = 9984;
    private static final int MAX_SECTION = 16 * 1024 * 1024;
    private static final int MAX_FILE = 5 * MAX_SECTION + 2048;

    private static final int[] MARKER_OFFSETS = {
            0, 4, 8, 12, 16, 24, 32, 36, 40, 44, 48, 52, 56, 60, 64, 68, 72, 76, 80,
            132, 136, 140, 144, 148, 152, 156, 160, 164,
            168, 172, 176, 180, 184, 188, 192, 196,
            200, 204, 208, 212, 232, 236};
    private static final int[] MARKER_MASKS = {
            0xFFFFFFFF, 0xFFFFFFFF, 0x000000FF, 0x0007FFFF, 0x0007FFFF,
            0x0007FFFF, 0x0002FFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
            0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
            0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x000001FF,
            0xF9FFE7FF, 0xFF9FFE7F, 0xE00003E7, 0x0FFFFFFF,
            0x003FFFFF, 0x001FFFFF, 0x001FFFFF, 0x001FFFFF, 0x001FFFFF,
            0x0000000F, 0x0000000F, 0x0000000F, 0x0000000F, 0x0000000F,
            0xC7FFFFFF, 0x00100FF1, 0x000001F8,
            0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x0000001F,
            0xFFFFFFFF, 0x0003FFFF};

    private SaveUnlock() {}

    static final class MissingSaveException extends IOException {
        MissingSaveException(String message) {
            super(message);
        }
    }

    static final class NoUsedSlotException extends IOException {
        NoUsedSlotException(String message) {
            super(message);
        }
    }

    static final class SlotReport {
        final int slot;
        final int flags;
        final boolean used;
        final boolean modified;
        final int markersBefore;
        final int markersAfter;
        final int percentBefore;
        final int percentAfter;
        final float baselinePercent;

        SlotReport(int slot, int flags, boolean used, boolean modified, int markersBefore,
                   int markersAfter, int percentBefore, int percentAfter, float baselinePercent) {
            this.slot = slot;
            this.flags = flags;
            this.used = used;
            this.modified = modified;
            this.markersBefore = markersBefore;
            this.markersAfter = markersAfter;
            this.percentBefore = percentBefore;
            this.percentAfter = percentAfter;
            this.baselinePercent = baselinePercent;
        }
    }

    static final class Outcome {
        final byte[] encoded;
        final List<SlotReport> slots;
        final boolean modified;

        Outcome(byte[] encoded, List<SlotReport> slots, boolean modified) {
            this.encoded = encoded;
            this.slots = slots;
            this.modified = modified;
        }
    }

    static final class Prepared {
        final File saveFile;
        final byte[] original;
        final Outcome outcome;

        Prepared(File saveFile, byte[] original, Outcome outcome) {
            this.saveFile = saveFile;
            this.original = original;
            this.outcome = outcome;
        }
    }

    static final class FileResult {
        final boolean modified;
        final List<SlotReport> slots;
        final File backup;

        FileResult(boolean modified, List<SlotReport> slots, File backup) {
            this.modified = modified;
            this.slots = slots;
            this.backup = backup;
        }
    }

    private static final class Container {
        final String game;
        final String slot;
        final String file;
        final byte[] metadata;
        final byte[] key;
        final int secureVersion;
        final byte[][] sections;

        Container(String game, String slot, String file, byte[] metadata, byte[] key,
                  int secureVersion, byte[][] sections) {
            this.game = game;
            this.slot = slot;
            this.file = file;
            this.metadata = metadata;
            this.key = key;
            this.secureVersion = secureVersion;
            this.sections = sections;
        }

        byte[] encode() throws IOException {
            if (metadata.length != 1284 || key.length != 16)
                throw new IOException("Invalid container metadata length");
            if (sections.length != 5) throw new IOException("Invalid section count");
            for (byte[] section : sections) {
                if (section.length > MAX_SECTION) throw new IOException("PC save section exceeds bounds");
            }
            ByteArrayOutputStream body = new ByteArrayOutputStream();
            putName(body, game, 13);
            putName(body, slot, 20);
            putName(body, file, 13);
            for (byte[] section : sections) putU32(body, section.length);
            body.write(metadata, 0, metadata.length);
            body.write(key, 0, key.length);
            putU32(body, secureVersion);
            if (body.size() != BODY_PREFIX_SIZE) throw new IOException("Unexpected container prefix size");
            for (byte[] section : sections) body.write(section, 0, section.length);
            byte[] bodyBytes = body.toByteArray();
            ByteArrayOutputStream result = new ByteArrayOutputStream(20 + bodyBytes.length);
            result.write(MAGIC, 0, MAGIC.length);
            putU32(result, VERSION);
            putU32(result, bodyBytes.length);
            putU32(result, crc32(bodyBytes));
            result.write(bodyBytes, 0, bodyBytes.length);
            return result.toByteArray();
        }

        static Container decode(byte[] data) throws IOException {
            if (data.length < 20 || !hasMagic(data)) throw new IOException("Not a KONPCSV1 save container");
            int version = readU32(data, 8);
            int bodySize = readU32(data, 12);
            int storedCrc = readU32(data, 16);
            if (version != VERSION) throw new IOException("Unsupported PC save version " + version);
            int bodyLength = data.length - 20;
            if (bodySize != bodyLength) throw new IOException("PC save length mismatch");
            byte[] body = Arrays.copyOfRange(data, 20, data.length);
            if (crc32(body) != storedCrc) throw new IOException("PC save checksum mismatch");
            if (body.length < BODY_PREFIX_SIZE) throw new IOException("Truncated PC save body");
            int cursor = 0;
            String game = decodeName(body, cursor, 13, "game");
            cursor += 13;
            String slot = decodeName(body, cursor, 20, "slot");
            cursor += 20;
            String file = decodeName(body, cursor, 13, "file");
            cursor += 13;
            int[] sizes = new int[5];
            for (int i = 0; i < 5; i++) {
                sizes[i] = readU32(body, cursor + 4 * i);
                if (sizes[i] < 0 || sizes[i] > MAX_SECTION)
                    throw new IOException("PC save section exceeds bounds");
            }
            cursor += 20;
            byte[] metadata = Arrays.copyOfRange(body, cursor, cursor + 1284);
            cursor += 1284;
            byte[] key = Arrays.copyOfRange(body, cursor, cursor + 16);
            cursor += 16;
            int secureVersion = readU32(body, cursor);
            cursor += 4;
            if (cursor != BODY_PREFIX_SIZE) throw new IOException("Unexpected container prefix size");
            long total = 0;
            for (int size : sizes) total += size;
            if (total != body.length - cursor) throw new IOException("PC save section sizes do not fill body");
            byte[][] sections = new byte[5][];
            for (int i = 0; i < 5; i++) {
                if (cursor + sizes[i] > body.length) throw new IOException("Truncated PC save body");
                sections[i] = Arrays.copyOfRange(body, cursor, cursor + sizes[i]);
                cursor += sizes[i];
            }
            if (cursor != body.length) throw new IOException("Trailing bytes in PC save body");
            return new Container(game, slot, file, metadata, key, secureVersion, sections);
        }
    }

    private static final class SectionResult {
        final byte[] section;
        final List<SlotReport> report;

        SectionResult(byte[] section, List<SlotReport> report) {
            this.section = section;
            this.report = report;
        }
    }

    private static boolean hasMagic(byte[] data) {
        for (int i = 0; i < MAGIC.length; i++) {
            if (data[i] != MAGIC[i]) return false;
        }
        return true;
    }

    private static int readU32(byte[] data, int offset) {
        return (data[offset] & 0xFF)
                | ((data[offset + 1] & 0xFF) << 8)
                | ((data[offset + 2] & 0xFF) << 16)
                | ((data[offset + 3] & 0xFF) << 24);
    }

    private static void putU32(byte[] data, int offset, int value) {
        data[offset] = (byte) value;
        data[offset + 1] = (byte) (value >>> 8);
        data[offset + 2] = (byte) (value >>> 16);
        data[offset + 3] = (byte) (value >>> 24);
    }

    private static void putU32(ByteArrayOutputStream out, int value) {
        out.write(value & 0xFF);
        out.write((value >>> 8) & 0xFF);
        out.write((value >>> 16) & 0xFF);
        out.write((value >>> 24) & 0xFF);
    }

    private static int crc32(byte[] data) {
        CRC32 crc = new CRC32();
        crc.update(data, 0, data.length);
        return (int) crc.getValue();
    }

    private static void putName(ByteArrayOutputStream out, String value, int limit) throws IOException {
        if (value == null || value.isEmpty() || value.length() >= limit)
            throw new IOException("Invalid PC save identity length");
        for (int i = 0; i < value.length(); i++) {
            char c = value.charAt(i);
            if (c < 0x20 || c > 0x7E) throw new IOException("Invalid PC save identity characters");
        }
        byte[] raw = value.getBytes(StandardCharsets.US_ASCII);
        out.write(raw, 0, raw.length);
        for (int i = raw.length; i < limit; i++) out.write(0);
    }

    private static String decodeName(byte[] body, int offset, int limit, String label) throws IOException {
        int end = -1;
        for (int i = 0; i < limit; i++) {
            if (body[offset + i] == 0) {
                end = i;
                break;
            }
        }
        if (end <= 0) throw new IOException("Invalid PC save " + label);
        for (int i = end + 1; i < limit; i++) {
            if (body[offset + i] != 0) throw new IOException("Trailing bytes in PC save " + label);
        }
        for (int i = 0; i < end; i++) {
            int value = body[offset + i] & 0xFF;
            if (value < 0x20 || value > 0x7E) throw new IOException("Non-ASCII PC save " + label);
        }
        return new String(body, offset, end, StandardCharsets.US_ASCII);
    }

    private static void validateSection0(byte[] section0) throws IOException {
        if (section0.length != SECTION0_SIZE) {
            throw new IOException("Unsupported K-On save section 0 size " + section0.length
                    + "; expected " + SECTION0_SIZE);
        }
        for (int i = 0; i < SECTION0_HEADER.length; i++) {
            if (section0[i] != SECTION0_HEADER[i])
                throw new IOException("Unknown K-On save section 0 header");
        }
    }

    private static boolean[] slotState(byte[] section, int start, int index) throws IOException {
        int flags = readU32(section, start);
        if ((flags & ~0x0F) != 0) {
            throw new IOException(String.format(Locale.US,
                    "Unknown flag bits in save slot %d: 0x%08X", index + 1, flags));
        }
        if ((flags & 3) != index) {
            throw new IOException("Save slot " + (index + 1) + " has mismatched id " + (flags & 3));
        }
        if ((flags & 8) == 0) {
            throw new IOException("Save slot " + (index + 1) + " is missing the fixed flag bit");
        }
        return new boolean[]{(flags & 4) != 0, flags != 0};
    }

    private static int markerCountAt(byte[] data, int blockStart) throws IOException {
        if (blockStart < 0 || blockStart > data.length - SLOT_SIZE)
            throw new IOException("Invalid save slot size");
        int total = 0;
        for (int i = 0; i < MARKER_OFFSETS.length; i++) {
            int word = readU32(data, blockStart + UNLOCK_BASE + MARKER_OFFSETS[i]);
            total += Integer.bitCount(word & MARKER_MASKS[i]);
        }
        return total;
    }

    static int markerCount(byte[] block) throws IOException {
        if (block.length != SLOT_SIZE) throw new IOException("Invalid save slot size");
        return markerCountAt(block, 0);
    }

    private static float baselinePercentAt(byte[] data, int blockStart) throws IOException {
        if (blockStart < 0 || blockStart > data.length - SLOT_SIZE)
            throw new IOException("Invalid save slot size");
        return Float.intBitsToFloat(readU32(data, blockStart + BASELINE_FLOAT_OFFSET));
    }

    static float baselinePercent(byte[] block) throws IOException {
        if (block.length != SLOT_SIZE) throw new IOException("Invalid save slot size");
        return baselinePercentAt(block, 0);
    }

    private static int displayedPercentAt(byte[] data, int blockStart) throws IOException {
        int unlocked = markerCountAt(data, blockStart);
        double baseline = baselinePercentAt(data, blockStart);
        double total = MARKER_TOTAL;
        double remaining = 1.0 - baseline * 0.01;
        double value;
        if (remaining < 1.0 / total) {
            // The game clamps the denominator to 1.0 before dividing.
            double raw = unlocked - total * baseline * 0.01;
            value = raw * 100.0;
        } else {
            value = (unlocked - total * baseline * 0.01) / (total * remaining) * 100.0;
        }
        if (value < 0.0) value = 0.0;
        if (value > 100.0) value = 100.0;
        return (int) value;
    }

    static int displayedPercent(byte[] block) throws IOException {
        if (block.length != SLOT_SIZE) throw new IOException("Invalid save slot size");
        return displayedPercentAt(block, 0);
    }

    private static SectionResult unlockSection0(byte[] section0, int... slots) throws IOException {
        validateSection0(section0);
        boolean[] selected = {false, false, false};
        if (slots == null || slots.length == 0) {
            selected[0] = selected[1] = selected[2] = true;
        } else {
            for (int number : slots) {
                if (number < 1 || number > SLOT_COUNT)
                    throw new IOException("Slot number must be 1, 2 or 3");
                selected[number - 1] = true;
            }
        }
        byte[] out = section0.clone();
        List<SlotReport> report = new ArrayList<>();
        boolean anyUsed = false;
        for (int index = 0; index < SLOT_COUNT; index++) {
            int start = 16 + index * SLOT_SIZE;
            boolean[] state = slotState(section0, start, index);
            boolean used = state[0];
            int flags = readU32(section0, start);
            anyUsed = anyUsed || used;
            boolean modified = false;
            int before = 0;
            int after = 0;
            int percentBefore = 0;
            int percentAfter = 0;
            float baseline = 0.0f;
            if (used && selected[index]) {
                baseline = baselinePercentAt(section0, start);
                before = markerCountAt(section0, start);
                percentBefore = displayedPercentAt(section0, start);
                boolean changed = false;
                for (int i = 0; i < MARKER_OFFSETS.length; i++) {
                    int absolute = start + UNLOCK_BASE + MARKER_OFFSETS[i];
                    int word = readU32(out, absolute);
                    int newWord = word | MARKER_MASKS[i];
                    if (newWord != word) {
                        putU32(out, absolute, newWord);
                        changed = true;
                    }
                }
                after = markerCountAt(out, start);
                percentAfter = displayedPercentAt(out, start);
                modified = changed;
            }
            report.add(new SlotReport(index + 1, flags, used, modified, before, after,
                    percentBefore, percentAfter, baseline));
        }
        if (!anyUsed) throw new NoUsedSlotException("No used save slot found");
        return new SectionResult(out, report);
    }

    static Outcome transform(byte[] data) throws IOException {
        return transform(data, new int[0]);
    }

    static Outcome transform(byte[] data, int... slots) throws IOException {
        Container container = Container.decode(data);
        if (!EXPECTED_GAME.equals(container.game) || !EXPECTED_SLOT.equals(container.slot)
                || !EXPECTED_FILE.equals(container.file)) {
            throw new IOException("Unexpected save identity inside the PC container");
        }
        if (container.sections.length != 5) throw new IOException("Unsupported PC save section count");
        validateSection0(container.sections[0]);
        SectionResult result = unlockSection0(container.sections[0], slots);
        byte[][] sections = new byte[5][];
        for (int i = 0; i < 5; i++) sections[i] = container.sections[i];
        sections[0] = result.section;
        Container updated = new Container(container.game, container.slot, container.file,
                container.metadata, container.key, container.secureVersion, sections);
        byte[] encoded = updated.encode();
        boolean modified = false;
        for (SlotReport row : result.report) modified = modified || row.modified;
        return new Outcome(encoded, result.report, modified);
    }

    static List<SlotReport> inspect(byte[] data) throws IOException {
        Container container = Container.decode(data);
        if (!EXPECTED_GAME.equals(container.game) || !EXPECTED_SLOT.equals(container.slot)
                || !EXPECTED_FILE.equals(container.file)) {
            throw new IOException("Unexpected save identity inside the PC container");
        }
        if (container.sections.length != 5) throw new IOException("Unsupported PC save section count");
        validateSection0(container.sections[0]);
        byte[] section0 = container.sections[0];
        List<SlotReport> rows = new ArrayList<>();
        for (int index = 0; index < SLOT_COUNT; index++) {
            int start = 16 + index * SLOT_SIZE;
            boolean[] state = slotState(section0, start, index);
            int flags = readU32(section0, start);
            boolean used = state[0];
            if (used) {
                float baseline = baselinePercentAt(section0, start);
                int markers = markerCountAt(section0, start);
                int percent = displayedPercentAt(section0, start);
                rows.add(new SlotReport(index + 1, flags, true, false, markers, markers,
                        percent, percent, baseline));
            } else {
                rows.add(new SlotReport(index + 1, flags, false, false, 0, 0, 0, 0, 0.0f));
            }
        }
        return rows;
    }

    static Prepared prepare(File saveFile) throws IOException {
        if (saveFile == null || !saveFile.isFile()) throw new MissingSaveException("Save file not found");
        long size = saveFile.length();
        if (size < 0 || size > MAX_FILE) throw new IOException("Invalid native save size");
        byte[] original = Files.readAllBytes(saveFile.toPath());
        if (original.length > MAX_FILE) throw new IOException("Invalid native save size");
        Outcome outcome = transform(original);
        return new Prepared(saveFile, original, outcome);
    }

    static FileResult apply(Prepared prepared, File backupRoot, String stamp) throws IOException {
        if (prepared == null || prepared.outcome == null) throw new IOException("No prepared save");
        if (!prepared.outcome.modified) {
            return new FileResult(false, prepared.outcome.slots, null);
        }
        File backup = createBackup(prepared.saveFile, backupRoot, stamp, prepared.original);
        try {
            writeAtomically(prepared.saveFile.toPath(), prepared.outcome.encoded);
        } catch (IOException error) {
            throw new IOException("Could not write the unlocked save (backup: "
                    + backup.getAbsolutePath() + "): " + error.getMessage(), error);
        }
        return new FileResult(true, prepared.outcome.slots, backup);
    }

    static FileResult unlockFile(File saveFile, File backupRoot, String stamp) throws IOException {
        return apply(prepare(saveFile), backupRoot, stamp);
    }

    private static String sanitizeStamp(String stamp) {
        StringBuilder clean = new StringBuilder();
        if (stamp != null) {
            for (int i = 0; i < stamp.length(); i++) {
                char c = stamp.charAt(i);
                if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z')
                        || (c >= 'a' && c <= 'z') || c == '-' || c == '_') {
                    clean.append(c);
                }
            }
        }
        if (clean.length() == 0) clean.append("backup");
        return clean.toString();
    }

    private static File createBackup(File saveFile, File backupRoot, String stamp, byte[] original)
            throws IOException {
        if (backupRoot == null) throw new IOException("Missing backup folder");
        Files.createDirectories(backupRoot.toPath());
        String safeStamp = sanitizeStamp(stamp);
        File directory = null;
        for (int attempt = 0; attempt < 1000 && directory == null; attempt++) {
            File candidate = new File(backupRoot, "unlock-" + safeStamp
                    + (attempt == 0 ? "" : "-" + (attempt + 1)));
            try {
                Files.createDirectory(candidate.toPath());
                directory = candidate;
            } catch (FileAlreadyExistsException exists) {
                // Try the next suffix.
            }
        }
        if (directory == null) throw new IOException("Could not allocate a backup folder");
        File backup = new File(directory, saveFile.getName());
        boolean ok = false;
        try {
            try (FileChannel channel = FileChannel.open(backup.toPath(),
                    StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE)) {
                ByteBuffer buffer = ByteBuffer.wrap(original);
                while (buffer.hasRemaining()) channel.write(buffer);
                channel.force(true);
            }
            byte[] verify = Files.readAllBytes(backup.toPath());
            if (!Arrays.equals(original, verify)) throw new IOException("Backup verification failed");
            ok = true;
            return backup;
        } finally {
            if (!ok) {
                try {
                    Files.deleteIfExists(backup.toPath());
                } catch (IOException ignored) {
                }
                try {
                    Files.deleteIfExists(directory.toPath());
                } catch (IOException ignored) {
                }
            }
        }
    }

    private static void writeAtomically(Path destination, byte[] data) throws IOException {
        Path target = destination.toAbsolutePath();
        Path parent = target.getParent();
        if (parent != null) Files.createDirectories(parent);
        Path temporary = null;
        try {
            for (int attempt = 0; attempt < 1000 && temporary == null; attempt++) {
                Path candidate = target.resolveSibling(target.getFileName().toString()
                        + ".pending." + System.nanoTime() + "." + attempt);
                try (FileChannel channel = FileChannel.open(candidate,
                        StandardOpenOption.CREATE_NEW, StandardOpenOption.WRITE)) {
                    temporary = candidate;
                    ByteBuffer buffer = ByteBuffer.wrap(data);
                    while (buffer.hasRemaining()) channel.write(buffer);
                    channel.force(true);
                } catch (FileAlreadyExistsException exists) {
                    // Try another temporary name.
                }
            }
            if (temporary == null) throw new IOException("Could not create the temporary save file");
            try {
                Files.move(temporary, target, StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING);
            } catch (AtomicMoveNotSupportedException unsupported) {
                Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
            }
            temporary = null;
        } finally {
            if (temporary != null) {
                try {
                    Files.deleteIfExists(temporary);
                } catch (IOException ignored) {
                }
            }
        }
    }
}
