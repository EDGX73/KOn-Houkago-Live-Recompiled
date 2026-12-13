#!/usr/bin/env python3
"""Stage and validate the Windows/Android release assets together; never publish."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import zipfile


def sha256(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def validate_assets(windows, android, version):
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("invalid version")
    desktop = windows / "manifest.json"
    manifest = json.loads(desktop.read_text(encoding="utf-8"))
    if manifest.get("version") != version or not manifest.get("toolchain", "").strip():
        raise ValueError("Windows manifest version/toolchain mismatch")
    files = [desktop]
    for suffix in ("windows", "actualizacion"):
        path = windows / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip"
        with zipfile.ZipFile(path) as archive:
            if archive.testzip() is not None:
                raise ValueError(f"corrupt archive: {path.name}")
            manifests = [name for name in archive.namelist()
                         if name.count("/") == 1 and name.endswith("/manifest.json")]
            if len(manifests) != 1 or json.loads(archive.read(manifests[0])) != manifest:
                raise ValueError(f"internal manifest mismatch: {path.name}")
        files.append(path)
    mobile = android / "manifest-android.json"
    metadata = json.loads(mobile.read_text(encoding="utf-8"))
    apk = android / f"KOn-Houkago-Live-Recompiled-{version}-android.apk"
    if (metadata.get("versionName") != version or metadata.get("apk") != apk.name
            or metadata.get("applicationId") != "com.edgx73.konrecompiled"
            or not isinstance(metadata.get("versionCode"), int) or metadata["versionCode"] <= 0
            or not re.fullmatch(r"[0-9a-fA-F]{64}", metadata.get("signature", ""))
            or metadata.get("size") != apk.stat().st_size
            or metadata.get("sha256", "").lower() != sha256(apk)):
        raise ValueError("Android manifest does not identify the APK")
    return files + [mobile, apk]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--windows-dir", required=True, type=Path)
    parser.add_argument("--android-dir", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    files = validate_assets(args.windows_dir, args.android_dir, args.version)
    if args.out.exists() and any(args.out.iterdir()):
        raise ValueError("output must be empty; previous releases are preserved")
    args.out.mkdir(parents=True, exist_ok=True)
    for source in files:
        shutil.copy2(source, args.out / source.name)
    (args.out / "SHA256SUMS.txt").write_text("".join(
        f"{sha256(path)}  {path.name}\n" for path in sorted(args.out.iterdir())), encoding="utf-8")
    print(f"Prepared {len(files)} assets and SHA256SUMS.txt in {args.out}; not published")


if __name__ == "__main__":
    main()
