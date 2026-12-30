# Hook points for ROM launcher mode

This document lists the exact files and locations touched for Phase 3, with the
implemented status and any deviations from the original sketch. The Phase 3 core
is complete; sections below are annotated with ✅ / deviation notes.

---

## 1. New type and mode constants — IMPLEMENTED

**File:** `source/settings/SettingsEnums.h`

```cpp
// In the TYPE_GAME_* enum:
TYPE_GAME_ROM = 0x10

// In the MODE_* enum:
MODE_ROMS = 0x10

// In the DISP_* enum (added for the display-type button, see §8):
DISP_ROMS = 0x10
```

`DISP_ROMS` mirrors `MODE_ROMS` on purpose: `GameDisplayType` is passed straight
into `GetGameListHeaders()` (`GameList.cpp:487`), so the value `0x10` lazy-loads
the ROM list with no extra filter code.

---

## 2. ROM config parser (new file) — IMPLEMENTED

**File:** `source/settings/CRomConfig.cpp/h`

Reads/writes `roms.xml` (pugixml; one `<System>` per system). Produces a
`std::vector<RomSystem>`:
```cpp
struct RomSystem {
    char name[32];             // unique identity + label ("snes", "nes", …)
    char dol[150];             // path to emulator DOL
    char roms_path[150];       // root directory of ROMs for this system
    char cover_path[150];      // absolute covers folder
    char screenshot_path[150]; // absolute screenshots folder
    char logo_path[150];       // absolute logos folder (default: sibling of cover)
    char effect[16];           // channel-icon effect family: "tv" | "dmg" | ""
    char icon[150];            // built-in icon id OR custom PNG path
};
```

Beyond `Load()`/`Save()`, `CRomConfig` exposes `AddSystem`/`RemoveSystem`/
`RenameSystem`/`GetSystemMutable` for the settings menu, and `GenerateDefaults()`
which scans `sd:/apps` + `usb:/apps` for the known GX emulators and fills defaults
from each `settings.xml`. `RomIconIsCustom(icon)` distinguishes a built-in id from
a custom file path.

**Deviation from original sketch:** uses a **global instance** `extern CRomConfig RomConfig;`
(matching the existing `GameStatistics` / `Settings` convention), **not** the static
`CRomConfig::GetSystemForROM(...)` call shown in section 5 below. Public API:
- `bool Load(const char *path)` — clears and reparses; returns false if the file is missing
- `void RemoveAll()`
- `u32 Count()` / `const RomSystem *GetSystem(u32 index)`
- `const RomSystem *GetSystemByName(const char *name)` — case-insensitive
- `const RomSystem *GetSystemForROM(const char *rompath)` — matches the system whose
  `roms_path` is a path-prefix of the ROM path (tolerant of a trailing slash)

**Not yet wired to startup.** `Load()` is called by nobody yet; the startup load
belongs with the `CSettings` path step (section 7) so it can use `Settings.ROMsConfigPath`
instead of a hardcoded path.

---

## 3. Game list population — IMPLEMENTED

**File:** `source/usbloader/RomList.cpp` / `.h` (extracted from `GameList`)

ROM headers live in their **own singleton**, `RomList` — a peer of `GCGames` and
`Channels`, not mixed into `GameList`'s `FullGameList`:
```cpp
class RomList {                                     // source/usbloader/RomList.h
    static RomList *Instance();
    std::vector<struct discHdr> & GetHeaders(void); // lazy-loads on first access
    void LoadROMList(void);                         // dir scan + ID resolution
    void clear(void);
    static bool isRomFile(const char *filename);
};
```

`LoadROMList()` iterates `RomConfig` systems and `opendir`/`readdir` each
`roms_path`. For each file passing `isRomFile()` it builds a synthetic `discHdr`:
- `type = TYPE_GAME_ROM`
- `title` = filename without extension (replaced by the sidecar `<title>` if one
  exists — but note **art is looked up by filename, not title**; see §6)
- `path` = full path to the ROM file (stored **directly in `header->path`** — no
  separate path list; `BootROM` reads it back from there)
