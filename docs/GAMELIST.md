# Game list, covers, and grid/list views

## GameList class (`usbloader/GameList.cpp/h`)

The global `gameList` object owns all game discovery and filtering.

```
ReadGameList()      — scans USB/SD partitions; populates FullGameList
FilterList()        — applies search text, categories, LoaderMode mask → FilteredList
SortList()          — sorts FilteredList by Settings.GameSort
GetGameListHeaders()— returns filtered headers for a specific LoaderMode value
operator[]          — indexed access into FilteredList (returns discHdr*)
```

`GameList::InternalReadList(part)` does the per-partition scan. It calls into the
WBFS library (`wbfs/`) for Wii images, reads channel headers for NAND/EmuNAND mode,
etc. Each discovered title becomes a `discHdr` pushed into `FullGameList`.

`FilterList()` applies `Settings.LoaderMode` as a bitmask: only titles whose
`discHdr.type` matches an enabled mode bit pass through to `FilteredList`.

## discHdr in practice

For ROM entries we would create `discHdr` structs synthetically:
- `id[6]` — something unique, e.g. a hash or short system+index string
- `type` — a new `TYPE_GAME_ROM` constant (needs to be added to `SettingsEnums.h`)
- `title[64]` — ROM display name (filename without extension)
- `path[260]` — full path to the ROM file on SD/USB

The existing code that accesses `header->id` for cover lookup or `header->type` for
launch routing will need guarding against `TYPE_GAME_ROM`.

## Cover images (`GUI/LoadCoverImage.cpp`)

`LoadCoverImage(header, prefer3D, noCover)`:
1. Derives `ID3` (3 chars) and `IDfull` (6 chars) from `header->id`.
2. Tries `{covers_path}{IDfull}.png`, then `{covers_path}{ID3}.png`.
3. Tries same with `covers2d_path` if the first pass fails.
4. Falls back to `nocover.png` / `nocoverFlat.png` from the theme.

For ROMs, cover lookup by game ID makes no sense. We will need an alternate path:
look for `{rom_covers_path}{rom_basename}.png` (filename without extension), with a
per-system fallback icon if that is missing.

## Grid / list / carousel view widgets

All three views (`gui_gamegrid`, `gui_gamelist`, `gui_gamecarousel`) consume the
`FilteredList` via `gameList[i]` and display each entry's title + cover art.
`GuiBannerGrid` additionally renders animated banners for NAND channels.

`GameBrowseMenu::ReloadBrowser()` rebuilds the active view widget. It is called
after `FilterList()` to reflect any change in source selection.

## Loader mode selector

The toolbar button `loaderModeBtn` (in `GameBrowseMenu`) opens `ShowSelectGames()`
which presents a checkbox-style picker for Wii / NAND / EmuNAND / GameCube.
Selecting or deselecting a mode updates `Settings.LoaderMode` and calls
`ReloadBrowser()`.

Adding ROM mode: add `MODE_ROMS = 0x10` to `SettingsEnums.h`, add it as a fifth
checkbox in `ShowSelectGames()`, and handle it in `GameList::FilterList()` and
`GetGameListHeaders()`.
