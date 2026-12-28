#!/usr/bin/env python3
"""rom_icon_build.py - build the ROM channel-icon layout + animation.

Operates in place on an unpacked rom_banner tree (bnrtool.py unpack). It rewrites
the icon member so the 128x96 channel tile has five named layers and a timed
looping animation, then self-validates by re-parsing exactly like the loader
(Layout::Load / Material::Load / Animator.cpp).

Five layers (pane / texture), z-order back -> front:
    P_Background / Background.tpl   solid, filled black at runtime
    P_Title      / Title.tpl        title screen, fills window      (stage 1)
    P_Screenshot / Screenshot.tpl   fills window, no zoom/pan        (stage 2)
    P_Console    / Console.tpl      32x32, bottom-right badge        (stage 1)
    P_Gamelogo   / Gamelogo.tpl     90% of window, centred, pop-in   (stage 3-4)

The C++ (OpeningBNR::CreateROMIcon) swaps each texture by name at runtime, so the
placeholder TPLs here are just valid stand-ins. Geometry/animation live here.

brlyt field offsets (big-endian), all relative to the 8-byte section header:
    pane common: flags@8 origin@9 alpha@10  name@12[0x10]  translate@36(3f)
                 scale@60(2f)  width@68(f)  height@72(f)   -> pane header end 0x4C
    pic1 extra:  vtxcolors@0x4C[16]  material_index u16 @0x5C  numUV u8 @0x5E
    material(96): Header 64 (name@0, flags u32@60); TextureMap@64 -> tex_index u16@64
    txl1/mat1:   LytItemList{u16 num, u16 offset_to_first} then (name offsets |
                 u32 mat offsets) measured from just past the LytItemList.

Usage: rom_icon_build.py <unpacked_dir>
"""
import os, sys, struct, json, random

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brlan
import png2tpl

FPS = 60
# timeline (frames) -------------------------------------------------------
# Stage 1: title (full window) + console badge (bottom-right). The console badge
#          fades out 0.5s BEFORE the title crossfades to the screenshot.
# Stage 2: screenshot fills the whole window (no zoom/pan), held 7s.
# Stage 3: 5s into the screenshot, the game logo pops in OVER the screenshot
#          (fade + scale overshoot to 100% window, settling to the 90% target).
# Stage 4: after the 7s, the screenshot fades to black; the logo holds over
#          black, then pops back OUT (the reverse of its pop-in) as the
#          title/console fade back in (loop).
S1_HOLD    = 4 * FPS         # title held full
FADE       = FPS // 2        # every crossfade (0.5s)
CON_LEAD   = FPS // 2        # console fades out this far before the title crossfade
SHOT_HOLD  = 7 * FPS         # screenshot visible
LOGO_DELAY = 5 * FPS         # after the screenshot appears, before the logo pops
POP        = 1 * FPS         # logo pop-in (and pop-out) duration
BLACK_HOLD = 2 * FPS         # logo held over black before popping out

T_TITLE_OUT = S1_HOLD                      # 240  title begins crossfade to shot
T_CON_OUT   = T_TITLE_OUT - CON_LEAD       # 180  console fully gone (1s earlier)
T_SHOT_FULL = S1_HOLD + FADE               # 270  screenshot full (crossfade done)
T_LOGO_IN   = T_SHOT_FULL + LOGO_DELAY     # 570  logo starts popping in
T_LOGO_POP  = T_LOGO_IN + POP // 2         # 600  scale overshoot peak (100% window)
T_LOGO_SET  = T_LOGO_IN + POP              # 630  logo settled at 90% target
T_SHOT_END  = T_SHOT_FULL + SHOT_HOLD      # 690  screenshot begins fade to black
T_BLACK     = T_SHOT_END + FADE            # 720  fully black, logo remains
T_HOLD_END  = T_BLACK + BLACK_HOLD         # 840  logo-over-black hold ends; pop-out starts
T_LOGO_OUT_PK = T_HOLD_END + POP // 2      # 870  pop-out scale overshoot peak
T_LOOP      = T_HOLD_END + POP             # 900  logo gone + title/console back; loop

# Logo pop: base pane is 90% of the window; scale overshoots to 100% of the
# window (1/0.9) then settles back to 1.0 (= the 90% target). Starts small for
# the pop feel (invisible until the fade-in, so the exact start value is cosmetic).
LOGO_WIN_FRAC = 0.9
POP_SCALE     = 1.0 / LOGO_WIN_FRAC        # 1.111  (90% pane -> 100% window)
POP_START     = 0.6

PANES = ["P_Background", "P_Title", "P_Screenshot", "P_Console", "P_Gamelogo"]
TEXS  = ["Background.tpl", "Title.tpl", "Screenshot.tpl", "Console.tpl", "Gamelogo.tpl"]
# geometry: (translate xyz, scale xy, size wh)   +y is UP, origin = centre
# Console badge sits bottom-right with an 8px border: base x = 64-16-5 = 43,
# y = -(48-16-5) = -27, then nudged 3px further left+up -> (40, -24).
# Game logo is 90% of the 128x96 window, centred.
LOGO_W = 128 * LOGO_WIN_FRAC                   # 115.2
LOGO_H = 96 * LOGO_WIN_FRAC                    # 86.4
GEO = {
    "P_Background": ((0, 0, 0), (1.0, 1.0), (128, 96)),
    "P_Title":      ((0, 0, 0), (1.0, 1.0), (128, 96)),
    "P_Screenshot": ((0, 0, 0), (1.0, 1.0), (128, 96)),   # fills window; no zoom/pan
    "P_Console":    ((40, -24, 0), (1.0, 1.0), (32, 32)),  # bottom-right, nudged left+up
    "P_Gamelogo":   ((0, 0, 0), (1.0, 1.0), (LOGO_W, LOGO_H)),  # centred; pop via brlan
}

