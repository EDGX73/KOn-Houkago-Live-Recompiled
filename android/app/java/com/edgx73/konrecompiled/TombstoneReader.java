package com.edgx73.konrecompiled;

import java.io.BufferedReader;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Minimal, dependency-free reader for Android tombstones (protobuf from
 * system/core/debuggerd/proto/tombstone.proto) and for the text ANR trace.
 *
 * <p>Only fields on a small allow-list are extracted: signal, truncated abort
 * message, the failed thread name and up to 40 of its frames (rel_pc, file
 * base name, function+offset, build_id). Memory dumps, open FDs, log buffers,
 * mappings, registers and system logs are skipped without being stored. The
 * input is bounded to 4 MB and malformed/truncated protobuf stops gracefully
 * with whatever was already read.
 */
final class TombstoneReader {
    static final int MAX_BYTES = 4 * 1024 * 1024;
    static final int MAX_FRAMES = 40;
    static final int MAX_SHORT_FRAMES = 8;
    static final int MAX_ABORT_CHARS = 240;
    static final int MAX_ANR_LINES = 60;

    private static final int MAX_NAME_CHARS = 120;
    private static final int MAX_FRAME_CHARS = 240;
    private static final int MAX_FILE_CHARS = 160;
    private static final int MAX_BUILD_ID_CHARS = 128;

    // Field numbers from AOSP system/core/debuggerd/proto/tombstone.proto.
    private static final int TOMBSTONE_TID = 6;
    private static final int TOMBSTONE_SIGNAL = 10;
    private static final int TOMBSTONE_ABORT_MESSAGE = 14;
    private static final int TOMBSTONE_THREADS = 16;
    private static final int SIGNAL_NUMBER = 1;
    private static final int SIGNAL_NAME = 2;
    private static final int SIGNAL_CODE = 3;
    private static final int SIGNAL_CODE_NAME = 4;
    private static final int SIGNAL_HAS_FAULT_ADDRESS = 8;
    private static final int SIGNAL_FAULT_ADDRESS = 9;
    private static final int THREAD_NAME = 2;
    private static final int THREAD_BACKTRACE = 4;
    private static final int FRAME_REL_PC = 1;
    private static final int FRAME_FUNCTION_NAME = 4;
    private static final int FRAME_FUNCTION_OFFSET = 5;
    private static final int FRAME_FILE_NAME = 6;
    private static final int FRAME_BUILD_ID = 8;

    private TombstoneReader() {
    }

    static final class Frame {
        final long relPc;
        final String functionName;
        final long functionOffset;
        final String fileName;
        final String buildId;

        Frame(long relPc, String functionName, long functionOffset, String fileName, String buildId) {
            this.relPc = relPc;
            this.functionName = functionName == null ? "" : functionName;
            this.functionOffset = functionOffset;
            this.fileName = fileName == null ? "" : fileName;
            this.buildId = buildId == null ? "" : buildId;
        }

        String format(int index) {
            final StringBuilder out = new StringBuilder();
            out.append('#').append(index).append(" rel_pc=0x")
                    .append(Long.toHexString(relPc))
                    .append(" function=").append(functionName.isEmpty() ? "?" : functionName)
                    .append("+0x").append(Long.toHexString(functionOffset));
            if (!fileName.isEmpty()) out.append(" file=").append(fileName);
            if (!buildId.isEmpty()) out.append(" build_id=").append(buildId);
            return out.toString();
        }
    }

    static final class Signal {
        final int number;
        final String name;
        final int code;
        final String codeName;
        final boolean hasFaultAddress;
        final long faultAddress;

        Signal(int number, String name, int code, String codeName,
               boolean hasFaultAddress, long faultAddress) {
            this.number = number;
            this.name = name == null ? "" : name;
            this.code = code;
            this.codeName = codeName == null ? "" : codeName;
            this.hasFaultAddress = hasFaultAddress;
            this.faultAddress = faultAddress;
        }

        boolean isEmpty() {
            return number == 0 && name.isEmpty() && code == 0 && codeName.isEmpty()
                    && !hasFaultAddress && faultAddress == 0L;
        }

