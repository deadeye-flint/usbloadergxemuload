# Hook points for ROM launcher mode

This document lists the exact files and locations to touch for Phase 3.
Make no changes until Phase 2 (argv test) results are confirmed.

---

## 1. New type and mode constants

**File:** `source/settings/SettingsEnums.h`

```cpp
// In the TYPE_GAME_* enum, add:
TYPE_GAME_ROM = 0x10

// In the MODE_* enum, add:
MODE_ROMS = 0x10
```

---

## 2. ROM config parser (new file) — IMPLEMENTED

**File:** `source/settings/CRomConfig.cpp/h`

Parses `roms.conf` (INI-like; `[section]` per system, `dol`/`roms`/`cover_fallback`
keys). Produces a `std::vector<RomSystem>`:
```cpp
struct RomSystem {
    char name[32];        // "snes", "nes", …
    char dol[150];        // path to emulator DOL
    char roms_path[150];  // root directory of ROMs for this system
    char fallback_cover[150];
};
```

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

**File:** `source/usbloader/GameList.cpp` / `.h`

ROM headers are kept in their **own member vector**, not mixed into `FullGameList`:
```cpp
std::vector<struct discHdr> RomHeaderList;   // in GameList
void GameList::InternalReadROMList();         // protected
static bool GameList::isRomFile(const char *filename);
```

`InternalReadROMList()` iterates `RomConfig` systems and `opendir`/`readdir` each
`roms_path`. For each file passing `isRomFile()` it builds a synthetic `discHdr`:
- `type = TYPE_GAME_ROM`
- `title` = filename without extension
- `path` = full path to the ROM file (stored **directly in `header->path`** — no
  separate path list; `BootROM` reads it back from there)
- `id[6]` = 2-char uppercase system prefix + 4 hex digits (e.g. `"SN0000"`), unique
  within a session, written as exactly 6 bytes (no null terminator, so `disc_no` is
  not clobbered)

`isRomFile()` is an extension allowlist for the four confirmed GX emulators:
`sfc/smc/fig/swc`, `nes/fds/unf/unif/nez`, `gb/gbc/sgb/gba/agb`,
`md/smd/gen/bin/sms/gg/sg`, plus `zip`.

**Deviation from original sketch:** population is **not** called from `ReadGameList()`,
and there are **no guards added to `InternalFilterList()`**. Instead `RomHeaderList`
is lazy-loaded inside `GetGameListHeaders()` when `LoaderMode & MODE_ROMS` is set —
exactly how `MODE_GCGAMES`, `MODE_NANDCHANNELS`, `MODE_EMUCHANNELS` pull from their
own external lists. That mode-gated lazy-load *is* the filter guard; ROM entries flow
through `InternalFilterList()` identically to GameCube entries (no per-type special
casing). This keeps synthetic ROM headers out of the Wii header cache and the
partition bookkeeping (`GamePartitionList`).

`GameTitles.GetTitle(discHdr*)` already falls back to `header->title` for IDs not in
GameTDB, so ROM names render and name-sort correctly with no extra work.

---

## 4. Loader mode picker

**File:** `source/menu/GameBrowseMenu.cpp` ~line 1647

`loaderModeBtn` click handler calls `ShowSelectGames(...)`. Add a 5th entry for ROMs:
```cpp
int choice = ShowSelectGames(tr("Select Game Sources"),
    tr("Wii"), tr("NAND"), tr("EmuNAND"), tr("GameCube"), tr("ROMs"),
    Settings.LoaderMode);
```

`ShowSelectGames` is in `source/prompts/CheckboxPrompt.cpp` — add the 5th parameter
there too.

---

## 5. ROM launch path

**File:** `source/menu/GameBrowseMenu.cpp` — `OpenClickedGame()` ~line 1903

Before the existing `GameWindow::BootGame(header)` call, intercept ROM entries:
```cpp
int GameBrowseMenu::OpenClickedGame(struct discHdr *header)
{
    if (header->type == TYPE_GAME_ROM)
        return BootROM(header);
    // … existing code
}
```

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

## 6. ROM cover loading

**File:** `source/GUI/LoadCoverImage.cpp`

After the existing game-ID-based lookup fails, add a ROM-specific branch:
```cpp
if (header->type == TYPE_GAME_ROM)
{
    // try {rom_covers_path}/{rom_basename}.png
    // fall back to per-system fallback image from roms.conf
}
```

---

## 7. Settings persistence

**File:** `source/settings/CSettings.h` — add:
```cpp
char ROMsConfigPath[150];
char ROMsCoversPath[100];
```

**File:** `source/settings/CSettings.cpp` — add matching `fprintf`/`sscanf` pairs
in `Save()` and `Load()`, and defaults in `SetDefault()`.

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

**Status:** `menu_button_rom.png` and `menu_button_rom_over.png` are added to
`data/images/` and registered in `filelist.h`. The source wiring (loading the icon
and showing it on the loader-mode button, §4) is pending.

---

## Summary of new/changed files

| File | Change | Status |
|------|--------|--------|
| `settings/SettingsEnums.h` | +`TYPE_GAME_ROM`, `MODE_ROMS` | ✅ done |
| `themes/filelist.h` | +`menu_button_rom(.png/_over.png)` include + resource table rows | ✅ done |
| `settings/CRomConfig.cpp/h` | **new** — parses `roms.conf`; global instance `RomConfig` | ✅ done (not yet loaded at startup) |
| `usbloader/GameList.cpp/h` | +`RomHeaderList`, `InternalReadROMList()`, `isRomFile()`; lazy-loaded in `GetGameListHeaders()` under `MODE_ROMS` | ✅ done |
| `settings/CSettings.h/cpp` | +`ROMsConfigPath`, `ROMsCoversPath` fields; call `RomConfig.Load()` at startup | ⬜ pending |
| `homebrewboot/BootROM.cpp/h` | **new** — ROM launch via argv | ⬜ pending |
| `menu/GameBrowseMenu.cpp` | +ROM branch in `OpenClickedGame()`, loader mode picker | ⬜ pending |
| `prompts/CheckboxPrompt.cpp/h` | +5th "ROMs" option in `ShowSelectGames()` | ⬜ pending |
| `GUI/LoadCoverImage.cpp` | +ROM filename-based cover lookup | ⬜ pending |
| `Makefile` | `source/settings`, `source/usbloader`, `source/homebrewboot` already in `SOURCES`; new `.cpp` files auto-compiled via `wildcard`, no edit needed | ✅ n/a |
