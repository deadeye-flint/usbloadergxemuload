#!/usr/bin/env python3
"""bnr_preview.py - build a standalone HTML preview of a ROM channel-icon .bnr.

Extracts the animated *icon* member (icon.brlyt geometry + icon.brlan timeline)
from a rom_banner .bnr and emits a self-contained HTML file that replays the
animation on a <canvas>, so you can eyeball timing, crossfades, geometry and the
logo pop-in without copying the file onto a Wii.

What it is / is NOT:
  * It reproduces the loader's own hermite interpolation (source/banner/
    Animator.cpp::HermiteKeyHandler::GetFrame) so playback timing matches the
    console's (NTSC 60fps; a PAL50 toggle runs it ~20% faster).
  * It decodes BAKED textures (I8 / RGBA8 TPLs) straight from the .bnr -- e.g. the
    TV effect's noise/vignette/gradient -- so a self-contained bnr previews as-is.
    Per-ROM layers (screenshot/title/logo/console) are placeholder clones filled at
    runtime, so they draw as labelled colour boxes; drag a PNG onto a row (or pass
    --tex NAME=path) to preview real art there.
  * Text layers (the fallback game-name / console-name panes) ARE rendered: an
    editable sample string drawn with the console's origin/alignment/font size
    (Textbox::Draw's positioning), so you can eyeball centring and clipping. The
    width is approximate (browser font != Wii system font).
  * It does NOT verify .bnr *correctness* (exact font metrics, the per-tile
    scissor clip) - those still need hardware. See docs/ROM_ARTWORK.md.

Usage:
    bnr_preview.py <in.bnr> [-o out.html]      # default: $TMPDIR/<in>.preview.html
        --tex NAME=path.png     bake a texture image (e.g. --tex Noise0.tpl=a.png),
                                repeatable; RLTP flip-book panes render it per frame
        --tex-dir DIR           shortcut: map Noise{i}.tpl -> DIR/tv_noise_{i}.png
"""
import os, sys, json, struct, base64, tempfile, zlib
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bnrtool
import brlan
import png2tpl


def _png_data_url(w, h, rgba):
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    raw = bytearray()
    for y in range(h):
        raw.append(0); raw += rgba[y * w * 4:(y + 1) * w * 4]
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))
    return "data:image/png;base64," + base64.b64encode(png).decode()


def _decode_tpl(blob):
    """A baked TPL -> PNG data URL (I8 / RGBA8), or None if unsupported."""
    if len(blob) < 20 or struct.unpack_from(">I", blob, 0)[0] != png2tpl.TPL_MAGIC:
        return None
    hs = struct.unpack_from(">I", blob, 8)[0]
    to = struct.unpack_from(">I", blob, hs)[0]
    h, w, fmt, off = struct.unpack_from(">HHII", blob, to)
    tiled = blob[off:]
    if fmt == png2tpl.I8:
        rgba = png2tpl.decode_i8(w, h, tiled)
    elif fmt == png2tpl.RGBA8:
        rgba = png2tpl.decode_rgba8(w, h, tiled)
    else:
        return None
    return _png_data_url(w, h, rgba)


# ---------------------------------------------------------------------------
# brlyt section walking (mirrors rom_icon_build.sections)
# ---------------------------------------------------------------------------
def sections(raw):
    _, _, _, hlen, cnt = struct.unpack_from(">IIIHH", raw, 0)
    out, pos = [], hlen
    for _ in range(cnt):
        magic = raw[pos:pos + 4]
        size = struct.unpack_from(">I", raw, pos + 4)[0]
        out.append((magic, raw[pos:pos + size]))
        pos += size
    return out


def _name(d, off=12):
    return d[off:off + 16].split(b"\x00")[0].decode("ascii", "replace")


def read_namelist(sec):
    """txl1 / fnl1: return the list of names in order."""
    num, off = struct.unpack_from(">HH", sec, 8)
    names = []
    for i in range(num):
        o = struct.unpack_from(">I", sec, 12 + off + i * 8)[0]
        end = sec.index(b"\x00", 12 + o)
        names.append(sec[12 + o:end].decode("ascii", "replace"))
    return names


def read_mat_tex_index(sec, mat_index):
    """mat1 -> TextureMap.tex_index of the given material (or None)."""
    num, off = struct.unpack_from(">HH", sec, 8)
    if mat_index >= num:
        return None
    mo = struct.unpack_from(">I", sec, 12 + off + mat_index * 4)[0]
    if (struct.unpack_from(">I", sec, mo + 60)[0] & 0xF) == 0:
        return None                                 # text material (no texture)
    return struct.unpack_from(">H", sec, mo + 0x40)[0]


