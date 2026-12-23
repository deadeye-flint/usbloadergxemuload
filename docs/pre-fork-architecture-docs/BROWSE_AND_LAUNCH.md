# Browse & Launch Path

The end-to-end path from "game shown in the grid" to "emulator/game running." For a ROM
launcher, this is the chain every added behavior must slot into cleanly.

## `GameBrowseMenu` — the main screen

`menu/GameBrowseMenu.hpp` / `.cpp`. A `GuiWindow` subclass; its header (`GameBrowseMenu.hpp`) is
a long flat list of the screen's widgets, each as the `fooBtn` / `fooBtnImg` / `fooBtnImgOver` /
`fooBtnTT` triad (button / image / over-image / tooltip). Adding a toolbar control means adding
one such set and wiring it up — matching the existing members' naming and lifecycle (allocated in
ctor / `ReloadBrowser`, freed in dtor).

Lifecycle:

- **`Execute()`** (static) builds the menu object and runs `MainLoop()`.
- **`ReloadBrowser(firstRun)`** (re)builds the active view widget (`GuiGameList` /
  `GuiGameGrid` / `GuiGameCarousel` / `GuiBannerGrid`, chosen by `Settings.gameDisplay`) from the
  current `gameList`. Called after anything that changes the list (filter, source toggle, search).
- **`MainLoop()`** polls the toolbar buttons and the browser's selected index. When a game is
  clicked (`GameBrowseMenu.cpp:1695` `OpenClickedGame(gameList[gameClicked])`; also the DVD path
  at `:1734`), it hands off to `OpenClickedGame`.

The toolbar has buttons that toggle `Settings.LoaderMode` sources and cycle
`Settings.GameDisplayType` (the "game type" button) and `Settings.gameDisplay` (the view type
button). These rebuild the browser via `gameList.FilterList()` + `ReloadBrowser()`.

## `OpenClickedGame` — per-click dispatch

`GameBrowseMenu.cpp:1903-1985`. This is the funnel for a selected game. Structure:

```cpp
int GameBrowseMenu::OpenClickedGame(struct discHdr *header) {
    // 1. detach the search bar (HaltGui/Remove/ResumeGui)         :1908-1913
    rockout(header);                                              // banner rock-out animation
    SetAllowDim(false); SetState(STATE_DISABLED);                 // freeze this screen
    if (gameBrowser) gameBrowser->SetState(STATE_DISABLED);
    if (Settings.wiilight == ON) wiilight(1);

    if (Settings.quickboot)          GameWindow::BootGame(header);           // skip the dialog
    else if (GAMEWINDOW_BANNER ...)  { BannerWindow gp(this,header); ... choice = gp.Run(); }
    else if (GAMEWINDOW_DISC ...)    { GameWindow  gp(this,header); ... choice = gp.Run(); }

    // 4. on choice handle favorite-rank/list changes, then restore state   :1949-1982
    wiilight(0); rockout(0); WDVD_StopMotor();
    SetState(STATE_DEFAULT); SetAllowDim(true);
    // re-append search bar
}
```

Two observations that matter for extension:

1. The **modal choice** (banner window vs. disc window vs. quickboot) is driven by
   `Settings.GameWindowMode` and `Settings.gameDisplay` — it is **type-agnostic**: it does not
   branch on `header->type`. The *actual launch* happens inside the game window (`GameWindow` /
   `BannerWindow`), which calls `GameWindow::BootGame(header)`.
2. All the `HaltGui`/`ResumeGui`, `SetState(STATE_DISABLED)`, `wiilight`, `rockout`,
   `WDVD_StopMotor` bookkeeping is boilerplate that must be preserved for *any* launch path so
   the UI freezes/unfreezes consistently. A new launch type should reuse this funnel rather than
   bypass it.

`GameWindow::BootGame(header)` (in `prompts/GameWindow.cpp`) is the convergence point that then
calls `GameBooter::BootGame(header)`.

## `GameBooter::BootGame` — the type dispatch

`usbloader/GameBooter.cpp:275`. The authoritative router keyed on `discHdr::type`:

