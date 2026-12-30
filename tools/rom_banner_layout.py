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
import os, sys, random, shutil, struct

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
                         scale=(1.0, 1.0), widescreen=False):
        """Return a leaf pic1 Section filled with a solid colour (rgba 0-255)
        via the 4 vertex colours + a texture-less material. Does not insert."""
        mi = self.material_index(material)
        tx, ty = translate[0], translate[1]
        tz = translate[2] if len(translate) > 2 else 0.0
        r, g, b, a = rgba
        d = bytearray(0x60)                           # Pane::Header(0x4C)+QuadPane(0x14)
        struct.pack_into(">II", d, 0, 0x70696331, 0x60)   # 'pic1', size
        d[8] = 0x01 | (0x04 if widescreen else 0)      # flags: visible (+widescreen)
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

    @staticmethod
    def build_pan(name, translate, size, origin=4, widescreen=False, alpha=255):
        """Return a null pan1 group pane (Pane::Header only, draws nothing). Wrap its
        children between pas1/pae1 sections (see child_group). A widescreen pan1 scales
        its whole subtree once about its translate point -- Pane::Render passes
        widescreen=false to the children -- so group members must NOT carry the flag."""
        tx, ty = translate[0], translate[1]
        tz = translate[2] if len(translate) > 2 else 0.0
        d = bytearray(0x4C)                               # Pane::Header
        struct.pack_into(">II", d, 0, 0x70616E31, 0x4C)   # 'pan1', size
        d[8] = 0x01 | (0x04 if widescreen else 0)          # visible (+widescreen)
        d[9] = origin
        d[10] = alpha
        nm = name.encode("ascii")[:16]
        d[12:12 + len(nm)] = nm
        struct.pack_into(">fff", d, 0x24, tx, ty, tz)      # translate
        struct.pack_into(">fff", d, 0x30, 0.0, 0.0, 0.0)   # rotate
        struct.pack_into(">ff", d, 0x3C, 1.0, 1.0)         # scale
        struct.pack_into(">ff", d, 0x44, float(size[0]), float(size[1]))  # w,h
        return Section(b"pan1", d)

    @staticmethod
    def child_group(group_pane, children):
        """[group_pane, pas1, *children, pae1] -- a parent pane followed by its bracketed
        child subtree, in section order (the brlyt hierarchy is pure pas1/pae1 nesting)."""
        pas = Section(b"pas1", struct.pack(">II", 0x70617331, 8))
        pae = Section(b"pae1", struct.pack(">II", 0x70616531, 8))
        return [group_pane, pas] + list(children) + [pae]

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
                   vertex_white=False, font_size=None, text_height=None,
                   tex_scale=None, widescreen=False, origin=None):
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
        d[8] = (d[8] | 0x04) if widescreen else (d[8] & ~0x04)  # FLAG_WIDESCREEN
        if origin is not None:
            d[9] = origin                                       # 3x3 grid: AlignHor=o%3
        if alpha is not None:
            d[10] = alpha
        if src.magic == b"pic1":
            if material is not None:
                struct.pack_into(">H", d, 0x5C, material)
            if vertex_white:
                for i in range(4):
                    d[0x4C + i * 4:0x50 + i * 4] = b"\xff\xff\xff\xff"
            # scale the 4 texcoords (UV) under REPEAT wrap: a scalar tiles both axes
            # equally (tv noise 2x2 -> 2.0); a (sx, ty) tuple tiles per-axis (dmg
            # grid: a 6px cell over 608x456 -> (608/6, 456/6)).
            if tex_scale is not None and d[0x5E] >= 1 and len(d) >= 0x80:
                ss, ts = (tex_scale, tex_scale) if isinstance(tex_scale, (int, float)) else tex_scale
                for i in range(4):
                    s, t = struct.unpack_from(">ff", d, 0x60 + i * 8)
                    struct.pack_into(">ff", d, 0x60 + i * 8, s * ss, t * ts)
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
BANNER_RUNTIME_TEX = ["Screenshot.tpl", "Cover.tpl", "Studio.tpl", "EmuLogo.tpl",
                      "Players.tpl", "Rating.tpl", "SystemIcon.tpl"]

