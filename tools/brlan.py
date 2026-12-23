#!/usr/bin/env python3
"""brlan.py - author / inspect Wii banner animations (.brlan / RLAN).

The stock toolchain (rom_banner_layout.py) edits brlyt *geometry* only; it
cannot touch the animation. This module builds an RLAN from scratch and dumps
an existing one. The byte layout and all offset conventions mirror the loader's
own parser, source/banner/Animator.cpp -- if that file changes, change this.

RLAN structure (all big-endian), as consumed by Animator::LoadAnimators:

  RLAN_Header   magic 'RLAN', endian 0xFEFF, version 0x0008, file_size,
                offset (to first section, = 0x10), section_count (= 1)
  section 'pai1'
    PAI1_Header magic, section_size, frame_count u16, loop u8, pad u8,
                file_count u16, animator_count u16, entry_offset u32
    [file name offset table: file_count * u32]      (texture-pattern files; 0 here)
    animator offset table @entry_offset: animator_count * u32  (from section start)
    AnimatorHeader  name[20], tag_count u8, is_material u8, apad u16
      tag offset table: tag_count * u32              (from AnimatorHeader start)
      Anim_Header   animation_type fourcc, frame_count u8 (= channel count), pad[3]
        channel offset table: frame_count * u32      (from Anim_Header start)
        KeyFrame_Header  index u8, target u8, data_type u8, pad u8,
                         key_count u16, pad1 u16, offset u32
          key data follows the 12-byte header directly (parser reads keyFrame+1):
            hermite (data_type 2): key_count * (frame f32, value f32, slope f32)
            step    (data_type 1): key_count * (frame f32, data1 u8, data2 u8, pad u16)

Pane animation targets (RLPA) index into (&translate.x)[target]:
  0 tx  1 ty  2 tz  3 rx  4 ry  5 rz  6 sx  7 sy  8 width  9 height
Vertex-colour (RLVC) target 0x10 = pane alpha (hermite). Visibility (RLVI) is a
step key whose data2 is the visible flag.

Usage:
  brlan.py dump <file.brlan>
  brlan.py selftest <file.brlan>     # parse, re-emit, re-parse, compare
"""
import struct, sys

# animation-type fourccs (match AnimationType in Animator.h)
RLPA = b"RLPA"   # pane SRT (translate/rotate/scale/size)
RLTS = b"RLTS"   # texture SRT
RLVI = b"RLVI"   # visibility (step)
RLVC = b"RLVC"   # vertex colour (alpha, target 0x10)
RLMC = b"RLMC"   # material colour
RLTP = b"RLTP"   # texture palette/pattern

HERMITE = 2
STEP = 1

# convenient pane RLPA targets
T_X, T_Y, T_Z = 0, 1, 2
T_SX, T_SY = 6, 7
T_W, T_H = 8, 9
T_ALPHA = 0x10   # used with RLVC


# ---------------------------------------------------------------------------
# authoring model
# ---------------------------------------------------------------------------
class Channel:
    """One animated (index, target) track with its keyframes.

    hermite keys: list of (frame, value, slope)
    step keys:    list of (frame, data1, data2)
    """
    def __init__(self, target, keys, data_type=HERMITE, index=0):
        self.index = index
        self.target = target
        self.data_type = data_type
        self.keys = keys

    def encode_keys(self):
        out = bytearray()
        if self.data_type == HERMITE:
            for fr, val, slope in self.keys:
                out += struct.pack(">fff", float(fr), float(val), float(slope))
        else:  # step
            for fr, d1, d2 in self.keys:
                out += struct.pack(">fBBH", float(fr), int(d1) & 0xFF, int(d2) & 0xFF, 0)
        return bytes(out)


