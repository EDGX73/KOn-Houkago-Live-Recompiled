package com.edgx73.konrecompiled;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Host-side tests for the tombstone protobuf and ANR text readers. */
public final class TombstoneReaderTest {
    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static byte[] varint(long value) {
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        long remaining = value;
        while (true) {
            if ((remaining & ~0x7FL) == 0L) {
                out.write((int) remaining);
                return out.toByteArray();
            }
            out.write((int) ((remaining & 0x7FL) | 0x80L));
            remaining >>>= 7;
        }
    }

    private static byte[] tag(int field, int wire) {
        return varint(((long) field << 3) | wire);
    }

    private static byte[] concat(byte[]... parts) {
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (byte[] part : parts) out.write(part, 0, part.length);
        return out.toByteArray();
    }

    private static byte[] varintField(int field, long value) {
        return concat(tag(field, 0), varint(value));
    }

    private static byte[] bytesField(int field, byte[] value) {
        return concat(tag(field, 2), varint(value.length), value);
    }

    private static byte[] stringField(int field, String value) {
        return bytesField(field, value.getBytes(StandardCharsets.UTF_8));
    }

    private static byte[] frame(long relPc, String file, String function, long offset, String buildId) {
        return concat(
                varintField(2, 0xCAFE), // pc, not on the allow-list
                stringField(4, function),
                varintField(5, offset),
                varintField(7, 0x44), // file_map_offset, not on the allow-list
                varintField(1, relPc),
                stringField(6, file),
                stringField(8, buildId));
    }

    private static byte[] thread(int id, String name, int frameCount) {
        final List<byte[]> parts = new ArrayList<>();
        parts.add(varintField(1, id));
        parts.add(stringField(2, name));
        parts.add(stringField(3, "REGISTER x0=SECRET_REGISTER_VALUE"));
        parts.add(bytesField(5, ("SECRET_MEMORY_DUMP").getBytes(StandardCharsets.UTF_8)));
        parts.add(stringField(7, "backtrace note SECRET_BACKTRACE_NOTE"));
        for (int i = 0; i < frameCount; i++) {
            final String file = i == 0 ? "/data/app/private dir/libfoo.so"
                    : i == 1 ? "C:\\Us" + "ers\\Some Name\\main.cpp"
                    : "/system/lib64/libc.so";
            parts.add(bytesField(4, frame(0x1000L + i, file, "func" + i, 0x10L + i, "abc123")));
        }
        return concat(parts.toArray(new byte[0][]));
    }

    private static byte[] mapEntry(int key, byte[] value) {
        return concat(varintField(1, key), bytesField(2, value));
    }

    private static byte[] buildTombstone() {
        final byte[] signal = concat(
                stringField(4, "SEGV_MAPERR"),
                varintField(9, 0xDEADBEEFL),
                varintField(8, 1),
                stringField(2, "SIGSEGV"),
                varintField(3, 1),
                varintField(1, 11));
        final byte[] crashThread = thread(42, "Crash Thread", 50);
        final byte[] decoyThread = thread(1, "Decoy Thread", 3);
        final List<byte[]> parts = new ArrayList<>();
        parts.add(stringField(2, "fingerprint /data/secret/should_not_leak"));
        parts.add(varintField(5, 12345));
        parts.add(varintField(6, 42));
        parts.add(bytesField(17, "MEMORY_MAPPING_SECRET_PATH".getBytes(StandardCharsets.UTF_8)));
        parts.add(bytesField(18, "LOGCAT_SECRET_LINE".getBytes(StandardCharsets.UTF_8)));
        parts.add(bytesField(19, "OPEN_FD_SECRET_PATH".getBytes(StandardCharsets.UTF_8)));
        parts.add(bytesField(10, signal));
        parts.add(stringField(14, "abort " + "z".repeat(300)));
        parts.add(bytesField(16, mapEntry(1, decoyThread)));
        parts.add(bytesField(16, mapEntry(42, crashThread)));
        return concat(parts.toArray(new byte[0][]));
    }

