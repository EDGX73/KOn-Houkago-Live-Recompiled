# Publicación y sincronización con GitHub

Este proyecto se desarrolla en un repositorio privado (historial completo, notas
internas, datos del juego y del autor fuera de Git) y se publica en
[EDGX73/KOn-Houkago-Live-Recompiled](https://github.com/EDGX73/KOn-Houkago-Live-Recompiled)
como una copia exportada. Los dos historiales están separados: en GitHub solo
hay commits de exportación con la dirección anónima de GitHub.

```
repositorio privado ──export_public.py──► copia pública ──git push──► GitHub
        ▲                                   (dist/github/…)              │
        └───────────────import_public.py◄───────── PR fusionados ◄───────┘
```

## Lo que nunca se publica

- Nada del juego: ISO, archivos del disco (`std.cpk`, `snd.cpk`, `EBOOT.BIN`,
  `PARAM.SFO`...), el ejecutable descifrado, el código C++ que se genera a
  partir de él, ejecutables o bibliotecas que lo contengan, partidas,
  capturas, volcados de texturas ni extracciones.
- Nada personal: nombre, correo, usuario de Windows o rutas de su perfil.
- Ningún secreto: tokens, claves privadas.
- La guía de trabajo privada (`AGENTS.md`) y la configuración local de los
  asistentes (`.claude/`). La guía pública procede de `public_overlay/`.

## Controles (antes de cualquier push)

1. **`tools/audit_public.py`**: auditoría de publicación. Bloquea nombres,
   extensiones y formatos del juego (por sus bytes mágicos: ISO, CPK, PRX
   cifrado, PBP, SFO, PSMF, GIM, ELF MIPS), archivos idénticos a los del disco
   (por SHA-256, con el inventario local de las ISO), código traducido del
   juego (símbolos de unidades recompiladas, etiquetas de direcciones),
   binarios en el código fuente, archivos grandes, tablas de bytes incrustadas,
   datos personales, rutas de perfiles de Windows y secretos. Con
   `--git-commits` revisa además autor, committer y mensaje de cada commit
   (exige dirección *no-reply* para los commits del propietario `EDGX73` y
   bloquea sus datos personales; los colaboradores externos pueden usar su
   propio correo público).
   Excepciones justificadas: `tools/audit_allowlist.json`.
2. **`tools/export_public.py`**: exporta `HEAD` (nunca cambios sin confirmar),
   comprueba que GitHub no tenga commits sin importar, audita el árbol en una
   carpeta temporal antes de tocar la copia pública y fuerza a que cada archivo
   exportado se registre (un `.gitignore` ya no puede descartar archivos sin
   avisar). Nunca hace push. `--dry-run` muestra los cambios sin confirmar nada.
3. **Hooks locales** (`tools/install_hooks.py`, que ejecutan `tools/git_hook.py`):
   - repositorio privado, `pre-push`: siempre rechaza (no se sube nunca);
   - copia pública, `pre-commit`: audita lo preparado;
   - copia pública, `pre-push`: audita todos los commits que se van a subir.
   Los hooks llaman a las herramientas del repositorio privado por ruta
   absoluta, así que una copia pública modificada no puede rebajar sus propios
   controles. No usar `--no-verify`.
4. **GitHub Actions** (`.github/workflows/publication-audit.yml` en la copia
   pública): segunda capa sobre cada pull request y push. No sustituye a los
   hooks locales.

## Publicar cambios

```powershell
python tools\export_public.py --dry-run
python tools\export_public.py "Mensaje del commit público"
git -C dist\github\KOn-Houkago-Live-Recompiled show --stat
```

Después se hace `git push` desde `dist\github\KOn-Houkago-Live-Recompiled`
(el usuario o el agente, con la aprobación del usuario); el hook vuelve a auditar.

## Traer lo fusionado en GitHub

Cuando GitHub tiene commits que la copia pública no tiene (pull requests
fusionados, ediciones en la web), `export_public.py` se niega a exportar.

```powershell
python tools\import_public.py --dry-run
python tools\import_public.py
```

Aplica esos cambios al repositorio privado sin confirmarlos (los archivos que
solo existen en la copia pública vuelven a `public_overlay/`), y avanza la
copia pública hasta GitHub. Se revisan, se compilan y prueban con los datos
locales, y se confirman. La siguiente exportación ya no los deshace.

## PSPRecomp

`third_party/` no se publica. PSPRecomp (MIT) se obtiene en la revisión fijada
y se le aplica `patches/psprecomp/kon-port.patch`:

```powershell
python tools\psprecomp_patch.py fetch   # clon público: descargar y parchear
python tools\psprecomp_patch.py write   # privado: tras cambiar third_party/PSPRecomp
python tools\psprecomp_patch.py check   # lo comprueba export_public.py
```

## Releases

Solo con una auditoría satisfactoria y la confirmación expresa del usuario para
el contenido y el destino concretos; con ella, el agente puede hacer el push a
la copia pública y crear la release en GitHub. Este es el flujo vigente para la
versión 0.7.0 (`src/kon_version.h`, `docs/RELEASE_0.7.0.md`); sustituye al de 0.2.0, que usaba `tools\make_android_apk.py`
y redactaba `SHA256SUMS.txt` a mano.

1. Actualizar `KON_VERSION_*` en `src/kon_version.h`, compilar y probar. Las
   notas de la versión están en `docs/RELEASE_X.Y.Z.md` (para 0.7.0,
   `docs/RELEASE_0.7.0.md`): son el cuerpo de la release y deben reflejar solo
   lo comprobado, indicando el dispositivo y el ajuste de cada medida de FPS.
2. Windows: `python tools\make_release.py` genera la carpeta, los dos ZIP y
   `manifest.json` en `dist\release\`, y ejecuta `tools\audit_public.py
   --release` sobre la carpeta y los dos ZIP; si algo falla, aborta y no deja
   un paquete publicable (SEC-5). Repetir la auditoría explícita sobre la
   carpeta y los ZIP para conservar la evidencia con `--json <informe>`.
3. Android: construir la APK pública con `tools\make_android_public.py`, que
   incluye runtime, toolchain, avisos y fuentes correspondientes, pero **sin
   datos ni código del juego** (nada de ISO, EBOOT, CPK, corpus, `pkon.elf`,
   `libkon_game.so`, partidas ni claves). Para la 0.7.0 (ARM64,
   `versionCode` 800 por defecto):

   ```powershell
   python tools\make_android_public.py --abis arm64-v8a `
     --toolchain <carpeta-toolchain> `
     --legal-dir <carpeta-legal> `
     --notice <carpeta-toolchain>\NOTICE.txt `
     --source-dir <carpeta-fuentes> `
     --out <carpeta-salida-android>
   ```

   El script compila o reutiliza (`--skip-build`) `libkon_runtime.so`, añade
   `libkon_probe.so` y el toolchain, copia los avisos a `assets/licenses/`, el
   NOTICE a `assets/NOTICE.txt` y las fuentes a `assets/toolchain/SOURCES/`,
   genera `assets/licenses/INVENTORY.md` y `MANIFEST.sha256`, firma con la
   clave local privada y escribe la APK
   `KOn-Houkago-Live-Recompiled-0.7.0-android.apk` y
   `manifest-android.json` (versión, `versionCode`, ABI, tamaño, SHA-256,
   firma y esquemas) en la carpeta de salida. `--abis` admite `x86_64` para el
   emulador; la APK pública de release es `arm64-v8a`.
4. Empaquetar y validar los activos juntos con `tools\prepare_release_assets.py`;
   la carpeta de destino debe estar vacía y las releases anteriores se
   conservan:

   ```powershell
   python tools\prepare_release_assets.py `
     --windows-dir dist\release `
     --android-dir <carpeta-salida-android> `
     --out <carpeta-lista-release> `
     --version 0.7.0
   ```

   Comprueba los manifiestos de Windows y de Android, la integridad de los dos
   ZIP y que su `manifest.json` interno coincide, y el payload completo de la
   APK (`MANIFEST.sha256`, `NOTICE.txt`, `INVENTORY.md`, `libkon_runtime.so` y
   `libkon_logicpatch.so`, fuentes de FFmpeg, libiconv y pspdecrypt, parche de
   FPS y `RELINK-KIT`). Copia los cinco activos y escribe `SHA256SUMS.txt`:
   **seis archivos** en total. No publica nada.
5. Auditar los seis activos antes de exportar o subir:

   ```powershell
   python tools\audit_public.py --release <carpeta-lista-release> --json <informe.json>
   ```

   `--release` revisa los seis archivos y abre los ZIP y la APK, incluidos sus
   ZIP internos; debe terminar en código 0 con cero hallazgos. Si se necesita
   evidencia separada, repetir el mismo comando sobre cada uno de los seis
   activos. Esto no sustituye la auditoría del árbol ni de los commits al
   exportar.
6. Exportar y hacer push a la copia pública como se indica arriba; el hook
   audita de nuevo. Solo después, con la confirmación expresa del usuario y
   las notas de `docs/RELEASE_X.Y.Z.md`, crear la release `vX.Y.Z` en GitHub
   **sin marcar borrador ni pre-release** (los actualizadores ignoran ambas),
   adjuntando los seis archivos:

   - `K-On.Houkago.Live.Recompiled-vX.Y.Z-windows.zip`
   - `K-On.Houkago.Live.Recompiled-vX.Y.Z-actualizacion.zip`
   - `manifest.json`
   - `KOn-Houkago-Live-Recompiled-X.Y.Z-android.apk`
   - `manifest-android.json`
   - `SHA256SUMS.txt`

   **Título y notas.** El título de la release lleva siempre un resumen corto
   en inglés de los cambios principales, igual que el título del commit de
   exportación: `K-On! Houkago Live!! Recompiled X.Y.Z: <resumen>`.
   `docs/RELEASE_X.Y.Z.md` no repite ese título: GitHub ya lo muestra encima
   de las notas. El archivo empieza directamente por el texto o por un
   encabezado `##`, sin ningún encabezado `#`.

   Comprobar después que los seis activos descargados de GitHub coinciden en
   tamaño y SHA-256 con `SHA256SUMS.txt`. Ejemplo para la 0.7.0
   **cuando se apruebe publicarla** (no ejecutado; las notas son
   `docs\RELEASE_0.7.0.md`):

   ```powershell
   gh release create v0.7.0 `
     "<carpeta-lista-release>\K-On.Houkago.Live.Recompiled-v0.7.0-windows.zip" `
     "<carpeta-lista-release>\K-On.Houkago.Live.Recompiled-v0.7.0-actualizacion.zip" `
     "<carpeta-lista-release>\manifest.json" `
     "<carpeta-lista-release>\KOn-Houkago-Live-Recompiled-0.7.0-android.apk" `
     "<carpeta-lista-release>\manifest-android.json" `
     "<carpeta-lista-release>\SHA256SUMS.txt" `
     --title "K-On! Houkago Live!! Recompiled 0.7.0: 60/120 FPS timing fixes, Android screen sync, hardware Vulkan and less heat" `
     --notes-file "docs\RELEASE_0.7.0.md"
   ```

   Sin CLI: GitHub → *Releases* → *Draft a new release* → etiqueta `vX.Y.Z` →
   título con resumen → adjuntar los seis archivos → pegar el contenido de `docs/RELEASE_X.Y.Z.md`
   → *Publish release*.

La release requiere subir antes la copia pública (`git push`) y que el hook
vuelva a auditar. Sin ese push los actualizadores no ven nada nuevo. Después
se puede comprobar la actualización real desde la última versión publicada
(0.6.1) a la nueva.

## Auditoría de la release v0.1.0 (2026-10-20)

Los tres archivos publicados coinciden byte a byte (SHA-256 de GitHub) con
los locales. `audit_public.py --release` revisó 16.149 archivos (paquete
descomprimido y dentro de los dos ZIP): sin datos del juego, sin código
traducido del juego, sin datos personales ni secretos. Las bibliotecas del
port contienen solo objetos del runtime (`boot_probe`, red, mandos, Vulkan,
medios y PSPRecomp). Excepciones aceptadas y revisadas:

- `recomp/patches/apply_logic_rate_patch.py`: el parche de FPS incluye unas
  veinte instrucciones sueltas traducidas como anclas (por ejemplo
  `L_088EAC44`, `li v0,2`) para modificar el código que genera el PC del jugador.
- `recomp/python/python312.dll`: CPython oficial; la ruta de perfil de ejemplo
  es de las fuentes de CPython (un usuario de ejemplo llamado Barney).
- `recomp/zig/lib/std/...`: biblioteca estándar de Zig; rutas de ejemplo en pruebas.
- FFmpeg (`avformat-62.dll`) contiene los encabezados PEM como constantes,
  sin ninguna clave (la regla ya distingue una clave real).

Puntos para decidir (no técnicos): el icono es una versión posterizada de
ilustraciones de las protagonistas; `pspdecrypt` (GPLv3, publicado por su
autor) necesita claves de la consola para descifrar. FFmpeg (LGPL) ya incluye
en el paquete su versión exacta y el enlace a su código fuente desde 0.1.1.

## Auditoría de la release v0.1.1 (2026-10-25)

`tools/make_release.py` ejecutó la auditoría automática (SEC-5) sobre la carpeta
y los dos ZIP; las tres pasaron. Evidencia explícita en
`analysis/release_011_package_audit.json`, `analysis/release_011_windows_audit.json`
y `analysis/release_011_update_audit.json`.

- Carpeta del paquete (8.059 archivos): 0 hallazgos, 0 avisos; 3 excepciones
  aceptadas (`recomp/patches/apply_logic_rate_patch.py` game-code,
  `recomp/python/python312.dll` y `recomp/zig/lib/std/Build/Cache/DepTokenizer.zig`
  personal-path). Inventario: 19 archivos del disco.
- ZIP completo (8.060 archivos): 0 hallazgos, 0 avisos; las mismas 3 excepciones.
- ZIP de actualización (32 archivos): 0 hallazgos, 0 avisos; 1 excepción
  (el parche de FPS).
- SHA-256: windows `55400541c0b278b2327339a67d78a9a2d60b4b25b9e7cb3b9ffe840c8e5c6083`,
  actualización `17a3130a6a05bee8fc9b622c6c2353b11e406868ab523f97a9c819e39a6bdcd9`,
  manifest `97514805c3bd3699dcb8a16f492d33e6ae80a811f080c9b9afade3c35d1da610`.

El paquete incluye la versión exacta de FFmpeg
(`n8.1.3-14-g330caae0c1-20261003`), su licencia LGPL y el enlace al código
fuente correspondiente, además de la ayuda F1 escalable y los avisos de la
ventana F8 de esta versión.

## Auditoría de la release v0.2.0 (2026-10-26)

Windows: `tools/make_release.py` auditó la carpeta y los dos ZIP; las tres
pasaron. Evidencia: `analysis/release_020_package_audit.json`,
`analysis/release_020_windows_audit.json` y `analysis/release_020_update_audit.json`.

- Carpeta del paquete (8.059 archivos): 0 hallazgos, 0 avisos; 3 excepciones
  aceptadas (parche de FPS, CPython embebido y una ruta de ejemplo de Zig).
- ZIP completo (8.060 archivos): 0 hallazgos, 0 avisos; las mismas 3.
- ZIP de actualización (32 archivos): 0 hallazgos, 0 avisos; 1 excepción.
- SHA-256: windows
  `9aff9d89c5af76409f342356cab6fad0051ec7bf9a9ba71cce5f77c14e9f03d4`,
  actualización `cc2d307c0fd4c9f8a6c2f81a1a9b31f34382a8c1ad5d52522bc3a56a338bd404`,
  `manifest.json` `88b4800f55367e83c20242ad039254789463dbe645978ab3c85f6bb345d9f412`.

Android: la auditoría abre la APK y comprueba cada entrada; evidencia en
`analysis/release_020_android_audit.json` (11 archivos, 0 hallazgos, 0 avisos,
0 excepciones). El `manifest-android.json` también pasa.

- APK: `KOn-Houkago-Live-Recompiled-0.2.0-android.apk`, 1.536.809 B,
  `com.edgx73.konrecompiled`, versionCode 200/0.2.0, minSdk 26/targetSdk 36,
  arm64-v8a + x86_64. Solo Activity/recursos, avisos MIT, `libkon_probe.so`
  (PSPRecomp, MIT) y firma; **sin ISO, EBOOT, std.cpk, snd.cpk, corpus generado
  ni partidas**.
- SHA-256 de la APK:
  `d74238e527a7687a4a33b33cfefd89f7f53771b83c03472ebe4200e04ba5ee93`;
  `manifest-android.json`
  `45391b369e034786f1e9dbd0f21140bed799ba4e599ccfbea830bfac52cb46f0`.
- Firma: certificado `de97f1bad384f757a2a909b1da3afbf2977954f0bf1a05f9bf08d594eef43656`
  (esquemas v2/v3; v1 en `META-INF` para API 26–27). La clave privada
  `config/android-test.keystore` y su `.pass` están ignoradas por Git: **no se
  publican**. Hay que conservarlas y usar la misma clave en cada APK futura;
  si se pierde, Android no puede actualizar en sitio y habría que desinstalar.

En 0.2.0 la **APK jugable personal** (runtime + corpus + `pkon.elf`) se
generaba en el PC con `tools/make_android_playable.py`; contiene código del
juego y **no se sube** a GitHub. La release pública de 0.2.0 mantuvo la APK
base; la receta vigente desde 0.3.0 es la de `tools/make_android_public.py`
descrita en «Releases», con preparación en el dispositivo y sin datos ni
código del juego en la APK.

Prueba de actualización con los activos reales (26 oct.): la **0.1.0
publicada** y una 0.1.1 local se actualizaron a 0.2.0 desde un servidor que
servía el ZIP completo, el de actualización y `manifest.json` reales. El
launcher descargó solo `-actualizacion.zip` (toolchain idéntico), se reinició
como 0.2.0 y conservó `config/` y `userdata/` con los mismos SHA-256;
`recomp_cache` quedó limpio. La 0.1.1 nunca publicada no hace falta: 0.1.0
actualiza directamente a 0.2.0. Evidencia en
`analysis/release_020_windows_update_010_test.md` y
`analysis/release_020_windows_update_test.md`. Falta repetirlo desde la release
publicada en GitHub.

Prueba de actualización Android (26 oct.): la app 0.2.0 de prueba (versionCode
200) encontró una 0.2.1 local (201), descargó el APK, verificó SHA-256 y firma,
abrió el instalador del sistema y se actualizó conservando los datos de la app
(`firstInstallTime` intacto y archivos de `files/` sin cambios). El APK
publicado usa HTTPS y no es debuggable; la prueba usó HTTP y un APK de prueba
firmado con la misma clave. Evidencia en
`analysis/release_020_android_update_test.md`. Falta la prueba real desde
GitHub con una versión posterior.

Activos de la release `v0.2.0` (los cinco más `SHA256SUMS.txt`):

- `K-On.Houkago.Live.Recompiled-v0.2.0-windows.zip`
- `K-On.Houkago.Live.Recompiled-v0.2.0-actualizacion.zip`
- `manifest.json`
- `KOn-Houkago-Live-Recompiled-0.2.0-android.apk`
- `manifest-android.json`

La APK 0.2 es la base pública (actualizador, partidas y diagnóstico); el juego
completo en Android sigue en integración. El juego jugable de la 0.2 es el de
Windows.
