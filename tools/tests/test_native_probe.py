from contextlib import redirect_stdout
import hashlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

with patch.object(sys, "path", [str(Path(__file__).parents[1]), *sys.path]):
    import record_native_progress as progress
    import run_native_amd_probe as probe


class NativeProbeTest(unittest.TestCase):
    def settings(self, *options):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "settings.ini"
            command = ["probe", "--language", "ja", "--bootstrap"]
            probe.apply_settings(probe.parse_args(options), command, path)
            return command, path.read_text(encoding="utf-8").splitlines()

    def test_explicit_saved_language_takes_precedence(self):
        command, lines = self.settings("--saved-language", "en", "--saved-fps", "60")
        self.assertEqual(command, ["probe", "--bootstrap"])
        self.assertEqual(lines, ["logic_fps=60", "language=en"])

    def test_unrelated_settings_keep_menu_language(self):
        command, lines = self.settings("--setting", "updates=0")
        self.assertEqual(command, ["probe", "--language", "ja", "--bootstrap"])
        self.assertEqual(lines, ["updates=0"])

    def test_calibrated_replay_and_override(self):
        self.assertEqual(probe.parse_args([]).chart_input.name, "chart_hk_gt1_anchor.txt")
        args = probe.parse_args(["--chart-input", "mine.txt"])
        self.assertEqual(args.chart_input, Path("mine.txt"))

    def test_progress_preserves_handwritten_docs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            build = root / "build/native_full"
            build.mkdir(parents=True)
            (build / "kon_boot_probe.exe").write_bytes(b"fixture")
            log = build / "build_native.log"
            log.write_bytes(b"Build\n" + "100% tests passed out of 2\n".encode("utf-16-le"))
            (root / "docs").mkdir()
            roadmap = root / "docs/ROADMAP.md"
            roadmap.write_bytes(b"Keep this")
            analysis = root / "analysis"
            analysis.mkdir()
            cases = []
            for lang in ("ja", "en"):
                name = f"analysis/{lang}.log"
                (root / name).write_text("HLE: AudioOutput source_nonzero_samples=4\n")
                cases.append(dict(bootstrap=True, language=lang, log=name, stop="checkpoint"))
            report = dict(bootstrap_checks_passed=True, checked_at="fixture", cases=cases,
                          executable_sha256=hashlib.sha256(b"fixture").hexdigest())
            (analysis / "native_boot_verification.json").write_text(json.dumps(report))
            audio = analysis / "native_audio_verification.json"
            audio.write_text("{}")
            with redirect_stdout(io.StringIO()):
                progress.record(root)
            self.assertTrue(json.loads(audio.read_text())["original_output"]["native_pcm_calls_verified"])
            self.assertEqual(list(root.rglob("*.md")), [roadmap])
            self.assertEqual(roadmap.read_bytes(), b"Keep this")
            log.write_bytes(b"100% tests passed out of 2\n50% tests passed, 1 tests failed out of 2\n")
            with self.assertRaisesRegex(RuntimeError, "did not pass"):
                progress.record(root)
