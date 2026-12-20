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


def validate_apk_payload(apk):
    """Check the final signed payload, including the on-device compiler sources."""
    manifest = "assets/licenses/MANIFEST.sha256"
    sources = "assets/toolchain/SOURCES/"
    required = {manifest, "assets/NOTICE.txt", "assets/licenses/INVENTORY.md",
                "assets/release_notes.md",
                "lib/arm64-v8a/libkon_runtime.so", "lib/arm64-v8a/libkon_logicpatch.so",
                sources + "kon-logic-patch/logic_rate_patch.cpp",
                sources + "RELINK-KIT/kon-runtime-objects.tar.xz",
                sources + "RELINK-KIT/relink-runtime.py",
                sources + "RELINK-KIT/MANIFEST.sha256"}
    with zipfile.ZipFile(apk) as archive:
        names = [entry.filename for entry in archive.infolist() if not entry.is_dir()]
        if len(set(names)) != len(names):
            raise ValueError("duplicate APK entry")
        payload = {name for name in names if not name.startswith("META-INF/")}
        missing = sorted(required - payload)
        if missing:
            raise ValueError("missing Android payload: " + ", ".join(missing))
        for pattern in (r"ffmpeg-[^/]+\.tar\.xz", r"libiconv-[^/]+\.tar\.gz", r"pspdecrypt[^/]+\.zip"):
            if not any(re.fullmatch(sources + pattern, name) for name in payload):
                raise ValueError("missing Android source archive: " + pattern)
        pending = payload - {manifest}
        for line in archive.read(manifest).decode("utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            digest, _, name = line.partition("  ")
            if name not in pending:
                raise ValueError("invalid or duplicate Android manifest entry: " + name)
            with archive.open(name) as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != digest:
                    raise ValueError("Android payload hash mismatch: " + name)
            pending.remove(name)
        if pending:
            raise ValueError("unlisted Android payload: " + min(pending))


def validate_assets(windows, android, version):
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("invalid version")
    desktop = windows / "manifest.json"
    manifest = json.loads(desktop.read_text(encoding="utf-8"))
    if manifest.get("version") != version or not manifest.get("toolchain", "").strip():
        raise ValueError("Windows manifest version/toolchain mismatch")
    files = [desktop]
    release_notes = {}
    for suffix in ("windows", "actualizacion"):
        path = windows / f"K-On.Houkago.Live.Recompiled-v{version}-{suffix}.zip"
        with zipfile.ZipFile(path) as archive:
            if archive.testzip() is not None:
                raise ValueError(f"corrupt archive: {path.name}")
            manifests = [name for name in archive.namelist()
                         if name.count("/") == 1 and name.endswith("/manifest.json")]
            if len(manifests) != 1 or json.loads(archive.read(manifests[0])) != manifest:
                raise ValueError(f"internal manifest mismatch: {path.name}")
            notes = [name for name in archive.namelist()
                     if name.count("/") == 1 and name.endswith("/novedades.md")]
            if len(notes) != 1:
                raise ValueError(f"missing release notes: {path.name}")
            release_notes[suffix] = archive.read(notes[0])
        files.append(path)
    if release_notes["windows"] != release_notes["actualizacion"]:
        raise ValueError("release notes differ between Windows packages")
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
    validate_apk_payload(apk)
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
