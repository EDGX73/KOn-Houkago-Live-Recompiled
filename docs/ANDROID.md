# Port multiplataforma y Android

Objetivo: el mismo núcleo del port en Windows y Android (y Linux para pruebas),
con una capa de plataforma limpia. En Android, primero la **opción A**
(experimental): APK con el runtime y módulo del juego compilado en el PC a
partir de la ISO del jugador. Objetivo final, **opción B**: elegir la ISO en
el teléfono y preparar el juego allí mismo, si es técnicamente viable.
Tareas: `docs/BACKLOG.md` (AND-*).

Dispositivo de referencia: Samsung Galaxy S24 Ultra (Snapdragon 8 Gen 3 for
Galaxy, GPU Adreno 750, 12 GB), Android 17 (**API 37**).

## 1. Evidencia de portabilidad (2026-10-20)

- **El corpus generado del juego (127 unidades) y el núcleo de PSPRecomp
  (8 archivos) compilan para `aarch64` sin errores**: zig 0.15.2,
  `-target aarch64-linux-gnu -O2 -fno-sanitize=undefined`, en 195 s con 8
  procesos en el PC de desarrollo (Ryzen 7 260); 58 MB de objetos. Solo
  compilación; no se han enlazado ni ejecutado en ARM.
- **Con el NDK 28.2 (2026-10-26) sí se compila y se enlaza** para
  `arm64-v8a`/API 26: `psprecomp_core` (8/8), el corpus (127/127), dos
  ejecutables sin ventana y libc++ estático; comandos y tamaños en la
  sección 8. Ejecución en Android verificada en emulador x86_64; en arm64
  queda pendiente de un móvil real.
- Con la primera fase de la capa de plataforma (sección 2), compilan para
  `aarch64-linux` **41 de las 43 pruebas** del runtime (eran 32 de 42) y **7 de
  los 9 archivos** de las bibliotecas del port (`kon_host`, `kon_native_media`,
  `kon_native_vulkan`). Lo que falta depende solo de la ventana
  (`native_display.hpp`: `boot_probe.cpp`, `native_display_test`,
  `native_sleep_test`) y de la presentación (`native_vulkan_present.cpp`).
  `tools/portability_probe.py --expect work/portability/aarch64-and1.json`
  repite la medida y avisa si algo que compilaba deja de hacerlo.
- El código generado no usa intrínsecos, ensamblador ni `long`; PSPRecomp
  representa la memoria de la PSP con vectores (sin `mmap` ni direcciones
  fijas); los hilos de la PSP son contextos con un planificador cooperativo
  propio (sin fibras ni `ucontext`).

## 2. Capa de plataforma (AND-1)

Cada zona dependiente del sistema tiene una cabecera en `src/platform/`: en
Windows hace **las mismas llamadas que antes** (se movieron, no se
reescribieron); fuera de Windows, una implementación POSIX (Linux/Android).

