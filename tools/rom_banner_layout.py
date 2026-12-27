#!/usr/bin/env python3
"""rom_banner_layout.py - derive the ROM channel layout from custom_banner.

Reads an unpacked custom_banner tree (see bnrtool.py unpack), rewrites the
icon/banner brlyt pane geometry into a ROM-specific layout, and writes the
result to a new tree ready for `bnrtool.py repack`.

Why edit the stock template instead of authoring a brlyt from scratch: the
loader swaps every texture/text at runtime by *name* (OpeningBNR.cpp), so we
must keep the pane/texture names it references -- Iconpng.tpl, HBLogo.tpl,
bg.tpl, HBPic.tpl, T_PF, T_name, etc. Only geometry (position/size/scale,
visibility, z-order) changes here.

brlyt pane header (big-endian), relative to the 8-byte section header:
    0x00 flags u8 (bit0 = visible)   0x04 name[0x10]
    0x1C translate Vec3f             0x34 scale Vec2f
    0x3C width f32                   0x40 height f32

Usage: rom_banner_layout.py <src_unpacked_dir> <dst_unpacked_dir>
"""
import os, sys, shutil, struct

PANE_MAGICS = (b"pan1", b"pic1", b"txt1", b"bnd1", b"wnd1")


# ---------------------------------------------------------------------------
# minimal brlyt section model
# ---------------------------------------------------------------------------
class Section:
    __slots__ = ("magic", "data")  # data includes the 8-byte section header

    def __init__(self, magic, data):
        self.magic = magic
        self.data = bytearray(data)

    @property
    def name(self):
        if self.magic in PANE_MAGICS:
            return self.data[12:28].split(b"\x00")[0].decode("ascii", "replace")
        return ""


