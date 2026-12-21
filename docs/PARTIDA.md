# Partidas (`SYSTEM.DAT.konpc`) y desbloqueo al 100 %

Este documento describe el formato de la partida del sistema de *K-On! Hōkago
Live!!* (`ULJM05709`) dentro del contenedor `KONPCSV1` del port y la herramienta
[`tools/unlock_save.py`](../tools/unlock_save.py), que pone todos los marcadores
que cuenta la pantalla **«load your progress»** para mostrar `100 %`.

## Uso

```powershell
# Consultar el estado sin escribir
python -B tools/unlock_save.py --info ruta\SYSTEM.DAT.konpc

# Crear una copia desbloqueada (no modifica el original)
python -B tools/unlock_save.py ruta\entrada.konpc ruta\salida.konpc

# Modificar una copia concreta (solo la ranura 1)
python -B tools/unlock_save.py --slot 1 ruta\entrada.konpc ruta\salida.konpc
```

- Solo se aceptan contenedores `KONPCSV1` válidos (versión 1, tamaño y CRC32
  correctos), con identidad `ULJM05709` / `SYSTEM00` / `SYSTEM.DAT`, sección 0
  de 29 992 bytes y cabecera de sección conocida. Cualquier otra cosa se rechaza
  sin escribir.
- La herramienta es idempotente: ejecutarla otra vez sobre la salida no cambia
  ningún byte.
- Solo modifica palabras de bits de marcadores de las ranuras **usadas** y
  seleccionadas. No toca marcas, puntuaciones, fechas, ajustes, metadatos, clave,
  otras secciones ni las ranuras vacías.
- Sin `--force`, no sobrescribe un archivo de salida distinto ya existente. Si la
  entrada y la salida son el mismo archivo, escribe de forma atómica.
- Las ranuras vacías (bit 2 de `flags` a 0) se conservan tal cual; si no hay
  ninguna ranura usada se rechaza la operación.

## Formato del contenedor

- Cabecera de 20 bytes: `KONPCSV1`, versión `u32` = 1, tamaño del cuerpo `u32`
  y CRC32 del cuerpo `u32` (el mismo CRC32 little-endian de `native_save_container.hpp`).
- Cuerpo: nombres `game` (13), `slot` (20) y `file` (13); cinco tamaños `u32`;
  1284 bytes de metadatos; 16 bytes de clave; `secure_version` `u32`; y las cinco
  secciones.
- La sección 0 mide exactamente 29 992 bytes: cabecera de 16 bytes
  (`4e4f4b50 00000a00` + 8 ceros) seguida de tres bloques de 9 992 bytes.
- Cada bloque empieza con `flags` (`u32` little-endian). Los únicos bits
  conocidos son los cuatro bajos: bits 0–1 = índice de ranura (0, 1, 2), bit 2 =
  ranura usada, bit 3 = siempre 1 (`0x0c`, `0x0d`, `0x0e` para ranuras usadas;
  `0x08`, `0x09`, `0x0a` para vacías). Cualquier bit alto o identificador
  incoherente se rechaza.
- No se encontró ninguna suma de comprobación interna adicional en la sección 0:
  el CRC32 del contenedor es el que se recalcula al escribir.

## Qué cuenta para el 100 %

La pantalla «load your progress» se rellena desde `0x08882308` y el porcentaje
lo devuelve `0x088E3D14`. Esa función suma cinco contadores:

| Grupo | Función | Marcadores | Origen |
| --- | --- | ---: | --- |
| 1 | `0x088D1848` | 382 | 382 comprobaciones de la tabla `0x08AA09BC` mediante `0x089D4ADC` |
| 2 | `0x088D1C24` | 50 | bitset en `B + 232`, IDs de la tabla `0x08AA2070` |
| 3 | `0x088D216C` | 95 | bitset en `B + 132`, IDs de la tabla `0x08AA38CC` |
| 4 | `0x088D26B4` | 36 | 19 bits en `B + 24` y 17 bits en `B + 32`, tabla `0x08AA4444` |
| 5 | `0x088D2D48` | 361 | 361 bits consecutivos en `B + 36` (6 grupos, IDs 0–360) |
| **Total** |  | **924** |  |

`B` es el inicio de la tabla de banderas de desbloqueo dentro de la ranura:
offset de bloque **2108** (`pimpl + 3156` de `clBackupIO`). El otro bloque de
datos de la ranura, en offset 4 y 2080 bytes, contiene las marcas/puntuaciones
de 20 canciones y no se modifica.