| Zona | Interfaz | Windows | Fuera de Windows | Estado |
| --- | --- | --- | --- | --- |
| Bibliotecas dinámicas (FFmpeg, cargador Vulkan) | `library.hpp` | `LoadLibraryExW`/`GetProcAddress` | `dlopen` (`libvulkan.so`) | hecho |
| Espera del planificador | `wait.hpp` | temporizador de alta resolución | `clock_nanosleep` monotónico | hecho |
| Calendario local, energía | `calendar.hpp`, `power.hpp` | zona horaria y `GetSystemPowerStatus` | `localtime_r`, `/sys/class/power_supply` (si Android lo deniega: red eléctrica) | hecho |
| Archivos de la PSP y guardado | `file.hpp`, `process.hpp` | `CreateFileW` con las mismas disposiciones y errores; `MoveFileExW` | `open`/`fsync`/`rename` o `link` | hecho |
| Imágenes de mods | `image.hpp`, `png.hpp` | WIC | decodificador PNG propio (comparado con WIC) | hecho |
| Red | `net.hpp` | Winsock, `GetAdaptersAddresses` | sockets POSIX, `getifaddrs`, `MSG_NOSIGNAL` | hecho |
| Audio | `audio.hpp` (`PcmOutput`) | winmm | dispositivo nulo a 44.100 Hz en tiempo real (pruebas sin pantalla); AAudio pendiente | hecho / AAudio pendiente |
| Teclado y mandos | `keyboard.hpp`, `native_gamepads.hpp` | `GetAsyncKeyState`; XInput y Raw Input sin cambios | tabla de teclas y `GamepadHub::submit` que alimentará la capa de ventana | hecho / fuente de eventos pendiente |
| Discord | `ipc.hpp` | tubería con nombre | socket Unix (Linux); en Android no hay cliente | hecho |
| Auriculares | `host_headphones.cpp` | Core Audio | sin información (Android: `AudioManager` por JNI, pendiente) | hecho / JNI pendiente |
| Ventana, mensajes, overlay, F-teclas, OSK | `native_display.hpp`, `native_settings_fps.hpp` | Win32 | `ANativeWindow`, IME | **pendiente** (fase siguiente) |
| Presentación | `native_vulkan_present.cpp` | `VK_KHR_win32_surface` | `VK_KHR_android_surface` | **pendiente** |
| Proceso y fallos | `boot_probe.cpp` (dbghelp, mutex con nombre, `CreateProcessW` al cambiar de idioma) | Win32 | `backtrace`, `fork`/reinicio de la Activity | **pendiente** |
| Lanzador | `launcher.cpp`, `native_install.hpp`, `native_build.hpp`, `native_update.hpp` | Win32, BCrypt, WinHTTP | Activity + JNI (opciones A y B) | **pendiente** |
| SIMD | SSE4.1 en `boot_probe.cpp`, `native_texture.hpp`, `kon_native_vulkan` | SSE4.1 | ya compila sin SSE (rutas genéricas); NEON a valorar (AND-9) | compila |

## 3. Arquitectura propuesta

```
            ┌─────────────────────── kon_core (portable) ───────────────────────┐
juego .so ─►│ PSPRecomp runtime · servicios PSP (HLE, hilos, GE, audio, E/S)    │
            │ renderer (referencia CPU + Vulkan compute) · mezclador · FPS       │
            │ contenido/mods/guardado · ad hoc (sobre la interfaz de sockets)    │
            └───────────────▲───────────────────────────────▲────────────────────┘
                            │ interfaces kon::platform       │
             ┌──────────────┴─────────┐        ┌────────────┴───────────┐
             │ platform/win32         │        │ platform/android        │  (+ linux para CI)
             │ ventana, winmm, XInput │        │ ANativeWindow, AAudio,  │
             │ Winsock, WIC, dbghelp  │        │ input, sockets, SAF     │
             └────────────────────────┘        └─────────────────────────┘
```

Interfaces hechas: las de la tabla de la sección 2. Quedan `Window` (eventos,
tamaño, foco, IME, portapapeles), `Presenter` (superficie Vulkan) y
`CrashReport`/proceso. Siguiente paso: `native_display.hpp` contiene dos
cosas, `NativeWindow` (unas 400 líneas de Win32: ventana, mensajes, GDI, OSK,
ventana F8, portapapeles, pantalla completa) y `NativeDisplay` (vblank, búfer
de imagen y ritmo de presentación, ya portable). Se separan con una interfaz
`platform::Window` cuyos métodos son los que hoy usan `NativeDisplay` y
`boot_probe.cpp` (presentar, foco, teclas, entrada de texto, pantalla
completa, cierre); `NativeWindow` pasa a ser su implementación Win32 sin
cambios y la de Android se apoya en `ANativeWindow` y la presentación Vulkan. Reglas: en Windows el comportamiento no cambia (mismas
pruebas, misma canción completa); la lógica, el audio y el juicio siguen igual;
nada de interpolar ni de acelerar.

## 4. Opción A (primera implementación)

```
PC: ISO del jugador ─► lanzador ─► psp_recomp + parche FPS ─► NDK clang (arm64) ─► libkon_game.so
Teléfono: APK (runtime) ─► importa libkon_game.so y la ISO ─► dlopen ─► juego
```

