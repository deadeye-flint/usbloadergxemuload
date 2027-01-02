# ROM game IDs & metadata

Emulated ROMs carry no 6-char disc ID, but the loader needs one to key per-game state
(favourites, play stats) and to drive sorting and artwork. This doc covers the
CRC-derived ID scheme, the per-ROM sidecar XML, the startup title cache, and how ROMs
plug into the shared title/sort machinery. See
[ROM_LAUNCHER.md](ROM_LAUNCHER.md) for list building and
[ROM_ARTWORK.md](ROM_ARTWORK.md) for how art keys off the ROM filename.

Code: `source/usbloader/RomID.{cpp,h}`, `source/settings/RomTitlesCache.{cpp,h}`,
`source/xml/GameTDB.{cpp,hpp}`, `source/prompts/gameinfo.cpp`.

---

## 1. The CRC-derived game ID

The ID is derived from the ROM's **CRC32**: `crc_to_game_id()` encodes the 32-bit CRC
as **6 base-62 characters**. Every such ID starts lowercase `a`–`e`, so it can never
collide with a real uppercase disc ID (e.g. `RMGE01`) — and so ROM IDs are
recognizable as synthetic throughout the codebase.

**⚠ Hard constraint — ArtFetcher GX parity.** `crc_to_game_id()` **and** the
header-strip rules are **byte-for-byte identical** to the sibling tool ArtFetcher GX
(`../artfetchergx/source/cover.cpp` + `main.cpp`), so both tools compute the **same
ID** for a given ROM. Do **not** change one without the other. Self-test vectors:
`0x00000000 → "aaaaaa"`, `0xFFFFFFFF → "eQPpmd"`.

**Header stripping** (so the CRC matches ArtFetcher and is copier-header-independent):
SNES 512-byte copier header when `filesize % 1024 == 512`; NES 16-byte iNES header;
other systems hashed clean.

### Why CRC, and its limits

This replaced an earlier scheme (`"%c%c%04X"` = 2-char system prefix + a 16-bit FNV
hash of the *filename*), whose 64 K slots per system collided routinely (~50% odds by
~300 ROMs) and whose state followed the filename, not the content. The CRC ID is
content-addressed: a rename keeps a ROM's stats, and a true duplicate correctly shares
them. Base-62 adds no collisions (62⁶ > 2³², lossless), so two IDs collide **iff their
CRC32s are equal** — birthday-bounded at ≈ N²/2³³ (~0.01% at 1 K ROMs, ~1.2% at 10 K):
negligible for real libraries, not zero. **Accepted edge case:** `RomComputeCRC`
returns `0xFFFFFFFF` on a read failure (→ `"eQPpmd"`) and `0` for an empty file (→
`"aaaaaa"`), so multiple unreadable/empty ROMs share state; left as-is (hardening would
mean a filename fallback or a wider hash — the latter breaks ArtFetcher parity).

The symptom of a collision is only two ROMs sharing a favourite/stats rank; covers and
launch key off `title`/`path`, not the id, so they are unaffected.

---

## 2. The per-ROM sidecar XML

Metadata lives in the system's **metadata folder** as `<rom basename>.xml` — a
single-`<game>` node shaped like a GameTDB/wiitdb entry:

```
<id>, <crc>, <locale lang="EN"> <title>/<synopsis>, <developer>, <publisher>,
<date>, <genre>, <rating>, <input>
```

**Where it lives.** The folder is the system's `<meta>` path in `roms.xml`
(`RomSystem::meta_path`), which defaults to a sibling of the ROM folder named
`<romfolder>-meta` (ROMs in `usb1:/roms/gba/` → sidecars in `usb1:/roms/gba-meta/`).
This keeps the ROM folders themselves free of the XML clutter. The single path builder
is `RomSidecarPath()` (`source/usbloader/RomID.cpp`): it resolves the ROM's system via
`RomConfig.GetSystemForROM()` and returns `<meta_path><basename>.xml`, so every reader
and the writer route through the meta folder at once. The meta folder is created on
demand (`CreateSubfolder`) before the first write. `CRomConfig::Load` self-populates an
empty/absent `<meta>` with the default, so pre-`<meta>` configs migrate transparently.
ArtFetcher GX (which generates the rich sidecars) targets the same meta folder.

ArtFetcher GX writes a **rich** sidecar; the loader writes a **minimal** one (`<id>`,
name, `<crc>`, EN `<title>`) when a ROM has none. The loader **never clobbers** an
existing file. The `<game name>` attribute keeps the raw filename (the art-lookup key,
§ROM_ARTWORK), but the EN `<title>` is written **normalized** — region/language tags
stripped via `RomNormalizeTitle` — so it matches ArtFetcher's already-clean title and
seeds regional-variant grouping (see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §11, which
re-applies the same normalization at scan time as the self-healing group key).

