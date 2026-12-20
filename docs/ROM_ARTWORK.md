# ROM artwork & channel banners — implementation plan

Status: **phases 1–2 implemented** (resolver + cover lookup, §9.1; banner
composition + BannerAsync hook + fallback reverted, §9.2). Phases 3–5 not
started.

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

## 6. New asset: `rom_banner.bnr` template

- Reuse `data/binary/custom_banner.bnr` to start (prove the pipeline), then
  author a nicer ROM-specific layout (`data/binary/rom_banner.bnr`) — full
  screenshot background + logo overlay + title text.
- Wire it into the embedded resource list exactly like the existing one:
  generated header + an entry in `source/themes/filelist.h` (see the
  `custom_banner.bnr` / `gc_icon_bg.png` entries).
- Authoring the brlyt/brlan is the only "new art" cost; everything else is code.

---

## 7. Settings: preview image type

Mirror the emulators' *Settings → Menu → Preview Image*. Add
`Settings.RomImageType` (enum: COVER / SCREENSHOT / ARTWORK; default
SCREENSHOT for the channel look) in `CSettings`, persisted in the config, with
a toggle in the GUI settings menu. Both §4a and §4b read it.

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
3. **Preview-type setting** (§7) + logo overlay polish.
4. **Dedicated `rom_banner.bnr`** template (§6).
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
