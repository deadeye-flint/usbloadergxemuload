# Game Model: `discHdr`, `GameList`, and the type/mode/disp enums

This is the core abstraction of the whole loader and the part a ROM source must integrate with
most carefully.

## `struct discHdr` — the universal descriptor

Defined in `usbloader/disc.h:12-54`, `ATTRIBUTE_PACKED`. Originally the real Wii disc header, it
is now overloaded as the universal "a thing you can launch" record for **every** source:

```c
struct discHdr {
    u8   id[6];       // Game ID. The primary key everywhere (covers, settings, stats, titles).
    u8   disc_no;     // disc number
    u8   disc_ver;    // version
    u8   streaming;   // audio streaming
    u8   bufsize;
    u8   is_ciso;     // (padding / ciso flag)
    u64  tid;         // "on channel list mode this is the full 64 bit tid" — reused per source
    u8   type;        // <-- loader-internal title type (TYPE_GAME_*). Drives all dispatch.
    u8   unused[4];
    u32  magic;       // Wii magic word
    u32  gc_magic;    // GameCube magic
    char title[64];   // display title (fallback if not overridden by GameTitles)
    u8   encryption;
    u8   h3_verify;
    char path[260];   // filesystem path — used by GC/channel/homebrew-style sources
} ATTRIBUTE_PACKED;
```

Two fields are the integration points for any new source:

- **`id[6]`** is the key for *everything else*: cover lookup (`LoadCoverImage` formats it as a
  6- or 3-char filename), per-game settings (`GameSettings.GetGameCFG(header->id)`), play
  statistics, favorite ranking, categories, and the display title (`GameTitles.GetTitle`). A
  source must put a stable, unique-enough ID here or those subsystems misbehave (collisions,
  wrong covers, wrong settings).
- **`type`** (`u8`) tells the booter and the browser what kind of thing this is. It is read in
  dozens of places — see `GameBooter.cpp` (grep `gameHdr->type`). The real source-of-truth list
  of types is `SettingsEnums.h`.
- **`path[260]`** carries a filesystem location for sources that aren't WBFS-indexed (GameCube
  games and EmuNAND channels fill it; Wii-image headers come straight from WBFS and don't).

## The three enum families (`settings/SettingsEnums.h`)

These three parallel-but-distinct enums are easy to conflate. They are **not** the same thing:

**`TYPE_GAME_*`** (`:12-21`) — stored in `discHdr::type`, one per record:
```
TYPE_GAME_WII_IMG=0x00  WII_DISC=0x01  GC_IMG=0x02  GC_DISC=0x03
GC_EXTRACTED=0x04  NANDCHAN=0x05  EMUNANDCHAN=0x06
```

**`MODE_*`** (`:23-31`) — a **bitmask** of which sources are active in `Settings.LoaderMode`:
```
MODE_NONE=0x00  WIIGAMES=0x01  NANDCHANNELS=0x02  EMUCHANNELS=0x04  GCGAMES=0x08  ALL=0xFF
```

**`DISP_*`** (`:33-40`) — the display filter chosen by the on-screen "game type" button
(`Settings.GameDisplayType`); `DISP_CUSTOM=0x00` means "fall back to `LoaderMode`":
```
DISP_CUSTOM=0x00  WII=0x01  NAND=0x02  EMUNAND=0x04  GC=0x08
```

So: each record has one `TYPE_`; `LoaderMode` is a set of `MODE_` bits; and the browser shows the
set selected by `GameDisplayType` (a `DISP_` value), or everything in `LoaderMode` when
`DISP_CUSTOM`. Adding a source means adding a new `TYPE_`, a new `MODE_` bit, and (if it should be
individually selectable) a new `DISP_` value, then teaching the aggregator about them.

## `GameList` — the aggregator

`usbloader/GameList.h` + `.cpp`; one global instance `gameList` (`GameList.cpp:50`). It holds:

- `std::vector<struct discHdr> FullGameList` — **owned** Wii-image headers read from WBFS
  (value storage; this is the only list `GameList` itself populates from disk).
- `std::vector<int> GamePartitionList` — parallel to `FullGameList`, the partition each came from.
- `std::vector<struct discHdr*> EnabledGameList` — pointers gathered from *all* active sources.
- `std::vector<struct discHdr*> FilteredList` — the final, filtered, sorted list the UI shows.

