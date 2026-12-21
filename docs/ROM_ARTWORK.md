# ROM artwork & channel banners — implementation plan

Status: **phases 1–4 implemented** (resolver + cover lookup, §9.1; banner
composition + BannerAsync hook + fallback reverted, §9.2; preview-type setting,
§9.3; dedicated `rom_banner.bnr` template, §9.4). Phase 5 not started.
Phase 4 is implemented but **not yet verified on hardware** (no Wii session yet).

Goal: make ROM entries render as animated Wii channels in the existing banner
grid ("channel") view, composed from standard artwork, and also feed the cover
grid / Cover Flow / list / main-menu preview. Reuse the artwork folders the GX
emulators already define so an existing art collection works with no extra copy.

This supersedes the temporary `GameBrowseMenu` fallback (banner grid → cover
grid for ROMs), which will be **reverted** once composition works.

---

## 1. Why compose banners (recap of the design decision)

GameCube games also have no Wii channel banner, yet they animate in the banner
grid. The loader *synthesizes* one at runtime (`source/banner/OpeningBNR.cpp`,
`CreateGCIcon` / `CreateGCBanner`):

- load a template banner (`Resources::GetFile("custom_banner.bnr")`) via
  `CustomBanner::LoadIcon` / `LoadBanner` — this brings a real brlyt/brlan
  layout + animation with **named panes/textures**;
- swap PNGs / TPLs into those named slots (`SetIconPngImage`,
  `SetIconTexture`, `SetBannerText`);
- the result exposes `getIcon()` / `getBanner()` and renders through
  `GuiBannerGrid` **unchanged**.

ROMs will use the identical path. Chosen over writing a parallel ROM-only
animation renderer (Option 2) because it looks native, needs zero changes to
`GuiBannerGrid`, and automatically supports **hand-made** per-game banners.

---

## 2. Image sources

### 2a. GX emulator folders (reused as-is)

The GX emulators keep per-ROM art in, per their docs:

```
<emu_data>/covers/<romname>.png
<emu_data>/screenshots/<romname>.png
<emu_data>/artwork/<romname>.png
```

- `<romname>` = ROM filename **without extension** (e.g. `Excitebike.png` for
  `Excitebike.nes`) — matches our `header->title`.
- PNG, ≤ 640×480 (256×240 typical). Fine as GX textures.

### 2b. New folder we add: `logos/`

```
<emu_data>/logos/<romname>.png      (NEW — game logo / "wheel", transparent PNG)
```

Used as the logo overlay pane on the composed channel. Optional per ROM.

### 2c. Resolving the folders — read the emulator's `settings.xml` (zero-config)

Each GX emulator writes a `settings.xml` in its **app folder** (next to the
DOL) that already names the art folders:

```xml
<setting name="screenshotsFolder" value="fceugx/screenshots" .../>
<setting name="coverFolder"       value="fceugx/covers" .../>
<setting name="artworkFolder"     value="fceugx/artwork" .../>
```

So the primary source needs **no roms.conf config**:

1. `settings_xml = {dir(dol)}/settings.xml` (e.g. `sd:/apps/fceugx/settings.xml`).
2. Parse it with **pugixml** (already in the tree at `source/xml/`, used by
   GameTDB) — read `coverFolder`, `screenshotsFolder`, `artworkFolder`. These
   are **relative** paths.
3. Make them absolute by prefixing the device named by **`saveDevice`** in the
   same `settings.xml`. In the GX emulators `loadDevice` is where ROMs load
   from and `saveDevice` is where *all other* folders live (saves, cheats, and
   the cover/screenshot/artwork folders) — so the art folders follow
   `saveDevice`. Map the integer to a USB Loader GX device name:

   | value | emulator device | USB Loader GX prefix |
   |-------|-----------------|----------------------|
   | 1     | SD              | `sd:`                |
   | 2     | USB             | `usb1:` (mounted USB partition) |

   e.g. `saveDevice=1` + `fceugx/covers` → `sd:/fceugx/covers`.
   (Reading uses USB Loader GX's own device naming — no emulator device
   translation needed; that only applies to argv at launch.)
4. **Logo folder** (not in settings.xml): assume a sibling of the cover folder,
   i.e. replace the last path component with `logos/`
   (`fceugx/covers` → `fceugx/logos`).