class Brlyt:
    def __init__(self, raw):
        self.hdr = bytearray(raw[:16])
        (magic, self.bom, self.version, self.filesize,
         self.hlen, self.seccount) = struct.unpack_from(">IHHIHH", raw, 0)
        assert raw[:4] == b"RLYT"
        self.sections = []
        pos = self.hlen
        for _ in range(self.seccount):
            size = struct.unpack_from(">I", raw, pos + 4)[0]
            self.sections.append(Section(raw[pos:pos + 4], raw[pos:pos + size]))
            pos += size

    def pane(self, name):
        for s in self.sections:
            if s.magic in PANE_MAGICS and s.name == name:
                return s
        raise KeyError(name)

    def set_geo(self, name, translate=None, scale=None, size=None, visible=None):
        s = self.pane(name)
        if translate is not None:
            struct.pack_into(">fff", s.data, 8 + 0x1C, *translate)
        if scale is not None:
            struct.pack_into(">ff", s.data, 8 + 0x34, *scale)
        if size is not None:
            struct.pack_into(">ff", s.data, 8 + 0x3C, *size)
        if visible is not None:
            if visible:
                s.data[8] |= 0x01
            else:
                s.data[8] &= ~0x01

    def reorder(self, name_order):
        """Reorder the named sibling panes into the given order, in place
        within the span they currently occupy (z-order = section order)."""
        idxs = [i for i, s in enumerate(self.sections)
                if s.magic in PANE_MAGICS and s.name in name_order]
        assert len(idxs) == len(name_order), "panes not all found/siblings"
        span = idxs  # must be contiguous for a clean swap
        assert span == list(range(span[0], span[0] + len(span))), "not contiguous"
        wanted = sorted((self.sections[i] for i in span),
                        key=lambda s: name_order.index(s.name))
        self.sections[span[0]:span[0] + len(span)] = wanted

    # -- material lookup & solid-colour rect insertion ----------------------
    # A pic1 pane whose material has texture_map==0 is filled by the renderer
    # with its 4 vertex colours (Material::ApplyTevStages, texture_map==0 branch
    # -> rasterised colour). All-equal corners => solid fill; differing corners
    # => Gouraud gradient. The stock banner template already ships two
    # texture-less materials ("T_color", "T_name"), so we can add a coloured
    # rect by reusing one of them -- no mat1 surgery, no texture, no MEM2 cost.
    def material_index(self, name):
        """Index of a material (by name) within the mat1 list, or raise."""
        for s in self.sections:
            if s.magic != b"mat1":
                continue
            d = s.data
            num, off1 = struct.unpack_from(">HH", d, 8)
            tbl = 12 + off1
            for i in range(num):
                moff = struct.unpack_from(">I", d, tbl + i * 4)[0]
                nm = d[moff:moff + 20].split(b"\x00")[0].decode("ascii", "replace")
                if nm == name:
                    return i
            break
        raise KeyError(name)

    def _child_span(self, parent_name):
        """(pas_idx, pae_idx) bracketing parent_name's children in self.sections.
        z-order within is section order: right after pas1 = behind siblings,
        just before the matching pae1 = in front of them."""
        pi = next((i for i, s in enumerate(self.sections)
                   if s.magic in PANE_MAGICS and s.name == parent_name), None)
        if pi is None:
            raise KeyError(parent_name)
        assert self.sections[pi + 1].magic == b"pas1", "parent has no child group"
        depth = 0
        for j in range(pi + 1, len(self.sections)):
            m = self.sections[j].magic
            if m == b"pas1":
                depth += 1
            elif m == b"pae1":
                depth -= 1
                if depth == 0:
                    return pi + 1, j
        raise ValueError("unbalanced pas1/pae1 under " + parent_name)

    def build_solid_rect(self, name, translate, size, rgba,
                         material="T_color", origin=4, alpha=255,
                         scale=(1.0, 1.0)):
        """Return a leaf pic1 Section filled with a solid colour (rgba 0-255)
        via the 4 vertex colours + a texture-less material. Does not insert."""
        mi = self.material_index(material)
        tx, ty = translate[0], translate[1]
        tz = translate[2] if len(translate) > 2 else 0.0
        r, g, b, a = rgba
        d = bytearray(0x60)                           # Pane::Header(0x4C)+QuadPane(0x14)
        struct.pack_into(">II", d, 0, 0x70696331, 0x60)   # 'pic1', size
        d[8] = 0x01                                    # flags: visible
        d[9] = origin
        d[10] = alpha
        nm = name.encode("ascii")[:16]
        d[12:12 + len(nm)] = nm
        struct.pack_into(">fff", d, 0x24, tx, ty, tz)  # translate
        struct.pack_into(">fff", d, 0x30, 0.0, 0.0, 0.0)  # rotate
        struct.pack_into(">ff", d, 0x3C, scale[0], scale[1])
        struct.pack_into(">ff", d, 0x44, float(size[0]), float(size[1]))  # w,h
        for i in range(4):                             # 4 vertex colours
            d[0x4C + i * 4:0x50 + i * 4] = bytes((r, g, b, a))
        struct.pack_into(">H", d, 0x5C, mi)            # material_index
        d[0x5E] = 0                                    # tex_coord_count
        return Section(b"pic1", d)

    def add_solid_rect(self, name, translate, size, rgba,
                       parent="RootPane", on_top=True, **kw):
        """Insert a solid-colour pic1 as a child of parent (see build_solid_rect).
        Drawn in front of existing siblings when on_top, behind otherwise."""
        pas, pae = self._child_span(parent)
        self.sections.insert(pae if on_top else pas + 1,
                             self.build_solid_rect(name, translate, size, rgba, **kw))

    # -- building a clean layout from the template ------------------------------
    # We reuse the stock template (keeps lyt1 canvas, fonts, the texture-less
    # T_color/T_name materials) but strip its pane tree and rebuild it flat under
    # RootPane. Image panes get fresh runtime-filled textures (append_texture +
    # append_material_textured); each such texture ALSO needs a placeholder .tpl
    # file in banner/arc/timg/ (see compose_clean_banner driver), else
    # Texture::Apply early-returns on a NULL header and never binds the runtime
    # image.
    def strip_children(self, parent="RootPane"):
        pas, pae = self._child_span(parent)
        del self.sections[pas + 1:pae]

    def _txl1(self):
        for s in self.sections:
            if s.magic == b"txl1":
                return s
        raise KeyError("txl1")

    def texture_names(self):
        s = self._txl1(); d = s.data
        num = struct.unpack_from(">H", d, 8)[0]
        out = []
        for i in range(num):
            foff = struct.unpack_from(">I", d, 12 + i * 8)[0]
            out.append(d[12 + foff:].split(b"\x00")[0].decode("ascii"))
        return out

    def append_texture(self, name):
        """Add a texture name to txl1 (idempotent); return its index."""
        names = self.texture_names()
        if name in names:
            return names.index(name)
        names.append(name)
        num = len(names)
        entries = bytearray(num * 8)
        blob = bytearray()
        for i, nm in enumerate(names):                 # foff relative to p+12
            struct.pack_into(">II", entries, i * 8, num * 8 + len(blob), 0)
            blob += nm.encode("ascii") + b"\x00"
        body = struct.pack(">HH", num, 0) + bytes(entries) + bytes(blob)
        while (8 + len(body)) % 4:
            body += b"\x00"
        self._txl1().data = bytearray(b"txl1" + struct.pack(">I", 8 + len(body)) + body)
        return num - 1

    def _material_blocks(self, s):
        d = s.data
        num = struct.unpack_from(">H", d, 8)[0]
        offs = [struct.unpack_from(">I", d, 12 + i * 4)[0] for i in range(num)]
        blocks = []
        for o in offs:
            end = min([x for x in offs if x > o] + [len(d)])
            blocks.append(bytearray(d[o:end]))
        return blocks

    def append_material_textured(self, name, tex_index, clone_from=0, wrap=(0, 0)):
        """Append a textured material by cloning an existing one (default the
        first, a 1-texture material) and overriding name + TextureMap.tex_index.
        Material-internal offsets are self-relative, so moving blocks is safe."""
        s = self.sections[next(i for i, x in enumerate(self.sections)
                               if x.magic == b"mat1")]
        blocks = self._material_blocks(s)
        src = bytearray(blocks[clone_from])            # 0x40 hdr + TextureMap[0] at 0x40
        nm = name.encode("ascii")[:19]
        src[0:20] = nm + b"\x00" * (20 - len(nm))
        struct.pack_into(">H", src, 0x40, tex_index)   # TextureMap.tex_index
        src[0x42], src[0x43] = wrap                    # wrap_s, wrap_t
        blocks.append(src)
        num = len(blocks)
        table = bytearray(num * 4)
        body = bytearray()
        cur = 12 + num * 4
        for i, blk in enumerate(blocks):
            while cur % 4:
                cur += 1; body += b"\x00"
            struct.pack_into(">I", table, i * 4, cur)
            body += blk; cur += len(blk)
        data = bytearray(b"mat1\x00\x00\x00\x00" + struct.pack(">HH", num, 0)
                         + bytes(table) + bytes(body))
        while len(data) % 4:
            data += b"\x00"
        struct.pack_into(">I", data, 4, len(data))
        s.data = data
        return num - 1

    def clone_pane(self, src_name, new_name, translate=None, size=None,
                   material=None, scale=None, visible=True, alpha=None,
                   vertex_white=False, font_size=None, text_height=None):
        """Return a Section cloned from an existing pane with overrides. Keeps
        the source's texcoords (pic1) / text buffer (txt1) so the clone is valid
        without rebuilding those. vertex_white forces opaque-white vertex colours
        so a textured pane shows its texture untinted."""
        src = self.pane(src_name)
        d = bytearray(src.data)
        nm = new_name.encode("ascii")[:16]
        d[12:28] = nm + b"\x00" * (16 - len(nm))
        if translate is not None:
            tz = translate[2] if len(translate) > 2 else 0.0
            struct.pack_into(">fff", d, 8 + 0x1C, translate[0], translate[1], tz)
        if scale is not None:
            struct.pack_into(">ff", d, 8 + 0x34, *scale)
        if size is not None:
            struct.pack_into(">ff", d, 8 + 0x3C, float(size[0]), float(size[1]))
        d[8] = (d[8] | 1) if visible else (d[8] & ~1)
        if alpha is not None:
            d[10] = alpha
        if src.magic == b"pic1":
            if material is not None:
                struct.pack_into(">H", d, 0x5C, material)
            if vertex_white:
                for i in range(4):
                    d[0x4C + i * 4:0x50 + i * 4] = b"\xff\xff\xff\xff"
        elif src.magic == b"txt1":        # Textbox::Header: font_size @0x64, height @0x68
            if font_size is not None:
                struct.pack_into(">f", d, 0x64, float(font_size))
            if text_height is not None:
                struct.pack_into(">f", d, 0x68, float(text_height))
        return Section(src.magic, d)

    def insert_children(self, sections, parent="RootPane"):
        """Insert the given child Sections (z-order = list order) as the children
        of parent, replacing nothing (appended at the front-most position)."""
        pas, pae = self._child_span(parent)
        self.sections[pae:pae] = sections

    def serialize(self):
        body = b"".join(bytes(s.data) for s in self.sections)
        out = bytearray(self.hdr) + body
        struct.pack_into(">I", out, 4 + 4, len(out))  # filesize field @0x08
        struct.pack_into(">H", out, 4 + 4 + 4 + 2, len(self.sections))  # seccount
        return bytes(out)


