#!/usr/bin/env python3
"""Set every marker counted by the K-On! Hokago Live!! clear-rate screen.

The original PSP game stores its SE data in ``SYSTEM.DAT``.  This port wraps
that file in the private ``KONPCSV1`` container.  The first container section
holds an opaque 16-byte header followed by three fixed-size 9,992-byte slots.
Inside a slot, the ``stUnlockAllData`` marker bitsets begin at offset 2,108.

The game's clear-rate routine (``0x088E3D14``) divides 924 marker bits into
five groups and displays::

    100 * (unlocked / 924 - base / 100) / (1 - base / 100)

where ``base`` is the 32-bit float stored at slot offset 9,984 (the fresh-save
baseline is 17 / 924 = 1.8398268%).  Consequently all 924 marker bits must be
set for the screen to show 100 %.  ``MARKER_MASKS`` contains the exact 924
valid marker positions (42 words) and never touches padding, flags, scores,
timestamps, settings or the untouched gaps between the bitsets.

Only the documented container format is accepted.  Malformed, checksum-broken
or unknown files are rejected without writing anything.  The transformation is
idempotent and preserves every byte outside the selected marker words.
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
import tempfile
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

CONTAINER_MAGIC = b"KONPCSV1"
CONTAINER_VERSION = 1
EXPECTED_GAME = "ULJM05709"
EXPECTED_SLOT = "SYSTEM00"
EXPECTED_FILE = "SYSTEM.DAT"

BODY_PREFIX_SIZE = 13 + 20 + 13 + 5 * 4 + 1284 + 16 + 4  # 1,370 bytes
SECTION0_HEADER = bytes.fromhex("4e4f4b5000000a000000000000000000")
SLOT_SIZE = 9992
SLOT_COUNT = 3
SECTION0_SIZE = 16 + SLOT_COUNT * SLOT_SIZE
UNLOCK_BASE = 2108
MARKER_TOTAL = 924
BASELINE_FLOAT_OFFSET = 9984

# Offset (relative to UNLOCK_BASE) -> mask of the marker bits counted by the
# clear-rate routine.  Derived from the game's five counters:
#   * 382 scripted unlock checks (bitsets at B+0.., +12/+16, +148.., +168..,
#     +188.., +196, +200..)
#   * 50 entries in the first collection table (B+232)
#   * 95 entries in the second collection table (B+132)
#   * 36 entries in the third collection table (B+24, B+32)
#   * 361 entries in the fourth collection table (B+36)
MARKER_MASKS: dict[int, int] = {
    0: 0xFFFFFFFF,
    4: 0xFFFFFFFF,
    8: 0x000000FF,
    12: 0x0007FFFF,
    16: 0x0007FFFF,
    24: 0x0007FFFF,
    32: 0x0002FFFF,
    36: 0xFFFFFFFF,
    40: 0xFFFFFFFF,
    44: 0xFFFFFFFF,
    48: 0xFFFFFFFF,
    52: 0xFFFFFFFF,
    56: 0xFFFFFFFF,
    60: 0xFFFFFFFF,
    64: 0xFFFFFFFF,
    68: 0xFFFFFFFF,
    72: 0xFFFFFFFF,
    76: 0xFFFFFFFF,
    80: 0x000001FF,
    132: 0xF9FFE7FF,
    136: 0xFF9FFE7F,
    140: 0xE00003E7,
    144: 0x0FFFFFFF,
    148: 0x003FFFFF,
    152: 0x001FFFFF,
    156: 0x001FFFFF,
    160: 0x001FFFFF,
    164: 0x001FFFFF,
    168: 0x0000000F,
    172: 0x0000000F,
    176: 0x0000000F,
    180: 0x0000000F,
    184: 0x0000000F,
    188: 0xC7FFFFFF,
    192: 0x00100FF1,
    196: 0x000001F8,
    200: 0xFFFFFFFF,
    204: 0xFFFFFFFF,
    208: 0xFFFFFFFF,
    212: 0x0000001F,
    232: 0xFFFFFFFF,
    236: 0x0003FFFF,
}


def _crc32(data: bytes | memoryview) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def _decode_name(raw: bytes, label: str) -> str:
    end = raw.find(b"\0")
    if end <= 0:
        raise ValueError(f"Invalid PC save {label}")
    if any(raw[end + 1 :]):
        raise ValueError(f"Trailing bytes in PC save {label}")
    try:
        text = raw[:end].decode("ascii")
    except UnicodeDecodeError as exc:
        raise ValueError(f"Non-ASCII PC save {label}") from exc
    if not text or any(ord(ch) < 0x20 or ord(ch) > 0x7E for ch in text):
        raise ValueError(f"Invalid PC save {label}")
    return text


@dataclass(frozen=True)
class Container:
    game: str
    slot: str
    file: str
    metadata: bytes
    key: bytes
    secure_version: int
    sections: tuple[bytes, ...]

    def encode(self) -> bytes:
        if len(self.metadata) != 1284 or len(self.key) != 16:
            raise ValueError("Invalid container metadata length")
        if len(self.sections) != 5:
            raise ValueError("Invalid section count")
        for size, name in zip((len(s) for s in self.sections), ("game", "icon0", "pic1", "snd0", "extra")):
            if size > 16 * 1024 * 1024:
                raise ValueError(f"PC save section {name} exceeds bounds")

        body = bytearray()
        self._put_name(body, self.game, 13)
        self._put_name(body, self.slot, 20)
        self._put_name(body, self.file, 13)
        for section in self.sections:
            body += struct.pack("<I", len(section))
        body += self.metadata
        body += self.key
        body += struct.pack("<I", self.secure_version)
        if len(body) != BODY_PREFIX_SIZE:
            raise AssertionError("Unexpected container prefix size")
        for section in self.sections:
            body += section

        result = bytearray(CONTAINER_MAGIC)
        result += struct.pack("<3I", CONTAINER_VERSION, len(body), _crc32(body))
        result += body
        return bytes(result)

    @staticmethod
    def _put_name(out: bytearray, value: str, limit: int) -> None:
        if not value or len(value) >= limit:
            raise ValueError("Invalid PC save identity length")
        raw = value.encode("ascii")
        if any(ch < 0x20 or ch > 0x7E for ch in raw):
            raise ValueError("Invalid PC save identity characters")
        out += raw + b"\0" * (limit - len(raw))

    @classmethod
    def decode(cls, data: bytes) -> "Container":
        if len(data) < 20 or data[:8] != CONTAINER_MAGIC:
            raise ValueError("Not a KONPCSV1 save container")
        version, body_size, stored_crc = struct.unpack_from("<3I", data, 8)
        if version != CONTAINER_VERSION:
            raise ValueError(f"Unsupported PC save version {version}")
        body = data[20:]
        if body_size != len(body):
            raise ValueError("PC save length mismatch")
        if _crc32(body) != stored_crc:
            raise ValueError("PC save checksum mismatch")
        if len(body) < BODY_PREFIX_SIZE:
            raise ValueError("Truncated PC save body")

        cursor = 0
        game = _decode_name(body[cursor : cursor + 13], "game")
        cursor += 13
        slot = _decode_name(body[cursor : cursor + 20], "slot")
        cursor += 20
        file = _decode_name(body[cursor : cursor + 13], "file")
        cursor += 13
        sizes = struct.unpack_from("<5I", body, cursor)
        cursor += 20
        if any(size > 16 * 1024 * 1024 for size in sizes):
            raise ValueError("PC save section exceeds bounds")
        metadata = bytes(body[cursor : cursor + 1284])
        cursor += 1284
        key = bytes(body[cursor : cursor + 16])
        cursor += 16
        secure_version = struct.unpack_from("<I", body, cursor)[0]
        cursor += 4
        if cursor != BODY_PREFIX_SIZE:
            raise AssertionError("Unexpected container prefix size")
        if sum(sizes) != len(body) - cursor:
            raise ValueError("PC save section sizes do not fill body")
        sections = []
        for size in sizes:
            sections.append(bytes(body[cursor : cursor + size]))
            cursor += size
        if cursor != len(body):
            raise ValueError("Trailing bytes in PC save body")
        return cls(game, slot, file, metadata, key, secure_version, tuple(sections))


def _validate_section0(section0: bytes) -> None:
    if len(section0) != SECTION0_SIZE:
        raise ValueError(
            f"Unsupported K-On save section 0 size {len(section0)}; expected {SECTION0_SIZE}"
        )
    if section0[:16] != SECTION0_HEADER:
        raise ValueError("Unknown K-On save section 0 header")


def _slot_flags(block: memoryview) -> int:
    return struct.unpack_from("<I", block, 0)[0]


def _slot_state(block: memoryview, index: int) -> tuple[bool, int]:
    flags = _slot_flags(block)
    if flags & ~0x0F:
        raise ValueError(f"Unknown flag bits in save slot {index + 1}: 0x{flags:08X}")
    if (flags & 3) != index:
        raise ValueError(f"Save slot {index + 1} has mismatched id {flags & 3}")
    if not (flags & 8):
        raise ValueError(f"Save slot {index + 1} is missing the fixed flag bit")
    return bool(flags & 4), flags


def marker_count(block: bytes | memoryview) -> int:
    """Return how many of the 924 counted marker bits are set in a slot."""
    if len(block) != SLOT_SIZE:
        raise ValueError("Invalid save slot size")
    view = memoryview(block)
    total = 0
    for offset, mask in MARKER_MASKS.items():
        word = struct.unpack_from("<I", view, UNLOCK_BASE + offset)[0]
        total += (word & mask).bit_count()
    return total


def baseline_percent(block: bytes | memoryview) -> float:
    if len(block) != SLOT_SIZE:
        raise ValueError("Invalid save slot size")
    return struct.unpack_from("<f", block, BASELINE_FLOAT_OFFSET)[0]


def displayed_percent(block: bytes | memoryview) -> int:
    """Reproduce the integer percentage shown by the save/load screen."""
    unlocked = marker_count(block)
    baseline = float(baseline_percent(block))
    total = float(MARKER_TOTAL)
    remaining = 1.0 - baseline * 0.01
    if remaining < 1.0 / total:
        # The game clamps the denominator to 1.0 before dividing.
        raw = unlocked - total * baseline * 0.01
        value = raw * 100.0
    else:
        value = (unlocked - total * baseline * 0.01) / (total * remaining) * 100.0
    if value < 0.0:
        value = 0.0
    if value > 100.0:
        value = 100.0
    return int(value)


def unlock_section0(section0: bytes, slots: Iterable[int] | None = None) -> tuple[bytes, list[dict[str, int | bool]]]:
    """Unlock the selected used slots in section 0 and return a report."""
    _validate_section0(section0)
    if slots is None:
        selected = set(range(SLOT_COUNT))
    else:
        selected = set(slots)
        if any(index < 0 or index >= SLOT_COUNT for index in selected):
            raise ValueError("Slot number must be 1, 2 or 3")
        selected = {index - 1 for index in selected}

    out = bytearray(section0)
    report: list[dict[str, int | bool]] = []
    any_used = False
    for index in range(SLOT_COUNT):
        start = 16 + index * SLOT_SIZE
        block_view = memoryview(section0)[start : start + SLOT_SIZE]
        used, flags = _slot_state(block_view, index)
        any_used = any_used or used
        entry: dict[str, int | bool] = {
            "slot": index + 1,
            "flags": flags,
            "used": used,
            "modified": False,
        }
        if used and index in selected:
            before = marker_count(block_view)
            changed = False
            for offset, mask in MARKER_MASKS.items():
                absolute = start + UNLOCK_BASE + offset
                word = struct.unpack_from("<I", out, absolute)[0]
                new_word = word | mask
                if new_word != word:
                    struct.pack_into("<I", out, absolute, new_word)
                    changed = True
            after = marker_count(memoryview(out)[start : start + SLOT_SIZE])
            entry["markers_before"] = before
            entry["markers_after"] = after
            entry["percent_before"] = displayed_percent(block_view)
            entry["percent_after"] = displayed_percent(memoryview(out)[start : start + SLOT_SIZE])
            entry["modified"] = changed
        report.append(entry)

    if not any_used:
        raise ValueError("No used save slot found")
    return bytes(out), report


def unlock_container(data: bytes, slots: Iterable[int] | None = None) -> tuple[bytes, list[dict[str, int | bool]]]:
    container = Container.decode(data)
    if container.game != EXPECTED_GAME or container.slot != EXPECTED_SLOT or container.file != EXPECTED_FILE:
        raise ValueError("Unexpected save identity inside the PC container")
    if len(container.sections) != 5:
        raise ValueError("Unsupported PC save section count")
    _validate_section0(container.sections[0])
    new_section0, report = unlock_section0(container.sections[0], slots)
    sections = list(container.sections)
    sections[0] = new_section0
    result = Container(
        container.game,
        container.slot,
        container.file,
        container.metadata,
        container.key,
        container.secure_version,
        tuple(sections),
    ).encode()
    return result, report


def inspect_container(data: bytes) -> list[dict[str, int | bool]]:
    container = Container.decode(data)
    if container.game != EXPECTED_GAME or container.slot != EXPECTED_SLOT or container.file != EXPECTED_FILE:
        raise ValueError("Unexpected save identity inside the PC container")
    _validate_section0(container.sections[0])
    section0 = container.sections[0]
    rows: list[dict[str, int | bool]] = []
    for index in range(SLOT_COUNT):
        start = 16 + index * SLOT_SIZE
        block = memoryview(section0)[start : start + SLOT_SIZE]
        used, flags = _slot_state(block, index)
        rows.append(
            {
                "slot": index + 1,
                "flags": flags,
                "used": used,
                "markers": marker_count(block) if used else 0,
                "percent": displayed_percent(block) if used else 0,
                "baseline_percent": baseline_percent(block) if used else 0.0,
            }
        )
    return rows


def _atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary_name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(temporary_name, path)
    except BaseException:
        try:
            os.unlink(temporary_name)
        except FileNotFoundError:
            pass
        raise


def _parse_slots(values: list[int] | None) -> set[int] | None:
    if not values:
        return None
    return set(values)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Unlock all markers counted by the K-On! Hokago Live!! clear-rate screen."
    )
    parser.add_argument("input", help="input SYSTEM.DAT.konpc (never modified)")
    parser.add_argument("output", nargs="?", help="output save (use the same path for in-place)")
    parser.add_argument("--slot", action="append", type=int, choices=(1, 2, 3), help="only this slot (repeatable)")
    parser.add_argument("--info", action="store_true", help="inspect input and do not write")
    parser.add_argument("--force", action="store_true", help="overwrite a different existing output file")
    args = parser.parse_args(argv)

    source = Path(args.input)
    try:
        original = source.read_bytes()
        slots = _parse_slots(args.slot)
        if args.info:
            rows = inspect_container(original)
            for row in rows:
                if row["used"]:
                    print(
                        f"slot {row['slot']}: used flags=0x{row['flags']:08X} "
                        f"markers={row['markers']}/{MARKER_TOTAL} displayed={row['percent']}% "
                        f"baseline={float(row['baseline_percent']):.7f}%"
                    )
                else:
                    print(f"slot {row['slot']}: empty flags=0x{row['flags']:08X}")
            return 0
        if not args.output:
            parser.error("output is required unless --info is used")
        encoded, report = unlock_container(original, slots)
        destination = Path(args.output)
        if destination.exists() and not args.force:
            try:
                same = destination.resolve() == source.resolve()
            except OSError:
                same = False
            if not same:
                parser.error(f"refusing to overwrite existing output {destination} without --force")
        _atomic_write(destination, encoded)
        for row in report:
            if row["used"]:
                state = "updated" if row["modified"] else "already complete"
                print(
                    f"slot {row['slot']}: {state} "
                    f"markers {row['markers_before']} -> {row['markers_after']}/{MARKER_TOTAL} "
                    f"({row['percent_before']}% -> {row['percent_after']}%)"
                )
        return 0
    except (OSError, ValueError, struct.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