We deliberately **ignore `loadFolder` / `loadDevice`** for the ROM location: the
emulator rewrites `loadFolder` as the user browses folders inside it, so it is
not a stable source. ROM location stays our own `roms` key in `roms.conf`.

Lookup for a given ROM and image type `T`:
`{resolved folder for T}/{header->title}.png`.

### 2d. Optional override / fallback

An optional per-system `art_path` key in `roms.conf` stays as a manual override
for non-standard layouts or when `settings.xml` is absent/unreadable:

```
[nes]
dol      = sd:/apps/fceugx/boot.dol
roms     = usb:/roms/nes/
art_path = sd:/fceugx            # optional: overrides settings.xml discovery
```

Resolution order per system: `settings.xml` → `art_path` → (nothing). If none
resolve, fall back to `cover_fallback` then the generic placeholder (current
behaviour). When `art_path` is used as the override, its own device prefix
applies (no `saveDevice` mapping).

---

## 3. Config & resolver changes

### 3a. `CRomConfig`

`source/settings/CRomConfig.h` — add to `RomSystem`:

```c
char art_path[150];   // OPTIONAL manual override; empty = auto-discover via settings.xml
```

`CRomConfig.cpp::ParseLine` — handle `art_path = ...`.
Update `docs/roms.conf.example` and the header comment block (mark it optional).

No change to `GetSystemForROM` (still matched by `roms_path`); given a
`discHdr*` ROM we reach its system via that lookup.

### 3b. New art-folder resolver

A small helper (e.g. `RomArtPaths` next to `CRomConfig`, or methods on it) that,
given a `RomSystem`, resolves and caches the four absolute folders:

- parse `{dir(dol)}/settings.xml` with pugixml (§2c);
- else use `art_path` with the conventional `covers/ screenshots/ artwork/
  logos/` subfolders;
- derive `logos/` as the cover-folder sibling.

Cache per system (parse once at list build, not per ROM).

---

## 4. Two consumers of the artwork

### 4a. Cover-style views (grid / Cover Flow / list / main-menu preview)

Extend `source/GUI/LoadCoverImage.cpp` (ROM branch) to look up, in order:
1. selected preview type under `art_path` (`{art_path}/{type}/{title}.png`);
2. existing `{ConfigPath}images/roms/{title}.png`;
3. `cover_fallback`;
4. generic `nocover` placeholder.

### 4b. Banner grid (the channel view — primary request)

New `OpeningBNR::CreateROMIcon(header)` and `CreateROMBanner(header)` mirroring
the GC versions:

1. **Hand-made override first.** If a per-ROM banner file exists
   (`{art_path}/banners/{title}.bnr`), load it directly via
   `LoadIcon` / `LoadBanner` and return — user's bespoke channel wins.
2. **Otherwise compose** from a ROM template (`rom_banner.bnr`, see §6):
   - background pane ← selected preview image (screenshot by default), via
     `SetIconPngImage` / `SetBannerPngImage`;
   - logo pane ← `logos/<title>.png` if present; hidden otherwise
     (`SetBannerPaneVisible`);
   - title text ← `header->title` (and system label, e.g. "NES");
   - if no background image is found, fall back to `cover_fallback`, else let
     the static frame show (current empty-channel behaviour, but now rare).

---

## 5. `BannerAsync` integration

`source/banner/BannerAsync.cpp::BannerAsyncThread` — add a `TYPE_GAME_ROM`
branch alongside the GC branch:

```cpp
else if (InUse->header->type == TYPE_GAME_ROM)
{
    CustomBanner *romBanner = BNRInstance::Instance()->CreateROMIcon(InUse->header);
    if (romBanner) { InUse->swap(*romBanner); delete romBanner; }
}
```

(The Wii path stays the default `else`.) `GuiBannerGrid` needs no changes.

---

## 6. New asset: `rom_banner.bnr` template — IMPLEMENTED

Authored with a scriptable Python pipeline (no GUI banner tools):

