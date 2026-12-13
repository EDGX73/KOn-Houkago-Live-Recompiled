#!/usr/bin/env python3
"""Package the public Android APK (runtime only, no game code).

The APK contains the portable runtime, the PSPRecomp probe, the updater/saves
UI and the licence notices. It contains no ISO, EBOOT, CPK, generated corpus,
pkon.elf or signing key. The game module is built by the player on their own PC
and imported as game.kon.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

import make_android_apk as base

ROOT = base.ROOT
BUILD = ROOT / "build" / "android_public"
OUT = ROOT / "dist" / "android-public"


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--abis", default="arm64-v8a,x86_64")
    parser.add_argument("--version-code", type=int, default=base.DEFAULT_VERSION_CODE)
    parser.add_argument("--out", default=str(OUT))
    parser.add_argument("--skip-build", action="store_true")
    parser.add_argument("--toolchain", help="bundle with lib/<abi>/, toolchain_id.txt, sysroot/ and headers")
    parser.add_argument("--icon", help="square PNG used as launcher icon (default assets/branding/icon_512.png)")
    parser.add_argument("--legal-dir", help="extra licence/NOTICE tree copied to assets/licenses/")
    parser.add_argument("--notice", help="master NOTICE copied to assets/NOTICE.txt")
    parser.add_argument("--source-archive", action="append", default=[],
                        help="copyleft source archive copied to assets/toolchain/SOURCES/")
    parser.add_argument("--source-dir", help="copyleft source tree copied to assets/toolchain/SOURCES/")
    parser.add_argument("--sdk")
    parser.add_argument("--build-tools")
    parser.add_argument("--ndk")
    parser.add_argument("--java-home")
    return parser.parse_args(argv)


def build_runtime(abis: tuple[str, ...], skip: bool, ndk: Path | None = None) -> dict[str, Path]:
    libraries: dict[str, Path] = {}
    for abi in abis:
        build_dir = ROOT / "build" / ("android_arm64" if abi == "arm64-v8a" else "android_x86_64")
        runtime = build_dir / "libkon_runtime.so"
        if not skip:
            base.run([
                str(ROOT / "third_party" / "python_build_deps" / "cmake" / "data" / "bin" / "cmake.exe"),
                "--build", str(build_dir), "--target", "kon_android_runtime", "--parallel", "8",
            ])
        if not runtime.is_file():
            raise base.BuildError(f"missing runtime {runtime}")
        base.sanitize_native_library(runtime, ndk)
        libraries[abi] = runtime
    return libraries


def probes(abis: tuple[str, ...]) -> dict[str, Path]:
    result: dict[str, Path] = {}
    for abi in abis:
        path = ROOT / "build" / "android_apk" / "native" / abi / "libkon_probe.so"
        if path.is_file():
            result[abi] = path
    return result


NATIVE_EXECUTABLES = ("libclang.so", "libld.lld.so", "libkon_psprecomp.so", "libkon_pspdecrypt.so", "libkon_logicpatch.so")


def toolchain_files(toolchain: Path, abis: tuple[str, ...]) -> tuple[str, dict[str, Path]]:
    """Only the executables go to lib/<abi>/.

    Android does not extract names without .so (libz.so.1, libxml2.so.16, ...);
    those libraries travel as assets under assets/toolchain/lib/<abi>/ and are
    found through LD_LIBRARY_PATH after extraction.
    """
    identifier = ""
    id_file = toolchain / "toolchain_id.txt"
    if id_file.is_file():
        identifier = id_file.read_text(encoding="utf-8").strip()
    if not identifier:
        raise base.BuildError(f"missing toolchain_id.txt in {toolchain}")
    files: dict[str, Path] = {}
    for abi in abis:
        directory = toolchain / "lib" / abi
        if not directory.is_dir():
            raise base.BuildError(f"missing {directory}")
        for name in NATIVE_EXECUTABLES:
            source = directory / name
            if not source.is_file():
                raise base.BuildError(f"missing {source}")
            files[f"lib/{abi}/{name}"] = source
    return identifier, files


def stage_toolchain_assets(toolchain: Path, assets: Path) -> None:
    """Full runtime toolchain extracted to files/toolchain on first use."""
    target = assets / "toolchain"
    target.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "android" / "host_symbols.cpp", target / "host_symbols.cpp")
    clang = toolchain / "include" / "clang"
    if clang.is_dir():
        shutil.copytree(clang, target / "clang", dirs_exist_ok=True)
    direct = toolchain / "clang"
    if direct.is_dir():
        shutil.copytree(direct, target / "clang", dirs_exist_ok=True)
    for name in ("sysroot", "psprecomp"):
        source = toolchain / name
        if source.is_dir():
            shutil.copytree(source, target / name, dirs_exist_ok=True)
    for abi_dir in (toolchain / "lib").glob("*"):
        if not abi_dir.is_dir():
            continue
        destination = target / "lib" / abi_dir.name
        destination.mkdir(parents=True, exist_ok=True)
        for library in abi_dir.iterdir():
            if library.is_file() and library.name not in NATIVE_EXECUTABLES:
                shutil.copy2(library, destination / library.name)


def package_apk(base_apk: Path, dex: Path, runtime: dict[str, Path], probe: dict[str, Path],
                extras: dict[str, Path], output: Path) -> None:
    base.normalize_unsigned_apk(base_apk)
    shutil.copy2(base_apk, output)
    with zipfile.ZipFile(output, "a", zipfile.ZIP_DEFLATED) as archive:
        archive.write(dex, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        for abi, library in runtime.items():
            archive.write(library, f"lib/{abi}/libkon_runtime.so", compress_type=zipfile.ZIP_STORED)
        for abi, library in probe.items():
            archive.write(library, f"lib/{abi}/libkon_probe.so", compress_type=zipfile.ZIP_STORED)
        for name, library in extras.items():
            # Deflated: the installer extracts compressed native entries, while
            # STORED ones are left as-is (and non-.so names are then missing).
            archive.write(library, name, compress_type=zipfile.ZIP_DEFLATED)


def finalize_payload_inventory(apk: Path, version_name: str, version_code: int,
                               abis: tuple[str, ...]) -> Path:
    """Describe this payload and hash every member; never embed the APK's own hash."""
    inventory_name = "assets/licenses/INVENTORY.md"
    checksums_name = "assets/licenses/MANIFEST.sha256"
    with zipfile.ZipFile(apk) as archive:
        infos = archive.infolist()
        if len({info.filename for info in infos}) != len(infos):
            raise base.BuildError("cannot inventory duplicate APK entries")
        data = {info.filename: archive.read(info) for info in infos if not info.is_dir()}
    payload = {name for name in data if not name.startswith("META-INF/")}
    payload.update((inventory_name, checksums_name))
    native = sorted(name for name in data if name.endswith((".so", ".so.1", ".so.5", ".so.16")))
    native_rows = "\n".join(
        f"| `{name}` | {len(data[name])} | `{hashlib.sha256(data[name]).hexdigest()}` |"
        for name in native)
    licenses = sorted(name for name in data if name.startswith("assets/licenses/")
                      and name not in (inventory_name, checksums_name))
    source_archives = sorted(name for name in data if name.startswith("assets/toolchain/SOURCES/")
                             and name.endswith((".tar.gz", ".tar.xz", ".zip")))
    sources = "\n".join(f"- `{name}`" for name in source_archives)
    notices = "\n".join(f"- `{name}`" for name in licenses)
    text = (
        "# Inventario del payload de esta APK\n\n"
        f"applicationId: `{base.PACKAGE}`; versionName: `{version_name}`; "
        f"versionCode: **{version_code}**; ABI: `{', '.join(abis)}`.\n\n"
        f"Payload: **{len(payload)} archivos**, sin entradas de firma `META-INF/`. "
        f"Incluye {len(licenses) + 2} archivos bajo `assets/licenses/`.\n\n"
        "Este documento describe los miembros de esta APK, no una APK histórica. "
        "El tamaño y SHA-256 del contenedor firmado y su certificado se publican "
        "en el `manifest-android.json` externo y se verifican con apksigner. "
        "No se incrusta aquí el hash ni el tamaño final de la propia APK, "
        "para evitar una referencia circular.\n\n"
        "## Integridad y rutas\n\n"
        "`assets/licenses/MANIFEST.sha256` usa rutas exactas relativas a la raíz "
        "del ZIP y cubre todos los archivos del payload excepto ese manifiesto. "
        "Su propio hash queda cubierto por la firma y el SHA-256 externo del APK. "
        "No hay rutas relativas al árbol privado de fuentes ni referencias a "
        "herramientas que no se distribuyen.\n\n"
        "## Bibliotecas y ejecutables nativos\n\n"
        "Los tamaños y hashes se calculan de los miembros realmente empaquetados.\n\n"
        "| Entrada APK | Bytes | SHA-256 |\n| --- | ---: | --- |\n"
        + native_rows + "\n\n## Avisos y documentación incluidos\n\n"
        + notices + "\n\n## Fuentes comprimidas incluidas\n\n" + sources + "\n\n"
        "Las recetas y los hashes correspondientes están en "
        "`assets/toolchain/SOURCES/SOURCES.md` cuando se incluye el toolchain. "
        "Las versiones, procedencia y obligaciones se documentan en los avisos "
        "listados; este inventario de contenido no sustituye esa revisión.\n"
    )
    data[inventory_name] = text.encode("utf-8")
    data[checksums_name] = (
        "# SHA-256 de archivos del payload; rutas relativas a la raíz del APK.\n"
        "# Excluye este manifiesto y META-INF/ (firmas).\n"
        + "".join(f"{hashlib.sha256(data[name]).hexdigest()}  {name}\n"
                  for name in sorted(payload) if name != checksums_name)
    ).encode("utf-8")
    output = apk.with_name(apk.stem + "-inventory.apk")
    if output.exists():
        raise base.BuildError(f"inventory output already exists: {output}")
    written = set()
    with zipfile.ZipFile(output, "w") as archive:
        for info in infos:
            archive.writestr(info, data.get(info.filename, b""), compresslevel=9)
            written.add(info.filename)
        for name in (inventory_name, checksums_name):
            if name not in written:
                archive.writestr(name, data[name], compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    return output


def write_update_manifest(output: Path, version_name: str, version_code: int,
                          abis: tuple[str, ...], signature: str, schemes: list[str]) -> Path:
    """Write the metadata required by GithubReleases next to the signed APK."""
    if version_code <= 0 or not re.fullmatch(r"[0-9a-fA-F]{64}", signature):
        raise base.BuildError("update manifest requires a positive versionCode and full certificate SHA-256")
    manifest = {
        "schema": 1,
        "versionCode": version_code,
        "versionName": version_name,
        "applicationId": base.PACKAGE,
        "apk": output.name,
        "sha256": base.sha256_file(output),
        "signature": signature.lower(),
        "size": output.stat().st_size,
        "abi": list(abis),
        "signatureSchemes": schemes,
        "generator": "tools/make_android_public.py",
        "generatedAt": datetime.datetime.now(datetime.timezone.utc)
            .replace(microsecond=0).isoformat().replace("+00:00", "Z"),
    }
    path = output.parent / "manifest-android.json"
    path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return path


def build(args: argparse.Namespace) -> int:
    version_name, _, _, _ = base.read_version_header()
    version_code = args.version_code
    abis = tuple(part.strip() for part in args.abis.split(",") if part.strip())
    for abi in abis:
        if abi not in base.ABI_TRIPLES:
            raise base.BuildError(f"unsupported ABI {abi!r}")
    java_home = base.find_java_home(args.java_home)
    sdk = base.find_sdk(args.sdk)
    build_tools = base.find_build_tools(sdk, args.build_tools)
    ndk = base.find_ndk(args.ndk, sdk)
    android_jar = sdk / "platforms" / f"android-{base.TARGET_SDK}" / "android.jar"
    java_exe = java_home / "bin" / "java.exe"
    javac_exe = java_home / "bin" / "javac.exe"
    keytool = java_home / "bin" / "keytool.exe"
    aapt2 = build_tools / "aapt2.exe"
    zipalign = build_tools / "zipalign.exe"
    apksigner_jar = build_tools / "lib" / "apksigner.jar"
    d8_jar = build_tools / "lib" / "d8.jar"
    for tool in (java_exe, javac_exe, keytool, aapt2, zipalign, apksigner_jar, d8_jar, android_jar):
        if not tool.is_file():
            raise base.BuildError(f"missing build tool: {tool}")

    runtime = build_runtime(abis, args.skip_build, ndk)
    probe = probes(abis)
    for library in probe.values():
        base.sanitize_native_library(library, ndk)
    toolchain_id = ""
    extras: dict[str, Path] = {}
    if args.toolchain:
        toolchain_id, extras = toolchain_files(Path(args.toolchain), abis)
    icon_source = Path(args.icon) if args.icon else None
    if icon_source is not None and not icon_source.is_file():
        raise base.BuildError(f"missing icon: {icon_source}")
    icon, icon_origin = base.icon_bytes(icon_source)
    print(f"version {version_name} (versionCode {version_code}), package {base.PACKAGE}, ABI {', '.join(abis)}")
    print(f"launcher icon: {icon_origin}")
    if toolchain_id:
        print(f"toolchain:    {toolchain_id} ({len(extras)} executables)")
    if BUILD.exists():
        shutil.rmtree(BUILD)
    BUILD.mkdir(parents=True)
    resources = base.stage_resources(BUILD, icon)
    manifest = base.stage_manifest(BUILD, version_name, version_code)
    legal = Path(args.legal_dir) if args.legal_dir else None
    notice = Path(args.notice) if args.notice else None
    licenses = base.stage_licenses(BUILD, legal, notice)
    if toolchain_id:
        target = licenses / "toolchain"
        target.mkdir(parents=True, exist_ok=True)
        (target / "toolchain_id.txt").write_text(toolchain_id + "\n", encoding="utf-8")
        stage_toolchain_assets(Path(args.toolchain), licenses)
    if args.source_archive or args.source_dir:
        sources = licenses / "toolchain" / "SOURCES"
        sources.mkdir(parents=True, exist_ok=True)
        for path_text in args.source_archive:
            path = Path(path_text)
            if not path.is_file():
                raise base.BuildError(f"missing source archive: {path}")
            shutil.copy2(path, sources / path.name)
        if args.source_dir:
            source_dir = Path(args.source_dir)
            if not source_dir.is_dir():
                raise base.BuildError(f"missing source directory: {source_dir}")
            shutil.copytree(source_dir, sources, dirs_exist_ok=True)
    compiled = BUILD / "resources.zip"
    base.run([aapt2, "compile", "--dir", resources, "-o", compiled])
    base_apk = BUILD / "base.apk"
    base.run([
        aapt2, "link", "-o", base_apk, "-I", android_jar, "--manifest", manifest,
        "-R", compiled, "-A", licenses, "--java", BUILD / "gen", "--auto-add-overlay",
    ])
    classes_jar, _ = base.compile_java(javac_exe, android_jar, BUILD)
    dex = base.make_dex(java_exe, d8_jar, android_jar, BUILD, classes_jar)
    unsigned = BUILD / "unsigned.apk"
    package_apk(base_apk, dex, runtime, probe, extras, unsigned)
    unsigned = finalize_payload_inventory(unsigned, version_name, version_code, abis)
    aligned = BUILD / "aligned.apk"
    base.run([zipalign, "-p", "-f", "4", unsigned, aligned])
    password_file = base.ensure_keystore(keytool, None)
    signed = BUILD / f"KOn-Houkago-Live-Recompiled-{version_name}-android.apk"
    signature, schemes = base.sign_apk(java_exe, apksigner_jar, aligned, signed, password_file)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    output = out / signed.name
    shutil.copy2(signed, output)
    base.verify_badging(aapt2, output, version_name, version_code, abis)
    manifest_path = write_update_manifest(output, version_name, version_code, abis, signature, schemes)
    print("")
    print(f"Public APK: {output}")
    print(f"size:       {output.stat().st_size} bytes")
    print(f"sha256:     {base.sha256_file(output)}")
    print(f"signature:  {signature} ({', '.join(schemes)})")
    print(f"manifest:   {manifest_path}")
    return 0


def main(argv: list[str]) -> int:
    try:
        return build(parse_args(argv))
    except base.BuildError as error:
        print(f"error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
