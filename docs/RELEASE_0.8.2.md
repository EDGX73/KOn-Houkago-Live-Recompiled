## English

This update reduces graphics work during songs and fixes the clock mode and
a controller prompt in *Let's Go*.

### Changes

- **Windows and Android.** On compatible Vulkan devices the game can display
  the high-resolution frame directly. The renderer combines the initial clear
  with the scene and skips unnecessary copies of color and depth data.
- **Android ARM64.** The renderer reuses triangle buffers and skips duplicate
  checks for geometry already validated during preparation.
- **Clock mode.** The game can now enter Yui's clock and display local time.
  The recompiler also recovers six functions it previously missed.
- **Controller icons.** The “PUSH BUTTON” prompt in *Let's Go* now uses the
  selected controller icon.

### Performance and testing

In *Fuwa Fuwa Time* on the AYN Thor at fixed 4× with 120 FPS selected,
the last geometry optimization reduced CPU cycles by **11.48%** on the
render thread and **1.50%** across the game. We profiled the same 30 seconds
on two development builds of 0.8.2. Each bar pair uses its own baseline.
G means one billion cycles. The savings overlap and cannot be added.

![CPU cycles fell by 45.61% in vertex processing, 11.48% on the render thread and 1.50% across the game](https://raw.githubusercontent.com/EDGX73/KOn-Houkago-Live-Recompiled/v0.8.2/docs/performance-0.8.2-cpu.svg)

All **19 songs** reached the results screen at fixed 4× on each platform
during development. The bars show average FPS against the selected rate.
We used silent fan mode on the Thor and let it cool between songs. On
Windows, 38 of 46 runs met the test criteria, one per song and GPU.

![Average FPS at 4× across 19 songs. AYN Thor 118.17 of 120, Radeon 780M and RTX 5050 Laptop both rounded to 165 of 165](https://raw.githubusercontent.com/EDGX73/KOn-Houkago-Live-Recompiled/v0.8.2/docs/performance-0.8.2-fps.svg)

### How to update

- **Windows.** After the launcher restarts, select “Prepare and play”.
- **Android.** Install the APK over the previous version to keep your saves.

## Español

Esta actualización reduce el trabajo gráfico durante las canciones y corrige
el modo Reloj y un aviso del mando en *Let's Go*.

### Novedades

- **Windows y Android.** En dispositivos Vulkan compatibles, el juego puede
  mostrar directamente el fotograma de alta resolución. El motor combina
  el borrado inicial con el dibujo de la escena y evita copias innecesarias
  de los datos de color y profundidad.
- **Android ARM64.** El motor reutiliza los búferes de triángulos y evita
  repetir comprobaciones de geometría ya validadas durante la preparación.
- **Modo Reloj.** Ya se puede abrir el reloj de Yui y ver la hora local.
  El recompilador también recupera seis funciones que antes omitía.
- **Iconos del mando.** El aviso «PUSH BUTTON» de *Let's Go* ya muestra
  el icono del mando seleccionado.

### Rendimiento y pruebas

En *Fuwa Fuwa Time* a 4× y 120 FPS seleccionados en la AYN Thor, la última
optimización de geometría redujo un **11,48 %** los ciclos de CPU del hilo
de renderizado y un **1,50 %** los del juego completo. Comparamos el mismo
tramo de 30 segundos en dos compilaciones de desarrollo de la 0.8.2.
Cada par de barras usa su propia referencia. G significa mil millones de
ciclos. Los ahorros se solapan y no se suman.

![Reducción de ciclos de CPU del 45,61 % en el procesamiento de vértices, del 11,48 % en el hilo de renderizado y del 1,50 % en el juego](https://raw.githubusercontent.com/EDGX73/KOn-Houkago-Live-Recompiled/v0.8.2/docs/performance-0.8.2-cpu.svg)

Las **19 canciones** llegaron a Resultados a resolución fija de 4× en los
tres dispositivos gráficos durante el desarrollo. Las barras muestran los
FPS medios frente a los seleccionados. En la Thor usamos el ventilador en
modo silencioso y dejamos enfriar la consola entre canciones. En Windows
obtuvimos 38 pasadas válidas en 46 intentos, una por canción y gráfica.

![FPS medios a 4× en 19 canciones. AYN Thor 118,17 de 120, Radeon 780M y RTX 5050 Laptop 165 de 165 redondeados](https://raw.githubusercontent.com/EDGX73/KOn-Houkago-Live-Recompiled/v0.8.2/docs/performance-0.8.2-fps.svg)

### Cómo actualizar

- **Windows.** Cuando se reinicie el lanzador, pulsa «Preparar y jugar».
- **Android.** Instala el APK sobre la versión anterior para conservar tus partidas.
