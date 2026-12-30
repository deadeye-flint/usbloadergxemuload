# Dev tools & local banner build

The `tools/` directory authors and rebuilds the ROM banner templates
(`data/binary/rom_banner*.bnr`) **locally in pure Python** — no devkitPPC, no Docker.
Only the C/C++ app itself needs the toolchain (see [BUILD.md](BUILD.md)); the `.bnr`
templates are built on the host and committed as binaries.

For what these templates *do* at runtime, see
[features/ROM_ARTWORK.md](features/ROM_ARTWORK.md). For the binary formats the tools
read/write, see [wii/BANNERS.md](wii/BANNERS.md) (brlyt/brlan) and
[wii/GRAPHICS.md](wii/GRAPHICS.md) (TPL, texture traps).

---

## 1. The tools

| Tool | Purpose |
|---|---|
| `bnrtool.py unpack/repack` | `.bnr` ↔ directory tree. Writes `manifest.json` listing inner files per member. Repack stores inner archives uncompressed (the loader's `U8Archive` needs no LZ77 compressor — see [wii/BANNERS.md](wii/BANNERS.md) §1). |
| `rom_icon_build.py <dir> [variant]` | **Icon** builder: rewrites the `icon` member (panes/materials/textures + `icon.brlan`), updates `manifest.json`, self-validates by re-parsing like `Layout::Load`. Owns the animated channel icon. `variant` = `tv`/`dmg` bakes the effect art in. |
| `rom_banner_layout.py compose <dir> [variant]` | **Banner** builder: strips the stock HBC pane tree and builds the clean detail-banner layout (`_clean_banner_brlyt`), appends textures/materials, authors `banner_Start.brlan`. `dump` prints pane geometry. |
| `brlan.py dump/selftest` | RLAN (`.brlan`) encoder + dumper used by `rom_icon_build.py`. Byte layout mirrors `Animator.cpp`; round-trips stock brlans byte-exact. Emits the RLTP palette-name table (for flip-books). |
| `png2tpl.py` | PNG → GX TPL encoder (I8 / RGBA8), with a round-trip self-test. Bakes generic effect art into the `.bnr`. Reference encoder for the C++ `buildTPL` (cache). |
| `gen_tv_noise.py [dir]` | Generates the logo-free TV-static frames into `assets-src/tvfx` (deterministic). |
| `gen_shimmer.py` | Generates the rainbow sheen-band `assets-src/dotfx/shimmer.png` for the `dmg` effect (deterministic; default **128×128**, pow2). |
| `bnr_preview.py <in.bnr>` | **Offline preview**: a standalone HTML page that replays the icon/banner animation on a `<canvas>` — see §4. |
| `tpl_roundtrip_test.cpp` | Host driver proving the C++ `buildTPL` matches `png2tpl.py` byte-for-byte — see §6. |

---

## 2. Rebuilding a `.bnr` (the pipeline)

Both members are rebuilt from the **stock template `custom_banner.bnr`**, never from an
already-composed `rom_banner.bnr`:

```sh
python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/rb
python3 tools/rom_icon_build.py /tmp/rb            # icon member (timeline / geometry / font)
python3 tools/rom_banner_layout.py compose /tmp/rb # banner member (clean layout)
python3 tools/bnrtool.py repack /tmp/rb data/binary/rom_banner.bnr
```

**⚠ `compose` is not idempotent.** It strips the stock HBC pane tree (`HBPic`, …) and
rebuilds the clean layout, so re-composing an already-composed banner fails with
`KeyError: 'HBPic'`. Always start from `custom_banner.bnr`.

**Determinism.** With the tools unchanged, the pipeline reproduces the shipped `.bnr`
**byte-for-byte**, so a diff after a source edit shows exactly your change (and a pane
diff confirms only the intended panes changed).

**Embedding.** `data/binary/*.bnr` are embedded by `filelist.sh`, which sweeps
`data/binary/` (maxdepth 1) and regenerates `source/themes/filelist.h` on every build —
so a rebuilt `.bnr` needs **no** manual registration (unlike `data/images/` icons,
which do — see [features/ROM_LAUNCHER.md](features/ROM_LAUNCHER.md) §4).

### Effect variants (`tv` / `dmg`)

Pass the variant name to **both** builders so the icon and banner effect layers match;
the variant bakes art from `assets-src/`:

```sh
python3 tools/bnrtool.py unpack data/binary/custom_banner.bnr /tmp/rbtv
python3 tools/rom_icon_build.py /tmp/rbtv tv            # bakes assets-src/tvfx
python3 tools/rom_banner_layout.py compose /tmp/rbtv tv
python3 tools/bnrtool.py repack /tmp/rbtv data/binary/rom_banner_tv.bnr
# dmg: substitute `dmg` and rom_banner_dmg.bnr; run gen_shimmer.py first if regenerating art.
```

**⚠ Respect the texture traps** when editing effect art — `GX_REPEAT` wrap needs
power-of-two dimensions, and `I8` replicates intensity into alpha. Both are in
[wii/GRAPHICS.md](wii/GRAPHICS.md) §1–2 and have bitten every effect; a host preview can
hide both.

---

## 3. `assets-src/` — effect source art

Editable originals for the effect families, **intentionally not embedded** (outside the
`filelist.sh` sweep — they're baked into the `.bnr` by the tools, not loaded as
resources):

```
assets-src/
  tvfx/   tv_noise_0..3.png (Noise*.tpl), tv_gradient.png (Gradient.tpl, 8×64 pow2),
          tv_vignette.png (Vignette.tpl), README.md
  dotfx/  grid.png (icon Grid.tpl, CLAMP), shimmer.png (Shimmer.tpl, 128×128 pow2 REPEAT),
          biggridpatttern.png (banner grid tile, 4×4 pow2 REPEAT — note the triple-t spelling)
```

`assets-src/tvfx/README.md` documents the TV source art and its per-file origin.

---

## 4. Offline preview (`bnr_preview.py`)

```sh
python3 tools/bnr_preview.py data/binary/rom_banner.bnr -o ~/Desktop/rom_banner.preview.html
python3 tools/bnr_preview.py data/binary/rom_banner_tv.bnr --member banner -o ~/Desktop/tv_banner.html
```

**Always write the output to `~/Desktop` via `-o`** — the default `$TMPDIR` path is long,
buried, and gets cleaned up; Desktop is easy to find and open.

It extracts the member's brlyt geometry + brlan timeline and emits a self-contained HTML
page (no server/deps) replaying the animation on a `<canvas>`. It reproduces the loader's
own hermite interpolation (`Animator.cpp::HermiteKeyHandler::GetFrame`) so timing matches
hardware (NTSC 60fps, PAL50 toggle ~20% faster), honours each layer's fit mode (stretch
vs letterbox vs crop), decodes baked effect TPLs from the `.bnr`, and renders RLTP
flip-books, RLTS scroll, and UV>1 tiling (`drawTiled`). Controls: play/scrub with keyframe
markers, region, zoom, per-layer show/hide, and drag-a-PNG onto a layer to preview real
art (dropped images + hidden-layer state persist in `localStorage`, scoped per `.bnr`).

