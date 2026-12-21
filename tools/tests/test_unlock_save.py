import importlib.util
import io
import struct
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "unlock_save.py"
SPEC = importlib.util.spec_from_file_location("unlock_save", SCRIPT)
unlock = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = unlock
SPEC.loader.exec_module(unlock)


def make_section0(blocks):
    section = bytearray(unlock.SECTION0_HEADER)
    for index, block in enumerate(blocks):
        if len(block) != unlock.SLOT_SIZE:
            raise ValueError("block size")
        section += block
    return bytes(section)


def make_block(flags, seed=0):
    block = bytearray(unlock.SLOT_SIZE)
    struct.pack_into("<I", block, 0, flags)
    # Non-marker data that must survive a rewrite.
    struct.pack_into("<i", block, 4 + 20 + 4, 12345 + seed)  # song score
    block[0x22F0:0x22F8] = bytes(range(1, 9))
    block[0x2700:0x2704] = b"\x72\x7f\xeb\x3f"  # 17 / 924 baseline float
    # Unknown/reserved payload outside the counted bitsets.
    block[2200:2212] = bytes([0x40 + seed]) * 12
    return block


def make_container(blocks):
    sections = [make_section0(blocks), b"icon0", b"pic1", b"snd0", b"extra"]
    return unlock.Container(
        unlock.EXPECTED_GAME,
        unlock.EXPECTED_SLOT,
        unlock.EXPECTED_FILE,
        bytes([0x11]) * 1284,
        bytes(range(16)),
        7,
        tuple(sections),
    ).encode()