# Fallback text panes (shown by the code when the logo / console image is absent;
# the game name / console name is rendered with the Wii system font). Each shares
# the alpha animation of its image twin, and sits at the same position but in a
# wider box so the text fits.
TEXT_PANES = ["T_Gamelogo", "T_Console"]       # twins of P_Gamelogo / P_Console
TEXT_TWIN  = {"T_Gamelogo": "P_Gamelogo", "T_Console": "P_Console"}
# make_txt gives both panes centre/centre origin + alignment (see note there), so
# the TRANSLATE is the centre point of the text. T_Gamelogo centres on the tile
# (matching the centred logo it replaces); T_Console sits at the bottom, centred
# (where the console badge would be). (Earlier the text appeared bottom-right
# because the cloned template was top-left origin + left aligned.)
TEXT_GEO = {
    "T_Gamelogo": ((0, 0, 0),   (1.0, 1.0), (118, 40)),   # tile centre
    "T_Console":  ((0, -32, 0), (1.0, 1.0), (84, 22)),    # bottom, centred
}
# Game names run long (e.g. "Metroid Fusion (D, F, E)") and the Textbox has no
# auto-wrap, so only a few glyphs fit across the 128px tile. A smaller font fits
# more of the name; 14px is a readable compromise on the tile.
TEXT_FONTSIZE = {"T_Gamelogo": 14.0, "T_Console": 18.0}
FONTS = ["wbf1.brfna"]                          # Wii system font (bound by Layout::Load)

# --- TV effect variant --------------------------------------------------------
# A flip-book "TV snow" layer (P_Effect) sits in z-order between the screenshot/
# title and the logo/console, overlaying the game imagery. Four logo-free noise
# frames are swapped by an RLTP (texture-pattern) step animation on the effect
# material, in a scrambled order so it reads as random static. The noise textures
# are filled at runtime like the other layers (generic art, same for every ROM).
# Scanlines are a later pass.
NOISE_TEXS   = ["Noise0.tpl", "Noise1.tpl", "Noise2.tpl", "Noise3.tpl"]
EFFECT_PANE  = "P_Effect"
EFFECT_GEO   = ((0, 0, 0), (1.0, 1.0), (128, 96))   # fills the tile
EFFECT_ALPHA = 22         # subtle overlay strength (0..255), tunable
NOISE_STEP   = 4          # swap the noise frame every N display frames
NOISE_SEED   = 0xC0FFEE   # deterministic scramble order

# A CRT vignette (dark grungy edges, transparent centre) sits ABOVE the noise but
# below the logo/console, so noise + vignette together form the "screen". It's a
# static RGBA overlay held at a constant alpha for the whole loop.
VIGNETTE_TEX   = "Vignette.tpl"
VIGNETTE_PANE  = "P_Vignette"
VIGNETTE_GEO   = ((0, 0, 0), (1.0, 1.0), (128, 96))
VIGNETTE_ALPHA = 255      # the PNG carries its own per-pixel alpha; 255 = full

# A soft gradient (the sysmenu TVSheet) that slowly scrolls via texture-SRT
# (RLTS), exactly like the stock channel animation. It sits above the noise and
# below the vignette. GRADIENT_SCROLL = texture-heights travelled over the whole
# loop; 1.0 wraps seamlessly at the loop point.
GRADIENT_TEX    = "Gradient.tpl"
GRADIENT_PANE   = "P_Gradient"
GRADIENT_GEO    = ((0, 0, 0), (1.0, 1.0), (128, 96))
GRADIENT_ALPHA  = 60       # overlay strength (0..255), tunable
GRADIENT_SCROLL = 1.0      # full texture-heights scrolled over the loop (seamless)
GRADIENT_RATE   = GRADIENT_SCROLL / T_LOOP  # texture-heights/frame; the scroll's constant speed

# The TV effect art is generic (identical for every ROM), so it is BAKED into the
# .bnr as real TPLs rather than filled at runtime like the per-ROM layers. Each
# entry: texture name -> (png under the art dir, GX format, wrap_s, wrap_t). The
# gradient wraps so its RLTS scroll tiles seamlessly.
TVFX_ART_DIR = "assets-src/tvfx"