- El APK público contiene solo el runtime (`libkon_runtime.so` + Activity);
  nada del juego, igual que la release de Windows.
- `libkon_game.so` (código del jugador, nunca publicado) se enlaza contra la
  interfaz exacta del runtime: el lanzador escribe un identificador de kit como
  en Windows (`kit_id`) y el APK rechaza un módulo de otra versión.
- Android 14+ exige que el código cargado dinámicamente sea de solo lectura:
  el APK copia el módulo a su almacenamiento privado, lo marca de solo lectura
  y lo carga con `dlopen` (sin Google Play: instalación directa del APK).
- Los datos (`std.cpk`, `snd.cpk`) se importan desde la ISO en el propio
  teléfono con el lector ISO/CPK portable (`native_install`), por SAF.

## 5. Opción B (objetivo final): preparar el juego en el teléfono

Necesita un compilador C++ dentro de la app. Puntos a estudiar (AND-7):

- **Ejecutar el compilador**: Android no permite ejecutar binarios escritos
  en el almacenamiento de la app (W^X desde Android 10). Los ejecutables deben
  ir en el directorio de bibliotecas nativas del APK (`lib*.so` con
  `extractNativeLibs`), como hacen otras apps con herramientas propias.
- **Tamaño**: clang/lld y la sysroot de Android, o zig con la sysroot del NDK;
  previsiblemente cientos de MB, descargados en el primer uso como el kit de
  Windows (`recomp/`).
- **Tiempo y memoria**: en el PC el corpus tarda 195 s con 8 procesos. En el
  teléfono hay que medirlo (núcleos grandes/pequeños, temperatura) y
  probablemente compilar por unidades con caché, en segundo plano y con
  reanudación.
- **Sin compilador**: alternativa a valorar si B no es viable, sin convertir
  el port en un emulador.

## 6. Herramientas

Herramientas locales, sin instalaciones globales. El JDK está en `third_party/`
(ignorado); el SDK/NDK se instaló aparte, en `%LOCALAPPDATA%\Programs\android-sdk`
(`ANDROID_HOME` y `ANDROID_NDK_HOME` ya definidos). El build Android no descarga
nada.

| Componente | Versión prevista | Estado |
| --- | --- | --- |
| JDK | Temurin 21.0.12.1 | instalado (`third_party/java`) |
| SDK de Android | `platforms;android-36`, `build-tools;36.0.0` | instalado en `%LOCALAPPDATA%\Programs\android-sdk` (fuera de `third_party`) |
| Platform-tools (adb) | r37.0.1 | instalado |
| NDK | 28.2.13676358 (clang 19, API 35 máx.) | instalado |
| Emulador | 37.2.12.0 + imagen `android-35;google_apis;x86_64` | instalado (solo para pruebas x86_64) |
| CMake / Ninja | los del proyecto (4.4.3 / 1.13.2) | disponibles |

Empaquetado sin Gradle (script propio con `aapt2`, `d8`, `zipalign` y
`apksigner`), coherente con el resto del proyecto: offline y reproducible.
La clave de firma de pruebas se genera en local y nunca se publica.

## 7. Verificación

1. Compilación arm64 del núcleo y el corpus (hecho: compilación **y enlace**,
   sección 8; ejecución arm64 pendiente de un dispositivo real).
2. Ejecutable de prueba sin gráficos en el teléfono por `adb` con
   `--logic-fixed-step`, entradas fijas y renderer de referencia CPU:
   comparar hashes de fotogramas y de RAM con los de Windows en los mismos
   fotogramas lógicos.
3. App con Vulkan: suites de exactitud del renderer en la Adreno 750
   (comprobar `shaderInt64`), canción completa con audio continuo y juicio,
   FPS reales en pantalla de 120 Hz.
4. Ciclo de vida de Android (pausa, reanudación, pérdida de superficie,
   guardado al salir) y mandos Bluetooth.

## 8. Build Android del núcleo (fase 0, 2026-10-26)

