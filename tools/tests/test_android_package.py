import importlib.util
from pathlib import Path
from types import SimpleNamespace
import tempfile
import unittest
from unittest.mock import patch
import zipfile

SPEC = importlib.util.spec_from_file_location("android_apk", Path(__file__).parents[1] / "make_android_apk.py")
apk = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(apk)


class AndroidBuildTest(unittest.TestCase):
    def test_android_release_code_matches_header(self):
        _, major, minor, patch_number = apk.read_version_header()
        self.assertLess(minor, 100)
        self.assertLess(patch_number, 100)
        self.assertEqual(apk.DEFAULT_VERSION_CODE, major * 10000 + minor * 100 + patch_number)

    def test_build_inputs(self):
        self.assertEqual(apk.parse_abis(" arm64-v8a , x86_64 "), apk.DEFAULT_ABIS)
        for invalid in ("", " , ", "arm64-v8a,arm64-v8a", "mips"):
            with self.subTest(value=invalid), self.assertRaises(apk.BuildError):
                apk.parse_abis(invalid)
        self.assertEqual(apk.checked_version_code(None), apk.DEFAULT_VERSION_CODE)
        self.assertEqual(apk.checked_version_code(123), 123)
        for invalid in (0, -1):
            with self.assertRaises(apk.BuildError):
                apk.checked_version_code(invalid)

    def test_release_notes_asset_is_required_and_copied(self):
        with tempfile.TemporaryDirectory() as temp:
            build = Path(temp)
            version, _, _, _ = apk.read_version_header()
            target = apk.stage_release_notes(build, version)
            source = apk.ROOT / "docs" / f"RELEASE_{version}.md"
            self.assertEqual(target, build / "assets/release_notes.md")
            self.assertEqual(target.read_bytes(), source.read_bytes())
            with self.assertRaisesRegex(apk.BuildError, "missing release notes"):
                apk.stage_release_notes(build, "99.99.99")

    def test_shared_tool_discovery_requires_a_compiler(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for name in ("bin/java.exe", "bin/keytool.exe", "aapt2.exe", "zipalign.exe",
                         "lib/apksigner.jar", "lib/d8.jar", f"platforms/android-{apk.TARGET_SDK}/android.jar"):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            args = SimpleNamespace(java_home=temp, sdk=temp, build_tools=temp, ndk=temp)
            with patch.object(apk, "find_ndk", return_value=root):
                with self.assertRaisesRegex(apk.BuildError, "javac"):
                    apk.AndroidTools(args)
                (root / "bin/javac.exe").touch()
                tools = apk.AndroidTools(args)
                self.assertEqual(tools.javac, root / "bin/javac.exe")
                self.assertEqual(tools.d8_jar, root / "lib/d8.jar")


class AndroidArchiveTest(unittest.TestCase):
    def test_windows_local_headers_and_unexpected_corruption(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "base.apk"
            with zipfile.ZipFile(path, "w") as archive:
                archive.writestr("assets/license.txt", b"license")
            data = path.read_bytes().replace(b"assets/license.txt", b"assets\\license.txt", 1)
            path.write_bytes(data)
            apk.normalize_unsigned_apk(path)
            with zipfile.ZipFile(path) as archive:
                self.assertEqual(archive.read("assets/license.txt"), b"license")
                self.assertIsNone(archive.testzip())
            normalized = path.read_bytes()
            apk.normalize_unsigned_apk(path)
            self.assertEqual(path.read_bytes(), normalized)
            broken = normalized.replace(b"assets/license.txt", b"assets/garbage.txt", 1)
            path.write_bytes(broken)
            with self.assertRaises(apk.BuildError):
                apk.normalize_unsigned_apk(path)
            self.assertEqual(path.read_bytes(), broken)


if __name__ == "__main__":
    unittest.main()