- `id[6]` = CRC32-derived base-62 game ID from `ResolveRomGameID` (reads the sidecar
  `<id>` if present, else hashes the ROM and writes a minimal sidecar). Written as
  exactly 6 bytes (no null terminator, so `disc_no` is not clobbered). See
  ROM_ARTWORK.md §11 / `RomID.cpp`.

**Startup cache (`source/settings/RomTitlesCache.{h,cpp}`).** Resolving IDs by
opening+parsing every sidecar XML on each boot is the dominant startup cost for a
settled library. Mirroring the Wii list's `TitlesCache.bin`, when **Cache Titles**
(`Settings.CacheTitles`) is ON `LoadROMList()` persists each ROM's `{id, title,
players}` keyed by full path in `RomTitlesCache.bin` (same folder as the Wii cache,
`Settings.titlestxt_path`), with a file-size validity token. A cache hit sets the
`discHdr` with no sidecar open and no hash — the list (covers key off the filename)
is fully served from the cache; the sidecar's richer metadata is only parsed when a
game's banner is shown. Cache miss → resolve as before (`ResolveRomGameID`, now also
returning `<input players>`) and append to the file. With caching OFF the old
parse-every-boot behavior is unchanged (fine for small libraries).

Each ROM's `id→title/players` is registered into `GameTitles` (followed by
`SortTitleList()` to keep the binary-search `GetTitle()` invariant) so the *players*
and *title* sorts work through the existing sort callbacks. This is **the same
contract every source follows**, not a ROM-specific coupling: `GameTitles` is the
shared id→title/players store that all sort callbacks read, and `GCGames` already
does exactly this `SetGameTitle` + `SortTitleList` dance (`GCGames.cpp:278,348`).
The *only* ROM-specific difference is the data source: GC/Wii IDs are real GameTDB
IDs populated from `wiitdb.xml` by `LoadTitlesFromGameTDB()`, whereas ROM IDs are
synthetic (CRC-derived, lowercase `a`–`e` prefix) and deliberately absent from
GameTDB, so their title/players come from the per-ROM sidecar instead. (ROM rows
thus also ride along into the Wii `TitlesCache.bin` on shutdown — the same way GC/Wii
rows do; that is the cache's purpose, refreshed each list build.)

`isRomFile()` is an extension allowlist for the four confirmed GX emulators:
`sfc/smc/fig/swc`, `nes/fds/unf/unif/nez`, `gb/gbc/sgb/gba/agb`,
`md/smd/gen/bin/sms/gg/sg`, plus `zip`.

**Refactor (commit `1c697aa3`):** this was originally `RomHeaderList` +
`InternalReadROMList()` + `isRomFile()` *inside* `GameList`. It was extracted into
the `RomList` singleton so the ROM source matches how the other non-Wii sources are
structured — `GCGames` and `Channels` each own their list and `GameList` only
*queries* them. `GameList::GetGameListHeaders()` merges
`RomList::Instance()->GetHeaders()` when `LoaderMode & MODE_ROMS` is set, exactly as
it pulls `GCGames`/`Channels` headers for their modes. `GetHeaders()` lazy-loads on
first access (like `GCGames::GetHeaders()`), so that mode-gated merge is still the
only trigger — population is **not** called from `ReadGameList()`, and there are **no
guards in `InternalFilterList()`**. The full-refresh sites that clear
`GCGames`/`Channels` (`GameBooter` teardown, `FeatureSettingsMenu` reset paths) now
clear/destroy `RomList` too; `GameList::clear()` no longer touches ROMs.

ROM entries flow through `InternalFilterList()` identically to GameCube entries (no
per-type special casing). Keeping them in their own owner keeps synthetic ROM headers
out of the Wii header cache and the partition bookkeeping (`GamePartitionList`), and
leaves `GameList` Wii-disc-only.

`GameTitles.GetTitle(discHdr*)` already falls back to `header->title` for IDs not in
GameTDB, so ROM names render and name-sort correctly with no extra work.

---

## 4. Loader mode picker — IMPLEMENTED

**File:** `source/menu/GameBrowseMenu.cpp` ~line 1647

`loaderModeBtn` click handler calls `ShowSelectGames(...)`, now with a 5th entry:
```cpp
int choice = ShowSelectGames(tr("Select Game Sources"),
    tr("Wii"), tr("NAND"), tr("EmuNAND"), tr("GameCube"), tr("ROMs"),
    Settings.LoaderMode);
