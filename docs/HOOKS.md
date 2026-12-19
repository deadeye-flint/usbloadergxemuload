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

## 2. ROM config parser (new file)

**File:** `source/settings/CRomConfig.cpp/h`

Parses `roms.conf`. Produces a `std::vector<RomSystem>`:
```cpp
struct RomSystem {
    char name[32];       // "snes", "nes", …
    char dol[150];       // path to emulator DOL
    char roms_path[150]; // root directory of ROMs for this system
    char fallback_cover[150];
};
```
Singleton instance, loaded once at startup alongside `CSettings`.

---

## 3. Game list population

**File:** `source/usbloader/GameList.cpp`

Add a new private method:
```cpp
void GameList::InternalReadROMList();
```

For each `RomSystem`, scan `roms_path` for ROM files (`.sfc`, `.nes`, `.gba`,
`.md`, etc.). For each file create a synthetic `discHdr`:
- `type = TYPE_GAME_ROM`
- `title` = filename without extension
- `path` = full path to ROM file
- `id[6]` = short system tag + 2-byte index (e.g. `"SNES00"`) — unique within a session

Call `InternalReadROMList()` from `ReadGameList()` when `Settings.LoaderMode & MODE_ROMS`.

**File:** `source/usbloader/GameList.cpp` — `InternalFilterList()` / `GetGameListHeaders()`

Add guards: skip `TYPE_GAME_ROM` entries unless `MODE_ROMS` is set, same as how
`MODE_GCGAMES` gates GameCube entries.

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
    const RomSystem *sys = CRomConfig::GetSystemForROM(header->path);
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

## Summary of new/changed files

| File | Change |
|------|--------|
| `settings/SettingsEnums.h` | +`TYPE_GAME_ROM`, `MODE_ROMS` |
| `settings/CRomConfig.cpp/h` | **new** — parses `roms.conf` |
| `settings/CSettings.h/cpp` | +`ROMsConfigPath`, `ROMsCoversPath` fields |
| `usbloader/GameList.cpp` | +`InternalReadROMList()`, filter guards |
| `homebrewboot/BootROM.cpp/h` | **new** — ROM launch via argv |
| `menu/GameBrowseMenu.cpp` | +ROM branch in `OpenClickedGame()`, loader mode picker |
| `prompts/CheckboxPrompt.cpp/h` | +5th "ROMs" option in `ShowSelectGames()` |
| `GUI/LoadCoverImage.cpp` | +ROM filename-based cover lookup |
| `Makefile` | add `source/homebrewboot` already present; add `source/settings` for new .cpp |
