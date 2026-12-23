# K-On! Houkago Live!! Recompiled — Public Agent Guide

Read [CONTRIBUTING.md](CONTRIBUTING.md) before making changes.

## Hard rules

1. **No game data or generated game code.** Never add, request, or embed PSP ISOs/CSOs, disc files (`std.cpk`, `snd.cpk`, `EBOOT.BIN`, `PARAM.SFO`), `pkon.elf`, recompiled game units (`generated_unit_*`), saves, or extracted game assets. This repository follows a "bring your own ISO" model.
2. **No secrets or local user paths.** Never commit tokens, keys, or profile paths (`C:\Users\<name>`).
3. **Run checks before committing:**
   ```bash
   python tools/audit_public.py --tree .
   python -m unittest discover -s tools/tests -p "test_*.py"
   ```
   Do not bypass hooks (`--no-verify`), and do not weaken `tools/audit_allowlist.json` or `.github/workflows/` without explicit justification in the PR.
4. **Be honest about verification.** Separate what compiled and passed without game data from what still needs local verification with the original PSP ULJM05709 disc, real GPU, audio, or Android hardware.
5. **Keep changes scoped.** Avoid cosmetic rewrites that break existing module/CLI interfaces or discard documented fields ([docs/ASSET_FORMATS.md](docs/ASSET_FORMATS.md)).
6. **Write clean, human-readable code by default.** Keep code well-structured with clear names, consistent spacing, and one statement per line (avoid semicolon-packed statements or dense one-liners).

## Repository layout

- `src/`, `src/platform/` — native runtime, Vulkan renderer, audio, controls, online/ad-hoc, launcher.
- `android/` — Android ARM64 app, in-device preparation, and JNI/Vulkan runtime integration.
- `patches/psprecomp/` — port patch for PSPRecomp (`python tools/psprecomp_patch.py fetch` downloads and patches it; see [docs/TOOLCHAIN.md](docs/TOOLCHAIN.md)).
- `tools/`, `tools/tests/` — archive/format parsers, build/release scripts, publication audit, and unit tests.
- `docs/` — [BACKLOG.md](docs/BACKLOG.md), [ROADMAP.md](docs/ROADMAP.md), [TOOLCHAIN.md](docs/TOOLCHAIN.md), [ASSET_FORMATS.md](docs/ASSET_FORMATS.md), [PUBLICACION.md](docs/PUBLICACION.md).