# --- TV effect variant --------------------------------------------------------
# Reuses the icon's baked effect art (assets-src/tvfx). Flip-book + scroll mirror
# rom_icon_build (RLTP texture palette + RLTS texture scroll). The noise is tiled
# 2x2 (one copy per screen quarter) via a single P_Effect pane with UV 0..2 +
# REPEAT wrap, so each copy is only ~2.4x upscaled instead of ~4.75x full-screen;
# gradient + vignette are smooth and just stretch full-screen. The effect runs in
# BOTH key sets (Start intro + Loop) so it plays during the intro and forever.
TVFX_DIR = "assets-src/tvfx"
DOTFX_DIR = "assets-src/dotfx"
# tpl name -> (source png, fmt, wrap_s, wrap_t); fmt 1=I8 6=RGBA8, wrap 0=CLAMP 1=REPEAT
TV_EFFECT_TEX = {
    "Noise0.tpl":   ("tv_noise_0.png", 1, 1, 1),
    "Noise1.tpl":   ("tv_noise_1.png", 1, 1, 1),
    "Noise2.tpl":   ("tv_noise_2.png", 1, 1, 1),
    "Noise3.tpl":   ("tv_noise_3.png", 1, 1, 1),
    # RGBA8 (not I8): GX samples I8 intensity into the ALPHA channel too, so a dark
    # I8 gradient is also near-transparent on hardware (invisible). RGBA8 keeps the
    # luminance in RGB with alpha=255; the pane base alpha (GRADIENT_ALPHA) sets strength.
    "Gradient.tpl": ("tv_gradient.png", 6, 1, 1),
    "Vignette.tpl": ("tv_vignette.png", 6, 0, 0),
}
# dmg: a tiny 4x4 grid cell tiled to fill via REPEAT (keeps cells at native 4px
# instead of upscaling a full-tile grid), plus the icon's shimmer band. Both are
# pow2 (4x4 / 128x128): GX_REPEAT wraps on a pow2 bitmask, so a non-pow2 cell/scroll
# tiles compressed-and-duplicated on hardware (see docs/wii/GRAPHICS.md §1 pow2 note).
DMG_EFFECT_TEX = {
    "Grid.tpl":    ("biggridpatttern.png", 6, 1, 1),   # RGBA8, REPEAT (tiled 4px cells, pow2)
    "Shimmer.tpl": ("shimmer.png",         6, 1, 1),   # RGBA8, REPEAT (128x128 pow2 scroll)
}
EFFECT_TEX = {"tv": TV_EFFECT_TEX, "dmg": DMG_EFFECT_TEX}
EFFECT_DIR = {"tv": TVFX_DIR, "dmg": DOTFX_DIR}
NOISE_TEXS = ["Noise0.tpl", "Noise1.tpl", "Noise2.tpl", "Noise3.tpl"]
EFFECT_ALPHA = 22         # noise overlay strength (0..255)
GRADIENT_ALPHA = 60
VIGNETTE_ALPHA = 255      # the PNG carries its own per-pixel alpha
GRID_ALPHA = 14           # dot-matrix grid overlay (~5.5%; reduced a further 30% from 20)
GRID_CELL = 4             # biggridpatttern is 4x4 (pow2) -> tile at native 4px cells
GRID_W = 832              # grid pane width: wider than the 608 canvas so that after
                          # the widescreen flag squeezes X (~0.82) it still covers the
                          # full 16:9 screen; UV scales with it to keep square cells
SHOT_W = 811              # screenshot pane width: 16:9 of the 456px canvas height
                          # (608 x 4/3). Flagged + this width -> fills in 16:9, the
                          # window scissor centre-crops to 4:3 in 4:3 mode
