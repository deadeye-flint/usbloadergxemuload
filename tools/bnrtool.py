#!/usr/bin/env python3
"""bnrtool.py - unpack / repack USB Loader GX custom banner templates.

These .bnr files (custom_banner.bnr, rom_banner.bnr) are standard Wii
opening.bnr containers:

    [optional IMET header] + outer U8 archive {
        /meta/banner.bin   = IMD5 + LZ77 + inner U8 { /arc/... brlyt,brlan,tpl }
        /meta/icon.bin     = IMD5 + LZ77 + inner U8 { /arc/... }
        /meta/sound.bin     (left opaque; copied through unchanged)
    }

USB Loader GX's own loader (source/utils/U8Archive.cpp) ignores the IMET
entirely -- FindU8Tag() just locates the U8 magic, and DecompressCopy()
raw-copies members that carry no compression magic. So on repack we:
  * emit the outer U8 at file offset 0 (no IMET needed), and
  * store the inner banner/icon U8 archives UNCOMPRESSED (still IMD5-wrapped).
That means we need an LZ77 *decompressor* (to read the stock template) but
no compressor.

Usage:
    bnrtool.py unpack <in.bnr> <outdir>
    bnrtool.py repack <outdir> <out.bnr>
"""
import os, sys, struct, hashlib, json

U8_MAGIC = 0x55AA382D


# ---------------------------------------------------------------------------
# LZ77 decompression (Nintendo 0x10 and 0x11 variants, no magic word)
# ---------------------------------------------------------------------------
def lz77_decompress(data):
    assert data[0] in (0x10, 0x11), "not raw LZ77 (first byte %#x)" % data[0]
    typ = data[0]
    out_len = data[1] | (data[2] << 8) | (data[3] << 16)
    src = 4
    out = bytearray()
    while len(out) < out_len:
        flags = data[src]; src += 1
        for bit in range(8):
            if len(out) >= out_len:
                break
            if flags & (0x80 >> bit):
                if typ == 0x10:
                    b1, b2 = data[src], data[src + 1]; src += 2
                    length = (b1 >> 4) + 3
                    disp = (((b1 & 0xF) << 8) | b2) + 1
                else:  # 0x11
                    b1 = data[src]; indic = b1 >> 4
                    if indic == 0:
                        b2, b3 = data[src + 1], data[src + 2]; src += 3
                        length = (((b1 & 0xF) << 4) | (b2 >> 4)) + 0x11
                        disp = (((b2 & 0xF) << 8) | b3) + 1
                    elif indic == 1:
                        b2, b3, b4 = data[src + 1], data[src + 2], data[src + 3]; src += 4
                        length = (((b1 & 0xF) << 12) | (b2 << 4) | (b3 >> 4)) + 0x111
                        disp = (((b3 & 0xF) << 8) | b4) + 1
                    else:
                        b2 = data[src + 1]; src += 2
                        length = indic + 1
                        disp = (((b1 & 0xF) << 8) | b2) + 1
                start = len(out) - disp
                for i in range(length):
                    out.append(out[start + i])
            else:
                out.append(data[src]); src += 1
    return bytes(out[:out_len])


# ---------------------------------------------------------------------------
# U8 archive read / write
# ---------------------------------------------------------------------------
def find_u8(data):
    for off in (0, 0x600, 0x640):
        if len(data) > off + 4 and struct.unpack_from(">I", data, off)[0] == U8_MAGIC:
            return off
    raise ValueError("no U8 tag found")


def u8_unpack(data):
    """Return list of (path, bytes) for all files, preserving order/dirs."""
    base = find_u8(data)
    magic, root_off, hdr_size, data_off = struct.unpack_from(">IIII", data, base)
    assert magic == U8_MAGIC
    fst = base + root_off
    root_count = struct.unpack_from(">III", data, fst + 0)[2]
    name_tbl = fst + root_count * 12
    nodes = []
    for i in range(root_count):
        t_nameoff, off, size = struct.unpack_from(">III", data, fst + i * 12)
        is_dir = t_nameoff >> 24
        nameoff = t_nameoff & 0xFFFFFF
        name = _cstr(data, name_tbl + nameoff) if i else ""
        nodes.append((is_dir, name, off, size))
    # walk tree to build paths
    files = []
    stack = [("", root_count)]  # (prefix, dir_end_index)
    for i in range(1, root_count):
        while len(stack) > 1 and i >= stack[-1][1]:
            stack.pop()
        is_dir, name, off, size = nodes[i]
        prefix = stack[-1][0]
        path = prefix + "/" + name
        if is_dir:
            stack.append((path, size))  # for dirs, size = index of first node past dir
        else:
            files.append((path, data[base + off: base + off + size]))
    return files


def _cstr(data, off):
    end = data.index(b"\x00", off)
    return data[off:end].decode("ascii")


