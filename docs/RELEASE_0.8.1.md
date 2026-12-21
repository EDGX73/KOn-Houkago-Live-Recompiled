## English

Controller button icons are fixed, every song tested so far keeps a steady
frame rate, and the launcher can unlock the whole game in your own save.

### Changes

- **Controller button icons (Windows and Android):** with a controller
  connected (Xbox-style A, B, X and Y on the AYN Thor), notes on tilted tracks
  no longer show a red edge, hold notes are fully recolored (the line too, not
  only the head), the letters are centered and the old symbols no longer peek
  out of the badges and "PUSH BUTTON" rings.
- **Unlock everything (Windows and Android):** a new action in the saves
  section of the launcher sets every unlock marker of your save to 100 %
  (songs, items, outfits, album and the rest). It changes your own save on your
  device and makes a backup first; your records, scores and settings stay as
  they are. Nothing is downloaded. The first times you start the game
  afterwards, it shows its usual one-time introductions to the newly unlocked
  modes.
- **Fudepen ~Ballpen~ ran slowly (Android):** the stage of this song stacks
  full-screen layers with a blend mode the Android renderer did not support,
  so the whole picture fell back to a much slower path. On the AYN Thor at
  120 FPS and 4× the song went from about 35 FPS to a steady 118 FPS (the
  screen's real maximum), with the graphics chip half as busy and cooler.
- **Faster drawing on Windows:** Windows now draws with the graphics chip's
  own rasterizer, the same one Android uses, instead of compute shaders. On a
  Radeon 780M at 4× and 120 FPS, songs that dropped to 95-106 FPS now hold
  120 FPS, and each frame takes about 2 ms to draw instead of 7-9 ms. If the
  graphics card cannot use it, the game goes back to the previous method on
  its own.
- **Tested songs:** Hello Little Girl, Fuwa Fuwa Time, Dear My Keys, Jajauma
  Way To Go, Fudepen, Let's Go, Curry Nochi Rice and Mezase Happy 100%!! hold
  118 FPS on the AYN Thor at 120 FPS and 4×.

### How to update

- **Windows:** use the launcher. After updating, the launcher opens again;
  click "Prepare and play" and it recompiles only what is needed.
- **Android:** install the APK over the previous version without uninstalling
  to keep your saves.

## Español

Los iconos de los botones del mando ya se ven bien, todas las canciones probadas
hasta ahora mantienen los FPS y el lanzador puede desbloquear todo el juego en
tu propia partida.

### Novedades

- **Iconos de los botones del mando (Windows y Android):** con un mando
  conectado (A, B, X e Y al estilo Xbox en la AYN Thor), las notas de las pistas
  inclinadas ya no muestran un borde rojo, las notas mantenidas cambian de color
  por completo (también la línea, no solo la cabeza), las letras salen centradas
  y los símbolos antiguos ya no asoman en los carteles ni en los aros de
  «PUSH BUTTON».
- **Desbloquear todo (Windows y Android):** nueva acción en la sección de
  partidas del lanzador que pone al 100 % todos los marcadores de desbloqueo de
  tu partida (canciones, objetos, trajes, álbum y demás). Cambia tu propia
  partida en tu dispositivo y antes hace una copia de seguridad; tus marcas,
  puntuaciones y ajustes no cambian. No se descarga nada. Las primeras veces que
  abras el juego después, mostrará sus presentaciones habituales de los modos
  recién desbloqueados.
- **Fudepen ~Ballpen~ iba lenta (Android):** el escenario de esta canción apila
  capas a pantalla completa con un modo de mezcla que el renderizador de Android
  no admitía, y toda la imagen pasaba a un camino mucho más lento. En la AYN
  Thor a 120 FPS y 4× la canción pasa de unos 35 FPS a 118 FPS estables (el
  máximo real de la pantalla), con la GPU a la mitad de carga y más fría.
- **Dibujo más rápido en Windows:** Windows dibuja ahora con el rasterizador
  propio de la tarjeta gráfica, el mismo que usa Android, en lugar de
  sombreadores de cómputo. En una Radeon 780M a 4× y 120 FPS, las canciones que
  bajaban a 95-106 FPS mantienen 120 FPS y cada fotograma tarda unos 2 ms en
  dibujarse en vez de 7-9 ms. Si la tarjeta no puede usarlo, el juego vuelve
  solo al método anterior.
- **Canciones probadas:** Hello Little Girl, Fuwa Fuwa Time, Dear My Keys,
  Jajauma Way To Go, Fudepen, Let's Go, Curry Nochi Rice y Mezase Happy 100%!!
  mantienen 118 FPS en la AYN Thor a 120 FPS y 4×.

### Cómo actualizar

- **Windows:** usa el lanzador. Tras actualizar se vuelve a abrir; pulsa
  «Preparar y jugar» y solo recompila lo necesario.
- **Android:** instala el APK encima de la versión anterior, sin desinstalar,
  para conservar tus partidas.
