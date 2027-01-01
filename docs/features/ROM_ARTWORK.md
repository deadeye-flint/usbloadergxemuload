# ROM artwork: covers, channel icons & detail banners

How ROM entries get Wii-channel artwork — the animated grid **icon**, the detail
**banner** window, and the cover-style views. This is the reference for editing those.

- Format/engine mechanics (brlyt, brlan, the Wii font, widescreen) live in
  [../wii/BANNERS.md](../wii/BANNERS.md); texture traps (pow2 wrap, I8 alpha,
  GX_NEAR, UV quad, TPL) in [../wii/GRAPHICS.md](../wii/GRAPHICS.md).
- The authoring/build pipeline (`tools/*.py`, `assets-src/`, preview) is in
  [../DEV_TOOLS.md](../DEV_TOOLS.md).
- Game IDs / sidecar metadata: [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md).
- The on-SD cache of composed results: [ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md).

Status: implemented. Icon/banner composition is validated offline and largely
confirmed on hardware; remaining open items are in §9.

---

## 1. Composition model

ROMs (like GameCube discs) have no Wii `opening.bnr`, so the loader **synthesizes**
one at runtime from a template `.bnr` + loose PNGs, then renders it through the normal
banner path (`GuiBannerGrid` needs no ROM-specific code).

- **`source/banner/RomBannerCompose.cpp`** owns ROM composition. `CreateROMIcon` and
  `CreateROMBanner` are declared as `OpeningBNR` members (`OpeningBNR.hpp`, mirroring
  `CreateGCIcon`) but **defined here**, so `OpeningBNR.cpp` stays the stock banner
  loader. Call sites are unchanged: `BNRInstance::Instance()->CreateROM*`.
- Each loads a template `.bnr` via `CustomBanner::LoadIcon`/`LoadBanner` (a real brlyt
  layout + brlan animation with **named** panes/textures), then swaps images/text into
  those names (`SetIconPngImage*`, `SetIconTexture`, `SetBannerPngImage`,
  `SetBannerText`, `SetBannerPaneVisible`), and exposes `getIcon()`/`getBanner()`.
- `source/banner/BannerAsync.cpp` routes `TYPE_GAME_ROM` straight to `CreateROMIcon`.
  It never calls `OpeningBNR::Load()`, so ROMs **can't** pick up a cached per-game
  `.bnr` the way GC games do (§9). (The ROM banner *cache* in
  [ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md) is a different, replay-log mechanism.)

**Two surfaces, two builders:** the grid **icon** (128×96 tile) = `CreateROMIcon`; the
detail **banner** window (~608×456) = `CreateROMBanner`. They use different members of
the same `.bnr` (`icon` vs `banner`) and are edited independently.

**Templates** (`data/binary/`): `rom_banner.bnr` (base) + `rom_banner_tv.bnr` /
`rom_banner_dmg.bnr` (effect families, §5). `CreateROMIcon` picks the template by the
system's `effect` field; all variants share pane names, so only the template choice
differs. `CreateROMBanner` uses the matching template for its effect layers.

Cover-style views (grid / Cover Flow / list / main-menu preview) are **separate** —
`source/GUI/LoadCoverImage.cpp` (ROM branch) looks up the box cover directly, no banner
composition (§7).

---

## 2. Image sources & folder resolution

Per-ROM art lives in the GX emulators' **own** folders, keyed by the ROM **filename**
without extension (e.g. `Excitebike.nes` → `Excitebike.png`), obtained via
`RomArtName(header->path)`. **Key off the filename, not `header->title`:** the title
may carry a prettier sidecar `<title>`, but ArtFetcher GX names every PNG after the
filename, so lookups must match the filename. The same `RomArtName` key is used by both
the icon/banner and the cover view.

| Folder | Content | Used for |
|---|---|---|
| `covers/<name>.png` | box cover | cover views (only source); detail-banner cover pane (1st choice) |
| `screenshots/<name>.png` | in-game shot | icon + banner screenshot layer |
| `logos/<name>.png` | transparent game logo | icon logo layer; detail-banner cover fallback (3rd) |
| `titles/<name>.png` | title screen | icon title layer; detail-banner cover fallback (2nd) |
| `artwork/<name>.png` | key art | **currently unused** (still resolved/logged; was the old artwork-first source) |

Each layer reads **one** folder — there is no cross-folder cascade for a single pane
(the old user-configurable `RomImageType` setting was removed, §8). Fallbacks are a
pane's own folder → a named sibling folder → a baked default or text.

