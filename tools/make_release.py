"""Release package: the port without any of the game (no data and no code).
The player's own ISO is installed, and the game's code is translated and
compiled on the player's PC by the launcher (src/launcher.cpp,
src/native_build.hpp), the way ROM-based PC ports work.

Usage: python tools/make_release.py [--out dist] [--no-zip]
Run after building (tools/build_native_probe.ps1 -FullAot, or the
kon_launcher and kon_host targets).

Writes dist/release/K-On Houkago Live Recompiled/ and two zips:
  K-On.Houkago.Live.Recompiled-v<version>-windows.zip        complete (new players)
  manifest.json (also inside the package), the three files of a GitHub release
  K-On.Houkago.Live.Recompiled-v<version>-actualizacion.zip  without the
      compiler and Python (recomp/zig, recomp/python): what the launcher's
      updater downloads when the toolchain did not change (manifest.json).

Package contents:
  K-On Houkago Live Recompiled.exe   the only program to open (installs, builds, plays)
  LEEME.txt / README.txt
  manifest.json                       version and toolchain identity (updater)
  novedades.md                        release notes copied from docs/RELEASE_<version>.md
  recomp/                             toolkit to build the game from the ISO:
    psp_recomp.exe, patches/*.py, include/ (PSPRecomp, MIT), lib/*.a (the port),
    app.res (icon), zig/ (compiler, MIT), python/ (embeddable CPython, PSF),
    kit_id.txt
  tools/pspdecrypt.exe                decrypts the disc's EBOOT (GPLv3)
  third_party/ffmpeg                  FFmpeg libraries (LGPL) and licence
  config/
"""
import argparse, hashlib, json, re, shutil, subprocess, sys, zipfile
import stat
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / 'build/native_full'
ZIG = ROOT / 'third_party/toolchain/zig-x86_64-windows-0.15.2'
ZIG_VERSION = '0.15.2'
PYTHON = ROOT / 'third_party/python_embed/py'
PYTHON_VERSION = '3.12.10'
# Exact LGPL libraries shipped in third_party/ffmpeg/bin (SEC-2): version and
# corresponding source, so the package carries the offer the licence requires.
FFMPEG_VERSION = 'n8.1.3-14-g330caae0c1-20261003'
FFMPEG_COMMIT = '330caae0c1acccd2222edc52a05940c574561ce5'
FFMPEG_SOURCE = f'https://github.com/FFmpeg/FFmpeg/tree/{FFMPEG_COMMIT}'
FFMPEG_BUILD = 'https://github.com/BtbN/FFmpeg-Builds'
NAME = 'K-On Houkago Live Recompiled'

