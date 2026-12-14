# K-On! Houkago Live!! Recompiled 0.4.0

Beta para Windows y Android ARM64. Necesitas tu propia ISO de PSP de
ULJM05709. El juego y sus datos se preparan en tu dispositivo.

## Descargas

- En Windows, descomprime `K-On.Houkago.Live.Recompiled-v0.4.0-windows.zip`.
  El ZIP de actualización está reservado para el actualizador del programa.
- En Android, instala `KOn-Houkago-Live-Recompiled-0.4.0-android.apk`
  sobre la versión anterior para conservar los datos. Si aparece el aviso
  de módulo obsoleto, vuelve a preparar el juego.
- Puedes verificar las descargas con `SHA256SUMS.txt`.

## Windows

Abre el ejecutable y configura el juego antes de pulsar **Jugar**. El lanzador
permite elegir 30, 60, 120 o 165 FPS, resolución interna, modo de pantalla,
motor gráfico, GPU, idioma, controles y búfer de audio. Los idiomas disponibles
dependen de los discos y paquetes instalados. La fila «Video» se ha retirado
del menú del juego. F3 y F11 siguen disponibles durante la partida.

El lanzador permite añadir una ISO y muestra el progreso de preparación.
Al cerrar el juego vuelve a aparecer. Para arrancar directamente con los
ajustes guardados, usa `--quick-play`.

El búfer predeterminado es de unos 23 ms por bloque. El dispositivo mantiene
dos bloques en cola. Este valor no mide la latencia total de entrada y salida.
Si se producen cortes, prueba un bloque más largo. El mezclador solicita
prioridad multimedia en Windows y el renderizador puede dormir mientras
espera a la GPU.

## Android

En **Personalizar controles** hay dos pestañas. **Pantalla táctil** permite
probar la cruceta, los símbolos △ ○ × □ y los acordes antes de jugar. Ajusta el
tamaño de la cruceta y los cuatro botones, su posición vertical y la opacidad.
Pulsa **Guardar controles táctiles** para conservar el diseño. **Restablecer
diseño** recupera los valores iniciales en la vista previa.

**Mando físico** permite reasignar los ocho botones por separado. El juego
oculta los botones táctiles cuando detecta un mando.

La versión para ARM64 incorpora Vulkan, caché de compilación y presentación
asíncrona. Hay una opción de compatibilidad por CPU. Para probar 60 FPS,
selecciona el motor automático y empieza en 1×. Si el dispositivo mantiene el
ritmo durante una canción, prueba 2× (544p). La disponibilidad de las velocidades
superiores a 30 FPS depende también del módulo preparado en el dispositivo.

Se han ajustado la pausa y la reanudación del reloj y del audio al cambiar
de aplicación. El rendimiento sostenido, el sonido y el tacto requieren pruebas
en cada dispositivo. La selección de un objetivo de FPS no garantiza alcanzarlo.

## Rendimiento y límites conocidos

En un Galaxy S24 Ultra a 1× se completó *Watashi no Koi wa Hotchkiss* en
Normal con Yui y rango B. El contador interno registró 8.400 fotogramas
durante 140 segundos de partida y resultados. A 2× observamos bajadas en
la pantalla de resultados. Si la cruceta tapa parte del texto, reduce su
opacidad o ajusta la altura en **Personalizar controles**.

En Windows, con una Radeon 780M a 2×, una prueba con entradas grabadas
y sonido silenciado completó la misma canción con rango S. Estas mediciones
dependen del dispositivo y no evalúan la calidad del sonido de oído.