def parse_pane(magic, d, mat1, texs):
    """Common pane fields + (for pic1) the resolved texture name."""
    visible = bool(d[8] & 0x01)
    origin = d[9]
    alpha = d[10]
    name = _name(d)
    tx, ty, tz = struct.unpack_from(">fff", d, 36)
    sx, sy = struct.unpack_from(">ff", d, 60)
    w, h = struct.unpack_from(">ff", d, 68)
    tex = None
    kind = magic.decode("ascii")
    out = {
        "name": name, "kind": kind, "visible": visible, "origin": origin,
        "alpha": alpha, "tx": tx, "ty": ty, "tz": tz,
        "sx": sx, "sy": sy, "w": w, "h": h, "tex": tex,
    }
    if magic == b"pic1":
        mi = struct.unpack_from(">H", d, 0x5C)[0]
        ti = read_mat_tex_index(mat1, mi)
        if ti is not None and ti < len(texs):
            out["tex"] = texs[ti]
        else:
            # texture-less material -> solid fill from vertex_colors[0] (RGBA)
            out["fill"] = list(d[0x4C:0x50])
        # UV tiling: max texcoord s/t > 1 means the texture repeats (REPEAT wrap),
        # e.g. tv noise 2x2 or the dmg grid's 6px cells. Draw it tiled, not stretched.
        if d[0x5E] >= 1 and len(d) >= 0x80:
            ss = [struct.unpack_from(">ff", d, 0x60 + i * 8) for i in range(4)]
            max_s = max(abs(s) for s, _ in ss)
            max_t = max(abs(t) for _, t in ss)
            if max_s > 1.001 or max_t > 1.001:
                out["tile"] = [max_s, max_t]
    elif magic == b"txt1":
        # txt1 extra starts at the common-header end (0x4C): text_alignment u8 @+8,
        # font_size f32 @+24 (see rom_icon_build.make_txt / Textbox::Header).
        base = 0x4C
        out["text_align"] = d[base + 8]
        out["font_size"] = struct.unpack_from(">f", d, base + 24)[0]
    return out


def parse_brlyt(raw):
    secs = sections(raw)
    mat1 = next((d for m, d in secs if m == b"mat1"), None)
    txl1 = next((d for m, d in secs if m == b"txl1"), None)
    texs = read_namelist(txl1) if txl1 else []
    panes = []
    for magic, d in secs:
        if magic in (b"pic1", b"txt1"):
            panes.append(parse_pane(magic, d, mat1, texs))
    return {"panes": panes, "textures": texs}


# ---------------------------------------------------------------------------
# .bnr -> inner icon files
# ---------------------------------------------------------------------------
def extract_member(bnr_path, member_name):
    data = open(bnr_path, "rb").read()
    for path, blob in bnrtool.u8_unpack(data):
        if path.strip("/").split("/")[-1] == member_name:
            inner = bnrtool.imd5_unwrap(blob)
            if inner[:4] == b"LZ77":
                inner = inner[4:]
            if inner[0] in (0x10, 0x11):
                inner = bnrtool.lz77_decompress(inner)
            files = dict(bnrtool.u8_unpack(inner))
            return {k.strip("/"): v for k, v in files.items()}
    raise SystemExit("member %s not found in %s" % (member_name, bnr_path))


# ---------------------------------------------------------------------------
# emit HTML
# ---------------------------------------------------------------------------
def build_model(bnr_path, tex_pngs=None, member="icon"):
    # fit per runtime texture (SetBannerPngImage* in OpeningBNR.cpp):
    #   cover  = crop to pane aspect (SetBannerPngImageCropped)
    #   aspect = letterbox/pillarbox (SetBannerPngImageAspect)
    #   fill   = stretch (default)
    if member == "banner":
        files = extract_member(bnr_path, "banner.bin")
        brlyt = next(v for k, v in files.items() if k.endswith("banner.brlyt"))
        layout = parse_brlyt(brlyt)
        start = next((v for k, v in files.items()
                      if k.endswith("banner_Start.brlan")), None)
        if start:
            anim = brlan.parse(start)
            anim["loop"] = True        # preview replays the intro so the motion is visible
        else:
            anim = {"frame_count": 1, "loop": False, "animators": [], "palettes": []}
        canvas = {"w": 608, "h": 456}
        ASPECT_TEX = {"Cover.tpl", "Studio.tpl", "EmuLogo.tpl", "SystemIcon.tpl"}
        COVER_TEX = {"Screenshot.tpl"}
        # Sample text for the fallback panes (hidden at runtime unless their art is
        # missing; shown here if toggled on). P_StudioText = publisher, P_CoverText
        # = game name.
        SAMPLE = {"P_RateLabel": "PEGI", "P_StudioText": "Nintendo",
                  "P_CoverText": "Super Metroid"}
    else:
        files = extract_member(bnr_path, "icon.bin")
        brlyt = next(v for k, v in files.items() if k.endswith("icon.brlyt"))
        brlan_raw = next(v for k, v in files.items() if k.endswith("icon.brlan"))
        layout = parse_brlyt(brlyt)
        anim = brlan.parse(brlan_raw)
        canvas = {"w": 128, "h": 96}
        ASPECT_TEX = {"Gamelogo.tpl"}
        COVER_TEX = {"Screenshot.tpl", "Title.tpl"}
        # Default sample strings for the fallback text panes (real text set at
        # runtime). A long game name is the default so clipping is visible.
        SAMPLE = {"T_Gamelogo": "Metroid Fusion (D, F, E)"}
    for p in layout["panes"]:
        tex = p.get("tex")
        p["fit"] = "aspect" if tex in ASPECT_TEX else ("cover" if tex in COVER_TEX else "fill")
        if p["kind"] == "txt1":
            p["sample"] = SAMPLE.get(p["name"], p["name"])
    # Texture art for the preview, keyed by texture name:
    #  1. BAKED TPLs read straight from the .bnr (so a self-contained bnr previews
    #     with no extra flags). Per-ROM layers are byte-identical placeholder clones
    #     -- detect those (blob seen >1x) and skip them so they stay colour boxes.
    #  2. Explicit --tex PNGs, which override (e.g. to preview a per-ROM screenshot).
    tex_images = {}
    tpls = {k.split("/")[-1]: v for k, v in files.items() if k.endswith(".tpl")}
    dup = Counter(tpls.values())
    for tname, blob in tpls.items():
        if dup[blob] > 1:                      # placeholder clone -> leave as colour box
            continue
        url = _decode_tpl(blob)
        if url:
            tex_images[tname] = url
    for name, path in (tex_pngs or {}).items():
        with open(path, "rb") as fh:
            tex_images[name] = "data:image/png;base64," + base64.b64encode(fh.read()).decode()
    return {
        "source": os.path.basename(bnr_path),
        "canvas": canvas,
        "frame_count": anim["frame_count"],
        "loop": bool(anim["loop"]),
        "panes": layout["panes"],
        "textures": layout["textures"],
        "palettes": anim.get("palettes", []),
        "animators": anim["animators"],
        "tex_images": tex_images,
    }