        String format() {
            final StringBuilder out = new StringBuilder("signal ");
            final String label = !name.isEmpty() ? name : (!codeName.isEmpty() ? codeName : "?");
            out.append(label).append(" number=").append(number).append(" code=").append(code);
            if (!codeName.isEmpty() && !codeName.equals(name)) {
                out.append(" code_name=").append(codeName);
            }
            if (hasFaultAddress || faultAddress != 0L) {
                out.append(" address=0x").append(Long.toHexString(faultAddress));
            }
            return out.toString();
        }
    }

    static final class Tombstone {
        static final Tombstone EMPTY = new Tombstone(null, "", 0, "", Collections.emptyList());

        final Signal signal;
        final String abortMessage;
        final int tid;
        final String threadName;
        final List<Frame> frames;

        Tombstone(Signal signal, String abortMessage, int tid, String threadName, List<Frame> frames) {
            this.signal = signal;
            this.abortMessage = abortMessage == null ? "" : abortMessage;
            this.tid = tid;
            this.threadName = threadName == null ? "" : threadName;
            this.frames = frames == null || frames.isEmpty()
                    ? Collections.emptyList()
                    : Collections.unmodifiableList(new ArrayList<>(frames));
        }

        /** Signal and first 8 frames: safe for the public issue body. */
        String shortText() {
            final StringBuilder out = new StringBuilder();
            if (signal != null && !signal.isEmpty()) out.append(signal.format());
            final int count = Math.min(frames.size(), MAX_SHORT_FRAMES);
            for (int i = 0; i < count; i++) {
                if (out.length() > 0) out.append('\n');
                out.append(frames.get(i).format(i));
            }
            return out.toString();
        }

        /** Signal, abort message, failed thread and up to 40 frames: log file only. */
        String fullText() {
            final StringBuilder out = new StringBuilder();
            if (signal != null && !signal.isEmpty()) out.append(signal.format());
            if (!abortMessage.isEmpty()) {
                if (out.length() > 0) out.append('\n');
                out.append("abort_message=").append(abortMessage);
            }
            if (!threadName.isEmpty() || tid != 0) {
                if (out.length() > 0) out.append('\n');
                out.append("thread tid=").append(tid).append(" name=")
                        .append(threadName.isEmpty() ? "?" : threadName);
            }
            for (int i = 0; i < frames.size(); i++) {
                if (out.length() > 0) out.append('\n');
                out.append(frames.get(i).format(i));
            }
            return out.toString();
        }
    }

    static Tombstone read(InputStream input) {
        return parse(readBounded(input));
    }

    static Tombstone parse(byte[] data) {
        if (data == null || data.length == 0) return Tombstone.EMPTY;
        final int length = Math.min(data.length, MAX_BYTES);
        final int tid = readTid(data, length);
        final Cursor top = new Cursor(data, 0, length);
        final int[] field = new int[1];
        final int[] wire = new int[1];
        Signal signal = null;
        String abort = "";
        String threadName = "";
        List<Frame> frames = null;
        while (!top.corrupt && top.readTag(field, wire)) {
            final int number = field[0];
            final int type = wire[0];
            if (number == TOMBSTONE_SIGNAL && type == 2) {
                final Cursor sub = readSub(top);
                if (sub == null) break;
                final Signal parsed = parseSignal(sub);
                if (parsed != null) signal = parsed;
            } else if (number == TOMBSTONE_ABORT_MESSAGE && type == 2) {
                final String text = readString(top, 2048, MAX_ABORT_CHARS);
                if (text == null) break;
                abort = text;
            } else if (number == TOMBSTONE_THREADS && type == 2) {
                final Cursor entry = readSub(top);
                if (entry == null) break;
                final int[] entryKey = new int[1];
                Cursor value = null;
                final int[] entryField = new int[1];
                final int[] entryWire = new int[1];
                while (!entry.corrupt && entry.readTag(entryField, entryWire)) {
                    if (entryField[0] == 1 && entryWire[0] == 0) {
                        final long[] varint = new long[1];
                        if (!entry.readVarint(varint)) break;
                        entryKey[0] = (int) varint[0];
                    } else if (entryField[0] == 2 && entryWire[0] == 2) {
                        final Cursor sub = readSub(entry);
                        if (sub == null) break;
                        value = sub;
                    } else if (!entry.skip(entryWire[0])) {
                        break;
                    }
                }
                if (value != null && entryKey[0] == tid) {
                    final ThreadData thread = parseThread(value);
                    threadName = thread.name;
                    frames = thread.frames;
                }
            } else if (!top.skip(type)) {
                break;
            }
        }
        return new Tombstone(signal, abort, tid, threadName,
                frames == null ? Collections.emptyList() : frames);
    }