- **`tools/bnrtool.py`** — generic unpack/repack for these `.bnr` containers
  (IMET → outer U8 → IMD5 → LZ77 → inner U8 of brlyt/brlan/tpl). Key shortcut:
  USB Loader GX's own loader (`source/utils/U8Archive.cpp`) **ignores the IMET**
  (`FindU8Tag` just locates the U8 magic) and **raw-copies** members that carry
  no compression magic (`DecompressCopy`). So repack emits the outer U8 at file
  offset 0 (no IMET) and stores the inner archives **uncompressed** — we need an
  LZ77 *decompressor* to read the stock template but **no compressor**.
- **`tools/rom_banner_layout.py`** — derives the ROM layout from the unpacked
  `custom_banner.bnr` by rewriting only brlyt pane geometry/visibility/z-order,
  keeping every pane/texture **name** the code swaps by (`Iconpng.tpl`,
  `HBLogo.tpl`, `bg.tpl`, `HBPic.tpl`, `T_PF`, `T_name`, …). Regenerate with:

  ```
  python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/src
  python3 tools/rom_banner_layout.py /tmp/src /tmp/rom     # edit the layout here
  python3 tools/bnrtool.py repack /tmp/rom data/binary/rom_banner.bnr
  ```

### 6.1 Iterating on the layout (how a later session tweaks it)

All layout tweaks live in the two `*_layout`-style functions in
`tools/rom_banner_layout.py` (`rom_icon`, `rom_banner`) — plain
`set_geo(name, translate=, scale=, size=, visible=)` and `reorder([...])`
calls. To **see** current geometry before editing:

```
python3 tools/rom_banner_layout.py dump /tmp/src        # both brlyt
python3 tools/rom_banner_layout.py dump /tmp/src/icon/arc/blyt/icon.brlyt
```

Coordinate conventions (confirmed from the stock banner; also in the tool
docstrings): origin 4 = centre; `T` is the pane-centre offset from the parent
centre; **+x right, +y UP** (lower = negative y); **z-order = section order**
(a pane listed later draws on top); icon canvas **128×96**, banner canvas
**~608×456**.

Pane/texture map — names are the contract with `OpeningBNR.cpp`, do **not**
rename them:

| brlyt | pane | texture (tpl) | filled at runtime by | on-screen |
|-------|------|---------------|----------------------|-----------|
| icon   | `P_Iconpng`    | `Iconpng.tpl` | `CreateROMIcon` ← preview (screenshot/cover/artwork per `RomImageType`) | grid tile background |
| icon   | `P_HBLogo`     | `HBLogo.tpl`  | `CreateROMIcon` ← `logos/<title>.png` (else `gc_icon_bg`) | logo overlay (aspect-padded, see §6.2) |
| icon   | `P_background` | `background.tpl` | not swapped (static) | fallback backdrop |
| banner | `HBPic`/`HBPicSha` | `HBPic.tpl` | `CreateROMBanner` ← artwork preview | detail-window image |
| banner | `bg*`          | `bg.tpl`      | `CreateROMBanner` ← `gc_banner_bg.png` | detail backdrop |
| banner | `T_name`       | — (text)      | `CreateROMBanner` ← ROM title | title text |
| banner | `T_PF`         | — (text)      | `CreateROMBanner` ← system name ("NES") | platform label |

- ROM layout vs. stock: **icon** (grid channel, 128×96) — `P_Iconpng` is now
  full-bleed (128×96) with the logo (`P_HBLogo`) reordered to draw *on top* in
  the lower third; **banner** (detail window) — `HBPic`/`HBPicSha` preview quad
  enlarged for a screenshot look. All other panes/text stay code-controlled.

### 6.2 Logo aspect-ratio padding — IMPLEMENTED

A picture pane *stretches* its texture to the pane rectangle, so logos whose
shape ≠ the `P_HBLogo` pane (104×28 ≈ 3.71:1) were distorted. Fixed in code, not
the layout: `CustomBanner::SetIconPngImageAspect` / `LoadTextureFromPngPadded`
decode the logo PNG and centre it on a transparent gd canvas matching the pane's
aspect (letterbox if too wide, pillarbox if too tall) before upload — so it
keeps its true proportions with transparent bars. gd transparency maps to
transparent GX texels via the existing `GDImageToRGBA8` alpha path.

