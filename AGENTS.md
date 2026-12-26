# AGENTS.md — Contributor & AI Agent Guide for `ZarathosRecomp`

This file provides repository rules, architecture context, and workflow commands for AI coding agents and human contributors working on **ZarathosRecomp** — an experimental static recompilation of **Ghost Rider (2007)** (PlayStation 2, NTSC-U `SLUS_213.06`).

---

## 1. Mandatory Clean-Room & Legal Rules

1. **Never commit copyrighted game files** (ISOs, `SLUS_*`/`SLES_*` ELFs, `.IRX` modules, `GR.ARC`, `.BIK` videos, `.RWS` audio, PS2 BIOS dumps) or raw string dumps from `.rodata`.
2. **Never commit generated recompiled C++ files.** All outputs from `ps2_recomp` stay strictly inside local `generated/` (git-ignored).
3. **Never commit Ghidra databases or build artifacts** (`ghidra_project/`, `*.gpr`, `*.rep/`, `build/`, `tools/PS2Recomp/`).
4. **Evidence-first reverse engineering:** Before renaming symbols, editing `re/ghostrider.toml`, or adding runtime overrides in `runtime/src/ghostrider_overrides.cpp`, verify the exact guest address and behavior against `SLUS_213.06` (Ghidra / generated C++ / runtime logs).

---

## 2. Project Context & Architecture

Read the persistent project docs in `context/` before making architectural changes:

- `context/00-project-context.md` — target platform (`PS2` MIPS R5900), stack (`Ghidra 12.2` + `ghidra-emotionengine-reloaded` + `PS2Recomp`), clean-room principles.
- `context/01-roadmap.md` — phase-by-phase milestone tracker.
- `context/02-environment-setup.md` — the reverse engineering environment (Ghidra, REA) on Windows.
- `context/03-re-notes.md` — verified ELF metadata (`SLUS_213.06`, `entry = 0x0025B718`, `gp = 0x005B7E70`), section map, RenderWare 3.7 + Bink middleware inventory, and Phase 4 bring-up findings.

### Repository Layout

- `re/ghostrider.toml` — portable `PS2Recomp` configuration (uses relative paths).
- `re/ghostrider_ghidra_functions.csv` — Ghidra-backed + gap-recovered function map (`Name,Start,End,Size`).
- `re/scripts/ExportPS2Headless.java` — initial Ghidra headless R5900 analyzer/exporter.
- `re/scripts/RecoverIndirectFunctions.java` — recovers `.ctors`, vtables, and `lui+addiu` callbacks in Ghidra.
- `re/scripts/fill_csv_gaps.py` — ensures 100% `.text` coverage and splits swallowed `.data`/`.rodata`/`.sdata` code-pointer boundaries.
- `runtime/src/main.cpp` — native `ZarathosRecomp` runner entry point.
- `runtime/src/ghostrider_overrides.cpp` — `PS2_REGISTER_GAME_OVERRIDE` module for `SLUS_213.06` runtime hooks and bring-up diagnostics.
- `runtime/src/loading_overlay.cpp`, `movie_sound.cpp`, `native_inflate.cpp` — loading animation, movie sound, native zlib.
- `launcher/` — `ZarathosLauncher.exe`: settings, copy from the ISO, building the game on the player's PC, RecompLauncher's `--prepare`/`--play`. It has no game code. Comments are in Portuguese.
- `patches/ps2recomp/` — our changes to PS2Recomp, as a series over upstream commit `e563698` (see its `README.md`). `tools/PS2Recomp/` itself is never committed.
- `setup/build.py` — builds everything from source and makes the release zip. `setup/package.py` chooses what goes in it and refuses a package with any piece of the game. `setup/prepare.py` is the step that runs on the player's PC.
- `recomplauncher.json` — how RecompLauncher installs, sets up and starts the game.
- `CMakeLists.txt` — builds `ZarathosRecomp.exe` (Unity Build + PCH) and the launcher.

---

## 3. Standard Development Workflows

### Building
With Git, CMake, Ninja and Python 3.11+ in `PATH`, and `SLUS_213.06` from your own disc in `game/`:
```powershell
python setup/build.py --version 0.1.0 --no-zip
```
It downloads the compiler, applies the patches, generates the C++ and builds. What is already done is not done again, so after editing `runtime/src/` or `launcher/` the same command rebuilds only that. The first build takes several minutes. The game is `build/game/ZarathosRecomp.exe`; the package, in `dist/`, is what players get.

### Updating the function map
After editing `re/ghostrider_ghidra_functions.csv` or `re/ghostrider.toml`, run `python re/scripts/fill_csv_gaps.py`, delete `generated/` and `generated_fixes/`, and build again.

### Changing PS2Recomp
Edit `tools/PS2Recomp/` and rebuild. To publish the change, regenerate `0002-zarathos-runtime.patch` as the difference between `e563698` with `0001` applied and your tree, and check that the series applied to a clean checkout gives the same tree. `0001` is DedoMole's work: leave it as it is.

### Performance and accuracy claims
Say what was measured, on what hardware and how many times. A change to the renderer or the VU must give the same image or say what changes.

### Verifying Clean-Room Git Status Before Committing
Always verify `git status --short -uall` shows **zero** files under `game/`, `generated/`, `build/`, `ghidra_project/`, or `tools/PS2Recomp/` before committing or pushing.
