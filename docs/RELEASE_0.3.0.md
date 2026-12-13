# K-On! Houkago Live!! Recompiled 0.3.0 — correcciones y estabilidad

Beta **0.3.0** para Windows y Android (`arm64-v8a`). **No incluye el juego ni
sus datos**: requiere tu propia ISO de PSP (ULJM05709 japonesa o cualquier
variante válida de la traducción inglesa).

## Windows

- Corregida una reserva insuficiente de descriptores Vulkan que impedía
  arrancar el renderer residente después del cambio a almacenamiento dividido.
- El instalador comprueba también el sonido y el ejecutable, además de los
  datos del idioma; volver a elegir la ISO permite reparar archivos dañados.
- Acepta cualquier variante válida de la traducción inglesa (instalador
  personalizado o parche xdelta) y ejecutables `EBOOT.BIN` ya descifrados que
  conserven el ejecutable y el banco de sonido originales de ULJM05709,
  validando la estructura íntegra de `std.cpk` (corrige el issue #1).
- Corregida la instalación japonesa sobre una instalación previa solo inglesa,
  cuya carpeta japonesa ya podía contener el sonido compartido.
- La extracción anterior se aparta antes de publicar la nueva y se recupera si
  falla el cambio de nombre. Los datos se verifican antes de sustituirlos.
- La primera compilación limita los procesos según los núcleos y la memoria
  disponible. Sus claves de caché incluyen las opciones de compilación.
- El actualizador exige una identidad de herramientas válida para elegir el
  paquete pequeño. La preparación conjunta incluye el manifiesto de Windows.

Descarga prevista: `K-On.Houkago.Live.Recompiled-v0.3.0-windows.zip`.
El paquete `-actualizacion.zip` queda reservado al actualizador.

## Android

- Los acordes táctiles liberan inmediatamente el dedo levantado, sin esperar a
  otro movimiento. Cancelar la entrada y perder foco liberan los controles.
- El estado de botones y ejes es independiente para cada mando. Desconectar un
  mando elimina también sus pulsaciones pendientes, conservando los toques
  cortos legítimos hasta su lectura.
- El botón Jugar se desactiva cuando faltan archivos esenciales y permanece
  consistente al terminar o fallar otras acciones del lanzador. Elegir de nuevo
  la ISO verifica hashes/integridad y repara datos ausentes, truncados o
  corruptos; además admite cualquier variante válida de la traducción inglesa
  (instalador o xdelta) y `EBOOT.BIN` ya descifrado, normalizando mayúsculas y
  separadores de ruta.
- Se liberan los descriptores de ISO que fallan al abrirse o analizarse y se
  comprueba la escritura antes de publicar una extracción.
- Las acciones principales permanecen accesibles cuando cambia un mensaje de
  estado; se retiraron textos que describían la aplicación como una base sin
  juego integrado. Importar un `game.kon` limpia metadatos de compilaciones
  previas en el dispositivo.
- Los controles táctiles usan contraste oscuro semitransparente con borde para
  mantenerse visibles sobre pantallas claras y oscuras, y los botones L/R dejan
  despejado el contador de FPS y la ayuda. Las pantallas de Ajustes y Remapeo
  aplican `WindowInsets` para evitar solapamientos con la barra de estado en
  Android 15–17.
- Las llamadas de ciclo de vida comprueban que el runtime esté disponible antes
  de invocarlo (incluyendo la liberación de mandos en pausa), y el diálogo de
  entrada de texto (OSK) entrega siempre respuesta al cancelarse para evitar
  bloqueos.
- El parcheador de FPS dispone de fuente y receta de compilación versionadas.
  Su salida Android x86_64 coincide con la referencia Python en los 129 archivos
  comprobados. Compilarlo para ARM64 no demuestra todavía el pipeline completo
  de preparación o sincronización en un teléfono.
- El empaquetado corrige los separadores de rutas de aapt2 en Windows antes de
  firmar. La candidata conserva firma, identificador de aplicación, avisos y
  fuentes de sus herramientas; versionCode pasa a 300.

Descarga prevista: `KOn-Houkago-Live-Recompiled-0.3.0-android.apk`, ARM64.
Se instala encima de la versión anterior. No se debe desinstalar la app para
actualizarla y conservar sus datos.

## Archivos de la release

- `K-On.Houkago.Live.Recompiled-v0.3.0-windows.zip`
- `K-On.Houkago.Live.Recompiled-v0.3.0-actualizacion.zip`
- `manifest.json`
- `KOn-Houkago-Live-Recompiled-0.3.0-android.apk`
- `manifest-android.json`
- `SHA256SUMS.txt`

Los manifiestos y los hashes se generan de los paquetes finales. No se deben
copiar los hashes de la 0.2.0 ni publicar una combinación de paquetes de
distintas compilaciones. `tools/prepare_release_assets.py` verifica el conjunto.

## Verificación y trabajo restante

Se han ejecutado las 44 pruebas C++ de Windows (44/44 PASS), las 23 pruebas de
herramientas Python (23/23 PASS), las pruebas Vulkan de compatibilidad y
almacenamiento dividido (AMD Radeon 780M y RTX 5050), una canción completa en
Windows con Vulkan residente en AMD Radeon 780M (60,00 FPS constantes y
RANK S / PERFECT CLEARED con entrada sintética y partida privada), pruebas Java
de Android (6/6 PASS), eventos multitáctiles reales del framework en emulador,
pruebas del latch nativo de entrada, comparación 129/129 del parche de FPS y la
auditoría y validación conjunta del lote de 6 archivos de la release.

En teléfono físico ARM64 (Galaxy S24 Ultra, Snapdragon 8 Gen 3, Android 17 /
API 37) se verificó: actualización in-place de 0.2.0 (`versionCode 202`) a
0.3.0 (`versionCode 300`) conservando ISO y partidas (`DATA 1`), diagnóstico
nativo `KonProbe` (PASS), compilación completa en el propio teléfono (137
unidades + `libkon_logicpatch.so` + `libld.lld.so`, completada en segundo plano
sin errores), arranque en ~151 ms con AAudio MMAP de baja latencia, menús y
sala del club a ~56–60 FPS, canción 3D en ejecución (13–17 FPS en el renderer
por CPU actual), segundo arranque limpio en el mismo proceso y salida limpia.
También se midió en hardware el prototipo Vulkan ARM64 sobre Adreno 750: llega
a presentar imagen, pero el shader de cómputo actual tarda ~53 s en compilar y
rinde 10,4–13,0 FPS en 3D, por lo que 0.3.0 mantiene el renderer por CPU.

Siguen pendientes una canción completa superada en Android con comprobación
acústica humana de sincronización, mandos Bluetooth físicos y optimización de
rendimiento 3D en móvil (Vulkan nativo optimizado / FPS altos y resoluciones
superiores forman parte de futuras versiones).

## English summary

**0.3.0 beta** for Windows and Android (`arm64-v8a`), focused on broad English
translation patch compatibility (custom installer and xdelta variants, fixing
issue #1), installation repair, multitouch and controller input, Android UI and
OSK/lifecycle fixes, Vulkan startup allocation, compilation resource use, and
coherent release metadata. Verified on Windows (full song Rank S at 60.00 FPS
on AMD Radeon 780M) and on physical ARM64 hardware (in-place 0.2.0 -> 0.3.0
upgrade, full 137-unit on-device compilation with `libkon_logicpatch.so`,
AAudio MMAP low-latency output, menus/3D song execution and clean restart).
**No game data or code is included**: bring your own ISO. Full-song human
audio-sync check, physical Bluetooth controller testing, and mobile 3D GPU
optimization remain for future releases.