    private static int readTid(byte[] data, int length) {
        final Cursor scan = new Cursor(data, 0, length);
        final int[] field = new int[1];
        final int[] wire = new int[1];
        final long[] varint = new long[1];
        int tid = 0;
        while (!scan.corrupt && scan.readTag(field, wire)) {
            if (field[0] == TOMBSTONE_TID && wire[0] == 0) {
                if (!scan.readVarint(varint)) break;
                tid = (int) varint[0];
            } else if (!scan.skip(wire[0])) {
                break;
            }
        }
        return tid;
    }

    private static Signal parseSignal(Cursor cursor) {
        int number = 0;
        String name = "";
        int code = 0;
        String codeName = "";
        boolean hasAddress = false;
        long address = 0L;
        final int[] field = new int[1];
        final int[] wire = new int[1];
        final long[] varint = new long[1];
        while (!cursor.corrupt && cursor.readTag(field, wire)) {
            final int type = wire[0];
            switch (field[0]) {
                case SIGNAL_NUMBER:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return null;
                        number = (int) varint[0];
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                case SIGNAL_NAME:
                    if (type == 2) {
                        final String value = readString(cursor, 512, MAX_NAME_CHARS);
                        if (value == null) return null;
                        name = value;
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                case SIGNAL_CODE:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return null;
                        code = (int) varint[0];
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                case SIGNAL_CODE_NAME:
                    if (type == 2) {
                        final String value = readString(cursor, 512, MAX_NAME_CHARS);
                        if (value == null) return null;
                        codeName = value;
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                case SIGNAL_HAS_FAULT_ADDRESS:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return null;
                        hasAddress = varint[0] != 0L;
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                case SIGNAL_FAULT_ADDRESS:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return null;
                        address = varint[0];
                    } else if (!cursor.skip(type)) {
                        return null;
                    }
                    break;
                default:
                    if (!cursor.skip(type)) return null;
                    break;
            }
        }
        final Signal signal = new Signal(number, name, code, codeName, hasAddress, address);
        return signal.isEmpty() ? null : signal;
    }

    private static ThreadData parseThread(Cursor cursor) {
        String name = "";
        final List<Frame> frames = new ArrayList<>();
        final int[] field = new int[1];
        final int[] wire = new int[1];
        while (!cursor.corrupt && cursor.readTag(field, wire)) {
            if (field[0] == THREAD_NAME && wire[0] == 2) {
                final String value = readString(cursor, 512, MAX_NAME_CHARS);
                if (value == null) break;
                name = value;
            } else if (field[0] == THREAD_BACKTRACE && wire[0] == 2) {
                final Cursor sub = readSub(cursor);
                if (sub == null) break;
                if (frames.size() < MAX_FRAMES) frames.add(parseFrame(sub));
            } else if (!cursor.skip(wire[0])) {
                break;
            }
        }
        return new ThreadData(name, frames);
    }

    private static Frame parseFrame(Cursor cursor) {
        long relPc = 0L;
        String function = "";
        long functionOffset = 0L;
        String fileName = "";
        String buildId = "";
        final int[] field = new int[1];
        final int[] wire = new int[1];
        final long[] varint = new long[1];
        while (!cursor.corrupt && cursor.readTag(field, wire)) {
            final int type = wire[0];
            switch (field[0]) {
                case FRAME_REL_PC:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return new Frame(relPc, function,
                                functionOffset, fileName, buildId);
                        relPc = varint[0];
                    } else if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
                case FRAME_FUNCTION_NAME:
                    if (type == 2) {
                        final String value = readString(cursor, 1024, MAX_FRAME_CHARS);
                        if (value == null) return new Frame(relPc, function,
                                functionOffset, fileName, buildId);
                        function = value;
                    } else if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
                case FRAME_FUNCTION_OFFSET:
                    if (type == 0) {
                        if (!cursor.readVarint(varint)) return new Frame(relPc, function,
                                functionOffset, fileName, buildId);
                        functionOffset = varint[0];
                    } else if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
                case FRAME_FILE_NAME:
                    if (type == 2) {
                        final String value = readString(cursor, 1024, MAX_FILE_CHARS);
                        if (value == null) return new Frame(relPc, function,
                                functionOffset, fileName, buildId);
                        fileName = baseName(value);
                    } else if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
                case FRAME_BUILD_ID:
                    if (type == 2) {
                        final String value = readString(cursor, 512, MAX_BUILD_ID_CHARS);
                        if (value == null) return new Frame(relPc, function,
                                functionOffset, fileName, buildId);
                        buildId = value;
                    } else if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
                default:
                    if (!cursor.skip(type)) {
                        return new Frame(relPc, function, functionOffset, fileName, buildId);
                    }
                    break;
            }
        }
        return new Frame(relPc, function, functionOffset, fileName, buildId);
    }