```

The `ShowSelectGames` **macro** (in `source/prompts/CheckboxPrompt.hpp`) was
extended to take a 5th checkbox and pass it through as `chbx5`. No change to
`CheckboxPrompt.cpp` was needed — `Show()` already supported up to 6 boxes. The
bit mapping lines up automatically: the 5th checkbox is `CheckedBox5 = 0x10` and
`GetChoice()` sets `1 << 4 = 0x10 = MODE_ROMS`.

`loaderModeBtn` keeps its static `loader_mode.png` icon — it opens the
multi-select picker, so it does not represent a single source. The per-source
ROM icon lives on the display-type button instead (see §8).

---

## 5. ROM launch path — IMPLEMENTED

**Files:** `source/menu/GameBrowseMenu.cpp` — `OpenClickedGame()`;
`source/prompts/GameWindow.cpp` — `GameWindow::BootGame()`

**Behaviour (updated):** ROMs no longer launch immediately on click. For
consistency with Wii/GC games they open the **channel-style detail window**
(`BannerWindow`, see docs/ROM_ARTWORK.md §4b), which shows the composed banner
and the favorite/star rating, and launch from its Start button. `OpenClickedGame`
routes any `TYPE_GAME_ROM` to the `BannerWindow` branch regardless of
`GameWindowMode` (there is no disc view for ROMs); `quickboot` still boots
directly. The per-game *Settings* button is hidden for ROMs (no Wii/GC game-CFG
menu applies).

The actual launch lives in **one place** — a ROM short-circuit at the top of
`GameWindow::BootGame()` (called by both the banner and disc windows' Start
button):
```cpp
void GameWindow::BootGame(struct discHdr *header)
{
    wiilight(0);

    if (header->type == TYPE_GAME_ROM)
    {
        if (BootROM(header) < 0)
            WindowPrompt(tr("Error"), tr("Could not launch this ROM. Check the ROM settings and that the emulator DOL exists."), tr("OK"));
        return;
    }
    // … existing Wii/GC IOS/cheat/NAND handling
}
```

On success `BootROM` does not return (the emulator boots); on failure a
`WindowPrompt` is shown and control returns to the window.

**ROM `header->id` is now a deterministic hash** (2-char system prefix +
16-bit FNV-1a of the title, `GameList.cpp`) rather than a session counter, so
`GameStatistics` play counts and favorite/star ranks keyed by id persist across
sessions. (Caveat: a 16-bit hash can collide for large per-system libraries —
two ROMs sharing a rank is the only symptom; cover/launch use `title`/`path`,
not id, so they are unaffected.)

**New function** `BootROM(discHdr *header)` (in a new `source/homebrewboot/BootROM.cpp`):
```cpp
int BootROM(struct discHdr *header)
{
    const RomSystem *sys = RomConfig.GetSystemForROM(header->path);  // global instance, see §2
    if (!sys) return -1;

    u8 *buffer = NULL; u32 filesize = 0;
    LoadFileToMem(sys->dol, &buffer, &filesize);
    if (!buffer) return -1;

    FreeHomebrewBuffer();
    CopyHomebrewMemory(buffer, 0, filesize);
    free(buffer);

    // GX emulators expect two args: directory then filename (not a full path).
    // See docs/LAUNCH.md "GX emulator argv conventions".
    char dir[260], filename[256];
    strncpy(dir, header->path, sizeof(dir));
    char *slash = strrchr(dir, '/');
    if (slash) {
        strncpy(filename, slash + 1, sizeof(filename));
        *slash = '\0';
    } else {
        strncpy(filename, dir, sizeof(filename));
        dir[0] = '\0';
    }

    AddBootArgument(sys->dol);   // argv[0]
    AddBootArgument(dir);        // argv[1] = ROM directory
    AddBootArgument(filename);   // argv[2] = ROM filename

    return BootHomebrewFromMem();
}
```

---

## 6. ROM cover loading — IMPLEMENTED

**File:** `source/GUI/LoadCoverImage.cpp`

A ROM branch at the **top** of `LoadCoverImage()` returns early for
`TYPE_GAME_ROM` (the GameTDB-ID lookup can't match a synthetic ROM id anyway).
Lookup order:
1. The emulator's **box cover** folder (`art.cover`) for the ROM **filename** (via
   `RomArtName(header->path)`, not `header->title` — see `RomArtPaths.cpp`,
   ROM_ARTWORK.md §2). Cover views always use the cover folder; there is no art-type
   setting (the old `Settings.RomImageType` was removed). Art is keyed by filename
   because `header->title` may hold a prettier sidecar `<title>`, whereas ArtFetcher
   GX names every PNG after the ROM filename (commit `af3092d5`). The same
   `RomArtName` key is used by the detail banner (`OpeningBNR.cpp`).
2. Generic `nocover.png` / `nocoverFlat.png` — same as the Wii/GC modes (and the
   3D box view substitutes `nocoverFull.png` via `BoxCover`). ROMs deliberately
   have no per-system cover fallback (the channel-icon view has its own dedicated
   `channel_rom_default_screen.png`).

ROM art comes only from the emulator's own folders (discovered via its
`settings.xml`); there is **no** loader-side per-ROM cover folder. All views (list,
grid, carousel, banner grid, detail) render through `LoadCoverImage`, so covers
appear everywhere. Likewise all views show the ROM name because
`GameTitles.GetTitle(discHdr*)` falls back to `header->title` for ids not in GameTDB.

---

## 7. Settings persistence / startup load — IMPLEMENTED

`roms.xml` is loaded from the fixed path `{ConfigPath}roms.xml`, and generated
there on first run.

**File:** `source/StartUpProcess.cpp` — right after the cached-titles load:
```cpp
char romsXmlPath[300];
snprintf(romsXmlPath, sizeof(romsXmlPath), "%sroms.xml", Settings.ConfigPath);
ClearRomArtCache();
if (RomConfig.Load(romsXmlPath)) { /* done */ }
else { if (RomConfig.GenerateDefaults()) RomConfig.Save(); } // first-run auto-detect
```
`ConfigPath` is `{BootDevice}/apps/usbloader_gx/` (`CSettings.cpp:47`), so the file
lives at e.g. `sd:/apps/usbloader_gx/roms.xml`. `Load()` sets the config path even
when the file is absent, so the following `Save()` targets `roms.xml`. A failed
scan is harmless (`RomConfig` stays empty — no ROMs listed, app still boots).

**Config-path field:** none added — the path stays fixed at `{ConfigPath}roms.xml`.
Everything configurable (systems, paths, effect, icon, banner-cache path) is edited
from Settings → ROM Settings and persisted by `RomConfig.Save()` /
`Settings.Save()`. This closes the "make the config configurable" iteration.

---

## 8. UI image resources (loader-mode button icon)

Adding a PNG to `data/images/` is **not** enough for the code to see it, and it
is **not** done via themes. The embedded "default theme" is the resource table in
`source/themes/filelist.h`, which is hand-maintained.

Pipeline for an embedded image (e.g. `menu_button_rom.png`):
1. Drop the PNG in `data/images/`. The build (via the `DATA` list in `Makefile`)
   auto-generates a `menu_button_rom_png.h` header exposing `menu_button_rom_png[]`
   and `menu_button_rom_png_size`. These headers are build artifacts, not in git.
2. **Register it in `source/themes/filelist.h`** (two manual edits):
   - add `#include "menu_button_rom_png.h"` with the other `menu_button_*` includes
   - add a table row: `{"menu_button_rom.png", menu_button_rom_png, menu_button_rom_png_size, NULL, 0}`
