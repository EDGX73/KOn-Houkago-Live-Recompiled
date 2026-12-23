# K-On! Houkago Live!! Recompiled

![icono](assets/branding/icon_1024.png)

Port nativo para Windows y Android de **K-On! Hōkago Live!!** (PSP), hecho por
recompilación estática: el código del juego original se traduce a C++ y se
compila en el dispositivo del jugador. En Windows incluye gráficos Vulkan, FPS
altos y resoluciones de PC; en Android funciona con compilación en el propio
teléfono (ARM64).

**Este proyecto no incluye el juego.** Ni sus datos ni su código: todo se crea
en tu dispositivo a partir de tu propia ISO, igual que Ship of Harkinian o los
"Recomp" de N64.

*English: native Windows and Android port of K-On! Houkago Live!! (PSP) by
static recompilation. No game data or code is included: bring your own ISO
(PSP ULJM05709, Japanese or a compatible pre-patched English PSP image).
The PS3 HD edition, archives and standalone patches cannot be used as the
game disc. The development build also accepts standard CISO v1 files.
If the English translation fails, test a clean Japanese PSP ISO first,
then apply the PSP installer or xdelta patch to a fresh copy. Choose the
resulting ISO. If it still fails, report the exact error, app version and
patch method without uploading game files.
Updates install themselves from this repository's releases.*

Versión actual **0.8.2 beta**. Notas completas en
[docs/RELEASE_0.8.2.md](docs/RELEASE_0.8.2.md) e historial en
[docs/CHANGELOG.md](docs/CHANGELOG.md).

La 0.8.2 reduce el trabajo gráfico en Vulkan durante las canciones en Windows
y Android, y corrige el modo Reloj de Yui y un aviso del mando en *Let's Go*.
En Windows, tras actualizar pulsa **Preparar y jugar**; en Android, instala el
APK encima y pulsa **Preparar juego** si la aplicación lo pide.

## ¿Qué archivo elijo?

Usa tu copia de **K-On! Hōkago Live!! para PSP, ULJM05709**. Windows y
Android aceptan **ISO** y **CSO estándar (CISO v1)**.

| Si tienes… | Qué hacer |
|---|---|
| Una ISO japonesa de PSP | Selecciónala directamente. Conserva una copia limpia. |
| La traducción inglesa de PSP | Aplica el parche del instalador o xdelta a una copia limpia siguiendo sus instrucciones. Elige la **ISO resultante**. El ejecutable original y el banco de sonido deben conservarse. Algunas variantes pueden fallar. |
| Un ZIP, 7z o RAR | Extráelo antes de seleccionar el disco. Cambiar la extensión no convierte el archivo. |
| La edición HD de PS3 (BLJM60472 o NPJB40002), PKG o PBP | Necesitas el disco de **PSP ULJM05709**. La edición de PS3 es incompatible. |
| Un paquete de texturas HD | Es opcional y se instala por separado. Necesitas igualmente el disco de PSP. |

Si la traducción falla, prueba primero la ISO japonesa sin modificar. Si esta
funciona, vuelve a aplicar el parche sobre una copia limpia. Al comunicar un
fallo incluye la versión del programa, el método de parcheado y el mensaje
exacto. No adjuntes el juego ni los archivos extraídos.

## Descargar y jugar en Android (ARM64)

1. Descarga `KOn-Houkago-Live-Recompiled-0.8.2-android.apk` desde la
   [última release](../../releases/latest) e instálala (si ya tenías una versión anterior,
   instálala encima sin desinstalar para conservar tus datos y partidas).
2. Pulsa **Elegir ISO…** y selecciona la imagen de PSP indicada arriba.
3. Pulsa **Preparar juego en el teléfono…** para traducir y compilar el módulo
   localmente en el dispositivo (tarda unos minutos y funciona en segundo plano;
   solo se hace una vez o tras actualizar). Como alternativa puedes importar un
   `game.kon` generado en tu PC con esa misma ISO.
4. Pulsa **Jugar**. No compartas tu ISO ni el módulo generado.

En Android, deja marcado **Automático (recomendado)**: usa los hercios de la
pantalla y la máxima resolución que vaya fluida. Si prefieres fijar 60 FPS,
elige 60 y 2× (o 1× si notas tirones). Si Vulkan da problemas, selecciona el
motor por CPU. Si Android limita la pantalla a 60 Hz, la app lo avisa: activa
la opción de pantalla fluida (Smooth Display) en los ajustes del sistema. En la
AYN Thor se llama «Pantalla fluida» y está en Ajustes > Pantalla. En **Ajustes**
puedes personalizar el contador de FPS (posición, tamaño y fondo); en
**Controles** puedes probar varias pulsaciones a la vez, ajustar el tamaño, la
altura y la opacidad del diseño táctil o configurar un mando físico.

## Descargar y jugar en Windows

1. Descarga `K-On.Houkago.Live.Recompiled-v<versión>-windows.zip` de la
   [última release](../../releases/latest) y descomprímelo donde quieras.
   Todo se guarda dentro de esa carpeta (partidas, ajustes, el juego
   instalado): se puede mover o copiar entera.
