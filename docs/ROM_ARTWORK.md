# ROM artwork & channel banners — reference

How ROM entries get Wii-channel artwork: the animated grid **icon**, the detail
**banner** window, and the cover-style views. This is the reference for editing
those — read it instead of re-deriving from the code.

Status: implemented. The **icon animation is validated offline only** (no Wii
session yet) — see §9.

---

## 1. How it works (composition model)

ROMs and GameCube discs have no Wii `opening.bnr`, so the loader *synthesizes*
one at runtime from a template `.bnr` + loose PNGs, then renders it through the
normal banner path (`GuiBannerGrid` needs no ROM-specific code).

- `source/banner/OpeningBNR.cpp`
  - `CreateGCIcon` / `CreateGCBanner` → template `custom_banner.bnr` (GC; **do
    not touch when editing ROM art**).
  - `CreateROMIcon` / `CreateROMBanner` → template `rom_banner.bnr` (ROMs).
- Each loads the template via `CustomBanner::LoadIcon` / `LoadBanner` (brings a
  real brlyt layout + brlan animation with **named** panes/textures), then swaps
  images/text into those names: `SetIconPngImage`, `SetIconPngImageAspect`,
  `SetIconTexture`, `SetBannerPngImage`, `SetBannerText`, `SetBannerPaneVisible`.
  The result exposes `getIcon()` / `getBanner()`.
- `source/banner/BannerAsync.cpp::BannerAsyncThread` routes `TYPE_GAME_ROM`
  straight to `CreateROMIcon` (it never calls `Load()`, so ROMs can't pick up a
  cached per-game `.bnr` — cf. §9 GC-cache note).

**Two surfaces, two builders:** the grid **icon** (128×96 tile) =
`CreateROMIcon`; the detail **banner** window = `CreateROMBanner`. They use
different members of the same `.bnr` (`icon` vs `banner`) and are edited
independently.

Cover-style views (grid / Cover Flow / list / main-menu preview) are separate:
`source/GUI/LoadCoverImage.cpp` (ROM branch) looks up the preview PNG directly
(no banner composition).

---

## 2. Image sources

Per-ROM art lives in the GX emulators' own folders, keyed by the ROM **filename**
without extension (e.g. `Excitebike.nes` → `Excitebike.png`), obtained via
`RomArtName(header->path)`. Note this is the *filename*, not `header->title`: the
title may carry a prettier sidecar `<title>`, but ArtFetcher GX names every PNG
after the filename, so lookups must key off the filename to match (commit
`af3092d5`).

| Folder | Content | Used for |
|--------|---------|----------|
| `covers/<title>.png` | box cover | cover views (only source); detail-banner cover pane (1st choice) |
| `screenshots/<title>.png` | in-game shot | icon + banner screenshot layer |
| `artwork/<title>.png` | key art | **currently unused** — still resolved/logged (`RomArtPaths.cpp`) but no display code reads it (was the old artwork-first banner source) |
| `logos/<title>.png` | transparent game logo / "wheel" | icon logo layer; detail-banner cover fallback (3rd) |
| `titles/<title>.png` | title screen | icon title layer; detail-banner cover fallback (2nd) |

Each layer reads **one** folder — there is no cross-folder cascade for a single
pane. Fallbacks are between a pane's own folder, then a sibling art folder, then a
baked default or text (see §6/§7). The removed `RomImageType` setting used to let a
pane try several folders in a user-chosen order; that is gone.

Plus a **per-system icon** (not per-ROM): a small square PNG **baked into the app**
at `data/images/icon_system/<system name>.png` (e.g. `snes.png`), keyed by the
`roms.conf` section name (`RomSystem::name`) and matched case-insensitively via
`Resources`. Shown as the detail-banner badge (`P_SystemIcon`, §7). It used to be a
badge on the channel icon loaded from an SD/USB path (the old `roms.conf` `icon`
key); both were removed.

### Folder resolution — `source/settings/RomArtPaths.cpp`

`GetRomArtFolders(sys)` returns a cached `RomArtFolders {cover, screenshot,
artwork, logo, title}` (one parse per system). Order:

1. **`{dir(dol)}/settings.xml`** (pugixml): read `coverFolder`,
   `screenshotsFolder`, `artworkFolder` (relative), made absolute against the
   device in **`saveDevice`** (`1`→`sd:`, `2`→`usb1:`). `loadDevice`/`loadFolder`
   are ignored (unstable; ROM location is the `roms` key). Note `saveDevice`
   tracks the ROM drive because the emulator welds save-device to load-device on
   autoboot — this is stable and intentional, so following it here resolves to
   where the emulator actually stored the art. See `docs/LAUNCH.md` →
   "Why `saveDevice` always follows the ROM drive".
