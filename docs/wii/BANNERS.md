# Wii banners, layouts & animation (general reference)

Reusable notes on the Wii `opening.bnr` / banner format and the libwiigui banner
renderer in `source/banner/`. This is engine-level knowledge that applies to any
banner/layout work in this codebase — not ROM-specific. For how the ROM launcher
*uses* this to synthesize channel icons and detail banners, see
[../features/ROM_ARTWORK.md](../features/ROM_ARTWORK.md).

---

## 1. The `.bnr` container

A Wii `opening.bnr` is nested archives:

```
IMET  +  outer U8 { /meta/{banner,icon,sound}.bin }
                         └ each *.bin = IMD5 + [LZ77] + inner U8 { /arc/{blyt,anim,timg} }
```

- `/arc/blyt/*.brlyt` — the static layout (panes, materials, textures).
- `/arc/anim/*.brlan` — the animations (keyframes driving pane/material fields).
- `/arc/timg/*.tpl` — the textures (see [GRAPHICS.md](GRAPHICS.md) for TPL).

### Loader shortcut (`source/utils/U8Archive.cpp`)

The loader's `U8Archive::FindU8Tag` **ignores IMET entirely** (it scans for the U8
magic) and **raw-copies uncompressed members**. Practical consequences for anyone
authoring `.bnr` files for this loader:

- You need an LZ77 **de**compressor but **no** compressor — inner archives may be
  stored uncompressed and the loader reads them fine.
- A repacker can place the outer U8 at offset 0 with no IMET and store members
  uncompressed; the loader still finds and loads them.

This is why the fork's banner toolchain ([../DEV_TOOLS.md](../DEV_TOOLS.md)) can
rebuild `.bnr` files in pure Python without an LZ77 encoder.

---

## 2. brlyt (layout) — binary reference

Big-endian. Header 16 B: `RLYT`, `0xFEFF0008`, filesize, `header_len (u16)`,
`section_count (u16)`. Then sections, each `{magic(4), size(4)}`-prefixed. A writer
must recompute filesize + section_count on write.

**Pane header** (offsets from the 8-byte section header):

