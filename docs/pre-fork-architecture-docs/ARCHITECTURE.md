# Architecture Overview

USB Loader GX is a single-binary Wii/vWii homebrew application (`boot.dol`) built against
**libogc/devkitPPC**. It boots Wii disc images (from WBFS/FAT/NTFS/ext USB or SD), GameCube
games (via DIOS-MIOS / Devolution / Nintendont), and installed NAND / EmuNAND channels, all
presented through one themeable GUI grid/list.

Its GUI is a heavily modified fork of **libwiigui** (Tantric, 2009). The original BSD-ish
notice is preserved verbatim at the top of `GUI/gui.h:1-28` and explicitly states the library
"does no longer match the original LibWiiGui implementation."

## Layers (bottom to top)

```
┌───────────────────────────────────────────────────────────────────────┐
│ menu.cpp (MainMenu loop) · menu/*  · prompts/*  · settings/menus/*      │  UI flow / screens
├───────────────────────────────────────────────────────────────────────┤
│ GUI/* (libwiigui widgets: GuiElement tree, buttons, images, text)       │  widget toolkit
├───────────────────────────────────────────────────────────────────────┤
│ usbloader/*  homebrewboot/*  banner/*  GameCube/*  Channels/*  wad/*     │  domain logic
│ settings/*  (CSettings, CGameSettings, GameTitles, categories, stats)   │  (game sources,
│ patches/*  network/*  SoundOperations/*  xml/*                          │   launch, boot)
├───────────────────────────────────────────────────────────────────────┤
│ FileOperations/*  Controls/DeviceHandler  ImageOperations/*  memory/*   │  platform services
├───────────────────────────────────────────────────────────────────────┤
│ libs/* (libwbfs, fat, ntfs, ext2, png, freetype, mxml, runtimeiospatch) │  third-party libs
└───────────────────────────────────────────────────────────────────────┘
```

Key architectural fact: **everything bootable is normalized to a `struct discHdr`** (see
`GAME_MODEL.md`). The browser, cover loader, banner viewer, and boot dispatcher all operate on
`discHdr*`, and each source (Wii images, GameCube, NAND/EmuNAND channels) is responsible for
synthesizing `discHdr` records with an appropriate `type` field. This is the single most
important design decision in the codebase and the one a new "ROM" source must respect.

## Boot flow (power-on to grid)

1. **`main()`** — `main.cpp:34`. Sets up exception reload, `MagicPatches(1)`, video, MEM2
   allocator (`MEM2_init`), USB-Gecko stdio, locale; then calls `StartUpProcess::Run()` and, on
   success, `MainMenu(MENU_DISCLIST)`.
2. **`StartUpProcess::Run` / `::Execute`** — `StartUpProcess.cpp:248` / `:294`. Parses argv
   (path + optional quick-boot), reloads to the configured cIOS/IOS, mounts USB + SD, then loads
   every config file in sequence (`Settings.Load()`, language, game settings, statistics,
   categories, cached titles). This is where a new config file (e.g. `roms.conf`) gets wired in.
   See `SETTINGS_AND_STARTUP.md`.
3. **`MainMenu(int menu)`** — `menu.cpp:165`. Allocates the global `mainWindow`, background,
   shared sounds and the 4 `WiiPointer`s, mounts the game partition, starts the GUI thread, then
   runs a `switch` dispatch loop that hands control to one screen's `Execute()` at a time
   (`GameBrowseMenu`, `GlobalSettings`, `ThemeMenu`, `HomebrewBrowser`) until `MENU_EXIT`.
4. **`GameBrowseMenu::Execute()`** — the default screen. Builds the grid/list from
   `gameList`, handles clicks, and routes a clicked game to a game window and ultimately to
   `GameBooter::BootGame`. See `BROWSE_AND_LAUNCH.md`.

## Threading model

There is **one GUI thread** (`UpdateGUI`, `menu.cpp:94`) created at
`LWP_PRIO_HIGHEST`. It loops: `UpdatePads()` → `mainWindow->Draw()` → tooltip → pointers →
`mainWindow->Update()` for each of 4 controllers → `Menu_Render()`.

