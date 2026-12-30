# USB Loader GX — ROM launcher fork docs

This fork adds a **ROM launcher mode** to USB Loader GX: emulated games appear as
icons in the existing grid/list/channel UI and launch directly into the GX-family
emulators (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX) via argv — no WAD
forwarders, no NAND clutter. The feature is implemented end-to-end; remaining work is
hardware testing and polish. See [../CLAUDE.md](../CLAUDE.md) for current status.

Why this approach (not forwarders / not a new launcher) and the full launch spine are
in [features/ROM_LAUNCHER.md](features/ROM_LAUNCHER.md) §1.

## Map

**General Wii-dev knowledge** (reusable, project-independent) — `wii/`
- [wii/BANNERS.md](wii/BANNERS.md) — `.bnr` container, brlyt/brlan, the Wii system font + Textbox material trap, `FLAG_WIDESCREEN`, canvas/projection, the U8/IMET/LZ77 loader shortcut.
- [wii/GRAPHICS.md](wii/GRAPHICS.md) — GX texture constraints: pow2 REPEAT wrap, I8→alpha, `GX_NEAR` vs `GX_LINEAR`, pic1 UV quad, TPL header.
- [wii/MEMORY_AND_BOOT.md](wii/MEMORY_AND_BOOT.md) — MEM1/MEM2 map, DOL boot addresses, the HBC `__argv` protocol, the boot-memory-overwrite trap + teardown invariant, IOS reload.
- [wii/DEBUGGING.md](wii/DEBUGGING.md) — `gprintf` sinks (USB Gecko / `DEBUG_TO_FILE` / `NO_DEBUG`) and the per-call cost pitfall.

**Fork features** — `features/`
- [features/ROM_LAUNCHER.md](features/ROM_LAUNCHER.md) — the spine: `roms.xml`/`CRomConfig`, `RomList`, `BootROM` launch, UI entry points, the ROM Settings menu, startup, and on-device troubleshooting.
- [features/ROM_IDS_AND_METADATA.md](features/ROM_IDS_AND_METADATA.md) — CRC→base-62 game IDs (ArtFetcher parity), per-ROM sidecar XML, the title cache, sort integration, GameTDB exclusion.
- [features/ROM_ARTWORK.md](features/ROM_ARTWORK.md) — composition model, the animated channel icon, the detail banner, effect families (tv/dmg), widescreen, and cover-style views.
- [features/ROM_BANNER_CACHE.md](features/ROM_BANNER_CACHE.md) — the `.rbc` replay-log cache of composed icons/banners.

**Dev tools & local banner build**
- [DEV_TOOLS.md](DEV_TOOLS.md) — the `tools/` scripts, the local `.bnr` build/preview pipeline, `assets-src/`, and the host cache self-test.

**Project**
- [BUILD.md](BUILD.md) — build paths (Docker / native / fork CI).
- [roms.xml.example](roms.xml.example) — annotated `roms.xml` template.

**Future ideas** — `ideas/`
- [ideas/VIDEO_PREVIEWS.md](ideas/VIDEO_PREVIEWS.md) — screenscraper + THP research (not started).
- [ideas/BACKLOG.md](ideas/BACKLOG.md) — small unbuilt features.

**Frozen baseline** — `pre-fork-architecture-docs/`
- The original USB Loader GX architecture at `enhanced` @ `e25c4f35`, before any
  ROM-launcher additions. **Do not edit** (see its `README.md`). The feature docs
  cross-reference it for original-code background rather than re-documenting it.