| Offset | Field |
|---|---|
| `@8` | flags (bit0 visible; see §5 for the widescreen bit) |
| `@9` | origin (4 = centre; it's a 3×3 grid, see below) |
| `@10` | alpha |
| `@12` `[0x10]` | name |
| `@36` | translate (3×f32) |
| `@60` | scale (2×f32) |
| `@68` | width |
| `@72` | height |

Pane header ends at `0x4C` (`sizeof(Pane::Header)`). **pic1 extras:** vertex colours
`@0x4C [16]`, **material index** `u16 @0x5C`, `numUV @0x5E`, then UV coords.

**Material** (96 B in the stock banners): 64-B header = `name@0 [20]`,
`color_regs@20`, `color_constants@44`, `flags u32@60`; then `TextureMap@64` →
**tex_index `u16 @64`**, `TextureSrt@68 (20 B)`, `TexCoordGen@88`,
`ChannelControl@92`.

**Indirection chain:** pic1 → material **by index**; material → texture **by index**;
the fork's tooling swaps textures **by name**. `txl1`/`mat1` lists start with
`LytItemList {num u16, offset_to_first u16}` then name/offset tables measured from
just past it.

**Conventions:**
- origin 4 = centre; translate `T` is the pane-centre offset from the parent centre.
- Axes: **+x right, +y UP**.
- **z-order = section order** — a pane authored later draws on top.
- Pane origin byte is a 3×3 grid: `AlignHor = origin % 3`, `AlignVer = 2 − origin/3`
  (so 3 = left/centre, 4 = centre/centre, 5 = right/centre).

---

## 3. brlan (animation) — binary reference (`source/banner/Animator.cpp`)

Big-endian. Header 16 B: `RLAN`, `0xFEFF`, `0x0008`, filesize, `offset(0x10)`,
`section_count(1)`. One `pai1` section: 20-B header `{magic, size, frame_count u16,
loop u8, pad, file_count u16, animator_count u16, entry_offset u32}`, then an
animator-offset table at `entry_offset`.

- **Per animator** (a pane or a material): `name[20], tag_count u8, is_material u8,
  apad u16` + a tag-offset table.
- **Per tag** (one animation type): `anim_type (fourcc), channel_count u8, pad[3]` +
  a channel-offset table.
- **Per channel:** `KeyFrame_Header {index u8, target u8, data_type u8, pad,
  key_count u16, pad, offset u32}` then keys (data follows the 12-B header):
  hermite (`data_type 2`) = `frame, value, slope` ×f32; step (`1`) =
  `frame f32, d1 u8, d2 u8, pad`.

**Animation levers** (what to key for a given motion):

| Tag | target | Effect | data |
|---|---|---|---|
| `RLPA` (pane) | `0..9` = tx,ty,tz,rx,ry,rz,sx,sy,w,h | translate / rotate / scale / size | hermite |
| `RLVC` (pane) | `0x10` | pane **alpha** (fade / crossfade) | hermite, 0–255 |
| `RLVI` (pane) | — | visibility toggle | step, `d2` = visible |
| `RLTS` (material) | `0..4` = tx,ty,rot,sx,sy | texture scroll / scale | hermite |
| `RLTP` (material) | texmap index | **texture-pattern** flip-book: `d2` indexes the brlan's palette-name list → that texture (`Material::Apply`) | step |

**Key-sets.** `Layout::Load` binds one brlan as the **loop** animation into key-set 1
(loops `0..frame_count`), and an optional `*_Start.brlan` / `*_In.brlan` into key-set
0 as a one-shot intro. `Layout::AdvanceFrame` wraps at `frame_count`. A key-set-0
("Start") animation with no loop **holds its last value** — useful for an intro pan
that settles and stays. Alpha drives crossfades directly: each pic1 renders at its
own `header->alpha`.

---

## 4. Text panes & the Wii system font

- `txt1` panes render text with a font referenced by index into the layout's `fnl1`
  font list. `Layout::Load` binds `fnl1` entries — the Wii system font is
  `wbf1.brfna`, available wherever the banner path has loaded it.
- Textboxes have **no auto-wrap**: a long string draws clipped to the pane width.
  Wrap in code before setting the text if the string may overflow.

### ⚠ The Textbox material color-register trap

`Textbox::SetupGX` sets up a TEV stage that **lerps `color_regs[0] → color_regs[1]`
by glyph coverage**. If a text material's `color_regs[0]` (reg0) is **white**, the
whole textbox resolves toward white regardless of the glyphs — i.e. a white-on-white
smear that reads as *invisible*. A text material whose **reg0 is black** renders
white glyphs correctly.

This is a real, hard-to-diagnose engine behaviour: text can be fully opaque, drawn,
correctly positioned, with a valid string and loaded font, and still be invisible
purely because the cloned material had a white reg0. When cloning a text material for
a new pane, pick the `texmap=0` material whose `color_regs[0]` is `(0,0,0)`. The
stock banners ship **two** texmap=0 materials (e.g. `T_name` reg0=white vs the
`T_color` family reg0=black) — the difference is exactly this.

---

## 5. Widescreen (`FLAG_WIDESCREEN`) — scale, not crop

This renderer is **libwiigui's own** (`Layout::Render` → `Pane::Render` →
`QuadPane::Draw`), not the Wii system channel renderer, so widescreen behaves
specifically:

- The flag is **bit 2** (`FLAG_WIDESCREEN = 0x02` as a shift ⇒ value **`0x04`** in
  the pane `flags` byte). `Pane::GetWidescren()` tests `flags & (1 << 2)`.
- In 16:9, `Pane::Render` applies a **horizontal scale ×0.82** to a flagged pane
  (`Pane.cpp`: `ws_scale *= 0.82f; // should actually be 0.75?`). It does **not**
  crop. (0.75 = 128/170 would be exact; 0.82 is the shipped fudge.)
- After scaling a flagged pane, `Pane::Render` passes `widescreen = false` **down to
  its children**. So a **null group pane** (`pan1`) carrying the flag scales its
  whole subtree **once** about the group's pivot — every internal gap scales by the
  same factor, keeping relative spacing identical in 4:3 and 16:9. This is the native
  pattern (stock banners group related panes under flagged `pan1` nodes). Per-pane
  flagging of a cluster instead makes centres/gaps drift by pane width.
- **Crop comes from scissoring, not the flag.** The grid scissors each icon tile and
  the detail window scissors its canvas, so **scale + scissor together** reproduce
  the Nintendo channel-crop look: a pane authored wider than the aperture (e.g. 16:9
  full-bleed art) is squeezed ×0.82 in 16:9 to fill, and in 4:3 overflows and is
  centre-cropped by the scissor.

### Canvas sizes & the banner projection

- Icon canvas **128×96**; detail banner canvas **~608×456**.
- The banner has its **own** GX projection: `guOrtho` maps the 608-wide canvas onto
  the full 640 framebuffer, a horizontal magnification of **~1.0526** (640/608).
  Screen↔canvas for the banner is therefore `canvas_x = screen_x / 1.0526 − 304`
  (canvas x runs −304..+304). The main GUI / overlaid elements (e.g. favourite stars)
  live in a separate ~1:1 projection, so aligning a banner pane to a GUI element is
  not a straight matrix multiply — expect to calibrate on hardware.