SHIMMER_ALPHA = 39        # 30% less opaque than 56 (lets the game art read through)
SHIMMER_AMP = 0.15        # ping-pong travel (texture-heights, +/-)
SHIMMER_CYCLES = 3        # down-up cycles per period. 3 (not 2) so the half-period is
                          # 150 and the Start set's last frame (SHOT_PAN_END=300 = 2 half-
                          # periods) lands on a -AMP trough with zero velocity -- exactly
                          # the Loop set's frame-0 value, so the Start->Loop handoff is
                          # seamless (no shimmer jump when the screenshot pan ends). Speed
                          # is kept identical to the old CYCLES=2 by holding CYC*AMP=0.45
                          # (AMP dropped 0.225->0.15); the travel is slightly subtler.
SHIMMER_PERIOD = 900      # frames per full ping-pong (speed = 4*CYC*AMP/PERIOD);
                          # 900 = 1/3 the original 300-frame speed
NOISE_STEP = 4            # swap the noise frame every N frames
NOISE_SEED = 0xC0FFEE
NOISE_TILE = (3.0, 2.0)   # noise tiling: 3x horizontal, 2x vertical (finer grain)
NOISE_HEIGHT = 346        # noise covers only the top band (the visible screenshot
                          # region; the screenshot settles with its bottom at ~344px)
TV_LOOP = 900             # effect loop length (frames); 900 = icon loop -> same slow drift
GRADIENT_SCROLL = 1.0     # texture-heights scrolled per loop (seamless under REPEAT)
# Constant scroll speed in texture-heights/frame. The gradient drifts at this rate in
# BOTH the intro and the loop (no ease): keys use this as the Hermite slope at both ends,
# which collapses the cubic to a straight line (Animator.cpp HermiteKeyHandler::GetFrame).
# Matches the icon's rate (1 height / 900f). The loop scrolls exactly 1.0 (integer) so it
# wraps seamlessly under REPEAT; the loop starts at the phase the intro left off.
GRADIENT_RATE = GRADIENT_SCROLL / TV_LOOP


