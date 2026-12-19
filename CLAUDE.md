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
**Phase 2 — argv test tool** (`tools/argv-test/`).
Write a small DOL that loads a given emulator with a given ROM via argv and test on hardware.
See [docs/PROJECT_BRIEF.md](docs/PROJECT_BRIEF.md) for the full phase plan.
