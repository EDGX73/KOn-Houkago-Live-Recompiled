# K-On! Houkago Live!! Recompiled 0.6.0

## English translation

Start with a clean Japanese PSP disc image (ULJM05709). Apply the PSP
translation using its installer or xdelta instructions, then select the
resulting ISO in the launcher. Version 0.6.0 also checks EBOOT.OLD for
the original executable and accepts standard CSO v1 images. The English
PSP image tested locally works. Other patch builds may differ. If yours
fails, report the patch version, platform and exact error in
[issue #1](https://github.com/EDGX73/KOn-Houkago-Live-Recompiled/issues/1).
Please keep disc images and game files private.

## Elegir el disco

En Windows y Android hace falta una imagen de **K-On! Hōkago Live!! de PSP
(ULJM05709)**. Puedes elegir una ISO japonesa o una imagen de PSP con la
traducción inglesa ya aplicada. Se admiten ISO y CSO estándar (CISO v1).
Conserva una copia limpia antes de aplicar cualquier parche.

- **Archivo comprimido**. Extrae el ZIP, RAR o 7z y selecciona la ISO o CSO.
  Para ZSO u otras variantes de CSO, vuelve a generar una ISO sin comprimir.
- **Parche o instalador**. Aplica la traducción a tu copia japonesa de PSP y
  elige el disco resultante. No selecciones el archivo xdelta ni el instalador.
- **Disco de PS3**. Las ediciones HD BLJM60472 y NPJB40002 no son compatibles
  como disco base. Renombrar un PKG, un PBP o una imagen de PS3 no los convierte.
- **Ejecutable o datos inesperados**. Prueba primero tu disco japonés limpio.
  Si funciona, aplica otra vez el parche de PSP sobre una copia. El programa
  comprueba el identificador, el banco de sonido, los archivos de datos y el
  ejecutable original. Puede reconocerlo como EBOOT.OLD en ciertas imágenes
  reparcheadas. No todas las variantes de terceros están comprobadas.

Si necesitas ayuda, indica el sistema, la versión, el tipo de archivo y el
mensaje exacto. No compartas la imagen, archivos del juego ni módulos generados.

## Texturas opcionales

El juego funciona sin paquetes. El cargador reconoce un subconjunto del
[formato de reemplazo de texturas](https://www.ppsspp.org/docs/reference/texture-replacement/).
Requiere `textures.ini` con `hash = xxh64` e `ignoreAddress = true` en
`[options]` y archivos `textures/00000000<16 dígitos hexadecimales>.png`.
Usa solo paquetes de confianza. No se incluyen texturas.

- En Windows coloca el INI en `mods/hd/textures.ini` y los PNG en
  `mods/hd/textures/`. Reinicia el juego. Renombra la carpeta a `-hd`
  para desactivar el paquete.
- En Android abre **Archivos del juego → Importar texturas HD (ZIP)**.
  El ZIP debe contener únicamente el INI y la carpeta de imágenes.
  Si tienes un 7z, extrae el contenido y crea el ZIP con esos elementos.
  Puedes desactivar el paquete desde la misma sección.

Las coincidencias dependen del contenido de cada textura, su paleta y sus
dimensiones. Un paquete inglés puede mejorar elementos compartidos con la
edición japonesa. Las imágenes sin coincidencia conservan el aspecto original.
No hay conversión automática de textos ni compatibilidad universal con
paquetes, alias o formatos de otros juegos.

## Rendimiento

- Se ha corregido el intercambio de texturas al cambiar de canción y al
  mostrar los aciertos. En Android, si el lanzador indica que el módulo
  está obsoleto, vuelve a preparar el juego sin desinstalar la aplicación.
  Si importaste un `game.kon` antiguo, vuelve a generarlo con la versión
  actual o prepara el juego en el teléfono. Los módulos importados sin
  metadatos no muestran el aviso de actualización.

- El reloj del juego compensa retrasos de fotogramas en Windows y Android.
  El límite por actualización es de 250 ms para evitar saltos tras una pausa.
- En Android, **Ajustes → Resolución adaptable** permite bajar la escala
  interna cuando los FPS caen de forma sostenida. Para evitar tirones,
  espera a salir de las escenas 3D exigentes antes de volver a subirla.
  La escala elegida se conserva como máximo. Empieza con Vulkan, 2× y 60 FPS.
- El motor de audio de Android intenta recuperar la salida si el dispositivo
  de sonido se desconecta. La recuperación depende del dispositivo.
- Vulkan reserva hasta 128 MiB menos en Android para reducir la presión
  de memoria durante las canciones. Pueden seguir produciéndose tirones.

## Incidencias conocidas

En un Galaxy S24 Ultra se han visto personajes superpuestos, cámara y
animaciones congeladas y una pantalla negra temporal en varios momentos
de **Humming Bird**. El fallo sigue abierto aunque no se ha repetido en
las últimas partidas. Si te ocurre, anota el escenario, la dificultad,
los FPS, la resolución, el minuto aproximado y si la música y las notas
siguen avanzando. Indica también qué canciones jugaste antes.
