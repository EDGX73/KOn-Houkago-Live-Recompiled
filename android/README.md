# App Android pública (0.8.0)

APK pública de K-On! Houkago Live!! Recompiled para Android. No contiene datos
ni código del juego: el jugador elige su propia ISO/CSO de PSP (ULJM05709) y la
app prepara el juego en el dispositivo; también puede importar un `game.kon`
privado generado en el PC. Paquete `com.edgx73.konrecompiled`, `minSdk 26`,
`targetSdk 36`, `versionName` leído de `src/kon_version.h` (hoy `0.8.0`) y
`versionCode` por defecto `800`.

La 0.8.0 (aún sin publicar) añade la calidad automática de vídeo, el menú
durante la partida, la interfaz en español e inglés, el aviso de versión nueva,
las novedades, el tablón de versiones, el informe de fallos y las estadísticas
en pantalla.
Corrige además los chasquidos y microcortes de audio en consolas Android, mide
el refresco real del panel para seguir su paso sin saltarse fotogramas y quita
IP, servidores y paquetes de red de los informes de fallo. Cambios en
[sus notas](../docs/RELEASE_0.8.0.md).

La 0.7.0 incluyó
rasterizado Vulkan por hardware en resoluciones ampliadas, decodificación de
texturas por imagen completa, planificación de hilos con sesión de rendimiento
del sistema cuando está disponible, sincronización con la pantalla real en
Android 13 o posterior y la resolución adaptable desactivada por
defecto. Corrige también a 60 y 120 FPS la duración de la tarjeta «Tension
Up!» / «Tension Down», los fundidos de pantalla, una animación secundaria de
materiales y tres esperas por fotogramas. Al terminar **Preparar juego**, el
texto «Preparando el juego…» ya no se queda en pantalla. Tras actualizar a la
0.7.0 hay que volver a pulsar **Preparar juego**; los archivos ya importados y
las partidas se conservan, y la caché de compilación de la 0.6.1 se reutiliza si
sigue ahí. Detalles y cambios en
[las notas de la 0.7.0](../docs/RELEASE_0.7.0.md).

## Qué incluye

| Parte | Archivo | Contenido |
| --- | --- | --- |
| UI | `app/java/com/edgx73/konrecompiled/` | Lanzador, Ajustes, Controles, `GameActivity`, preparación en segundo plano (`BuildService`/`GameBuilder`), actualizador, partidas, texturas HD e instalador. |
| Recursos | `app/res/` | Textos en inglés (`values/`) y español (`values-es/`), tema e icono (se copia de `assets/branding/icon_512.png` al compilar). |
| Manifest | `app/AndroidManifest.xml` | Plantilla; el empaquetado sustituye `@KON_VERSION_CODE@` y `@KON_VERSION_NAME@`. |
| Runtime | `libkon_runtime.so` por ABI | Ventana `ANativeWindow` y presentación Vulkan (cómputo y rasterizado por hardware en resoluciones ampliadas), audio AAudio, entrada táctil y mandos, instalación de ISO/CSO por SAF, preparación del juego y diagnóstico. |
| Diagnóstico | `libkon_probe.so` | Núcleo PSPRecomp (MIT); enlaza solo el decodificador y el runtime, no el corpus del juego. |
| Toolchain | `assets/toolchain/` y `lib/<abi>/` | Clang, LLD, `psprecomp`, parcheador de FPS y `pspdecrypt` para compilar el módulo del juego en el teléfono; `toolchain_id.txt` identifica la caché. |
| Licencias y fuentes | `assets/licenses/`, `assets/NOTICE.txt`, `assets/toolchain/SOURCES/` | Avisos, `INVENTORY.md`, `MANIFEST.sha256` y fuentes correspondientes (FFmpeg, libiconv, pspdecrypt, parche de FPS y `RELINK-KIT`). |
| Empaquetado | `tools/make_android_public.py` | aapt2, javac, d8, zipalign y apksigner; sin Gradle. |
| Firma local | `config/android-test.keystore` (+ `.pass`) | Se crea en el primer build; **privada**, ignorada por Git. |

El APK no lleva ISO/CSO, `std.cpk`, `snd.cpk`, `EBOOT.BIN`, `pkon.elf`,
`libkon_game.so`, `game.kon`, corpus generado, partidas, texturas HD ni la
clave de firma. `libkon_game.so` y `pkon.elf` del jugador se preparan en el
móvil o se importan como `game.kon` privado
(`tools/make_android_game_pack.py`) y **no se publican**. La auditoría de
publicación (`tools/audit_public.py --release`) revisa la APK y sus entradas,
incluidas las fuentes correspondientes y `RELINK-KIT`.

