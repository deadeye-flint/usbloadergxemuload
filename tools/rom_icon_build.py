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
import os, sys, struct, json

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brlan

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


def make_material(template96, name, tex_index):
    m = bytearray(template96)
    m[0:20] = name.encode("ascii")[:20].ljust(20, b"\x00")
    struct.pack_into(">H", m, 0x40, tex_index)     # TextureMap.tex_index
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


def build_anim():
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

    return brlan.build(T_LOOP, [
        brlan.Animator("P_Title", [brlan.Tag(brlan.RLVC, [alpha_channel(title_fade)])]),
        brlan.Animator("P_Console", [brlan.Tag(brlan.RLVC, [alpha_channel(console_fade)])]),
        shot, logo,
        console_text, logo_text,
    ], loop=True)


# ---------------------------------------------------------------------------
# assemble the brlyt
# ---------------------------------------------------------------------------
def build_brlyt(src_raw, txt_tpl, text_mat):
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

    pics = [make_pic(pic_tpl, PANES[i], i, GEO[PANES[i]]) for i in range(5)]
    txts = [make_txt(txt_tpl, name, TEXT_GEO[name], text_mat_index, 0, TEXT_FONTSIZE[name])
            for name in TEXT_PANES]

    out_secs = ([lyt1, build_namelist(b"txl1", TEXS), build_namelist(b"fnl1", FONTS),
                 build_mat1(materials), pan1, pas1] + pics + txts + [pae1, grp1])
    body = b"".join(out_secs)
    out = bytearray(hdr) + body
    struct.pack_into(">I", out, 8, len(out))        # filesize
    struct.pack_into(">H", out, 14, len(out_secs))  # section_count
    return bytes(out)


# ---------------------------------------------------------------------------
# validation - mirror the loader so we catch mistakes without a Wii
# ---------------------------------------------------------------------------
def validate(brlyt, brlan_raw):
    hdr, secs = sections(brlyt)
    # textures
    txl1 = find(secs, b"txl1")
    tnum, toff = struct.unpack_from(">HH", txl1, 8)
    name_base = 12
    texs = []
    for i in range(tnum):
        o = struct.unpack_from(">I", txl1, name_base + toff + i * 8)[0]
        s = txl1[name_base + o:txl1.index(b"\x00", name_base + o)].decode("ascii")
        texs.append(s)
    assert texs == TEXS, ("texture list", texs)
    # materials: 5 image materials (tex_index i) + 1 text material (texmap=0).
    mat1 = find(secs, b"mat1")
    mnum, moff = struct.unpack_from(">HH", mat1, 8)
    assert mnum == 6, ("material count", mnum)
    for i in range(5):
        mo = struct.unpack_from(">I", mat1, 12 + moff + i * 4)[0]
        assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 1  # texture_map == 1
        ti = struct.unpack_from(">H", mat1, mo + 0x40)[0]               # TextureMap.tex_index
        assert ti == i, ("material %d -> tex %d" % (i, ti))
    mo = struct.unpack_from(">I", mat1, 12 + moff + 5 * 4)[0]
    assert (struct.unpack_from(">I", mat1, mo + 60)[0] & 0xF) == 0, "text material texmap!=0"
    # font list binds the system font
    fnl1 = find(secs, b"fnl1")
    fnum, foff = struct.unpack_from(">HH", fnl1, 8)
    fo = struct.unpack_from(">I", fnl1, 12 + foff)[0]
    font0 = fnl1[12 + fo:fnl1.index(b"\x00", 12 + fo)].decode("ascii")
    assert fnum == 1 and font0 == FONTS[0], ("font list", fnum, font0)
    # image panes (pic1) and fallback text panes (txt1)
    pics = [pane_name(d) for m, d in secs if m == b"pic1"]
    txts = [pane_name(d) for m, d in secs if m == b"txt1"]
    assert pics == PANES, ("pic order", pics)
    assert txts == TEXT_PANES, ("txt order", txts)
    for m, d in secs:
        if m == b"pic1":
            assert struct.unpack_from(">H", d, 0x5C)[0] < mnum
        if m == b"txt1":
            assert struct.unpack_from(">H", d, 0x4C + 4)[0] == 5         # text material
            assert struct.unpack_from(">H", d, 0x4C + 6)[0] < fnum       # font index
    # animation refers only to existing panes
    a = brlan.parse(brlan_raw)
    for anim in a["animators"]:
        assert anim["name"] in PANES + TEXT_PANES, ("anim pane", anim["name"])
    assert a["frame_count"] == T_LOOP
    return texs, a


def main():
    if len(sys.argv) != 2:
        print(__doc__); sys.exit(1)
    root = sys.argv[1]
    blyt_dir = os.path.join(root, "icon", "arc", "blyt")
    anim_dir = os.path.join(root, "icon", "arc", "anim")
    timg_dir = os.path.join(root, "icon", "arc", "timg")

    src = open(os.path.join(blyt_dir, "icon.brlyt"), "rb").read()
    banner = open(os.path.join(root, "banner", "arc", "blyt", "banner.brlyt"), "rb").read()
    txt_tpl, text_mat = extract_text_templates(banner)
    brlyt = build_brlyt(src, txt_tpl, text_mat)
    anim = build_anim()

    texs, parsed = validate(brlyt, anim)

    open(os.path.join(blyt_dir, "icon.brlyt"), "wb").write(brlyt)
    open(os.path.join(anim_dir, "icon.brlan"), "wb").write(anim)
    # placeholder TPLs: clone any existing tpl into the five new names
    existing = [f for f in os.listdir(timg_dir) if f.endswith(".tpl")]
    tpl_tpl = open(os.path.join(timg_dir, existing[0]), "rb").read()
    for f in existing:
        os.remove(os.path.join(timg_dir, f))
    for t in TEXS:
        open(os.path.join(timg_dir, t), "wb").write(tpl_tpl)

    # the icon member's file list in the manifest must match the new tree
    mpath = os.path.join(root, "manifest.json")
    manifest = json.load(open(mpath))
    files = (["/arc/blyt/icon.brlyt", "/arc/anim/icon.brlan"]
             + ["/arc/timg/" + t for t in TEXS])
    for member in manifest["members"]:
        if member.get("name") == "icon.bin":
            member["files"] = files
    json.dump(manifest, open(mpath, "w"), indent=2)

    print("icon.brlyt %d bytes, icon.brlan %d bytes, %d textures" % (len(brlyt), len(anim), len(texs)))
    print("validation OK: panes=%s text=%s loop=%d"
          % (",".join(PANES), ",".join(TEXT_PANES), parsed["frame_count"]))


if __name__ == "__main__":
    main()