class UnlockSaveTests(unittest.TestCase):
    def test_container_roundtrip_and_crc(self):
        blocks = [make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)]
        raw = make_container(blocks)
        parsed = unlock.Container.decode(raw)
        self.assertEqual(parsed.game, unlock.EXPECTED_GAME)
        self.assertEqual(parsed.metadata, bytes([0x11]) * 1284)
        self.assertEqual(parsed.key, bytes(range(16)))
        self.assertEqual(parsed.secure_version, 7)
        self.assertEqual(parsed.sections[1:], (b"icon0", b"pic1", b"snd0", b"extra"))
        self.assertEqual(parsed.encode(), raw)

    def test_markers_have_exact_count_and_100_percent(self):
        block = make_block(0x0C, 0)
        # Set a known reserved bit inside a marker word and a couple of valid bits.
        word_offset = unlock.UNLOCK_BASE + 196
        struct.pack_into("<I", block, word_offset, 1 | (1 << 4) | (1 << 8))
        self.assertGreaterEqual(unlock.marker_count(block), 2)
        self.assertLess(unlock.marker_count(block), unlock.MARKER_TOTAL)

        raw = make_container([block, make_block(0x09, 1), make_block(0x0A, 2)])
        unlocked_raw, report = unlock.unlock_container(raw)
        parsed = unlock.Container.decode(unlocked_raw)
        new_block = parsed.sections[0][16 : 16 + unlock.SLOT_SIZE]
        self.assertEqual(unlock.marker_count(new_block), 924)
        self.assertEqual(unlock.displayed_percent(new_block), 100)
        self.assertEqual(report[0]["markers_after"], 924)
        self.assertEqual(report[0]["percent_after"], 100)
        self.assertEqual(struct.unpack_from("<I", new_block, word_offset)[0] & 1, 1)
        self.assertEqual(parsed.sections[1:], (b"icon0", b"pic1", b"snd0", b"extra"))
        self.assertEqual(parsed.metadata, bytes([0x11]) * 1284)
        self.assertEqual(parsed.key, bytes(range(16)))

    def test_only_marker_words_change_and_unused_slots_are_untouched(self):
        used = make_block(0x0C, 0)
        empty2 = make_block(0x09, 1)
        empty3 = make_block(0x0A, 2)
        # Put marker bits in empty slots to prove unused slots stay byte-identical.
        struct.pack_into("<I", empty2, unlock.UNLOCK_BASE + 24, 0x7FFFF)
        struct.pack_into("<I", empty3, unlock.UNLOCK_BASE + 232, 0xFFFFFFFF)
        raw = make_container([bytes(used), bytes(empty2), bytes(empty3)])
        unlocked_raw, _ = unlock.unlock_container(bytes(raw))
        parsed = unlock.Container.decode(unlocked_raw)
        section_before = unlock.Container.decode(raw).sections[0]
        section_after = parsed.sections[0]
        self.assertEqual(section_after[16 + unlock.SLOT_SIZE :], section_before[16 + unlock.SLOT_SIZE :])

        marker_offsets = set()
        for offset in unlock.MARKER_MASKS:
            absolute = 16 + unlock.UNLOCK_BASE + offset
            marker_offsets.update(range(absolute, absolute + 4))
        for index, before, after in zip(range(len(section_before)), section_before, section_after):
            if index not in marker_offsets:
                self.assertEqual(before, after, f"byte {index} changed outside marker words")

    def test_idempotent(self):
        raw = make_container([make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)])
        once, report1 = unlock.unlock_container(raw)
        self.assertTrue(report1[0]["modified"])
        twice, report2 = unlock.unlock_container(once)
        self.assertEqual(once, twice)
        self.assertFalse(report2[0]["modified"])

    def test_slot_selection(self):
        raw = make_container([make_block(0x0C, 0), make_block(0x0D, 1), make_block(0x0E, 2)])
        unlocked_raw, report = unlock.unlock_container(raw, [2])
        parsed = unlock.Container.decode(unlocked_raw)
        section = parsed.sections[0]
        slot1 = section[16 : 16 + unlock.SLOT_SIZE]
        slot2 = section[16 + unlock.SLOT_SIZE : 16 + 2 * unlock.SLOT_SIZE]
        slot3 = section[16 + 2 * unlock.SLOT_SIZE : 16 + 3 * unlock.SLOT_SIZE]
        self.assertEqual(unlock.marker_count(slot1), 0)
        self.assertEqual(unlock.marker_count(slot2), 924)
        self.assertEqual(unlock.marker_count(slot3), 0)
        self.assertFalse(report[0]["modified"])
        self.assertTrue(report[1]["modified"])
        self.assertFalse(report[2]["modified"])

    def test_rejects_unknown_or_broken_inputs(self):
        valid = make_container([make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)])
        cases = []
        bad_magic = bytearray(valid)
        bad_magic[0] = ord("X")
        cases.append(bytes(bad_magic))
        bad_crc = bytearray(valid)
        bad_crc[-1] ^= 1
        cases.append(bytes(bad_crc))
        bad_version = bytearray(valid)
        struct.pack_into("<I", bad_version, 8, 2)
        cases.append(bytes(bad_version))
        truncated = valid[:-1]
        cases.append(truncated)
        for data in cases:
            with self.assertRaises(ValueError):
                unlock.unlock_container(data)

        bad_identity_blocks = [make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)]
        container = unlock.Container("ULJM00000", unlock.EXPECTED_SLOT, unlock.EXPECTED_FILE,
                                     bytes(1284), bytes(16), 0,
                                     (make_section0(bad_identity_blocks), b"", b"", b"", b""))
        with self.assertRaises(ValueError):
            unlock.unlock_container(container.encode())

        bad_header = bytearray(make_section0(bad_identity_blocks))
        bad_header[0] ^= 1
        container = unlock.Container(unlock.EXPECTED_GAME, unlock.EXPECTED_SLOT, unlock.EXPECTED_FILE,
                                     bytes(1284), bytes(16), 0,
                                     (bytes(bad_header), b"", b"", b"", b""))
        with self.assertRaises(ValueError):
            unlock.unlock_container(container.encode())

        bad_section = unlock.Container(unlock.EXPECTED_GAME, unlock.EXPECTED_SLOT, unlock.EXPECTED_FILE,
                                       bytes(1284), bytes(16), 0,
                                       (make_section0(bad_identity_blocks)[:-1], b"", b"", b"", b""))
        with self.assertRaises(ValueError):
            unlock.unlock_container(bad_section.encode())

    def test_rejects_bad_slot_flags_and_empty_save(self):
        blocks = [make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)]
        bad = bytearray(blocks[0])
        struct.pack_into("<I", bad, 0, 0x0D)  # slot 1 claims id 1
        with self.assertRaises(ValueError):
            unlock.unlock_section0(make_section0([bytes(bad), blocks[1], blocks[2]]))

        bad = bytearray(blocks[0])
        struct.pack_into("<I", bad, 0, 0x04)  # missing fixed bit 8
        with self.assertRaises(ValueError):
            unlock.unlock_section0(make_section0([bytes(bad), blocks[1], blocks[2]]))

        bad = bytearray(blocks[0])
        struct.pack_into("<I", bad, 0, 0x1C)  # unknown high flag bit
        with self.assertRaises(ValueError):
            unlock.unlock_section0(make_section0([bytes(bad), blocks[1], blocks[2]]))

        empty = make_container([make_block(0x08, 0), make_block(0x09, 1), make_block(0x0A, 2)])
        with self.assertRaises(ValueError):
            unlock.unlock_container(empty)

    def test_cli_info_and_write(self):
        raw = make_container([make_block(0x0C, 0), make_block(0x09, 1), make_block(0x0A, 2)])
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / "in.konpc"
            output = Path(temp) / "out.konpc"
            source.write_bytes(raw)
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(unlock.main([str(source), "--info"]), 0)
            self.assertIn("markers=", out.getvalue())
            self.assertEqual(source.read_bytes(), raw)

            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(unlock.main([str(source), str(output)]), 0)
            self.assertIn("924/924", out.getvalue())
            self.assertEqual(source.read_bytes(), raw)
            self.assertEqual(unlock.inspect_container(output.read_bytes())[0]["percent"], 100)

            # Existing distinct output is protected unless --force is passed.
            err = io.StringIO()
            with redirect_stderr(err), self.assertRaises(SystemExit):
                unlock.main([str(source), str(output)])
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(unlock.main([str(source), str(output), "--force"]), 0)

            # In-place is allowed and remains idempotent.
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(unlock.main([str(source), str(source)]), 0)
            self.assertEqual(unlock.inspect_container(source.read_bytes())[0]["percent"], 100)


if __name__ == "__main__":
    unittest.main()