2. else **`art_path`** (`roms.conf`) with conventional `covers/ screenshots/
   artwork/` subfolders.
3. `logo` and `title` are **not** in settings.xml → derived as siblings of the
   cover folder (`.../logos/`, `.../titles/`).

### `roms.conf` keys (`source/settings/CRomConfig.cpp`, `RomSystem`)

`dol`, `roms` (required); `art_path`, `effect` (optional). The system icon is no
longer a roms.conf key — it's baked per section name (see §2). See
`docs/roms.conf.example`.

**`effect` = channel-icon effect family** (per system). `CreateROMIcon` picks the
icon template `.bnr` by this key: `tv` → `rom_banner_tv.bnr` (CRT look), `dmg` →
`rom_banner_dmg.bnr` (dot-matrix/LCD grid), anything else/empty → the base
`rom_banner.bnr`. It falls back to the base if the named
variant isn't embedded in the build (`Resources::GetFileSize(variant) == 0`). All
variants share the same pane names, so only the template choice differs. The
detail banner (`CreateROMBanner`) always uses the base `.bnr` (the banner member
is identical across variants — only the icon member differs). See §10.

---

## 3. The `.bnr` toolchain (`tools/`)

The `.bnr` is a Wii `opening.bnr`: `[IMET] + outer U8 { /meta/{banner,icon,
sound}.bin }`; each `*.bin` = `IMD5 + [LZ77] + inner U8 { /arc/{blyt,anim,timg} }`.
Loader shortcut (`source/utils/U8Archive.cpp`): it **ignores IMET** (`FindU8Tag`
finds the U8 magic) and **raw-copies** uncompressed members — so we need an LZ77
*decompressor* but no compressor, and repack stores inner archives uncompressed.

| Tool | Purpose |
|------|---------|
| `bnrtool.py unpack/repack` | `.bnr` ↔ tree. Writes `manifest.json` listing inner files per member. |
| `rom_icon_build.py <dir>` | **Icon**: rewrites the `icon` member (4 panes/materials/textures + `icon.brlan`), updates `manifest.json`, self-validates by re-parsing like `Layout::Load`. Owns the animated icon. |
| `rom_banner_layout.py` | **Banner**: `compose <dir> [variant]` strips the stock pane tree and builds the clean detail-banner layout (`_clean_banner_brlyt` — edit pane geometry/alpha/z-order there). `dump` prints geometry. The legacy `<src> <dst>` form (`rom_banner()`/`rom_icon()`, `set_geo`/`reorder`) is superseded by `compose` + `rom_icon_build.py`. |
| `brlan.py dump/selftest` | RLAN (`.brlan`) encoder + dumper (used by `rom_icon_build.py`). Byte layout mirrors `Animator.cpp`; round-trips stock brlans byte-exact. Supports RLTP + its palette-name table (for the flip-book, §10). |
| `bnr_preview.py <in.bnr>` | **Offline preview**: standalone HTML replaying the icon animation on a canvas (timing/geometry/crossfades/pop, RLTP flip-book, RLTS scroll). Decodes baked TPLs from the `.bnr`; output defaults to `$TMPDIR`. See below. |
| `png2tpl.py` | PNG → GX TPL encoder (I8 / RGBA8). Used by `rom_icon_build.py` to **bake** generic effect art into the `.bnr` (§10). Has a round-trip self-test. |
| `gen_tv_noise.py` | Generates the logo-free TV-static frames into `assets-src/tvfx` (§10). Deterministic. |
| `gen_shimmer.py` | Generates the rainbow sheen-band texture into `assets-src/dotfx/shimmer.png` for the dmg effect (§10). Deterministic. |

**Regenerate the shipped `data/binary/rom_banner.bnr`.** Always build from the
**stock template `custom_banner.bnr`**, not from the already-composed
`rom_banner.bnr`: `compose` strips the stock HBC pane tree (`HBPic`, etc.) and
rebuilds the clean layout, so it is **not idempotent** — re-composing an
already-composed banner fails with `KeyError: 'HBPic'`. Both members are rebuilt:
`rom_icon_build.py` (icon) then `rom_banner_layout.py compose` (banner).

```sh
python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/rb
python3 tools/rom_icon_build.py /tmp/rb            # icon member (timeline/geometry/font)
python3 tools/rom_banner_layout.py compose /tmp/rb # banner member (clean layout)
python3 tools/bnrtool.py repack /tmp/rb data/binary/rom_banner.bnr
```

