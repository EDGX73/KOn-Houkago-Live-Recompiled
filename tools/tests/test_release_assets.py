import importlib.util
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

SPEC = importlib.util.spec_from_file_location("release_assets", Path(__file__).parents[1] / "prepare_release_assets.py")
assets = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(assets)


class ReleaseAssetsTest(unittest.TestCase):
    def write_apk(self, path, omit="", corrupt=""):
        entries = ["assets/NOTICE.txt", "assets/licenses/INVENTORY.md",
                   "assets/release_notes.md",
                   "lib/arm64-v8a/libkon_runtime.so", "lib/arm64-v8a/libkon_logicpatch.so"]
        entries += ["assets/toolchain/SOURCES/" + name for name in (
            "ffmpeg-8.1.tar.xz", "libiconv-1.19.tar.gz", "pspdecrypt-source.zip",
            "kon-logic-patch/logic_rate_patch.cpp", "RELINK-KIT/kon-runtime-objects.tar.xz",
            "RELINK-KIT/relink-runtime.py", "RELINK-KIT/MANIFEST.sha256")]
        checksums = []
        with zipfile.ZipFile(path, "w") as archive:
            for name in entries:
                if name == omit:
                    continue
                data = name.encode()
                archive.writestr(name, b"changed" if name == corrupt else data)
                checksums.append(f"{hashlib.sha256(data).hexdigest()}  {name}\n")
            archive.writestr("assets/licenses/MANIFEST.sha256", "".join(checksums))

    def test_incomplete_or_modified_android_payload(self):
        with tempfile.TemporaryDirectory() as temp:
            apk = Path(temp) / "test.apk"
            self.write_apk(apk, omit="assets/toolchain/SOURCES/ffmpeg-8.1.tar.xz")
            with self.assertRaisesRegex(ValueError, "source archive"):
                assets.validate_apk_payload(apk)
            self.write_apk(apk, omit="assets/toolchain/SOURCES/RELINK-KIT/relink-runtime.py")
            with self.assertRaisesRegex(ValueError, "missing Android payload"):
                assets.validate_apk_payload(apk)
            self.write_apk(apk, corrupt="lib/arm64-v8a/libkon_runtime.so")
            with self.assertRaisesRegex(ValueError, "hash mismatch"):
                assets.validate_apk_payload(apk)

    def test_missing_manifest_and_wrong_apk_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            version = "0.3.0"
            desktop = {"version": version, "toolchain": "test compiler"}
            for suffix in ("windows", "actualizacion"):
                with zipfile.ZipFile(root / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip", "w") as archive:
                    archive.writestr("port/manifest.json", json.dumps(desktop))
                    archive.writestr("port/novedades.md", "## English\n\n- Notes\n")
            apk = root / f"KOn-Houkago-Live-Recompiled-{version}-android.apk"
            self.write_apk(apk)
            metadata = {"versionName": version, "versionCode": 300, "apk": apk.name,
                        "applicationId": "com.edgx73.konrecompiled", "signature": "a" * 64,
                        "size": apk.stat().st_size, "sha256": assets.sha256(apk)}
            mobile = root / "manifest-android.json"
            mobile.write_text(json.dumps(metadata))
            with self.assertRaises(FileNotFoundError):
                assets.validate_assets(root, root, version)
            (root / "manifest.json").write_text(json.dumps(desktop))
            self.assertEqual(len(assets.validate_assets(root, root, version)), 5)
            apk.write_bytes(b"different apk")
            with self.assertRaises(ValueError):
                assets.validate_assets(root, root, version)

    def test_release_notes_are_required_in_both_windows_zips(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            version = "0.9.0"
            desktop = {"version": version, "toolchain": "test compiler"}
            for suffix in ("windows", "actualizacion"):
                with zipfile.ZipFile(root / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip", "w") as archive:
                    archive.writestr("port/manifest.json", json.dumps(desktop))
                    if suffix == "windows":
                        archive.writestr("port/novedades.md", "## English\n\n- Notes\n")
            (root / "manifest.json").write_text(json.dumps(desktop))
            with self.assertRaisesRegex(ValueError, "missing release notes"):
                assets.validate_assets(root, root, version)
            for suffix in ("windows", "actualizacion"):
                with zipfile.ZipFile(root / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip", "w") as archive:
                    archive.writestr("port/manifest.json", json.dumps(desktop))
                    archive.writestr("port/novedades.md", "## English\n\n- Notes\n" if suffix == "windows"
                                     else "## English\n\n- Other\n")
            with self.assertRaisesRegex(ValueError, "release notes differ"):
                assets.validate_assets(root, root, version)


if __name__ == "__main__":
    unittest.main()
