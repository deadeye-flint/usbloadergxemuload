#!/usr/bin/env python3
"""gen_tv_noise.py - generate logo-free TV-static frames for the TV effect icon.

Produces N PNG frames of random greyscale "snow" (no Wii logo, unlike the stock
sysmenu my_TV_c_p0..p3). These become the flip-book textures swapped by the TV
effect's RLTP animation (see docs/features/ROM_ARTWORK.md). Greyscale, fully opaque; the
effect layer's own alpha/blend decides how strongly it reads over the screenshot.

Usage:
    gen_tv_noise.py [out_dir] [--frames N] [--size WxH] [--contrast C] [--seed S]
        out_dir     default assets-src/tvfx (the versioned TV-effect art folder)
        --frames    default 4
        --size      default 128x96 (the icon tile)
        --contrast  0..1, 0 = full greyscale range, 1 = pure black/white (default 0.35)
        --seed      base RNG seed (default 1); frame i uses seed+i
"""
import os, sys, zlib, struct, random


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


def frame(w, h, contrast, seed):
    rng = random.Random(seed)
    lo = int(255 * contrast * 0.5)
    hi = 255 - lo
    px = bytearray(w * h * 4)
    for i in range(w * h):
        v = rng.randint(lo, hi)
        # push toward the extremes so the snow sparkles rather than looking flat grey
        if contrast > 0:
            v = 0 if (v < lo + (hi - lo) * contrast * 0.5 and rng.random() < contrast) else v
            v = 255 if (v > hi - (hi - lo) * contrast * 0.5 and rng.random() < contrast) else v
        o = i * 4
        px[o] = px[o + 1] = px[o + 2] = v
        px[o + 3] = 255
    return bytes(px)


def main():
    args = sys.argv[1:]
    out_dir = "assets-src/tvfx"
    frames, w, h, contrast, seed = 4, 128, 96, 0.35, 1
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--frames": frames = int(args[i + 1]); i += 2
        elif a == "--size": w, h = (int(x) for x in args[i + 1].lower().split("x")); i += 2
        elif a == "--contrast": contrast = float(args[i + 1]); i += 2
        elif a == "--seed": seed = int(args[i + 1]); i += 2
        elif a in ("-h", "--help"): print(__doc__); return
        else: out_dir = a; i += 1
    os.makedirs(out_dir, exist_ok=True)
    for f in range(frames):
        name = "tv_noise_%d.png" % f
        writepng(os.path.join(out_dir, name), w, h, frame(w, h, contrast, seed + f))
        print("wrote %s (%dx%d)" % (os.path.join(out_dir, name), w, h))


if __name__ == "__main__":
    main()
