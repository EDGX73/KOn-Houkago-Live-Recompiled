import importlib.util
from pathlib import Path
import tempfile
import unittest
import zipfile

SPEC = importlib.util.spec_from_file_location("android_apk", Path(__file__).parents[1] / "make_android_apk.py")
apk = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(apk)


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
