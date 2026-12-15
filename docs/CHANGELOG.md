# Historial de versiones

Cambios de cada versión publicada. El estado comprobado y sus evidencias están
en [ROADMAP.md](ROADMAP.md).

## [0.6.0](RELEASE_0.6.0.md) — 15 de diciembre

- Vulkan en Android reserva 128 MiB menos en dispositivos que usan cachés
  separadas para la transferencia y el renderizado, como el Galaxy S24 Ultra.
- Seguimiento de un fallo visual intermitente en Humming Bird. Sigue abierto.

- **Compatibilidad de discos y diagnósticos (Windows y Android, issue #1):**
  soporte de **ISO** y **CSO estándar (CISO v1)** de PSP `ULJM05709` (edición
  japonesa y traducciones inglesas ya aplicadas, incluyendo `EBOOT.OLD` en
  imágenes reparcheadas y `EBOOT.BIN` con relleno o ya descifrado). Cambio
  automático de idioma al instalar la edición inglesa y mensajes claros con
  pasos concretos al detectar archivos incompatibles (edición HD de PS3
  `BLJM60472`/`NPJB40002`, otros juegos de PSP, ZIP/7z/RAR, parches xdelta,
  PBP o ZSO).
- **Estabilidad visual y de audio:** eliminado el destello de un fotograma de
  la hoja de aciertos (`Perfect`/`Great`/`Good`/`Bad`/`Miss`) drenando listas
  GE pendientes antes de la siguiente trama y filtrando quads obsoletos del
  atlas de aciertos; reconexión inmediata de AAudio en Android ante
  `AAUDIO_ERROR_DISCONNECTED`.
- **Velocidad constante y rendimiento sostenido:** el reloj de ritmo compensa
  retrasos de fotogramas también a 30 FPS (con tope de 250 ms por actualización
  en Windows y Android para mantener la velocidad de juego si bajan los FPS sin
  provocar saltos tras pausas); nueva opción **Resolución adaptable** en
  Android (`Ajustes`) que reduce dinámicamente de 2× a 1× bajo carga térmica y
  recupera 2× al estabilizarse.
- **Paquetes opcionales de texturas HD (formato PPSSPP):** carga opcional por
  hash XXH64 (`ignoreAddress = true`) desde `mods/hd/` en Windows y mediante
  **Archivos del juego → Importar texturas HD (ZIP)** en Android, con aplicación
  a texturas compartidas entre las ediciones japonesa e inglesa (no se incluyen
  texturas ni archivos del juego).

## [0.5.0](RELEASE_0.5.0.md) — 14 de diciembre

- **Calidad gráfica y antialiasing (Windows y Android):** filtro de bordes en
  presentación (`present_edges.glsl`), muestreo completo por píxel en sprites
  y textos proyectados a 2×/3×/4×, escalado híbrido sin efecto «plastilina» en
  ilustraciones 2D (pantalla de título) y early-Z en el shader por bloques 3×/4×.
- **Contador de FPS personalizable (Windows y Android):** estilo minimalista
  sin fondo por defecto, con opciones de **posición** (4 esquinas), **tamaño**
  (`Pequeño`/`Mediano`/`Grande`) y **fondo** (`Sin fondo`/`Translúcido`).
- **Interfaz mejorada en Android:** lanzador principal, Ajustes y Controles
  rediseñados con botones grandes, textos más legibles, vista adaptativa en
  horizontal y conservación del estado al girar la pantalla.
- **Estabilidad:** correcciones de minimizado/redimensionado Vulkan y respaldo
  automático de GPU en Windows; correcciones de ciclo de vida (`GlobalRef`,
  `surfaceChanged`, `WindowInsets`) en Android.

## [0.4.0](RELEASE_0.4.0.md) — 14 de diciembre

- **Windows** incorpora un lanzador para instalar el juego, configurar los
  gráficos, el audio, el idioma y los controles, y volver a jugar al salir.
  La opción `--quick-play` conserva el arranque directo.
- **Android ARM64** incorpora Vulkan con caché y presentación asíncrona,
  conserva la opción por CPU y mejora la reanudación del audio.
- **Controles táctiles** con nueva cruceta, símbolos de colores y vista previa
  multitáctil. Se pueden guardar el tamaño, la altura y la opacidad por separado
  de la configuración del mando físico.
- Se han añadido comprobaciones de los archivos de la APK, sus fuentes y
  el kit de reenlace antes de preparar las descargas.

## 0.3.0 — 13 de diciembre

- **Compatibilidad de traducciones inglesas (issue #1):** el instalador de
  Windows y el de Android aceptan cualquier variante válida del parche inglés
  (instalador con opciones personalizadas o parche xdelta) y `EBOOT.BIN` ya
  descifrado, verificando `EBOOT.BIN` y `snd.cpk` originales (ULJM05709) más la
  integridad estructural de `std.cpk` (normalizando mayúsculas y separadores).
- **Windows:** corregida la reserva de descriptores Vulkan (de 6 a 8),
  reparación y publicación atómica de extracciones, límites de compilación y
  claves de caché, y manifiesto `manifest.json` en la release. Canción completa
  verificada en AMD Radeon 780M (Vulkan residente, 60,00 FPS, RANK S).
- **Android (ARM64):** compilación completa en el propio teléfono con el nuevo
  parcheador nativo de FPS (`libkon_logicpatch.so`), liberación inmediata en
  acordes multitáctiles, aislamiento por mando físico, botones táctiles de alto
  contraste despejados del contador FPS, `WindowInsets` en Ajustes/Controles y
  protecciones de ciclo de vida/OSK. Verificado en hardware físico ARM64
  (actualización 0.2.0 → 0.3.0, compilación en dispositivo y juego real).
  Detalles completos en [RELEASE_0.3.0.md](RELEASE_0.3.0.md).

## 0.2.0 — 26 de octubre

- Android: primera APK pública base (1,52 MB, firmada, sin datos ni código del
  juego) con actualizador desde GitHub, exportación/importación de partidas por
  SAF y diagnóstico del núcleo PSPRecomp. La integración del juego sigue en
  curso; esta APK base no es jugable. La compilación personal jugable se genera en el PC con la ISO del jugador aciertos verificados (Perfect 1/Great 2) y no se publica.
- Glifos: CHECK! conserva su aro, la X del cartel «PUSH» queda dentro del
  círculo y los badges se centran; las notas no cambian.
- Menú de canciones: espera corregida. El contador `[+64] = 1×fps` de
  `0x0886B128` se decrementaba con `kon_logic_step30`; ahora usa 30, así que el
  tramo «PLEASE WAIT» dura ~1 s a cualquier tasa (a 165: lista a 44,5 s frente
  a 48,5 s antes). 42/42.
- Actualizaciones: diálogo propio en el lanzador de Windows (`--check-updates`)
  con descarga e instalación en hilo aparte, y menú Android con verificación
  SHA-256/firma y `PackageInstaller`. Partidas y ajustes se conservan.

## 0.1.1 — 25 de octubre

Release de mantenimiento: sin cambios en el juego verificado.

- Empaquetado y seguridad: el paquete incluye la versión exacta de FFmpeg y el
  enlace a su código fuente (LGPL), y `tools/make_release.py` ejecuta
  automáticamente `tools/audit_public.py --release` sobre la carpeta y los dos
  ZIP, abortando si falla.
- Capa de plataforma para Android (archivos, esperas, calendario, energía,
  bibliotecas, imágenes, red, audio, teclado, mandos, Discord y auriculares).
- Ayuda F1 rediseñada: el panel y la fuente escalan con la resolución interna,
  con texto ajustado y legible de 272p a 1088p (antes eran 5 px a 1088p).
- Ayuda F1 y guía de controles aclaran que el botón de confirmar/volver lo
  decide cada pantalla: en la traducción inglesa ✕ (Z) confirma y ○ (X) vuelve.
- Ventana online: avisos al crear una sala sin red o con el puerto ocupado, al
  copiar sin sala y al unirse con el campo vacío; errores de conexión y router
  en español y ventana más amplia para los códigos.
- Lanzador, instalación y actualización: los errores dicen qué hacer (ISO
  correcta, paquete completo, espacio en disco, reinicio manual).
- Parche reproducible de PSPRecomp (`tools/psprecomp_patch.py`) y herramientas
  de publicación (auditoría, exportación e importación segura).
- Base de REA y pruebas de portabilidad a aarch64.

## 0.1.0 — 10 de octubre

- Primera release pública.
- Modelo «trae tu ISO»: el paquete no incluye datos ni código del juego; el
  lanzador instala la ISO del jugador y prepara el juego en su PC.
