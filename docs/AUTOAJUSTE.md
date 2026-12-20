# Configuración automática de vídeo (0.8.0)

Pedido (19 de diciembre de 2026): la primera vez que se abre la aplicación, cada
dispositivo debe quedar con su configuración óptima: los hercios de la pantalla
y la máxima calidad que aguante sin tirones. En la AYN Thor el objetivo es
120 FPS estables a 4×.

## Contrato de `config/settings.ini`

| Clave | Valor | Quién la escribe |
| --- | --- | --- |
| `video_auto` | `1` automático, `0` manual | Lanzador, menú de la partida y motor |
| `logic_fps`, `internal_scale` | Valores en uso. En automático los escribe el motor | Todos |
| `auto_fps`, `auto_scale`, `auto_hz` | Lo aprendido para esa frecuencia de pantalla. `0` o ausente: sin aprender | Motor. El lanzador, Ajustes y el menú ponen `auto_fps` y `auto_scale` a `0` para recalcular |
| `auto_tries` | Intentos fallidos del reintento de un valor rebajado (`0`–`2`). `0` si no hay reintento o se confirmó | Motor |
| `screen_hz`, `screen_height` | Hercios máximos a la resolución actual (entero redondeado) y lado corto de la pantalla en píxeles. Hasta Android 12, `screen_hz` es el límite de `peak_refresh_rate` si es más de 5 Hz inferior | `GameActivity` antes de arrancar (solo Android) |
| `panel_hz` | Refresco real del panel cuando en la última partida se quedó por debajo de `screen_hz`. `0` o ausente: sin dato | Motor lo escribe al limitarse el panel; `GameActivity` lo pone a `0` antes de arrancar. El lanzador y Ajustes lo leen para avisar |

- Si falta `video_auto`: es automático cuando faltan **las dos** claves
  `logic_fps` e `internal_scale` (instalación nueva). Si existe alguna, el
  jugador ya había elegido y se respeta: manual.
- Elegir a mano los FPS o la resolución, en el lanzador, en Ajustes o en el menú
  de la partida, escribe `video_auto=0`. Volver a «Automático» escribe
  `video_auto=1`, `auto_fps=0` y `auto_scale=0`.
- En automático se ignora `adaptive_scale`.
- El motor solo lo activa con ventana y rasterizador Vulkan; en Android necesita
  además el módulo con el parche de velocidad enlazado. Con el motor por CPU,
  «Automático» no está disponible. Las pruebas con FPS o resolución fijos no lo
  usan.

## Cómo decide el motor

1. **Punto de partida.** Toma los hercios de la pantalla (redondeados a entero
   y limitados a 30–240; 60 si no se pueden leer) y la menor escala de 1× a 4×
   cuya altura (272 líneas por paso) cubre al menos el 95 % del lado corto de la
   pantalla. Empieza en esa frecuencia y a esa escala. Si hay valores aprendidos
   para esa misma frecuencia de pantalla (`auto_fps`, `auto_scale`, `auto_hz`),
   los usa; lo aprendido para otra frecuencia se ignora.
2. **Ventanas de 1 s.** Cada fotograma terminado cuenta para la ventana. Al
   cerrar una ventana de 1 segundo calcula la tasa entregada frente al objetivo
   y el porcentaje de fotogramas tardíos (más de 1,15 veces el periodo
   objetivo). Una ventana es lenta si entrega menos del 97 % o si más del 6 %
   de sus fotogramas son tardíos. El motor actúa cuando al menos **6 de las
   últimas 10 ventanas** son lentas.
3. **Carga ignorada.** Los primeros 3 s tras arrancar o cambiar de ajuste no
   cuentan. Un hueco de más de 250 ms entre fotogramas (carga, pausa, cambio de
   ventana) reinicia la ventana y no se toma por lentitud. Mientras el menú de
   la partida está abierto tampoco se mide.
4. **Bajar la calidad.** Primero baja un paso la resolución manteniendo los
   FPS. Cuando el paso de resolución ya no ayuda (la tasa media sigue por
   debajo del 97 % y no sube al menos 0,03) y los FPS aún pueden bajar, prueba
   la **mitad de FPS** (redondeada hacia arriba, mínimo 30) volviendo a la
   resolución máxima. Si no corresponde bajar FPS, sigue bajando resolución
   mientras esté por encima de 1×. La mitad de FPS también se aplica cuando ya
   está a 1×, aunque vaya por debajo de la frecuencia de la pantalla, hasta
   30 FPS. El suelo es 30 FPS a 1×; ahí deja de cambiar.
5. **Aprendizaje y reintento.** Cada valor rebajado guarda `auto_fps`,
   `auto_scale`, `auto_hz` y `auto_tries`. El siguiente arranque, mientras
   `auto_tries` sea menor que 2, prueba el escalón inmediatamente superior al
   aprendido en lugar del aprendido. Cada fallo vuelve a bajar y suma uno a
   `auto_tries`; con 2 fallos ya arranca directamente en el valor aprendido.
   Si el reintento acumula 90 ventanas de 1 s en 3D que no sean lentas, se
   confirma ese valor superior, `auto_tries` vuelve a 0 y se guarda. Solo
   cuentan como 3D las ventanas con más de 500 dibujos proyectados en el último
   segundo; los menús y las escenas sin 3D no confirman un reintento.
6. **Panel limitado por el sistema (Android).** Hasta Android 12, la app lee
   `peak_refresh_rate` antes de arrancar: si el sistema limita la pantalla más
   de 5 Hz por debajo de sus hercios máximos, `screen_hz` toma ese límite.
   Desde Android 13 el motor mide el refresco real del panel; si se queda más
   de un 10 % por debajo del objetivo durante 3 s (por ejemplo, un límite del
   sistema a 60 Hz), pasa a esa frecuencia y a la resolución máxima durante esa
   sesión. Si el panel queda por debajo de `screen_hz`, escribe la frecuencia
   real en `panel_hz`; `GameActivity` lo pone a `0` antes de arrancar, así que
   solo queda el valor si en la partida el panel se quedó bajo. No escribe en
   `auto_fps`, `auto_scale` ni `auto_hz`: el siguiente arranque automático
   vuelve a leer la pantalla y puede volver a limitarse si el sistema sigue
   igual. El lanzador y Ajustes avisan del límite con `peak_refresh_rate` y
   `panel_hz` (el menor de los dos, si están más de 5 Hz por debajo de la
   pantalla).
7. **Menú de la partida.** El motor no lee la elección mientras el menú está
   abierto: la lee cuando cambia el contador `GameMenu.closed`, que sube cada
   vez que se cierra el menú, aunque no haya llegado a pasar un fotograma con
   el menú abierto. Si se cierra sin cambios no reinicia nada. Si el menú
   activa «Automático», escribe `auto_fps=0` y `auto_scale=0` y el motor
   reinicia desde la frecuencia y la escala de la pantalla. Si elige FPS o
   resolución a mano, escribe `video_auto=0` y el motor sale de automático para
   aplicar los valores manuales guardados.

La lógica pura está en `src/native_auto_video.hpp`, con pruebas en
`src/native_auto_video_test.cpp`. Las decisiones del lanzador están en
`src/launcher_video_auto.hpp` (pruebas en `src/native_launcher_test.cpp`) y las
de Android en `android/app/java/com/edgx73/konrecompiled/VideoAuto.java`
(pruebas en `android/tests/com/edgx73/konrecompiled/VideoAutoTest.java`).