class Tag:
    """All channels of one animation_type under a single animator."""
    def __init__(self, anim_type, channels):
        self.anim_type = anim_type            # 4-byte fourcc
        self.channels = channels

    def encode(self):
        n = len(self.channels)
        header = struct.pack(">4sB3x", self.anim_type, n)   # Anim_Header, 8 bytes
        table_off = len(header)                              # channel offset table
        table = bytearray(4 * n)
        body = bytearray()
        cursor = table_off + 4 * n
        for i, ch in enumerate(self.channels):
            struct.pack_into(">I", table, 4 * i, cursor)     # from Anim_Header start
            kh = struct.pack(">BBBxHxxI", ch.index, ch.target, ch.data_type,
                             ch.key_count(), 12)             # KeyFrame_Header, 12 bytes
            kd = ch.encode_keys()
            body += kh + kd
            cursor += len(kh) + len(kd)
        return header + bytes(table) + bytes(body)


class Animator:
    """One pane or material animated by one or more tags."""
    def __init__(self, name, tags, is_material=False):
        self.name = name
        self.tags = tags
        self.is_material = is_material

    def encode(self):
        name = self.name.encode("ascii")[:20].ljust(20, b"\x00")
        header = struct.pack(">20sBBH", name, len(self.tags), 1 if self.is_material else 0, 0)
        table_off = len(header)                              # tag offset table (24)
        table = bytearray(4 * len(self.tags))
        body = bytearray()
        cursor = table_off + 4 * len(self.tags)
        for i, tg in enumerate(self.tags):
            struct.pack_into(">I", table, 4 * i, cursor)     # from AnimatorHeader start
            enc = tg.encode()
            body += enc
            cursor += len(enc)
        return header + bytes(table) + bytes(body)


# give Channel a key_count helper (used above)
Channel.key_count = lambda self: len(self.keys)


def build(frame_count, animators, loop=True, palette_names=None):
    """Return RLAN bytes for the given list of Animator, looping 0..frame_count.

    palette_names: optional ordered texture names for RLTP (texture-pattern)
    animation. The loader reads them as `nameOffsets = (u32*)(pai+1)` right after
    the 20-byte header (offsets relative to that table) and feeds them to
    layout.AddPalette; an RLTP step key's data2 then indexes this list, resolving
    to the texture of that name (Material::Apply). Empty list -> file_count 0,
    exactly as before.
    """
    palette_names = list(palette_names or [])
    pai_hdr_len = 20
    file_count = len(palette_names)

    # name-offset table (file_count u32) + strings, offsets relative to pai+20.
    name_tbl, strings = bytearray(), bytearray()
    str_base = file_count * 4
    for nm in palette_names:
        name_tbl += struct.pack(">I", str_base + len(strings))
        strings += nm.encode("ascii") + b"\x00"
    names_block = bytes(name_tbl) + bytes(strings)
    while len(names_block) % 4:
        names_block += b"\x00"

    anim_tbl_len = 4 * len(animators)
    entry_offset = pai_hdr_len + len(names_block)   # animator table follows the names

    # encode animator blobs, assign offsets from section start
    blobs, offsets = [], []
    cursor = entry_offset + anim_tbl_len
    for a in animators:
        enc = a.encode()
        offsets.append(cursor)
        blobs.append(enc)
        cursor += len(enc)

    section_size = cursor
    pai = bytearray()
    pai += struct.pack(">4sIHBBHHI", b"pai1", section_size, frame_count,
                       1 if loop else 0, 0, file_count, len(animators), entry_offset)
    pai += names_block
    for off in offsets:
        pai += struct.pack(">I", off)
    for b in blobs:
        pai += b
    assert len(pai) == section_size, (len(pai), section_size)

    file_size = 16 + section_size
    hdr = struct.pack(">4sHHIHH", b"RLAN", 0xFEFF, 0x0008, file_size, 0x10, 1)
    return hdr + bytes(pai)