**The `<archived>` flag (loader-only, additive).** The ROM-launcher archive feature
(see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §10) stores its durable state as an
`<archived>1</archived>` element on the `<game>` node. This is the **source of truth**:
it survives a title-cache clear (a cold rebuild re-reads it via `ResolveRomGameID`) and
archiving **never moves or renames** the ROM file. It is **additive metadata only** —
it does **not** participate in the CRC, the id, or any of the minimal-sidecar fields that
mirror ArtFetcher GX, so the parity constraint in §1 is untouched. `ResolveRomGameID`
takes a `bool *archived` out-param (false when absent); `RomSetArchived(rompath, bool)`
sets/clears the element (creating a minimal sidecar first if the ROM has none). An
external ArtFetcher GX rewrite that drops the element would simply un-archive the game;
the user can re-archive — accepted.

**The `<activevariant>` flag (loader-only, additive).** Regional-variant grouping
(see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §11) collapses the regional dumps of one game to a
single library entry and marks exactly one of them **active** (the one shown and launched)
with an `<activevariant>1</activevariant>` element on the `<game>` node
(`RomSetActiveVariant`). Like `<archived>` it is additive metadata only — it does **not**
participate in the CRC, the id, or any ArtFetcher-mirrored field — and is the durable
source of truth for the choice (a cold rebuild re-reads it via `ResolveRomGameID`'s
`active` out-param). Group *membership* is not persisted: it is recomputed in memory each
scan by normalized title, so only the active choice needs a home. An ArtFetcher GX rewrite
that drops the element just lets the scan re-pick a default active variant.

**On-boot flow (`RomList::LoadROMList`).** For each ROM: if a sidecar exists in the meta
folder, read `<id>` (the hash is "cached" by the file's existence) and use the sidecar
`<title>` for display; if absent, hash the ROM (header-stripped per §1), synthesize the
ID, and write a minimal sidecar. A "Generating game IDs…" progress bar covers the
first-boot hash of a freshly-added batch.

**Lookup / display.** The game-info screen (`source/prompts/gameinfo.cpp`) loads the
sidecar directly via `GameTDB::LoadGameXMLFile()` — a single-`<game>` mode that
short-circuits the offset-indexed `wiitdb.xml` path and reuses every field getter
(incl. `GetSynopsis`). The detail banner reads publisher/players/rating from the same
sidecar (see [ROM_ARTWORK.md](ROM_ARTWORK.md) §detail-banner).

---

## 3. Startup title cache (`RomTitlesCache.bin`)

Resolving IDs by opening + parsing every sidecar on each boot is the dominant startup
cost for a settled library. Mirroring the Wii list's `TitlesCache.bin`: when **Cache
Titles** (`Settings.CacheTitles`) is ON, `LoadROMList()` persists each ROM's
`{id, title, players, archived, active}` keyed by full path in `RomTitlesCache.bin` (same
folder as the Wii cache, `Settings.titlestxt_path`). The `archived` field is the fast path
for the sidecar's `<archived>` flag (§2): a warm boot knows a ROM's archive state without
re-parsing its sidecar. The cache **always records every ROM** (archived or not, hidden or
not); archive mode only filters the *display* list — see [ROM_LAUNCHER.md](ROM_LAUNCHER.md)
§10. Adding the field bumped the cache format to **v3** (a v2 file is discarded and
re-resolved once from the sidecars).

The `active` field (cache **v4**) is the fast path for the sidecar's `<activevariant>`
flag (§2), so a warm boot knows which variant of a regional-variant group is the shown one
without opening a sidecar (see [ROM_LAUNCHER.md](ROM_LAUNCHER.md) §11). Note the cache
stores only the durable per-file `active` flag, **not** the derived "hidden" state: whether
a variant is hidden depends on which sibling files exist, so it is recomputed each scan
from the in-memory grouping (`group size > 1 && !active`). Adding `active` bumped the
format to v4 (a v3 file is discarded and re-resolved once from the sidecars). A
per-variant toggle (the banner's **Switch Version**) flips the two affected records via
`CRomTitlesCache::SetActiveSwitch`, keeping the cache consistent with the sidecars.

- **Cache hit** → set the `discHdr` with no sidecar open and no hash. The list (covers
  key off the filename, §ROM_ARTWORK) is fully served from the cache; the sidecar's
  richer metadata is parsed only when a game's banner/info is shown.
- **Cache miss** → resolve as above (also returning `<input players>`) and append to
  the file.
- With caching **OFF**, the parse-every-boot behaviour is unchanged (fine for small
  libraries).

### Validity = path presence, not a size token (no per-file `stat()`)

The cache is keyed by full ROM path, and **presence of the path is the only validity
test**. The build still does one `readdir` per system folder (cheap, sequential), but it
does **no per-file `stat()`** — so a warm boot on a settled library is `readdir` +
in-memory map lookups, nothing more. `readdir` already tells us the filename set, which
is all the cache key needs: added files miss (and get resolved), removed files simply
aren't looked up (and drop out on the next `Save()`), renames look like an add + a
remove.

**Accepted blind spot:** an *in-place* replacement of a ROM under the **same filename**
is not noticed — the path still hits the cache, so the stale `{id, title, players}` is
served. Covers/launch key off the filename so they stay correct; only the synthetic id
and display title would be stale. The manual **Clear Cache** action is the escape hatch
(a dedicated "Rescan" could be added later). This is deliberate: the earlier design kept
a file-size token (a `stat()` per ROM) purely to catch this case, but that `stat()` was
the dominant repeating cost on FAT/USB, and catching same-name replacements wasn't worth
paying it on every boot. Dropping the token bumped the cache format to v2 (a v1 file is
discarded and rebuilt once).

### Rejected alternative: directory-mtime scan gate

Before the path-presence approach we explored skipping even the `readdir` by gating the
whole scan on each system directory's `st_mtime` (trust the cache wholesale when no ROM
dir is newer than the cache file). **This does not work on libfat.** A one-shot
on-hardware probe (temporary code, since removed) created and deleted files in a FAT
directory and re-`stat`ed it: **none** of `st_mtime`, `st_ctime`, or `st_atime` moved on
add or delete (`st_ctime` is creation time, not POSIX status-change; `st_atime` is a
date-only field). With no directory timestamp that reacts to its contents changing, the
gate would miss added/removed ROMs — unsafe, so it was abandoned in favour of the
`readdir` + path-presence scheme above. Don't re-attempt the mtime gate without first
re-confirming libfat behaviour.

---

## 4. Sort/title integration (the shared contract)

Each ROM's `id → title/players` is registered into `GameTitles` (followed by
`SortTitleList()` to keep the binary-search `GetTitle()` invariant), so the *players*
and *title* sorts work through the existing sort callbacks. **This is the same
contract every source follows**, not a ROM special case: `GameTitles` is the shared
id→title/players store all sort callbacks read, and `GCGames` already does the same
`SetGameTitle` + `SortTitleList` dance. The only ROM-specific difference is the data
source — GC/Wii IDs are real GameTDB IDs from `wiitdb.xml`, whereas ROM IDs are
synthetic (CRC-derived, `a`–`e` prefix) and deliberately absent from GameTDB, so their
title/players come from the sidecar instead. (ROM rows ride along into the Wii
`TitlesCache.bin` on shutdown the same way GC/Wii rows do.)

