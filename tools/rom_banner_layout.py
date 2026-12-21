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