Plus a **per-system icon** (not per-ROM): the system's `icon` field, shown as the
detail-banner badge (§4). It is either a **built-in** PNG baked into the app at
`data/images/icon_system/<icon>.png` (matched case-insensitively via `Resources`), or a
**custom** PNG on SD/USB when `icon` holds a path (`RomIconIsCustom()`).

**Folder cache — `source/settings/RomArtPaths.cpp`.** `GetRomArtFolders(sys)` returns a
cached `RomArtFolders {cover, screenshot, artwork, logo, title}` per system. The cover/
screenshot/logo/title folders come straight from the system's stored absolute paths in
`roms.xml`; only `artwork` is derived (a sibling of the cover folder), and `title`
falls back to that same cover-sibling rule when its stored path is empty (configs
predating the configurable `<titles>` element). Those
stored paths are auto-filled once at config generation from each emulator's
`settings.xml` (resolved against the emulator's `saveDevice` — see
[ROM_LAUNCHER.md](ROM_LAUNCHER.md) §2/§5). `ClearRomArtCache()` is called at startup
before `RomConfig.Load`.

---

## 3. The channel icon (`CreateROMIcon`)

Four image layers + a fallback-text pane on an animated 128×96 tile. The console/system
badge was **removed** from the icon (it looked wrong on grid tiles) and now lives on the
detail banner (§4).

| Pane / texture | Source | Fallback | Geometry |
|---|---|---|---|
| `P_Background` / `Background.tpl` | solid black (`SetIconSolid`, 4×4 RGBA8) | — | 128×96 |
| `P_Title` / `Title.tpl` | `titles/<name>.png` | screenshot → `channel_rom_default_screen.png` | cover-crop to pane aspect |
| `P_Screenshot` / `Screenshot.tpl` | `screenshots/<name>.png` | `channel_rom_default_screen.png` | cover-crop to pane aspect |
| `P_Gamelogo` / `Gamelogo.tpl` | `logos/<name>.png` (aspect-padded) | **`T_Gamelogo` text** = game name | ~90% window, centred; pop-in scale |

**Fallback text** `T_Gamelogo` is a `txt1` twin of `P_Gamelogo`, rendered with the Wii
system font. `CreateROMIcon` shows exactly one of the pair (`SetIconPaneVisible`) and
sets the string (`SetIconText`); the text pane shares its twin's alpha animation so it
crossfades identically. (The text material's reg0 must be black — see the Textbox trap
in [../wii/BANNERS.md](../wii/BANNERS.md) §4.)

**Animation timeline** (loop = **900 frames** ≈ 15 s @60 fps; PAL50 ~20% faster). Alpha
via `RLVC 0x10`; logo pop scale via `RLPA`:

| Frames | Stage |
|---|---|
| 0–240 | Title full-screen, α255; screenshot/logo α0 |
| 240–270 | crossfade Title → Screenshot |
| 270–690 | Screenshot fills window (no zoom/pan), ~7 s |
| 570–630 | Game logo pops in over the screenshot: α0→255, scale 0.6→1.11(=100% window)→1.0(90%) |
| 690–720 | Screenshot fades to black; logo holds |
| 720–840 | Logo over black, hold ~2 s |
| 840–900 | Logo pops back out (time-reverse of the pop-in) as Title fades back in; loop |

Change the animation by editing `tools/rom_icon_build.py` (timeline constants / `GEO`);
see [../DEV_TOOLS.md](../DEV_TOOLS.md).

---

## 4. The detail banner (`CreateROMBanner`)

Opened when a ROM is clicked (routed to `BannerWindow`; `GameWindow::BootGame`
short-circuits to `BootROM` — see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §5). A clean,
built-from-scratch 608×456 layout (not the stock HBC `HBPic` template), authored by
`tools/rom_banner_layout.py compose` and filled by `CreateROMBanner`. Panes
(back→front):

