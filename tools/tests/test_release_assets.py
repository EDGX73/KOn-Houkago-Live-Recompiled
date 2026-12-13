import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

SPEC = importlib.util.spec_from_file_location("release_assets", Path(__file__).parents[1] / "prepare_release_assets.py")
assets = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(assets)


class ReleaseAssetsTest(unittest.TestCase):
    def test_missing_manifest_and_wrong_apk_are_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            version = "0.3.0"
            desktop = {"version": version, "toolchain": "test compiler"}
            for suffix in ("windows", "actualizacion"):
                with zipfile.ZipFile(root / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip", "w") as archive:
                    archive.writestr("port/manifest.json", json.dumps(desktop))
            apk = root / f"KOn-Houkago-Live-Recompiled-{version}-android.apk"
            apk.write_bytes(b"fixture apk")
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


if __name__ == "__main__":
    unittest.main()
