# Settings & Startup

## `CSettings` — the global config object

`settings/CSettings.h` / `.cpp`; one global instance `Settings`. It is a flat struct-like class:
a long list of public scalar/string/vector members (`CSettings.h:57` onward — `widescreen`,
`BootDevice`, `ConfigPath`, `covers_path`, `theme_path`, `LoaderMode`, `GameDisplayType`,
`partition`, `SDMode`, …) plus the methods `SetDefault()`, `Load()`, `Save()`, `Reset()`,
`LoadLanguage()`.

Design notes to match:

- **Paths are precomputed strings**, rooted at `ConfigPath` which is derived from the launch
  path at startup. Covers, themes, titles, cheats, etc. each get their own `*_path` member
  (`CSettings.h:66-90`), all defaulted in `SetDefault()` relative to the boot device.
- **Every tunable is a member of `Settings`** and (almost) every member is round-tripped through
  the config file. There is no separate "preferences" object.

### The config-file format & parser idiom

`GXGlobal.cfg` is plain text, `key = value`, one per line, with `#` comment lines. The
load/save idiom is the pattern any new config file should imitate:

**Load** (`CSettings.cpp:254-287`):
```cpp
FindConfig();                       // locate device/ConfigPath
SetDefault();                       // reset everything to defaults first
fopen(filepath /* "<ConfigPath>GXGlobal.cfg" */, "r");
if (!ValidVersion(file)) { ... }    // header line "USB Loader GX R<rev>" gates min revision
while (fgets(line, ...)) {
    if (line[0] == '#') continue;   // skip comments
    this->ParseLine(line);          // split "name = value", dispatch to SetSetting(name, value)
}
```
`ParseLine` → `SetSetting(char *name, char *value)` (`CSettings.cpp:580`) is a big
`if (strcmp(name, "...")==0) ...` ladder. **Unknown keys are silently ignored** — this is what
makes the format forward/backward compatible and what lets you add keys without breaking old
builds.

**Save** (`CSettings.cpp:325`): writes a generated header comment then `fprintf(file, "key =
%d\n", value)` for every setting. Saving is skipped entirely when `skipSaving` is set (quick-boot
path, `:328`).

**Conventions for a new config file** (e.g. `roms.conf`): plain text, live under `ConfigPath`,
reset-to-default-then-overlay on load, tolerate unknown keys, skip `#` comments. A dedicated
parser class (rather than bolting onto `CSettings`) is reasonable when the data is a *list* of
records rather than flat key/values — compare how `CGameSettings`, `CGameCategories`,
`CGameStatistics` are each their own loader class keyed off `ConfigPath` but separate from
`CSettings`.

### Related settings classes

All under `settings/`, all loaded from `ConfigPath` at startup, each its own class:
`CGameSettings` (per-game overrides, `GetGameCFG(id)` with `INHERIT` fallthrough to globals),
`CGameCategories`, `CGameStatistics` (playcount/favorite rank), `GameTitles` (ID→display title,
from GameTDB or cache). The `INHERIT` sentinel (`SettingsEnums.h:8`, value `-1`) is the standard
"use the global setting" marker in per-game config — seen all over `GameBooter::BootGame`
(`GameBooter.cpp:298-325`).

## `StartUpProcess` — the launch sequence

`StartUpProcess.cpp`. `Run()` (`:248`) then `Execute()` (`:294`):

1. **Parse launch path** (`Run`, `:250-265`): derive `BootDevice` and `ConfigPath` from
   `argv[0]`. HBC quirk: USB port not specified, so it assumes `usb1:`. Priiloader bad-boot is
   detected and bounced.
2. `ParseArguments(argc, argv)` — detects a quick-boot request (launch straight into a game ID).
3. **`Execute()`**: record entry IOS, detect Wii U vWii, disable AHBPROT, runtime IOS patch,
   get NAND titles, then **reload to the configured cIOS/IOS** as needed.
4. **Mount storage**: USB (unless SD-mode / vWii) then SD, via `DeviceHandler::Instance()`.
5. **Load all config files in order** (`:361-367`), each logged done/failed via `gprintf`:
   ```
   Settings.Load()
   Settings.LoadLanguage(...)
   GameSettings.Load(ConfigPath)
   GameStatistics.Load(ConfigPath)
   GameCategories.Load(ConfigPath)
   GameTitles.ReadCachedTitles(...)
   ```
   **This block is the single correct place to load an additional config file** (e.g.
   `roms.conf`) so it's available before the first menu draws. Add the load call here, logged in
   the same done/failed style, after the existing loads.
6. **Quick-boot overrides** (`:371-377`): if launched to boot one game, force
   `LoaderMode = WII|GC|EMUCHANNELS`, `GameDisplayType = DISP_CUSTOM`, disable caching/autoboot,
   set `skipSaving`. Then `QuickGameBoot(argv[...])` is returned from `Run`.

`main()` only proceeds to `MainMenu(MENU_DISCLIST)` if `Run()` returns ≥ 0 (`main.cpp:50-53`).

### Where the browser reads these settings

- `GameList::EnabledList()` reads `Settings.LoaderMode` / `Settings.GameDisplayType` /
  `Settings.LayoutVersion` / `Settings.TitlesType` to decide which sources to gather.
- `GameBrowseMenu` reads `Settings.gameDisplay` (view widget: list/grid/carousel/bannergrid),
  `Settings.GameWindowMode`, `Settings.quickboot`, `Settings.wiilight`, `Settings.ShowFreeSpace`,
  etc.
- `GameBooter::BootGame` reads a large set of global + per-game settings with the
  `INHERIT ? Settings.X : game_cfg->X` idiom.
</content>