Note the ownership split: **Wii images are owned by `GameList`; every other source owns its own
`vector<discHdr>` and `GameList` only borrows pointers into it.** This matters for lifetime — a
source's backing vector must outlive the browser.

### How the lists are built

`EnabledList()` (`:378`) is the assembly point. Pseudo-flow:

```
EnabledList():
  if TitlesType == FROMWIITDB: GameTitles.LoadTitlesFromGameTDB(...)
  if LayoutVersion >= 2:
      mode = (GameDisplayType == DISP_CUSTOM) ? LoaderMode : GameDisplayType
  else:
      mode = LoaderMode
  GetGameListHeaders(EnabledGameList, mode)   // gather pointers from each active source
```

`GetGameListHeaders(tmplist, LoaderMode)` (`:407-430`) is the **source dispatch table** — the
single place that knows about every source:

```cpp
if (LoaderMode & MODE_WIIGAMES)     { if (FullGameList.empty()) ReadGameList(true);
                                      InternalGetGameListHeaders(tmplist, FullGameList); }
if (LoaderMode & MODE_GCGAMES)      InternalGetGameListHeaders(tmplist, GCGames::Instance()->GetHeaders());
if (LoaderMode & MODE_NANDCHANNELS) InternalGetGameListHeaders(tmplist, Channels::Instance()->GetNandHeaders());
if (LoaderMode & MODE_EMUCHANNELS)  InternalGetGameListHeaders(tmplist, Channels::Instance()->GetEmuHeaders());
```

`InternalGetGameListHeaders` (`:398-405`) just pushes `&FullList[i]` for each entry — i.e. it
takes the address of each `discHdr` in a source's owned vector. **This is the canonical seam for
adding a source: one more `if (LoaderMode & MODE_XXX)` branch that appends pointers from the new
source's lazily-populated vector.**

### Filtering, sorting, searching

`FilterList()` (`:331`) → `EnabledList()` → `InternalFilterList()` (`:212`) applies: favorites
filter, uLoader `__CFG_` skip, per-game parental lock, GameTDB rating vs. parental level,
per-game `Locked`, and the category include/exclude logic. Then `GuiSearchBar::FilterList`
applies the text search and `SortList()` (`:432`) sorts by name/playcount/ranking/players
(`SORT_*`). `LoadUnfiltered()` (`:362`) is the filter-bypass path.

A new source that doesn't have parental ratings / categories / GameTDB entries will simply pass
through most filters (they key off `header->id` and return "no data" → not excluded), which is
usually the desired behavior — but be aware `InternalFilterList` runs on *every* header
regardless of type.

### WBFS reading & caching

`ReadGameList()` (`:173`) reads Wii headers from each USB partition (or the single SD/selected
partition) via `WBFS_GetCount`/`WBFS_GetHeaders` in `InternalReadList()` (`:110`), de-duplicating
by ID. If `Settings.CacheTitles`, headers are cached to disk and re-loaded from cache first.
`clear()` (`:52`) uses the swap-with-empty idiom to actually release vector capacity.

## How existing non-WBFS sources are structured (the precedent to copy)

**`GCGames`** (`GameCube/GCGames.h`) is the closest template for a file-scanning source:

- Singleton via `Instance()` / `DestroyInstance()` (`:33`).
- Owns `std::vector<struct discHdr> HeaderList` + parallel `std::vector<std::string> PathList`.
- `LoadGameList(path, headerList, pathList)` scans a directory, synthesizes a `discHdr` per game
  (filling `id`, `title`, `type = TYPE_GAME_GC_*`, and `path`), and `GetHeaders()` lazily
  populates on first access (`:49-55`) then returns the vector by reference.
- `GetPath(gameID)` maps an ID back to its file path for launch.

**`Channels`** (`Channels/channels.h`) follows the same shape for NAND/EmuNAND: owns
`NandChannels` / `EmuChannels` vectors, exposes `GetNandHeaders()` / `GetEmuHeaders()`, and
synthesizes `discHdr`s with `type = TYPE_GAME_NANDCHAN` / `TYPE_GAME_EMUNANDCHAN` and the 64-bit
title id packed into `tid`.

**Takeaway for a ROM source:** the idiomatic design is a singleton (or equivalent owned module)
that scans a configured location, builds a `vector<discHdr>` with a new `TYPE_GAME_ROM` and a
real path, exposes a lazy `GetHeaders()`, and is wired into `GetGameListHeaders` behind a new
`MODE_ROMS` bit — mirroring `GCGames` almost line for line.
</content>