`CreateROMIcon` passes the target aspect from `GetIconPaneAspect("P_HBLogo")`
(reads the live pane W:H, fallback `104/28`), so changing the pane size in
`rom_banner_layout.py` auto-updates the padding target — no code change needed.
Only the logo is padded; the full-bleed screenshot (`Iconpng.tpl`) still
stretches to fill the tile by design.

**⚠ Open — verify on hardware (not yet tested):** the padding assumes
`gdImageCopy` preserves **per-pixel alpha**. This holds for truecolor PNGs
(what most logos are), but a *palette* PNG with transparency may not copy its
alpha cleanly onto the truecolor canvas. Symptom to watch for: a logo shows a
black (or opaque) box instead of transparent bars. If that happens, the fix is
to force the source to truecolor before the copy — e.g. `gdImageCreateFromPngPtr`
usually returns truecolor, but add an explicit `gdImagePaletteToTrueColor(gdImg)`
right after the decode in `LoadTextureFromPngPadded`. Revisit once the user has
hardware-tested with a mix of logo PNGs.

### 6.3 Animation (not yet touched)

Geometry edits only change *static* position/size. The motion (fade, scale-
pulse) lives in the **`.brlan`** files (`icon/arc/anim/icon.brlan`,
`banner/arc/anim/banner_Loop.brlan`, …), which `rom_banner_layout.py` copies
through unchanged — so ROM channels currently animate exactly like the stock
`custom_banner.bnr` (the GC-logo↔game-logo *fade*). The nicer "background +
logo scale-pulse" the user saw on GC games comes from **real cached banners**
loaded from disk (`Settings.CacheBNRFiles` + `LoadCachedBNR`, see §11), whose
own brlan the loader plays — a path ROMs do **not** take (BannerAsync sends
`TYPE_GAME_ROM` straight to `CreateROMIcon`). To give ROMs richer motion:
either (a) edit the `.brlan` (needs a brlan parser — not built), or (b)
implement the **hand-made `.bnr` override** (§4b / §11) so a per-ROM banner
with its own animation wins.
- Wired into the embedded resource list: `#include "rom_banner_bnr.h"` + a table
  entry in `source/themes/filelist.h` (auto-regenerated by `filelist.sh` on
  build, which keys off file count; `count_old` parses as 0 so it regenerates
  every build). `source/banner/OpeningBNR.cpp` ROM functions load
  `rom_banner.bnr` (`CreateROMIcon`/`CreateROMBanner`); the GC functions still
  use `custom_banner.bnr`.

---

## 7. Settings: preview image type — IMPLEMENTED

Mirror the emulators' *Settings → Menu → Preview Image*. `Settings.RomImageType`
(enum `ROM_IMAGE_SCREENSHOT` / `ROM_IMAGE_COVER` / `ROM_IMAGE_ARTWORK` in
`SettingsEnums.h`; default SCREENSHOT for the channel look) lives in `CSettings`,
persisted via `Save()`/`Load()` with the default in `SetDefault()`, and is
toggled from **Settings → Banner Settings → "ROM Preview Image"**
(`BannerSettingsMenu.cpp`).

The selected type is tried **first**, then the remaining two folders as
fallback (shared `LoadROMPreviewPng` helper in `OpeningBNR.cpp`).

**Deviation from the original sketch** ("both §4a and §4b read it"): the setting
governs the **cover-style views (§4a `LoadCoverImage`) and the channel-grid icon
(§4b `CreateROMIcon`)** — i.e. the browsing surface. The **detail-window banner
(§4b `CreateROMBanner`) is fixed to artwork-first** regardless of the setting, so
the close-up view always shows the richest art (per the request that the detail
window use the `artwork/` folder). Everything else respects the toggle.

Logo overlay: the channel icon shows `logos/<title>.png` in the `HBLogo.tpl`
pane when present. When absent it keeps the neutral `gc_icon_bg.png` backdrop
(same as the GC icon) — `CustomBanner` can only hide *banner* panes
(`SetBannerPaneVisible` → `layout_banner`), not *icon* panes, so the pane cannot
simply be hidden.

---

## 8. Revert the temporary fallback

Remove the `displayMode == BANNERGRID_MODE → GRID_MODE` override added in
`source/menu/GameBrowseMenu.cpp` so the banner grid stays available for ROMs
once composition is live.

---

## 9. Phasing

