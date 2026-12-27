#!/usr/bin/env python3
"""png2tpl.py - encode a PNG into a Wii TPL the loader can use directly.

Produces the single-texture TPL layout that source/banner/Texture.cpp::Load reads
(magic 0x0020AF30, one TPL_Texture, one TPL_Texture_Header, GX-tiled data). Used to
BAKE the generic TV-effect art (noise/vignette/gradient) into rom_banner_tv.bnr, so
those layers need no per-ROM runtime fill (unlike the screenshot/logo layers).

Supported GX formats here: I8 (grayscale, 1 byte/texel, 8x4 tiles) and RGBA8
(4x4 tiles, AR cache-line then GB cache-line). Texture data is placed at a 32-byte
aligned offset; bnrtool 32-aligns every archive member, so the absolute address
stays aligned for GX.

Exports (used by rom_icon_build.py): decode_png, build_tpl, I8, RGBA8, and the
tiled encoders. Run directly for a round-trip self-test over assets-src/tvfx.
"""
import sys, os, struct, zlib

TPL_MAGIC = 0x0020AF30
I8, RGBA8 = 1, 6                      # GX texture formats
GX_CLAMP, GX_REPEAT, GX_MIRROR = 0, 1, 2
GX_LINEAR = 1


def _align(v, a):
    return (v + a - 1) & ~(a - 1)


# --- PNG decode (filters 0-4, colortype 0/2/4/6, 8-bit) ----------------------
def decode_png(data):
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, w, h, ct, idat = 8, None, None, None, b""
    while pos < len(data):
        ln = struct.unpack_from(">I", data, pos)[0]
        typ = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, bd, ct = struct.unpack_from(">IIBB", chunk, 0)
            assert bd == 8, "only 8-bit PNGs"
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
        pos += 12 + ln
    raw = zlib.decompress(idat)
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    stride = w * ch
    out = bytearray(w * h * 4)
    prev = bytearray(stride)
    p = 0

    def paeth(a, b, c):
        q = a + b - c
        pa, pb, pc = abs(q - a), abs(q - b), abs(q - c)
        return a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)

    for y in range(h):
        ft = raw[p]; p += 1
        line = bytearray(raw[p:p + stride]); p += stride
        for x in range(stride):
            a = line[x - ch] if x >= ch else 0
            b = prev[x]
            c = prev[x - ch] if x >= ch else 0
            if ft == 1: line[x] = (line[x] + a) & 0xFF
            elif ft == 2: line[x] = (line[x] + b) & 0xFF
            elif ft == 3: line[x] = (line[x] + ((a + b) >> 1)) & 0xFF
            elif ft == 4: line[x] = (line[x] + paeth(a, b, c)) & 0xFF
        prev = line
        for x in range(w):
            o = (y * w + x) * 4; i = x * ch
            if ch >= 3:
                out[o], out[o + 1], out[o + 2] = line[i], line[i + 1], line[i + 2]
                out[o + 3] = line[i + 3] if ch == 4 else 255
            else:
                v = line[i]; out[o] = out[o + 1] = out[o + 2] = v
                out[o + 3] = line[i + 1] if ch == 2 else 255
    return w, h, bytes(out)


def _lum(rgba, o):
    return (rgba[o] * 77 + rgba[o + 1] * 150 + rgba[o + 2] * 29) >> 8


# --- GX tiling ---------------------------------------------------------------
def encode_i8(w, h, rgba):
    out = bytearray()
    for ty in range(0, _align(h, 4), 4):
        for tx in range(0, _align(w, 8), 8):
            for j in range(4):
                for i in range(8):
                    x, y = tx + i, ty + j
                    out.append(_lum(rgba, (y * w + x) * 4) if (x < w and y < h) else 0)
    return bytes(out)


def encode_rgba8(w, h, rgba):
    out = bytearray()
    for ty in range(0, _align(h, 4), 4):
        for tx in range(0, _align(w, 4), 4):
            for (c0, c1) in ((3, 0), (1, 2)):      # AR cache-line, then GB cache-line
                for j in range(4):
                    for i in range(4):
                        x, y = tx + i, ty + j
                        if x < w and y < h:
                            o = (y * w + x) * 4; out.append(rgba[o + c0]); out.append(rgba[o + c1])
                        else:
                            out.append(0); out.append(0)
    return bytes(out)