README = '''K-On! Houkago Live!! Recompiled {version} (Windows)

Este paquete NO incluye el juego: se crea en tu PC a partir de tu propia ISO
de PSP, como Ship of Harkinian o los "Recomp" de N64.

INSTALAR Y JUGAR
1. Descomprime esta carpeta donde quieras. Todo se guarda dentro de ella
   (partidas, ajustes, el juego instalado): puedes moverla o copiarla entera.
   Ocupa unos 3-4 GB tras instalar.
2. Abre "K-On Houkago Live Recompiled.exe". Se abre el lanzador previo al
   juego, desde donde puedes configurar FPS, resolucion interna, pantalla
   completa, motor grafico/GPU, idioma, audio, Discord y controles.
3. La primera vez pulsa "Anadir ISO..." (o arrastra tu disco dentro de la
   ventana del lanzador).
   DISCOS COMPATIBLES:
   - ISO o CSO estandar (CISO v1) de PSP "K-On! Hokago Live!!" (ULJM05709):
     tanto la edicion japonesa original como cualquier imagen de PSP con la
     traduccion inglesa ya aplicada (instalador o parche xdelta sobre una
     copia limpia) que conserve el ejecutable (EBOOT.BIN o EBOOT.OLD) y el
     banco de sonido originales.
   - NO son compatibles: la edicion HD de PS3 (BLJM60472 / NPJB40002), otros
     juegos de PSP, archivos comprimidos (ZIP/7z/RAR: extraelos primero),
     parches xdelta sueltos, PBP ni ZSO.
   - Si instalas las dos ediciones compatibles (JP y EN) puedes cambiar el
     idioma directamente en el lanzador.
4. Al pulsar "Jugar", la primera vez y tras cada actualizacion prepara el juego
   para tu PC con barra de progreso dentro del propio lanzador.
5. Tambien puedes usar "--quick-play" si quieres saltar el lanzador.

TEXTURAS HD OPCIONALES
El juego funciona sin paquetes de texturas (no se incluye ninguno). Si tienes
un paquete de reemplazo de texturas en formato PPSSPP (textures.ini con
hash = xxh64 e ignoreAddress = true, mas carpeta textures/ con los PNG),
copialo en "mods\\hd\\" y reinicia el juego. Para desactivarlo, renombra la
carpeta a "mods\\-hd".

ACTUALIZACIONES
El lanzador comprueba en segundo plano si hay una version nueva en GitHub sin
bloquear el inicio. Tus partidas y ajustes se conservan.

JUGAR ONLINE CON UN AMIGO
1. Uno pulsa F8 dentro del juego y "Crear sala". Sale un codigo de sala;
   "Copiar codigo" lo copia para mandarselo al otro.
2. El otro pulsa F8, escribe el codigo y pulsa "Unirse".
3. Los dos entrais en tsuushin! (Local, el icono de la antena) en el menu del
   club: uno crea la banda como lider y el otro se une como miembro.
La primera vez Windows puede preguntar por el Cortafuegos: dale a Permitir.
Si el router de quien crea la sala no abre el puerto (lo explica la ventana F8),
podeis usar el codigo IPv6, una VPN de juego (Radmin VPN, ZeroTier, Tailscale)
con el codigo de red local, o abrir a mano el puerto TCP 41700 en su router.

CONTROLES (F1 los muestra en el juego)
Teclado: flechas, X = Circulo, Z = Cruz, A = Cuadrado, S = Triangulo, Q/W = L/R,
Intro = START, Retroceso = SELECT. Mandos de Xbox, PlayStation, Switch Pro y
genericos funcionan conectandolos. F11: pantalla completa. F8: jugar online.
F3: mostrar u ocultar los FPS.
FPS, resolucion, pantalla completa, motor grafico, idioma y controles:
desde el lanzador previo al abrir "K-On Houkago Live Recompiled.exe".

PROBLEMAS
- Si el juego se cuelga, deja ultimo_fallo.txt en esta carpeta: mandalo.
- Si falla la preparacion, mira recomp_cache\\compilacion.log.
- Para reconstruir el juego desde cero, borra la carpeta recomp_cache.

LICENCIAS
recomp\\zig: MIT. recomp\\python: PSF. recomp\\include: PSPRecomp (MIT).
tools\\pspdecrypt.exe: GPLv3 (codigo fuente en su LEEME).
third_party\\ffmpeg: LGPL v3. Version exacta {ffmpeg} (compilacion BtbN
FFmpeg-Builds, win64-lgpl-shared). Codigo fuente correspondiente:
{ffmpeg_source}
K-On! y Houkago Live!! son de sus propietarios; este proyecto no tiene relacion
con ellos y no incluye ningun contenido del juego.
'''

def version():
    text = (ROOT / 'src/kon_version.h').read_text(encoding='utf-8')
    return re.search(r'#define KON_VERSION_STRING "([^"]+)"', text).group(1)

def copy_zig(to):
    """The compiler without the C libraries of other systems (Linux, macOS...)."""
    def ignore(folder, names):
        rel = Path(folder).relative_to(ZIG).as_posix()
        skip = set()
        if rel == '.': skip |= {'doc', 'README.md'}
        if rel == 'lib': skip |= {'libtsan', 'docs', 'build-web', 'init', 'fuzzer.zig'}
        if rel == 'lib/libc': skip |= {n for n in names if n not in ('mingw', 'include')}
        if rel == 'lib/libc/include': skip |= {n for n in names if n != 'any-windows-any'}
        return skip
    shutil.copytree(ZIG, to, ignore=ignore)
    (to / 'version.txt').write_text(ZIG_VERSION, encoding='ascii')

def tree_hash(paths):
    h = hashlib.sha256()
    for base in paths:
        files = [base] if base.is_file() else sorted(p for p in base.rglob('*') if p.is_file())
        for f in files:
            h.update(f.name.encode()); h.update(hashlib.sha256(f.read_bytes()).digest())
    return h.hexdigest()