def _clean_banner_brlyt(b, variant="base"):
    # 1) runtime textures + one textured material each (cloned from material 0)
    mat = {}
    for t in BANNER_RUNTIME_TEX:
        ti = b.append_texture(t)
        mat[t] = b.append_material_textured(t[:-4], ti)   # "Screenshot", ...
    # 2) clone image/text panes from the template BEFORE stripping it
    # Logos/text/badges AND the screenshot all carry the widescreen flag so they keep
    # their proportions in 16:9 (Pane::Render squeezes X ~0.82). The full-bleed
    # screenshot is authored 16:9 (SHOT_W x 456) so the flag fills the screen in 16:9
    # while the BannerWindow scissor centre-crops it to 4:3 in 4:3 mode (Nintendo
    # channel behaviour). Effects stay unflagged (fine to stretch).
    img = lambda name, src_tex, T, size, origin=None, alpha=None, ws=True: b.clone_pane(
        "HBPic", name, translate=T, size=size, scale=(1.0, 1.0),
        material=mat[src_tex], vertex_white=True, widescreen=ws, origin=origin,
        alpha=alpha)
    screenshot = img("P_Screenshot", "Screenshot.tpl", (0, 0, 0), (SHOT_W, 456))
    # Content that sits UNDER the TV effect (so it reads as part of the "screen").
    # P_Studio (publisher logo, behind P_EmuLogo) mirrors the right cluster on the LEFT:
    # LEFT-origin (origin 3 = left/centre, AlignHor=0) so its left edge is the anchor
    # and the 16:9 squeeze shrinks it rightward from a fixed left edge. Its left edge is
    # aligned with the LEFTMOST favorite star and its top with the PEGI logo top:
    #  - leftmost star (SINGLE_LINEA) left border = screen-x 24; the banner projection
    #    magnifies canvas[-304,+304]->screen[0,640] (x1.0526), so screen-x 24 = canvas_x
    #    24/1.0526 - 304 ~= -281; nudged a further 3px left (screen-x 21) -> canvas_x
    #    ~= -284 -> translate.x (= left edge with left origin) = -284.
    #  - TOP = PEGI top. The rating row sits in the N_RateGroup group at ty -70 (old -63
    #    nudged down 7), so PEGI top = -70 + 60/2 = -40; the 31-tall studio pane (3px
    #    taller than before, growing downward) has centre-origin y = -40 - 31/2 = -55.5.
    #    Top stays locked to the PEGI top; moves in lockstep with the row.
    LO = 3
    content = [
        img("P_Cover",      "Cover.tpl",      (-154, 108, 0),  (180, 180)),
        # Twin text pane over the cover: the last cover fallback (cover -> title ->
        # logo art, then this game-name text). Hidden by default; CreateROMBanner
        # shows exactly one of P_Cover / P_CoverText. Cloned from the stock
        # texture-less T_name txt1 so it needs no texture/material surgery.
        b.clone_pane("T_name", "P_CoverText", translate=(-154, 108, 0),
                     size=(180, 180), scale=(1.0, 1.0), visible=False,
                     font_size=22.0, text_height=180.0, widescreen=True),
        img("P_Studio",     "Studio.tpl",     (-284, -55.5, 0),  (130, 31), origin=LO),
        # Twin text pane over the studio logo: the publisher name as text when no
        # baked logo matches. Hidden by default; CreateROMBanner shows exactly one
        # of P_Studio / P_StudioText (mirrors the P_Cover / P_CoverText pair).
        b.clone_pane("T_name", "P_StudioText", translate=(-284, -55.5, 0),
                     size=(130, 31), scale=(1.0, 1.0), visible=False,
                     font_size=16.0, text_height=31.0, widescreen=True, origin=LO),
        # 70% opaque so the emulator logo reads as a subtle watermark over the effect.
        img("P_EmuLogo",    "EmuLogo.tpl",    (213.5, 190.2, 0), (95, 35.625), alpha=179),
    ]
    # Rating/players/system-icon stay ON TOP of the effect so they stay crisp. They live in
    # a widescreen GROUP pane (N_RateGroup, flags 0x05) with the children UNFLAGGED: in 16:9
    # Pane::Render scales the group's whole subtree ONCE (x0.82 about the group's translate
    # point) and passes widescreen=false to the children, so every internal gap scales by the
    # same factor -> spacing identical in 4:3 and 16:9 (per-pane flags scaled each badge about
    # its own centre, so the differing widths opened unequal gaps). Mirrors the stock N_PF
    # group. The group is anchored at the cluster's RIGHT edge (T.x=278 = system-icon right
    # edge, centre-origin canvas), so the x0.82 shrink pulls the row leftward from a fixed
    # right edge. T.y=-70 = the old -63 row centre nudged DOWN 7. Children keep centre origin;
    # their translates are RELATIVE to T (child_abs - T), e.g. P_Rating centre 157 -> -121.
    rg_group = b.build_pan("N_RateGroup", (278, -70, 0), (146, 62), origin=4, widescreen=True)
    rg_children = [
        b.build_solid_rect("P_PlayersBG",  (-81, 0, 0),  (18, 62),  (0, 0, 0, 255)),
        img("P_Players",    "Players.tpl",    (-81, 0, 0),   (16, 60), ws=False),
        img("P_Rating",     "Rating.tpl",     (-121, 0, 0),  (48, 60), ws=False),
        b.build_solid_rect("P_RateLabelBg", (-122, -24.5, 0), (46, 13), (0, 0, 0, 255)),
        b.clone_pane("T_name", "P_RateLabel", translate=(-122, -24.5, 0),
                     size=(46, 13), scale=(1.0, 1.0),
                     font_size=11.0, text_height=13.0),
        b.build_solid_rect("P_SystemIconBG", (-32, 0, 0), (64, 64), (0, 0, 0, 102)),
        img("P_SystemIcon", "SystemIcon.tpl", (-32, 0, 0), (64, 64), ws=False),
    ]
    ui = b.child_group(rg_group, rg_children)
    # 3) effect layers (above cover/emu, below the rating UI) for an effect variant.
    #    Material names match the RLTP/RLTS animator names (see _effect_anims).
    effect = []
    if variant in EFFECT_TEX:
        import png2tpl
        rep = (png2tpl.GX_REPEAT, png2tpl.GX_REPEAT)
        clamp = (png2tpl.GX_CLAMP, png2tpl.GX_CLAMP)
        for t in EFFECT_TEX[variant]:
            b.append_texture(t)
        tex = lambda name: b.texture_names().index(name)
        fx = lambda name, m, a, ts=None, ws=False, size=(608, 456): b.clone_pane(
            "HBPic", name, translate=(0, 0, 0), size=size, scale=(1.0, 1.0),
            material=m, vertex_white=True, alpha=a, tex_scale=ts, widescreen=ws)
        if variant == "tv":
            m_eff = b.append_material_textured("P_Effect", tex("Noise0.tpl"), wrap=rep)
            m_grd = b.append_material_textured("P_Gradient", tex("Gradient.tpl"), wrap=rep)
            m_vig = b.append_material_textured("P_Vignette", tex("Vignette.tpl"), wrap=clamp)
            # noise: 3x2 tiling, confined to the top NOISE_HEIGHT band (top-anchored:
            # centre y = 228 - H/2 puts the pane's top edge at the canvas top).
            effect = [
                b.clone_pane("HBPic", "P_Effect",
                             translate=(0, 228 - NOISE_HEIGHT / 2, 0),
                             size=(608, NOISE_HEIGHT), scale=(1.0, 1.0),
                             material=m_eff, vertex_white=True,
                             alpha=EFFECT_ALPHA, tex_scale=NOISE_TILE),
                fx("P_Gradient", m_grd, GRADIENT_ALPHA),
                fx("P_Vignette", m_vig, VIGNETTE_ALPHA),
            ]
        elif variant == "dmg":
            m_grid = b.append_material_textured("P_Grid", tex("Grid.tpl"), wrap=rep)
            m_shim = b.append_material_textured("P_Shimmer", tex("Shimmer.tpl"), wrap=rep)
            # Grid gets the widescreen flag + GRID_W width so its cells stay square in
            # 16:9 (see GRID_W); UV scales with the width to keep native GRID_CELL px.
            # Shimmer stays an unflagged full-bleed effect.
            grid_uv = (GRID_W / float(GRID_CELL), 456.0 / GRID_CELL)
            effect = [
                fx("P_Grid", m_grid, GRID_ALPHA, ts=grid_uv, ws=True, size=(GRID_W, 456)),
                fx("P_Shimmer", m_shim, SHIMMER_ALPHA),
            ]
    # z-order: screenshot (back) -> cover/emu -> TV effect -> rating/players (front)
    children = [screenshot] + content + effect + ui
    # 4) strip the stock tree and install our flat children under RootPane
    b.strip_children("RootPane")
    b.insert_children(children, "RootPane")


