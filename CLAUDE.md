# K-On! Houkago Live!! Recompiled — instrucciones para Claude Code

Port nativo para Windows de **K-On! Hōkago Live!!** (PSP, ULJM05709) por
recompilación estática: el ejecutable MIPS/Allegrex del juego se traduce a C++
con PSPRecomp, se compila con zig/clang y se enlaza con el runtime de este
repositorio, que implementa los servicios de la PSP (hilos, memoria, gráficos
GE con Vulkan, audio, E/S, red, mandos). No es un emulador.

Responde en **español**. *English summary: no game data or code may ever be
added here; work through pull requests; run `tools/audit_public.py` before
every commit; see docs/BACKLOG.md for tasks.*

## 1. Reglas que no se negocian

1. **Nada del juego.** No pidas, busques, descargues, generes ni subas ISO,
   archivos del disco (`std.cpk`, `snd.cpk`, `EBOOT.BIN`, `PARAM.SFO`), el
   ejecutable descifrado, el C++ generado a partir de él (`generated_unit_*`),
   binarios que lo contengan, partidas, capturas ni texturas extraídas. Aquí no
   hay datos del juego y no debe haberlos: el juego no se puede ejecutar en
   este entorno. El modelo es "trae tu ISO": cada jugador lo crea en su PC.
2. **Nada personal.** Antes del primer commit comprueba `git config user.email`:
   tiene que ser una dirección *noreply* (de GitHub o de Claude). No escribas
   nombres, correos ni rutas de perfiles (`C:\Users\<nombre>`).
3. **Auditoría antes de cada commit y de cada push:**
   ```bash
   python tools/audit_public.py --tree .
   python tools/audit_public.py --git-commits . origin/main..HEAD
   python -m unittest discover -s tools/tests -p "test_*.py"
   ```
   Si bloquea algo, quítalo; no lo esquives. `tools/audit_allowlist.json` y
   `.github/workflows/` solo se cambian con una justificación explícita en el
   pull request y aprobación del propietario.
4. **Solo pull requests.** Rama `claude/<id-del-backlog>-<tema>`. Nunca push a
   `main`, nunca `--force`, nunca tags ni releases, nunca `--no-verify`.
5. **No inventes resultados.** En cada PR separa: qué compila, qué pruebas
   pasaron aquí (sin datos del juego) y qué queda **pendiente de verificación
   local** (juego real, GPU, audio, FPS, mandos). No declares terminada una
   función que no se pudo ejecutar.
6. **`main` es una exportación** de un repositorio privado donde están los
   datos locales y las pruebas con el juego. No reescribas su historia. Los PR
   fusionados se importan allí (`tools/import_public.py`) y se verifican.

## 2. Qué se puede hacer aquí y qué no

Sí: código del runtime (`src/`), herramientas (`tools/`), documentación,
pruebas que no necesitan datos del juego, preparar el build multiplataforma
(Linux/Android) y revisar código. PSPRecomp se obtiene con
`python tools/psprecomp_patch.py fetch` (revisión fijada + nuestro parche).

No: ejecutar el juego, medir FPS o latencia, probar GPU/audio/mandos reales,
regenerar el código del juego. Eso lo hace la sesión local; márcalo como
pendiente en el PR.

Compilación: hoy el build es de Windows (zig 0.15.2 hacia
`x86_64-windows-gnu`, CMake 4 y Ninja; `docs/TOOLCHAIN.md`). Los objetivos de
compilación en Linux, CI y Android están en `docs/BACKLOG.md`. Para medir la
portabilidad sin datos del juego (zig 0.15.2 en el PATH):
`python tools/portability_probe.py --groups core runtime tests` (en el PC de
desarrollo, 20-10-2026: núcleo 8/8, runtime 7/9 y 41/43 pruebas para
`aarch64-linux`; no hagas que algo que compilaba deje de hacerlo).

## 3. Arquitectura

```
ISO del jugador ─► native_install (lector ISO/CPK propio) ─► std.cpk, snd.cpk, EBOOT.BIN
EBOOT.BIN ─► pspdecrypt ─► pkon.elf ─► psp_recomp (PSPRecomp + patches/psprecomp)
         ─► generated_unit_*.cpp ─► tools/apply_logic_rate_patch.py (FPS de PC)
         ─► zig c++ -O2 ─► enlace con kon_host + kon_native_vulkan + kon_native_media
```

| Ruta | Papel |
| --- | --- |
| `src/boot_probe.cpp` | Entrada y servicios de la PSP: hilos (planificador cooperativo propio), kernel, GE, display, audio, diagnósticos. |
| `src/native_renderer.hpp`, `src/native_vulkan_clear.cpp`, `src/shaders/native_raster.comp` | Renderer GE: referencia CPU y backend Vulkan compute (lotes, resolución N×). |
| `src/native_vulkan_present.cpp`, `src/native_display.hpp` | Presentación (swapchain) y ventana Win32. |
| `src/native_logic_rate.hpp`, `tools/apply_logic_rate_patch.py` | FPS de PC (30/60/120/165) sin acelerar la lógica. |
| `src/native_audio*.hpp`, `src/native_atrac.hpp`, `src/native_media.cpp` | Mezclador, salida y ATRAC3+ (FFmpeg). |
| `src/native_controls*`, `src/native_gamepad*.hpp`, `src/native_glyph*.hpp` | Teclado, mandos, reasignación, iconos de botón. |
| `src/native_adhoc.cpp`, `src/native_online.cpp` | Multijugador ad hoc y online con código de sala. |
| `src/launcher.cpp`, `src/native_install.hpp`, `src/native_build.hpp`, `src/native_update.hpp` | Lanzador: instala la ISO, compila el juego en el PC del jugador, se actualiza. |
| `src/platform/` | Capa de plataforma: Windows (mismas llamadas de siempre) y POSIX para Linux/Android; ver `docs/ANDROID.md` §2. Lo que dependa del sistema va aquí, no en los servicios. |
| `tools/` | Parsers propios (ISO, CPK, FMDX), auditoría, exportación, parches, pruebas. |

## 4. Documentos

- `docs/BACKLOG.md`: tareas con identificador, prioridad y quién puede hacerlas.
- `docs/ROADMAP.md`: estado comprobado y evidencias.
- `docs/PUBLICACION.md`: controles de publicación y sincronización.
- `docs/PROCEDENCIA.md`, `docs/TOOLCHAIN.md`: componentes y licencias.
- `docs/ANDROID.md`: diseño del port multiplataforma y Android.
- `docs/CONTROLES.md`, `docs/ASSET_FORMATS.md`, `docs/EXECUTABLE_FORMAT.md`.

Al terminar una tarea, actualiza su entrada en `docs/BACKLOG.md` en el mismo PR.