La fórmula exacta que aplica el juego es:

```text
p = float32 little-endian en offset 9984 de la ranura (0x2700)
porcentaje = truncar( clamp( 100 * (U - 924*p/100) / max(924*(1 - p/100), 1.0), 0, 100 ) )
```

donde `U` es el número de marcadores activos de los 924. En una partida recién
creada el valor guardado es `17 / 924 * 100 = 1.8398268 %` (17 marcadores), de
modo que la pantalla muestra `0 %`; por eso `100 %` exige exactamente los 924
marcadores activos. La herramienta no cambia `p`; activa los 924 bits y la
fórmula da `100 %`.

Los 924 marcadores son 42 palabras `u32` (sus máscaras exactas están en
`MARKER_MASKS` de `tools/unlock_save.py`). Están repartidos en:

| Offset relativo a `B` | Máscara (hex) | Bits | Grupo |
| ---: | ---: | ---: | --- |
| 0, 4, 8 | `FFFFFFFF`, `FFFFFFFF`, `000000FF` | 72 | 1 (tipo 2) |
| 12, 16 | `0007FFFF` ×2 | 38 | 1 (tipo 1: 19 canciones × 2 niveles) |
| 24, 32 | `0007FFFF`, `0002FFFF` | 36 | 4 |
| 36–76, 80 | `FFFFFFFF` ×11, `000001FF` | 361 | 5 |
| 132–144 | `F9FFE7FF`, `FF9FFE7F`, `E00003E7`, `0FFFFFFF` | 95 | 3 |
| 148–164 | `003FFFFF`, `001FFFFF` ×4 | 106 | 1 (tipo 5) |
| 168–184 | `0000000F` ×5 | 20 | 1 (tipo 6) |
| 188, 192 | `C7FFFFFF`, `00100FF1` | 39 | 1 (tipo 7) |
| 196 | `000001F8` | 6 | 1 (tipo 0) |
| 200–212 | `FFFFFFFF` ×3, `0000001F` | 101 | 1 (tipo 4) |
| 232, 236 | `FFFFFFFF`, `0003FFFF` | 50 | 2 |

La suma de bits es 924 y todos son distintos. El resto de palabras de `B`
(bits de «nuevo», pistas, huecos, contadores auxiliares) no se toca.

## Verificación real

- Prueba con el ejecutable existente `build/native_full/kon_boot_probe.exe`
  (SHA-256 `b7b11944b5675389694ea02d7dc9372a588fba79d0de0db5b26cd985d799e7bf`),
  semilla privada `work/prof_081/seed_100/ms0`, ventana silenciada y capturas
  periódicas con `tools/run_native_amd_probe.py`.
- La partida base es la semilla fija `work/test_seed_hotchkiss_20261005/ms0`
  (SHA-256 `6b8ceccd250ffb2216edd783d619e705bfcc467548ed3dce063e0af19179af62`),
  idéntica a `work/install_save`; no se usan datos del jugador.
- Secuencia de entrada sintética `work/prof_081/save/replay_open_load.txt`:
  cierra el aviso inicial, pulsa START en el título y abre la pantalla de carga.
  En la captura de `work/prof_081/save/load_progress_100.png` (fotograma de
  `save100`, ~44 s) se lee `%completed 100 %` para `DATA1`, con `NO DATA` en las
  ranuras 2 y 3.
- También se comprobó la carga real de `DATA1` hasta la pantalla «Finished
  loading» y la entrada en la escena del club (`replay_load_menu.txt`,
  `replay_after_load.txt`), sin errores de carga de la partida.
- Los datos masivos de contenido (todas las canciones, trajes, objetos, etc.)
  no se han inventariado en esta nota; la pantalla de progreso y la carga de la
  partida son la evidencia registrada aquí.

## Pruebas automáticas

```powershell
& $env:KON_PYTHON -B -m unittest tools.tests.test_unlock_save -v
```

Cubren: ida y vuelta del contenedor y CRC, 924 marcadores y `100 %`, bytes no
modificados fuera de las palabras de marcadores, ranuras vacías intactas,
idempotencia, selección de ranura, CLI, y rechazo de contenedores corruptos,
cabeceras desconocidas, banderas inválidas y partidas sin ranuras usadas.
