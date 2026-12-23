# Historial de versiones

Cambios de cada versión publicada. El estado comprobado y sus evidencias están
en [ROADMAP.md](ROADMAP.md).

## [0.8.2](RELEASE_0.8.2.md) — 23 de diciembre de 2026

- Windows y Android pueden presentar directamente el fotograma de alta
  resolución en Vulkan y evitan copias innecesarias de color y profundidad.
- En Android ARM64 se reutilizan búferes de triángulos y se evitan
  comprobaciones repetidas de geometría.
- El recompilador recupera seis funciones omitidas. El reloj de Yui ya
  puede consultar la hora local.
- Corregido el icono del mando en el aviso de *Let's Go*.

### Rendimiento a 4×

En *Fuwa Fuwa Time* a 4× y 120 FPS seleccionados en la AYN Thor, la última
optimización de geometría redujo un **11,48 %** los ciclos de CPU del hilo
de renderizado y un **1,50 %** los del juego completo. Comparamos el mismo
tramo de 30 segundos en dos compilaciones de desarrollo de la 0.8.2.
Cada par de barras usa su propia referencia. G significa mil millones de
ciclos. Los ahorros se solapan y no se suman.

![Reducción de ciclos de CPU del 45,61 % en el procesamiento de vértices, del 11,48 % en el hilo de renderizado y del 1,50 % en el juego](performance-0.8.2-cpu.svg)

Las **19 canciones** llegaron a Resultados a resolución fija de 4× en los
tres dispositivos gráficos durante el desarrollo. Las barras muestran los
FPS medios frente a los seleccionados. En la Thor usamos el ventilador en
modo silencioso y dejamos enfriar la consola entre canciones. En Windows
obtuvimos 38 pasadas válidas en 46 intentos, una por canción y gráfica.

![FPS medios a 4× en 19 canciones. AYN Thor 118,17 de 120, Radeon 780M y RTX 5050 Laptop 165 de 165 redondeados](performance-0.8.2-fps.svg)

## [0.8.1](RELEASE_0.8.1.md) — 21 de diciembre

- **Iconos de botones del mando (Windows y Android):** notas inclinadas sin
  borde rojo, notas mantenidas recoloreadas por completo (cabeza, línea y
  remates), letras centradas y carteles y aros «PUSH BUTTON» sin restos del
  símbolo antiguo (`native_glyphs.hpp`, `native_glyph_test`).
- **Desbloquear todo (Windows y Android):** acción en la sección de partidas
  del lanzador que pone a 100 % los 924 marcadores de la propia partida, con
  copia de seguridad previa en `userdata/backups/unlock-*` (formato en
  [PARTIDA.md](PARTIDA.md)).
- **Fudepen lenta en Android:** el rasterizador por hardware admite las
  mezclas PSP `0xAA` (factores fijos) y `0xA2` con factor de destino distinto
  de blanco. En la AYN Thor a 120 FPS y 4×, de 35 a 118 FPS.
- **Windows dibuja con el rasterizador por hardware** (antes solo Android;
  `KON_COMPUTE_RASTER=1` conserva el de cómputo). Radeon 780M a 4× y 120 FPS:
  Hotchkiss y Fudepen pasan de 95-106 a 120 FPS. El de cómputo también acelera
  la mezcla `0xAA` y otras capas de Fudepen (clases 6, 8 y 9 del modo 4×).
- **Pruebas:** ocho canciones nuevas a 120 FPS y 4× en la AYN Thor
  (`work/prof_081/canciones/RESULTADOS.md`).

## [0.8.0](RELEASE_0.8.0.md) — 20 de diciembre

- **Calidad automática de vídeo (Windows y Android):** en una instalación nueva
  elige los hercios de la pantalla y la mayor resolución interna que vaya
  fluida; si va lento, baja resolución o FPS y recuerda lo aprendido. Quien
  actualiza conserva sus ajustes y puede activar **Automático** en el lanzador,
  Ajustes o el menú de la partida. En Android avisa si el sistema limita la
  pantalla a 60 Hz; hay que activar la opción de pantalla fluida (en la AYN
  Thor, «Pantalla fluida» en Ajustes > Pantalla).
- **Audio en consolas Android:** corregidos los chasquidos y microcortes con la
  salida de audio normal (visto en la AYN Thor): el mezclador consumía de golpe
  más sonido del que el juego tenía listo.
