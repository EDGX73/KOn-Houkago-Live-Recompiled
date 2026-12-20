import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("make_release", Path(__file__).parents[1] / "make_release.py")
release = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(release)


class WindowsPackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.destination = Path(temp.name)
        self.package = self.destination / release.NAME
        self.package.mkdir()
        (self.package / "config").mkdir()
        (self.package / "manifest.json").write_text(json.dumps({"version": "1", "toolchain": "dev"}))
        (self.package / "novedades.md").write_text("## English\n\n- Change\n", encoding="utf-8")
        self.launcher = self.package / f"{release.NAME}.exe"
        self.launcher.write_bytes(b"old")

    def test_release_notes_file_is_accepted(self):
        release.check_output(self.package)

    def test_used_installation_is_preserved(self):
        release.check_output(self.package)
        for name in ("config/settings.ini", "userdata/save", "analysis/file", "mods/hd/file", "personal"):
            with self.subTest(name=name):
                target = self.package / name
                target.parent.mkdir(exist_ok=True, parents=True)
                target.write_bytes(b"keep")
                with self.assertRaises(ValueError):
                    release.check_output(self.package)
                self.assertEqual(target.read_bytes(), b"keep")
                target.unlink()
                for folder in target.parents:
                    if folder in (self.package, self.package / "config"):
                        break
                    folder.rmdir()

    def test_failed_build_preserves_previous_package(self):
        with patch.object(release, "build_package", side_effect=OSError("disk full")), \
                patch("sys.argv", ["make_release.py", "--out", str(self.destination)]):
            with self.assertRaisesRegex(OSError, "disk full"):
                release.main()
        self.assertEqual(self.launcher.read_bytes(), b"old")
        self.assertEqual(list(self.destination.iterdir()), [self.package])

    def test_publish_failure_and_retry(self):
        staging = self.destination / "staging"
        incoming = staging / release.NAME
        incoming.mkdir(parents=True)
        (incoming / self.launcher.name).write_bytes(b"new")
        original = Path.rename

        def fail(source, target):
            if source == incoming:
                raise PermissionError("locked")
            return original(source, target)

        with patch.object(Path, "rename", fail), self.assertRaises(PermissionError):
            release.replace_outputs(staging, self.destination)
        self.assertEqual(self.launcher.read_bytes(), b"old")
        release.replace_outputs(staging, self.destination)
        self.assertEqual(self.launcher.read_bytes(), b"new")

    def test_unknown_folder_is_preserved(self):
        (self.package / "manifest.json").unlink()
        with self.assertRaises(ValueError):
            release.check_output(self.package)
        self.assertEqual(self.launcher.read_bytes(), b"old")
