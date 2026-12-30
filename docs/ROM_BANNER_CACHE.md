# ROM banner cache — spec

Cache the composed ROM channel **icon** (and optionally the detail **banner**) to
SD so repeat views skip the expensive PNG decode + crop/resample in
`OpeningBNR::CreateROMIcon` / `CreateROMBanner`. The cache stores the composed
result as a small **replay log** whose image ops carry standalone **TPL** blobs,
and replays it onto the stock template layout.

Status: **implemented; CI build green; hardware-tested.** All steps in §7 are done
and run on a Wii: clear-cache works and cached icons render correctly (grid icons
look fine — NEAR-vs-LINEAR is hard to judge at icon size; the detail banner is the
better crispness tell). The pure-logic pieces (buildTPL / parseTPL / .rbc
round-trip) are host-validated.

This is a companion to [ROM_ARTWORK.md](ROM_ARTWORK.md) — read §1 and §6–8 there
first for the composition model the cache piggybacks on.

---

## 1. Why a replay log (not a repacked `.bnr`)

ROMs have no `opening.bnr`; `CreateROMIcon` synthesizes one at runtime from a
template `.bnr` + loose PNGs (ROM_ARTWORK §1). Composition does three kinds of
pane operations, only one of which is expensive:

| Op | Source today | Cost |
|---|---|---|
| set an image texture | `SetIcon*PngImage*` → PNG decode + crop/resample → `SetIconTexture(name, texels, w, h, fmt)` | **expensive** |
| set fallback text | `SetIconText(name, str)` | trivial |
| pane visibility | `SetIconPaneVisible(name, bool)` | trivial |

The cache is an ordered log of these ops. On a **hit** we do the cheap base load
(`LoadIcon(template)`) then replay the log — no art-folder access, no decode. The
expensive texels are stored; the cheap text/visibility decisions are stored
alongside so the hit path never re-derives "was there a logo PNG?".

We did **not** repack a real `.bnr` (U8 + IMD5 + IMET). The loader's own
`U8Archive::FindU8Tag` ignores IMET entirely, and a composed banner has no source
blob to round-trip — a full packer would mean a TPL encoder + two U8 builders +
IMET/IMD5 writers debugged on-device, for a format `cache_bnr` never actually
holds (it caches *source* disc blobs, never composed banners). The replay log
gets the same speed win (it caches the same texels) with far less code and no U8
byte-exactness risk.

**Each image op's payload is a standalone single-texture TPL** — a real,
inspectable `.tpl`. The texels are copied verbatim from the in-memory `Texture`
(already GX-tiled RGBA8 after `LoadTextureData`, `Texture.cpp`), so writing one is
just prepending the ~48-byte TPL header (the `tools/png2tpl.py build_tpl` port).

## 2. Two gotchas that drive the design

**(a) Filter mode.** Injected art is forced to `GX_NEAR` for crisp pixels
(`Texture::LoadTextureData`), but the stock TPL loader `Texture::Load` leaves the
default `GX_LINEAR` (no filter override unless mipmapped). So the read path **must
not** use `Texture::Load` — it would bilinear-smooth every ROM screenshot, a
visible regression. Instead parse the cached TPL header ourselves (reuse the
`Texture::Header` / `TPL_Texture_Header` structs) and feed the texels back through
`LoadTextureData`, which re-applies `GX_NEAR`. The TPL is purely an on-disk
container; the live GX path stays identical to today.

**(b) Text + visibility must be cached.** On a hit we want zero art-folder access.
The logo/console panes decide image-vs-text by probing the filesystem today; those
decisions (and the resulting `SetIconText` strings + `SetIconPaneVisible` flags)
must be captured in the log, or the hit path would touch disk again.

## 3. Cache key & invalidation

- **Filename:** `<id>.icon.rbc` (and `<id>.banner.rbc`) under `RomBNRCachePath`,
  where `<id>` is the ROM's CRC-derived 6-char `header->id` (stable per ROM
  content; same convention `cache_bnr` uses). ROM IDs lead with lowercase
  `a`–`e` (`RomID.h`), so they never collide with disc IDs.