| Pane / texture | Source | Fallback | Notes |
|---|---|---|---|
| `P_Screenshot` | `screenshots/<name>.png` (native-res crop) | `channel_rom_default_screen.png` | full canvas; pans up in the intro |
| `P_Cover` | `covers/<name>.png` → `titles/` → `logos/` (aspect-fit, first that exists) | **`P_CoverText`** = game name | slides in from the left |
| `P_Studio` | `data/images/logo_studio/<publisher>.png` (baked) | **`P_StudioText`** = publisher | spaces→`_`, case-insensitive, first-word retry; left/top-anchored |
| `P_EmuLogo` | emulator `icon.png` from the app dir | hidden | which emulator launches it |
| `P_Players` (+ `P_PlayersBG`) | `wiimote{1-4}.png` if player count known | hidden | from the sidecar `<input players>` |
| `P_Rating` (+ `P_RateLabel`, `P_RateLabelBg`) | `pegi_*.png` + board label | hidden | PEGI→USK→ESRB priority |
| `P_SystemIcon` (+ `P_SystemIconBG`) | the system's `icon` (§2) | hidden | per-system badge on a 40%-black backing |

The screenshot and cover layers read their own folders only. Publisher/players/rating
come from the per-ROM sidecar ([ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md)); the
rating always resolves to a `pegi_*.png` with the board named in the label (GameTDB
models neither USK nor priority).

**Animation** (`banner_Start.brlan`, key-set 0, no loop → holds last value): the
screenshot pans up over ~5 s; the cover slides in from the left with a slight overshoot
over ~1 s; the studio logo fades in after the cover settles. Effect variants add their
overlay panes between the content and the rating UI (§5).

Edit geometry/alpha/z-order in `rom_banner_layout.py` `_clean_banner_brlyt()`; see
[../DEV_TOOLS.md](../DEV_TOOLS.md).

---

## 5. Effect families (per-system icon/banner looks)

Per-system **effect families** give different consoles different channel-icon looks.
Each family is a separate template `.bnr`; the base sequence is unchanged, with the
effect layers inserted **between** the screenshot/title and the logo (icon) or between
the content and the rating UI (banner).

**Selection:** the system's `effect` field → `CreateROMIcon`/`CreateROMBanner` map it
to a template (`tv` → `rom_banner_tv.bnr`, `dmg` → `rom_banner_dmg.bnr`, else base)
and **fall back to the base** if the named variant isn't embedded in the build. Pane
names are shared, so the C++ fill code is identical across variants.

**Baked, not runtime-filled.** Effect art is generic to the whole family, so it is
**baked into the `.bnr` as real TPLs** (`tools/png2tpl.py`), unlike the per-ROM layers.
Source PNGs live in `assets-src/tvfx/` and `assets-src/dotfx/` (versioned, *not*
embedded via `filelist.sh`). So each `rom_banner_<x>.bnr` is self-contained.

**TV variant** — three layers: `P_Effect` (TV static, RLTP flip-book, I8 intensity-as-
alpha), `P_Gradient` (soft shade, RLTS vertical scroll, RGBA8 + `GX_REPEAT`),
`P_Vignette` (static dark-edge, RGBA8 + `GX_CLAMP`).

**Dot-matrix (`dmg`) variant** — `P_Grid` (LCD grid overlay, RGBA8, CLAMP) +
`P_Shimmer` (iridescent sheen band, RGBA8, `GX_REPEAT`, RLTS vertical ping-pong).

**⚠ Two texture traps bit every effect** (both now fixed) and must be respected when
authoring new effect art: `GX_REPEAT` wrap needs **power-of-two** dimensions, and `I8`
replicates intensity into alpha. Both are detailed in
[../wii/GRAPHICS.md](../wii/GRAPHICS.md) §1–2 — read them before adding a family. Tool
constants (`EFFECT_ALPHA`, `NOISE_STEP`, `GRADIENT_SCROLL`, `GRID_ALPHA`,
`SHIMMER_ALPHA`, `SHIMMER_AMP`, …) and the full build/preview recipe are in
[../DEV_TOOLS.md](../DEV_TOOLS.md).

A new family = a new variant in `rom_icon_build.py`, a new `rom_banner_<x>.bnr`, and one
more branch in the `effect`→template mapping in `RomBannerCompose.cpp`.

---

## 6. Widescreen (16:9)

ROM icons/banners are authored 4:3 and would stretch in 16:9 unless flagged. The fix
(hardware-confirmed) uses `FLAG_WIDESCREEN` semantics from
[../wii/BANNERS.md](../wii/BANNERS.md) §5:

- **Every UI element carries `FLAG_WIDESCREEN`** (via `widescreen=` in the tooling):
  cover, studio, emu-logo, players, rating, system-icon, their text twins and backings,
  and the gamelogo. In 16:9 the 0.82 squeeze + the display's anamorphic stretch restore
  roughly 4:3 proportions for small centred badges.