Because `GameTitles.GetTitle(discHdr*)` falls back to `header->title` for IDs not in
GameTDB, ROM names render and name-sort correctly with no extra work.

---

## 5. Exclusion from GameTDB downloads

The cover downloader (`ImageDownloader`) builds its work list via
`GetMissingGameFiles()`, which loops over **every** game and queues any id lacking a
local image. ROM IDs (`a`–`e` prefix) don't exist on GameTDB's servers, so they were
queued every run and always failed. A single early skip at the top of the loop
(`source/usbloader/GetMissingGameFiles.cpp`) excludes them:

```cpp
if (headerlist[i]->type == TYPE_GAME_ROM)
    continue;
```

This one chokepoint covers all five cover types (3D, flat, full, disc art, custom
banners). The **other** bulk updaters need no change because they are whole-database
downloads that never iterate per game id: WiiTDB (`UpdateGameTDB`, one
`wiitdb.zip`), cheats (`UpdateCheats`, one `txt.zip`; the per-game `CodeDownload` is
reached only from a game's cheat menu, which is hidden for ROMs), language files, and
Wiinnertag (only on the Wii/GC disc-boot path — ROMs launch via `BootROM`).

ROM artwork comes instead from ArtFetcher GX / the local sidecars — see
[ROM_ARTWORK.md](ROM_ARTWORK.md).

---

## 6. Why the `discHdr` ID substructure is safe for ROMs

A synthetic CRC ID has no region/`id[3]`/`id[4..5]` substructure, but every path that
reads that substructure is already unreachable for `TYPE_GAME_ROM`: NAND save paths and
`GameBooter` are never hit (ROMs launch via `BootROM`), and the per-game settings/cheat
menu is disabled in `BannerWindow`. The only place that needed an explicit guard was
the region label in `GameBrowseMenu::UpdateGameInfoText`, which is suppressed for ROMs.
