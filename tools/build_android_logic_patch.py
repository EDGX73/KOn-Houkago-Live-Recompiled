#!/usr/bin/env python3
"""Build the on-device FPS patcher from versioned source using the local NDK."""
import argparse
import json
from pathlib import Path
import subprocess

import make_android_apk as base


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--abis", default="arm64-v8a,x86_64")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--sdk")
    parser.add_argument("--ndk")
    args = parser.parse_args()
    sdk = base.find_sdk(args.sdk)
    ndk = base.find_ndk(args.ndk, sdk)
    compiler = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang++.exe"
    source = base.ROOT / "tools/logic_rate_patch.cpp"
    manifest = {"source_sha256": base.sha256_file(source), "binaries": {}}
    for abi in args.abis.split(","):
        if abi not in base.ABI_TRIPLES:
            raise base.BuildError(f"unsupported ABI: {abi}")
        output = args.out / abi / "libkon_logicpatch.so"
        output.parent.mkdir(parents=True, exist_ok=True)
        target = "aarch64-linux-android29" if abi == "arm64-v8a" else "x86_64-linux-android29"
        command = [str(compiler), "--target=" + target, "-std=c++20", "-O2", "-g0",
                   "-fPIE", "-pie", "-static-libstdc++", "-ffile-prefix-map=" + str(base.ROOT) + "/=",
                   str(source), "-o", str(output)]
        subprocess.run(command, cwd=base.ROOT, check=True)
        manifest["binaries"][abi] = {"sha256": base.sha256_file(output), "target": target}
    (args.out / "logicpatch-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