    private static final class ThreadData {
        final String name;
        final List<Frame> frames;

        ThreadData(String name, List<Frame> frames) {
            this.name = name;
            this.frames = frames;
        }
    }

    private static final class Cursor {
        final byte[] data;
        final int end;
        int pos;
        boolean corrupt;

        Cursor(byte[] data, int start, int end) {
            this.data = data;
            this.pos = start;
            this.end = end;
        }

        int remaining() {
            return end - pos;
        }

        boolean readVarint(long[] out) {
            long result = 0L;
            int shift = 0;
            for (int i = 0; i < 10; i++) {
                if (pos >= end) {
                    corrupt = true;
                    return false;
                }
                final int value = data[pos++] & 0xFF;
                if (shift < 64) result |= (long) (value & 0x7F) << shift;
                if ((value & 0x80) == 0) {
                    out[0] = result;
                    return true;
                }
                shift += 7;
            }
            corrupt = true;
            return false;
        }

        boolean readTag(int[] field, int[] wire) {
            final long[] tag = new long[1];
            if (!readVarint(tag)) return false;
            final long number = tag[0] >>> 3;
            final int type = (int) (tag[0] & 7L);
            if (number <= 0L || number > Integer.MAX_VALUE
                    || (type != 0 && type != 1 && type != 2 && type != 5)) {
                corrupt = true;
                return false;
            }
            field[0] = (int) number;
            wire[0] = type;
            return true;
        }

        boolean skip(int wire) {
            final long[] varint = new long[1];
            switch (wire) {
                case 0:
                    return readVarint(varint);
                case 1:
                    if (remaining() < 8) {
                        corrupt = true;
                        return false;
                    }
                    pos += 8;
                    return true;
                case 2:
                    if (!readVarint(varint)) return false;
                    if (varint[0] < 0L || varint[0] > remaining()) {
                        corrupt = true;
                        return false;
                    }
                    pos += (int) varint[0];
                    return true;
                case 5:
                    if (remaining() < 4) {
                        corrupt = true;
                        return false;
                    }
                    pos += 4;
                    return true;
                default:
                    corrupt = true;
                    return false;
            }
        }
    }

    private static Cursor readSub(Cursor parent) {
        final long[] length = new long[1];
        if (!parent.readVarint(length)) return null;
        if (length[0] < 0L || length[0] > parent.remaining()) {
            parent.corrupt = true;
            return null;
        }
        final int size = (int) length[0];
        final Cursor sub = new Cursor(parent.data, parent.pos, parent.pos + size);
        parent.pos += size;
        return sub;
    }

    private static String readString(Cursor parent, int maxBytes, int maxChars) {
        final Cursor sub = readSub(parent);
        if (sub == null) return null;
        final int size = sub.end - sub.pos;
        final int decode = Math.min(size, maxBytes);
        return cleanText(new String(sub.data, sub.pos, decode, StandardCharsets.UTF_8), maxChars);
    }

    private static String baseName(String value) {
        int slash = -1;
        for (int i = 0; i < value.length(); i++) {
            final char c = value.charAt(i);
            if (c == '/' || c == '\\') slash = i;
        }
        String name = slash >= 0 ? value.substring(slash + 1) : value;
        if (name.isEmpty()) return "";
        return cleanText(name, MAX_FILE_CHARS);
    }

