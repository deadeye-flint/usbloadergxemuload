# Architecture map

## Directory overview

```
source/
  main.cpp / main.h          — entry point, top-level menu loop
  menu.cpp / menu.h          — menu dispatcher (returns MENU_* constants)
  sys.cpp / sys.h            — system utilities, reload/return-to-loader
  StartUpProcess.*           — startup sequence (IOS selection, mount, etc.)

  usbloader/
    GameList.cpp/h           — game list (FullGameList, FilteredList, discHdr)
    GameBooter.cpp/hpp       — boots Wii/GC disc images; also calls BootHomebrew
                               for Nintendont (NIN) launcher
    disc.c/h                 — low-level disc header / partition code
    MountGamePartition.*     — mounts USB/SD partitions

  homebrewboot/
    BootHomebrew.cpp/h       — loads a DOL/ELF into RAM and boots it via app_booter
    HomebrewBrowser.cpp/hpp  — the in-app homebrew launcher UI
    HomebrewXML.*            — parses meta.xml (name, args, …)

  menu/
    GameBrowseMenu.cpp/hpp   — main game-grid/list/carousel screen, toolbar buttons,
                               loaderModeBtn, homebrewBtn, OpenClickedGame()

  GUI/
    gui_gamegrid.*           — grid view widget
    gui_gamelist.*           — list view widget
    gui_gamecarousel.*       — carousel widget
    GuiBannerGrid.*          — banner-grid view
    LoadCoverImage.cpp/h     — cover image lookup (ID-based PNG from covers_path)
    gui_element, gui_button, gui_image, … — base widget classes

  settings/
    CSettings.cpp/h          — global settings (singleton: Settings)
    CGameSettings.*          — per-game overrides
    CGameStatistics.*        — play counts / ranking
    GameTitles.*             — custom title overrides
    CCategoryList.*          — category list management
    SettingsEnums.h          — all enums: MODE_*, TYPE_GAME_*, DISP_*, etc.
    menus/                   — settings menu screens

  prompts/
    GameWindow.hpp           — game info + launch prompt; calls GameWindow::BootGame()
    BannerWindow.hpp         — banner-grid launch prompt

  cache/
    cache.cpp/hpp            — cover/banner caching helpers

  themes/                    — theme loading and resource lookup
  language/                  — i18n / gettext
  Channels/                  — NAND/EmuNAND channel support
  GameCube/                  — Devolution / Nintendont config structs
  network/                   — cover downloads, update checker
  mload/                     — cIOS / IOS loading
```

## Key data structures

### `struct discHdr` (`usbloader/disc.h`)
One entry per game in the game list:
```c
u8   id[6]        // game ID (Wii: "RMCE01"; channels: 4-char title ID)
u8   type         // TYPE_GAME_WII_IMG, TYPE_GAME_NANDCHAN, TYPE_GAME_GC_IMG, …
u64  tid          // full 64-bit title ID (channels only)
char title[64]    // display title
char path[260]    // filesystem path to .wbfs/.iso/.dol/etc.
```

### `CSettings Settings` (`settings/CSettings.h`)
Global singleton. Key fields:
- `LoaderMode` — bitmask of `MODE_WIIGAMES | MODE_NANDCHANNELS | MODE_EMUCHANNELS | MODE_GCGAMES`
- `covers_path`, `covers2d_path` — where to look for cover PNGs
- `homebrewapps_path` — root of the homebrew browser
- `ConfigPath` — base config directory (default `sd:/apps/usbloader_gx/`)

## Code conventions
- C files (`.c`) for hardware/libogc interface; C++ (`.cpp`) for everything else.
- PascalCase class names (CSettings, GuiGameGrid, GameBrowseMenu).
- No `m_` prefix on member variables.
- Global singletons accessed via `extern` (e.g. `gameList`, `Settings`).
- C-style string handling (`snprintf`, `memcpy`) is normal in this codebase.
- GUI widgets heap-allocated, manually deleted in destructors.
- Menu functions return `MENU_*` integer constants defined in `menus.h`.
- Image resources: PNGs in `data/images/` are compiled into embedded `*_png.h`
  headers at build time, then must be hand-registered in `source/themes/filelist.h`
  (include + resource-table row) to be reachable via `Resources::GetImageData("name.png")`.
  Themes only override registered resources; the default lives in `filelist.h`.
  See `docs/HOOKS.md` §8.