## Compilar la APK pública

```powershell
python tools\make_android_public.py --abis arm64-v8a `
  --toolchain <carpeta-toolchain> `
  --legal-dir <carpeta-legal> `
  --notice <carpeta-toolchain>\NOTICE.txt `
  --source-dir <carpeta-fuentes> `
  --out <carpeta-salida-android>
```

Usa `ANDROID_HOME`/`ANDROID_NDK_HOME` (o `--sdk`, `--ndk`, `--build-tools`,
`--java-home`), `platforms/android-36`, el build-tools más reciente con todas
las herramientas y el NDK 28.2. Compila el target `kon_android_runtime` en la
carpeta ya configurada `build/android_arm64` (o `build/android_x86_64`) salvo
con `--skip-build`; quita depuración y neutraliza la ruta del perfil del PC en
las bibliotecas nativas, compila Java con `android.jar`, genera `classes.dex`,
empaqueta, alinea y firma. Incluye
`build/android_apk/native/<abi>/libkon_probe.so` si está compilado (para la
release debe estarlo).

La compilación de Vulkan compila también `src/shaders/graphics/` con
`tools/build_vulkan_raster_shader.py` y glslang (`third_party/glslang`) a la
cabecera embebida `native_gpu_graphics_shader.hpp`, junto con
`src/shaders/native_raster.comp` y `native_raster_fast.comp`. La carpeta
`build/android_arm64` debe estar configurada con `KON_ANDROID_VULKAN=ON`; no
uses `--skip-build` en una APK de release salvo que ya contenga el runtime
compilado de la versión actual.

Desde la 0.7.0, la carpeta de `--toolchain` debe incluir el parcheador de FPS
actualizado (`lib/arm64-v8a/libkon_logicpatch.so`, compilado con
`tools/build_android_logic_patch.py` a partir de `tools/logic_rate_patch.cpp`).
Conserva el `toolchain_id.txt` de la 0.6.1 si el sysroot y las cabeceras no
cambian: esa ruta forma parte de la clave de la caché de compilación del
teléfono. Las fuentes de `SOURCES/kon-logic-patch/` deben corresponder a ese
mismo archivo. El empaquetado borra y vuelve a crear `build/android_public`, por
lo que no conviene editar allí una copia antigua.

Opciones de la receta:

- `--abis` acepta `arm64-v8a` (móviles; la release pública usa solo esta) y
  `x86_64` (emulador); por defecto son ambas.
- `--toolchain` aporta `toolchain_id.txt`, `lib/<abi>/` con los ejecutables
  nativos, `sysroot/` y las cabeceras; el script copia
  `android/host_symbols.cpp`. `--legal-dir`, `--notice` y `--source-dir` (o
  `--source-archive`) aportan avisos y fuentes que exige
  `tools/prepare_release_assets.py`.
- `--icon` sustituye el icono de lanzador, `--version-code` cambia el código
  (800 por defecto) y `--out` cambia la carpeta de salida.

El código de versión por defecto es 800 y la prueba de
`tools/tests/test_android_package.py` comprueba que coincide con
`src/kon_version.h`.

Salidas (ignoradas por Git):

```
<carpeta-salida>/KOn-Houkago-Live-Recompiled-<version>-android.apk
<carpeta-salida>/manifest-android.json
```

`manifest-android.json` publica `schema`, `versionCode`, `versionName`,
`applicationId`, `apk`, `sha256`, `signature` (SHA-256 del certificado),
`size`, `abi`, `signatureSchemes`, `generator` y `generatedAt`. Es el contrato
que lee la app. `tools/make_android_apk.py` queda como biblioteca común de
empaquetado y su APK base de prueba; `tools/make_android_public.py` es la receta
de la APK pública.

## Preparar los activos de release

1. Windows: `python tools\make_release.py` deja la carpeta descomprimida, los
   dos ZIP y `manifest.json` en `dist\release\` y audita los tres (SEC-5).
2. Android: construir la APK pública y su manifiesto con
   `tools\make_android_public.py` (arriba).
3. Reunir y validar los seis activos con `tools\prepare_release_assets.py`:

   ```powershell
   python tools\prepare_release_assets.py `
     --windows-dir dist\release `
     --android-dir <carpeta-salida-android> `
     --out <carpeta-lista-release> `
     --version 0.8.0
   ```

   La carpeta de salida debe estar vacía. El script comprueba los manifiestos,
   los ZIP y su `manifest.json` interno, el manifiesto Android frente a la APK
   y el payload completo de la APK (incluidos `MANIFEST.sha256`, avisos,
   fuentes, `RELINK-KIT` y las bibliotecas de `arm64-v8a`). Copia los cinco
   activos y genera `SHA256SUMS.txt`; no publica nada.
4. Auditar los seis activos antes de exportar o subir:

   ```powershell
   python tools\audit_public.py --release <carpeta-lista-release> --json <informe.json>
   ```

   `--release` revisa los seis archivos y abre los ZIP y la APK; debe terminar
   con código 0 y cero hallazgos. Las notas que se usan como cuerpo de la
   release son `docs/RELEASE_0.8.0.md`. La publicación (push a la copia pública
   y creación de la release `v0.8.0`, sin borrador ni pre-release) requiere la
   confirmación expresa del usuario.

## Uso en el dispositivo

1. Instalar la APK sobre la versión anterior sin desinstalar para conservar
   los datos.
2. **Elegir ISO / CSO** (SAF): la app extrae `std.cpk`/`snd.cpk` y el
   ejecutable, con comprobación de hashes, sin copiar la ISO entera.
3. **Preparar juego**: ejecuta el toolchain en segundo plano (pspdecrypt,
   psp_recomp, parche de FPS, clang y LLD) y guarda el módulo en el
   almacenamiento privado. Alternativamente, **Importar game.kon** acepta un
   paquete privado con `libkon_game.so` y `pkon.elf` para la ABI del
   dispositivo. **Tras actualizar a la 0.8.0 hay que volver a pulsar
   «Preparar juego»**: los archivos del juego ya importados y las partidas se
   conservan; si sigue estando la caché de compilación de la 0.6.1, se reutiliza
   y solo se recompilan las partes cambiadas.
4. **Jugar**. En **Ajustes** se eligen idioma, motor (automático/Vulkan o CPU),
   **Automático (recomendado)**, FPS (30, 60, 120 o la frecuencia de la
   pantalla), resolución interna (1×–4×), resolución adaptable, pantalla
   completa y el contador de FPS. **Automático** usa los hercios de la pantalla
   y la máxima resolución interna que vaya fluida; en instalaciones nuevas viene
   activado, y quien actualiza conserva sus ajustes y puede activarlo. El botón
   **Recalcular** borra lo aprendido para volver a medir. En automático se
   ignora **Resolución adaptable**. En la 0.8.0 **Resolución adaptable** está
   desactivada por defecto y conserva la preferencia guardada de instalaciones
   anteriores; para resolución fija, desmárcala y reinicia.
   - Si Android limita la pantalla a 60 Hz, la app lo avisa en el lanzador y en
     **Ajustes**. Hay que activar la opción de pantalla fluida (Smooth Display)
     en los ajustes del sistema; en la AYN Thor se llama «Pantalla fluida» y
     está en Ajustes > Pantalla. El motor sigue la frecuencia limitada durante
     esa sesión.
   - 120 FPS es un objetivo seleccionable, no una garantía de rendimiento.
   - Las texturas HD opcionales se importan como ZIP (`textures.ini` y
     `textures/*.png`) y se aplican en Vulkan a partir de 2×.
   - En **Controles** se ajustan los controles táctiles y se reasigna el mando
     físico.

## Actualizaciones

1. `GET https://api.github.com/repos/EDGX73/KOn-Houkago-Live-Recompiled/releases?per_page=20`
   en un hilo.
2. Se ignoran `draft` y `prerelease`; se toma la release más nueva que tenga a
   la vez un activo `*-android.apk` y `manifest-android.json`.
3. Se descarga el manifiesto y se compara su `versionCode` con el instalado.
4. El APK se descarga a `cacheDir`, se comprueba tamaño y SHA-256, y después
   `getPackageArchiveInfo(..., GET_SIGNING_CERTIFICATES)` (en API 26–27,
   `GET_SIGNATURES`): paquete, `versionCode` y certificado **igual al de la app
   instalada** y al del manifiesto. Una clave distinta no puede actualizar.
5. Se instala con `PackageInstaller` (`MODE_FULL_INSTALL`); el receptor muestra
   los estados en español y abre el diálogo del sistema. `REQUEST_INSTALL_PACKAGES`
   está declarado y se guía al ajuste si falta el permiso.
6. Nunca se borra `filesDir`: la descarga y las copias viven en `cacheDir`.

La firma local es de pruebas y privada (`config/android-test.keystore` y
`.pass`, ignorados por Git). Para publicar una actualización encima de esta, la
release debe firmarse con la misma clave; si se pierde, hay que desinstalar y
volver a instalar (se pierden los datos de la app). El `toolchain_id.txt` de
`assets/toolchain/` también invalida la caché de herramientas al cambiar la
APK; elevar `versionCode` no actualiza esa caché.

## Partidas

- **Exportar**: `ACTION_CREATE_DOCUMENT` (`application/zip`) y un ZIP con
  `userdata/` + `config/` relativos a `filesDir/root/`.
- **Importar**: `ACTION_OPEN_DOCUMENT`, validación de rutas (sin `..`, sin
  rutas absolutas, solo `userdata/` y `config/`), límite de tamaño y entradas,
  comprobación CRC, aviso explícito de que reemplaza, copia de seguridad local
  en `cacheDir` antes de tocar datos y extracción transaccional. Solo se
  sustituyen `userdata` y `config`, nunca `filesDir`.

## Diagnóstico

`KonProbe.run(cacheDir)` carga `libkon_probe.so` y devuelve líneas `PASS`/`FAIL`:
decodificador Allegrex (MADD, BREAK, ADDIU, LUI, SYSCALL, NOP, JAL), memoria de
invitado y alias no cacheado, DEFLATE en memoria, registro NID, runtime y
SHA-256 (vector FIPS de `abc`). No enlaza el corpus generado. Se lanza con
**Ejecutar diagnóstico** en la interfaz o con `--es action diagnostics`.

## Emulador

```powershell
$adb = "$env:LOCALAPPDATA\Programs\android-sdk\platform-tools\adb.exe"
& $adb install -r <carpeta-salida-android>\KOn-Houkago-Live-Recompiled-0.8.0-android.apk
& $adb shell am start -n com.edgx73.konrecompiled/.MainActivity --es action diagnostics
& $adb shell screencap -p /sdcard/kon.png
& $adb pull /sdcard/kon.png
```

`--es action update` lanza la consulta de actualizaciones; `--es action
diagnostics` ejecuta el diagnóstico al abrir. La Activity es `singleTop`, así
que el intent se entrega a la instancia abierta. La APK de emulador debe
incluir `x86_64` (`--abis x86_64` o una lista con ambas ABI); la de release
pública es `arm64-v8a`. El emulador x86_64 no sirve para medir rendimiento real
ni para validar GPU, audio o mandos del teléfono.

## Rendimiento y diagnóstico (0.7.0)

- En Android, las resoluciones ampliadas (2×–4×) usan por defecto rasterizado
  por hardware Vulkan; los lotes con estados no compatibles pasan al camino de
  cómputo. En 1× no cambia. `KON_COMPUTE_RASTER=1` fuerza el rasterizado por
  cómputo para comparar. En Windows el camino por defecto sigue siendo el de
  cómputo y `KON_GRAPHICS_RASTER=1` activa el de hardware para pruebas.
- Los hilos de juego, render y preparación piden prioridad y núcleos rápidos y,
  en Android 13 (API 33) o posterior, registran una sesión de rendimiento ADPF
  si el sistema la ofrece; las llamadas son solo pistas y los fallos se
  ignoran. `KON_NO_SCHED_HINTS=1` lo desactiva.
- Las texturas se decodifican por imagen completa (mismos píxeles que la ruta
  por texel, comprobado en las pruebas) y la caché de texturas decodificadas en
  GPU admite 256 entradas y 128 MiB.
- En Android 13 (API 33) o posterior el juego sigue el refresco real de la
  pantalla (un panel «120 Hz» va a unos 120,14 Hz) moviendo su reloj de
  fotogramas unos microsegundos; el ritmo de la música y el juicio no cambian
  porque el juego avanza por tiempo real. La lectura del mando y del táctil se
  alinea con el inicio de cada fotograma en vez de usar un reloj propio. El
  presentador guarda hasta 2 fotogramas, descarta los caducados y, si se queda
  un fotograma de más en cola, el ritmo retrocede un refresco para vaciarla y
  no sumar retraso. Alrededor de un
  18 % menos de ciclos de CPU por segundo en Sunday Siesta y 39 % menos en los
  hilos auxiliares.
- En 0.7.0 la **Resolución adaptable** está desactivada por defecto y conserva
  la preferencia guardada de instalaciones anteriores; para resolución fija,
  comprueba que está desmarcada y reinicia.
- **Medición de referencia (Galaxy S24 Ultra, Adreno 750, binario final):** con
  4× fija, objetivo de 120 FPS, sin resolución adaptable y grabador apagado,
  usando tiempos reales de pantalla de SurfaceFlinger durante la canción entre
  los segundos 107 y 232, con el teléfono conectado y sin enfriar entre canciones, Sunday Siesta
  marcó 120,02 FPS de media en
  pantalla (peor segundo 117; 15 retrasos de un refresco entre unos 15.000;
  máximo 16,6 ms en pantalla) y de 38,3 a 44,2 °C; Humming Bird marcó 120,10 FPS
  (peor segundo 119; 4 retrasos; máximo 16,6 ms) y de 42,3 a 45,1 °C. Una
  tanda anterior tuvo de 12 a 16 retrasos por canción y un fotograma de 25 ms
  en cada una. El retraso mediano entre fotograma entregado y pantalla fue de
  16,0 y 19,7 ms, parecido al de antes de la sincronización (18–19,5 ms). Antes de estos cambios, en caliente:
  119,4–119,6 FPS, peor segundo 106–111, 73–94 refrescos repetidos y cortes de
  hasta 33 ms. La medida es de ese móvil y de esas dos canciones, sin jugar a
  mano: en otros dependerá de la GPU. Los 120 FPS son un objetivo, no una
  garantía.
- **Tiempos a 60 y 120 FPS:** corregida la tarjeta «Tension Up!»/«Tension
  Down» (0,98 s a 120 FPS en vez de 2,33 s; ahora 2,28 s medidos) y el corte
  del personaje a mitad del giro; los fundidos de pantalla a blanco/negro iban
  hasta 4 veces más rápidos (0,12 s frente a ~0,45 s; ahora ~0,45 s); también
  una animación secundaria de materiales y tres esperas contadas en fotogramas
  (historia/menú, modo Cagayake de canción y pantalla de resultados). Ahora
  duran lo mismo a cualquier FPS; a 30 FPS ya era correcto. Por este cambio de
  parche hay que volver a preparar el juego en Android tras actualizar.

## Estado y límites

- Las notas de la 0.7.0
  ([docs/RELEASE_0.7.0.md](../docs/RELEASE_0.7.0.md)) describen el rasterizado
  Vulkan por hardware en resoluciones ampliadas, la decodificación de texturas
  por imagen completa, la planificación de hilos con sesión de rendimiento del
  sistema, las correcciones Vulkan a 4× (mezcla de capas, color y muestras de
  texturas HD), el intercambio rojo/azul en la presentación Android, la
  resolución adaptable desactivada por defecto y las correcciones de tiempo a
  60/120 FPS. La preferencia guardada de instalaciones anteriores se conserva.
- En el Galaxy S24 Ultra, la medición de referencia con el binario final a 4×
  fija, objetivo 120 FPS y sin resolución adaptable es de 120,02 FPS de media en
  pantalla en Sunday Siesta y 120,10 en Humming Bird, con 15 y 4 fotogramas
  retrasados de unos 15.000 y máximo 16,6 ms. La medida es de ese móvil, de esas
  dos canciones y sin jugar a mano: en otros dependerá de la GPU, y 120 FPS
  sigue siendo un objetivo. La actualización desde la 0.6.1 ya se comprobó en un
  Galaxy S24 Ultra con una copia de la app con otro identificador: instalarla
  encima conservó partida, ISO importada, ajustes y caché; volver a preparar
  recompiló 5 de 137 unidades en unos 25 s y el juego arrancó; una preparación
  completa con la 0.6.1 tardó unos 6 min 34 s. Siguen sin probarse la
  preparación desde cero con la 0.7.0, jugar a mano y otros móviles. La
  incidencia de Humming Bird de 0.6.0 no se reproduce en las grabaciones
  completas de 0.7.0, pero sigue pendiente de confirmar jugando a mano y no se
  da por cerrada.
- La preparación en el dispositivo requiere espacio libre y tiempo (compila el
  corpus en segundo plano). El rendimiento sostenido, el audio, los mandos
  físicos y el tacto deben comprobarse en un móvil ARM64 real; el emulador
  x86_64 solo valida la app, el diagnóstico y el flujo básico.
- `game.kon` (y `libkon_game.so`/`pkon.elf`) es material derivado de la ISO:
  no se publica ni se comparte. La clave y contraseña de firma
  (`config/android-test.keystore` y `.pass`) son privadas y tampoco se
  publican.
