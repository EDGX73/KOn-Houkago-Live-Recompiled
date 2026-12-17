"""Compile and run the host-side Android tests in a disposable workspace."""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = "com.edgx73.konrecompiled"
PACKAGE_DIR = Path(*PACKAGE.split("."))
SOURCES = ROOT / "android/app/java"
TESTS = ROOT / "android/tests" / PACKAGE_DIR
DEVICE_ONLY = {"TouchControlsTest"}  # Needs real MotionEvent objects.


def jdk_bin(java_home: Path | None) -> Path:
    if java_home:
        return java_home.resolve() / "bin"
    if home := os.getenv("JAVA_HOME"):
        return Path(home) / "bin"
    for home in sorted((ROOT / "third_party/java").glob("jdk-*"), reverse=True):
        if (home / "bin").is_dir():
            return home / "bin"
    if javac := shutil.which("javac"):
        return Path(javac).parent
    raise SystemExit("JDK required. Set JAVA_HOME or pass --java-home.")


def cache_fixture(folder: Path) -> tuple[list[str], str]:
    """Calculate the expected key independently, including spaces and a missing header."""
    compiler = folder / "compiler"
    source = folder / "unit.cpp"
    header = folder / "header with spaces.h"
    depfile = folder / "unit.d"
    compiler.write_bytes(b"test compiler")
    source.write_bytes(b"int value;")
    header.write_bytes(b"#define VALUE 1")
    deps = [folder / "missing.h", header]
    escaped = [p.as_posix().replace(" ", "\\ ") for p in deps]
    depfile.write_text("unit.o: " + " \\\n ".join(escaped) + "\n", encoding="utf-8")
    flags = "-O2"
    digest = hashlib.sha256()
    for value in (hashlib.sha256(compiler.read_bytes()).hexdigest(), flags,
                  hashlib.sha256(source.read_bytes()).hexdigest()):
        digest.update(value.encode())
    for path in sorted(deps, key=Path.as_posix):
        digest.update(path.as_posix().encode())
        digest.update(hashlib.sha256(path.read_bytes()).hexdigest().encode() if path.exists() else b"missing")
    return [str(compiler), flags, str(source), str(depfile)], digest.hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--java-home", type=Path)
    parser.add_argument("--texture-zip", type=Path, help="optionally check a local pack as well")
    parser.add_argument("--game-pack-dir", type=Path, help="test both locally built game-<abi>.kon files")
    args = parser.parse_args()
    jdk = jdk_bin(args.java_home)
    tests = sorted(p for p in TESTS.glob("*Test.java") if p.stem not in DEVICE_ONLY)
    if not tests:
        raise SystemExit("No host tests found")
    work = ROOT / "work/tests"
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work, prefix="java-") as tmp:
        classes = Path(tmp) / "classes"
        classes.mkdir()
        subprocess.run([jdk / "javac", "-encoding", "UTF-8", "-d", classes, "-sourcepath",
                        os.pathsep.join(map(str, (SOURCES, ROOT / "android/tests"))), *tests],
                       cwd=ROOT, check=True)
        cache_args, expected = cache_fixture(Path(tmp))
        for test in tests:
            command = [jdk / "java", "-ea", f"-Djava.io.tmpdir={tmp}", "-cp", classes,
                       f"{PACKAGE}.{test.stem}"]
            if test.stem == "TuCacheKeyTest":
                result = subprocess.run(command + cache_args + ["16", "4096"], cwd=ROOT,
                                        stdout=subprocess.PIPE, text=True, check=True)
                if result.stdout.splitlines() != [f"key={expected}", "deps=2", "jobs=8"]:
                    raise SystemExit(f"Unexpected cache result: {result.stdout}")
                print("PASS TuCacheKeyTest", flush=True)
                continue
            if test.stem == "TuCacheResumeTest":
                command.extend([*cache_args, expected])
            if test.stem == "TexturePackTest" and args.texture_zip:
                command.append(args.texture_zip.resolve())
            if test.stem == "GamePackTest" and args.game_pack_dir:
                for abi in ("arm64-v8a", "x86_64"):
                    pack = args.game_pack_dir.resolve() / f"game-{abi}.kon"
                    subprocess.run([*command, pack, abi], cwd=ROOT, check=True)
                    print(f"PASS GamePackTest {abi}", flush=True)
                continue
            subprocess.run(command, cwd=ROOT, check=True)
    print(f"PASS {len(tests)} host tests. Device only: {', '.join(sorted(DEVICE_ONLY))}.")


if __name__ == "__main__":
    main()
