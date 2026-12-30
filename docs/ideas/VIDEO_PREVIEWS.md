# Banner-screen video previews (future idea — research only)

Status: **research / not started.** Captured from a design discussion; no code yet.
Kept here, separate from the shipped feature docs, because it is not implemented.

## Goal
Play short preview videos (from screenscraper.fr) on the banner / game-details screen
for ROM entries, similar to how retail Wii games show an animated banner.

Hard constraint from the user: **everything must run on the Wii.** No PC-side helper
and no companion server. A *separate* homebrew app (not part of USB Loader GX itself)
is acceptable and in fact preferred.

## Wii hardware reality
See [../wii/MEMORY_AND_BOOT.md](../wii/MEMORY_AND_BOOT.md) §1 for the base specs
(Broadway @ 729 MHz, 24 MB MEM1 + 64 MB MEM2). The video-specific points:

- **No hardware H.264/MPEG-4 decoder.** H.264 decode is pure software and heavy.
- Native cheap-to-play animation = Nintendo's **brlyt/brlan** layout format (what
  `source/banner/` already implements) — not video.
- Nintendo's native **video** format is **THP**: essentially per-frame JPEG (MJPEG-like)
  + optional ADPCM audio in a simple, documented container. The Wii decodes it
  efficiently; it's what retail games use for FMV.

## Codebase state
- No video decoder in the tree. Only `source/SoundOperations/Mp3Decoder.cpp` (audio
  only). `mpeg`/`mp4` grep hits are incidental strings, not a pipeline.
- The banner system (`source/banner/`) is brlyt/brlan; it has **no THP player**. A
  minimal THP player would have to be written.

## screenscraper.fr API findings
- `jeuInfos.php` returns a `medias` section per game listing available assets.
- Video media keys: `video`, **`video-normalized`**, plus `videotable`, `videotable4k`,
  `videofronton16-9`, `videofronton4-3`, `videodmd`, `videotopper`.
- **All video media are H.264 in an MP4 container.** The `mediaformat` param only
  *describes* an asset — it is **not** a transcoder. There is **no API option to get a
  Wii-native / lighter codec.**
- **`video-normalized`** is the one to use: standardized framerate/dimensions/length,
  much smaller than raw `video`, often the only one present. Convention (Skyscraper,
  RomM, etc.): try `video-normalized`, fall back to `video`. The exact encoding profile
  isn't published, but these clips are small/short/low-res — which is what makes
  on-device decode feasible.

### Key conclusion
There is no way to avoid decoding H.264 on the Wii — the API will not do the hard part
for you. The saving grace: `video-normalized` is tiny, so it's one short low-res clip
per game, not a movie.

## Proposed architecture (separate on-Wii app)
Keep the heavy work out of USB Loader GX:

1. **Network + API** — query `jeuInfos.php`, read `medias`, pick `video-normalized`
   (fallback `video`), download the MP4 to SD/USB.
2. **Decode** — H.264 → raw frames via a **Wii ffmpeg/libavcodec port** (WiiMC proves
   libavcodec runs on Broadway). Non-real-time is fine.
3. **Encode** — frames → MJPEG wrapped in the **THP container** (ADPCM audio optional;
   dropping audio keeps it simple).
4. **Output** — write `<game>.thp` next to the cover, in the path convention the ROM
   launcher expects.

Then USB Loader GX stays dumb: it only needs a small THP player on the banner screen —
no decode, no ffmpeg, no network.

## Main risks to validate first (before building UI)
- **ffmpeg-on-Wii footprint** — can a stripped libavcodec (H.264 decode + MJPEG encode
  only) be built with devkitPPC and fit in MEM2 alongside the app? Make-or-break.
- **THP muxing** — get one real clip round-tripping end to end (mp4 → thp → plays in a
  THP viewer) before building anything around it.

## Next research step (deferred)
Investigate existing Wii ffmpeg ports — WiiMC's libavcodec build, or a devkitPPC
portlib — to gauge how hard step 2 (decode) really is.

## Sources
- ScreenScraper Web API 2: https://www.screenscraper.fr/webapi2.php?alpha=0&numpage=0
- Skyscraper "standardized video" issue #162: https://github.com/muldjord/skyscraper/issues/162
- RomM add video-normalized #3074: https://github.com/rommapp/romm/issues/3074
- Skyscraper scraping modules: https://gemba.github.io/skyscraper/SCRAPINGMODULES/