def edit_file(path, fn):
    b = Brlyt(open(path, "rb").read())
    fn(b)
    open(path, "wb").write(b.serialize())


# ---------------------------------------------------------------------------
# the ROM layout
# ---------------------------------------------------------------------------
def rom_icon(b):
    """DEPRECATED for the shipped banner: the animated 5-layer channel icon is
    now built by rom_icon_build.py (which rewrites icon.brlyt + icon.brlan). This
    old 3-pane geometry pass is kept only for reference / the non-animated path.

    128x96 channel tile: full-bleed preview with the logo overlaid on top."""
    # Preview image fills the whole tile.
    b.set_geo("P_Iconpng", translate=(0, 0, 0), scale=(1.0, 1.0), size=(128, 96))
    # Logo sits over the lower third, drawn last so it is on top of the screenshot.
    # NOTE: this pane's W:H aspect is what the code pads logos to (CreateROMIcon
    # reads it via GetIconPaneAspect("P_HBLogo")), so resizing it here changes the
    # letterbox/pillarbox target automatically -- no code change needed.
    b.set_geo("P_HBLogo", translate=(0, -30, 0), scale=(1.0, 1.0), size=(104, 28))
    b.reorder(["P_background", "P_Iconpng", "P_HBLogo"])


def rom_banner(b):
    """Detail-window banner: enlarge the preview image for a screenshot look."""
    # HBPic is the preview; give it a bigger, screenshot-proportioned quad.
    # (Runtime also multiplies by Settings.GCBannerScale.)
    b.set_geo("HBPic", size=(220, 150))
    b.set_geo("HBPicSha", size=(220, 150))