Primera compilación y **enlace** reales con el NDK **28.2.13676358** (clang
19.0.1, `--target=aarch64-linux-android26`, sysroot del NDK, libc++ estático).
No se usa `third_party/android`, Gradle ni el `android.toolchain.cmake` del
NDK: `cmake/android.toolchain.cmake` localiza el NDK (`ANDROID_NDK`,
`ANDROID_NDK_HOME`, `ANDROID_NDK_ROOT` o `ANDROID_HOME`) y llama directamente a
su `clang++` con el target y la API pedidos.

### 8.1 Comandos

En PowerShell hay que **entrecomillar cada `-D…`**: sin comillas,
`-DCMAKE_TOOLCHAIN_FILE=cmake/android.toolchain.cmake` se parte en dos
argumentos y CMake busca un archivo llamado `cmake/android`.

```powershell
$cmake = "third_party/python_build_deps/cmake/data/bin/cmake.exe"
$ninja = "$PWD/third_party/python_build_deps/bin/ninja.exe"

& $cmake -S . -B build/android_arm64 -G Ninja `
  "-DCMAKE_MAKE_PROGRAM=$ninja" `
  "-DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/android.toolchain.cmake" `
  "-DANDROID_ABI=arm64-v8a" "-DANDROID_PLATFORM=android-26" `
  "-DCMAKE_BUILD_TYPE=Release"

& $cmake --build build/android_arm64 --target psprecomp_core kon_guest_corpus --parallel 10
& $cmake --build build/android_arm64 --target android_probe_test android_guest_exec_test
```

`build/android_arm64` ya queda fuera de Git por la regla `/build/` de
`.gitignore` (`git check-ignore -v build/android_arm64` →
`.gitignore:5:/build/`); no hizo falta añadir nada.

Para el emulador x86_64 se usan los mismos comandos con
`-B build/android_x86_64` y `-DANDROID_ABI=x86_64`.

### 8.2 Targets y resultado

Solo existen con `ANDROID`; el bloque de Windows del `CMakeLists.txt` no
cambia (mismos 189 targets, comprobado con `native_full`).

| Target | Fuentes | Resultado arm64 |
| --- | --- | --- |
| `psprecomp_core` | 8 (`third_party/PSPRecomp/src`: decoder, deflate, elf32, guest_memory, nid_registry, program_analysis, runtime, sha256) | `libpsprecomp_core.a`, 613.278 B |
| `kon_guest_corpus` | 127 (`work/recompiled_corrected/generated_*.cpp`: 126 unidades + `generated_registry.cpp`) | `libkon_guest_corpus.a`, 58.624.488 B; 179 s de compilación a `-O2` con 10 procesos; 55,8 MB de objetos |
| `kon_android_host` | `android/host_symbols.cpp` | 2.832 B |
| `android_probe_test` | núcleo + corpus + registro + `android/probe_main.cpp` | ELF64 AArch64 PIE, 43.377.736 B; `NEEDED`: `libm.so`, `libdl.so`, `libc.so` |
| `android_guest_exec_test` | `src/allegrex_instruction_test.cpp` + `work/instruction_fixture/guest.cpp` | ELF64 AArch64 PIE, 7.238.088 B |

En total se compilan **139 unidades** para arm64 (8 del núcleo + 127 del corpus
+ 4 de los dos ejecutables), sin errores; solo aparecen los avisos
`-Wsign-conversion` que ya emite `psprecomp/common.hpp` en Windows.

Comprobación del binario:

```powershell
# llvm-readelf del NDK (toolchains/llvm/prebuilt/windows-x86_64/bin)
llvm-readelf -h build/android_arm64/android_probe_test   # ELF64, DYN (PIE), AArch64
llvm-readelf -d build/android_arm64/android_probe_test   # NEEDED: libm, libdl, libc
```

