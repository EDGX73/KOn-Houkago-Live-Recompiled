# K-On! Houkago Live!! Recompiled 0.6.1

## English

This update focuses on stability, memory use and timing. On Windows and Android
it removes a duplicate Vulkan presentation reservation, bounds the memory kept
by queued draws and texture upscale jobs, and fixes the 30 FPS clock on late
frames. On Android it also cuts the 1× presentation copy, fixes physical
controller input and the HD texture pack import, and adds cleanup for
interrupted installs. Keep your disc images and game files private. The
Humming Bird issue on the Galaxy S24 Ultra remains open; see below.

## Novedades

- **Memoria y presentación Vulkan:** se elimina la reserva duplicada de las
  imágenes de presentación y el límite de búferes de almacenamiento baja de 4
  a 3 (328 → 294 MiB en la Radeon 780M, con 226 MiB de memoria de dispositivo
  para imágenes). Al ampliar o redimensionar la ventana se usa una imagen libre
  y nunca se sobrescribe una que se esté leyendo; si se agotan, se conservan
  intactas las que siguen en uso.
- **Cola de dibujos acotada:** el almacenamiento de los dibujos pendientes se
  reutiliza por clases de tamaño (2 MiB × 8 = 16 MiB como máximo del pool) en
  vez de conservar el modelo más grande procesado en cada posición. La prueba
  de 4.096 dibujos y 562.508 triángulos pasa de 453.017.600 a 3.619.000 bytes
  retenidos; en el Galaxy S24 Ultra la cola queda acotada a unos 30 MiB durante
  la canción.
- **Texturas:** la caché de reescalado ordena las imágenes por la petición del
  dibujo y no por el orden en que terminan los hilos; los trabajos cancelados
  pueden volver a pedirse. Al recargar solo una parte de la paleta de un
  paquete HD ya no se conserva la sustitución anterior de otra imagen.
- **Renderizado:** corregida la espera entre lotes Vulkan en vuelo cuando el
  color y la profundidad comparten búfer, y filtrados los quads de juicio
  obsoletos que hacían parpadear la hoja de aciertos un fotograma.
- **Velocidad y FPS:** el modo de 30 FPS tiene en cuenta el tiempo real
  transcurrido (también en fotogramas tardíos, hasta 250 ms por actualización)
  y al cambiar de FPS en vivo se realinea el reloj sin saltos. La resolución
  adaptable ignora ventanas de otro objetivo de FPS, no recupera escala a mitad
  de canción y aplica un retroceso progresivo tras un fallo.
- **Android:** la presentación 1× evita una copia intermedia y convierte el
  color en un cuarto de los píxeles. El mando físico admite rangos de uso y
  ejes con signo, conserva las pulsaciones pendientes y vuelve a los símbolos
  táctiles al desconectarse; se filtran reportes repetidos y las pulsaciones
  cortas se liberan en cuanto alguna muestra leída las contiene. La importación
  de paquetes HD y las instalaciones interrumpidas limpian restos antiguos y
  recuperan transacciones vacías.
- **Windows y entrada:** los ejes HID con signo usan su rango físico cuando
  existe, el búfer `RAWINPUT` se alinea y valida antes de leerlo, y los glifos
  correctos vuelven tras desconectar un mando. El instalador de actualizaciones
  evita instancias simultáneas, mantiene la barra indeterminada si no hay
  tamaño total y explica los errores de reversión; el reloj de `waveOut` no
  retrocede por el jitter del controlador.

## Cómo actualizar

- **Windows:** el lanzador ofrece la actualización desde GitHub y conserva tus
  partidas y ajustes. Si descargas el paquete, descomprímelo sobre la carpeta
  existente o usa el ZIP de actualización si ya tenías la 0.6.0.
- **Android:** instala la APK nueva encima de la anterior sin desinstalar para
  conservar los datos. Si el lanzador indica que el módulo está obsoleto,
  vuelve a preparar el juego.

## Incidencias conocidas

En un Galaxy S24 Ultra se han visto personajes superpuestos, cámara y
animaciones congeladas y una pantalla negra temporal en varios momentos de
**Humming Bird**. En la pasada de la 0.6.1 con una canción completa no apareció
la pantalla negra durante la canción, pero la incidencia **sigue abierta**
hasta comprobarla tras varias canciones seguidas. Si te ocurre, anota el
escenario, la dificultad, los FPS, la resolución, el minuto aproximado y las
canciones jugadas antes.