2. Abre `K-On Houkago Live Recompiled.exe`.
3. Añade tu ISO de PSP desde el lanzador. Si instalas las dos imágenes
   compatibles puedes cambiar el idioma desde el lanzador.
4. Después prepara el juego para tu PC: traduce y compila su código. Tarda
   unos minutos y solo pasa la primera vez y tras cada actualización.
5. Elige FPS, resolución, contador de FPS, audio y controles antes de pulsar
   **Jugar**, o deja marcado **Automático (recomendado)** para que use los
   hercios del monitor y la mayor resolución fluida. Para saltarte el lanzador
   y usar los ajustes guardados, añade `--quick-play`.

Al abrirlo mira si hay una versión nueva en las releases de este repositorio y
pregunta si actualizar (descarga solo lo que cambia; tus partidas se
conservan). Tras actualizar, el lanzador se abre de nuevo; pulsa
**Preparar y jugar** y solo recompila lo necesario. `updates=0` en
`config/settings.ini` lo desactiva.

Requisitos: Windows 10 u 11 de 64 bits, una GPU con Vulkan y unos 4 GB libres.

## Qué incluye

- 30, 60, 120 y 165 FPS reales con la lógica a la velocidad original, y
  resolución interna hasta 1088p; interfaz 2D nítida (las texturas 3D siguen a
  resolución original; G-1 pendiente).
- Japonés e inglés seleccionables en Ajustes.
- Interfaz en español o inglés; menú durante la partida (F1 o Start + Select),
  estadísticas en pantalla e informe de fallos con vista previa.
- Calidad automática de vídeo: mide el refresco real de la pantalla y el
  rendimiento para ajustar FPS y resolución.
- Mandos de Xbox, PlayStation, Switch Pro y genéricos, con los iconos del
  botón en menús, notas y ayuda (quedan pantallas por cubrir: historia y otros
  modos); teclado y reasignación de botones.
- Multijugador en banda por red local y **online con código de sala** (F8).
- Estado en Discord con la canción que tocas.
- Mods de archivos y de texturas.

Estado: beta. Probado en AMD Radeon 780M y, en pruebas puntuales, NVIDIA RTX
5050; la revisión final de NVIDIA está pendiente. Intel no se ha probado. Ver
el [roadmap](docs/ROADMAP.md) para lo comprobado y lo pendiente.

## Mandos y teclado

Teclado: flechas, Z (✕), X (○), A (□), S (△), Q/W (L/R), Intro (START),
Retroceso (SELECT). F1 o START + SELECT un segundo: menú de la partida. F3: mostrar/ocultar FPS. F8: jugar online.
F11 o Alt+Intro: pantalla completa. Mandos: Xbox y compatibles (XInput),
DualShock 4 y DualSense, Switch Pro y mandos genéricos HID/DirectInput,
conectables en caliente. En mandos de Xbox, A y B siguen la posición de ○ y
✕: en japonés A acepta y B vuelve; en la traducción inglesa, al revés.

El botón de confirmar/volver depende de la pantalla: fíjate en la barra
inferior del juego (en la traducción inglesa, «✕ Enter / ○ Back»; Z es ✕ y
X es ○).

Para reasignar botones, edita `config/controls.ini` (se crea comentado la
primera vez que arranca el juego): una sección por dispositivo
(`[keyboard]`, `[xbox]`, `[playstation]`, `[nintendo]`, `[generic]`) y líneas
como `circle=K` o `cross=A`.

- [Guía completa de controles](docs/CONTROLES.md)

## Jugar online

Pulsa **F8** dentro del juego para abrir «Jugar online».

1. **Tú:** pulsa **Crear sala**. El juego abre el puerto TCP 41700, pide al
   router por UPnP que lo redirija y muestra el código de la sala (por ejemplo
   `7K2QM-4XH0D`). **Copiar código** lo copia para pasárselo a tu amigo.
2. **Tu amigo:** pulsa F8, escribe el código y pulsa **Unirse**.
3. **Los dos:** entrad en **つうしん! (Local)**. Uno crea la banda como líder y
   el otro se une como miembro, igual que en la PSP.

La primera vez Windows puede pedir permiso al Cortafuegos: acéptalo. No hace
falta ningún servidor: los datos van directamente entre los PC (el de quien
crea la sala hace de punto de encuentro, hasta 5 jugadores).

Si el router no abre el puerto (UPnP desactivado) o tu proveedor comparte la
IP pública (CG-NAT), la ventana lo indica y ofrece alternativas:
- **Código IPv6:** si los dos tenéis IPv6.
- **Código de red local:** sirve en la misma red; si usáis una VPN de juego
  (Radmin VPN, ZeroTier, Tailscale), usad el código que la ventana F8 muestra
  con el nombre de esa VPN.
- **Abrir el puerto a mano:** el TCP 41700 en el router.

## Discord

