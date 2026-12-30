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

The ROM-launcher system map is `roms.xml` at `{ConfigPath}roms.xml` (e.g.
`sd:/apps/usbloader_gx/roms.xml`), an XML store managed through pugixml
(`CRomConfig`, mirroring `CGameCategories`). It holds one `<System>` per emulated
system:

```xml
<RomConfig>
  <System name="snes">
    <dol>sd:/apps/snes9xgx/boot.dol</dol>
    <roms>usb1:/roms/snes/</roms>
    <cover>sd:/snes9xgx/covers/</cover>
    <screenshots>sd:/snes9xgx/screenshots/</screenshots>
    <logos>sd:/snes9xgx/logos/</logos>
    <effect>tv</effect>
    <icon>snes</icon>
  </System>
</RomConfig>
```

`name` is the system's **unique** identity + label (menu header, banner fallback,
log id; it also keys the art-folder cache). `icon` is either a built-in id
(baked `data/images/icon_system/<id>.png`) or a path to a custom PNG. `effect` is
`tv` / `dmg` / empty. A documented template is at `docs/roms.xml.example`.

**Lifecycle (`StartUpProcess.cpp`):** on first run (no `roms.xml`) the loader
calls `RomConfig.GenerateDefaults()`, which scans `sd:/apps` + `usb:/apps` for the
known GX emulators (`snes9xgx`, `fceugx`, `vbagx`, `genplus-gx`), reads each
emulator's `settings.xml` for default ROM/art paths, then `Save()`s the file.
Otherwise it just `Load()`s it.

**Editing:** Settings → ROM Settings is the primary editor (add/remove systems,
browse each path, cycle effect/icon, re-run auto-detect). Each change rewrites
`roms.xml` via `RomConfig.Save()`, so hand-authored XML comments are not
preserved. The config path is fixed at `{ConfigPath}roms.xml` (no `CSettings`
field needed); the banner-cache path is `Settings.RomBNRCachePath`, edited from
the same menu.

## Settings serialization pattern

`CSettings::Save()` writes each field with `fprintf(file, "field = value\n")`.
`Load()` parses with `sscanf`. Adding a new field means adding a matching pair of
fprintf/sscanf lines and a default in `SetDefault()`. Follow the existing pattern
exactly — there is no reflection or macro magic.
