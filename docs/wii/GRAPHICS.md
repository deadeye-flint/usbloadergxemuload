# GX texture constraints & gotchas (general reference)

Reusable Wii/GameCube GPU (GX) texture facts, independent of this project. These
bit the ROM-artwork work repeatedly; they apply to any GX texture/TPL code.

---

## 1. ⚠ `GX_REPEAT` / `GX_MIRROR` wrap needs power-of-two dimensions

The Hollywood/Flipper GPU wraps textures with a **bitmask**, so the wrap period is
the **next power of two**, not the texture's real size. A non-pow2 texture sampled
under `GX_REPEAT` or `GX_MIRROR` is **compressed / duplicated** on hardware:

- On a clean gradient this looks like several harsh repeated steps.
- On a tiled cell pattern, a `6×6` cell wraps at 8 px → 2 px of garbage per cell.

**Rules:**
- Any texture that scrolls or tiles under `GX_REPEAT`/`GX_MIRROR` must have **both**
  dimensions power-of-two.
- Non-pow2 is only safe under `GX_CLAMP` (no wrap).
- Random/noise content can hide the mis-wrap (no visible seams), but don't rely on
  it for structured art.

**Important:** a host-side canvas preview that wraps at the *true* pixel height will
look correct while hardware is wrong — this defect is invisible except on-device (or
in a preview that deliberately models pow2 wrap). Real cases that bit this project:
a `8×96` scrolling gradient (→ fixed to `8×64`), a `128×96` scrolling shimmer (→
`128×128`), a `6×6` REPEAT grid cell (→ `4×4`).

---

## 2. ⚠ I8 textures replicate intensity into the alpha channel

A `GX_TF_I8` (8-bit intensity) texture has **no separate alpha** — GX replicates the
intensity value into the ALPHA channel as well. So a dark-but-opaque I8 image is also
**near-transparent** on hardware: effective alpha ≈ `(luminance/255) × (pane
alpha/255)`. A gradient that looks like solid dark grey in a PNG viewer can be almost
invisible when baked as I8 and blended.

- If you want an opaque dark overlay, bake it as **RGBA8** (`GX_TF_RGBA8`), not I8.
- I8 is the right choice only when "intensity doubles as alpha" is the desired look
  (e.g. bright specks opaque over a background, black fully transparent — TV static).
- A truthful host preview must apply `alpha = intensity` for I8 or it will hide this.

---

## 3. `GX_NEAR` vs `GX_LINEAR` filtering

- The stock TPL loader (`Texture::Load`) leaves the GX default **`GX_LINEAR`** (no
  filter override unless the texture is mipmapped). Pixel art and crisp screenshots
  come out bilinear-smoothed.
- `Texture::LoadTextureData(data, w, h, fmt, bool nearest)` takes an opt-in
  **`nearest`** flag that forces `GX_NEAR` (`GX_InitTexObjFilterMode(&obj, GX_NEAR,
  GX_NEAR)`, `source/banner/Texture.cpp`) for crisp, unfiltered sampling.
- Filtering is a property of how the texture is **loaded**, not the on-disk TPL
  header: a TPL stores a `min_filter`/`mag_filter` field, but the custom-data path
  overrides it. So preserving `GX_NEAR` across a save/reload means re-applying it on
  load, not trusting the TPL header (the header's filter fields are effectively
  ignored by the custom-data path — see [BANNERS.md](BANNERS.md) and the ROM banner
  cache in [../features/ROM_BANNER_CACHE.md](../features/ROM_BANNER_CACHE.md)).

---

## 4. pic1 UV coordinates must be an explicit 0..1 quad

A pic1 pane carries four UV corners. If they are not exactly
`(0,0) (1,0) (0,1) (1,1)`, the texture is sampled over the wrong range: a bottom
corner of `V=6.0` samples each texture 0..6 vertically, squashing the whole image
into the top ~1/6 of the pane with the last row clamp-smeared down (horizontal was
fine because U stayed 0..1). Template panes cloned from stock banners have been seen
to ship bogus UVs — **rewrite all four corners explicitly** when cloning a pic1; do
not trust the template's UVs. (Authoring a pane with UV corners >1 is also how you
*deliberately* tile a REPEAT texture — e.g. `0..2` for a 2× tile — subject to the
pow2 rule in §1.)

---

## 5. TPL header layout (single-texture, RGBA8)

Big-endian; texel data at offset 64 (32-byte aligned). This matches
`Texture::TPL_Texture_Header` (`source/banner/Texture.h`), so the loader parses a
hand-written TPL with its own reader.

```
0x00  u32 magic          0x0020AF30
0x04  u32 num_textures   1
0x08  u32 header_size    12
0x0C  u32 texture_offset  20     // -> TPL_Texture (offset, palette_offset)
0x10  u32 palette_offset  0
0x14  u16 height
0x16  u16 width
0x18  u32 format          6 (GX_TF_RGBA8)   // or 0 (I8), etc.
0x1C  u32 data_offset     64
0x20  u32 wrap_s          0 GX_CLAMP / 1 GX_REPEAT / 2 GX_MIRROR
0x24  u32 wrap_t          "
0x28  u32 min_filter      1 GX_LINEAR        // overridden on the custom-data path (§3)
0x2C  u32 mag_filter      1 GX_LINEAR
0x30  f32 lod_bias        0
0x34  u8  edge_lod        0
0x35  u8  min_lod         0
0x36  u8  max_lod         0
0x37  u8  unpacked        0
0x40  texels…             GX_GetTexBufferSize(w, h, fmt) bytes, 32-aligned (GX-tiled)
```

Texels are **GX-tiled** (not linear raster): 4×4-tile swizzling for RGBA8, etc.
`tools/png2tpl.py` is the reference encoder; `GX_GetTexBufferSize` gives the padded
byte size for a `(w, h, fmt)`.