    private static String cleanText(String text, int maxChars) {
        if (text == null) return "";
        final StringBuilder out = new StringBuilder(Math.min(text.length(), maxChars + 8));
        for (int i = 0; i < text.length(); i++) {
            final char c = text.charAt(i);
            if (c == '\n' || c == '\r' || c == '\t') {
                out.append(' ');
            } else if (c < 0x20 || c == 0x7F) {
                // Drop other control characters.
            } else {
                out.append(c);
            }
            if (out.length() > maxChars * 4 && maxChars > 0) break;
        }
        String clean = out.toString().trim();
        if (clean.length() > maxChars) {
            clean = truncate(clean, maxChars);
        }
        return clean;
    }

    private static String truncate(String text, int maxChars) {
        if (maxChars <= 0) return "";
        if (text.length() <= maxChars) return text;
        if (maxChars <= 3) return text.substring(0, maxChars);
        int end = maxChars - 3;
        if (end > 0 && Character.isHighSurrogate(text.charAt(end - 1))) end--;
        return text.substring(0, end) + "...";
    }

    private static byte[] readBounded(InputStream input) {
        if (input == null) return new byte[0];
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        final byte[] buffer = new byte[8192];
        int total = 0;
        try {
            while (total < MAX_BYTES) {
                final int want = Math.min(buffer.length, MAX_BYTES - total);
                final int count = input.read(buffer, 0, want);
                if (count <= 0) break;
                out.write(buffer, 0, count);
                total += count;
            }
        } catch (IOException | RuntimeException ignored) {
            // Keep the bytes read so far; a truncated protobuf is still useful.
        }
        return out.toByteArray();
    }

    /**
     * Text ANR trace: only the block of the main thread, at most 60 lines.
     * Returns an empty string when no main-thread block is present.
     */
    static String anrMainThread(InputStream input) {
        final byte[] data = readBounded(input);
        if (data.length == 0) return "";
        final List<String> captured = new ArrayList<>();
        boolean found = false;
        boolean nativeMain = false;
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                new ByteArrayInputStream(data), StandardCharsets.UTF_8))) {
            for (String line; (line = reader.readLine()) != null; ) {
                if (!found) {
                    if (isMainThreadHeader(line)) {
                        found = true;
                        captured.add(line);
                        if (captured.size() >= MAX_ANR_LINES) break;
                    } else if (isNativeMainHeader(line)) {
                        found = true;
                        nativeMain = true;
                        captured.add(line);
                        if (captured.size() >= MAX_ANR_LINES) break;
                    }
                    continue;
                }
                if (captured.size() >= MAX_ANR_LINES) break;
                if (startsThreadHeader(line) || isTraceBreak(line)) break;
                if (nativeMain && isNativeMainHeader(line)) break;
                captured.add(line);
            }
        } catch (IOException | RuntimeException ignored) {
            // Return whatever was captured from the readable prefix.
        }
        while (!captured.isEmpty() && captured.get(captured.size() - 1).trim().isEmpty()) {
            captured.remove(captured.size() - 1);
        }
        return String.join("\n", captured);
    }

    private static boolean isMainThreadHeader(String line) {
        final String trimmed = trimLeading(line);
        return trimmed.startsWith("\"main\"")
                && (trimmed.length() == 6 || Character.isWhitespace(trimmed.charAt(6)));
    }

    private static boolean isNativeMainHeader(String line) {
        final String trimmed = trimLeading(line);
        if (!(trimmed.startsWith("pid:") || trimmed.startsWith("tid:"))) return false;
        return trimmed.contains("name: main");
    }

    private static String trimLeading(String text) {
        int start = 0;
        while (start < text.length() && Character.isWhitespace(text.charAt(start))) start++;
        return text.substring(start);
    }

    private static boolean startsThreadHeader(String line) {
        return !line.isEmpty() && line.charAt(0) == '"';
    }

    private static boolean isTraceBreak(String line) {
        return line.startsWith("-----") || line.startsWith("Cmd line:")
                || line.startsWith("pid:") || line.startsWith("tid:");
    }
}