Con Discord abierto en el PC, tu estado muestra que juegas a K-On! Houkago
Live!!, la canción que tocas, la parte, si estás en solitario o con la banda,
y los resultados. No hay que configurar nada. Para desactivarlo: `discord=0`
en `config/settings.ini`. En Discord tiene que estar activado *Ajustes de
usuario → Privacidad de actividad → Compartir tu actividad detectada*.

## Latencia de audio

El sonido sale con unos 46 ms de búfer. Si se oyen cortes, sube
`audio_block_ms` en `config/settings.ini` (por ejemplo `audio_block_ms=46`);
para menos latencia, `audio_block_ms=12`.

## Mods

Cada mod es una carpeta dentro de `mods/` junto al juego:

- `mods/<nombre>/disc/<ruta del disco>` sustituye ese archivo del disco
  (por ejemplo `disc/PSP_GAME/USRDIR/std.cpk`);
- `mods/<nombre>/textures/<hash>.png` (o `.bmp`) sustituye una textura del
  mismo tamaño. Los hashes se obtienen ejecutando el juego con
  `KON_TEXTURE_DUMP=work/texdump`, que guarda cada textura como
  `<hash>_<ancho>x<alto>.bmp`.

Las carpetas se aplican por orden de nombre y la última gana (usa prefijos:
`10-...`, `20-...`). Para desactivar un mod, pon `-` delante de su nombre.

## Problemas

- Si el juego se cuelga, deja `ultimo_fallo.txt` en su carpeta: adjúntalo en
  un [issue](../../issues).
- Si falla la preparación, mira `recomp_cache\compilacion.log`.
- Para reconstruir el juego desde cero, borra la carpeta `recomp_cache`.

## Cómo funciona

- `src/launcher.cpp`: el programa que abre el jugador. Instala la ISO
  (`src/native_install.hpp`), construye el juego (`src/native_build.hpp`) y
  lo actualiza (`src/native_update.hpp`).
- [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) con el parche
  `patches/psprecomp/kon-port.patch`: traduce el ejecutable de la PSP a C++.
  `tools/apply_logic_rate_patch.py` hace que la lógica funcione a cualquier FPS.
- `src/boot_probe.cpp` y `src/native_*`: el runtime del port (sistema de la
  PSP, gráficos Vulkan, audio, mandos, red, Discord).
- `tools/make_release.py`: crea los paquetes de una release.

Compilar desde el código requiere las herramientas descritas en
[docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) y [docs/PROCEDENCIA.md](docs/PROCEDENCIA.md)
(zig 0.15.2, CMake, Ninja, cabeceras de Vulkan, FFmpeg, pspdecrypt) y tu
propia ISO:

```powershell
python tools\psprecomp_patch.py fetch
.\tools\build_framework.ps1 -Jobs 8
.\tools\generate_native_code.ps1 -Plain
.\tools\build_native_probe.ps1 -FullAot -Jobs 8
python tools\make_release.py
```

Al compilar en Windows, CMake crea `Jugar.cmd` en la raíz del proyecto.
Ábrelo para usar los ajustes guardados. Desde PowerShell puedes elegir
idioma con `.\Jugar.cmd en` o `.\Jugar.cmd ja`. Para probar Vulkan usa
`.\Jugar.cmd ja vulkan`. El modo `.\Jugar.cmd en texturas` también activa
Vulkan y deja la consola abierta al salir.

Contribuir: los cambios llegan por pull request (ver
[CONTRIBUTING.md](CONTRIBUTING.md)); antes de cada commit,
`python tools/audit_public.py --tree .` (nada del juego ni datos personales).
Tareas abiertas en [docs/BACKLOG.md](docs/BACKLOG.md); proceso de publicación
en [docs/PUBLICACION.md](docs/PUBLICACION.md).

- [Plan y pruebas de aceptación](docs/ROADMAP.md) ·
  [Renderizado Vulkan](docs/RENDERIZADO_VULKAN.md) ·
  [Formatos de recursos](docs/ASSET_FORMATS.md) ·
  [Paquetes de idioma](docs/PAQUETES_DE_IDIOMA.md)

## Licencia

El código propio del port usa la [licencia MIT](LICENSE). Los componentes de
terceros conservan sus licencias y avisos respectivos (`licenses/android/` y
`licenses/pspdecrypt/`); MIT no sustituye GPL/LGPL ni otras obligaciones.
Componentes de terceros: PSPRecomp (MIT), zig (MIT), CPython (PSF), FFmpeg
(LGPL), LLVM/Clang y Android NDK (Apache-2.0 WITH LLVM-exception), pspdecrypt
(GPLv3). Los paquetes de Windows y la APK incluyen el binario de `pspdecrypt`;
su código fuente completo (commit `c156627`) está en `licenses/pspdecrypt/source/`.

K-On! y Houkago Live!! son marcas y obras de sus respectivos propietarios.
Este es un proyecto de aficionados sin relación con ellos y no incluye ningún
contenido del juego: necesitas tu propia copia.
