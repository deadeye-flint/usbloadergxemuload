# ROM banner cache (`.rbc`)

Caches the composed ROM channel **icon** and detail **banner** to SD so repeat views
skip the expensive PNG decode + crop/resample in `RomBannerCompose.cpp`. The cache
stores the composed result as a small **replay log** whose image ops carry standalone
**TPL** blobs, and replays it onto the stock template layout.

Companion to [ROM_ARTWORK.md](ROM_ARTWORK.md) — read its §1 and §8 first for the
composition model this piggybacks on. TPL/filter mechanics:
[../wii/GRAPHICS.md](../wii/GRAPHICS.md).

Code: `source/banner/RomBannerCache.{cpp,h}` (pure, host-testable serialization),
`source/banner/BannerRecorder.h` (the `IBannerRecorder` interface),
`source/banner/RomBannerCompose.cpp` (the concrete recorder + replay + wiring).

Status: implemented; CI-green; hardware-tested (clear-cache works and cached icons/
banners render correctly). The pure-logic pieces (`buildTPL`/`parseTPL`/`.rbc`
round-trip) have a host self-test (`RomBannerCacheSelfTest`, build with
`-DHOST_TEST`).

---

## 1. Why a replay log (not a repacked `.bnr`)

Composition does three kinds of pane ops, only one of which is expensive:

| Op | How | Cost |
|---|---|---|
| set an image texture | `Set*PngImage*` → PNG decode + crop/resample → `Set*Texture(name, texels, w, h, fmt)` | **expensive** |
| set fallback text | `SetIconText(name, str)` | trivial |
| pane visibility | `SetIconPaneVisible(name, bool)` | trivial |

The cache is an ordered log of these ops. On a **hit** the loader does the cheap base
template load (`LoadIcon`/`LoadBanner`) then replays the log — no art-folder access, no
decode. The cheap text/visibility decisions are stored alongside the texels so the hit
path never re-probes the filesystem for "was there a logo PNG?".

We did **not** repack a real `.bnr` (U8 + IMD5 + IMET): the loader's `U8Archive` ignores
IMET and a composed banner has no source blob to round-trip, so a full packer would be
a lot of on-device-debugged byte-exactness risk for no benefit. The replay log gets the
same speed win (it caches the same post-resample texels) with far less code.

**Each image op's payload is a standalone single-texture TPL** — a real, inspectable
`.tpl`. The texels are copied verbatim from the in-memory `Texture` (already GX-tiled
RGBA8 after `LoadTextureData`), so writing one is just prepending the ~64-byte TPL
header (`buildTPL`, the C++ port of `tools/png2tpl.py build_tpl`).

---

## 2. Two gotchas that drive the design

**(a) Filter mode.** ROM art is injected with `GX_NEAR` for crisp pixels (opt-in via
`CustomBanner::SetNearestFilter(true)` on the ROM banner — see
[../wii/GRAPHICS.md](../wii/GRAPHICS.md) §3). The stock TPL loader `Texture::Load`
leaves the default `GX_LINEAR`. So the read path **must not** use `Texture::Load`
(it would bilinear-smooth every ROM screenshot). Instead it parses the cached TPL header
with `parseTPL` and feeds the texels back through `LoadTextureData` with `nearest=true`,
re-applying `GX_NEAR`. The TPL is purely an on-disk container; the live GX path is
unchanged.

**(b) Text + visibility must be cached.** For zero art-folder access on a hit, the
image-vs-text decisions (which pane is shown, the fallback string) are captured in the
log as `BOP_TEXT`/`BOP_VIS` ops, or the hit path would touch disk again.

---

## 3. Cache key & invalidation

- **Filename:** `<id>.icon.rbc` / `<id>.banner.rbc` under `Settings.RomBNRCachePath`,
  where `<id>` is the ROM's CRC-derived 6-char `header->id` (stable per ROM content;
  lowercase `a`–`e` prefix, so never collides with disc IDs — see
  [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md)).
- **Header-field guards (keying, not detection):** the header stores `version`,
  `layout`, `templateId` (base/tv/dmg from the `effect` family), and a `contentRev`
  constant (`RBC_CONTENT_REV`). On read, a mismatch on any → treated as a miss →
  recompose + overwrite. Changing a system's `effect` rebuilds via `templateId`;
  bumping `RBC_CONTENT_REV` in a new loader rebuilds every entry after a compose-logic
  change. Cheap, and *not* mtime-sniffing.
