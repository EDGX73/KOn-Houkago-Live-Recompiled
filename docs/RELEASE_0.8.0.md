## English

You can now change the settings without leaving the game, see on-screen
statistics, report bugs in a couple of taps and use the whole interface in
English or Spanish. The launcher tells you about new versions and what they add.

### Changes

- **Automatic video quality (Windows and Android):** a new installation starts
  at the screen's refresh rate and the highest internal resolution that stays
  smooth. The game watches how it runs, lowers the resolution or the frame rate
  if needed and remembers what worked. If you update, your current settings
  stay as they are and you can turn on **Automatic** in the launcher, in
  Settings or in the in-game menu. On Android, if the system limits the screen
  to 60 Hz, the app warns you: turn on Smooth Display in the system settings
  (on the AYN Thor it is called «Pantalla fluida», in Settings > Display).
- **Audio on Android consoles (fixed):** the sound had clicks and micro-cuts on
  Android consoles using the normal audio output (seen on the AYN Thor): the
  mixer took more sound at once than the game had ready. Phones with a fast
  audio output (seen on a Galaxy S24 Ultra with Android 17) crackled for another
  reason: the buffer the system handed out was too short. After a pause in the
  middle of a song, the music no longer starts late.
- **Real screen refresh rate (Android):** the game measures the real refresh
  rate of the screen (the AYN Thor advertises 120 Hz and refreshes at 118) and
  follows its pace without skipping frames.
- **Less heat (Android):** the game uses about half the processor time. On the
  AYN Thor at 120 FPS and 4×, with the fan in silent mode, the processor ran
  about 10 °C cooler during a whole song. The picture goes straight from the
  graphics chip to the screen.
- **In-game menu (Windows and Android):** change the frame rate and the
  internal resolution at any moment, choose the on-screen statistics, read the
  controls, report a bug or go back to the launcher. On Android it opens with
  the gear icon, which replaces the old «?». On Windows it opens with F1. On
  both, holding Start + Select for one second also opens it, and it can be
  used entirely with a controller. On Windows, the music stops as soon as the
  menu opens. The game is paused meanwhile and, during a song, there is a short
  countdown before going on. In local or online play the game is not paused, so
  the connection is not lost.
- **English and Spanish interface (Windows and Android):** the app asks for
  the language the first time and you can change it in Settings. It is
  independent of the language of the game disc.
- **New version notice (Windows and Android):** when the launcher opens and
  there is a new version, a screen shows what it brings, its size and a button
  to update. You can leave it for later, skip that version or turn the notice
  off.
- **What's new (Windows and Android):** after updating, a screen lists
  everything the installed version adds. The launcher also has a board with the
  changes of every published version.
- **Report a bug (Windows and Android):** from the launcher, also before
  playing, or from the in-game menu. It opens GitHub with the report already
  written: version, device, main settings and, if you want, the last failure.
  You see exactly what will be published and send it from your own account.
  Folders are removed and nothing is sent on its own. It can also save a log
  of the game in Downloads (Android 10 or later on phones) so you can read it
  and attach it to the report: what was loading, the performance, pauses,
  errors and how the game ended. It carries no folders, names or addresses.
- **Security and privacy (Windows and Android):** bug reports remove IP
  addresses, server names and network packets. Updates download only from
  GitHub over HTTPS and, on Windows, their SHA-256 is checked.
- **Unexpected closures (Windows and Android):** if the game closed because of
  a failure, the launcher offers to report it, once for each failure; on
  Android, it offers when you return to the launcher.
- **On-screen statistics (Windows and Android):** besides FPS: game speed,
  resolution, temperature, frame time, CPU, memory and battery. Each one is
  turned on and off separately. They need no special permission. Android shows
  the general temperature of the device and Windows the temperature of the
  graphics card, when the system provides it.
- **Black blocks at 1× (Android):** on some graphics chips (checked on an
  Adreno 740, Android 13), Vulkan at 1× left most of the picture black because
  the driver mishandled one step of the renderer. The picture is now complete.
- **Launcher on Android 14 and earlier:** the screen no longer loses its
  margins or draws the record oversized.
- **Going back to the launcher (Android):** if the game ends on its own, the app
  returns to the launcher, and Back opens the menu instead of closing the game.

### How to update

- **Windows:** use the launcher. After updating, the launcher opens again;
  click "Prepare and play" and it recompiles only what is needed.
- **Android:** install the APK over the previous version without uninstalling
  to keep your saves. Coming from 0.7.0 the game stays ready to play; if the app
  asks for it, press **Prepare game**.

## Español

Ahora puedes cambiar los ajustes sin salir de la partida, ver estadísticas en
pantalla, reportar fallos en un par de toques y usar toda la interfaz en español
o inglés. El lanzador avisa de las versiones nuevas y de lo que añaden.

### Novedades