3. Request it in source: `Resources::GetImageData("menu_button_rom.png")`
   (to be done in `GameBrowseMenu.cpp` — the loader-mode picker, §4 above).

Themes only *override* a registered resource by shipping an SD file of the same
name; the baseline always comes from `filelist.h`. So new icons live in `filelist.h`,
not in a theme folder.

**Status: IMPLEMENTED.** `menu_button_rom.png` / `menu_button_rom_over.png` are in
`data/images/` and registered in `filelist.h` (includes + resource-table rows).

**Where the icon is used (clarified):** the ROM icon belongs to the **display-type
button** (`homeBtn`), not `loaderModeBtn`. `homeBtn` cycles through single sources
(Wii → GC → NAND → EmuNAND → ROMs → Custom) and shows a matching `menu_button_*`
icon for each; `loaderModeBtn` only opens the multi-select picker and stays static.

Source wiring in `GameBrowseMenu.cpp` / `.hpp`:
- new `GuiImageData *btnhomerom/btnhomeromOver` loaded via
  `Resources::GetImageData("menu_button_rom.png" / "..._over.png")`
- new `GuiImage *homeBtnImgRom/homeBtnImgRomOver` (widescreen-aware)
- a `DISP_ROMS` branch in the icon/tooltip setter ("Displaying ROMs")
- `DISP_ROMS` inserted into the `homeBtn` cycle (between `DISP_EMUNAND` and
  `DISP_CUSTOM`)