**What it does not catch:** it wraps REPEAT textures at the *true* pixel height, so it
**cannot** show the pow2-wrap defect (that needs hardware or a pow2-modelling preview);
and it does not verify fonts, on-device text positioning, or the per-tile scissor clip.

---

## 5. Where to edit what

| To change… | Edit |
|---|---|
| icon animation / timeline | `build_anim()` + timeline constants in `rom_icon_build.py` |
| icon pane geometry / fallback-text font | `GEO` / `PANES` / `TEXT_FONTSIZE` in `rom_icon_build.py` |
| detail-banner geometry / alpha / z-order | `_clean_banner_brlyt()` in `rom_banner_layout.py` |
| TV effect tunables | `EFFECT_ALPHA`, `NOISE_STEP`, `GRADIENT_ALPHA`, `GRADIENT_SCROLL`, `VIGNETTE_ALPHA` in `rom_icon_build.py` |
| dmg effect tunables | `GRID_ALPHA`, `SHIMMER_ALPHA`, `SHIMMER_AMP`, `SHIMMER_CYCLES` in `rom_icon_build.py`; `GRID_CELL` / `GRID_W` in `rom_banner_layout.py` |
| widescreen flagging | `widescreen=` on `build_solid_rect`/`clone_pane` + `WIDESCREEN_PANES` (`rom_icon_build.py`) |

A **new effect family** = a new variant branch in `rom_icon_build.py`, a new
`rom_banner_<x>.bnr` in `data/binary/`, and one more branch in the `effect`→template
mapping in `source/banner/RomBannerCompose.cpp`.

Pane/texture **names** are the contract between the tools and the C++ fill code
(`CreateROMIcon`/`CreateROMBanner`) — don't rename on one side only.

---

## 6. Host self-test for the banner cache

The ROM banner cache's serialization (`source/banner/RomBannerCache.cpp`) is pure and
host-testable:

```sh
c++ -DHOST_TEST -I source/banner source/banner/RomBannerCache.cpp \
    tools/tpl_roundtrip_test.cpp -o /tmp/tpltest
/tmp/tpltest /tmp/cpp.tpl     # runs RomBannerCacheSelfTest + writes a TPL for byte-diff vs png2tpl.py
```

This verifies `buildTPL`/`parseTPL` and the `.rbc` round-trip + header-guard miss without
a Wii. See [features/ROM_BANNER_CACHE.md](features/ROM_BANNER_CACHE.md).
