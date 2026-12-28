#!/usr/bin/env python3
"""gen_shimmer.py - generate the rainbow shimmer-band texture for the dmg icon.

Produces a single RGBA PNG: a horizontal band (full width) whose hue cycles
across the width (an iridescent "rainbow") and whose alpha falls off vertically
with a soft gaussian, so it reads as a localised sheen band. The dmg effect
scrolls this texture up and down (RLTS ping-pong) so the band sweeps the screen
like the glare on a glossy handheld LCD.

The band sits at the vertical centre with transparent margins top/bottom, so the
texture tiles cleanly under the REPEAT wrap the scroll uses.

Usage:
    gen_shimmer.py [out.png] [--size WxH] [--sigma S] [--peak A] [--sat S] [--val V]
        out.png     default assets-src/dotfx/shimmer.png
        --size      default 128x128 (both pow2 for the REPEAT scroll wrap)
        --sigma     band half-width as a fraction of height (default 0.08)
        --peak      peak alpha 0..255 at the band centre (default 255)
        --sat/--val HSV saturation/value of the rainbow (default 1.0 / 1.0)
"""
import os, sys, struct, zlib, math


def writepng(path, w, h, rgba):
    def chunk(t, data):
        c = t + data
        return struct.pack(">I", len(data)) + c + struct.pack(">I", zlib.crc32(c) & 0xffffffff)
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgba[y * w * 4:(y + 1) * w * 4]
    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    out += chunk(b"IEND", b"")
    open(path, "wb").write(out)


def hsv_to_rgb(hue, s, v):
    i = int(hue * 6.0) % 6
    f = hue * 6.0 - int(hue * 6.0)
    p = v * (1.0 - s)
    q = v * (1.0 - s * f)
    t = v * (1.0 - s * (1.0 - f))
    r, g, b = ((v, t, p), (q, v, p), (p, v, t),
               (p, q, v), (t, p, v), (v, p, q))[i]
    return int(r * 255 + 0.5), int(g * 255 + 0.5), int(b * 255 + 0.5)


def band(w, h, sigma, peak, sat, val):
    cy = (h - 1) / 2.0
    sig = sigma * h
    px = bytearray(w * h * 4)
    for y in range(h):
        # soft vertical gaussian falloff -> a localised band, transparent elsewhere
        a = peak * math.exp(-((y - cy) ** 2) / (2.0 * sig * sig))
        for x in range(w):
            r, g, b = hsv_to_rgb(x / float(w), sat, val)   # hue cycles across width
            o = (y * w + x) * 4
            px[o], px[o + 1], px[o + 2] = r, g, b
            px[o + 3] = int(a + 0.5)
    return bytes(px)


def main():
    args = sys.argv[1:]
    out = "assets-src/dotfx/shimmer.png"
    # 128x128 (both pow2): the dmg effect scrolls this under GX_REPEAT, which wraps on
    # a pow2 bitmask -- a non-pow2 height (e.g. 96) tiles duplicated/stepped on hardware.
    w, h, sigma, peak, sat, val = 128, 128, 0.08, 255, 1.0, 1.0
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--size": w, h = (int(x) for x in args[i + 1].lower().split("x")); i += 2
        elif a == "--sigma": sigma = float(args[i + 1]); i += 2
        elif a == "--peak": peak = float(args[i + 1]); i += 2
        elif a == "--sat": sat = float(args[i + 1]); i += 2
        elif a == "--val": val = float(args[i + 1]); i += 2
        elif a in ("-h", "--help"): print(__doc__); return
        else: out = a; i += 1
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    writepng(out, w, h, band(w, h, sigma, peak, sat, val))
    print("wrote %s (%dx%d)" % (out, w, h))


if __name__ == "__main__":
    main()