def u8_pack(files):
    """Build a U8 archive from an ordered list of (path, bytes).

    Rebuilds the directory tree from the paths. Data is 32-byte aligned.
    """
    # Build node list (dirs + files) via a tree.
    # Collect all dir paths and file paths in a stable order matching input.
    nodes = []  # (name, is_dir, parent_index, data_or_None)
    path_to_idx = {"": 0}
    nodes.append(["", True, 0, None])  # root
    order_files = []
    for path, blob in files:
        parts = path.strip("/").split("/")
        cur = ""
        parent = 0
        for p in parts[:-1]:
            nxt = cur + "/" + p
            if nxt not in path_to_idx:
                path_to_idx[nxt] = len(nodes)
                nodes.append([p, True, parent, None])
            parent = path_to_idx[nxt]
            cur = nxt
        nodes.append([parts[-1], False, parent, blob])
        order_files.append(len(nodes) - 1)

    n = len(nodes)
    # name table
    name_tbl = bytearray()
    name_off = []
    for name, is_dir, parent, blob in nodes:
        name_off.append(len(name_tbl))
        name_tbl += name.encode("ascii") + b"\x00"

    header_size = n * 12 + len(name_tbl)
    data_start = _align(0x20 + header_size, 0x20)

    # Lay out file data; assign offsets.
    file_offsets = {}
    cur = data_start
    blobs = bytearray()
    for idx in order_files:
        blob = nodes[idx][3]
        pad = _align(cur, 0x20) - cur
        blobs += b"\x00" * pad
        cur += pad
        file_offsets[idx] = cur
        blobs += blob
        cur += len(blob)

    # dir "size" = index one past the last node contained in it.
    def dir_end(di):
        end = di + 1
        # all nodes whose chain of parents includes di come right after it
        # (tree built in DFS-ish order); compute by scanning.
        last = di
        for j in range(di + 1, n):
            if _is_descendant(nodes, j, di):
                last = j
        return last + 1

    out = bytearray()
    out += struct.pack(">IIII", U8_MAGIC, 0x20, header_size, data_start)
    out += b"\x00" * 0x10  # pad to 0x20
    for i, (name, is_dir, parent, blob) in enumerate(nodes):
        t_nameoff = (0x01000000 if is_dir else 0) | name_off[i]
        if i == 0:
            off, size = 0, n  # root: size = node count
        elif is_dir:
            off, size = parent, dir_end(i)
        else:
            off, size = file_offsets[i], len(blob)
        out += struct.pack(">III", t_nameoff, off, size)
    out += name_tbl
    out += b"\x00" * (data_start - len(out))
    out += blobs
    return bytes(out)


def _is_descendant(nodes, j, di):
    p = nodes[j][2]
    while p != 0:
        if p == di:
            return True
        p = nodes[p][2]
    return di == 0


def _align(v, a):
    return (v + a - 1) // a * a


# ---------------------------------------------------------------------------
# IMD5
# ---------------------------------------------------------------------------
def imd5_unwrap(data):
    if data[:4] == b"IMD5":
        return data[0x20:]
    return data


def imd5_wrap(data):
    md5 = hashlib.md5(data).digest()
    hdr = b"IMD5" + struct.pack(">I", len(data)) + b"\x00" * 8 + md5
    assert len(hdr) == 0x20
    return hdr + data


# ---------------------------------------------------------------------------
# commands
# ---------------------------------------------------------------------------
def cmd_unpack(bnr_path, outdir):
    data = open(bnr_path, "rb").read()
    outer = u8_unpack(data)
    manifest = {"members": []}
    os.makedirs(outdir, exist_ok=True)
    for path, blob in outer:  # path like /meta/banner.bin
        name = path.strip("/").split("/")[-1]
        base = name[:-4]  # strip .bin
        if name in ("banner.bin", "icon.bin"):
            inner_raw = imd5_unwrap(blob)
            had_imd5 = blob[:4] == b"IMD5"
            if inner_raw[:4] == b"LZ77":      # "LZ77" magic-word variant
                inner_raw = inner_raw[4:]
            compressed = inner_raw[0] in (0x10, 0x11)
            inner = lz77_decompress(inner_raw) if compressed else inner_raw
            member_dir = os.path.join(outdir, base)
            inner_files = u8_unpack(inner)
            member = {"name": name, "imd5": had_imd5,
                      "files": [f[0] for f in inner_files]}
            for fp, fb in inner_files:
                full = os.path.join(member_dir, fp.strip("/"))
                os.makedirs(os.path.dirname(full), exist_ok=True)
                open(full, "wb").write(fb)
            manifest["members"].append(member)
            print("unpacked %s (%s, %d files)" %
                  (name, "LZ77" if compressed else "raw", len(inner_files)))
        else:
            # sound.bin etc: keep verbatim
            open(os.path.join(outdir, name), "wb").write(blob)
            manifest["members"].append({"name": name, "raw_file": name})
            print("copied %s verbatim (%d bytes)" % (name, len(blob)))
    json.dump(manifest, open(os.path.join(outdir, "manifest.json"), "w"), indent=2)
    print("manifest -> %s/manifest.json" % outdir)


def cmd_repack(outdir, bnr_path):
    manifest = json.load(open(os.path.join(outdir, "manifest.json")))
    outer_files = []
    for member in manifest["members"]:
        name = member["name"]
        if "raw_file" in member:
            blob = open(os.path.join(outdir, member["raw_file"]), "rb").read()
        else:
            base = name[:-4]
            member_dir = os.path.join(outdir, base)
            inner_files = []
            for fp in member["files"]:
                full = os.path.join(member_dir, fp.strip("/"))
                inner_files.append((fp, open(full, "rb").read()))
            inner = u8_pack(inner_files)            # uncompressed inner U8
            blob = imd5_wrap(inner) if member.get("imd5", True) else inner
        outer_files.append(("/meta/" + name, blob))
    out = u8_pack(outer_files)
    open(bnr_path, "wb").write(out)
    print("wrote %s (%d bytes, outer U8 at offset 0)" % (bnr_path, len(out)))


def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    cmd = sys.argv[1]
    if cmd == "unpack":
        cmd_unpack(sys.argv[2], sys.argv[3])
    elif cmd == "repack":
        cmd_repack(sys.argv[2], sys.argv[3])
    else:
        print(__doc__); sys.exit(1)


if __name__ == "__main__":
    main()