# ---------------------------------------------------------------------------
# the clean ROM banner, built from scratch (Phase A layout)
# ---------------------------------------------------------------------------
# Coordinates come from the design brief in top-left px; converted to brlyt
# centre-origin (+y up) via tx = X + W/2 - 304, ty = 228 - (Y + H/2) on the
# 608x456 canvas. Image panes are runtime-filled by texture name (see
# CreateROMBanner, Phase C); solid rects + the label use the stock texture-less
# materials.
BANNER_RUNTIME_TEX = ["Screenshot.tpl", "Cover.tpl", "EmuLogo.tpl",
                      "Players.tpl", "Rating.tpl"]


def _clean_banner_brlyt(b):
    # 1) runtime textures + one textured material each (cloned from material 0)
    mat = {}
    for t in BANNER_RUNTIME_TEX:
        ti = b.append_texture(t)
        mat[t] = b.append_material_textured(t[:-4], ti)   # "Screenshot", ...
    # 2) clone image/text panes from the template BEFORE stripping it
    img = lambda name, src_tex, T, size: b.clone_pane(
        "HBPic", name, translate=T, size=size, scale=(1.0, 1.0),
        material=mat[src_tex], vertex_white=True)
    children = [
        img("P_Screenshot", "Screenshot.tpl", (0, 0, 0),       (608, 456)),
        img("P_Cover",      "Cover.tpl",      (-154, 108, 0),  (180, 180)),
        img("P_EmuLogo",    "EmuLogo.tpl",    (213.5, 190.2, 0), (95, 35.625)),
        b.build_solid_rect("P_RateBg",    (195, -63, 0),  (18, 62),  (0, 0, 0, 255)),
        img("P_Players",    "Players.tpl",    (195, -63, 0),   (16, 60)),
        img("P_Rating",     "Rating.tpl",     (240, -63, 0),   (48, 60)),
        b.build_solid_rect("P_RateLabelBg", (239, -87.5, 0), (46, 13), (0, 0, 0, 255)),
        b.clone_pane("T_name", "P_RateLabel", translate=(239, -87.5, 0),
                     size=(46, 13), scale=(1.0, 1.0),
                     font_size=11.0, text_height=13.0),
    ]
    # 3) strip the stock tree and install our flat children under RootPane
    b.strip_children("RootPane")
    b.insert_children(children, "RootPane")


