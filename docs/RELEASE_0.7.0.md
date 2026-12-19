## English

### Changes

- **Timing at 60 and 120 FPS (Windows and Android):** the «Tension Up!» /
  «Tension Down» card was cut short (0.98 s at 120 FPS instead of 2.33 s) and
  left the character cut off halfway through the turn; screen fades to white
  or black were up to four times faster (0.12 s instead of about 0.45 s); a
  secondary material animation and three frame-counted waits (story/menu,
  Cagayake song mode and results screen) are also fixed. They now last the
  same at any frame rate (measured at 120 FPS: card 2.28 s and fade about
  0.45 s). At 30 FPS they were already correct.
- **Adaptive resolution (Android):** it is now off by default. A saved
  preference from an earlier install is kept. When off, the game keeps the
  resolution you chose; if it was on, clear **Resolución adaptable** in
  Settings and restart the game to use a fixed resolution.
- **Vulkan at 4× (Windows and Android):** draws with different transparency
  and depth rules are processed separately, preserving their order; this
  fixes color errors between layers and repeated colors across samples of HD
  textures. On Android, enlarged resolutions (2×–4×) use hardware Vulkan
  rasterization by default and fall back to the compute path when a draw is
  not supported. On Windows, compute rasterization remains the default. Red
  and blue no longer swap on Android presentation.
- **Screen sync (Android 13 or later):** the game follows the screen's real
  refresh rate: a panel sold as «120 Hz» runs at about 120.14 Hz, so the frame
  clock is nudged by a few microseconds to stay in step. Music speed and note
  judgement do not change because the game advances by real elapsed time.
  Controller and touch input are read at the start of each frame instead of on
  their own clock. The presenter keeps up to two finished frames and discards
  stale ones; if an extra frame stays in the queue, the timing slides back one
  refresh so the queue empties instead of adding delay.
- **Android performance:** the threads that prepare frames request priority
  and fast cores and, on Android 13 or later, use a system performance session
  when available. At higher internal resolutions, textures are decoded a whole
  image at a time to reduce pauses, and the cache of decoded GPU textures holds
  256 entries (128 MiB).
- **Less heat (Android):** CPU cycles per second were about 18 % lower in
  Sunday Siesta and 39 % lower on the helper threads.
- **Game preparation (Android):** when **Preparar juego** finishes, the
  «Preparando el juego…» text no longer stays on screen.
- **Graphics lists:** internal fixes preserve draw state and avoid visual
  errors in specific cases.

### Measurements and pending checks

- **Measured performance** (Galaxy S24 Ultra, Adreno 750, final build, fixed
  4×, 120 FPS target, adaptive resolution off, screen recorder off, real
  screen timestamps from SurfaceFlinger, song between seconds 107 and 232,
  phone connected and not cooled between songs): Sunday Siesta averaged 120.02
  displayed frames per second (worst second 117; 15 one-refresh delays out of
  about 15,000; longest frame 16.6 ms) and went from 38.3 to 44.2 °C. Humming
  Bird averaged 120.10 (worst second 119; 4 delays; longest frame 16.6 ms) and
  went from 42.3 to 45.1 °C. An earlier run had 12 to 16 delays per song and
  one 25 ms frame in each. The median delay from a finished frame to the
  screen was 16.0 ms in Sunday Siesta and 19.7 ms in Humming Bird, about the
  same as before this synchronization (18–19.5 ms). Before those changes, with the phone warm, the figures were
  119.4–119.6 FPS, worst seconds 106–111, 73–94 repeated refreshes and gaps of
  up to 33 ms. These results are from one Galaxy S24 Ultra and two songs,
  without playing by hand. The 120 FPS setting is a target, not a guarantee.
- **Update on the phone:** updating from 0.6.1 was checked on a Galaxy S24
  Ultra with a copy of the app using a different package identifier.
  Installing it over 0.6.1 kept the save, the imported ISO, the settings and
  the compilation cache; pressing **Preparar juego** again recompiled 5 of the
  137 units in about 25 s and the game started. A full preparation with 0.6.1
  took about 6 min 34 s. Still untested: preparing from scratch with 0.7.0,
  playing by hand and other phones.
- **Humming Bird:** the issue reported in 0.6.0 did not appear in complete
  0.7.0 recordings, but it still needs manual confirmation and is not
  considered closed.

### How to update

- **Windows:** use the launcher. After updating, it prepares the game again
  automatically and recompiles only what is needed.
- **Android:** install the APK over the previous version without uninstalling
  to keep your saves. Press **Preparar juego** again: game files already
  imported and saves are kept, and if the 0.6.1 compilation cache is still
  there it is reused, recompiling only the changed parts.

## Español

### Novedades

- **Tiempos a 60 y 120 FPS (Windows y Android):** la tarjeta «Tension Up!» /
  «Tension Down» se cortaba (0,98 s a 120 FPS en vez de 2,33 s) y dejaba al
  personaje cortado a mitad del giro; los fundidos de pantalla a blanco o negro
  iban hasta 4 veces más rápidos (0,12 s en vez de ~0,45 s); también se
  corrigen una animación secundaria de materiales y tres esperas contadas en
  fotogramas (historia/menú, modo Cagayake de canción y pantalla de
  resultados). Ahora duran lo mismo a cualquier FPS (medido a 120 FPS:
  tarjeta 2,28 s y fundido ~0,45 s). A 30 FPS ya era correcto.