Mutating the element tree (appending/removing elements, swapping images) from any other context
**must** be bracketed by `HaltGui()` … `ResumeGui()` (`menu.cpp:65-87`), which suspends the GUI
thread so it can't be mid-traversal. This contract is pervasive and non-negotiable; violating it
causes races/crashes. Long-running work (disk scans, free-space calc, downloads) runs on helper
threads (`ThreadedTask`, network thread, progress thread), never on the GUI thread.

## Memory

- Custom MEM2 allocator initialized in `main()` via `MEM2_init(48)`; game-header buffers use
  `allocate_memory()` (`memory/memory.h`). Video framebuffers stay in MEM1.
- `GameList` deliberately frees vector capacity with the `swap()`-with-empty idiom
  (`GameList.cpp:59-63`) rather than relying on `clear()`, because memory is tight.

## Code conventions (observed, enforce in new code)

- **Licensing header** at the top of every file: either the libwiigui zlib-style notice or the
  Dimok/Cyan/blackb0x GPL header. New files carry one of these.
- **Naming**: classes `PascalCase`; methods `PascalCase()`; members mostly lowerCamel or short
  names; GUI widget pointers follow the `fooBtn` / `fooBtnImg` / `fooBtnTT` (button/image/
  tooltip) triads seen throughout `GameBrowseMenu.hpp`.
- **Singletons** for global sources/services use the `Instance()` / `DestroyInstance()` static
  pattern (`GameCube/GCGames.h:33`, `Channels/channels.h:37`). Global settings and the game list
  are plain global objects (`Settings`, `gameList`).
- **Enums over magic numbers** for every mode/type/choice — all centralized in
  `settings/SettingsEnums.h`, with a trailing `_MAX` sentinel used to cycle buttons.
- **Config files** are plain-text `key = value`, hand-parsed line by line, tolerant of unknown
  keys. See `SETTINGS_AND_STARTUP.md`.
- **gprintf()** (USB-Gecko) is the logging primitive; startup logs each step's done/failed.
- **No exceptions for control flow**; functions return `int` status (`< 0` = error) or `bool`.
  `new (std::nothrow)` is used for large allocations that may fail (`LoadCoverImage.cpp:38`).

## Directory map (source/)

| Dir | Role |
|-----|------|
| `GUI/` | libwiigui widget toolkit + the game-browser view widgets + `LoadCoverImage` |
| `menu/` | top-level screens: `GameBrowseMenu`, install, partition selection, WDM |
| `prompts/` | modal windows: game window, banner window, category/disc/title browsers, progress |
| `settings/` | `CSettings` + per-game settings, categories, statistics, titles; `menus/` = settings screens |
| `usbloader/` | Wii/GC game model + boot: `GameList`, `GameBooter`, `disc`, `wbfs/`, `frag`, `apploader` |
| `homebrewboot/` | DOL/ELF loader (`BootHomebrew`), homebrew browser |
| `banner/` | animated Wii banner (`.bnr`) playback: `CustomBanner`, `OpeningBNR`, layout/pane/anim |
| `GameCube/` | GC game scanning (`GCGames`) + DML/Devolution/Nintendont config |
| `Channels/` | NAND / EmuNAND channel enumeration |
| `Controls/` | `DeviceHandler` (mounts SD/USB partitions, filesystem detection) |
| `FileOperations/` | `fileops` (CheckFile, copy, etc.), file list helpers |
| `ImageOperations/` | PNG/TPL decode, image resize |
| `themes/` | `CTheme`, `Resources` (asset lookup), `filelist.h` (built-in asset table) |
| `patches/`, `network/`, `SoundOperations/`, `xml/`, `wad/`, `system/`, `memory/` | supporting subsystems |

## Build

`docker build -o . .` (devkitpro/devkitppc) → `usbloader_gx.zip`; `make release` internally.
Assets under `data/` are linked into the binary; `themes/filelist.h` maps built-in asset names
to the embedded blobs that `Resources::GetFile` / `Resources::GetImageData` resolve.
</content>
