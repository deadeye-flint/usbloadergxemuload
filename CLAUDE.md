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

## Current phase
**Phase 3 — implement** (ready to start).

Phases 1 (analyze/document) and 2 (build setup) are complete:
- All architecture docs written in `docs/`
- Fork at `https://github.com/deadeye-flint/usbloadergxemuload`, branch `emulator-support`
- GitHub Actions CI verified working; artifacts upload when `ALLOW_UPLOADS=true`
- Build uses `make release` inside `devkitpro/devkitppc:20250527`; no local toolchain needed
- Baseline `boot.dol` not yet tested on hardware (pending next Wii session)

**Next task:** start Phase 3 implementation per `docs/HOOKS.md`. Suggested order:
1. `SettingsEnums.h` — add `TYPE_GAME_ROM` and `MODE_ROMS`
2. `source/settings/CRomConfig.cpp/h` — new config parser for `roms.conf`
3. `source/usbloader/GameList.cpp` — `InternalReadROMList()`
4. `source/homebrewboot/BootROM.cpp/h` — ROM launch via argv
5. `source/menu/GameBrowseMenu.cpp` — hook into `OpenClickedGame()` and loader mode picker
6. `source/GUI/LoadCoverImage.cpp` — filename-based cover lookup for ROMs

argv convention for all four GX emulators (confirmed): argv[1] = ROM directory, argv[2] = ROM filename.
See `docs/LAUNCH.md` for full details.