```cpp
int GameBooter::BootGame(struct discHdr *gameHdr, const s8 useOcarina) {
    if (!gameHdr) return -1;
    memcpy(&gameHeader, gameHdr, sizeof(struct discHdr));   // work on a copy
    if (JODI) Sys_LoadHBC();
    if (Settings.Wiinnertag) Wiinnertag::TagGame(id);

    // --- GameCube goes to a different stack entirely ---
    if (type == GC_IMG || type == GC_DISC || type == GC_EXTRACTED)   // :293
        return BootGCMode(&gameHeader);                              // -> DIOS-MIOS / Devolution / Nintendont

    // --- Wii image / channel path: resolve global-vs-per-game settings (INHERIT idiom) ---
    GameCFG *game_cfg = GameSettings.GetGameCFG(id);
    u8 videoChoice = game_cfg->video == INHERIT ? Settings.videomode : game_cfg->video;
    ... many more settings resolved the same way ...                 // :297-325

    if (NandEmuMode == EMUNAND_NEEK && (WII_IMG || EMUNANDCHAN))      // :335
        return BootNeek(&gameHeader);
    ... apploader / cIOS reload / patching / SYS_ResetSystem + jump ...
}
```

`BootGCMode` (`:98`) is itself a sub-dispatch on the configured GC backend. The take-away: **boot
is dispatched on `type`, and fundamentally different backends (GC vs Wii vs neek) each get their
own `BootXxx` function returning an `int`.** A ROM launcher that boots an external emulator DOL is
architecturally a *new backend* in the same spirit — the clean seam is an early
`if (type == TYPE_GAME_ROM) return BootROM(...)` branch (analogous to the GC early-return at
`:293`), rather than threading ROM logic through the Wii-image path (which resolves dozens of
Wii-only settings that are meaningless for an emulator).

## `BootHomebrew` — the DOL/ELF + argv mechanism (what a ROM launch reuses)

`homebrewboot/BootHomebrew.cpp`. This is the generic "load a homebrew executable into memory and
jump to it with HBC-style argv" machinery, and it is exactly what launching a GX emulator needs:

- **Argument staging**: `AddBootArgument(const char *argv [, size])` (`:35-45`) pushes strings
  into a static `std::vector<std::string> Arguments`.
- **`SetupARGV(struct __argv*)`** (`:73-112`) packs those into the libogc `__argv` struct
  (`argvMagic = ARGV_MAGIC`, contiguous NUL-separated `commandLine`, `argc`, `argv`,
  `endARGV`) at the fixed `ARGS_ADDR` (`0x93200000`). This is the **HBC argv protocol** the GX
  emulators parse.
- **Load + jump**: `BootHomebrew(filepath)` (`:161`) reads the DOL/ELF into `EXECUTE_ADDR`
  (`0x92000000`) via `CopyHomebrewMemory`, pushes the filepath as `argv[0]`, then calls
  `RunAppbooter()` (`:114`): reloads IOS58 (or entry IOS), copies `app_booter.bin` to
  `BOOTER_ADDR`, stages argv (skipped for plain DOL-Z / special ELF, `:139`), sets the return
  stub, `SYS_ResetSystem(SYS_SHUTDOWN)`, disables IRQs, and jumps to the booter.
- `FreeHomebrewBuffer()` (`:55`) resets the buffer and clears pending arguments.

So a ROM launch is: `AddBootArgument(emulatorDolPath)` as argv[0], `AddBootArgument(romDir)` as
argv[1], `AddBootArgument(romFile)` as argv[2], load the emulator DOL, `RunAppbooter()`. This
reuses the exact same code path HBC homebrew uses — the right, idiomatic approach. (The
project's confirmed convention: argv[1]=ROM directory, argv[2]=ROM filename.)

## Cover loading

`GUI/LoadCoverImage.cpp` — `LoadCoverImage(discHdr *header, bool Prefere3D, bool noCover)`:

- Builds the ID strings from `header->id`: `ID3` (3 chars) and `IDfull` (6 chars),
  `LoadCoverImage.cpp:20-21`.
- Tries, in order, 3D then 2D cover directories (`Settings.covers_path` /
  `Settings.covers2d_path`), each as `<path><IDfull>.png` then `<path><ID3>.png`
  (`:23-48`). `CheckFile` gates each attempt; `new (std::nothrow) GuiImageData(Path)` decodes.
- Falls back to the built-in `nocover.png` / `nocoverFlat.png` via `Resources::GetImageData`
  (`:50-61`) when `noCover` is set and nothing was found.

Key design point: **covers are keyed by `header->id` and looked up by building a filesystem path**
— this is the one place path-building (not `Resources` name lookup) is correct, because covers
are user-supplied content. A ROM source therefore needs a cover-lookup strategy keyed off its
`id` (or a filename-based variant), and the idiomatic hook is right here in `LoadCoverImage`,
branching on `header->type` before the ID-based path logic. `GameBrowseMenu::LoadCover`
(`GameBrowseMenu.cpp:1987`) is the single caller that wires the result onto the download button
image; the view widgets call `LoadCoverImage` per cell.
</content>