El corpus **no usa `windows.h` ni ninguna API Win32** (solo incluye
`psprecomp/*.hpp`, `<bit>`, `<cmath>`, `<cstdint>` y `<limits>`). Sí referencia
siete símbolos de host que el parche de FPS (`tools/apply_logic_rate_patch.py`)
inyecta en las unidades: `kon_logic_frame_ticks`, `kon_logic_step30`,
`kon_logic_fps`, `kon_logic_frame_ticks_f`, `kon_pad_hold_before`,
`kon_pad_repeat_due` y `kon_smooth_step()`. En Windows los define
`src/boot_probe.cpp`, que aún depende de Win32; para esta fase
`android/host_symbols.cpp` replica exactamente los mismos valores iniciales
(30 FPS: 2 ticks, factor 0,5) y el mismo redondeo de `kon_smooth_step`. No es
código del juego: es estado de host que lee el código traducido. Hay que
unificarlo cuando el runtime portable asuma el ritmo lógico (AND-5).

### 8.3 Pruebas sin ventana

`android_probe_test` (sin Activity, sin JNI, sin `main` de Android: es un
ejecutable normal de bionic) hace tres cosas en el dispositivo:

1. decodifica las instrucciones reales del juego (`MADD` `0x010B001C`,
   `BREAK` `0x0000000D`) con `psprecomp_core`;
2. ejecuta `psprecomp::register_generated_functions()`, es decir, el registro
   generado y `register_generated_unit_N()` de las 126 unidades;
3. comprueba que el runtime resuelve la entrada del módulo en `0x08804000`.

`android_guest_exec_test` reutiliza la prueba de instrucciones de Windows y
ejecuta código de invitado recompilado (6 casos de `MADD` y la trampa `BREAK`
con PC/código exactos) en la ABI de Android.

Resultado en el emulador x86_64 (Android 15/API 35, imagen
`system-images;android-35;google_apis;x86_64`, misma compilación pero ABI
x86_64):

```
PASS psprecomp_core decodes the game MADD instruction
PASS psprecomp_core decodes the game BREAK instruction
INFO generated corpus registered 116167 functions (was 0)
PASS the generated registry installed the translated blocks
PASS the corpus resolves the game module entry at 0x08804000
PASS: headless Android probe executed the generated corpus registry

PASS: 6 compiled MADD edge cases and BREAK trap with exact PC/code
```

```powershell
adb push build/android_x86_64/android_probe_test /data/local/tmp/
adb shell chmod 755 /data/local/tmp/android_probe_test
adb shell /data/local/tmp/android_probe_test
```

El emulador se creó sin `avdmanager.bat` (su comprobación de versión de Java
falla con el JDK del proyecto aunque sea 21):

```powershell
$sdk  = $env:ANDROID_HOME
$env:ANDROID_AVD_HOME = "$env:TEMP\opencode\avd"
& "third_party\java\jdk-21.0.12.1+1\bin\java.exe" `
  "-Dcom.android.sdkmanager.toolsdir=$sdk\cmdline-tools\latest" `
  -classpath "$sdk\cmdline-tools\latest\lib\avdmanager-classpath.jar" `
  com.android.sdklib.tool.AvdManagerCli create avd -n konprobe `
  -k "system-images;android-35;google_apis;x86_64" --force
& "$sdk\emulator\emulator.exe" -avd konprobe -no-window -no-audio `
  -no-boot-anim -no-snapshot