- **Art-change detection (banner only, v2):** the detail banner also stores a `u64
  artStamp` — an opaque signature of the source art computed by
  `ComputeRomBannerArtStamp` (`RomBannerCompose.cpp`). On read, the stored stamp is
  returned via `artStampOut` and the caller rebuilds if it differs from the current
  art's stamp, so **in-place edits of the source art refresh the detail view**. Grid
  **icons do not** stamp (they pass `artStamp = 0`): icon texels change only with the
  app binary, which `RBC_CONTENT_REV` already covers, and keeping icons stat-free keeps
  the fast grid path free of per-file `stat()`s.
- There is no automatic invalidation for grid icons on art edits — stale until the user
  hits **Clear ROM banner cache** (accepted trade-off, consistent with the disc-banner
  cache).

---

## 4. File format (`.rbc` v2, big-endian)

```
Header (24 B):
  0x00  u32 magic       'RBC1' (0x52424331)
  0x04  u16 version     2          // v2 added artStamp at 0x10
  0x06  u8  layout      0=icon, 1=banner
  0x07  u8  templateId  0=base, 1=tv, 2=dmg
  0x08  u8  contentRev  RBC_CONTENT_REV
  0x09  u8  opCount
  0x0A  u8  reserved[6] // 0x0A..0x0F, zero
  0x10  u64 artStamp    // 0x10..0x17 (0 when unused, e.g. grid icons)
Ops[opCount] (no padding):
  u8   type    0=TEX, 1=TEXT, 2=VIS
  u8   nameLen
  char name[nameLen]                 // pane/texture name, e.g. "Screenshot.tpl"
  TEX : u32 tplLen; u8 tpl[tplLen]    // standalone single-texture TPL
  TEXT: u16 strLen; char utf8[strLen]
  VIS : u8  visible
```

One file per ROM per layout. Icon ~4–5 ops; banner ~8–10. `opCount` must fit a byte.
(The magic string stays `'RBC1'`; the `version` field is the real format discriminator —
a v1 file is read as a version mismatch → miss → rebuilt.)

---

## 5. Code shape

- **`RomBannerCache.{cpp,h}`** — pure serialization, no libwiigui/libogc dependency
  (host-testable under `-DHOST_TEST`): `buildTPL` / `parseTPL`,
  `WriteRomBannerCache(path, log, layout, templateId, contentRev, artStamp=0)`,
  `ReadRomBannerCache(path, log, wantLayout, wantTemplateId, wantContentRev,
  artStampOut=NULL)` (false on missing / mismatch / corrupt), and
  `RomBannerCacheSelfTest`. `BannerOp` / `BannerOpLog` live here.
- **`BannerRecorder.h`** — the abstract `IBannerRecorder` interface
  (`recTexture`/`recText`/`recVis`). `CustomBanner` holds an optional
  `IBannerRecorder*`; its lowest-level setters (`SetIconTexture`, `SetIconText`,
  `SetIconPaneVisible` + the `Banner`-layout twins) forward to it when set. This keeps
  `CustomBanner` free of any ROM-cache dependency (it no longer includes
  `RomBannerCache.h`). Higher-level helpers funnel through those setters, so recording
  captures post-resample texels automatically.
- **`RomBannerCompose.cpp`** — the concrete `BannerOpRecorder : IBannerRecorder`
  (file-local; owns the `buildTPL` step, the only place that knows the cache's on-disk
  format) and `ReplayBannerOps` (file-local; TEX → `parseTPL` + `LoadTextureData`
  preserving `GX_NEAR`; TEXT/VIS → the matching setter, with no recorder attached so
  replay doesn't re-record). Both `CreateROMIcon` and `CreateROMBanner` share a
  template-pick preamble, then: build cache path → `ReadRomBannerCache` hit →
  `LoadIcon/Banner(template)` + `ReplayBannerOps`; miss → attach recorder, run the
  existing compose body, detach, `WriteRomBannerCache`. Gated by
  `Settings.CacheRomBNRFiles`.
- **Settings:** `char RomBNRCachePath[100]` (default `"%scache_rom_bnr/"`, mirrors
  `BNRCachePath`) and `short CacheRomBNRFiles` (default ON, independent of the disc
  `CacheBNRFiles`). The path row was moved out of `CustomPathsSM` into the ROM Settings
  menu (see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §6), which also hosts the toggle and a
  "Clear ROM banner cache" button (`RemoveDirectory(RomBNRCachePath)` + confirm/toast).

Writes happen on the `BannerAsync` worker thread (already off the GUI thread); the whole
cache is transparent inside `CreateROMIcon`/`CreateROMBanner`, so `BannerAsync` and
`BannerWindow` are unchanged.
