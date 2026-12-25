# Settings and config files

## Main config file

`CSettings::Load()` / `Save()` read and write a text config file at:

```
{Settings.ConfigPath}GXGlobal.cfg
```

`ConfigPath` defaults to `sd:/apps/usbloader_gx/` (set in `CSettings::CSettings()`).
The minimum supported revision is `VALID_CONFIG_REV = 1031`; older files are ignored
and defaults are used.

## Per-game settings

`CGameSettings` (`settings/CGameSettings.cpp/h`) stores per-game overrides in a
separate file at `{ConfigPath}GXGameConfig.cfg`. Keyed by game ID.

## Game statistics

`CGameStatistics` stores play counts and ratings in `{ConfigPath}GXGameStatistics.cfg`.

## Categories

`CCategoryList` / `CGameCategories` store category assignments in
`{ConfigPath}GXCategories.cfg`.

## Key CSettings fields relevant to ROM mode

| Field                   | Default                                | Purpose                              |
|-------------------------|----------------------------------------|--------------------------------------|
| `ConfigPath[80]`        | `sd:/apps/usbloader_gx/`              | Base dir for all config files        |
| `covers_path[100]`      | `{ConfigPath}images/`                 | 3D cover PNGs (by game ID)           |
| `covers2d_path[100]`    | `{ConfigPath}images/2D/`              | 2D cover PNGs                        |
| `homebrewapps_path[100]`| `sd:/apps/`                           | Root scanned by homebrew browser     |
| `LoaderMode`            | `MODE_WIIGAMES`                       | Bitmask of enabled game sources      |

## ROM mode config

**Implemented (v1 — fixed paths):** `roms.conf` is a plain-text INI-like file at
`{ConfigPath}roms.conf` (e.g. `sd:/apps/usbloader_gx/roms.conf`). It maps each
system name to an emulator DOL path and ROM directory:

```ini
[snes]
dol  = sd:/apps/snes9xgx/boot.dol
roms = usb:/roms/snes/

[nes]
dol  = sd:/apps/fceugx/boot.dol
roms = usb:/roms/nes/
```

A full documented example is at `docs/roms.conf.example`. The file is parsed once
at startup (`StartUpProcess.cpp` → `RomConfig.Load(...)`) into a
`std::vector<RomSystem>` (`CRomConfig`); no rebuild is needed to add an emulator.
Per-ROM art is read only from the emulator's own cover/artwork/screenshot folders
(discovered via its `settings.xml`); there is no loader-side cover folder.

**Planned (end goal — not yet done):** make the config path user-configurable from
the settings menu, backed by one new `CSettings` field:

```cpp
char ROMsConfigPath[150];   // path to roms.conf (emulator map)
```

with the usual `Save()` / `Load()` serialization and `SetDefault()` default
(pointing at the current fixed location). Until then the path above is hardcoded.
(No cover-path field is needed — ROM art is read from the emulator's own folders.)

## Settings serialization pattern

`CSettings::Save()` writes each field with `fprintf(file, "field = value\n")`.
`Load()` parses with `sscanf`. Adding a new field means adding a matching pair of
fprintf/sscanf lines and a default in `SetDefault()`. Follow the existing pattern
exactly — there is no reflection or macro magic.
