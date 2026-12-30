# CLAUDE.md

## Project goal
Add a ROM launcher mode to USB Loader GX so emulated games appear as icons in the existing grid/list UI and launch directly via argv into the GX-family emulators (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX, etc.).

See [docs/README.md](docs/README.md) for the documentation map and
[docs/features/ROM_LAUNCHER.md](docs/features/ROM_LAUNCHER.md) §1 for background and design decisions.

## Repository layout
```
source/            — all C/C++ source
data/              — images, sounds, themes (data/binary/ holds the rom_banner*.bnr)
assets-src/        — editable effect source art (tvfx/, dotfx/); baked into the .bnr by tools/
Makefile
Dockerfile         — devkitPPC build environment
docs/              — feature-oriented documentation (see docs/README.md)
  pre-fork-architecture-docs/ — frozen baseline docs of the original code (edit only w/ validation + warning)
tools/             — Python banner toolchain + helper scripts (see docs/DEV_TOOLS.md)
```

## Build
`docker build -o . .` — produces `usbloader_gx.zip` using `devkitpro/devkitppc:20250527`.
See [docs/BUILD.md](docs/BUILD.md) for full details and native/CI alternatives.

## Documentation (`docs/`)
Start at [docs/README.md](docs/README.md) — the full map. Organized by purpose:
- **General Wii-dev knowledge** (reusable, project-independent) — [docs/wii/](docs/wii/):
  `BANNERS.md`, `GRAPHICS.md`, `MEMORY_AND_BOOT.md`, `DEBUGGING.md`
- **Fork features** — [docs/features/](docs/features/): `ROM_LAUNCHER.md` (the spine),
  `ROM_IDS_AND_METADATA.md`, `ROM_ARTWORK.md`, `ROM_BANNER_CACHE.md`
- **Dev tools & local banner build** — [docs/DEV_TOOLS.md](docs/DEV_TOOLS.md)
- **Future ideas** — [docs/ideas/](docs/ideas/): `VIDEO_PREVIEWS.md`, `BACKLOG.md`

The feature docs cite the `wii/` docs for mechanism and the frozen
`pre-fork-architecture-docs/` for original-code background rather than duplicating either.

## Pre-fork architecture docs (FROZEN — do NOT modify)
`docs/pre-fork-architecture-docs/` documents the **original** USB Loader GX architecture as it
existed on the `enhanced` branch at commit `e25c4f35` (Rev 1283), **before** any ROM-launcher
additions. It is a reference baseline for judging whether this fork follows the original design
philosophy.

**Treat these files as frozen.** They are a point-in-time snapshot; freely editing them destroys
their value as a "before" reference. Only edit them when the change has been validated against
the actual pre-fork code (`enhanced` @ `e25c4f35`) **and** after a clear warning to the user. (The
fork's own living docs — `docs/README.md`, `docs/wii/`, `docs/features/`, `docs/DEV_TOOLS.md`,
`docs/ideas/` — remain freely editable; the `pre-fork-architecture-docs/` subfolder is the only
frozen set.)

Contents:
- `README.md` — index + provenance (exact commit)
- `ARCHITECTURE.md` — layering, boot flow, threading model, conventions, directory map
- `GUI_FRAMEWORK.md` — libwiigui element tree, GUI-thread contract, Resources/themes
- `GAME_MODEL.md` — `discHdr`, `GameList`, the `TYPE_`/`MODE_`/`DISP_` enums, source modules
- `SETTINGS_AND_STARTUP.md` — `CSettings`, config-file idiom, `StartUpProcess` sequence
- `BROWSE_AND_LAUNCH.md` — `OpenClickedGame`, `GameBooter::BootGame`, `BootHomebrew` argv, covers
- `DESIGN_PHILOSOPHY.md` — distilled principles + a checklist to review the ROM launcher against

## Current status
The ROM launcher is **implemented and working end-to-end**: load `roms.xml` → pick the
ROMs source → ROMs listed with covers → click → composed channel banner → launch the
emulator via argv. The config is fully user-managed from Settings → ROM Settings and
auto-detected on first run. Per-feature detail is in [docs/features/](docs/features/)
(the spine is [docs/features/ROM_LAUNCHER.md](docs/features/ROM_LAUNCHER.md)).

- Fork: `https://github.com/deadeye-flint/usbloadergxemuload`, branch `emulator-support`
- Build: GitHub Actions CI (`make release` in `devkitpro/devkitppc:20250527`); artifacts
  upload when `ALLOW_UPLOADS=true`. See [docs/BUILD.md](docs/BUILD.md).

**Remaining = polish / verification, not core:**
- On-hardware testing of the latest banner/cache/widescreen work — open items in
  [docs/features/ROM_ARTWORK.md](docs/features/ROM_ARTWORK.md) §9
- Small unbuilt ideas in [docs/ideas/BACKLOG.md](docs/ideas/BACKLOG.md)

argv convention for all four GX emulators (confirmed): argv[1] = ROM directory,
argv[2] = ROM filename — see [docs/features/ROM_LAUNCHER.md](docs/features/ROM_LAUNCHER.md) §5.