HTML = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<title>bnr icon preview - __SOURCE__</title>
<style>
  :root { color-scheme: dark; }
  /* --thumb: the slider thumb width; markers inset by half of it so they line
     up with where the thumb actually travels (the track is inset by that much). */
  :root { --thumb: 14px; --half: 7px; }
  html, body { height:100%; }
  /* app shell: fixed header + footer, middle row = scrolling canvas + fixed list,
     so neither the controls nor the layer list move when the canvas is scaled. */
  body { margin:0; font:13px/1.45 system-ui,sans-serif; background:#15171c; color:#d8dce3;
         display:flex; flex-direction:column; height:100vh; overflow:hidden; }
  header { flex:none; padding:10px 16px; border-bottom:1px solid #2a2e37; }
  header b { color:#fff; } header .note { color:#8b93a1; font-size:12px; }
  .mid { flex:1; display:flex; min-height:0; }
  main { flex:1; overflow:auto; padding:16px; }
  .stage { background:#0b0c10; padding:14px; border-radius:8px; display:inline-block; }
  canvas { display:block; image-rendering:pixelated; background:#000;
           outline:1px solid #2a2e37; }
  aside { flex:none; width:340px; overflow:auto; padding:16px; background:#12141a;
          border-left:1px solid #2a2e37; }
  footer { flex:none; background:#0b0c10; border-top:1px solid #2a2e37; padding:12px 16px; }
  .controls { display:flex; flex-direction:column; gap:10px; max-width:640px; margin:0 auto; }
  .row { display:flex; align-items:center; gap:10px; }
  .row label { color:#8b93a1; }
  button { background:#2a2e37; color:#e8ebf0; border:0; border-radius:5px;
           padding:6px 12px; cursor:pointer; font:inherit; }
  button:hover { background:#353a45; }
  /* styled range so the thumb width is known (= --thumb) on all browsers */
  input[type=range] { -webkit-appearance:none; appearance:none; height:6px; margin:0;
    background:#2a2e37; border-radius:3px; cursor:pointer; }
  input[type=range]::-webkit-slider-thumb { -webkit-appearance:none; appearance:none;
    width:var(--thumb); height:var(--thumb); border-radius:50%; background:#5b9dff; }
  input[type=range]::-moz-range-thumb { width:var(--thumb); height:var(--thumb);
    border:0; border-radius:50%; background:#5b9dff; }
  #scrub { display:block; width:100%; }
  .scrub { position:relative; }
  /* markers container inset by half a thumb on each side to match the track */
  .markers { position:relative; height:16px; margin:2px var(--half) 0; }
  .marker { position:absolute; transform:translateX(-50%); font-size:10px;
            color:#7c8494; white-space:nowrap; }
  .marker::before { content:''; position:absolute; top:-6px; left:50%; width:1px;
                    height:6px; background:#4a505c; }
  .readout { font-variant-numeric:tabular-nums; color:#fff; }
  aside { width:340px; }
  table { border-collapse:collapse; width:100%; font-size:12px; }
  th,td { text-align:left; padding:4px 6px; border-bottom:1px solid #23272f; }
  th { color:#8b93a1; font-weight:600; }
  .sw { display:inline-block; width:11px; height:11px; border-radius:2px;
        vertical-align:-1px; margin-right:6px; }
  .dim { color:#6b7280; }
  .bar { height:5px; background:#2a2e37; border-radius:3px; overflow:hidden; }
  .bar > i { display:block; height:100%; background:#5b9dff; }
  .drop { font-size:11px; color:#8b93a1; }
  .drop.has { color:#7bd88f; }
  .imgmark { cursor:pointer; color:#7bd88f; } .imgmark:hover { color:#ff8080; }
  code { background:#20242c; padding:1px 4px; border-radius:3px; }
  input.txt { width:150px; background:#20242c; color:#e8ebf0; border:1px solid #2a2e37;
              border-radius:3px; padding:2px 4px; font:inherit; }
</style></head>
<body>
<header>
  <b>ROM channel-icon preview</b> &mdash; <code>__SOURCE__</code>
  <div class="note">Timing matches the loader's hermite interpolation. Image layers
  are colour boxes (real art is swapped in on-device) &mdash; drag a PNG onto a row
  to preview it. Text layers render the (editable) sample string with the console's
  origin/alignment/size; the width &amp; clipping are approximate (browser font &ne;
  Wii system font).</div>
</header>
<div class="mid">
  <main>
    <div class="stage">
      <canvas id="cv" width="768" height="576"></canvas>
    </div>
  </main>
  <aside>
    <table><thead><tr><th></th><th>Layer</th><th>pos &middot; size</th><th>texture</th><th>&alpha;</th><th>scale</th></tr></thead>
    <tbody id="legend"></tbody></table>
  </aside>
</div>
<footer>
  <div class="controls">
    <div class="row">
      <button id="play">&#9208; Pause</button>
      <button id="restart">&#8635; Restart</button>
      <span class="readout" id="read"></span>
    </div>
    <div class="scrub">
      <input type="range" id="scrub" min="0" max="0" step="1" value="0">
      <div class="markers" id="markers"></div>
    </div>
    <div class="row">
      <label>Region</label>
      <button id="region">NTSC 60fps</button>
      <label>Zoom</label>
      <input type="range" id="zoom" min="1" max="16" step="1" value="6"
             style="flex:0 0 160px">
      <span class="readout" id="zoomval">6&times;</span>
      <label><input type="checkbox" id="loopchk" checked> loop</label>
    </div>
  </div>
</footer>
<script>
const MODEL = __MODEL__;
// --- hermite eval: mirrors Animator.cpp HermiteKeyHandler::GetFrame ----------
function hermite(keys, f) {
  // keys: [[frame,value,slope],...] sorted by frame
  let next = keys.findIndex(k => k[0] >= f);
  if (next === -1) next = keys.length - 1;
  let prev = next;
  if (f < keys[prev][0] && prev > 0) prev--;
  const p = keys[prev], n = keys[next];
  const nf = n[0] - p[0];
  if (Math.abs(nf) < 0.01) return p[1];
  let fn = f < p[0] ? p[0] : (f > n[0] ? n[0] : f);
  const t = (fn - p[0]) / nf, t2 = t*t, t3 = t2*t;
  return p[2]*nf*(t + t3 - 2*t2) + n[2]*nf*(t3 - t2)
       + p[1]*(1 + 2*t3 - 3*t2) + n[1]*(-2*t3 + 3*t2);
}
// index animators by name -> {alpha, sx, sy, tx, ty (hermite); rltp (step)}.
// Pane and material animators can share a name (e.g. P_Effect): the pane carries
// alpha, the material carries the RLTP texture-pattern flip-book. They don't
// collide here because they land in different fields.
const TRACKS = {};
for (const a of MODEL.animators) {
  const t = TRACKS[a.name] = TRACKS[a.name] || {};
  for (const tag of a.tags) for (const c of tag.channels) {
    if (tag.type === 'RLTP') { t.rltp = c.keys; continue; }   // step keys
    if (c.dtype !== 2) continue;  // hermite only
    const keys = c.keys;
    if (tag.type === 'RLVC' && c.target === 0x10) t.alpha = keys;
    else if (tag.type === 'RLPA') {
      if (c.target === 0) t.tx = keys; else if (c.target === 1) t.ty = keys;
      else if (c.target === 6) t.sx = keys; else if (c.target === 7) t.sy = keys;
    }
    else if (tag.type === 'RLTS') {   // texture SRT: slow scroll of the texture
      if (c.target === 0) t.texTx = keys; else if (c.target === 1) t.texTy = keys;
    }
  }
}
// step eval: last key with frame <= f (mirrors StepKeyHandler::GetFrame). Step
// keys are [frame, data1, data2]; data2 is the value (here the palette index).
function stepVal(keys, f) {
  let i = 0;
  while (i + 1 < keys.length && keys[i + 1][0] <= f) i++;
  return keys[i][2];
}
// active texture name for a pane at frame f: RLTP palette lookup if present,
// else the pane's static texture.
function activeTex(p, f) {
  const t = TRACKS[p.name];
  if (t && t.rltp && MODEL.palettes.length) {
    const idx = stepVal(t.rltp, f);
    if (idx < MODEL.palettes.length) return MODEL.palettes[idx];
  }
  return p.tex;
}
// per-layer colour + optional user image
const PALETTE = ['#444','#e0607e','#5bb26b','#d8a84b','#6aa6e8','#b57be0','#4bc4c4'];
const COLORS = {}, IMAGES = {};
MODEL.panes.forEach((p,i)=> COLORS[p.name] = PALETTE[i % PALETTE.length]);

// baked-in texture images (keyed by texture name), e.g. the flip-book noise
// frames. Drawn for RLTP panes per the active-texture lookup; a user-dragged
// per-pane image (IMAGES) still overrides.
const TEX_IMAGES = {};
for (const [name, url] of Object.entries(MODEL.tex_images || {})) {
  const img = new Image();
  img.onload = () => { if (typeof render === 'function') render(); };
  img.src = url;
  TEX_IMAGES[name] = img;
}

// persist dragged-in art as data URLs in localStorage, scoped to this .bnr, so
// it reloads automatically. (A file *path* can't be stored and re-read by the
// browser without re-picking the file, so we keep the pixels.)
const LS_KEY = 'bnrPreview:' + MODEL.source;          // dragged-in art (data URLs)
const LS_HIDDEN = 'bnrPreview:hidden:' + MODEL.source; // hidden-layer flags
const LS_TEXT = 'bnrPreview:text:' + MODEL.source;     // edited sample strings
function loadStore() { try { return JSON.parse(localStorage.getItem(LS_KEY)) || {}; }
                       catch (e) { return {}; } }
function saveStore(s) { try { localStorage.setItem(LS_KEY, JSON.stringify(s)); }
                        catch (e) { alert('Could not save image (storage full?): ' + e); } }
function loadHidden() { try { return JSON.parse(localStorage.getItem(LS_HIDDEN)) || {}; }
                        catch (e) { return {}; } }
function saveHidden() { try { localStorage.setItem(LS_HIDDEN, JSON.stringify(HIDDEN)); }
                        catch (e) {} }
const HIDDEN = loadHidden();
// sample text per txt1 pane: stored edits override the build-time defaults.
function loadText() { try { return JSON.parse(localStorage.getItem(LS_TEXT)) || {}; }
                      catch (e) { return {}; } }
function saveText() { try { localStorage.setItem(LS_TEXT, JSON.stringify(SAMPLE_TEXT)); }
                      catch (e) {} }
const SAMPLE_TEXT = {};
{ const stored = loadText();
  for (const p of MODEL.panes) if (p.kind === 'txt1')
    SAMPLE_TEXT[p.name] = (p.name in stored) ? stored[p.name] : p.sample; }
function setImage(name, dataURL, markEl) {
  const img = new Image();
  img.onload = () => { if (typeof render === 'function') render(); };
  img.src = dataURL;
  IMAGES[name] = img;
  if (markEl && !markEl.querySelector('.imgmark'))
    markEl.insertAdjacentHTML('beforeend',
      ' <span class="dim imgmark">(img &times;)</span>');
}
function clearImage(name, markEl) {
  delete IMAGES[name];
  const s = loadStore(); delete s[name]; saveStore(s);
  const m = markEl && markEl.querySelector('.imgmark'); if (m) m.remove();
  render();
}

function evalPane(p, f) {
  const t = TRACKS[p.name] || {};
  const a  = t.alpha ? hermite(t.alpha, f) : p.alpha;
  const sx = t.sx ? hermite(t.sx, f) : p.sx;
  const sy = t.sy ? hermite(t.sy, f) : p.sy;
  const tx = t.tx ? hermite(t.tx, f) : p.tx;
  const ty = t.ty ? hermite(t.ty, f) : p.ty;
  const texTx = t.texTx ? hermite(t.texTx, f) : 0;   // texture-SRT scroll (fractions)
  const texTy = t.texTy ? hermite(t.texTy, f) : 0;
  return { alpha: Math.max(0, Math.min(255, a)), sx, sy, tx, ty, texTx, texTy };
}

// Draw a texture that scrolls within the pane (RLTS). The image is scaled to the
// pane box and tiled (3x3) with a wrap offset, clipped to the pane, so a slow
// translate reads as the texture drifting across the screen.
function drawScroll(img, cx, cy, w, h, offX, offY) {
  const ox = (((offX % 1) + 1) % 1) * w, oy = (((offY % 1) + 1) % 1) * h;
  ctx.save();
  ctx.beginPath(); ctx.rect(cx - w/2, cy - h/2, w, h); ctx.clip();
  for (let dx = -1; dx <= 1; dx++) for (let dy = -1; dy <= 1; dy++)
    ctx.drawImage(img, cx - w/2 - ox + dx*w, cy - h/2 - oy + dy*h, w, h);
  ctx.restore();
}

// Tile a texture tx*ty times across the pane (REPEAT wrap, UV 0..tx/0..ty), e.g.
// the dmg grid's 6px cells or the tv noise 2x2. Partial edge tiles are clipped.
function drawTiled(img, cx, cy, w, h, tx, ty) {
  const cw = w / tx, ch = h / ty;
  ctx.save();
  ctx.beginPath(); ctx.rect(cx - w/2, cy - h/2, w, h); ctx.clip();
  for (let j = 0; j < Math.ceil(ty); j++)
    for (let i = 0; i < Math.ceil(tx); i++)
      ctx.drawImage(img, cx - w/2 + i*cw, cy - h/2 + j*ch, cw, ch);
  ctx.restore();
}

const cv = document.getElementById('cv'), ctx = cv.getContext('2d');
const CW = MODEL.canvas.w, CH = MODEL.canvas.h;
let ZOOM = 6;
function resize() { cv.width = CW*ZOOM; cv.height = CH*ZOOM;
  ctx.imageSmoothingEnabled = false; }
resize();

function checker() {
  const s = 8*ZOOM/6;
  for (let y=0;y<cv.height;y+=s) for (let x=0;x<cv.width;x+=s)
    { ctx.fillStyle = ((x/s+y/s)&1)?'#1a1c22':'#23262e';
      ctx.fillRect(x,y,s,s); }
}

// Render a text pane the way the console does: Textbox::Draw's xPos/yPos formula
// (source/banner/Textbox.cpp) placed in the pane's local space, whose origin
// (0,0) is the pane translate point = (cx,cy) here, +y up. Browser font metrics
// differ from the Wii system font, so the width (hence clipping) is approximate,
// but origin/alignment/scale and centring match. A faint box shows the pane rect.
function drawText(p, cx, cy, w, h, a) {
  const text = SAMPLE_TEXT[p.name] || '';
  const fs = p.font_size || 14;
  const align = p.text_align || 0;
  const originX = p.origin % 3;              // 0 left, 1 centre, 2 right
  const originY = 2 - Math.floor(p.origin / 3);
  const alignHor = align % 3;
  const alignVer = Math.floor(align / 3);
  // pane box outline (dashed), so the text's placement vs the pane rect is visible
  ctx.save();
  ctx.globalAlpha = Math.min(1, a) * 0.5;
  ctx.strokeStyle = COLORS[p.name]; ctx.lineWidth = 1; ctx.setLineDash([4, 3]);
  ctx.strokeRect(cx - w/2, cy - h/2, w, h);
  ctx.restore();
  if (!text) return;
  ctx.font = (fs * ZOOM) + 'px system-ui';
  const tw = ctx.measureText(text).width / ZOOM;   // -> layout units (approx)
  const fh = fs;                                    // single line
  const xPos = -0.5 * (originX * p.w + alignHor * (-p.w + tw));
  const yPos = -0.5 * (alignVer * -fh + p.h * (alignVer - (2 - originY))) - fs;
  const gx = cx + xPos * ZOOM;
  const gy = cy - (yPos + fs/2) * ZOOM;             // +y up, baseline->middle
  ctx.textAlign = 'left'; ctx.textBaseline = 'middle';
  ctx.fillStyle = 'rgba(255,255,255,' + a + ')';
  ctx.fillText(text, gx, gy);
}

function draw(f) {
  checker();
  for (const p of MODEL.panes) {
    if (HIDDEN[p.name]) continue;
    const s = evalPane(p, f);
    const a = s.alpha/255;
    if (a <= 0.003) continue;
    // origin = centre; +y is up. pane centre in canvas px:
    const cx = (CW/2 + s.tx) * ZOOM;
    const cy = (CH/2 - s.ty) * ZOOM;
    const w = p.w * s.sx * ZOOM, h = p.h * s.sy * ZOOM;
    ctx.globalAlpha = a;
    // user-dragged per-pane art overrides; else the active texture's baked image
    // (RLTP-resolved per frame for flip-book panes like the noise effect).
    const img = IMAGES[p.name] || TEX_IMAGES[activeTex(p, f)];
    const tk = TRACKS[p.name] || {};
    const scrolls = !!(tk.texTx || tk.texTy);
    if (!img && p.fill) {                     // texture-less pane: solid vertex fill
      ctx.globalAlpha = a * (p.fill[3] / 255);
      ctx.fillStyle = `rgb(${p.fill[0]},${p.fill[1]},${p.fill[2]})`;
      ctx.fillRect(cx - w/2, cy - h/2, w, h);
      ctx.globalAlpha = 1;
      continue;
    }
    if (p.kind === 'txt1') {
      drawText(p, cx, cy, w, h, a);
    } else if (img && img.complete && img.naturalWidth && scrolls) {
      drawScroll(img, cx, cy, w, h, s.texTx, s.texTy);   // RLTS texture scroll
    } else if (img && img.complete && img.naturalWidth && p.tile) {
      drawTiled(img, cx, cy, w, h, p.tile[0], p.tile[1]); // UV>1 REPEAT tiling
    } else if (img && img.complete && img.naturalWidth) {
      if (p.fit === 'aspect') {
        // letterbox/pillarbox, preserving aspect -- SetIconPngImageAspect
        const ar = img.naturalWidth/img.naturalHeight, pr = w/h;
        let dw = w, dh = h;
        if (ar > pr) dh = w/ar; else dw = h*ar;
        ctx.drawImage(img, cx-dw/2, cy-dh/2, dw, dh);
      } else if (p.fit === 'cover') {
        // crop to the pane aspect, preserving aspect -- SetIconPngImageCropped
        const iw = img.naturalWidth, ih = img.naturalHeight, ar = iw/ih, pr = w/h;
        let sw = iw, sh = ih;
        if (ar > pr) sw = ih*pr; else sh = iw/pr;   // crop the long dimension, centred
        ctx.drawImage(img, (iw-sw)/2, (ih-sh)/2, sw, sh, cx-w/2, cy-h/2, w, h);
      } else {
        // stretch to fill the pane box -- SetIconPngImage
        ctx.drawImage(img, cx-w/2, cy-h/2, w, h);
      }
    } else {
      ctx.fillStyle = COLORS[p.name];
      ctx.fillRect(cx-w/2, cy-h/2, w, h);
      ctx.globalAlpha = Math.min(1, a);
      ctx.strokeStyle = 'rgba(255,255,255,.35)';
      ctx.lineWidth = 1; ctx.strokeRect(cx-w/2, cy-h/2, w, h);
      ctx.fillStyle = 'rgba(255,255,255,.9)';
      ctx.font = Math.max(9,ZOOM*1.6)+'px system-ui';
      ctx.textAlign='center'; ctx.textBaseline='middle';
      ctx.fillText(p.name, cx, cy);
    }
    ctx.globalAlpha = 1;
  }
}

// --- legend ----------------------------------------------------------------
const legend = document.getElementById('legend');
const STORE = loadStore();
const barEls = {};
const escapeHtml = s => s.replace(/[&<>"]/g, c =>
  ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
for (const p of MODEL.panes) {
  const tr = document.createElement('tr');
  // 3rd column: texture name for images, or an editable sample string for text
  // panes (annotated with the on-device font size + alignment).
  const col3 = p.kind === 'txt1'
    ? `<td><input class="txt" value="${escapeHtml(SAMPLE_TEXT[p.name])}"`
      + ` title="sample text — ${p.font_size.toFixed(0)}px, origin ${p.origin}, align ${p.text_align}">`
      + ` <span class="dim">${p.font_size.toFixed(0)}px</span></td>`
    : `<td class="dim">${p.tex||'&mdash;'}</td>`;
  // authored brlyt geometry: translate (centre-origin, +y up) + size, as `dump` shows
  const geo = `<td class="dim" title="brlyt translate (centre-origin, +y up) &amp; size">`
    + `T(${Math.round(p.tx)},${Math.round(p.ty)}) &middot; ${Math.round(p.w)}&times;${Math.round(p.h)}</td>`;
  tr.innerHTML = `<td><input type="checkbox" class="vis" checked title="show layer"></td>`
    + `<td><span class="sw" style="background:${COLORS[p.name]}"></span>${p.name}`
    + ` <span class="dim">${p.kind}</span></td>`
    + geo
    + col3
    + `<td><div class="bar"><i></i></div></td>`
    + `<td class="scaleval dim">1.00</td>`;
  const txtEl = tr.querySelector('.txt');
  if (txtEl) txtEl.oninput = e => {
    SAMPLE_TEXT[p.name] = e.target.value; saveText(); render(); };
  const visEl = tr.querySelector('.vis');
  visEl.checked = !HIDDEN[p.name];                 // restore stored state
  tr.style.opacity = visEl.checked ? '' : '.45';
  visEl.onchange = e => {
    HIDDEN[p.name] = !e.target.checked; saveHidden();
    tr.style.opacity = e.target.checked ? '' : '.45'; render(); };
  // drag/drop image
  tr.title = 'drag a PNG here to preview real art';
  tr.ondragover = e => { e.preventDefault(); tr.style.outline='1px solid #5b9dff'; };
  tr.ondragleave = () => tr.style.outline='';
  const nameCell = tr.querySelectorAll('td')[1];
  tr.ondrop = e => { e.preventDefault(); tr.style.outline='';
    const file = e.dataTransfer.files[0]; if (!file) return;
    const fr = new FileReader();
    fr.onload = () => { const url = fr.result;
      setImage(p.name, url, nameCell);
      const s = loadStore(); s[p.name] = url; saveStore(s); render(); };
    fr.readAsDataURL(file);
  };
  nameCell.addEventListener('click', e => {
    if (e.target.classList.contains('imgmark')) clearImage(p.name, nameCell); });
  legend.appendChild(tr);
  barEls[p.name] = { bar: tr.querySelector('.bar > i'), scale: tr.querySelector('.scaleval') };
  if (STORE[p.name]) setImage(p.name, STORE[p.name], nameCell);   // restore on load
}
function updateLegend(f) {
  for (const p of MODEL.panes) {
    const s = evalPane(p, f);
    barEls[p.name].bar.style.width = (s.alpha/255*100).toFixed(0)+'%';
    barEls[p.name].scale.textContent = s.sx.toFixed(2);
  }
}

// --- timeline markers from keyframe times ----------------------------------
const markers = document.getElementById('markers');
const times = new Set();
for (const a of MODEL.animators) for (const tag of a.tags) {
  if (tag.type === 'RLTP') continue;   // skip the dense per-frame flip-book keys
  for (const c of tag.channels) for (const k of c.keys) times.add(Math.round(k[0]));
}
// the markers box is already inset by half a thumb on each side (CSS), so a
// marker at fraction pct of the *track* sits at pct across that box.
[...times].sort((a,b)=>a-b).forEach(fr => {
  const m = document.createElement('div'); m.className='marker';
  m.style.left = (fr/MODEL.frame_count*100)+'%';
  m.textContent = fr; markers.appendChild(m);
});

// --- transport -------------------------------------------------------------
const scrub = document.getElementById('scrub');
scrub.max = MODEL.frame_count;
const read = document.getElementById('read');
let FPS = 60, playing = true, frame = 0, last = performance.now();

function fmt(f) {
  const sec = f/FPS;
  return `frame ${Math.floor(f)} / ${MODEL.frame_count}  &middot;  ${sec.toFixed(2)}s`
       + ` / ${(MODEL.frame_count/FPS).toFixed(2)}s`;
}
function render() {
  draw(frame); updateLegend(frame);
  scrub.value = Math.floor(frame);
  read.innerHTML = fmt(frame);
}
function tick(now) {
  if (playing) {
    frame += (now - last)/1000 * FPS;
    if (frame >= MODEL.frame_count) {
      if (document.getElementById('loopchk').checked) frame %= MODEL.frame_count;
      else { frame = MODEL.frame_count; playing = false; playBtn.innerHTML='&#9654; Play'; }
    }
    render();
  }
  last = now; requestAnimationFrame(tick);
}
const playBtn = document.getElementById('play');
playBtn.onclick = () => { playing = !playing;
  playBtn.innerHTML = playing ? '&#9208; Pause' : '&#9654; Play';
  if (playing && frame >= MODEL.frame_count) frame = 0; };
document.getElementById('restart').onclick = () => { frame = 0; render(); };
scrub.oninput = () => { frame = +scrub.value; playing=false;
  playBtn.innerHTML='&#9654; Play'; render(); };
document.getElementById('region').onclick = (e) => {
  FPS = FPS === 60 ? 50 : 60;
  e.target.textContent = FPS === 60 ? 'NTSC 60fps' : 'PAL 50fps'; render(); };
const zoomEl = document.getElementById('zoom'), zoomVal = document.getElementById('zoomval');
zoomEl.oninput = () => { ZOOM = +zoomEl.value; zoomVal.innerHTML = ZOOM+'&times;';
  resize(); render(); };

render();
requestAnimationFrame(tick);
</script>
</body></html>
"""


def main():
    argv = sys.argv[1:]
    if not argv or argv[0] in ("-h", "--help"):
        print(__doc__); sys.exit(0 if argv else 1)
    bnr_path, out, tex_pngs, member = None, None, {}, "icon"
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "-o":
            out = argv[i + 1]; i += 2
        elif a == "--member":                    # icon (default) | banner
            member = argv[i + 1]; i += 2
        elif a == "--tex":                       # --tex NAME=path.png  (repeatable)
            name, path = argv[i + 1].split("=", 1)
            tex_pngs[name] = path; i += 2
        elif a == "--tex-dir":                   # map DIR's conventional TV-fx PNGs
            d = argv[i + 1]
            for n in range(16):
                p = os.path.join(d, "tv_noise_%d.png" % n)
                if os.path.exists(p): tex_pngs["Noise%d.tpl" % n] = p
            for fname, tex in (("tv_vignette.png", "Vignette.tpl"),
                               ("tv_gradient.png", "Gradient.tpl")):
                fp = os.path.join(d, fname)
                if os.path.exists(fp): tex_pngs[tex] = fp
            i += 2
        elif bnr_path is None:
            bnr_path = a; i += 1
        else:
            i += 1
    if out is None:
        # Default to the temp dir -- previews are a dev artifact and must not land
        # next to the .bnr in data/binary (filelist.sh would try to embed them).
        base = os.path.splitext(os.path.basename(bnr_path))[0]
        out = os.path.join(tempfile.gettempdir(), base + ".preview.html")

    model = build_model(bnr_path, tex_pngs, member)
    html = (HTML
            .replace("__MODEL__", json.dumps(model))
            .replace("__SOURCE__", model["source"]))
    open(out, "w").write(html)
    print("wrote %s" % out)
    print("  frame_count=%d  panes=%d  animators=%d  tex_images=%d"
          % (model["frame_count"], len(model["panes"]), len(model["animators"]),
             len(model["tex_images"])))
    print("  open it: open %s" % out)


if __name__ == "__main__":
    main()
