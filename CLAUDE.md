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
> Phase 1 task: verify this and document exact steps in docs/BUILD.md.

The repo ships a `Dockerfile` using devkitPPC. Local toolchain availability is unknown — check before assuming `make` works natively. GitHub Actions is an acceptable fallback if local build is broken.

## Current phase
**Phase 1 — analyze and document** (no code changes yet).
Next steps: explore source, then fill in docs/ARCHITECTURE.md, docs/LAUNCH.md, docs/GAMELIST.md, docs/SETTINGS.md, docs/HOOKS.md.