# --- Dot-matrix effect variant ("dmg") ----------------------------------------
# A single baked grid layer (P_Grid) that fills the whole icon tile, sitting in
# z-order between the screenshot/title and the logo/console (same slot as the TV
# effect). First step: a full-screen dot-matrix/LCD grid overlay. The art is a
# pre-tiled full-tile PNG (generic to the family), so it is BAKED like the TV art
# rather than filled per-ROM. (There is no out-of-the-box static tiling knob -- the
# icon panes use a fixed 0..1 UV quad -- so the grid PNG is authored full-tile.)
DOTFX_ART_DIR = "assets-src/dotfx"
GRID_TEX   = "Grid.tpl"
GRID_PANE  = "P_Grid"
GRID_GEO   = ((0, 0, 0), (1.0, 1.0), (128, 96))   # fills the tile
GRID_ALPHA = 41           # 16% of 255 -- subtle overlay so the game art reads through

# An iridescent "rainbow" sheen band (full-width, hue across the width, soft gaussian
# edges) sits OVER the grid and slowly sweeps up and down the tile via an RLTS
# texture scroll -- like the glare on a glossy handheld LCD. The band texture tiles
# under REPEAT, and the scroll ping-pongs (down then back up) over the loop.
SHIMMER_TEX    = "Shimmer.tpl"
SHIMMER_PANE   = "P_Shimmer"
SHIMMER_GEO    = ((0, 0, 0), (1.0, 1.0), (128, 96))
SHIMMER_ALPHA  = 70        # overlay strength (0..255), tunable
# Vertical ping-pong: the band sweeps +/-SHIMMER_AMP texture-heights, kept near the
# centre (smaller amplitude). SHIMMER_CYCLES full down-up cycles over the loop; the
# scroll *speed* is 4*CYCLES*AMP / T_LOOP, so AMP and CYCLES are chosen with their
# product fixed (0.45) to hold the original one-cycle/0.45-amp speed while shrinking
# the travel. 0.225 amp x 2 cycles keeps the band within the middle ~45% of the tile.
SHIMMER_AMP    = 0.225
SHIMMER_CYCLES = 2

