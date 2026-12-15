"""Sprite buffers must alternate even between two ticks of the 30 Hz clock."""
import hashlib
import unittest
from pathlib import Path

from tools import apply_logic_rate_patch as patch


ROOT = Path(__file__).resolve().parents[2]


class SpriteBufferTest(unittest.TestCase):
    def test_existing_patch_migrates_once(self):
        legacy = ("L_088F6AAC:\n"
                  "    ctx.set_gpr(5, ctx.gpr[5] + kon_logic_step30); "
                  "// PC FPS patch: 30 FPS frame timer (offset 40 )\n")
        restored = ("L_088F6AAC:\n"
                    "    ctx.set_gpr(5, ctx.gpr[5] + static_cast<std::uint32_t>(1));\n")
        self.assertEqual(patch.revert_2d_buffer_swap(legacy), restored)
        self.assertEqual(patch.revert_2d_buffer_swap(restored), restored)
        self.assertNotIn("088F6AAC", [label for _, label, _, _ in patch.FRAME_TIMERS])

    def test_android_patch_and_module_invalidation(self):
        source = (ROOT / "tools/logic_rate_patch.cpp").read_text(encoding="utf-8")
        self.assertNotRegex(source, r'\{\s*"0060"\s*,\s*"088F6AAC"\s*,')
        builder = (ROOT / "android/app/java/com/edgx73/konrecompiled/GameBuilder.java").read_text(encoding="utf-8")
        digest = hashlib.sha256(source.encode()).hexdigest()
        self.assertRegex(builder, r'LOGIC_PATCH_VERSION\s*=\s*"[^"]+sha256:' + digest + '"')