The pipeline is deterministic: with the tools unchanged it reproduces the shipped
`.bnr` byte-for-byte, so a diff after a source edit shows exactly your change.

To change the **animation**, edit `build_anim()`/timeline constants in
`rom_icon_build.py`. To change **icon geometry**, edit `GEO`/`PANES` there (icon
fallback-text font = `TEXT_FONTSIZE`). To change the **detail banner** (geometry,
pane alpha, z-order), edit `_clean_banner_brlyt()` in `rom_banner_layout.py`.
`rom_banner.bnr` is embedded via `filelist.h` (auto-regenerated by `filelist.sh`
each build).

### Previewing the icon animation offline (`bnr_preview.py`)

```sh
python3 tools/bnr_preview.py data/binary/rom_banner.bnr   # -> data/binary/rom_banner.preview.html
```

Extracts the `icon` member's `icon.brlyt` geometry + `icon.brlan` timeline and
emits a self-contained HTML page (no server/deps) that replays the animation on
a `<canvas>`. It reproduces the loader's own hermite interpolation
(`Animator.cpp::HermiteKeyHandler::GetFrame`) so timing matches hardware (NTSC
60fps, with a PAL50 toggle ≈20% faster), and honours each layer's fit mode —
`SetIconPngImage` layers (Title/Screenshot/Background) stretch-fill, while
`SetIconPngImageAspect` layers (Gamelogo/Console) letterbox. Controls: play/scrub
with keyframe markers, region, zoom, per-layer show/hide, and drag-a-PNG onto a
layer to preview real art; dropped images and hidden-layer state persist in
`localStorage` (scoped per `.bnr`).

**What it does not do:** decode the *placeholder* per-ROM TPLs (real art is swapped
in at runtime — hence the drag-in; baked effect TPLs §10 **are** decoded), verify
fonts / on-device text positioning, or the per-tile scissor clip. Those need a Wii.

---

## 4. brlyt reference (layout)

Big-endian. Header 16B: `RLYT`, `0xFEFF0008`, filesize, header_len(u16),
section_count(u16). Then sections `{magic(4), size(4)}`-prefixed. `rom_icon_build`
and `rom_banner_layout` recompute filesize + section_count on write.

**Pane header** (offsets from the 8-byte section header):
`flags@8` (bit0 visible), `origin@9` (4 = centre), `alpha@10`, `name@12 [0x10]`,
`translate@36 (3×f32)`, `scale@60 (2×f32)`, `width@68`, `height@72`; header ends
`0x4C`. **pic1 extra:** vtx colours `@0x4C [16]`, **material index** u16 `@0x5C`,
numUV `@0x5E`, UV coords follow.

**Material** (96B here): `Header` 64B = `name@0 [20]`, color_regs@20, color_
constants@44, flags u32@60; then `TextureMap@64` → **tex_index** u16@64 (index
into the texture list), `TextureSrt@68 (20B)`, `TexCoordGen@88`, `ChannelControl
@92`. pic1 → material by **index**; material → texture by **index**; code swaps
textures by **name**.

**Texture / material lists** (`txl1`/`mat1`): `LytItemList {num u16,
offset_to_first u16}` then name/offset tables measured from just past it.