- **Full-bleed screenshot/title are authored 16:9** (icon panes 170×96, banner
  screenshot 811×456), centred and flagged, and **cropped to the pane aspect** at
  runtime (`GetIconPaneSize`/`GetBannerPaneSize` in `RomBannerCompose.cpp`) → a 16:9
  crop in **every** mode, with no `Settings.widescreen` branch. This is deliberately
  **mode-independent** so the composed result is cacheable (a `Settings.widescreen`-
  conditional crop would poison the cache — see [ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md)).
  In 16:9 the flag+stretch fill the aperture; in 4:3 the wide pane overflows and the
  tile/window scissor centre-crops to 4:3.
- **The rating/players/system-icon cluster is a widescreen *group* pane**
  (`N_RateGroup`, a null `pan1` carrying the flag; children unflagged). `Pane::Render`
  scales the whole subtree once about the group's pivot, so inter-badge spacing is
  identical in 4:3 and 16:9. Per-pane flagging of a cluster drifts the gaps.
- **Grid exception (dmg `P_Grid`):** flagged *and* widened (608→832) with UV scaled to
  match, so its cells stay native-sized after the 0.82 squeeze and still cover the
  stretched screen.
- **Effects stay unflagged** (noise/gradient/vignette/shimmer — fine to stretch).

---

## 7. Cover-style views (`LoadCoverImage`)