EFFECT_ART = {
    "Noise0.tpl":   ("tv_noise_0.png", png2tpl.I8,    png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    "Noise1.tpl":   ("tv_noise_1.png", png2tpl.I8,    png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    "Noise2.tpl":   ("tv_noise_2.png", png2tpl.I8,    png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    "Noise3.tpl":   ("tv_noise_3.png", png2tpl.I8,    png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    "Vignette.tpl": ("tv_vignette.png", png2tpl.RGBA8, png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    # RGBA8, not I8: GX replicates I8 intensity into alpha, so a dark gradient would be
    # near-transparent (invisible) on hardware. RGBA8 keeps alpha=255; pane alpha sets strength.
    "Gradient.tpl": ("tv_gradient.png", png2tpl.RGBA8, png2tpl.GX_REPEAT, png2tpl.GX_REPEAT),
    "Grid.tpl":     ("grid.png",       png2tpl.RGBA8, png2tpl.GX_CLAMP,  png2tpl.GX_CLAMP),
    "Shimmer.tpl":  ("shimmer.png",    png2tpl.RGBA8, png2tpl.GX_REPEAT, png2tpl.GX_REPEAT),
}


def variant_texs(variant):
    if variant == "tv":
        return TEXS + NOISE_TEXS + [VIGNETTE_TEX, GRADIENT_TEX]
    if variant == "dmg":
        return TEXS + [GRID_TEX, SHIMMER_TEX]
    return TEXS


def variant_pics(variant):
    """Pane z-order (pic1 section order) for a variant."""
    if variant == "tv":
        return ["P_Background", "P_Title", "P_Screenshot",
                EFFECT_PANE, GRADIENT_PANE, VIGNETTE_PANE, "P_Console", "P_Gamelogo"]
    if variant == "dmg":
        return ["P_Background", "P_Title", "P_Screenshot",
                GRID_PANE, SHIMMER_PANE, "P_Console", "P_Gamelogo"]
    return list(PANES)


# ---------------------------------------------------------------------------
# brlyt section walking (reuse the minimal model)
# ---------------------------------------------------------------------------
def sections(raw):
    _, _, _, hlen, cnt = struct.unpack_from(">IIIHH", raw, 0)
    out, pos = [], hlen
    for _ in range(cnt):
        magic = raw[pos:pos + 4]
        size = struct.unpack_from(">I", raw, pos + 4)[0]
        out.append((magic, raw[pos:pos + size]))
        pos += size
    return raw[:hlen], out


def find(secs, magic, nth=0):
    hits = [d for m, d in secs if m == magic]
    return hits[nth]


def pane_name(d):
    return d[12:28].split(b"\x00")[0].decode("ascii", "replace")


# ---------------------------------------------------------------------------
# builders for txl1 / mat1
# ---------------------------------------------------------------------------
def build_namelist(magic, names):
    """Build a txl1/fnl1 section (LytItemList + 8-byte string-offset entries +
    strings). Offsets are measured from just past the LytItemList."""
    n = len(names)
    entries = bytearray()
    strings = bytearray()
    str_base = n * 8
    for nm in names:
        entries += struct.pack(">II", str_base + len(strings), 0)
        strings += nm.encode("ascii") + b"\x00"
    body = struct.pack(">HH", n, 0) + bytes(entries) + bytes(strings)
    while len(body) % 4:
        body += b"\x00"
    return magic + struct.pack(">I", 8 + len(body)) + body


def build_mat1(mat_blobs):
    n = len(mat_blobs)
    arr_start = 12                         # section+12 (after hdr + LytItemList)
    cur = arr_start + n * 4
    offs, blobs = [], bytearray()
    for b in mat_blobs:
        offs.append(cur)
        blobs += b
        cur += len(b)
    body = struct.pack(">HH", n, 0) + b"".join(struct.pack(">I", o) for o in offs) + bytes(blobs)
    return b"mat1" + struct.pack(">I", 8 + len(body)) + body


def make_material(template96, name, tex_index, wrap_s=0, wrap_t=0):
    m = bytearray(template96)
    m[0:20] = name.encode("ascii")[:20].ljust(20, b"\x00")
    struct.pack_into(">H", m, 0x40, tex_index)     # TextureMap.tex_index  @0x40
    m[0x42] = wrap_s & 0xFF                          # TextureMap.wrap_s    @0x42
    m[0x43] = wrap_t & 0xFF                          # TextureMap.wrap_t    @0x43 (GX_REPEAT=1)
    return bytes(m)


def make_pic(template128, name, mat_index, geo):
    p = bytearray(template128)
    p[8] |= 0x01                                   # visible
    p[10] = 0xFF                                    # base alpha (brlan drives it)
    p[12:28] = name.encode("ascii")[:16].ljust(16, b"\x00")
    (tx, ty, tz), (sx, sy), (w, h) = geo
    struct.pack_into(">fff", p, 36, float(tx), float(ty), float(tz))
    struct.pack_into(">ff", p, 60, float(sx), float(sy))
    struct.pack_into(">ff", p, 68, float(w), float(h))
    struct.pack_into(">H", p, 0x5C, mat_index)      # material index
    # UV coords: 1 texcoord set, 4 corners (TL, TR, BL, BR). The template pane
    # ships bogus V=6.0 bottom coords, which squash the texture into the top ~1/6
    # of the quad and clamp-smear the last row down; rewrite a clean 0..1 quad.
    p[0x5E] = 1                                      # numUV (one set)
    for i, (u, v) in enumerate(((0.0, 0.0), (1.0, 0.0), (0.0, 1.0), (1.0, 1.0))):
        struct.pack_into(">ff", p, 0x60 + i * 8, u, v)
    return bytes(p)


def make_txt(template, name, geo, mat_index, font_index, font_size):
    """Clone a txt1 pane. txt1 extra starts at the common-header end (0x4C):
    material_index u16 @+4, font_index u16 @+6, font_size f32 @+24. The embedded
    string is left as-is -- the runtime always SetText()s a shown text pane."""
    p = bytearray(template)
    p[8] |= 0x01                                   # visible (code hides the unused twin)
    p[9] = 4                                         # pane origin = centre/centre
    p[10] = 0xFF                                    # base alpha (brlan drives it)
    p[12:28] = name.encode("ascii")[:16].ljust(16, b"\x00")
    (tx, ty, tz), (sx, sy), (w, h) = geo
    struct.pack_into(">fff", p, 36, float(tx), float(ty), float(tz))
    struct.pack_into(">ff", p, 60, float(sx), float(sy))
    struct.pack_into(">ff", p, 68, float(w), float(h))
    base = 0x4C
    struct.pack_into(">H", p, base + 4, mat_index)
    struct.pack_into(">H", p, base + 6, font_index)
    # Centre the text: pane origin (p[9]=4) + text_alignment (p[base+8]=4) =
    # centre/centre, so TEXT_GEO's translate is the text's centre point. (An
    # earlier attempt at this looked like it "vanished", but that was the dangling
    # text_list bug -- see Banner::swap; with that fixed, centre/centre renders.)
    p[base + 8] = 4
    struct.pack_into(">f", p, base + 24, float(font_size))
    return bytes(p)


def extract_text_templates(banner_raw):
    """Pull a known-good txt1 pane and a text material (texmap=0) out of the
    banner member, to clone into the icon layout.

    CRITICAL material choice: the text TEV (Textbox::SetupGX) lerps color_regs[0]
    -> color_regs[1] by glyph coverage, and the system font makes the whole text
    box opaque. The banner has two texmap=0 materials:
        T_name  color_regs[0].rgb = (255,255,255)  -> box resolves to solid white
                (an unreadable white smear; this was why the fallback "vanished")
        T_color color_regs[0].rgb = (0,0,0)        -> black box, white glyphs = readable
    So we MUST pick the one whose color_regs[0].rgb is black (the "background"
    colour), not simply the first texmap=0 material. Material::Header layout:
    name[0x14], color_regs[3] (GXColorS10, 8B each) @0x14, color_constants[4]
    @0x2C, flags u32 @0x3C.
    """
    _, secs = sections(banner_raw)
    txt_tpl = next(d for m, d in secs if m == b"txt1")       # first txt1 (geometry twin)
    mat1 = find(secs, b"mat1")
    mnum, moff = struct.unpack_from(">HH", mat1, 8)
    text_mats = []                                           # (is_black_bg, blob)
    for i in range(mnum):
        mo = struct.unpack_from(">I", mat1, 12 + moff + i * 4)[0]
        flags = struct.unpack_from(">I", mat1, mo + 60)[0]
        mend = (struct.unpack_from(">I", mat1, 12 + moff + (i + 1) * 4)[0]
                if i + 1 < mnum else len(mat1))
        if (flags & 0xF) != 0:                               # texture_map != 0 -> image material
            continue
        r, g, b = struct.unpack_from(">hhh", mat1, mo + 0x14)  # color_regs[0].rgb (s16)
        text_mats.append(((r, g, b) == (0, 0, 0), mat1[mo:mend]))
    if not text_mats:
        raise RuntimeError("no text material (texmap=0) found in banner member")
    # Prefer a black-background material (readable glyphs); fall back to the first.
    text_mat = next((m for black, m in text_mats if black), text_mats[0][1])
    return txt_tpl, text_mat


# ---------------------------------------------------------------------------
# the animation
# ---------------------------------------------------------------------------
def H(*pairs):
    """hermite keys with zero slope from (frame, value) pairs."""
    return [(f, v, 0.0) for f, v in pairs]


def alpha_channel(pairs):
    return brlan.Channel(brlan.T_ALPHA, H(*pairs), brlan.HERMITE)


def shimmer_scroll_keys():
    """Triangle-wave (frame, ty) keys for the shimmer band: SHIMMER_CYCLES full
    down-up cycles over the loop, alternating -/+ SHIMMER_AMP at each turn. The
    equal frame spacing keeps the scroll speed constant; the ends match (-AMP at 0
    and T_LOOP) so it loops seamlessly."""
    segs = 2 * SHIMMER_CYCLES
    return [(T_LOOP * i // segs, -SHIMMER_AMP if i % 2 == 0 else SHIMMER_AMP)
            for i in range(segs + 1)]


def noise_steps():
    """Scrambled RLTP step keys: a new noise-frame index every NOISE_STEP frames,
    never repeating the previous one, so the flip-book reads as random snow."""
    rng = random.Random(NOISE_SEED)
    keys, prev = [], -1
    for f in range(0, T_LOOP, NOISE_STEP):
        idx = rng.randrange(len(NOISE_TEXS))
        if idx == prev:
            idx = (idx + 1) % len(NOISE_TEXS)
        keys.append((f, 0, idx))
        prev = idx
    return keys


def build_anim(variant="base"):
    # Title: full in stage 1, crossfade out to the screenshot, stay hidden, then
    # fade back in at the loop (crossfading with the logo's pop-out).
    title_fade = [(0, 255), (T_TITLE_OUT, 255), (T_SHOT_FULL, 0),
                  (T_LOGO_OUT_PK, 0), (T_LOOP, 255)]

    # Console badge: like the title, but fades out 1s BEFORE the title crossfade;
    # fades back in with the title at the loop.
    console_fade = [(0, 255), (T_CON_OUT - FADE, 255), (T_CON_OUT, 0),
                    (T_LOGO_OUT_PK, 0), (T_LOOP, 255)]

    # Screenshot: crossfade in, hold 7s, fade to black. No zoom/pan.
    shot = brlan.Animator("P_Screenshot", [brlan.Tag(brlan.RLVC, [alpha_channel(
        [(0, 0), (T_TITLE_OUT, 0), (T_SHOT_FULL, 255),
         (T_SHOT_END, 255), (T_BLACK, 0), (T_LOOP, 0)])])])

    # Game logo: pops in over the screenshot (fade in + scale overshoot to 100%
    # window, settling to 90%), holds through the fade-to-black, then pops back
    # OUT as the exact reverse of the pop-in (scale overshoot then shrink + fade).
    logo_alpha = [(0, 0), (T_LOGO_IN, 0), (T_LOGO_POP, 255),
                  (T_LOGO_OUT_PK, 255), (T_LOOP, 0)]
    logo_scale = [(0, POP_START), (T_LOGO_IN, POP_START), (T_LOGO_POP, POP_SCALE),
                  (T_LOGO_SET, 1.0), (T_HOLD_END, 1.0), (T_LOGO_OUT_PK, POP_SCALE),
                  (T_LOOP, POP_START)]
    logo = brlan.Animator("P_Gamelogo", [
        brlan.Tag(brlan.RLVC, [alpha_channel(logo_alpha)]),
        brlan.Tag(brlan.RLPA, [
            brlan.Channel(brlan.T_SX, H(*logo_scale)),
            brlan.Channel(brlan.T_SY, H(*logo_scale)),
        ]),
    ])

    # Fallback text twins (no scale overshoot -- scaling system-font text reads
    # poorly). Both fade in together on the logo window: T_Gamelogo for the game
    # name, T_Console for the console name below it. (The console *image* badge
    # P_Console still uses console_fade / stage 1; only the text label rides the
    # logo timing, as requested.)
    console_text = brlan.Animator("T_Console", [brlan.Tag(brlan.RLVC, [alpha_channel(logo_alpha)])])
    logo_text = brlan.Animator("T_Gamelogo", [brlan.Tag(brlan.RLVC, [alpha_channel(logo_alpha)])])

    anims = [
        brlan.Animator("P_Title", [brlan.Tag(brlan.RLVC, [alpha_channel(title_fade)])]),
        brlan.Animator("P_Console", [brlan.Tag(brlan.RLVC, [alpha_channel(console_fade)])]),
        shot, logo,
        console_text, logo_text,
    ]

    palette_names = None
    if variant == "tv":
        # Effect layer: a subtle noise overlay that plays the ENTIRE loop at a
        # constant strength (no fade), sitting under the logo/console. The flicker
        # itself is the RLTP flip-book on the effect material.
        effect_alpha = [(0, EFFECT_ALPHA), (T_LOOP, EFFECT_ALPHA)]
        anims.append(brlan.Animator(EFFECT_PANE,
                     [brlan.Tag(brlan.RLVC, [alpha_channel(effect_alpha)])]))
        anims.append(brlan.Animator(EFFECT_PANE,
                     [brlan.Tag(brlan.RLTP, [brlan.Channel(0x00, noise_steps(),
                      data_type=brlan.STEP, index=0)])], is_material=True))
        # Vignette: static RGBA overlay, constant alpha for the whole loop.
        anims.append(brlan.Animator(VIGNETTE_PANE,
                     [brlan.Tag(brlan.RLVC, [alpha_channel(
                      [(0, VIGNETTE_ALPHA), (T_LOOP, VIGNETTE_ALPHA)])])]))
        # Gradient: constant alpha + a slow texture-SRT scroll (ty), like the stock
        # TVSheet. One full texture-height over the loop wraps seamlessly. Equal
        # endpoint slopes (= GRADIENT_RATE, not H()'s zero) collapse the Hermite to a
        # straight line, so the drift is constant speed with no ease in/out.
        anims.append(brlan.Animator(GRADIENT_PANE,
                     [brlan.Tag(brlan.RLVC, [alpha_channel(
                      [(0, GRADIENT_ALPHA), (T_LOOP, GRADIENT_ALPHA)])])]))
        anims.append(brlan.Animator(GRADIENT_PANE,
                     [brlan.Tag(brlan.RLTS, [brlan.Channel(0x01,
                      [(0, 0.0, GRADIENT_RATE), (T_LOOP, GRADIENT_SCROLL, GRADIENT_RATE)],
                      index=0)])],
                     is_material=True))
        palette_names = NOISE_TEXS

    if variant == "dmg":
        # Dot-matrix grid: a static baked overlay held at a constant alpha the whole
        # loop.
        anims.append(brlan.Animator(GRID_PANE,
                     [brlan.Tag(brlan.RLVC, [alpha_channel(
                      [(0, GRID_ALPHA), (T_LOOP, GRID_ALPHA)])])]))
        # Shimmer band: constant alpha + a slow vertical texture-SRT (ty) ping-pong,
        # so the rainbow sheen sweeps down then back up over the loop. Hermite keys
        # with zero slope ease at the turn-arounds, reading as a gentle drift.
        anims.append(brlan.Animator(SHIMMER_PANE,
                     [brlan.Tag(brlan.RLVC, [alpha_channel(
                      [(0, SHIMMER_ALPHA), (T_LOOP, SHIMMER_ALPHA)])])]))
        anims.append(brlan.Animator(SHIMMER_PANE,
                     [brlan.Tag(brlan.RLTS, [brlan.Channel(0x01,
                      H(*shimmer_scroll_keys()), index=0)])],
                     is_material=True))

    return brlan.build(T_LOOP, anims, loop=True, palette_names=palette_names)


# ---------------------------------------------------------------------------
# assemble the brlyt
# ---------------------------------------------------------------------------
def build_brlyt(src_raw, txt_tpl, text_mat, variant="base"):
    hdr, secs = sections(src_raw)
    lyt1 = find(secs, b"lyt1")
    pan1 = find(secs, b"pan1")          # RootPane
    pas1 = find(secs, b"pas1")
    pae1 = find(secs, b"pae1")
    grp1 = find(secs, b"grp1")
    pic_tpl = next(d for m, d in secs if m == b"pic1")
    mat1 = find(secs, b"mat1")
    first = struct.unpack_from(">I", mat1, 12)[0]
    mat_tpl = mat1[first:first + 96]

    # 5 image materials (one per texture) + 1 text material (texmap=0), index 5.
    text_mat_index = 5
    materials = [make_material(mat_tpl, PANES[i], i) for i in range(5)]
    text_material = bytearray(text_mat)
    text_material[0:20] = b"T_text".ljust(20, b"\x00")
    materials.append(bytes(text_material))

    texs = list(TEXS)
    # (pane, material_index) in z-order; base = pane i -> material i.
    pic_specs = [(PANES[i], i) for i in range(5)]
    if variant == "tv":
        # Append noise textures (indices 5..8) + a vignette texture (index 9), then
        # an effect material (texmap -> Noise0; RLTP swaps it among all four) and a
        # vignette material (texmap -> Vignette). Appending keeps every base
        # texture/material index unchanged.
        noise0_tex = len(TEXS)                            # 5
        texs += NOISE_TEXS                                # 5..8
        vignette_tex = len(texs); texs += [VIGNETTE_TEX]  # 9
        gradient_tex = len(texs); texs += [GRADIENT_TEX]  # 10
        eff_mat_index = len(materials)                    # 6 (after 5 image + 1 text)
        materials.append(make_material(mat_tpl, EFFECT_PANE, noise0_tex))
        vig_mat_index = len(materials)                    # 7
        materials.append(make_material(mat_tpl, VIGNETTE_PANE, vignette_tex))
        grad_mat_index = len(materials)                   # 8
        materials.append(make_material(mat_tpl, GRADIENT_PANE, gradient_tex,
                                       png2tpl.GX_REPEAT, png2tpl.GX_REPEAT))  # scroll wraps
        # z-order: noise over screenshot, then gradient, then vignette; all under
        # the logo/console.
        pic_specs.insert(3, (EFFECT_PANE, eff_mat_index))
        pic_specs.insert(4, (GRADIENT_PANE, grad_mat_index))
        pic_specs.insert(5, (VIGNETTE_PANE, vig_mat_index))
    if variant == "dmg":
        # Baked grid texture (index 5) + shimmer texture (index 6) and their
        # materials, inserted over the screenshot and under the logo/console (grid
        # under shimmer). Base indices stay unchanged.
        grid_tex = len(TEXS)                              # 5
        texs += [GRID_TEX]
        shimmer_tex = len(texs); texs += [SHIMMER_TEX]    # 6
        grid_mat_index = len(materials)                   # 6 (after 5 image + 1 text)
        materials.append(make_material(mat_tpl, GRID_PANE, grid_tex))
        shimmer_mat_index = len(materials)                # 7
        materials.append(make_material(mat_tpl, SHIMMER_PANE, shimmer_tex,
                                       png2tpl.GX_REPEAT, png2tpl.GX_REPEAT))  # scroll wraps
        pic_specs.insert(3, (GRID_PANE, grid_mat_index))
        pic_specs.insert(4, (SHIMMER_PANE, shimmer_mat_index))

    geo = dict(GEO)
    geo[EFFECT_PANE] = EFFECT_GEO
    geo[VIGNETTE_PANE] = VIGNETTE_GEO
    geo[GRADIENT_PANE] = GRADIENT_GEO
    geo[GRID_PANE] = GRID_GEO
    geo[SHIMMER_PANE] = SHIMMER_GEO
    pics = [make_pic(pic_tpl, nm, mi, geo[nm]) for nm, mi in pic_specs]
    txts = [make_txt(txt_tpl, name, TEXT_GEO[name], text_mat_index, 0, TEXT_FONTSIZE[name])
            for name in TEXT_PANES]

    out_secs = ([lyt1, build_namelist(b"txl1", texs), build_namelist(b"fnl1", FONTS),
                 build_mat1(materials), pan1, pas1] + pics + txts + [pae1, grp1])
    body = b"".join(out_secs)
    out = bytearray(hdr) + body
    struct.pack_into(">I", out, 8, len(out))        # filesize
    struct.pack_into(">H", out, 14, len(out_secs))  # section_count
    return bytes(out)


# ---------------------------------------------------------------------------
# validation - mirror the loader so we catch mistakes without a Wii
# ---------------------------------------------------------------------------
def validate(brlyt, brlan_raw, variant="base"):
    hdr, secs = sections(brlyt)
    exp_texs = variant_texs(variant)
    exp_pics = variant_pics(variant)
    n_img = 5                                   # base image materials (tex_index i)
    # textures
    txl1 = find(secs, b"txl1")
    tnum, toff = struct.unpack_from(">HH", txl1, 8)
    name_base = 12
    texs = []
    for i in range(tnum):
        o = struct.unpack_from(">I", txl1, name_base + toff + i * 8)[0]
        s = txl1[name_base + o:txl1.index(b"\x00", name_base + o)].decode("ascii")
        texs.append(s)
    assert texs == exp_texs, ("texture list", texs)
    # materials: 5 image materials (tex_index i) + 1 text material (texmap=0) [+ 1
    # effect material (texmap=1 -> first noise texture) for tv].
    mat1 = find(secs, b"mat1")
    mnum, moff = struct.unpack_from(">HH", mat1, 8)
    exp_mnum = {"tv": 9, "dmg": 8}.get(variant, 6)
    assert mnum == exp_mnum, ("material count", mnum)
    for i in range(n_img):
        mo = struct.unpack_from(">I", mat1, 12 + moff + i * 4)[0]
        assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 1  # texture_map == 1
        ti = struct.unpack_from(">H", mat1, mo + 0x40)[0]               # TextureMap.tex_index
        assert ti == i, ("material %d -> tex %d" % (i, ti))
    mo = struct.unpack_from(">I", mat1, 12 + moff + 5 * 4)[0]
    assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 0, "text material texmap!=0"
    if variant == "tv":
        n_noise = len(NOISE_TEXS)
        for mi, exp_ti, label in ((6, len(TEXS), "effect"),                  # -> Noise0
                                  (7, len(TEXS) + n_noise, "vignette"),      # -> Vignette
                                  (8, len(TEXS) + n_noise + 1, "gradient")): # -> Gradient
            mo = struct.unpack_from(">I", mat1, 12 + moff + mi * 4)[0]
            assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 1, "%s material texmap!=1" % label
            ti = struct.unpack_from(">H", mat1, mo + 0x40)[0]
            assert ti == exp_ti, ("%s material -> tex %d" % (label, ti))
    if variant == "dmg":
        for mi, exp_ti, label in ((6, len(TEXS), "grid"),             # -> Grid
                                  (7, len(TEXS) + 1, "shimmer")):      # -> Shimmer
            mo = struct.unpack_from(">I", mat1, 12 + moff + mi * 4)[0]
            assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 1, "%s material texmap!=1" % label
            ti = struct.unpack_from(">H", mat1, mo + 0x40)[0]
            assert ti == exp_ti, ("%s material -> tex %d" % (label, ti))
    # font list binds the system font
    fnl1 = find(secs, b"fnl1")
    fnum, foff = struct.unpack_from(">HH", fnl1, 8)
    fo = struct.unpack_from(">I", fnl1, 12 + foff)[0]
    font0 = fnl1[12 + fo:fnl1.index(b"\x00", 12 + fo)].decode("ascii")
    assert fnum == 1 and font0 == FONTS[0], ("font list", fnum, font0)
    # image panes (pic1) and fallback text panes (txt1)
    pics = [pane_name(d) for m, d in secs if m == b"pic1"]
    txts = [pane_name(d) for m, d in secs if m == b"txt1"]
    assert pics == exp_pics, ("pic order", pics)
    assert txts == TEXT_PANES, ("txt order", txts)
    for m, d in secs:
        if m == b"pic1":
            assert struct.unpack_from(">H", d, 0x5C)[0] < mnum
        if m == b"txt1":
            assert struct.unpack_from(">H", d, 0x4C + 4)[0] == 5         # text material
            assert struct.unpack_from(">H", d, 0x4C + 6)[0] < fnum       # font index
    # animation refers only to existing panes/materials
    a = brlan.parse(brlan_raw)
    allowed = set(exp_pics) | set(TEXT_PANES)
    for anim in a["animators"]:
        assert anim["name"] in allowed, ("anim pane", anim["name"])
    assert a["frame_count"] == T_LOOP
    if variant == "tv":
        assert a["palettes"] == NOISE_TEXS, ("palette names", a["palettes"])
    return texs, a


def main():
    argv = sys.argv[1:]
    art_dir = None
    if "--art-dir" in argv:
        art_dir = argv[argv.index("--art-dir") + 1]
    args = [a for a in argv if not a.startswith("-") and a != art_dir]
    if len(args) < 1 or len(args) > 2:
        print(__doc__); sys.exit(1)
    root = args[0]
    variant = args[1] if len(args) == 2 else "base"
    if variant not in ("base", "tv", "dmg"):
        print("unknown variant %r (expected base|tv|dmg)" % variant); sys.exit(1)
    if art_dir is None:                              # default art dir follows the variant
        art_dir = DOTFX_ART_DIR if variant == "dmg" else TVFX_ART_DIR
    blyt_dir = os.path.join(root, "icon", "arc", "blyt")
    anim_dir = os.path.join(root, "icon", "arc", "anim")
    timg_dir = os.path.join(root, "icon", "arc", "timg")

    src = open(os.path.join(blyt_dir, "icon.brlyt"), "rb").read()
    banner = open(os.path.join(root, "banner", "arc", "blyt", "banner.brlyt"), "rb").read()
    txt_tpl, text_mat = extract_text_templates(banner)
    brlyt = build_brlyt(src, txt_tpl, text_mat, variant)
    anim = build_anim(variant)

    texs, parsed = validate(brlyt, anim, variant)

    open(os.path.join(blyt_dir, "icon.brlyt"), "wb").write(brlyt)
    open(os.path.join(anim_dir, "icon.brlan"), "wb").write(anim)
    # Textures: BAKE the generic effect art (EFFECT_ART) as real TPLs from the art
    # dir; for the per-ROM layers (screenshot/title/logo/console/background), keep a
    # placeholder TPL that CreateROMIcon overwrites at runtime.
    existing = [f for f in os.listdir(timg_dir) if f.endswith(".tpl")]
    tpl_tpl = open(os.path.join(timg_dir, existing[0]), "rb").read()
    for f in existing:
        os.remove(os.path.join(timg_dir, f))
    baked = []
    for t in texs:
        art = EFFECT_ART.get(t)
        png = os.path.join(art_dir, art[0]) if art else None
        if art and os.path.exists(png):
            tpl, (w, h) = png2tpl.png_to_tpl(png, art[1], art[2], art[3])
            open(os.path.join(timg_dir, t), "wb").write(tpl)
            baked.append("%s(%dx%d)" % (t, w, h))
        else:
            open(os.path.join(timg_dir, t), "wb").write(tpl_tpl)   # per-ROM placeholder

    # the icon member's file list in the manifest must match the new tree
    mpath = os.path.join(root, "manifest.json")
    manifest = json.load(open(mpath))
    files = (["/arc/blyt/icon.brlyt", "/arc/anim/icon.brlan"]
             + ["/arc/timg/" + t for t in texs])
    for member in manifest["members"]:
        if member.get("name") == "icon.bin":
            member["files"] = files
    json.dump(manifest, open(mpath, "w"), indent=2)

    print("icon.brlyt %d bytes, icon.brlan %d bytes, %d textures (variant=%s)"
          % (len(brlyt), len(anim), len(texs), variant))
    if baked:
        print("baked: %s" % ", ".join(baked))
    print("validation OK: panes=%s text=%s loop=%d"
          % (",".join(variant_pics(variant)), ",".join(TEXT_PANES), parsed["frame_count"]))


if __name__ == "__main__":
    main()
