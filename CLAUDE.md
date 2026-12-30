# CLAUDE.md

## Project goal
Add a ROM launcher mode to USB Loader GX so emulated games appear as icons in the existing grid/list UI and launch directly via argv into the GX-family emulators (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX, etc.).

See [docs/PROJECT_BRIEF.md](docs/PROJECT_BRIEF.md) for full background, design decisions, and phased task list.

## Repository layout
```
usbloadergx/       — the actual USB Loader GX source
  source/          — all C/C++ source
  data/            — images, sounds, themes
  Makefile
  Dockerfile       — devkitPPC build environment
docs/              — project notes (this session's work)
  pre-fork-architecture-docs/ — frozen baseline docs of the original code (edit only w/ validation + warning)
tools/             — small helper programs (argv-test DOL goes here)
```

## Build
`docker build -o . .` — produces `usbloader_gx.zip` using `devkitpro/devkitppc:20250527`.
See [docs/BUILD.md](docs/BUILD.md) for full details and native/CI alternatives.

## Architecture docs (Phase 1 complete)
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — directory map, key structs, code conventions
- [docs/LAUNCH.md](docs/LAUNCH.md) — DOL boot path, HBC argv protocol, ROM launch pattern
- [docs/GAMELIST.md](docs/GAMELIST.md) — GameList, discHdr, cover loading, view widgets
- [docs/SETTINGS.md](docs/SETTINGS.md) — config files, CSettings fields, planned new fields
- [docs/HOOKS.md](docs/HOOKS.md) — exact files and locations to modify in Phase 3
- [docs/DEBUGGING.md](docs/DEBUGGING.md) — on-device logging (`sd:/debug.txt`) and ROM launcher log points

## Pre-fork architecture docs (FROZEN — do NOT modify)
`docs/pre-fork-architecture-docs/` documents the **original** USB Loader GX architecture as it
existed on the `enhanced` branch at commit `e25c4f35` (Rev 1283), **before** any ROM-launcher
additions. It is a reference baseline for judging whether this fork follows the original design
philosophy.

**Treat these files as frozen.** They are a point-in-time snapshot; freely editing them destroys
their value as a "before" reference. Only edit them when the change has been validated against
the actual pre-fork code (`enhanced` @ `e25c4f35`) **and** after a clear warning to the user. (The
`docs/*.md` at the top level — ARCHITECTURE.md, HOOKS.md, etc. — are this fork's own living notes
and remain freely editable; the `pre-fork-architecture-docs/` subfolder is the only frozen set.)

Contents:
- `README.md` — index + provenance (exact commit)
- `ARCHITECTURE.md` — layering, boot flow, threading model, conventions, directory map
- `GUI_FRAMEWORK.md` — libwiigui element tree, GUI-thread contract, Resources/themes
- `GAME_MODEL.md` — `discHdr`, `GameList`, the `TYPE_`/`MODE_`/`DISP_` enums, source modules
- `SETTINGS_AND_STARTUP.md` — `CSettings`, config-file idiom, `StartUpProcess` sequence
- `BROWSE_AND_LAUNCH.md` — `OpenClickedGame`, `GameBooter::BootGame`, `BootHomebrew` argv, covers
- `DESIGN_PHILOSOPHY.md` — distilled principles + a checklist to review the ROM launcher against

## Current phase
**Phase 3 — implement** (core complete; polish/iteration remaining).

Phases 1 (analyze/document) and 2 (build setup) are complete:
- All architecture docs written in `docs/`
- Fork at `https://github.com/deadeye-flint/usbloadergxemuload`, branch `emulator-support`
- GitHub Actions CI verified working; artifacts upload when `ALLOW_UPLOADS=true`
- Build uses `make release` inside `devkitpro/devkitppc:20250527`; no local toolchain needed
- Baseline `boot.dol` not yet tested on hardware (pending next Wii session)

**Phase 3 core is implemented** — the ROM launcher works end-to-end
(load `roms.xml` → pick ROMs source → ROMs listed with covers → click → launch
emulator via argv). Per-step status and all deviations from the original sketch
are tracked in `docs/HOOKS.md`.

1. ✅ `SettingsEnums.h` — `TYPE_GAME_ROM`, `MODE_ROMS`, `DISP_ROMS`
2. ✅ `source/settings/CRomConfig.cpp/h` — `roms.xml` store (pugixml): load/save, add/remove/rename, `GenerateDefaults()` emulator scanner (example: `docs/roms.xml.example`)
3. ✅ `source/usbloader/GameList.cpp` — `InternalReadROMList()` (lazy-loaded under `MODE_ROMS`)
4. ✅ `source/homebrewboot/BootROM.cpp/h` — ROM launch via argv
5. ✅ `source/menu/GameBrowseMenu.cpp` — `OpenClickedGame()` hook, source picker, display-type button + ROM icon
6. ✅ `source/GUI/LoadCoverImage.cpp` — filename-based cover lookup for ROMs
7. ✅ startup load of `roms.xml` wired in `source/StartUpProcess.cpp` (`{ConfigPath}roms.xml`; first-run auto-detect)
8. ✅ `source/settings/menus/RomSettingsMenu.cpp` — user-managed systems editor (add/remove/rename, per-system paths, effect + built-in/custom icon, banner-cache path, auto-detect)

**Remaining (iteration, not core):**
- Optional: skip ROMs whose emulator DOL is missing at list-build time
- Hardware testing on a real Wii

argv convention for all four GX emulators (confirmed): argv[1] = ROM directory, argv[2] = ROM filename.
See `docs/LAUNCH.md` for full details.