- **Audio en móviles con salida rápida (Android):** corregido el petardeo del
  Galaxy S24 Ultra con Android 17. El sistema entregaba un búfer de 1068
  muestras para bloques de 1024 y se vaciaba unas 31 veces por segundo.
- **Pausas en plena canción:** al seguir jugando, el juego espera a que el
  sonido arranque de verdad (unos 155 ms en el Galaxy S24 Ultra). Antes la
  música quedaba por detrás de las notas.
- **Refresco real de la pantalla (Android):** el juego mide el refresco real
  del panel (la AYN Thor anuncia 120 Hz y refresca a 118) y sigue su paso, sin
  saltarse fotogramas.
- **Menos calor (Android):** la GPU dibuja la imagen ya girada en el búfer de la
  pantalla, sin copia por CPU ni recomposición del sistema (con vuelta al camino
  anterior si el dispositivo no puede). Geometría 3D más rápida e idéntica bit a
  bit al PC (`native_geometry_equivalence_test`) y menos despertares del audio,
  el renderizador y el planificador. En la AYN Thor, del ~220 % al ~110 % de un
  núcleo y unos 10 °C menos a 120 FPS y 4×.
- **Menú durante la partida (Windows y Android):** FPS, resolución,
  estadísticas, controles, reportar un fallo y salir al lanzador. Se abre con
  el engranaje en Android, con F1 en Windows y con Start + Select un segundo en
  ambos. En Windows, la música se detiene al instante al abrirlo. Pausa el
  juego, salvo en partidas locales o en línea.
- **Interfaz en español e inglés**, elegida en el primer inicio.
- **Actualizaciones:** aviso al abrir el lanzador, pantalla de novedades tras
  actualizar y tablón con los cambios de todas las versiones.
- **Reportar un fallo:** abre una issue de GitHub ya escrita desde la cuenta del
  jugador, con vista previa y sin rutas. Guarda en Descargas un registro de la
  partida, también limpio, para adjuntarlo (en Android, desde la versión 10). Tras un cierre inesperado, el lanzador
  lo ofrece una vez; en Android, al volver al lanzador.
- **Seguridad y privacidad:** los informes de fallo quitan IP, servidores y
  paquetes de red; las actualizaciones solo se descargan de GitHub por HTTPS y
  en Windows se comprueba su SHA-256.
- **Estadísticas en pantalla**, cada una por separado y sin permisos especiales.
- Android: si el juego termina solo, vuelve al lanzador en lugar de dejar la
  última imagen en pantalla. Atrás abre el menú en vez de cerrar la partida.
- **Bloques negros a 1× en Android:** el controlador de la Adreno 740 (Android
  13) perdía la máscara del bit 31 con la que el núcleo rápido marcaba los
  triángulos que cubren un grupo entero, y leía la cabecera del dibujo de otra
  dirección. La marca va ahora en el bit bajo. Afectaba al valor inicial de una
  instalación nueva. Nueva prueba `native_vulkan_fast_test`.
- Android 14 y anteriores: el lanzador recupera sus márgenes y tamaños.

## [0.7.0](RELEASE_0.7.0.md) — 19 de diciembre

- **Tiempos a 60 y 120 FPS (Windows y Android):** la tarjeta «Tension Up!» /
  «Tension Down» se cortaba (0,98 s a 120 FPS en vez de 2,33 s) y el personaje
  aparecía cortado a mitad del giro; los fundidos de pantalla a blanco/negro
  iban hasta 4 veces más rápidos (0,12 s en vez de ~0,45 s); también se
  corrigen una animación secundaria de materiales y tres esperas contadas en
  fotogramas (historia/menú, modo Cagayake de canción y pantalla de
  resultados). Ahora duran lo mismo a cualquier FPS (medido a 120 FPS:
  tarjeta 2,28 s y fundido ~0,45 s). A 30 FPS ya era correcto.
- **Vulkan a 4× (Windows y Android):** los lotes se separan por clases de
  dibujo para conservar el orden de mezcla y profundidad; se corrigen errores
  de color entre capas, la repetición de un mismo color en muestras distintas
  de texturas HD y el intercambio de rojo y azul en la presentación de Android.
  En Android, las resoluciones ampliadas (2×–4×) usan por defecto rasterizado
  por hardware Vulkan, con el camino de cómputo como reserva; en Windows sigue
  el de cómputo por defecto.