# Animation (Phase B). The detail banner plays banner_Start.brlan once (key_set 0)
# then loops banner_Loop.brlan (key_set 1). For the base variant there is no loop,
# so after the intro each pane HOLDS its last value (Animator::SetFrame only
# touches the current key_set). The tv variant ships a loop that keeps the effect
# running; the intro panes still hold (no loop animator targets them). Animator
# values are absolute (ProcessHermiteKey).
SHOT_PAN_END = 300          # 5 s @ 60 fps: screenshot pans up and holds
LOGO_IN_PEAK = 48           # cover overshoot frame
LOGO_IN_END = 60            # 1 s: cover settled


def _effect_anims(brlan, variant, loop_len, grad_phase0=0.0):
    """Material animators for the effect family, over loop_len frames.
    tv:  RLTP noise flip-book (palette) + RLTS gradient scroll.
    dmg: RLTS shimmer ping-pong (the grid is static via its base alpha).
    grad_phase0 = the gradient's texture-ty at frame 0 (so the loop continues from
    where the intro left off); the scroll is linear at GRADIENT_RATE in both."""
    if variant == "tv":
        rng = random.Random(NOISE_SEED)
        keys, prev = [], -1
        for f in range(0, loop_len, NOISE_STEP):
            idx = rng.randrange(len(NOISE_TEXS))
            if idx == prev:
                idx = (idx + 1) % len(NOISE_TEXS)
            keys.append((f, 0, idx)); prev = idx
        noise = brlan.Animator("P_Effect", [brlan.Tag(brlan.RLTP, [
            brlan.Channel(0x00, keys, data_type=brlan.STEP, index=0)])], is_material=True)
        # linear drift: equal endpoint slopes = GRADIENT_RATE collapse the Hermite to a
        # straight line (constant speed, no ease). delta over this window = rate*frames.
        grad = brlan.Animator("P_Gradient", [brlan.Tag(brlan.RLTS, [
            brlan.Channel(0x01, [(0, grad_phase0, GRADIENT_RATE),
                                 (loop_len, grad_phase0 + GRADIENT_RATE * loop_len, GRADIENT_RATE)],
                          index=0)])], is_material=True)
        return [noise, grad]
    if variant == "dmg":
        # vertical ping-pong triangle (texture ty) over a fixed SHIMMER_PERIOD, so
        # the speed is the same in the Start set (which plays only its first frames)
        # and the Loop set (frame_count == SHIMMER_PERIOD, seamless).
        segs = 2 * SHIMMER_CYCLES
        keys = [(SHIMMER_PERIOD * i // segs, -SHIMMER_AMP if i % 2 == 0 else SHIMMER_AMP, 0.0)
                for i in range(segs + 1)]
        shim = brlan.Animator("P_Shimmer", [brlan.Tag(brlan.RLTS, [
            brlan.Channel(0x01, keys, index=0)])], is_material=True)
        return [shim]
    return []


def _effect_palette(variant):
    return NOISE_TEXS if variant == "tv" else None


def _banner_start_brlan(variant="base"):
    import brlan
    # P_Screenshot: ty 0 -> +112 (moves up until its bottom reaches y=344).
    screenshot = brlan.Animator("P_Screenshot", [brlan.Tag(brlan.RLPA, [
        brlan.Channel(brlan.T_Y, [(0, 0.0, 0.0), (SHOT_PAN_END, 112.0, 0.0)])])])
    # P_Cover: tx from off the left edge, slight overshoot past the final x, settle.
    cover = brlan.Animator("P_Cover", [brlan.Tag(brlan.RLPA, [
        brlan.Channel(brlan.T_X, [(0, -440.0, 0.0), (LOGO_IN_PEAK, -134.0, 0.0),
                                  (LOGO_IN_END, -154.0, 0.0),
                                  (SHOT_PAN_END, -154.0, 0.0)])])])
    # P_Studio (publisher logo): hidden during the cover slide-in, then fades in
    # over 1 s once the cover has settled (LOGO_IN_END), and holds.
    studio = brlan.Animator("P_Studio", [brlan.Tag(brlan.RLVC, [brlan.Channel(
        0x10, [(0, 0.0, 0.0), (LOGO_IN_END, 0.0, 0.0),
               (LOGO_IN_END + 60, 255.0, 0.0), (SHOT_PAN_END, 255.0, 0.0)])])])
    # P_StudioText (publisher name fallback): same fade as the logo twin, so whichever
    # of the two CreateROMBanner shows fades in once the cover has settled.
    studio_text = brlan.Animator("P_StudioText", [brlan.Tag(brlan.RLVC, [brlan.Channel(
        0x10, [(0, 0.0, 0.0), (LOGO_IN_END, 0.0, 0.0),
               (LOGO_IN_END + 60, 255.0, 0.0), (SHOT_PAN_END, 255.0, 0.0)])])])
    anims = [screenshot, cover, studio, studio_text] + _effect_anims(brlan, variant, SHOT_PAN_END)
    return brlan.build(SHOT_PAN_END, anims, loop=False, palette_names=_effect_palette(variant))


def _banner_loop_brlan(variant):
    if variant not in EFFECT_TEX:
        return None
    import brlan
    # dmg loops over the full shimmer ping-pong so it stays seamless at 1/3 speed.
    loop_len = SHIMMER_PERIOD if variant == "dmg" else TV_LOOP
    # tv: pick up the gradient drift where the intro (SHOT_PAN_END frames) left it, so the
    # intro->loop handoff is continuous at constant speed; the loop scrolls exactly 1.0
    # (= GRADIENT_RATE*TV_LOOP), an integer height, so the loop point wraps seamlessly too.
    grad_phase0 = GRADIENT_RATE * SHOT_PAN_END if variant == "tv" else 0.0
    return brlan.build(loop_len, _effect_anims(brlan, variant, loop_len, grad_phase0),
                       loop=True, palette_names=_effect_palette(variant))


def compose_clean_banner(tree_dir, variant="base"):
    """Rewrite an unpacked banner tree into the clean ROM layout (variant base|tv):
    bake effect .tpls, author banner_Start/_Loop.brlan, drop placeholder .tpls for
    the runtime textures, fix manifest.json, and edit banner.brlyt."""
    import json
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import png2tpl
    arc = os.path.join(tree_dir, "banner", "arc")
    anim_dir, timg = os.path.join(arc, "anim"), os.path.join(arc, "timg")
    placeholder = os.path.join(timg, "HBPic.tpl")       # any valid TPL works
    man_path = os.path.join(tree_dir, "manifest.json")
    man = json.load(open(man_path))
    member = next(m for m in man["members"] if m["name"] == "banner.bin")

    def add_file(rel):
        if rel not in member["files"]:
            member["files"].append(rel)

    # runtime textures (placeholder clones) + baked effect textures (tv)
    for t in BANNER_RUNTIME_TEX:
        shutil.copyfile(placeholder, os.path.join(timg, t))
        add_file("/arc/timg/" + t)
    if variant in EFFECT_TEX:
        for t, (src, fmt, ws, wt) in EFFECT_TEX[variant].items():
            tpl, _ = png2tpl.png_to_tpl(os.path.join(EFFECT_DIR[variant], src), fmt, ws, wt)
            open(os.path.join(timg, t), "wb").write(tpl)
            add_file("/arc/timg/" + t)

    # animations: Start (intro [+ effect]) always; Loop only for tv
    open(os.path.join(anim_dir, "banner_Start.brlan"), "wb").write(_banner_start_brlan(variant))
    add_file("/arc/anim/banner_Start.brlan")
    loop = _banner_loop_brlan(variant)
    drop = ["/arc/anim/main fade in.brlan", "/arc/anim/main fade out.brlan"]
    if loop is not None:
        open(os.path.join(anim_dir, "banner_Loop.brlan"), "wb").write(loop)
        add_file("/arc/anim/banner_Loop.brlan")
    else:
        drop.append("/arc/anim/banner_Loop.brlan")
    member["files"] = [f for f in member["files"] if f not in drop]
    for f in drop:
        fp = os.path.join(tree_dir, "banner", f.strip("/"))
        if os.path.exists(fp):
            os.remove(fp)

    json.dump(man, open(man_path, "w"), indent=2)
    edit_file(os.path.join(arc, "blyt", "banner.brlyt"),
              lambda b: _clean_banner_brlyt(b, variant))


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
        variant = sys.argv[3] if len(sys.argv) > 3 else "base"
        compose_clean_banner(sys.argv[2], variant)
        print("clean banner (%s) composed in %s" % (variant, sys.argv[2]))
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