1. ✅ **Resolver + cover lookup** — `settings.xml` discovery + optional
   `art_path` (§3), extend `LoadCoverImage` (§4a). ROMs get real covers in
   grid/Cover Flow/list immediately, zero-config for normally-installed
   emulators. Low risk, no new assets.
   Implemented in `source/settings/RomArtPaths.{h,cpp}` (new resolver, pugixml,
   cached per system, cleared from `StartUpProcess` on load), the `art_path`
   key in `CRomConfig`, and the ROM branch of `source/GUI/LoadCoverImage.cpp`.
   Preview type for the cover-style views is hard-defaulted to the cover
   folder until the `RomImageType` setting (§7, phase 3) exists.
2. ✅ **Banner composition** — `CreateROMIcon` + `CreateROMBanner`,
   `BannerAsync` hook, reuse `custom_banner.bnr` (§4b, §5). Revert fallback (§8).
   Implemented in `source/banner/OpeningBNR.{cpp,hpp}` (`CreateROMIcon` for the
   grid icon, `CreateROMBanner` for the detail window, + a shared static
   `LoadROMPreviewPng` helper), the `TYPE_GAME_ROM` branch in
   `source/banner/BannerAsync.cpp`, and the removed banner-grid→cover-grid
   override in `source/menu/GameBrowseMenu.cpp`. Reuses the existing
   `custom_banner.bnr` template:
   - **grid icon** (`CreateROMIcon`): screenshot (then cover, artwork,
     `{ConfigPath}images/roms/`, `cover_fallback`) fills `Iconpng.tpl`;
     `logos/<title>.png` fills `HBLogo.tpl` (falls back to `gc_icon_bg.png`).
   - **detail window** (`CreateROMBanner`): prefers the **artwork** image
     (then cover, screenshot, …) in `HBPic.tpl`, system name in `T_PF`, ROM
     title in `T_name`; Wii/GC metadata panes (developer/description/version/
     release) hidden. Mirrors `CreateGCBanner`.

   ROMs now open this detail window on click instead of launching immediately,
   so behaviour matches Wii/GC games — see HOOKS.md §5 (`OpenClickedGame`
   routes ROMs to `BannerWindow`; `GameWindow::BootGame` has a ROM short-circuit
   to `BootROM`). The favorite/star rating works because `GameStatistics` is
   keyed by `header->id`, which is now a **deterministic hash of the ROM title**
   (GameList.cpp) so ranks persist across sessions. A dedicated `rom_banner.bnr`
   template is phase 4.
3. ✅ **Preview-type setting** (§7) + logo overlay polish.
   `Settings.RomImageType` in `CSettings` (default SCREENSHOT), toggled from
   Banner Settings; drives `LoadCoverImage` (§4a) and `CreateROMIcon` (§4b icon);
   the detail banner stays artwork-first. Logo overlay already composed in the
   icon (phase 2); icon panes cannot be hidden, so the `gc_icon_bg` backdrop is
   kept when no logo exists.
4. ✅ **Dedicated `rom_banner.bnr`** template (§6). Scriptable Python pipeline
   in `tools/` (`bnrtool.py` + `rom_banner_layout.py`); full-bleed screenshot
   icon with logo overlay on top, enlarged detail-window preview. Wired into
   `filelist.h` + `OpeningBNR.cpp` ROM functions. **Not yet hardware-tested.**
5. (Later, separate feature) screenscraper.fr downloader — reuse
   `downloadfile()`/`https.c` only; `ImageDownloader` itself is GameTDB-specific
   and not reusable. Tracked out of this plan.

---

## 10. Decisions (settled)

- **Art device:** relative folders from `settings.xml` resolve against
  `saveDevice` (1 = SD, 2 = USB). `loadDevice`/`loadFolder` are ignored; ROM
  location stays our own `roms` key.
- **Default channel background / preview type:** SCREENSHOT.
- **Logo folder name:** `logos/` (sibling of the cover folder).

### Still open
- **Hand-made banner location:** `{art folder root}/banners/{title}.bnr`
  (proposed) vs. a dedicated top-level folder.

---

## 11. Finding: why GC channel animation changed after an art download

Observed: after downloading art/banners in-app, GC games switched from the
synthesized logo *fade* to a *background + logo scale-pulse*. Cause chain:

- `BannerAsync.cpp::BannerAsyncThread` (GC branch) calls
  `BNRInstance::Load(header)` **first**; only on failure does it synthesize via
  `CreateGCIcon` (the `custom_banner.bnr` fade).
- `OpeningBNR::Load` → for GC types: `if (!Settings.CacheBNRFiles) return false;`
  then `LoadCachedBNR(id)`, which reads `{Settings.BNRCachePath}{id}.bnr`
  (6-char, then 3-char fallback).
- The download populated that cache with **real animated `opening.bnr`** files,
  so `Load()` now succeeds and the loader plays each file's own `.brlan`.

**Condition, stated plainly:** `Settings.CacheBNRFiles` on **and** a matching
`<ID>.bnr` present in `Settings.BNRCachePath`. Clearing that folder or turning
off `CacheBNRFiles` restores the synthesized fade.

**Relevance to ROMs:** the `TYPE_GAME_ROM` branch in `BannerAsyncThread` goes
straight to `CreateROMIcon` and never calls `Load()`, so ROMs can't pick up a
per-game `.bnr`. Implementing the §4b hand-made override (load
`{art_path}/banners/{title}.bnr` when present, else compose) is what would let
a ROM channel have its own richer animation like the cached GC banners.

---

## 10. Animated channel icon (5-layer, implemented)

The composed ROM channel **icon** (the 128×96 tile in the banner grid, built by
`OpeningBNR::CreateROMIcon`) now plays a timed, looping animation instead of the
stock screenshot/logo crossfade. Five named layers (z-order back→front):

| Pane / texture | Source | Role |
|---|---|---|
| `P_Background` / `Background.tpl` | solid black, filled at runtime (`SetIconSolid`) | backdrop |
| `P_Title` / `Title.tpl` | `titles/<rom>.png` (sibling of `covers/`) | fills window, stage 1 |
| `P_Screenshot` / `Screenshot.tpl` | preview (`LoadROMPreviewPng`) | 1.3× pan, stages 2–3 |
| `P_Console` / `Console.tpl` | `roms.conf` `icon =` (per-system, ~32×32) | bottom half, stage 4 |
| `P_Gamelogo` / `Gamelogo.tpl` | `logos/<rom>.png` (aspect-padded) | top half, stage 4 |

Each texture is swapped by name at runtime; missing art falls back to
`gc_icon_bg.png`. The `titles/` folder is resolved as a sibling of `covers/`
exactly like `logos/` (`RomArtPaths.cpp`, `RomArtFolders::title`). The console
icon path comes from the new `icon =` key in `roms.conf` (`RomSystem::icon`).

**Timeline** (loop = 810 frames ≈ 13.5 s @60 fps; PAL50 ~20% faster):
title hold 5 s → crossfade 0.5 s → screenshot pans left 3 s (1.3×, left edge →
right edge) → crossfade 0.5 s → logo (top) + console (bottom) over black, hold
4 s → fade back to title 0.5 s.

### Tooling / regeneration

The animation lives in `rom_banner.bnr`'s icon member (`icon.brlyt` +
`icon.brlan`). Two new tools author it:

- `tools/brlan.py` — RLAN (`.brlan`) encoder + dumper; byte layout mirrors
  `source/banner/Animator.cpp`. `dump` / `selftest` subcommands.
- `tools/rom_icon_build.py` — rewrites the icon member (5 panes/materials/
  textures + the animation) and self-validates by re-parsing like `Layout::Load`.

Regenerate the shipped asset (preserves the banner member untouched):

```sh
python3 tools/bnrtool.py unpack data/binary/rom_banner.bnr /tmp/rb
python3 tools/rom_icon_build.py /tmp/rb
python3 tools/bnrtool.py repack /tmp/rb data/binary/rom_banner.bnr
```

`tools/rom_banner_layout.py`'s `rom_icon()` is superseded by `rom_icon_build.py`
for the animated icon; it still documents the detail-window `banner.brlyt`
geometry.

**Not yet verified on hardware** (no Wii session yet). The brlyt/brlan are
validated offline against the loader's own parse logic, but the on-screen result
(timing, alpha blending, scissor clipping of the 1.3× screenshot) needs a Wii.
