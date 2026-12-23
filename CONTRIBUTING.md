# Contributing / Cómo contribuir

## English

Thanks for your interest in **K-On! Houkago Live!! Recompiled**. All changes arrive through pull requests.

### Non-negotiable rules

1. **No game data or copyrighted files.** Never commit, attach or paste PSP ISOs/CSOs, disc files (`std.cpk`, `snd.cpk`, `EBOOT.BIN`, `PARAM.SFO`, etc.), decrypted executables (`pkon.elf`), generated game C++ (`generated_unit_*`), compiled binaries containing game code, saves, or textures/audio extracted from the disc. This project uses a "bring your own ISO" model.
2. **No secrets or local paths.** Do not include tokens, private keys, or local Windows profile paths (`C:\Users\<name>`).
3. **Do not bypass publication controls.** Do not weaken `tools/audit_public.py`, `tools/audit_allowlist.json` or `.github/workflows/` without an explicit explanation in the pull request.

### Before opening a pull request

Run the publication audit and the tool tests that require no game data:

```bash
python tools/audit_public.py --tree .
python -m unittest discover -s tools/tests -p "test_*.py"
```

Keep pull requests focused on a real bug fix, feature, or documentation update:
- Preserve existing module/CLI interfaces and documented formats ([docs/ASSET_FORMATS.md](docs/ASSET_FORMATS.md)) unless a change is intentional and documented.
- State clearly what you tested and what still needs local testing with the original PSP disc (ULJM05709), GPU, audio, or Android device.
- To build from source, fetch the pinned PSPRecomp base and apply the port patch with `python tools/psprecomp_patch.py fetch` (see [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) and [docs/PROCEDENCIA.md](docs/PROCEDENCIA.md)).

### Useful docs

- [docs/BACKLOG.md](docs/BACKLOG.md) — open tasks
- [docs/ROADMAP.md](docs/ROADMAP.md) — verified milestones and pending work
- [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) — build requirements
- [docs/PUBLICACION.md](docs/PUBLICACION.md) — publication and sync workflow

---

## Español

Gracias por tu interés en **K-On! Houkago Live!! Recompiled**. Todos los cambios llegan mediante pull request.

### Reglas que no se negocian

1. **Nada del juego.** No subas ni adjuntes imágenes ISO/CSO de PSP, archivos del disco (`std.cpk`, `snd.cpk`, `EBOOT.BIN`, `PARAM.SFO`, etc.), el ejecutable descifrado (`pkon.elf`), el C++ generado del juego (`generated_unit_*`), binarios que lo incluyan, partidas ni texturas o audio extraídos del disco. El proyecto sigue el modelo «trae tu propia ISO».
2. **Sin secretos ni rutas personales.** No incluyas tokens, claves privadas ni rutas de perfiles locales (`C:\Users\<usuario>`).
3. **No rebajes los controles de publicación.** No cambies `tools/audit_public.py`, `tools/audit_allowlist.json` ni `.github/workflows/` sin justificarlo de forma explícita en el pull request.

### Antes de abrir un pull request

Ejecuta la auditoría de publicación y las pruebas que no necesitan datos del juego:

```bash
python tools/audit_public.py --tree .
python -m unittest discover -s tools/tests -p "test_*.py"
```

Procura que cada pull request tenga un objetivo concreto (corregir un fallo, añadir una mejora o actualizar documentación):
- Conserva las interfaces existentes de los scripts y lo documentado en [docs/ASSET_FORMATS.md](docs/ASSET_FORMATS.md) salvo que el cambio sea intencionado y se documente.
- Indica claramente qué has probado y qué queda pendiente de comprobación local con el disco original de PSP (ULJM05709), la GPU, el audio o un dispositivo Android.
- Para compilar desde el código fuente, descarga PSPRecomp en la revisión fijada y aplica el parche con `python tools/psprecomp_patch.py fetch` (ver [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) y [docs/PROCEDENCIA.md](docs/PROCEDENCIA.md)).

### Documentación útil

- [docs/BACKLOG.md](docs/BACKLOG.md) — tareas abiertas
- [docs/ROADMAP.md](docs/ROADMAP.md) — estado comprobado y trabajo pendiente
- [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md) — requisitos de compilación
- [docs/PUBLICACION.md](docs/PUBLICACION.md) — auditoría y sincronización pública