- matching `delete`s in the destructor

---

## 9. ROM exclusion from GameTDB cover downloads — IMPLEMENTED

**File:** `source/usbloader/GetMissingGameFiles.cpp`

The cover downloader (`ImageDownloader`, triggered from the download menu) builds
its work list by calling `GetMissingGameFiles()`, which loops over **every** game
(`GetGameListHeaders(..., MODE_ALL)`) and queues any id lacking a local image. ROM
entries have CRC-derived ids (lowercase `a`–`e` prefix, see §/RomID) that do not
exist on GameTDB's cover servers, so they were queued on every run and always
failed to download. A single early skip at the top of the loop excludes them:
```cpp
if (headerlist[i]->type == TYPE_GAME_ROM)
    continue;
```
This is the one chokepoint for all five cover types (3D, flat, full, disc art,
custom banners), so ROMs are excluded from every artwork download at once. ROM
artwork instead comes from ArtFetcher GX / local sidecars (§6, ROM_ARTWORK.md).

**Scope note — the other bulk updaters need no change.** It was worth confirming
the same leak didn't exist elsewhere; it doesn't, because the other updaters are
whole-database downloads that never iterate per game id:
- **WiiTDB.xml** (`update.cpp` `UpdateGameTDB()`) — one `wiitdb.zip`/`.xml` for the
  entire database.
- **Cheat codes** (`update.cpp` `UpdateCheats()`) — one `txt.zip` for the whole
  cheat database. The per-game `CodeDownload()` is user-initiated from a game's
  cheat menu, and the per-game *Settings* button (hence that menu) is hidden for
  ROMs (`BannerWindow.cpp`, see §5).
- **Language files** (`UpdateLanguage.cpp`) — pulls the loader's own language list,
  unrelated to game ids.
- **Wiinnertag** (`GameBooter.cpp`) — only tags on the Wii/GC disc-boot path; ROMs
  launch via `BootROM` (§5) and are never tagged.

---

## Summary of new/changed files