- **Resolución adaptable (Android):** queda desactivada por defecto. Se
  conserva la preferencia guardada de instalaciones anteriores. Desactivada,
  el juego mantiene la resolución elegida; si estaba activada, desmarca
  **Resolución adaptable** en Ajustes y reinicia el juego para usar una
  resolución fija.
- **Vulkan a 4× (Windows y Android):** los dibujos con distintas reglas de
  transparencia y profundidad se procesan por separado conservando su orden;
  así se corrigen errores de color entre capas y la repetición de un mismo
  color en muestras distintas de texturas HD. En Android, las resoluciones
  ampliadas (2×–4×) usan por defecto el rasterizado por hardware Vulkan y
  pasan al camino de cómputo cuando un dibujo no es compatible. En Windows el
  rasterizado por cómputo sigue siendo el predeterminado. Se corrige el
  intercambio de rojo y azul en la presentación de Android.
- **Sincronización con la pantalla (Android 13 o posterior):** el juego sigue
  el refresco real de la pantalla: un panel «120 Hz» va a unos 120,14 Hz, así
  que el reloj de fotogramas se ajusta unos microsegundos para mantenerse en
  paso. El ritmo de la música y el juicio no cambian porque el juego avanza por
  tiempo real. La lectura del mando y del táctil se hace al inicio de cada
  fotograma en vez de usar un reloj propio. El presentador guarda hasta 2
  fotogramas y descarta los caducados; si se queda un fotograma de más en
  cola, el ritmo retrocede un refresco para vaciarla y no sumar retraso.
- **Rendimiento Android:** los hilos que preparan los fotogramas piden
  prioridad y núcleos rápidos y, en Android 13 o posterior, usan una sesión de
  rendimiento del sistema cuando está disponible. En resoluciones internas
  ampliadas, las texturas se decodifican por imagen completa para reducir
  pausas y la caché de texturas decodificadas en GPU admite 256 entradas
  (128 MiB).
- **Menos calor (Android):** alrededor de un 18 % menos de ciclos de CPU por
  segundo en Sunday Siesta y un 39 % menos en los hilos auxiliares.
- **Preparación del juego (Android):** al terminar **Preparar juego**, el texto
  «Preparando el juego…» ya no se queda en pantalla.
- **Listas gráficas:** correcciones internas para conservar el estado de los
  dibujos y evitar errores de visualización en casos concretos.

### Mediciones y pruebas pendientes

- **Rendimiento medido** (Galaxy S24 Ultra, Adreno 750, binario final, 4× fija,
  objetivo 120 FPS, sin resolución adaptable, grabador apagado, tiempos reales
  de pantalla de SurfaceFlinger, canción entre los segundos 107 y 232, teléfono
  conectado y sin enfriar entre canciones): Sunday Siesta, 120,02 FPS de media
  en pantalla (peor segundo 117; 15 retrasos de un refresco entre unos 15.000;
  máximo 16,6 ms en pantalla) y de 38,3 a 44,2 °C. Humming Bird, 120,10 FPS
  (peor segundo 119; 4 retrasos; máximo 16,6 ms) y de 42,3 a 45,1 °C. Una
  tanda anterior tuvo de 12 a 16 retrasos por canción y un fotograma de 25 ms
  en cada una. El retraso mediano entre fotograma entregado y pantalla fue de
  16,0 ms en Sunday Siesta y 19,7 ms en Humming Bird, parecido al de antes de
  la sincronización (18–19,5 ms). Antes de estos cambios, en
  caliente: 119,4–119,6 FPS, peor segundo 106–111, 73–94 refrescos repetidos y
  cortes de hasta 33 ms. Son resultados de un Galaxy S24 Ultra y dos canciones,
  sin jugar a mano. El ajuste de 120 FPS es un objetivo, no una garantía.
- **Actualización en el teléfono:** la actualización desde la 0.6.1 se comprobó
  en un Galaxy S24 Ultra con una copia de la aplicación con otro identificador
  de paquete. Instalarla encima de la 0.6.1 conservó la partida, la ISO
  importada, los ajustes y la caché de compilación; volver a pulsar **Preparar
  juego** recompiló 5 de las 137 unidades en unos 25 s y el juego arrancó. Una
  preparación completa con la 0.6.1 tardó unos 6 min 34 s. Siguen sin probarse:
  preparar desde cero con la 0.7.0, jugar a mano y otros móviles.
- **Humming Bird:** la incidencia de 0.6.0 no apareció en las grabaciones
  completas de 0.7.0, pero sigue pendiente de confirmación manual y no se da
  por cerrada.

### Cómo actualizar

- **Windows:** usa el lanzador. Tras actualizar, vuelve a preparar el juego
  automáticamente y solo recompila lo necesario.
- **Android:** instala la APK sobre la versión anterior sin desinstalarla para
  conservar tus partidas. Vuelve a pulsar **Preparar juego**: los archivos del
  juego ya importados y las partidas se conservan y, si sigue estando la caché
  de compilación de la 0.6.1, se reutiliza y solo se recompilan las partes
  cambiadas.