```

No hay móvil ni emulador arm64 conectado (`adb devices` vacío), así que la
**ejecución de los binarios arm64 sigue pendiente**; lo verificado en arm64 es
compilación y enlace (ELF AArch64 válido), y la ejecución en Android se verificó
en x86_64.

### 8.4 Qué falta para el APK

- **Activity y JNI**: hoy no hay `ANativeActivity`/`android_main` ni una clase
  Java que cargue `libkon_runtime.so`; los ejecutables de prueba se lanzan por
  `adb`, no desde el lanzador.
- **`libkon_runtime.so`**: empaquetar el núcleo y el runtime portable como
  biblioteca compartida (`add_library(... SHARED)`), con el corpus del juego
  solo en la release privada (opción A) y `dlopen` del módulo del jugador.
- **Ventana y presentación**: `src/native_display.hpp` y
  `native_vulkan_present.cpp` siguen siendo Win32 y no se tocan en esta fase;
  faltan `ANativeWindow`, `VK_KHR_android_surface`, IME y ciclo de vida.
- **Audio, entrada y datos**: AAudio, entrada táctil/mandos Bluetooth, selector
  de ISO por SAF, guardado en almacenamiento de la app.
- **Empaquetado**: `AndroidManifest.xml`, `aapt2`, `d8`, `zipalign`,
  `apksigner` y una clave de pruebas local (nunca publicada).
- **Fase 1 del juego**: el corpus es solo el flujo de instrucciones traducido;
  para ejecutar bloques de juego hacen falta el EBOOT descifrado, las
  reubicaciones del módulo y `std.cpk`/`snd.cpk` montados. Hasta entonces el
  probe solo puede registrar el corpus, no jugar.
- **Verificación en hardware**: probar los binarios arm64 en un móvil real
  (S24 Ultra, Adreno 750) y comparar con Windows según la sección 7.

## 9. APK jugable personal (opción A)

Implementado el 27 de octubre: la app Android ejecuta el mismo runtime y el
mismo corpus del port de Windows, con estos componentes.

| Parte | Implementación |
| --- | --- |
| Ventana | `native_display_android.hpp`: `ANativeWindow` de la `SurfaceView`; `GameActivity` con superficie 480:272 y barras negras. |
| Presentación | Copia BGRA→RGBA al búfer de la superficie; sin Vulkan en esta primera versión (renderer CPU del port). |
| Audio | `platform::PcmOutput` con AAudio 44.100 Hz estéreo, y reloj de respaldo si el dispositivo no abre el stream (emulador sin audio). |
| Entrada táctil | `TouchControlsView`: cruceta, triángulo/círculo/cruz/cuadrado, L/R, START/SELECT; multitáctil y semitransparente. |
| Mandos | `GameActivity` traduce `KeyEvent`/`MotionEvent` de Android a `PadState` y lo entrega a `GamepadHub`; al detectar un mando se ocultan los controles táctiles. |
| ISO | `MainActivity` pide la ISO por SAF; `android_iso.cpp` lee el descriptor con `fdopen`/`fread` (sin copiar la ISO), extrae los archivos, comprueba SHA-256 de `std.cpk`/EBOOT y deja `std.cpk`/`snd.cpk` en `analysis/extracted`. |
| Guardado | `userdata/ms0` dentro del almacenamiento privado de la app; el guardado nativo `.konpc` funciona y sobrevive a actualizaciones de la APK. |
| Juego | `kon_android_game` enlaza `boot_probe.cpp` (como `kon_main`), el corpus generado, FFmpeg estático (ATRAC3/ATRAC3P/H264, sin GPL) y las librerías del port. |

### 9.1 Compilar e instalar

En el PC, con la ISO ya instalada en `analysis/extracted` y el ELF descifrado
(esta copia de desarrollo necesita el corpus generado por el port de Windows,
que no se publica por derechos de autor):

```powershell
cmake --build build/android_arm64 --target kon_android_game --parallel 8
python tools/make_android_playable.py --abis arm64-v8a --skip-build
adb install -r -d dist/android-playable/KOn-Houkago-Live-Recompiled-0.2.0-playable.apk
```

Para el emulador x86_64, `--abis x86_64` y `build/android_x86_64`. La APK
jugable contiene `libkon_game.so` (código generado del juego) y `pkon.elf`;
**no se publica**. La APK pública (`tools/make_android_apk.py`) sigue sin datos
ni código del juego y solo trae actualizador, partidas y diagnóstico.

### 9.2 Verificado

- Emulador Android 15 x86_64: arranque, título, creación de guardado, hub,
  selector de canción, carga de Hotchkiss/Normal/Yui, notas originales,
  resultado con Perfect 1 / Great 2, audio AAudio activo a 44.100 Hz y guardado
  `SYSTEM.DAT.konpc`.
- Instalación real desde la ISO japonesa por SAF: extracción de 1,57 GB,
  SHA-256 de `std.cpk` y EBOOT correctos, `jp/std.cpk` presente y progreso
  eliminado al terminar.
- Controles táctiles con etiquetas ASCII y mandos: un `KEYCODE_BUTTON_A`
  oculta la capa táctil y el juego sigue recibiendo el mando.
- Build arm64: `libkon_game.so` AArch64 enlazado (49,4 MB), APK arm64
  generada (51,5 MB). **Falta probarla en el S24 Ultra**: no había móvil
  conectado; solo se ha ejecutado la variante x86_64 en el emulador.

### 9.3 Límites conocidos

- El renderer es CPU (el backend Vulkan del PC no se ha portado aún); en el
  S24 puede faltar margen para 60 FPS estables. Medir antes de prometer FPS.
- La instalación de la ISO copia todos los archivos del disco; necesita ~1,5 GB
  libres y tarda decenas de segundos.
- Los vídeos PSMF no tienen demuxer en FFmpeg 8.1; si el juego los usa, se
  omitirán. El resto del audio ATRAC y la música funcionan.
- El ajuste interno de vídeo/FPS del juego usa un stub en Android; la UI de
  ajustes de Android es la de la Activity (pendiente de ampliar).
- Sin probar en arm64 real, Bluetooth, cambio de idioma en caliente ni
  actualización desde una release pública con una APK personal.

### 9.4 Entrada de la canción

Se añadió el HLE de sceCtrlPeekBufferPositive (0x3A622550) y un latch de flanco de subida en GamepadHub para que una pulsación corta no se pierda entre dos lecturas. Windows sigue en 42/42. Con pulsaciones repetidas de O en el emulador se obtuvieron **Perfect 1 / Great 2**, así que el juicio de notas funciona en Android. Falta probar la variante arm64 en un móvil real y una canción completa con rango.

## 10. APK pública jugable con módulo separado (2026-10-27)

Para poder publicar una APK sin contenido del juego se separó el binario:

- libkon_runtime.so (13,2 MB → 6,7 MB tras quitar depuración): bucle del
  port, ventana/JNI, audio, controles, ISO, actualizador y diagnóstico. No
  contiene código generado.
- libkon_game.so (módulo privado, 44-46 MB por ABI): corpus generado y
  kon_game_register; se genera en el PC con la ISO del jugador.
- La app importa game.kon (ZIP con libkon_game.so + pkon.elf) por SAF y
  lo carga con dlopen desde su almacenamiento privado
  (iles/root/modules/libkon_game.so).

Herramientas:

`
python tools/make_android_public.py --abis arm64-v8a,x86_64
python tools/make_android_game_pack.py --abi arm64-v8a    # móvil
python tools/make_android_game_pack.py --abi x86_64       # emulador
`

La APK pública resultante (14,7 MB, dos ABI) no contiene ISO, EBOOT, std.cpk,
snd.cpk, código generado, pkon.elf, partidas ni claves. Los empaquetadores
quitan la depuración y neutralizan la ruta del perfil del PC que FFmpeg deja en
sus cadenas, para que la auditoría de publicación pase.

### 10.1 Verificación en emulador x86_64

- APK pública instalada sobre la app existente; «Elegir ISO» con la ISO
  japonesa por SAF y «Importar juego (game.kon)» con el paquete x86_64.
- dlopen del módulo desde iles/root/modules/, arranque del juego y menús
  por controles táctiles.
- Canción «Watashi no Koi wa Hotchkiss», Yui, Normal: notas, juicio real y
  puntuación. Resultado de la build publicada: **Perfect 2 / Great 1 / Good 1 /
  Bad 3**, combo 2; la puntuación queda guardada en la ranura (300 puntos
  visibles en la lista de canciones).
- Pulsaciones cortas tipo 	ap se agrupan y el juego las ignora; con
  pulsaciones de ~200 ms separadas ~350 ms el juicio funciona. Es un detalle
  del banco de pruebas con db, no del juego.

### 10.2 Límites

- arm64 compila y se empaqueta con el mismo código, pero **no se probó en un
  móvil físico** en esta sesión.
- El emulador va a ~20 FPS y con errores del HAL de audio del AVD; la canción
  termina en Game Over tras ~10 fallos, así que aún no se ha completado una
  canción entera en Android. En Windows sí está verificada de principio a fin.
- game.kon es material derivado de la ISO: no se publica ni se comparte.