| File | Change | Status |
|------|--------|--------|
| `settings/SettingsEnums.h` | +`TYPE_GAME_ROM`, `MODE_ROMS`, `DISP_ROMS` | ✅ done |
| `themes/filelist.h` | +`menu_button_rom(.png/_over.png)` include + resource table rows | ✅ done |
| `settings/CRomConfig.cpp/h` | reads/writes `roms.xml` (pugixml); add/remove/rename + `GenerateDefaults()` scanner; global instance `RomConfig` | ✅ done |
| `usbloader/RomList.cpp/h` | **new** — `RomList` singleton (peer of `GCGames`/`Channels`) owning the ROM `discHdr` list; `LoadROMList()` scan, lazy `GetHeaders()`, `isRomFile()`. `GameList::GetGameListHeaders()` merges it under `MODE_ROMS` | ✅ done |
| `usbloader/GameList.cpp/h` | ROM ownership **removed** (extracted to `RomList`); `GetGameListHeaders()` queries `RomList::Instance()->GetHeaders()` under `MODE_ROMS` | ✅ done |
| `homebrewboot/BootROM.cpp/h` | **new** — ROM launch via argv | ✅ done |
| `menu/GameBrowseMenu.cpp/hpp` | ROM branch in `OpenClickedGame()`; 5th picker option; `DISP_ROMS` display-type + ROM icon on `homeBtn` | ✅ done |
| `prompts/CheckboxPrompt.hpp` | `ShowSelectGames` macro extended with a 5th checkbox (`chbx5`) | ✅ done |
| `GUI/LoadCoverImage.cpp` | +ROM filename-based cover lookup | ✅ done |
| `usbloader/RomID.cpp/h` | **new** — CRC32→base-62 game ID (matches ArtFetcher GX byte-for-byte), per-ROM sidecar XML read/create; `ResolveRomGameID` also returns `<input players>` | ✅ done |
| `settings/RomTitlesCache.cpp/h` | **new** — flat-binary `RomTitlesCache.bin` of per-ROM `{id,title,players}` (keyed by path, size-token invalidation), mirroring the Wii `TitlesCache.bin`; gated by `Settings.CacheTitles` | ✅ done |
| `usbloader/RomList.cpp` | `LoadROMList()` resolves each ROM's CRC-derived ID (cache hit → no sidecar/hash; else sidecar read, else hash + minimal sidecar), progress bar, sidecar-title enrichment, `GameTitles` registration for sort | ✅ done |
| `xml/GameTDB.cpp/hpp` | +`LoadGameXMLFile()` single-`<game>` sidecar mode (reuses all field getters incl. `GetSynopsis`) | ✅ done |
| `prompts/gameinfo.cpp` | ROM branch loads `<rom basename>.xml` sidecar instead of `wiitdb.xml` | ✅ done |
| `menu/GameBrowseMenu.cpp` | region label suppressed for `TYPE_GAME_ROM` (synthetic ID has no region substructure) | ✅ done |
| `StartUpProcess.cpp` | `RomConfig.Load("{ConfigPath}roms.xml")` at startup; first-run `GenerateDefaults()`+`Save()` | ✅ done |
| `usbloader/GetMissingGameFiles.cpp` | skip `TYPE_GAME_ROM` so ROM ids aren't queued for GameTDB cover/disc/banner downloads (§9) | ✅ done |
| `settings/CSettings.h/cpp` | configurable `ROMsConfigPath` + settings-menu UI | ⬜ pending (end goal) |
| `banner/RomBannerCache.{h,cpp}` + `CustomBanner`/`OpeningBNR` hooks + `RomSettingsMenu` + `CSettings`/`CustomPathsSM`/`GlobalSettings` | **new** — TPL replay-log cache for composed ROM icons/banners under `RomBNRCachePath`, toggle `CacheRomBNRFiles`, clear-cache button in the ROM Settings menu; see [ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md) | ✅ implemented + hardware-tested (clear-cache + rendering OK) |
| `settings/menus/RomSettingsMenu.{cpp,hpp}` | **reworked** — sectioned dynamic menu: user-managed systems (add/remove/rename, per-system dol/roms/cover/screenshots/logos paths via `BrowseDevice`, effect + built-in/custom icon cycles), banner-cache path/toggle/clear, and "Auto-detect Emulators". Primary editor of `roms.xml` | ✅ done |
| `settings/menus/CustomPathsSM.cpp` | `RomBNRCachePath` row **removed** (now edited in ROM Settings) | ✅ done |
| `Makefile` | `source/settings`, `source/usbloader`, `source/homebrewboot` already in `SOURCES`; new `.cpp` files auto-compiled via `wildcard`, no edit needed | ✅ n/a |

Example config committed at `docs/roms.xml.example`.