- **Header-field guards (keying, not detection):** the file header stores a
  format `version`, the chosen `templateId` (base/tv/dmg from the `effect`
  family), and a `contentRev` constant (`RBC_CONTENT_REV`). On read, a mismatch
  on any → treat as a miss, recompose, overwrite. Changing a ROM's `effect`
  rebuilds via `templateId`; bumping `RBC_CONTENT_REV` in a new loader rebuilds
  every entry after a compose-logic change — cheap, and *not* mtime-sniffing.
  (`contentRev` replaced an earlier per-ROM art-type preference that no longer
  exists — the icon now always uses the screenshot folder.)
- **Art-file edits:** no detection. Stale until the user hits "Clear ROM banner
  cache." (Accepted tradeoff — consistent with how `cache_bnr` behaves.)

## 4. File format (`.rbc` v1, big-endian)

```
Header (16 B):
  u32 magic      'RBC1'
  u16 version    1
  u8  layout     0=icon, 1=banner
  u8  templateId 0=base, 1=tv, 2=dmg
  u8  contentRev RBC_CONTENT_REV
  u8  opCount
  u8  reserved[5]
Ops[opCount] (each padded to 4 B):
  u8  type   0=TEX, 1=TEXT, 2=VIS
  u8  nameLen
  char name[nameLen]              // pane/texture name, e.g. "Screenshot.tpl"
  TEX : u32 tplLen; u8 tpl[tplLen]   // standalone single-texture TPL
  TEXT: u16 strLen; char utf8[strLen]
  VIS : u8 visible
```

One file per ROM per layout. Icon ~4–5 ops; banner ~8–10.

## 5. Code changes

**New module — `source/banner/RomBannerCache.{h,cpp}`**
- `std::vector<u8> buildTPL(const u8 *texels, int w, int h, u8 fmt)` — the C++
  port of `png2tpl.py build_tpl` (header only; texels are already GX-tiled, no
  re-tiling). **Step 1.**
- `bool WriteRomBannerCache(path, const BannerOpLog&, layout, templateId, contentRev)`
- `bool ReadRomBannerCache(path, BannerOpLog&, wantLayout, wantTemplateId, wantContentRev)`
  — false on missing / mismatch / corrupt.

**`BannerOpLog`** — `std::vector<BannerOp>`, `BannerOp = {type, name, bytes/str/flag}`.

**`CustomBanner` — recording + replay (localized):**
- optional `BannerOpLog *recorder` member (default null).
- in the lowest-level setters only — `SetIconTexture`, `SetIconText`,
  `SetIconPaneVisible` + `Banner`-layout twins — when `recorder != NULL`, append
  the op (TEX ops call `buildTPL` on the texels). Higher-level helpers funnel
  through these, so recording captures post-resample texels automatically.
- `void ReplayOps(const BannerOpLog&)` — TEX: parse TPL header → `LoadTextureData`
  (preserves `GX_NEAR`); TEXT/VIS: the matching setter.

**`OpeningBNR` — wrap the composers:**
- factor out the shared "pick template by `effect` + `LoadIcon`" preamble
  (duplicated in `CreateROMIcon` and `CreateROMBanner` today).
- `CreateROMIcon`: build cache path; `ReadCache` hit → `LoadIcon(template)` +
  `ReplayOps`. Miss → attach recorder, run existing compose body, detach,
  `WriteCache`. Same for `CreateROMBanner`. Gated by `Settings.CacheRomBNRFiles`.
- the TEMP diagnostic `gprintf` only fires on the miss path (fine).

**`BannerAsync` / `BannerWindow` — unchanged**; they already call `CreateROMIcon`
/ `CreateROMBanner`. Caching is transparent inside those calls. Writes happen on
the `BannerAsync` worker thread (already off the GUI thread; `WriteCachedBNR` does
file I/O from similar context).