- **Sincronización con la pantalla (Android 13 o posterior):** el juego sigue
  el refresco real de la pantalla (un panel «120 Hz» va a unos 120,14 Hz)
  moviendo su reloj de fotogramas unos microsegundos; el ritmo de la música y
  el juicio no cambian porque el juego avanza por tiempo real. La lectura del
  mando y del táctil se alinea con el inicio de cada fotograma en vez de tener
  su propio reloj. El presentador guarda hasta 2 fotogramas, descarta los
  caducados y, si se queda un fotograma de más en cola, el ritmo retrocede un
  refresco para vaciarla y no sumar retraso. Alrededor de un 18 % menos de ciclos de CPU por segundo en Sunday
  Siesta y 39 % menos en los hilos auxiliares.
- **Rendimiento Android:** los hilos que producen fotogramas piden prioridad y
  núcleos rápidos, y en Android 13 o posterior usan una sesión de rendimiento
  del sistema cuando está disponible. Las texturas se decodifican por imagen
  completa en lugar de texel a texel y la caché de texturas decodificadas en
  GPU sube a 256 entradas (128 MiB).
- **Medición en Galaxy S24 Ultra (Adreno 750, binario final, 4× fija, objetivo
  120 FPS, sin resolución adaptable, grabador apagado, tiempos reales de
  pantalla de SurfaceFlinger, canción entre los segundos 107 y 232, teléfono
  conectado y sin enfriar entre canciones):** Sunday Siesta, 120,02 FPS de media en
  pantalla (peor segundo 117; 15 retrasos de un refresco entre unos 15.000;
  máximo 16,6 ms en pantalla) y de 38,3 a 44,2 °C; Humming Bird, 120,10 FPS
  (peor segundo 119; 4 retrasos; máximo 16,6 ms) y de 42,3 a 45,1 °C. Una
  tanda anterior tuvo de 12 a 16 retrasos por canción y un fotograma de 25 ms
  en cada una. El retraso mediano entre fotograma entregado y pantalla fue de
  16,0 y 19,7 ms, parecido al de antes de la sincronización (18–19,5 ms). Antes de estos cambios, en
  caliente: 119,4–119,6 FPS, peor segundo 106–111, 73–94 refrescos repetidos y
  cortes de hasta 33 ms. Medido solo en un Galaxy S24 Ultra, en esas dos
  canciones y sin jugar a mano. El ajuste de 120 FPS es un objetivo, no una
  garantía. La incidencia de Humming Bird de 0.6.0 no se reproduce en las
  grabaciones completas de 0.7.0, pero sigue pendiente de confirmación manual y
  no se da por cerrada.
- **Resolución adaptable:** desactivada por defecto en Android; se conserva la
  preferencia guardada de instalaciones anteriores. Para resolución fija hay
  que desmarcarla en Ajustes y reiniciar el juego si estaba activada.
- **Listas GE:** `CALL`/`RET` restaura la dirección de offset para `VADDR`
  relativo y los datos de matriz o huesos fuera de su array se ignoran sin
  volver al índice 0; la prueba de profundidad `ALWAYS` sin escritura se omite.
- **Actualización Android (comprobada en Galaxy S24 Ultra con una copia de la
  app con otro identificador):** instalar la 0.7.0 sobre la 0.6.1 conservó la
  partida, la ISO importada, los ajustes y la caché de compilación; pulsar
  **Preparar juego** recompiló 5 de 137 unidades en unos 25 s y el juego
  arrancó. Una preparación completa con la 0.6.1 tardó unos 6 min 34 s. Tras
  instalar hay que volver a pulsar **Preparar juego**; los archivos ya
  importados y las partidas se conservan y, si sigue la caché de la 0.6.1,
  solo se recompilan las partes cambiadas. Siguen sin probarse: preparar desde
  cero con la 0.7.0, jugar a mano y otros móviles.
- **Preparación del juego (Android):** al terminar **Preparar juego**, el texto
  «Preparando el juego…» ya no se queda en pantalla.

## [0.6.1](RELEASE_0.6.1.md) — 17 de diciembre

- **Memoria y presentación Vulkan (Windows y Android):** eliminada la reserva
  duplicada de las imágenes de presentación y reducido el límite de búferes de
  almacenamiento de 4 a 3 (328 → 294 MiB en la Radeon 780M, con 226 MiB de
  memoria de dispositivo para imágenes). Al ampliar o redimensionar la ventana
  se reserva una imagen libre y nunca se sobrescribe una que aún se esté
  leyendo; si se agotan, se conservan intactas las que siguen en uso.