# --- GX detiling (for the round-trip self-test) ------------------------------
def decode_i8(w, h, data):
    out = bytearray(w * h * 4); p = 0
    for ty in range(0, _align(h, 4), 4):
        for tx in range(0, _align(w, 8), 8):
            for j in range(4):
                for i in range(8):
                    v = data[p]; p += 1
                    x, y = tx + i, ty + j
                    if x < w and y < h:
                        # GX_TF_I8 replicates intensity into ALL FOUR channels, incl.
                        # alpha (so a dark I8 texel is also transparent). Mirror that here
                        # so the preview is truthful; a prior A=255 masked an invisible
                        # (dark-I8) gradient on hardware.
                        o = (y * w + x) * 4; out[o] = out[o + 1] = out[o + 2] = out[o + 3] = v
    return bytes(out)


def decode_rgba8(w, h, data):
    out = bytearray(w * h * 4); p = 0
    for ty in range(0, _align(h, 4), 4):
        for tx in range(0, _align(w, 4), 4):
            for (c0, c1) in ((3, 0), (1, 2)):
                for j in range(4):
                    for i in range(4):
                        a, bb = data[p], data[p + 1]; p += 2
                        x, y = tx + i, ty + j
                        if x < w and y < h:
                            o = (y * w + x) * 4; out[o + c0] = a; out[o + c1] = bb
    return bytes(out)


# --- TPL container -----------------------------------------------------------
def build_tpl(w, h, fmt, tiled, wrap_s=GX_CLAMP, wrap_t=GX_CLAMP):
    data_off = 64                                  # 32-aligned; header ends at 56
    hdr = bytearray(data_off)
    struct.pack_into(">III", hdr, 0, TPL_MAGIC, 1, 12)         # magic, num, header_size
    struct.pack_into(">II", hdr, 12, 20, 0)                    # texture_offset, palette_offset
    struct.pack_into(">HHII", hdr, 20, h, w, fmt, data_off)    # height,width,format,offset
    struct.pack_into(">IIII", hdr, 32, wrap_s, wrap_t, GX_LINEAR, GX_LINEAR)
    struct.pack_into(">fBBBB", hdr, 48, 0.0, 0, 0, 0, 0)       # lod_bias,edge,min,max,unpacked
    return bytes(hdr) + tiled


def png_to_tpl(path, fmt, wrap_s=GX_CLAMP, wrap_t=GX_CLAMP):
    w, h, rgba = decode_png(open(path, "rb").read())
    tiled = encode_i8(w, h, rgba) if fmt == I8 else encode_rgba8(w, h, rgba)
    return build_tpl(w, h, fmt, tiled, wrap_s, wrap_t), (w, h)


def _selftest():
    d = "assets-src/tvfx"
    cases = [("tv_noise_0.png", I8), ("tv_vignette.png", RGBA8), ("tv_gradient.png", I8)]
    for name, fmt in cases:
        path = os.path.join(d, name)
        if not os.path.exists(path):
            print("skip (missing):", path); continue
        w, h, rgba = decode_png(open(path, "rb").read())
        tiled = encode_i8(w, h, rgba) if fmt == I8 else encode_rgba8(w, h, rgba)
        back = (decode_i8 if fmt == I8 else decode_rgba8)(w, h, tiled)
        # compare: I8 compares luminance, RGBA8 compares full RGBA
        ok = True
        for i in range(w * h):
            o = i * 4
            if fmt == I8:
                if abs(back[o] - _lum(rgba, o)) > 0: ok = False; break
            else:
                if bytes(back[o:o + 4]) != bytes(rgba[o:o + 4]): ok = False; break
        tpl = build_tpl(w, h, fmt, tiled)
        print("%-16s %dx%d fmt=%d tpl=%d bytes  round-trip=%s"
              % (name, w, h, fmt, len(tpl), "OK" if ok else "MISMATCH"))


if __name__ == "__main__":
    _selftest()