**Conventions:** origin 4 = centre; `T` = pane-centre offset from parent centre;
**+x right, +y UP**; **z-order = section order** (later = on top). Canvas: icon
**128×96**, banner **~608×456**. The grid **scissors each tile**, so any icon
content that overflows the tile (e.g. the logo's pop overshoot to 100% window) is
clipped cleanly.

---

## 5. brlan reference (animation) — `source/banner/Animator.cpp`

Header 16B: `RLAN`, `0xFEFF`, `0x0008`, filesize, offset(0x10), section_count(1).
One `pai1` section: header 20B `{magic, size, frame_count u16, loop u8, pad,
file_count u16, animator_count u16, entry_offset u32}`, then animator-offset
table @entry_offset. Per **animator** (pane or material): `name[20], tag_count
u8, is_material u8, apad u16` + tag-offset table. Per **tag** (one animation
type): `anim_type(fourcc), channel_count u8, pad[3]` + channel-offset table. Per
**channel**: `KeyFrame_Header {index u8, target u8, data_type u8, pad, key_count
u16, pad, offset u32}` then keys (data immediately follows the 12B header):
hermite (`data_type 2`) = `frame,value,slope` ×f32; step (`1`) =
`frame f32, d1 u8, d2 u8, pad`.

**Animation levers** (what to key for a given motion):

| Type | target | Effect | data |
|------|--------|--------|------|
| `RLPA` (pane) | `0..9` = tx,ty,tz,rx,ry,rz,sx,sy,w,h | translate/rotate/scale/size | hermite |
| `RLVC` (pane) | `0x10` | pane **alpha** (fade / crossfade) | hermite, value 0–255 |
| `RLVI` (pane) | — | visibility toggle | step, `d2` = visible |
| `RLTS` (material) | `0..4` = tx,ty,rot,sx,sy | texture scroll/scale | hermite |
| `RLTP` (material) | texmap index | **texture-pattern** flip-book: `d2` indexes the brlan's palette-name list → that texture (`Material::Apply`) | step |

**Loop:** `icon.brlan` is loaded as the **loop** animation into key-set 1 (loop
`0..frame_count`); an optional `icon_Start.brlan`/`icon_In.brlan` loads into
key-set 0 as a one-shot intro. `Layout::AdvanceFrame` wraps at `frame_count`.
Alpha drives crossfades directly (each pic1 renders at its own `header->alpha`).

---

## 6. The channel icon (`CreateROMIcon` + `rom_icon_build.py`)

Five image layers + two fallback-text panes. Image geometry lives in `GEO`,
text geometry in `TEXT_GEO` (`rom_icon_build.py`). The C++ fills each by name and
picks image-or-fallback per layer:

| Pane / texture | Source (code) | Fallback | Geometry |
|---|---|---|---|
| `P_Background` / `Background.tpl` | solid black, `SetIconSolid` (runtime 4×4 RGBA8) | — | 128×96 |
| `P_Title` / `Title.tpl` | `titles/<title>.png` | screenshot → `channel_rom_default_screen.png` | 128×96, cover-crop |
| `P_Screenshot` / `Screenshot.tpl` | `screenshots/<title>.png` (`LoadRomArtPng`) | `channel_rom_default_screen.png` | 128×96, cover-crop (no distortion) |
| `P_Gamelogo` / `Gamelogo.tpl` | `logos/<title>.png` (aspect-padded) | **`T_Gamelogo` text** = game name | 115×86 (90% window) centred; pop-in scale (brlan) |

The system/console badge was **removed** from the channel icon; the per-system
icon (baked `data/images/icon_system/<name>.png`) now lives on the detail banner
(§7, `P_SystemIcon`).

**Fallback text pane** `T_Gamelogo` (`txt1`, cloned from the banner member) sits
over its image twin and renders with the **Wii system font** (`fnl1` →
`wbf1.brfna`, bound by `Layout::Load`; available in banner-grid mode).
`CreateROMIcon` shows exactly one of the pair via `SetIconPaneVisible` and sets
the string via `SetIconText`. The text pane shares its twin's alpha animation, so
the fallback crossfades identically (`Textbox::Draw` applies the pane alpha). The
text material is a `texmap=0` colour material (mat index = number of image panes);
`fnl1` + the `txt1` pane are added by `rom_icon_build.py` (which lifts the
`txt1`/material templates from the banner member).

**Animation timeline** (loop = **900 frames** ≈ 15 s @60 fps; PAL50 ~20%
faster). Alpha via `RLVC 0x10`; logo pop scale via `RLPA`:

| Frames | Stage |
|--------|-------|
| 0–240 | Title full-screen, α255; screenshot/logo α0 |
| 240–270 | Crossfade Title → Screenshot |
| 270–690 | Screenshot α255, fills window (no zoom/pan) — 7 s |
| 570–630 | Game logo pops in **over** the screenshot: α0→255 + scale 0.6→1.11 (100% window)→1.0 (90%) |
| 690–720 | Screenshot fades to black; logo holds |
| 720–840 | Logo over black, hold (2 s) |
| 840–900 | Logo pops back **out** (reverse of the pop-in: scale 1.0→1.11→0.6, α→0) as the Title fades back in; loop |

The logo's pop-out is the exact time-reverse of its pop-in. The fallback text twin
(`T_Gamelogo`) shares its image twin's alpha only — the logo's pop scale is not
applied to it (scaling system-font text reads poorly). Pop scale: base pane is 90%
of the window, so scale `1/0.9 ≈ 1.11` reaches 100% of the window at the overshoot peak.

---

## 7. The detail banner (`CreateROMBanner` + `rom_banner_layout.py`)

Opened when a ROM is clicked (HOOKS.md §5: `OpenClickedGame` → `BannerWindow`;
`GameWindow::BootGame` short-circuits ROMs to `BootROM`). The banner is a **clean,
built-from-scratch layout** (not the stock HBC `HBPic` template) authored by
`rom_banner_layout.py compose` and filled by `CreateROMBanner`. Panes (dump with
`rom_banner_layout.py dump`; z-order back→front):

| Pane / texture | Source (code) | Fallback | Notes |
|---|---|---|---|
| `P_Screenshot` / `Screenshot.tpl` | `screenshots/<title>.png` (`LoadRomArtPng`) | `channel_rom_default_screen.png` | full 608×456 canvas, native cover-crop; pans up in the intro |
| `P_Cover` / `Cover.tpl` | `covers/<title>.png` → `titles/<title>.png` → `logos/<title>.png` (aspect-fit, first that exists) | **`P_CoverText` text** = game name | slides in from the left |
| `P_CoverText` (`txt1`) | game name via `SetBannerText` (wrapped by `WrapBannerTitle`) | — | hidden unless the whole cover chain is empty; twin of `P_Cover`, only one shown |
| `P_Studio` / `Studio.tpl` | `data/images/logo_studio/<publisher>.png` (baked; see `ResolveStudioPng`) | **`P_StudioText` text** = publisher name | publisher logo; spaces→`_`, case-insensitive, first-word retry |
| `P_StudioText` (`txt1`) | publisher name via `SetBannerText` (`WrapBannerTitle`) | hidden | twin of `P_Studio`, shown only when no logo matched |
| `P_EmuLogo` / `EmuLogo.tpl` | emulator `icon.png` from the app dir | hidden | which emulator launches it |
| `P_Players` / `Players.tpl` (+ `P_PlayersBG`) | `wiimote{1-4}.png` if player count known | panes hidden | from the sidecar metadata |
| `P_Rating` / `Rating.tpl` (+ `P_RateLabel`, `P_RateLabelBg`) | `pegi_*.png` + board label if rated | panes hidden | PEGI→USK→ESRB priority (see `GetRomBannerMeta`); rating group left-aligned at X=438 |
| `P_SystemIcon` / `SystemIcon.tpl` (+ `P_SystemIconBG`) | `data/images/icon_system/<system name>.png` (baked, aspect-fit) | both panes hidden | per-system badge @ `(518,262)` 64×64, on a 40%-black backing |

Effect variants (`rom_banner_tv.bnr` / `_dmg.bnr`, chosen by `roms.conf` `effect`)
add animated overlay panes (`P_Effect`/`P_Gradient`/`P_Vignette` or
`P_Grid`/`P_Shimmer`) between the content and the rating UI — see §10.

The screenshot and cover layers read **their own** folders only (no RomImageType
cascade). The cover's one cross-folder reach is the title→logo fallback above,
ending in the wrapped game-name text; `WrapBannerTitle` (`OpeningBNR.cpp`) greedily
word-wraps the name to a ~14-glyph budget for the 180px pane (cf. the icon's
`WrapIconTitle`).

---

## 8. Runtime image-setting API (`source/banner/CustomBanner.cpp`)

- `SetIconPngImage(tex, png, size)` / `SetBannerPngImage(...)` — decode PNG →
  GX RGBA8, **stretch** to the pane. `SetIconTexture(tex, data, w, h, fmt)` takes
  **GX-tiled** data directly (used by `SetIconSolid` for the black backdrop).
- `SetIconPngImageAspect(tex, png, size, aspect)` / `LoadTextureFromPngPadded` —
  letterbox/pillarbox the PNG onto a transparent canvas matching the pane aspect
  ("contain"), so logos keep their proportions instead of stretching.
- `SetIconPngImageCropped(tex, png, size, aspect)` / `LoadTextureFromPngCropped` —
  centre-crop the PNG to the pane aspect ("cover", cf. CSS `object-fit: cover`), so
  it fills the pane with no distortion and the overflow on the long dimension is
  cropped. Used for the **screenshot and title** icon layers so wide (GBA) or tall
  art fills the tile cleanly instead of squashing. `CreateROMIcon` reads the live
  aspect via `GetIconPaneAspect("P_Gamelogo")` / `"P_Screenshot"` / `"P_Title"`, so
  resizing those panes in `rom_icon_build.py` auto-updates the target.
- `SetBannerText(pane, str)`, `SetBannerPaneVisible(pane, bool)` — banner member.
- `SetIconText(pane, str)`, `SetIconPaneVisible(pane, bool)` — icon member
  (added for the fallback text panes; mirror the banner versions on `layout_icon`).

There is **no user setting** for which art a pane shows — each surface has a fixed
source and fallback chain (§1, §6, §7). The former `RomImageType` setting (and its
**Banner Settings → "ROM Preview Image"** menu row, the `LoadROMPreviewPng` helper,
and the `ROM_IMAGE_*` enum) were removed: the effect was unclear to users and a
per-pane fixed layout is more predictable. Cover views now always use the box
cover; the icon/banner panes use the fixed layers above.

---

## 9. Gotchas & open items

- **Fallback text: leave the pane at origin=0 / align=3.** The `txt1` templates
  cloned from the banner (`"Coded by:"` rows) ship **top-left origin + left
  alignment**, and the game name draws clipped (`"Metroid Fusion…"` → `"oid"`)
  because the Textbox has **no auto-wrap** and only a few glyphs fit the 128px
  tile. Overriding origin/alignment to centre/centre (even though that matches
  the working `T_name` banner pane and all the geometry maths says it should be
  centred and in-tile) made the fallback **vanish entirely on hardware** — an
  unresolved `Textbox::Draw` positioning subtlety. So `make_txt` leaves
  origin/align at the template defaults (the only config confirmed to render)
  and just shrinks the font (14px) to fit more of the name. Tune position via
  the pane **translate** in `TEXT_GEO`, not origin/alignment. **Open:** proper
  centring / where exactly the name lands needs on-device calibration.
- **pic1 UV coords must be an explicit 0..1 quad.** The template pic1 pane
  cloned by `rom_icon_build.py` shipped bogus bottom-corner UVs (`V=6.0`), which
  sampled each texture 0..6 vertically: the whole image squashed into the top
  ~1/6 of the tile with the last row clamp-smeared to the bottom (horizontal was
  fine). `make_pic` now rewrites all four corners `(0,0)(1,0)(0,1)(1,1)`
  explicitly — never trust the template's UVs. Fixed 2026-12-21.
- **Not hardware-verified.** The icon brlyt/brlan validate against the loader's
  own parse logic offline; on-screen timing, alpha blending, the per-tile scissor
  clip, and the baked-TPL GX tiling/alignment (§10) need a Wii.
- **Logo alpha padding** assumes `gdImageCopy` preserves per-pixel alpha (true
  for truecolor PNGs). A *palette* PNG with transparency may show an opaque box;
  fix is `gdImagePaletteToTrueColor(gdImg)` after decode in
  `LoadTextureFromPngPadded`.
- **GC cache vs ROMs:** GC games with a cached `{BNRCachePath}{id}.bnr`
  (`Settings.CacheBNRFiles`) play that file's own brlan via `OpeningBNR::Load`;
  the `TYPE_GAME_ROM` path never calls `Load()`, so ROMs always compose. A future
  **hand-made per-ROM `.bnr` override** (load `{art}/banners/{title}.bnr` if
  present, else compose) would give ROMs bespoke animation — not yet built.
- **GameStatistics / favorites** key off `header->id`, a deterministic hash of
  the ROM title (`GameList.cpp`), so ranks persist.
- **Don't rename** the icon pane/texture names without updating `CreateROMIcon`
  and `rom_icon_build.py` together — they are the contract. The GC path
  (`custom_banner.bnr`: `Iconpng.tpl`/`HBLogo.tpl`) is independent; leave it.

---

## 10. Effect families (the TV variant)

Per-system **effect families** give different consoles different channel-icon
looks. Each family is a separate template `.bnr` built by `rom_icon_build.py`
with an extra variant argument; the base sequence (§6) is unchanged, with the
effect layers inserted **between the screenshot/title and the logo/console**.

**Selection** — `roms.conf` `effect` key (§2). `CreateROMIcon` maps it to a
template (`tv` → `rom_banner_tv.bnr`) and falls back to the base if that variant
isn't embedded. Pane names are shared across variants, so the C++ fill code is
identical; only `LoadIcon`'s source file changes.

**TV variant** (`rom_icon_build.py <dir> tv`, loop still 900 frames):

| Pane (z-order) | Texture | Effect |
|---|---|---|
| `P_Effect` | `Noise0..3.tpl` | TV static — RLTP flip-book, scrambled, new frame every 4f; constant α≈22 |
| `P_Gradient` | `Gradient.tpl` | soft shade, RLTS vertical scroll (1 texture-height/loop, seamless, REPEAT wrap); α≈60 |
| `P_Vignette` | `Vignette.tpl` | static RGBA dark-edge vignette; α 255 |

Tunables are constants in `rom_icon_build.py` (`EFFECT_ALPHA`, `NOISE_STEP`,
`GRADIENT_ALPHA`, `GRADIENT_SCROLL`, `VIGNETTE_ALPHA`).

**⚠ REPEAT wrap needs power-of-two dimensions.** GX wraps `GX_REPEAT`/`GX_MIRROR`
textures with a bitmask, so the wrap period is the *next power of two*, not the real
size. A non-pow2 texture under REPEAT samples **compressed/duplicated** on hardware —
on a clean ramp this reads as several harsh repeated steps (it looks fine in
`bnr_preview`, which wraps at the true pixel height). The gradient is therefore
**8×64** (both dims pow2); it was 8×96 and showed exactly this doubling on-device.
Non-pow2 is only safe with `GX_CLAMP` (e.g. the vignette). The noise is still
`128×96` + REPEAT, but random snow hides the mis-wrap (no visible gaps), so it's left
as-is. If you author a new REPEAT effect texture, keep **both** dimensions pow2.
The same trap bit the **dmg** effect (fixed): the rainbow `shimmer.png` was `128×96`
(96 not pow2) under a vertical REPEAT scroll, and the grid `biggridpatttern.png` was a
`6×6` cell under REPEAT (6 not pow2 → wrapped at 8px, 2px of garbage per cell). Fixed
to `shimmer.png` **128×128** and the grid cell **8×8** (`GRID_CELL = 8`), both pow2.
The dmg icon grid (`grid.png`, `128×96`, CLAMP, full-tile) is unaffected — CLAMP, no wrap.

**Baked, not runtime-filled.** Unlike the per-ROM layers (screenshot/title/logo/
console), the effect art is generic to the whole family, so it is **baked into the
`.bnr` as real TPLs** by `tools/png2tpl.py` (I8 for noise; RGBA8 for the gradient and
vignette; the gradient TPL + its material use `GX_REPEAT` so the scroll tiles — see
the pow2 warning above).
Source PNGs live in `assets-src/tvfx/` (versioned, **not** embedded — outside the
`filelist.sh` sweep). So `rom_banner_tv.bnr` is self-contained; `CreateROMIcon`
only fills the per-ROM placeholder layers at runtime.

**Build / preview** (same stock source + non-idempotent `compose` caveat as §3;
the variant name is passed to **both** builders so the icon and banner effect
layers match):
```sh
python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/rbtv
python3 tools/rom_icon_build.py /tmp/rbtv tv            # bakes assets-src/tvfx art in
python3 tools/rom_banner_layout.py compose /tmp/rbtv tv # banner effect layers
python3 tools/bnrtool.py repack /tmp/rbtv data/binary/rom_banner_tv.bnr
python3 tools/bnr_preview.py data/binary/rom_banner_tv.bnr   # decodes baked TPLs
# dmg variant: identical, substituting `dmg` for `tv` and rom_banner_dmg.bnr.
```

`bnr_preview` renders the baked effect textures directly from the `.bnr` (RLTP
flip-book + RLTS scroll); per-ROM placeholder layers stay colour boxes. A new
family = a new variant in `rom_icon_build.py`, a new `rom_banner_<x>.bnr` in
`data/binary/`, and one more branch in `CreateROMIcon`.

**Dot-matrix variant** (`rom_icon_build.py <dir> dmg`, loop still 900 frames) — two
baked layers over the screenshot/title and under the logo/console, evoking a glossy
handheld LCD:

| Pane (z-order) | Texture | Effect |
|---|---|---|
| `P_Grid` | `Grid.tpl` | dot-matrix/LCD grid overlay (RGBA8, CLAMP); constant α≈41 (16%) |
| `P_Shimmer` | `Shimmer.tpl` | iridescent rainbow sheen band (RGBA8, REPEAT); constant α≈70; RLTS vertical **ping-pong** scroll, `SHIMMER_CYCLES` down-up cycles of `±SHIMMER_AMP` texture-heights, kept near the tile centre, so the band sweeps up and down |

Tunables in `rom_icon_build.py`: `GRID_ALPHA`, `SHIMMER_ALPHA`, `SHIMMER_AMP`,
`SHIMMER_CYCLES`. The scroll *speed* is `4·CYCLES·AMP / T_LOOP`, so to shrink the
travel while keeping the same speed, raise `CYCLES` as you lower `AMP` with their
product fixed (`0.45`); the band stays within the middle `~2·AMP` of the tile. The icon
textures are authored **full-tile** (the icon panes use a fixed 0..1 UV quad):
`assets-src/dotfx/grid.png` is a pre-tiled 128×96 grid (CLAMP), and
`assets-src/dotfx/shimmer.png` is generated by `tools/gen_shimmer.py` (horizontal hue
sweep + soft gaussian band, transparent margins so it tiles under REPEAT) at **128×128**
(both pow2 — see the REPEAT warning above). The **detail banner** reuses `shimmer.png` and
instead tiles a tiny **8×8** grid cell (`biggridpatttern.png`, `GRID_CELL = 8`) via REPEAT
across the screen (§7); 8 is pow2 so the cells wrap cleanly. Both are baked by `png2tpl.py`.
Build (stock source + `compose`, as §3):
```sh
python3 tools/gen_shimmer.py                           # (re)generate 128x128 shimmer.png
python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/rbdmg
python3 tools/rom_icon_build.py /tmp/rbdmg dmg         # bakes assets-src/dotfx/{grid,shimmer}.png in
python3 tools/rom_banner_layout.py compose /tmp/rbdmg dmg  # banner effect layers (8x8 grid tile)
python3 tools/bnrtool.py repack /tmp/rbdmg data/binary/rom_banner_dmg.bnr
```

## 11. Metadata & game IDs (`source/usbloader/RomID.{h,cpp}`)

Emulated ROMs carry no 6-char disc ID, but the loader needs one to key per-game
state (settings/favorites/play stats) and to index GameTDB. The ID is derived
from the ROM's **CRC32** — `crc_to_game_id()` encodes the 32-bit CRC as 6 base-62
chars. Every such ID starts lowercase `a`-`e`, so it can never collide with a
real uppercase disc ID (e.g. `RMGE01`). This generator is **byte-for-byte
identical** to ArtFetcher GX (`../artfetchergx/source/cover.cpp`) so both tools
produce the same ID for a ROM — do not change one without the other. Self-test
vectors: `0x00000000 → "aaaaaa"`, `0xFFFFFFFF → "eQPpmd"`.

**Collisions & limits.** This replaced the previous scheme (`"%c%c%04X"` = 2-char
system prefix + a **16-bit** FNV hash of the *filename*), whose 64 K slots per
system collided routinely (~50% odds by ~300 ROMs in one system) and whose state
followed the filename, not the content. The CRC ID is content-addressed, so a
rename keeps a ROM's stats and a true duplicate correctly shares them. The base-62
encoding adds no collisions of its own (62⁶ > 2³², lossless), so two IDs collide
**iff their CRC32s are equal**. CRC32 is 32-bit, so this is not a hard uniqueness
guarantee — residual distinct-ROM collisions are birthday-bounded at ≈ N²/2³³
(~0.01% at 1 K ROMs, ~1.2% at 10 K), i.e. negligible for real libraries but not
zero. **Accepted edge case:** `RomComputeCRC` returns `0xFFFFFFFF` on a read
failure (→ id `"eQPpmd"`) and `0` for an empty file (→ `"aaaaaa"`), so multiple
unreadable/empty ROMs would share state; left as-is deliberately (hardening it
would mean a filename fallback or a wider hash, the latter breaking ArtFetcher
parity — only change both tools together).

**Sidecar XML.** Metadata lives next to each ROM as `<rom basename>.xml` (a
single-`<game>` GameTDB/wiitdb-shaped node: `<id>`, `<crc>`, `<locale lang="EN">`
`<title>`/`<synopsis>`, `<developer>`, `<publisher>`, `<date>`, `<genre>`,
`<rating>`, `<input>`). ArtFetcher writes a rich sidecar; the loader writes a
**minimal** one (`<id>`, name, `<crc>`, EN `<title>`) when a ROM has none.

**On-boot flow** (`RomList::LoadROMList`): for each ROM, if a sidecar
exists the loader just reads `<id>` (the hash is cached by the file's existence)
and uses the sidecar `<title>` for display; if absent it hashes the ROM
(header-stripped: SNES 512-byte copier header when `filesize%1024==512`, NES
16-byte iNES header, others clean), synthesizes the ID, and writes a minimal
sidecar. It **never clobbers** an existing file. A "Generating game IDs…"
progress bar covers the first-boot hash of a freshly-added batch.

**Lookup / display.** The game-info screen (`source/prompts/gameinfo.cpp`) loads
the sidecar directly via `GameTDB::LoadGameXMLFile()` (single-`<game>` mode that
short-circuits the offset-indexed `wiitdb.xml` path and reuses every field
getter, incl. `GetSynopsis`). The region label in `GameBrowseMenu::UpdateGameInfoText`
is suppressed for ROMs (a synthetic CRC ID has no `id[3]` region code); all other
`id[0]/id[3]/id[4..5]` substructure paths (NAND save paths, `GameBooter`) are
already unreachable for `TYPE_GAME_ROM` (it launches via `BootROM`, and the
per-game settings menu is disabled in `BannerWindow`).