- **Calidad automática de vídeo (Windows y Android):** una instalación nueva
  empieza a los hercios de la pantalla y con la mayor resolución interna que
  vaya fluida. El juego vigila cómo va, baja la resolución o los FPS si hace
  falta y recuerda lo que funcionó. Si actualizas, conservas tus ajustes y
  puedes activar **Automático** en el lanzador, en Ajustes o en el menú de la
  partida. En Android, si el sistema limita la pantalla a 60 Hz, la app lo
  avisa: activa la opción de pantalla fluida (Smooth Display) en los ajustes
  del sistema; en la AYN Thor se llama «Pantalla fluida» y está en Ajustes >
  Pantalla.
- **Audio en consolas Android (arreglado):** el sonido hacía chasquidos y
  microcortes en consolas Android con la salida de audio normal (visto en la
  AYN Thor): el mezclador consumía de golpe más sonido del que el juego tenía
  listo. En móviles con salida de audio rápida (visto en un Galaxy S24 Ultra con
  Android 17) petardeaba por otra causa: el búfer que daba el sistema era
  demasiado corto. Tras una pausa en plena canción, la música ya no empieza
  tarde.
- **Refresco real de la pantalla (Android):** el juego mide el refresco real de
  la pantalla (la AYN Thor anuncia 120 Hz y refresca a 118) y sigue su paso,
  sin saltarse fotogramas.
- **Menos calor (Android):** el juego usa cerca de la mitad de procesador. En la
  AYN Thor a 120 FPS y 4×, con el ventilador en silencio, el procesador estuvo
  unos 10 °C más frío durante una canción entera. La imagen va directamente del
  chip gráfico a la pantalla.
- **Menú durante la partida (Windows y Android):** cambia los FPS y la
  resolución interna en cualquier momento, elige las estadísticas en pantalla,
  consulta los controles, reporta un fallo o vuelve al lanzador. En Android se
  abre con el icono de engranaje, que sustituye al antiguo «?». En Windows se
  abre con F1. En ambos también se abre manteniendo Start + Select un segundo y
  se puede usar entero con el mando. En Windows, la música se detiene al
  instante al abrir el menú. El juego queda en pausa mientras tanto y, durante
  una canción, hay una cuenta atrás corta antes de seguir. En partidas locales
  o en línea no se pausa, para no perder la conexión.
- **Interfaz en español e inglés (Windows y Android):** la aplicación pregunta
  el idioma la primera vez y puedes cambiarlo en Ajustes. Es independiente del
  idioma del disco del juego.
- **Aviso de versión nueva (Windows y Android):** al abrir el lanzador, si hay
  una versión nueva, una pantalla enseña lo que trae, su tamaño y un botón para
  actualizar. Puedes dejarlo para más tarde, omitir esa versión o desactivar el
  aviso.
- **Novedades (Windows y Android):** tras actualizar, una pantalla enseña todo
  lo que añade la versión instalada. El lanzador tiene además un tablón con los
  cambios de todas las versiones publicadas.
- **Reportar un fallo (Windows y Android):** desde el lanzador, también antes de
  jugar, o desde el menú de la partida. Abre GitHub con el informe ya escrito:
  versión, dispositivo, ajustes principales y, si quieres, el último fallo. Ves
  exactamente lo que se va a publicar y lo envías tú desde tu cuenta. Se quitan
  las carpetas y nada se envía solo. También puede guardar en Descargas un
  registro de la partida (en móviles, desde Android 10) para que lo leas y lo
  adjuntes al informe: qué se estaba cargando, el rendimiento, las pausas, los
  errores y cómo acabó. No lleva carpetas, nombres ni direcciones.
- **Seguridad y privacidad (Windows y Android):** los informes de fallo quitan
  las direcciones IP, los servidores y los paquetes de red. Las actualizaciones
  solo se descargan de GitHub por HTTPS y en Windows se comprueba su SHA-256.
- **Cierres inesperados (Windows y Android):** si el juego se cerró por un
  fallo, el lanzador ofrece reportarlo, una sola vez por cada fallo; en Android
  lo ofrece al volver al lanzador.
- **Estadísticas en pantalla (Windows y Android):** además de los FPS:
  velocidad del juego, resolución, temperatura, tiempo por fotograma, CPU,
  memoria y batería. Cada una se activa por separado y no piden permisos
  especiales. Android muestra la temperatura general del dispositivo y Windows
  la de la tarjeta gráfica, cuando el sistema la ofrece.
- **Bloques negros a 1× (Android):** en algunos chips gráficos (comprobado en una
  Adreno 740 con Android 13), Vulkan a 1× dejaba casi toda la imagen en negro
  porque el controlador resolvía mal un paso del renderizador. Ahora la imagen
  sale completa.
- **Lanzador en Android 14 y anteriores:** la pantalla ya no pierde los márgenes
  ni dibuja el disco demasiado grande.
- **Volver al lanzador (Android):** si el juego termina solo, la aplicación
  vuelve al lanzador, y Atrás abre el menú en vez de cerrar la partida.

### Cómo actualizar

- **Windows:** usa el lanzador. Tras actualizar, el lanzador se abre de nuevo;
  pulsa «Preparar y jugar» y solo recompila lo necesario.
- **Android:** instala la APK sobre la versión anterior sin desinstalarla para
  conservar tus partidas. Desde la 0.7.0 el juego queda listo para jugar; si la
  aplicación lo pide, pulsa **Preparar juego**.