    public static void main(String[] args) throws Exception {
        final byte[] data = buildTombstone();
        final TombstoneReader.Tombstone tombstone = TombstoneReader.parse(data);
        check(tombstone.signal != null, "signal parsed");
        check(tombstone.signal.number == 11 && "SIGSEGV".equals(tombstone.signal.name)
                && tombstone.signal.code == 1 && "SEGV_MAPERR".equals(tombstone.signal.codeName)
                && tombstone.signal.hasFaultAddress && tombstone.signal.faultAddress == 0xDEADBEEFL,
                "signal fields");
        check(tombstone.abortMessage.length() <= TombstoneReader.MAX_ABORT_CHARS
                && tombstone.abortMessage.startsWith("abort ")
                && tombstone.abortMessage.endsWith("..."), "abort message truncated");
        check(tombstone.tid == 42 && "Crash Thread".equals(tombstone.threadName), "failed thread");
        check(tombstone.frames.size() == TombstoneReader.MAX_FRAMES, "frames capped at 40");
        final TombstoneReader.Frame first = tombstone.frames.get(0);
        check(first.relPc == 0x1000L && "func0".equals(first.functionName)
                && first.functionOffset == 0x10L && "libfoo.so".equals(first.fileName)
                && "abc123".equals(first.buildId), "frame fields and base name");
        check("main.cpp".equals(tombstone.frames.get(1).fileName), "Windows file base name");
        check("libc.so".equals(tombstone.frames.get(2).fileName), "system file base name");

        final String shortText = tombstone.shortText();
        check(shortText.contains("signal SIGSEGV") && shortText.contains("number=11")
                && shortText.contains("code=1") && shortText.contains("address=0xdeadbeef"),
                "short signal");
        check(shortText.contains("#0 ") && shortText.contains("#7 ") && !shortText.contains("#8 "),
                "short text has first 8 frames only");
        check(!shortText.contains("abort_message") && !shortText.contains("Crash Thread"),
                "short text omits abort and thread name");
        check(!shortText.contains("SECRET") && !shortText.contains("private dir")
                && !shortText.contains("Some Name") && !shortText.contains("Decoy"),
                "short text clean");

        final String fullText = tombstone.fullText();
        check(fullText.contains("abort_message=abort ") && fullText.contains("thread tid=42 name=Crash Thread"),
                "full text has abort and failed thread");
        check(fullText.contains("#0 rel_pc=0x1000 function=func0+0x10 file=libfoo.so build_id=abc123"),
                "full frame format");
        check(fullText.contains("#39 ") && !fullText.contains("#40 "), "full text has 40 frames");
        check(!fullText.contains("SECRET") && !fullText.contains("private dir")
                && !fullText.contains("Some Name") && !fullText.contains("Decoy")
                && !fullText.contains("should_not_leak"), "full text omits everything else");

        // Truncated prefixes and corrupt input must never throw.
        final int[] cuts = {0, 1, 2, data.length / 4, data.length / 2, data.length - 1};
        for (int cut : cuts) {
            final TombstoneReader.Tombstone partial =
                    TombstoneReader.parse(Arrays.copyOf(data, cut));
            check(partial != null, "truncated parse at " + cut);
            check(partial.frames.size() <= TombstoneReader.MAX_FRAMES,
                    "truncated frames bounded at " + cut);
        }
        final byte[][] corrupt = {
                {(byte) 0x0B}, // field 1, deprecated group wire type
                {(byte) 0xFF, (byte) 0xFF, (byte) 0xFF, (byte) 0xFF, (byte) 0xFF,
                        (byte) 0xFF, (byte) 0xFF, (byte) 0xFF, (byte) 0xFF, (byte) 0x7F},
                {(byte) 0x52, (byte) 0xFF, (byte) 0xFF, (byte) 0xFF, 0x7F}, // huge length
                {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}
        };
        for (byte[] raw : corrupt) {
            final TombstoneReader.Tombstone parsed = TombstoneReader.parse(raw);
            check(parsed != null && parsed.frames.size() <= TombstoneReader.MAX_FRAMES,
                    "corrupt input tolerated");
        }

        // Wrong wire types and unknown fixed fields are skipped without losing later fields.
        final byte[] mixed = concat(
                tag(17, 1), new byte[]{1, 2, 3, 4, 5, 6, 7, 8}, // unknown fixed64 mapping
                tag(18, 5), new byte[]{9, 8, 7, 6}, // unknown fixed32 log buffer
                varintField(6, 7),
                varintField(10, 123), // signal with wrong wire type
                stringField(14, "mixed abort"),
                varintField(16, 9), // threads with wrong wire type
                tag(19, 2), varint(2), new byte[]{'o', 'k'});
        final TombstoneReader.Tombstone tolerant = TombstoneReader.parse(mixed);
        check(tolerant.tid == 7 && "mixed abort".equals(tolerant.abortMessage)
                && tolerant.signal == null && tolerant.frames.isEmpty(), "wrong wire types skipped");

        // Input is bounded to 4 MB.
        final long[] left = {TombstoneReader.MAX_BYTES + 100000L};
        final InputStream large = new InputStream() {
            @Override public int read() {
                if (left[0] <= 0) return -1;
                left[0]--;
                return 0;
            }

            @Override public int read(byte[] buffer, int offset, int length) {
                if (left[0] <= 0) return -1;
                final int count = (int) Math.min(length, left[0]);
                Arrays.fill(buffer, offset, offset + count, (byte) 0);
                left[0] -= count;
                return count;
            }
        };
        final TombstoneReader.Tombstone bounded = TombstoneReader.read(large);
        check(bounded != null && left[0] >= 100000L, "stream read bounded to 4 MB");

        // ANR text: only the main thread block, at most 60 lines, other threads excluded.
        final StringBuilder anr = new StringBuilder();
        anr.append("----- pid 123 at 2026-12-19 12:00:00 -----\r\n");
        anr.append("Cmd line: com.edgx73.konrecompiled\r\n");
        anr.append("\"Worker\" prio=5 tid=2 Runnable\r\n  at worker(Worker.java:2)\r\n\r\n");
        anr.append("\"main\" prio=5 tid=1 Sleeping\r\n");
        anr.append("  | group=\"main\" sCount=1 dsCount=0\r\n");
        anr.append("  at com.edgx73.example(Main.java:1)\r\n");
        for (int i = 0; i < 80; i++) anr.append("  frame ").append(i).append("\r\n");
        anr.append("\r\n\"Other\" prio=5 tid=3 Native\r\n  at other(Other.java:3)\r\n");
        final String mainTrace = TombstoneReader.anrMainThread(
                new ByteArrayInputStream(anr.toString().getBytes(StandardCharsets.UTF_8)));
        final List<String> mainLines = Arrays.asList(mainTrace.split("\n", -1));
        check(mainTrace.startsWith("\"main\" ") && mainLines.size() == TombstoneReader.MAX_ANR_LINES,
                "main thread capped at 60 lines");
        check(!mainTrace.contains("Worker") && !mainTrace.contains("Other")
                && !mainTrace.contains("Cmd line:") && !mainTrace.contains("\r"),
                "other threads and sections excluded");
        check(TombstoneReader.anrMainThread(new ByteArrayInputStream(
                "no threads here\n".getBytes(StandardCharsets.UTF_8))).isEmpty(), "no main thread");
        check(TombstoneReader.anrMainThread(new ByteArrayInputStream(new byte[0])).isEmpty(),
                "empty ANR trace");

        System.out.println("PASS TombstoneReaderTest");
    }
}
