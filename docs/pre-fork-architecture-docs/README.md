# USB Loader GX — Baseline Architecture Documentation

This folder documents the **original** USB Loader GX architecture, captured from the
`enhanced` branch *before* the ROM-launcher additions. It lives at
`docs/pre-fork-architecture-docs/` in the fork, kept in its own subfolder so it stays clearly
separate from the fork's own living notes at the top level of `docs/`.

## Editing rule

This is a point-in-time "before" snapshot; freely editing it destroys its value as a reference
baseline. **Only edit these files when the change has been validated against the actual pre-fork
code (`enhanced` @ `e25c4f35`), and only after a clear warning to the user.**

## Provenance

- Branch: `enhanced`
- Commit: `e25c4f35` — "Increased version to 1283"
- Captured: 2026-12-23

To reproduce the exact state these docs describe:

```
git -C /Volumes/Data/dev/USBLoaderGXEmulator/usbloadergx checkout enhanced
```

## Purpose

These docs are a **reference baseline** for judging whether the `emulator-support`
implementation follows the original design philosophy. The last document,
`DESIGN_PHILOSOPHY.md`, distills the recurring patterns into a checklist you can walk the
ROM-launcher code against.

## Contents

1. [ARCHITECTURE.md](ARCHITECTURE.md) — big picture: layering, boot flow, threading, code
   conventions, directory map.
2. [GUI_FRAMEWORK.md](GUI_FRAMEWORK.md) — libwiigui: the `GuiElement` tree, the single GUI
   thread + `HaltGui`/`ResumeGui` contract, `Resources`/theme asset loading.
3. [GAME_MODEL.md](GAME_MODEL.md) — the universal `discHdr` game descriptor, `GameList`, the
   `TYPE_*` / `MODE_*` / `DISP_*` enums, and how non-WBFS sources (GameCube, Channels) plug in.
4. [SETTINGS_AND_STARTUP.md](SETTINGS_AND_STARTUP.md) — `CSettings`, the config-file format and
   its line-parser idiom, and the `StartUpProcess` sequence.
5. [BROWSE_AND_LAUNCH.md](BROWSE_AND_LAUNCH.md) — `GameBrowseMenu`, `OpenClickedGame`, the
   `GameBooter::BootGame` type dispatch, the `BootHomebrew` argv mechanism, and cover loading.
6. [DESIGN_PHILOSOPHY.md](DESIGN_PHILOSOPHY.md) — the distilled conventions + a review checklist.

All file/line references point into `usbloadergx/source/` on commit `e25c4f35`.
</content>
</invoke>