def write_zip(archive, out, skip=()):
    with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(out.rglob('*')):
            rel = f.relative_to(out)
            if f.is_file() and not any(rel.as_posix().startswith(s) for s in skip):
                z.write(f, Path(out.name) / rel)
    print(f'Zip: {archive.name} ({archive.stat().st_size // 1048576} MB)')

def audit_release(paths):
    """Nothing is releasable until the publication audit passes (SEC-5)."""
    audit = ROOT / 'tools/audit_public.py'
    for path in paths:
        print(f'Publication audit: {path}')
        result = subprocess.run([sys.executable, str(audit), '--release', str(path), '--quiet'], cwd=ROOT)
        if result.returncode != 0:
            raise SystemExit(f'Publication audit FAILED for {path}; the package is not releasable.')

def check_output(path: Path) -> None:
    """Only replace a recognizable, unused package. Never follow a junction."""
    try:
        info = path.lstat()
    except FileNotFoundError:
        return

    def reject_link(item, meta):
        if stat.S_ISLNK(meta.st_mode) or getattr(meta, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(f'Linked output is not allowed: {item}')

    reject_link(path, info)
    if not stat.S_ISDIR(info.st_mode):
        raise ValueError(f'Not a package directory: {path}')
    allowed = {f'{NAME}.exe', 'LEEME.txt', 'novedades.md', 'manifest.json', 'config', 'recomp', 'tools', 'third_party'}
    pending = [path]
    while pending:
        folder = pending.pop()
        for item in folder.iterdir():
            meta = item.lstat()
            reject_link(item, meta)
            if (folder == path and item.name not in allowed) or folder == path / 'config':
                raise ValueError(f'Preserving existing data: {item}')
            if stat.S_ISDIR(meta.st_mode):
                pending.append(item)
    if not any(path.iterdir()):
        return
    if not (path / f'{NAME}.exe').is_file() or not (path / 'manifest.json').is_file():
        raise ValueError(f'Unrecognized package: {path}')
    manifest = json.loads((path / 'manifest.json').read_text(encoding='utf-8'))
    if not isinstance(manifest, dict) or not manifest.get('version') or not manifest.get('toolchain'):
        raise ValueError(f'Unrecognized manifest: {path}')


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--out', type=Path, default=ROOT / 'dist/release')
    p.add_argument('--no-zip', action='store_true')
    p.add_argument('--ffmpeg-dir', type=Path,
                   help='verified FFmpeg component tree (bin/, LICENSE.txt, README.txt); preserves its notices')
    a = p.parse_args()
    destination = a.out.absolute()
    destination.mkdir(parents=True, exist_ok=True)
    check_output(destination / NAME)
    with tempfile.TemporaryDirectory(dir=destination, prefix='.package-') as tmp:
        staging = Path(tmp)
        build_package(a, staging)
        check_output(destination / NAME)
        replace_outputs(staging, destination)
    print(f'Package in {destination / NAME}')


def replace_outputs(staging: Path, destination: Path) -> None:
    """Keep the previous outputs until every audited replacement is in place."""
    entries = list(staging.iterdir())
    # Keep the originals on disk if recovery itself fails.
    backup = Path(tempfile.mkdtemp(dir=destination, prefix='.previous-'))
    installed = []
    try:
        for item in entries:
            target = destination / item.name
            if target.is_symlink() or (target.exists() and item.is_file() and not target.is_file()):
                raise ValueError(f'Unexpected output: {target}')
            if target.exists():
                target.rename(backup / item.name)
            item.rename(target)
            installed.append(target)
    except BaseException:
        for target in reversed(installed):
            target.rename(staging / target.name)
        for original in backup.iterdir():
            original.rename(destination / original.name)
        backup.rmdir()
        raise
    shutil.rmtree(backup)


def build_package(a, staging: Path):
    ver = version()
    out = staging / NAME
    out.mkdir(parents=True)
    shutil.copy2(BUILD / 'kon_launcher.exe', out / f'{NAME}.exe')
    kit = out / 'recomp'
    (kit / 'lib').mkdir(parents=True)
    for lib in ('libkon_host.a', 'libkon_native_media.a', 'libkon_native_vulkan.a'):
        shutil.copy2(BUILD / lib, kit / 'lib' / lib)
    shutil.copy2(ROOT / 'build/framework/libpsprecomp_core.a', kit / 'lib/libpsprecomp_core.a')
    shutil.copy2(ROOT / 'build/framework/psp_recomp.exe', kit / 'psp_recomp.exe')
    shutil.copytree(ROOT / 'third_party/PSPRecomp/include', kit / 'include')
    shutil.copy2(ROOT / 'third_party/PSPRecomp/LICENSE', kit / 'include/PSPRecomp-LICENSE.txt')
    (kit / 'patches').mkdir()
    shutil.copy2(ROOT / 'tools/apply_logic_rate_patch.py', kit / 'patches/apply_logic_rate_patch.py')
    shutil.copy2(BUILD / 'app.res', kit / 'app.res')
    copy_zig(kit / 'zig')
    shutil.copytree(PYTHON, kit / 'python')
    (kit / 'kit_id.txt').write_text(ver + ' ' + tree_hash([kit / 'lib', kit / 'psp_recomp.exe', kit / 'include', kit / 'patches', kit / 'app.res', kit / 'zig/version.txt']), encoding='ascii')
    (out / 'tools').mkdir()
    shutil.copy2(ROOT / 'third_party/pspdecrypt-bin/pspdecrypt.exe', out / 'tools/pspdecrypt.exe')
    shutil.copy2(ROOT / 'third_party/pspdecrypt-bin/Readme.md', out / 'tools/pspdecrypt-LEEME.md')
    with open(out / 'tools/pspdecrypt-LEEME.md', 'a', encoding='utf-8') as f:
        f.write('\n\nGPLv3. Source code: https://github.com/John-K/pspdecrypt (release 1.0).\n')
    media = out / 'third_party/ffmpeg/bin'
    media.mkdir(parents=True)
    for dll in ('avutil-60.dll', 'avcodec-62.dll', 'avformat-62.dll', 'swresample-6.dll'):
        shutil.copy2((a.ffmpeg_dir or ROOT / 'third_party/ffmpeg') / 'bin' / dll, media / dll)
    shutil.copy2((a.ffmpeg_dir or ROOT / 'third_party/ffmpeg') / 'LICENSE.txt', out / 'third_party/ffmpeg/LICENSE.txt')
    (out / 'third_party/ffmpeg/README.txt').write_text(
        'FFmpeg shared libraries used by K-On! Houkago Live!! Recompiled.\n\n'
        f'Version: {FFMPEG_VERSION} (8.1 branch)\n'
        'Libraries: avutil-60, avcodec-62, avformat-62, swresample-6\n'
        'Binary build: BtbN FFmpeg-Builds, ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip\n'
        f'Build scripts: {FFMPEG_BUILD}\n'
        'Licence: LGPL v3 (see LICENSE.txt in this folder).\n\n'
        'Corresponding source code of these libraries:\n'
        f'  {FFMPEG_SOURCE}\n', encoding='utf-8')
    if a.ffmpeg_dir:
        shutil.copy2(a.ffmpeg_dir / 'README.txt', out / 'third_party/ffmpeg/README.txt')
    (out / 'config').mkdir()
    (out / 'LEEME.txt').write_text(README.format(version=ver, ffmpeg=FFMPEG_VERSION,
                                                 ffmpeg_source=FFMPEG_SOURCE).replace('\n', '\r\n'), encoding='utf-8')
    # Release notes travel with the package so the installed version explains
    # its changes offline once (and the update ZIP replaces this file too).
    shutil.copy2(ROOT / f'docs/RELEASE_{ver}.md', out / 'novedades.md')
    manifest = {'version': ver, 'toolchain': f'zig {ZIG_VERSION}; python {PYTHON_VERSION}'}
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2), encoding='utf-8')
    audited = [out]
    if not a.no_zip:
        stem = f'K-On.Houkago.Live.Recompiled-v{ver}'
        full_zip = staging / f'{stem}-windows.zip'
        update_zip = staging / f'{stem}-actualizacion.zip'
        write_zip(full_zip, out)
        write_zip(update_zip, out, skip=('recomp/zig/', 'recomp/python/'))
        audited += [full_zip, update_zip]
        # Uploaded with the zips: the launcher compares its toolchain with the installed one.
        shutil.copy2(out / 'manifest.json', staging / 'manifest.json')
    # SEC-5: the package is not releasable if the publication audit finds anything.
    audit_release(audited)

if __name__ == '__main__':
    main()