# Animation (Phase B). The detail banner plays banner_Start.brlan once (key_set
# 0) then would loop banner_Loop.brlan (key_set 1); we ship no loop, so after the
# intro each pane HOLDS its last value (Animator::SetFrame only touches the
# current key_set -- an empty loop set leaves panes untouched). Animator values
# are absolute (ProcessHermiteKey), so these drive the pane translate directly.
SHOT_PAN_END = 300          # 5 s @ 60 fps: screenshot pans up and holds
LOGO_IN_PEAK = 48           # logo overshoot frame
LOGO_IN_END = 60            # 1 s: logo settled


def _banner_start_brlan():
    import brlan
    # P_Screenshot: ty 0 -> +112 (moves up until its bottom reaches y=344).
    screenshot = brlan.Animator("P_Screenshot", [brlan.Tag(brlan.RLPA, [
        brlan.Channel(brlan.T_Y, [(0, 0.0, 0.0), (SHOT_PAN_END, 112.0, 0.0)])])])
    # P_Cover: tx from off the left edge, slight overshoot past the final x, settle.
    cover = brlan.Animator("P_Cover", [brlan.Tag(brlan.RLPA, [
        brlan.Channel(brlan.T_X, [(0, -440.0, 0.0), (LOGO_IN_PEAK, -134.0, 0.0),
                                  (LOGO_IN_END, -154.0, 0.0),
                                  (SHOT_PAN_END, -154.0, 0.0)])])])
    return brlan.build(SHOT_PAN_END, [screenshot, cover], loop=False)


