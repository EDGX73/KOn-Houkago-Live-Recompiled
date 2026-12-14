# K-On! Houkago Live!! Recompiled 0.5.0

Beta para Windows y Android ARM64. Necesitas tu propia ISO de PSP de
ULJM05709. El juego y sus datos se preparan en tu dispositivo.

## Descargas

- En Windows, descomprime `K-On.Houkago.Live.Recompiled-v0.5.0-windows.zip`.
  El ZIP de actualización está reservado para el actualizador del programa.
- En Android, instala `KOn-Houkago-Live-Recompiled-0.5.0-android.apk`
  sobre la versión anterior para conservar los datos. Si aparece el aviso
  de módulo obsoleto, vuelve a preparar el juego.
- Puedes verificar las descargas con `SHA256SUMS.txt`.

## Gráficos y calidad de imagen (Windows y Android)

- **Antialiasing de bordes en presentación (`present_edges.glsl`):** suaviza
  los dientes de sierra en diagonales de personajes 3D, escenarios y carteles
  sin emborronar trazos rectos ni rellenos planos, y sin alterar el
  framebuffer original de PSP.
- **Textos, menús y sprites proyectados a resolución completa:** a 2×, 3× y
  4×, todas las texturas proyectadas y los carteles de resultados (`RANK`,
  `Perfect`, puntuaciones, etiquetas) interpolan UV por cada muestra de salida
  en lugar de compartir una muestra entre bloques de píxeles.
- **Corrección del efecto «plastilina» en arte 2D:** el escalado de texturas
  combina la estimación de bordes con la reconstrucción cúbica interior y una
  curva de contraste suave en tinta y máscaras, conservando el trazo anime
  natural en la pantalla de título e ilustraciones 2D.
- **Respaldo 1× / CPU suavizado:** la ampliación 2× de salida reconstruye
  únicamente las esquinas diagonales sin tocar píxeles finos de texto.
- **Rendimiento Vulkan 3×/4×:** early-Z antes del muestreo de texturas en el
  rasterizador por bloques (`shadeBatchBlocksFast`), evitando lecturas de
  textura en geometría 3D ocluida, y asignación de caché de texturas mejorada
  para no bloquear texturas posteriores cuando hay lotes en vuelo.

## Contador de FPS personalizable (Windows y Android)

- Por defecto aparece ahora **pequeño, limpio y sin caja negra** (texto blanco
  con contorno/sombra sutil).
- Se puede personalizar desde el **lanzador previo de Windows** y desde
  **Ajustes en Android** (`config/settings.ini`):
  - **Posición:** superior izquierda, superior derecha, inferior izquierda o
    inferior derecha (evitando automáticamente el botón `?`, los controles
    táctiles en móvil y el recorte de 4 filas en monitores 1080p a 1088p).
  - **Tamaño:** `Pequeño`, `Mediano` o `Grande`.
  - **Fondo:** `Sin fondo` o cápsula `Translúcido`.
- En Windows se cachea la fuente GDI (sin crear/destruir una fuente cada
  fotograma) y se guardan copias limpias independientes para FPS y ayuda `F1`.

## Interfaz mejorada en Android

- Lanzador principal, **Ajustes** y **Controles** rediseñados con tarjetas
  claras, botones grandes de alta legibilidad, cabecera con vinilo vectorial y
  distribución adaptativa en dos columnas en horizontal (además de
  compatibilidad con fuentes grandes de accesibilidad).
- Márgenes `WindowInsets` en los cuatro bordes (recorte de cámara y barra de
  gestos en horizontal), desplazamiento sin cortes bajo las barras del sistema
  y conservación de cambios al girar la pantalla en Ajustes y Controles.
- Correcciones de ciclo de vida nativo en Android: liberación de `GlobalRef`
  de `GameActivity` al cerrar, eliminación de reinicio innecesario de geometría
  480×272 en `surfaceChanged` y reinicio limpio del lector de FPS entre partidas.

## Estabilidad en Windows

- Eliminado el parpadeo negro al cambiar el tamaño de ventana o alternar
  pantalla completa (`F11`) durante la recreación del swapchain Vulkan.
- Minimizar la ventana omite el trabajo de composición/dibujo GDI y restaura
  limpiamente al volver.
- Si el adaptador GPU guardado en `config/settings.ini` ya no está presente,
  el juego vuelve automáticamente a selección Vulkan automática antes de usar
  el respaldo por CPU.
- Corregida una fuga de manejador `HDROP` al arrastrar archivos mientras el
  lanzador está ocupado.

## Rendimiento comprobado

- **Windows (NVIDIA RTX 5050 Laptop, 4× 1088p, 165 FPS):** canción completa
  (*Watashi no Koi wa Hotchkiss*, Normal, Yui, silenciada con entradas
  grabadas) a **164,1 FPS de media**, **RANK S / PERFECT CLEARED**.
- **Windows (AMD Radeon 780M, 2× 544p, 60 FPS):** misma canción completa a
  **60,00 FPS**, **RANK S / PERFECT CLEARED**, **0 cortes de audio** en 230 s.
- **Android (Galaxy S24 Ultra, 2× 544p, 60 FPS, Vulkan residente):** sala 3D
  a **60,0 FPS**, pausa/reanudación desde Inicio y segundo arranque limpio
  verificados; diagnóstico `KonProbe` PASS. A 4× (1088p) el móvil aún puede
  bajar de 60 FPS, por lo que se recomienda **2×** (o **1×** si notas tirones).