A ROM branch at the **top** of `LoadCoverImage()` returns early for `TYPE_GAME_ROM` (the
GameTDB-ID lookup can't match a synthetic ROM id). Lookup order:

1. the emulator's **box cover** folder for the ROM **filename** (`RomArtName`, §2) —
   cover views always use the cover folder (no art-type setting) — **normalised**
   (see below) before it is returned;
2. generic `nocover.png` / `nocoverFlat.png`, same as Wii/GC (the 3D box view
   substitutes `nocoverFull.png`).

ROMs deliberately have **no per-system cover fallback** — the channel-icon view has its
own dedicated `channel_rom_default_screen.png`. All views (list, grid, carousel, banner
grid, detail) render through `LoadCoverImage`, so covers appear everywhere; names show
because `GameTitles.GetTitle` falls back to `header->title`.

**Cover normalisation + per-system overlay (`LoadComposedRomCover`).** ROM box art comes
in wildly different per-system/per-game resolutions and aspects, so raw it looks ragged
in the grid. The ROM branch doesn't return the cover PNG directly — it runs it through
`LoadComposedRomCover`, which (with `gd`):

- **centre-crops + scales** the source to the standard Wii flat-cover size
  **160×224** (`ROM_COVER_W`/`ROM_COVER_H`, object-fit: cover — same crop math as
  `LoadTextureFromPngCropped` in §8), so every cover is the same size/aspect;
- **composites a per-system overlay** on top, selected by the system's **`overlay`**
  field (like `icon`, §2 — user-set in ROM Settings → "Cover Overlay", persisted in
  `roms.xml`). The field is either a **built-in** id baked in as
  `data/images/cover_overlay/ovl_<id>.png` (`snes` → `ovl_snes.png`, looked up
  case-insensitively via `Resources::GetFile`) or a **custom** file path on SD/USB
  (`RomOverlayIsCustom`, mirroring `RomIconIsCustom`); empty = no overlay. A missing
  built-in/custom file → plain normalised cover. The menu cycles "(none)" + the
  built-in overlays (`kBuiltinOverlays`, keep in sync with the folder) + a Custom file
  picker; `GenerateDefaults` seeds `overlay` to the system name so fresh configs pick up
  any baked overlay automatically. **Why the `ovl_` prefix on the baked files:** the
  baked-resource namespace is flat *and* the devkitPPC data→object step derives a C
  symbol from the basename, so a bare `snes.png` would collide with `icon_system/snes.png`
  (§2) at link time and in `Resources`. New built-in overlays live in
  `data/images/cover_overlay/` and are wired into the build by `filelist.sh` + the `DATA`
  list in the `Makefile` (a rebuild is needed to add one; custom overlays need no rebuild).

**Cache.** The composed result is written to SD as a plain PNG at
`{RomBNRCachePath}<id>.cv<REV>.png` (`<id>` = the ROM's CRC-derived 6-char `header->id`,
§2), reusing the ROM-banner cache folder/toggle (`Settings.CacheRomBNRFiles`) and its
"Clear ROM Banner Cache" action ([ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md)). A hit
requires the cache file to exist and be **no older than** the source cover (an mtime
compare, so replacing the cover PNG rebuilds it); `ROM_COVER_REV` in the filename
invalidates every composed cover after a composition-logic or overlay change. Unlike the
banner cache this is just a PNG reloaded through `GuiImageData` — no replay log — because
a cover is a single image with no animation to replay.

---

## 8. Runtime image-setting API (`source/banner/CustomBanner.cpp`)

- `SetIconPngImage(tex,png,size)` / `SetBannerPngImage(...)` — decode PNG → GX RGBA8,
  **stretch** to the pane. `SetIconTexture(tex,data,w,h,fmt)` takes GX-tiled data
  directly (used by `SetIconSolid`).
- `SetIconPngImageAspect(...)` / `LoadTextureFromPngPadded` — letterbox/pillarbox
  ("contain"); logos keep proportions. A `topLeft` arg anchors the fitted image at
  (0,0) instead of centring (used for the studio logo).
- `SetIconPngImageCropped(...)` / `LoadTextureFromPngCropped` — centre-crop to the pane
  aspect ("cover", like CSS `object-fit: cover`); used for screenshot/title so wide
  (GBA) or tall art fills the tile with no distortion. `CreateROMIcon` reads the live
  pane aspect, so resizing a pane in the tool auto-updates the crop target.
- `SetBannerPngImageCroppedNative` — native-resolution crop for the detail screenshot
  (crisp under `GX_NEAR`).
- `SetBannerText`/`SetBannerPaneVisible` (banner member); `SetIconText`/
  `SetIconPaneVisible` (icon member).
- `SetNearestFilter(bool)` — opt-in `GX_NEAR` for injected textures (ROM banners set
  it; non-ROM banners stay `GX_LINEAR`). See [../wii/GRAPHICS.md](../wii/GRAPHICS.md) §3.

**No user art-type setting.** Each surface has a fixed source + fallback chain (§1–4).
The former `RomImageType` setting (and its Banner-Settings "ROM Preview Image" row,
`LoadROMPreviewPng`, and the `ROM_IMAGE_*` enum) were **removed** — the effect was
unclear and a fixed per-pane layout is more predictable.

---

## 9. Gotchas & open items

- **Fallback text is a twin pane, and it had a subtle history** (now resolved,
  hardware-confirmed): it was invisible first because of a **dangling `text_list`**
  across `Banner::swap` (the swapped-in Textboxes pointed at strings owned by a deleted
  temp banner — fixed by moving `text_list` ownership into `Banner` and swapping it),
  and separately because of the **white-reg0 material trap**
  ([../wii/BANNERS.md](../wii/BANNERS.md) §4). With both fixed, `T_Gamelogo` renders
  centred. Durable rules: keep icon pane/texture **names** in sync between
  `CreateROMIcon` and `rom_icon_build.py` (they are the contract); clone text panes from
  a black-reg0 material; tune text position via the pane **translate**, not
  origin/alignment.
- **GC cache vs ROMs.** GC games with a cached `{BNRCachePath}{id}.bnr` play that file's
  own brlan via `OpeningBNR::Load`; the ROM path never calls `Load()`, so ROMs always
  compose. A future **hand-made per-ROM `.bnr` override** (load `{art}/banners/
  {name}.bnr` if present, else compose) would give bespoke animation — see
  [../ideas/BACKLOG.md](../ideas/BACKLOG.md).
- **Texture traps** when editing effect/full-bleed art: pow2 REPEAT wrap and I8→alpha —
  [../wii/GRAPHICS.md](../wii/GRAPHICS.md) §1–2. A host preview can hide both.
- **Not everything is hardware-exhaustive.** The flagged UI elements are confirmed in
  16:9 on real hardware; still to dial on a TV: the 0.82-vs-0.75 widescreen fudge, and
  the exact **vertical alignment of the rating/studio row with the favourite-star row**
  (the stars are in a separate 1:1 projection, so canvas↔screen isn't a clean matrix —
  the group's `T.y` and the studio `ty` are the hardware knobs).
- **Logo alpha padding** assumes `gdImageCopy` preserves per-pixel alpha (true for
  truecolor PNGs); a palette PNG with transparency may show an opaque box — fix with
  `gdImagePaletteToTrueColor` after decode in `LoadTextureFromPngPadded`.