def compose_clean_banner(tree_dir):
    """Rewrite an unpacked banner tree into the clean ROM layout: edit
    banner.brlyt, author banner_Start.brlan, drop placeholder .tpl files for the
    new runtime textures, and fix manifest.json so bnrtool repack picks up the
    new files (and drops the stock loop/fade brlans we no longer use)."""
    import json
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    anim_dir = os.path.join(tree_dir, "banner", "arc", "anim")
    timg = os.path.join(tree_dir, "banner", "arc", "timg")
    placeholder = os.path.join(timg, "HBPic.tpl")       # any valid TPL works
    man_path = os.path.join(tree_dir, "manifest.json")
    man = json.load(open(man_path))
    member = next(m for m in man["members"] if m["name"] == "banner.bin")

    # runtime textures + placeholders
    for t in BANNER_RUNTIME_TEX:
        shutil.copyfile(placeholder, os.path.join(timg, t))
        rel = "/arc/timg/" + t
        if rel not in member["files"]:
            member["files"].append(rel)

    # our intro; drop the stock loop + unused fade animations
    open(os.path.join(anim_dir, "banner_Start.brlan"), "wb").write(_banner_start_brlan())
    drop = ["/arc/anim/banner_Loop.brlan", "/arc/anim/main fade in.brlan",
            "/arc/anim/main fade out.brlan"]
    member["files"] = [f for f in member["files"] if f not in drop]
    for f in drop:
        fp = os.path.join(tree_dir, "banner", f.strip("/"))
        if os.path.exists(fp):
            os.remove(fp)
    if "/arc/anim/banner_Start.brlan" not in member["files"]:
        member["files"].append("/arc/anim/banner_Start.brlan")

    json.dump(man, open(man_path, "w"), indent=2)
    edit_file(os.path.join(tree_dir, "banner", "arc", "blyt", "banner.brlyt"),
              _clean_banner_brlyt)


# ---------------------------------------------------------------------------
# inspection (so later sessions can see current geometry before editing)
# ---------------------------------------------------------------------------
def dump_brlyt(path):
    """Print the pane tree of one .brlyt with geometry, in section (z) order.

    Coordinate conventions (confirmed from the stock banner):
      * origin 4 = centre; T is the pane centre offset from its parent centre.
      * +x = right, +y = UP  (so a lower pane has a negative y).
      * z-order = section order: a pane drawn later renders ON TOP.
      * icon canvas 128x96 (Wii channel icon); banner canvas ~608x456.
    """
    d = open(path, "rb").read()
    b = Brlyt(d)
    print("== %s  (%d sections, %d bytes)" % (path, len(b.sections), len(d)))
    depth = 0
    for i, s in enumerate(b.sections):
        if s.magic == b"pae1":
            depth -= 1
        if s.magic in PANE_MAGICS:
            dd = s.data
            vis = dd[8] & 1
            tx, ty, tz = struct.unpack_from(">fff", dd, 8 + 0x1C)
            sx, sy = struct.unpack_from(">ff", dd, 8 + 0x34)
            w, h = struct.unpack_from(">ff", dd, 8 + 0x3C)
            print("  [%2d] %s%-4s %-16s vis=%d T=(%.0f,%.0f) S=(%.2f,%.2f) WH=(%.0f,%.0f)"
                  % (i, "  " * depth, s.magic.decode(), s.name, vis, tx, ty, sx, sy, w, h))
        if s.magic == b"pas1":
            depth += 1


USAGE = (
    "usage:\n"
    "  rom_banner_layout.py dump   <unpacked_dir|file.brlyt>   # inspect geometry\n"
    "  rom_banner_layout.py <src_unpacked_dir> <dst_unpacked_dir>  # apply ROM layout\n"
)


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "compose":
        compose_clean_banner(sys.argv[2])
        print("clean banner composed in", sys.argv[2])
        return
    if len(sys.argv) >= 2 and sys.argv[1] == "dump":
        target = sys.argv[2]
        if os.path.isdir(target):
            for lyt in ("icon/arc/blyt/icon.brlyt", "banner/arc/blyt/banner.brlyt"):
                p = os.path.join(target, lyt)
                if os.path.exists(p):
                    dump_brlyt(p)
        else:
            dump_brlyt(target)
        return
    if len(sys.argv) != 3:
        print(USAGE); sys.exit(1)
    src, dst = sys.argv[1], sys.argv[2]
    if os.path.exists(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst)
    edit_file(os.path.join(dst, "icon", "arc", "blyt", "icon.brlyt"), rom_icon)
    edit_file(os.path.join(dst, "banner", "arc", "blyt", "banner.brlyt"), rom_banner)
    print("ROM layout written to", dst)


if __name__ == "__main__":
    main()