**`CSettings` (decisions: dedicated toggle; `contentRev` header-guard):**
- `char RomBNRCachePath[100]` default `"%scache_rom_bnr/"` — mirror `BNRCachePath`
  (ctor / save / load branch).
- `short CacheRomBNRFiles` default `ON` — mirror `CacheBNRFiles`. Independent of
  the disc-banner cache.

**`CustomPathsSM`** — add a "ROM Banner Cache Path" row (mirror `BNRCachePath`).

**New menu — `source/settings/menus/RomSettingsMenu.{cpp,hpp}`** (model on
`BannerSettingsMenu`):
- "Cache ROM banners" → On/Off bound to `Settings.CacheRomBNRFiles`.
- "Clear ROM banner cache" → `RemoveDirectory(Settings.RomBNRCachePath)` with a
  confirm prompt + toast.
- plus the user-managed systems editor and banner-cache path (see HOOKS.md §5/§7).
- register in `GlobalSettings`: a `SetMainButton(pos++, tr("ROM Settings"), …)` in
  `SetupMainButtons()` + matching `if(menuNr == Idx++){ … new RomSettingsMenu() … }`
  branch in `CreateSettingsMenu()`.

## 6. Open decisions (resolved)

1. **Icon first, banner later** — same machinery; banner is step 6. Detail-window
   textures are native-res (large files), so prove the icon path first.
2. **Dedicated `CacheRomBNRFiles` toggle** (not piggybacking `CacheBNRFiles`).
3. **`contentRev` constant as a header-guard** (recompute+overwrite on change),
   not a filename suffix — one file per ROM, no clutter. (Originally specced as
   `RomImageType`, but that preference was removed from the loader; a bump-able
   content-revision constant serves the same self-invalidation role.)

## 7. Sequencing

1. ✅ **`buildTPL` port + round-trip self-test** (host-validated, byte-identical
   to `tools/png2tpl.py`).
2. ✅ `BannerOpLog` + `CustomBanner` recorder/replay.
3. ✅ `RomBannerCache` read/write + wired into `CreateROMIcon` behind `CacheRomBNRFiles`.
4. ✅ Settings fields (`RomBNRCachePath`, `CacheRomBNRFiles`) + `CustomPathsSM` row.
5. ✅ `RomSettingsMenu` + `GlobalSettings` registration (with clear-cache button).
6. ✅ Extended to `CreateROMBanner`.
7. ◑ Hardware pass: clear-cache ✅ works; cached icons render correctly ✅ (grid
   icons look fine; crispness best confirmed on the detail banner or by A/B
   toggling the cache off). Not yet explicitly checked: a `RBC_CONTENT_REV` bump
   self-invalidating old entries.

## 8. TPL header layout (reference for step 1)

From `tools/png2tpl.py build_tpl`, big-endian, data at offset 64 (32-aligned):

```
0x00  u32 magic         0x0020AF30
0x04  u32 num_textures  1
0x08  u32 header_size   12
0x0C  u32 texture_offset  20      // -> TPL_Texture (offset, palette_offset)
0x10  u32 palette_offset  0
0x14  u16 height
0x16  u16 width
0x18  u32 format         6 (GX_TF_RGBA8)
0x1C  u32 data_offset    64
0x20  u32 wrap_s         0 (GX_CLAMP)
0x24  u32 wrap_t         0 (GX_CLAMP)
0x28  u32 min_filter     1 (GX_LINEAR)   // irrelevant; overridden to GX_NEAR on load
0x2C  u32 mag_filter     1 (GX_LINEAR)
0x30  f32 lod_bias       0
0x34  u8  edge_lod       0
0x35  u8  min_lod        0
0x36  u8  max_lod        0
0x37  u8  unpacked       0
0x40  texels…            GX_GetTexBufferSize(w, h, fmt) bytes, 32-aligned
```

The struct matches `Texture::TPL_Texture_Header` (`source/banner/Texture.h`), so
the loader parses our output with its own reader.
