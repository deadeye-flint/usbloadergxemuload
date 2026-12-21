#!/usr/bin/env python3
"""rom_icon_build.py - build the ROM channel-icon layout + animation.

Operates in place on an unpacked rom_banner tree (bnrtool.py unpack). It rewrites
the icon member so the 128x96 channel tile has five named layers and a timed
looping animation, then self-validates by re-parsing exactly like the loader
(Layout::Load / Material::Load / Animator.cpp).

Five layers (pane / texture), z-order back -> front:
    P_Background / Background.tpl   solid, filled black at runtime
    P_Title      / Title.tpl        title screen, fills window      (stage 1)
    P_Screenshot / Screenshot.tpl   1.3x, pans left                 (stage 2-3)
    P_Console    / Console.tpl      32x32, bottom half              (stage 4)
    P_Gamelogo   / Gamelogo.tpl     top half, full width            (stage 4)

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
S1_HOLD   = 5 * FPS          # title fullscreen
FADE      = FPS // 2         # every crossfade
PAN       = 3 * FPS          # screenshot pan
S4_HOLD   = 4 * FPS          # logo + console over black

T_TITLE_OUT   = S1_HOLD                       # 300
T_SHOT_IN     = S1_HOLD                        # screenshot fades in as title fades out
T_SHOT_FULL   = S1_HOLD + FADE                 # 330
T_PAN_END     = T_SHOT_FULL + PAN              # 510
T_S4_IN       = T_PAN_END                      # console/logo fade in
T_S4_FULL     = T_PAN_END + FADE               # 540
T_S4_END      = T_S4_FULL + S4_HOLD            # 780
T_LOOP        = T_S4_END + FADE                 # 810

# screenshot pan: 1.3x over a 128-wide window -> +/-19.2 px centre offset
SHOT_SCALE = 1.3
PAN_X = (128 * SHOT_SCALE - 128) / 2.0         # 19.2

PANES = ["P_Background", "P_Title", "P_Screenshot", "P_Console", "P_Gamelogo"]
TEXS  = ["Background.tpl", "Title.tpl", "Screenshot.tpl", "Console.tpl", "Gamelogo.tpl"]
# geometry: (translate xyz, scale xy, size wh)   +y is UP, origin = centre
GEO = {
    "P_Background": ((0, 0, 0), (1.0, 1.0), (128, 96)),
    "P_Title":      ((0, 0, 0), (1.0, 1.0), (128, 96)),
    "P_Screenshot": ((0, 0, 0), (1.0, 1.0), (128, 96)),   # scale/pan come from brlan
    "P_Console":    ((0, -24, 0), (1.0, 1.0), (32, 32)),
    "P_Gamelogo":   ((0, 24, 0), (1.0, 1.0), (128, 38)),
}

# Fallback text panes (shown by the code when the logo / console image is absent;
# the game name / console name is rendered with the Wii system font). Each shares
# the alpha animation of its image twin, and sits at the same position but in a
# wider box so the text fits.
TEXT_PANES = ["T_Gamelogo", "T_Console"]       # twins of P_Gamelogo / P_Console
TEXT_TWIN  = {"T_Gamelogo": "P_Gamelogo", "T_Console": "P_Console"}
TEXT_GEO = {
    "T_Gamelogo": ((0, 24, 0), (1.0, 1.0), (120, 34)),
    "T_Console":  ((0, -22, 0), (1.0, 1.0), (120, 24)),
}
# Game names run long (e.g. "Metroid Fusion (D, F, E)") and the Textbox has no
# auto-wrap, so a long name's ends clip against the 128px tile scissor -- but the
# centred middle stays legible. Keep the font big enough to actually read on the
# tile (12px vanished); the detail-banner title pane uses 27px for reference.
TEXT_FONTSIZE = {"T_Gamelogo": 20.0, "T_Console": 18.0}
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
    p[9] = 4                                        # pane origin = centre/centre
    p[10] = 0xFF                                    # base alpha (brlan drives it)
    p[12:28] = name.encode("ascii")[:16].ljust(16, b"\x00")
    (tx, ty, tz), (sx, sy), (w, h) = geo
    struct.pack_into(">fff", p, 36, float(tx), float(ty), float(tz))
    struct.pack_into(">ff", p, 60, float(sx), float(sy))
    struct.pack_into(">ff", p, 68, float(w), float(h))
    base = 0x4C
    struct.pack_into(">H", p, base + 4, mat_index)
    struct.pack_into(">H", p, base + 6, font_index)
    # text_alignment = centre/centre: the banner template ships left-aligned
    # top-left-origin text (good for "Coded by:" rows), which here drew the game
    # name from the tile centre off the right edge, so only its first glyphs
    # survived the 128px tile scissor. Centre both so the name is centred.
    p[base + 8] = 4
    struct.pack_into(">f", p, base + 24, float(font_size))
    return bytes(p)


def extract_text_templates(banner_raw):
    """Pull a known-good txt1 pane and a text material (texmap=0) out of the
    banner member, to clone into the icon layout."""
    _, secs = sections(banner_raw)
    txt_tpl = next(d for m, d in secs if m == b"txt1")       # first txt1 (T_name)
    mat1 = find(secs, b"mat1")
    mnum, moff = struct.unpack_from(">HH", mat1, 8)
    text_mat = None
    for i in range(mnum):
        mo = struct.unpack_from(">I", mat1, 12 + moff + i * 4)[0]
        flags = struct.unpack_from(">I", mat1, mo + 60)[0]
        mend = (struct.unpack_from(">I", mat1, 12 + moff + (i + 1) * 4)[0]
                if i + 1 < mnum else len(mat1))
        if (flags & 0xF) == 0:                               # texture_map == 0 -> text material
            text_mat = mat1[mo:mend]
            break
    if text_mat is None:
        raise RuntimeError("no text material (texmap=0) found in banner member")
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
    title = brlan.Animator("P_Title", [brlan.Tag(brlan.RLVC, [alpha_channel(
        [(0, 255), (T_TITLE_OUT, 255), (T_SHOT_FULL, 0), (T_S4_END, 0), (T_LOOP, 255)])])])

    shot = brlan.Animator("P_Screenshot", [
        brlan.Tag(brlan.RLVC, [alpha_channel(
            [(0, 0), (T_TITLE_OUT, 0), (T_SHOT_FULL, 255), (T_PAN_END, 255), (T_S4_FULL, 0), (T_LOOP, 0)])]),
        brlan.Tag(brlan.RLPA, [
            brlan.Channel(brlan.T_X, H((0, PAN_X), (T_SHOT_FULL, PAN_X), (T_PAN_END, -PAN_X), (T_LOOP, PAN_X))),
            brlan.Channel(brlan.T_SX, H((0, SHOT_SCALE), (T_LOOP, SHOT_SCALE))),
            brlan.Channel(brlan.T_SY, H((0, SHOT_SCALE), (T_LOOP, SHOT_SCALE))),
        ]),
    ])

    # stage-4 fade shared by the console + logo panes and their fallback-text twins
    s4_fade = [(0, 0), (T_PAN_END, 0), (T_S4_FULL, 255), (T_S4_END, 255), (T_LOOP, 0)]

    def fader(name):
        return brlan.Animator(name, [brlan.Tag(brlan.RLVC, [alpha_channel(s4_fade)])])

    return brlan.build(T_LOOP, [
        title, shot,
        fader("P_Console"), fader("P_Gamelogo"),
        fader("T_Console"), fader("T_Gamelogo"),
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