# ---------------------------------------------------------------------------
# parser - follows Animator.cpp pointer arithmetic exactly
# ---------------------------------------------------------------------------
def parse(raw):
    magic, endian, version, fsize, offset, seccount = struct.unpack_from(">4sHHIHH", raw, 0)
    assert magic == b"RLAN" and endian == 0xFEFF and version == 0x0008, "bad RLAN header"
    result = {"frame_count": None, "loop": None, "animators": [], "palettes": []}
    pos = offset
    for _ in range(seccount):
        smagic, ssize = struct.unpack_from(">4sI", raw, pos)
        sec = pos
        if smagic == b"pai1":
            (_, _, frame_count, loop, _pad, file_count,
             anim_count, entry_offset) = struct.unpack_from(">4sIHBBHHI", raw, sec)
            result["frame_count"] = frame_count
            result["loop"] = loop
            # RLTP palette/texture names: nameOffsets = (u32*)(pai+1), relative to pai+20
            name_base = sec + 20
            for no in struct.unpack_from(">%dI" % file_count, raw, name_base) if file_count else ():
                s = name_base + no
                result["palettes"].append(raw[s:raw.index(b"\x00", s)].decode("ascii", "replace"))
            offs = struct.unpack_from(">%dI" % anim_count, raw, sec + entry_offset)
            for ao in offs:
                a = sec + ao
                name = raw[a:a + 20].split(b"\x00")[0].decode("ascii", "replace")
                tag_count, is_mat, _ = struct.unpack_from(">BBH", raw, a + 20)
                tagoffs = struct.unpack_from(">%dI" % tag_count, raw, a + 24)
                tags = []
                for to in tagoffs:
                    t = a + to
                    atype, chan_count = struct.unpack_from(">4sB", raw, t)
                    chanoffs = struct.unpack_from(">%dI" % chan_count, raw, t + 8)
                    chans = []
                    for co in chanoffs:
                        k = t + co
                        idx, target, dtype, _p, kcount, _p1, _o = struct.unpack_from(">BBBBHHI", raw, k)
                        keys = []
                        d = k + 12
                        for _i in range(kcount):
                            if dtype == HERMITE:
                                fr, val, sl = struct.unpack_from(">fff", raw, d); d += 12
                                keys.append((fr, val, sl))
                            else:
                                fr, d1, d2, _pp = struct.unpack_from(">fBBH", raw, d); d += 8
                                keys.append((fr, d1, d2))
                        chans.append({"index": idx, "target": target, "dtype": dtype, "keys": keys})
                    tags.append({"type": atype.decode("ascii", "replace"), "channels": chans})
                result["animators"].append({"name": name, "is_material": is_mat, "tags": tags})
        pos += ssize
    return result


def dump(path):
    d = open(path, "rb").read()
    r = parse(d)
    print("== %s  (%d bytes)  frame_count=%s loop=%s  animators=%d"
          % (path, len(d), r["frame_count"], r["loop"], len(r["animators"])))
    for a in r["animators"]:
        print("  %-20s %s" % (a["name"], "[material]" if a["is_material"] else "[pane]"))
        for t in a["tags"]:
            for c in t["channels"]:
                ks = ", ".join("%.0f:%s" % (k[0], ("%.2f" % k[1]) if len(k) == 3 and isinstance(k[1], float) else str(k[1:]))
                               for k in c["keys"])
                print("      %s idx=%d target=0x%02x %s  { %s }"
                      % (t["type"], c["index"], c["target"],
                         "hermite" if c["dtype"] == HERMITE else "step", ks))


def main():
    if len(sys.argv) >= 3 and sys.argv[1] == "dump":
        dump(sys.argv[2])
    elif len(sys.argv) >= 3 and sys.argv[1] == "selftest":
        raw = open(sys.argv[2], "rb").read()
        a = parse(raw)
        # rebuild from parsed structure and re-parse; structures must match
        anims = []
        for am in a["animators"]:
            tags = []
            for t in am["tags"]:
                chans = [Channel(c["target"], c["keys"], c["dtype"], c["index"]) for c in t["channels"]]
                tags.append(Tag(t["type"].encode("ascii"), chans))
            anims.append(Animator(am["name"], tags, bool(am["is_material"])))
        rebuilt = build(a["frame_count"], anims, loop=bool(a["loop"]))
        b = parse(rebuilt)
        ok = (a == b)
        print("selftest:", "OK" if ok else "MISMATCH",
              "(orig %d bytes -> rebuilt %d bytes, structurally %s)"
              % (len(raw), len(rebuilt), "equal" if ok else "DIFFERENT"))
        if not ok:
            sys.exit(1)
    else:
        print(__doc__); sys.exit(1)


if __name__ == "__main__":
    main()