- **Cola de dibujos sin crecimiento de memoria:** el almacenamiento de dibujos
  se reutiliza por clases de tamaño con un límite por clase (2 MiB × 8 = 16 MiB
  como máximo del pool) en lugar de conservar el modelo más grande procesado
  en cada posición. La prueba de 4.096 dibujos y 562.508 triángulos pasa de
  453.017.600 a 3.619.000 bytes retenidos; en el Galaxy S24 Ultra la cola queda
  acotada a unos 20 MiB durante la canción.
- **Caché de texturas reescaladas:** la antigüedad de cada imagen se actualiza
  al pedirla el dibujo y no cuando termina el hilo de trabajo, de modo que las
  peticiones antiguas no desalojan las nuevas; los trabajos cancelados pueden
  volver a pedirse y el presupuesto de memoria se respeta. Corregido además
  que al recargar solo una parte de la paleta de un paquete HD se conservara
  la sustitución anterior de otra imagen.
- **Renderizado:** corregida la espera entre lotes Vulkan en vuelo cuando el
  color o la profundidad comparten búfer, y filtrados los quads de juicio
  obsoletos que hacían parpadear el atlas de aciertos un fotograma. Shaders de
  raster acotados y optimizados; pruebas nuevas de cobertura de píxeles.
- **Velocidad y FPS:** el modo de 30 FPS avanza el tiempo de juego según el
  tiempo real transcurrido (también en fotogramas tardíos, con un máximo de
  250 ms por actualización) y al cambiar de FPS en vivo se realinea el reloj
  sin saltos; la resolución adaptativa ignora ventanas de otro objetivo de FPS,
  no recupera escala a mitad de canción y aplica un retroceso progresivo tras
  un fallo.
- **Android:** presentación 1× sin copia intermedia y conversión de color a un
  cuarto de los píxeles; menos reservas Vulkan; el mando físico (XInput/HID)
  admite rangos de uso y ejes con signo, conserva las pulsaciones pendientes
  entre lecturas y devuelve los símbolos táctiles al desconectarse. En Android
  se filtran los reportes repetidos del mando en `PadInputState` para no
  duplicar pulsaciones y una pulsación corta se libera en cuanto alguna muestra
  leída la contiene. Se limpian los restos de importaciones HD interrumpidas
  (`hd-pending`/`hd-backup`) y un directorio de transacción vacío sin marcador
  ya no impide abrir la aplicación.
- **Windows y entrada:** los ejes HID con signo se escalan con su rango físico
  cuando existe, el búfer `RAWINPUT` se alinea y valida antes de leerlo, y los
  glifos vuelven a los táctiles al desconectar un mando (PlayStation por
  defecto en Android). Paquetes de texturas HD: al validar `hash` e
  `ignoreAddress` prevalece la última opción del INI y se ignoran rutas ajenas
  a `textures/`.
- **Actualizaciones y audio:** el instalador de actualizaciones evita dos
  instancias simultáneas y distingue los errores de reversión incompleta; la
  barra de progreso sigue indeterminada si el servidor no indica el tamaño y
  el reloj de `waveOut` no retrocede por el jitter del controlador.
- **Salas online:** al cerrar o reconectar el relay se descartan los flujos PTP
  retransmitidos y sus pares; los datos pendientes por flujo y la cola de
  aperturas tienen límite (2 MiB y 64) y un frame del tamaño máximo ya no
  cierra el enlace.

Comprobado el 17 de diciembre con el binario final `39add4a7…`:

- **PC, Radeon 780M:** *Watashi no Koi wa Hotchkiss* (Yui, Normal) completa
  hasta la pantalla de resultado con **Rango A** y **39.330 puntos** (idéntico
  a la referencia de 0.6.0). 45/45 pruebas CTest, 40 de Python, 12 Java de host
  y compatibilidad GPU AMD.
- **Galaxy S24 Ultra (APK de prueba con id propio, sin red):** *Humming Bird*
  completa con **Rango S** y **58.310 puntos** (`Perfect Cleared`). En los
  160 s centrales, 9.553 fotogramas nuevos a 59,71 FPS únicos, sin fundidos a
  negro durante la canción (`dark_in_interval` vacío) y con un hueco máximo de
  40,1 ms; la cola de dibujos queda estable en unos 30 MiB. **Sigue abierta**
  la incidencia de Humming Bird tras varias canciones seguidas.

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
