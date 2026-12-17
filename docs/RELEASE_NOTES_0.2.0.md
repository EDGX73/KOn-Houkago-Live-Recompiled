# K-On! Houkago Live!! Recompiled 0.2.0

> **Notas históricas de la primera APK base.** Una candidata posterior de
> la misma serie para ARM64 añadió la preparación desde la ISO en el móvil.
> Las pruebas iniciales en un Galaxy S24 no acreditan el rendimiento en
> otros dispositivos. Para instalar la versión actual consulta el
> [README](../README.md).

Segunda versión pública del port nativo. **El juego jugable de esta entrega es
el de Windows**; Android incluye por primera vez una APK pública con
actualizador y partidas, pero la integración del juego completo sigue en curso.

## Windows

Descarga `K-On.Houkago.Live.Recompiled-v0.2.0-windows.zip`, descomprímelo y
abre `K-On Houkago Live Recompiled.exe`. Elige tu propia ISO (japonesa
ULJM05709 o la traducción inglesa). El paquete no incluye el juego.

- **Glifos corregidos**: los botones ya no salen cuadrados, la X del cartel
  «PUSH» queda dentro del círculo y CHECK! conserva su aro.
- **Menú de canciones**: la espera de «PLEASE WAIT» pasa de ~6,4 s a ~1,2 s a
  165 FPS y se mantiene constante a cualquier tasa de refresco.
- **Menú de actualizaciones**: el lanzador comprueba GitHub al arrancar y
  también con `--check-updates`; muestra notas, progreso y permite actualizar,
  posponer u omitir la versión. `config/` y `userdata/` (ajustes y partidas) no
  se tocan.

## Android

Descarga `KOn-Houkago-Live-Recompiled-0.2.0-android.apk`. Requiere Android 8.0
o superior (API 26) y está firmada para instalar sobre versiones futuras.

Incluye:

- Actualizador desde GitHub con comprobación de versión, SHA-256 y firma, e
  instalación con `PackageInstaller`. Las partidas no se borran al actualizar.
- Exportación e importación de partidas por el selector de archivos del sistema.
- Diagnóstico del núcleo PSPRecomp (decodificador, memoria, DEFLATE, NID y
  SHA-256).

**Aviso importante:** la 0.2 de Android es una base pública. Todavía no carga
la ISO ni reproduce el juego; esa integración (ventana, Vulkan, audio, entrada
y montaje de CPK) está en curso y llegará en una próxima versión. No contiene
ISO, EBOOT, `std.cpk`, `snd.cpk`, código generado, partidas ni claves.

El repositorio incluye `tools/make_android_playable.py` para generar una
**APK jugable personal** en el PC con la ISO del jugador (runtime + corpus
generado + `pkon.elf`). Esa APK contiene código del juego y **no se publica**;
la APK de esta release sigue siendo la base pública.

## Actualizaciones

- Windows: el lanzador consulta la última release estable y descarga el paquete
  `-actualizacion.zip` (o el completo si cambia el toolchain). Conserva
  `config/` y `userdata/`.
- Android: la app busca releases con APK y manifiesto, verifica el SHA-256 y la
  firma, y abre el instalador del sistema. Conserva los datos de la app.

## Archivos y SHA-256

```
9aff9d89c5af76409f342356cab6fad0051ec7bf9a9ba71cce5f77c14e9f03d4  K-On.Houkago.Live.Recompiled-v0.2.0-windows.zip
cc2d307c0fd4c9f8a6c2f81a1a9b31f34382a8c1ad5d52522bc3a56a338bd404  K-On.Houkago.Live.Recompiled-v0.2.0-actualizacion.zip
88b4800f55367e83c20242ad039254789463dbe645978ab3c85f6bb345d9f412  manifest.json
d74238e527a7687a4a33b33cfefd89f7f53771b83c03472ebe4200e04ba5ee93  KOn-Houkago-Live-Recompiled-0.2.0-android.apk
45391b369e034786f1e9dbd0f21140bed799ba4e599ccfbea830bfac52cb46f0  manifest-android.json
```

Descarga solo `-windows.zip` en Windows y `-android.apk` en Android; los
manifiestos y el `-actualizacion.zip` los usan los actualizadores.

## English summary

Second public release. The playable game is the Windows build. Fixes squared
button glyphs, the PUSH X and the slow song-menu load; adds an update dialog to
the Windows launcher and a GitHub auto-updater to the new Android app.
**The Android 0.2 APK is a base (updater, save export/import, core
diagnostics): it does not play the game yet.** No game data is included.
