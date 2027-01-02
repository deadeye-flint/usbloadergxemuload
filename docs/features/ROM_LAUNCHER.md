# ROM launcher

The fork's headline feature: emulated games appear as icons in the existing
grid/list/channel UI and launch directly into the GX-family emulators (Snes9x GX,
FCE Ultra GX, VBA GX, Genesis Plus GX) via argv — no WAD forwarders, no NAND
clutter.

This doc is the spine: config → list → UI → launch → settings → startup, plus
on-device troubleshooting. Related feature docs:
[ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md) (game IDs + sidecars),
[ROM_ARTWORK.md](ROM_ARTWORK.md) (covers, icons, banners),
[ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md). Mechanism background:
[../wii/MEMORY_AND_BOOT.md](../wii/MEMORY_AND_BOOT.md) (DOL boot + argv). Original
architecture this plugs into: `../pre-fork-architecture-docs/GAME_MODEL.md` and
`.../BROWSE_AND_LAUNCH.md`.

---

## 1. Why this design

A hacked Wii boots straight into USB Loader GX with the GX emulators installed. The
goal is to launch specific emulated games from a channel-like icon, without the stock
Wii Menu. Options weighed: WAD forwarders (rejected — per-game NAND installs, brick
risk, Windows-centric tooling), an Android forwarder generator (rejected — banner
editor effort + NAND clutter), a brand-new launcher (rejected — would rebuild GX's
theming/channels/cIOS handling). **Chosen:** extend USB Loader GX itself, reusing its
grid UI and its homebrew DOL-launch path, adding emulated games as a new source
alongside Wii / GameCube / NAND / EmuNAND.

The whole approach hinged on one risk: whether a GX emulator loads a ROM passed via
argv or ignores it and shows its file browser. Confirmed from the emulator sources
(§5) — all four use the same two-argument protocol.

---

## 2. The system map: `roms.xml` + `CRomConfig`

The emulator/ROM map is `roms.xml` at `{Settings.ConfigPath}roms.xml` (e.g.
`sd:/apps/usbloader_gx/roms.xml`), an XML store managed with pugixml by
`source/settings/CRomConfig.{cpp,h}` (global instance `extern CRomConfig RomConfig;`,
matching the `GameStatistics`/`Settings` convention). One `<System>` per emulated
system:

```xml
<RomConfig>
  <System name="snes">
    <dol>sd:/apps/snes9xgx/boot.dol</dol>
    <roms>usb1:/roms/snes/</roms>
    <meta>usb1:/roms/snes-meta/</meta>
    <cover>sd:/snes9xgx/covers/</cover>
    <screenshots>sd:/snes9xgx/screenshots/</screenshots>
    <logos>sd:/snes9xgx/logos/</logos>
    <titles>sd:/snes9xgx/titles/</titles>
    <effect>tv</effect>
    <icon>snes</icon>
  </System>
</RomConfig>
```

Each entry maps to a `RomSystem` struct:

```c
char name[32];             // UNIQUE identity + label (menu header, banner fallback, log id,
                           //   keys the RomArtPaths folder cache). NOT the game id.
char dol[150];             // emulator DOL to launch
char roms_path[150];       // root dir scanned for this system's ROMs
char meta_path[150];       // per-ROM sidecar XML folder (default: sibling "<roms>-meta")
char cover_path[150];      // absolute covers/ folder (box art)
char screenshot_path[150]; // absolute screenshots/ folder
char logo_path[150];       // absolute logos/ folder (default: sibling of cover)
char title_path[150];      // absolute title-screens/ folder (default: sibling of cover)
char effect[16];           // channel-icon effect family: "tv" | "dmg" | "" (base)
char icon[150];            // built-in id ("snes") OR a custom PNG path
```

Public API (`CRomConfig`): `Load(path)` / `Save()` / `RemoveAll()`;
`Count()` / `GetSystem(i)` / `GetSystemMutable(i)`;
`AddSystem(name)` / `RemoveSystem(i)` / `RenameSystem(i,name)` (name must be unique);
`GetSystemByName(name)` (case-insensitive); `GetSystemForROM(rompath)` (longest
`roms_path` prefix of the ROM path); `GenerateDefaults()`;
`RomIconIsCustom(icon)` (free function — true if `icon` is a path, false if a
built-in id).

A documented template lives at [../roms.xml.example](../roms.xml.example).

### First-run auto-detect (`GenerateDefaults`)

On first run (no `roms.xml`) the loader calls `RomConfig.GenerateDefaults()`, which
scans every mounted device (`sd:`, `usb1:`–`usb8:`, the loader's own `BootDevice`
first) under `<device>/apps/` for the known GX emulators (`snes9xgx`, `fceugx`,
`vbagx`, `genplus-gx`) and fills sensible per-system defaults. A system already
added from an earlier (loader-first) device is skipped, so the loader's drive wins
when the same emulator is installed on several. Two path strategies, by emulator:

- **`settings.xml` emulators** (`snes9xgx`, `fceugx`, `vbagx`): `coverFolder` /
  `screenshotsFolder` are made absolute against the emulator's **`saveDevice`**
  (`1`→`sd:`, `2`→`usb1:`), `logos` and `titles` as the cover's siblings, and
  `loadDevice`/`loadFolder` seed the `roms` path. `saveDevice` is used because the
  emulator welds save-device to load-device on autoboot — see §5.
- **Genesis Plus GX** (`genplus-gx`) has no `settings.xml`; it keeps a top-level
  `genplus/` data folder (distinct from its app dir `genplus-gx`) that can sit on a
  *different* device than the boot.dol, so the folder is located independently
  across devices (loader-first, falling back to the app's own device). Its layout is
  hardcoded: screenshots → `genplus/snaps/<leaf>/` (`md`/`ms`/`gg` for
  genesis/mastersystem/gamegear), ROMs → `genplus/roms/<system>/`, and — since the
  emulator has no cover/logo/title concept — covers/logos/titles mirror the same leaf
  under invented `genplus/covers/<leaf>/`, `genplus/logos/<leaf>/` and
  `genplus/titles/<leaf>/`. Its `config.ini` is
  only a presence marker (used to find the data device); it is never parsed.

Then it `Save()`s.

---

## 3. Building the ROM list: `RomList`

ROM headers live in their **own singleton** `source/usbloader/RomList.{cpp,h}` — a
peer of `GCGames` and `Channels`, **not** mixed into `GameList`'s `FullGameList`.
This matches how every non-Wii source is structured (each owns its list; `GameList`
only *queries* them), keeps synthetic ROM headers out of the Wii header cache and
partition bookkeeping, and leaves `GameList` Wii-disc-only.

```cpp
class RomList {
    static RomList *Instance();
    std::vector<struct discHdr> &GetHeaders();  // lazy-loads on first access
    void LoadROMList();                          // dir scan + ID resolution
    void clear();
    static bool isRomFile(const char *filename);
};
```

- `GameList::GetGameListHeaders()` merges `RomList::Instance()->GetHeaders()` when
  `LoaderMode & MODE_ROMS` is set (`GameList.cpp:431`), exactly as it pulls
  `GCGames`/`Channels` headers for their modes. `GetHeaders()` lazy-loads on first
  access — that mode-gated merge is the *only* trigger, so there are **no guards in
  `InternalFilterList()`** and ROMs flow through filtering/sorting identically to
  GameCube entries.
- `LoadROMList()` iterates `RomConfig` systems and `opendir`/`readdir` each
  `roms_path`. Each file passing `isRomFile()` becomes a synthetic `discHdr`:
  `type = TYPE_GAME_ROM`; `title` = filename without extension (or the sidecar
  `<title>` if present); `path` = full ROM path stored **directly in `header->path`**
  (no separate path list — `BootROM` reads it back from there); `id[6]` = a
  CRC-derived content ID (see [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md)).
- `isRomFile()` is an extension allowlist for the four confirmed emulators:
  `sfc/smc/fig/swc`, `nes/fds/unf/unif/nez`, `gb/gbc/sgb/gba/agb`,
  `md/smd/gen/bin/sms/gg/sg`, plus `zip`.
- Full-refresh sites that clear `GCGames`/`Channels` (launch teardown, settings
  resets) clear/destroy `RomList` too; `GameList::clear()` does not touch ROMs.

ID resolution and the optional `RomTitlesCache.bin` startup cache are described in
[ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md). Names render/sort correctly with
no extra work because `GameTitles.GetTitle(discHdr*)` falls back to `header->title`
for IDs absent from GameTDB.

---

## 4. UI entry points

**Enums (`source/settings/SettingsEnums.h`):** `TYPE_GAME_ROM = 0x10`,
`MODE_ROMS = 0x10`, `DISP_ROMS = 0x10`. `DISP_ROMS` mirrors `MODE_ROMS` on purpose:
`GameDisplayType` is passed straight into `GetGameListHeaders()`, so the value `0x10`
lazy-loads the ROM list with no extra filter code.

**Game-sources picker.** `loaderModeBtn` opens `ShowSelectGames(...)` with a 5th
"ROMs" checkbox (`source/prompts/CheckboxPrompt.hpp` macro extended with `chbx5`;
`Show()` already supported up to 6 boxes). The 5th box is `CheckedBox5 = 0x10 =
MODE_ROMS`, so the bit mapping lines up automatically. `loaderModeBtn` keeps its
static `loader_mode.png` icon (it opens a multi-select, not a single source).

**Display-type button.** The per-source ROM icon lives on the **display-type button**
`homeBtn`, which cycles single sources (Wii → GC → NAND → EmuNAND → **ROMs** →
Custom). `DISP_ROMS` was inserted into that cycle with a `menu_button_rom(.png/
_over.png)` icon and a "Displaying ROMs" tooltip (`GameBrowseMenu.cpp/.hpp`).

**Embedding the button icon.** Adding `menu_button_rom.png` to `data/images/` is not
enough and is not done via themes. The embedded default-theme resource table is
`source/themes/filelist.h` (hand-maintained): the build auto-generates
`menu_button_rom_png.h` from the PNG (via the `DATA` list in the `Makefile`), then it
must be **registered** in `filelist.h` (an `#include` + a resource-table row) to be
reachable via `Resources::GetImageData("menu_button_rom.png")`. Themes only *override*
a registered resource; the baseline always comes from `filelist.h`.

**Region label.** `GameBrowseMenu::UpdateGameInfoText` suppresses the region label for
`TYPE_GAME_ROM` (a synthetic CRC ID has no region substructure).

---

## 5. Launch path

**Routing.** On click, `OpenClickedGame()` routes any `TYPE_GAME_ROM` to the
channel-style detail window (`BannerWindow`) regardless of `GameWindowMode` — there
is no disc view for ROMs — which shows the composed banner + favourite/star rating
and launches from its Start button (`quickboot` still boots directly). The per-game
*Settings* button is hidden for ROMs (no Wii/GC game-config menu applies).

**Single launch chokepoint.** `GameWindow::BootGame()` (called by both the banner and
disc windows) short-circuits ROMs at the top:

```cpp
void GameWindow::BootGame(struct discHdr *header) {
    wiilight(0);
    if (header->type == TYPE_GAME_ROM) {
        if (BootROM(header) < 0)
            WindowPrompt(tr("Error"), tr("Could not launch this ROM. ..."), tr("OK"));
        return;
    }
    // … existing Wii/GC IOS/cheat/NAND handling
}
```

**`BootROM`** (`source/homebrewboot/BootROM.cpp`) resolves the system via
`RomConfig.GetSystemForROM(header->path)`, then loads and launches the emulator DOL
through the manual homebrew path (`LoadFileToMem` + `CopyHomebrewMemory` +
`AddBootArgument` + `BootHomebrewFromMem`; see
[../wii/MEMORY_AND_BOOT.md](../wii/MEMORY_AND_BOOT.md) §3). Two launcher-specific
details:

- **GX emulator argv convention** (all four emulators, confirmed from their sources —
  Genesis Plus GX added it in v1.7.5, "compatible with WiiFlow plugin arguments"):

  | argv | content | example |
  |---|---|---|
  | `[0]` | DOL path | `sd:/apps/snes9xgx/boot.dol` |
  | `[1]` | ROM **directory**, no trailing slash | `sd:/roms/snes` |
  | `[2]` | ROM **filename** with extension | `Super Game.sfc` |

  Both `[1]` and `[2]` must be present. `BootROM` splits `header->path` into dir +
  filename. If the ROM can't be loaded, the emulator just opens its own file browser.

- **Device-name normalization (`usbN:` → `usb:`).** USB Loader GX mounts USB
  partitions as `usb1:`, `usb2:`, … but the GX emulators mount the first USB
  partition simply as `usb:`. `BootROM` strips the trailing partition digits from the
  device token of argv[1] (`usb1:/roms/snes` → `usb:/roms/snes`; `sd:` unchanged), or
  the emulator can't resolve the path and silently drops to its browser. Caveats: it
  assumes ROMs live on the **first** USB partition; and `roms.xml` must keep the
  partition-numbered form (`usb1:/…`) so the loader's own `opendir()` works — only the
  copy handed to the emulator is normalized.

**⚠ Boot ordering (MEM2-race fix, hardware-confirmed).** The emulator DOL is copied to
`0x92000000`, which sits *inside* the live MEM2 heap. In channel view the grid's
banner-icon textures are still resident there, so the copy smashes the allocator free
list unless everything is torn down first. `BootROM` enforces the invariant from
[../wii/MEMORY_AND_BOOT.md](../wii/MEMORY_AND_BOOT.md) §4: build argv →
`FreeHomebrewBuffer` + `AddBootArgument ×3` → `BannerAsync::HaltThread()` +
`GuiImageAsync::HaltThread()` → **`ExitApp()`** (full teardown on the intact heap) →
`CopyHomebrewMemory` → `BootHomebrewFromMem`. There is **no `free(buffer)` after the
copy** (it would walk the smashed list), and `RunAppbooter`'s own `ExitApp()` becomes
a no-op. On success `BootROM` does not return; on failure it returns `<0` and the
`WindowPrompt` above is shown.

**saveDevice follows the ROM drive (emulator-side, unavoidable).** When autobooted
(`argc > 2`), each GX emulator runs `LoadPrefs()`, then `saveDevice = loadDevice =
(argv[1] starts "usb" ? USB : SD)`, then `SavePrefs()` — welding the save device to
the ROM's drive and persisting it. Traced in `fceugx/source/fceugx.cpp` and
`snes9xgx/source/snes9xgx.cpp`. There is **no loader-side workaround**: `AutoloadGame`
→ `StripDevice` returns `nullptr` for a device-less path (blanking `loadFolder`), so a
device prefix is mandatory, and the only Wii prefixes (`sd:`/`usb:`) are exactly what
the override catches; rewriting the file afterward is pointless because the device is
chosen in memory before the game runs. **Accepted trade-off:** `saveDevice` is stable
at the ROM drive (not flip-flopping), so ROMs, saves, and emulator-written art all
live on one drive (usually USB). This is also why `GenerateDefaults` reads
`saveDevice` to locate the art folders (§2) — it follows the art to where the emulator
actually wrote it. The loader only ever *reads* `saveDevice`, never writes
`settings.xml`.

---

## 6. ROM Settings menu

`source/settings/menus/RomSettingsMenu.{cpp,hpp}` (registered in `GlobalSettings`) is
the **primary editor** of `roms.xml` — a sectioned dynamic menu:

- user-managed systems: add / remove / rename, and per-system `dol` / `roms` /
  `meta` / `cover` / `screenshots` / `logos` / `titles` paths via `BrowseDevice`, plus the
  `effect` and built-in/custom `icon` cycles (`meta` is the per-ROM sidecar-XML
  folder — see [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md) §2);
- "Auto-detect Emulators" → re-run `GenerateDefaults()`;
- banner-cache controls: path, "Cache ROM banners" toggle (`Settings.CacheRomBNRFiles`),
  and "Clear ROM banner cache" (see [ROM_BANNER_CACHE.md](ROM_BANNER_CACHE.md)).

Every change rewrites `roms.xml` via `RomConfig.Save()`, so hand-authored XML comments
are **not** preserved. The config path is fixed at `{ConfigPath}roms.xml` (no
`CSettings` field); the banner-cache path is `Settings.RomBNRCachePath`, edited here
(it was removed from `CustomPathsSM`).

---

## 7. Startup load

`source/StartUpProcess.cpp`, right after the cached-titles load:

```cpp
char romsXmlPath[300];
snprintf(romsXmlPath, sizeof(romsXmlPath), "%sroms.xml", Settings.ConfigPath);
ClearRomArtCache();
if (RomConfig.Load(romsXmlPath)) { /* done */ }
else { if (RomConfig.GenerateDefaults()) RomConfig.Save(); }  // first-run auto-detect
```

`ConfigPath` is `{BootDevice}/apps/usbloader_gx/`. `Load()` sets the config path even
when the file is absent, so the following `Save()` targets `roms.xml`. A failed scan
is harmless — `RomConfig` stays empty, no ROMs are listed, and the app still boots.

---

## 8. On-device troubleshooting

Enable file logging (`DEBUG_TO_FILE`, see [../wii/DEBUGGING.md](../wii/DEBUGGING.md))
and read `sd:/debug.txt`. The launcher logs at three stages (rare/one-shot only — no
hot-loop logging):

**Config parse — `CRomConfig::Load`**

| Message | Meaning |
|---|---|
| `could not open/parse '<path>'` | missing / invalid XML (first run → `GenerateDefaults`) |
| `parsed N system(s) from '<path>'` | how many `<System>` entries were read |

**List build — `RomList::LoadROMList`**

| Message | Meaning |
|---|---|
| `N system(s) configured` | did the config survive into the list build |
| `[name] could not open dir '<path>'` | ROM folder missing / wrong device |
| `[name] found N ROM(s)` | per-system count (0 = dir opens but nothing matched `isRomFile`) |
| `N ROM(s) total` | final count |

**Launch — `BootROM`**

| Message | Meaning |
|---|---|
| `no emulator configured for '<path>'` | the ROM's system had no matching entry |
| `failed to load emulator DOL '<dol>'` | the emulator `.dol` couldn't be loaded |
| `DOL buffer %08x..%08x … boot window … overlap=YES/no` | big-library diagnostic — did the DOL buffer land in the `0x92000000..0x93300000` boot window (§5) |
| `'<dol>' dir='<dir>' file='<file>'` | the actual argv handed to the emulator |

**Triage.** No ROMs at all → config parse (`could not open/parse`, `parsed 0`) or
list build (`could not open dir`, `found 0` = extension filter mismatch). ROMs listed
but won't launch → `no emulator configured` / `failed to load emulator DOL` pinpoint
the step; the argv line confirms what the emulator received. Emulator boots but shows
its own file browser → argv[1] device/path the emulator can't resolve (check the
`usbN:`→`usb:` normalization and that ROMs are on the first USB partition).

---

## 9. Code touch points

| File | Role |
|---|---|
| `settings/SettingsEnums.h` | `TYPE_GAME_ROM`, `MODE_ROMS`, `DISP_ROMS` |
| `settings/CRomConfig.{cpp,h}` | `roms.xml` store + `GenerateDefaults()` scanner; global `RomConfig` |
| `settings/CSettings.{cpp,h}` | `Settings.RomArchiveMode` (archive-view toggle); `Settings.RomGroupVariants` (variant-grouping toggle, §11) |
| `usbloader/RomList.{cpp,h}` | ROM `discHdr` singleton; `LoadROMList`, `isRomFile`; merged under `MODE_ROMS`; archive-mode display filter; `ArchiveBulk`; variant grouping + stats/active reconcile + `GetVariants`/`RomVariant` (§11) |
| `usbloader/RomID.{cpp,h}` | game IDs + sidecars; `ResolveRomGameID` `archived`/`active` out-params; `RomSetArchived` + `RomSetActiveVariant` writers |
| `settings/RomTitlesCache.{cpp,h}` | title cache; `Archived` field (v3) + `Active` field (v4); `SetArchived`/`FlipArchived` + `SetActiveSwitch`/`FlipActive` fast-path flips; `Commit` |
| `homebrewboot/BootROM.{cpp,h}` | argv launch + device normalization + MEM2-safe ordering |
| `menu/GameBrowseMenu.cpp/hpp` | `OpenClickedGame` routing; 5th picker option; `DISP_ROMS` + icon on `homeBtn`; region-label suppression |
| `prompts/GameWindow.cpp` | `BootGame()` ROM short-circuit (the one launch chokepoint); `PropagateRomPlayCount` shares the play count across variants (§11) |
| `prompts/BannerWindow.cpp` | ROM detail banner; the per-game Settings menu (Archive/Un-archive + Switch Version §11); version list; favourite-rank propagation across variants |
| `prompts/CheckboxPrompt.hpp` | `ShowSelectGames` macro extended with a 5th checkbox |
| `themes/filelist.h` | `menu_button_rom(.png/_over.png)` registration |
| `settings/menus/RomSettingsMenu.{cpp,hpp}` | the `roms.xml` editor + banner-cache controls + "Show Archived Games" + "Group Regional Variants" (§11) toggles + bulk archive actions |
| `StartUpProcess.cpp` | startup `RomConfig.Load` + first-run `GenerateDefaults`+`Save` |
| `usbloader/GetMissingGameFiles.cpp` | skip `TYPE_GAME_ROM` so synthetic IDs aren't queued for GameTDB downloads (see [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md)) |

---

## 10. Archiving ROMs

Archiving lets the user hide a ROM from the normal library **without uninstalling it** —
the file stays exactly where it is; only the display list is filtered.

**UX.** On a ROM's detail banner (`BannerWindow`), the per-game **Settings** button —
hidden for ROMs originally — is now shown (same unlock gate as Wii/GC games) and opens a
small ROM menu whose single action is **Archive** (or **Un-archive** when the game is
already archived). A global **Show Archived Games** toggle lives in ROM Settings
(`Settings.RomArchiveMode`, default OFF): normal mode lists only non-archived ROMs,
archive mode lists only archived ones. Because the displayed set is filtered by mode, a
game on screen is archived **iff** the mode is ON — so the per-game action simply flips
to the opposite of the current mode.

ROM Settings also offers four **bulk** actions (`RomList::ArchiveBulk`), each behind a
confirm prompt and reporting how many games changed: **Archive All** / **Un-archive
All**, and — keyed off the favorite star rank (`GameStatistics`) — **Archive Non-rated**
(archive every game with no star rating) / **Un-archive Rated** (un-archive every game
that has one). The two "rated" variants only touch games in their target direction
(Non-rated never un-archives a rated game, and vice-versa), so they compose into a
"keep only my rated games visible" workflow.

**Two-tier state (durable + fast).** Archived state is stored in two places with clear
roles — see [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md) §2 (sidecar `<archived>`)
and §3 (cache `archived` field):

1. **Durable source of truth** — an `<archived>` element on the sidecar's `<game>` node
   (`RomSetArchived`). It survives a title-cache clear (a cold rebuild re-reads it) and
   never moves or renames the ROM. Additive only: it does not touch the CRC/id or the
   ArtFetcher-mirrored fields.
2. **Fast path** — an `int Archived` field in `RomCacheEntry`, so warm boots know the
   flag without re-parsing sidecars (bumped the cache to v3).

**Scan filter (`RomList::LoadROMList`).** Every ROM on disk is still `readdir`-scanned
and recorded in the cache (archived or not); only entries whose archived state matches
`Settings.RomArchiveMode` are appended to the display `HeaderList` and registered into
`GameTitles`. Archived ROMs are **not** moved, so `readdir` sees them in either mode.

**Per-game toggle** (in `BannerWindow`) flips the flag in both places, then refreshes —
no cache invalidation / re-resolve: (1) `RomSetArchived(path, newState)` updates the
durable sidecar; (2) `CRomTitlesCache::SetArchived(path, newState)` flips the one cache
record so the next scan is a pure cache hit; (3) `RomList::Instance()->clear()` so the
next browse rebuilds the filtered list and the game leaves (or enters) the current mode.
The banner returns `1`, so `GameBrowseMenu::OpenClickedGame` refilters + reloads the
browser.

**Accepted limitations.** Archived ROMs remain in their original folders; archive mode
still `readdir`s all folders and filters the display — files are never moved. An in-place
ROM replacement keeping the same filename is not re-resolved until a cache clear (the
existing same-name blind spot — see [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md)
§3; archiving does not change it).

---

## 11. Regional-variant grouping

Libraries often hold several regional dumps of one game (`Zelda (USA).sfc`,
`Zelda (Europe).sfc`, `Zelda (Germany).sfc`). Grouping collapses them to **one entry**
in the grid/list/channel views while keeping every version installed and playable: the
detail banner reveals the versions and lets the user switch which one launches.
Favourite rating, play count and archiving are **shared** across a game's variants.

Controlled by **`Settings.RomGroupVariants`** (ROM Settings → "Group Regional Variants",
**default ON**). OFF restores the flat, one-entry-per-file view — the escape hatch when
the title heuristic mis-groups something.

### Grouping is recomputed in memory every scan (no persisted membership)

`RomList::LoadROMList` buckets the scanned ROMs by **`(system index, normalized EN
title)`**. `RomNormalizeTitle` (in `RomID`) strips the first No-Intro-style ` (…)` /
` […]` tag group and trailing space, so region/language tags fall away and the variants
land in one bucket. Buckets of 2+ are groups; lone games are shown unchanged (never
hidden, never renamed). Membership is **not** stored anywhere — recomputing it each scan
is O(N) over titles already in memory (sub-millisecond for hundreds; see the cost
analysis in the design discussion) and can never go stale when a variant is added or
removed. The only persisted per-variant fact is **which one is active** (below).

**One set of normalization rules, two call sites.** `RomNormalizeTitle` is applied both
when the loader writes a ROM's minimal sidecar (the stored `<title>` is normalized, so it
matches ArtFetcher's already-clean `<title>`) and again at scan time as the **canonical,
self-healing group key**. Doing it at the scan as well is deliberate, not redundant: the
loader never rewrites an existing sidecar, so a title normalized only at generation would
never back-fill the sidecars you already have — and normalizing an already-clean title is
a no-op, so mixed/old/hand-authored sidecars still bucket correctly. The cost is one
string-strip per ROM, dwarfed by the group-map build that is per-scan regardless.

The cost is that grouping is a **title heuristic**: a game whose real title contains
parentheses, or variants named inconsistently, can mis-group. Nothing is lost (the
hidden variant is still reachable from the banner's version list), and the global toggle
is the fallback.

### The active variant (durable) + `hidden` (derived)

Exactly one variant per group is **active** (shown); the rest are **hidden** from the
display list. "Active" is the one user-facing choice, so it is the only thing persisted:

- **Durable** — an `<activevariant>` element on the sidecar's `<game>` node
  (`RomSetActiveVariant`), additive exactly like `<archived>` — it does not touch the
  CRC/id or any ArtFetcher-mirrored field. See
  [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md) §2.
- **Fast path** — an `Active` field in `RomCacheEntry` (cache bumped to **v4**) so a warm
  boot knows each variant's flag without opening a sidecar. `hidden` itself is **not**
  cached: it depends on group membership (which other files exist), so it is derived each
  scan as `group size > 1 && !active`. See [ROM_IDS_AND_METADATA.md](ROM_IDS_AND_METADATA.md) §3.

**Active-flag reconcile (in the scan, self-healing).** For each group the scan counts the
active members: exactly one → no-op; otherwise it picks one deterministically (region
preference `Germany > Europe > World > USA > Japan`, then filename — stable across boots)
and writes the durable `<activevariant>` flags, **only where a flag actually flips**. This
folds in two cases for free: first-time grouping (zero active → pick one) and a deleted
active variant (zero active → promote a survivor). There is **no separate "de-duplicate"
action** — grouping and active-selection happen inside the ordinary scan.

### Shared stats: sync across each variant's own id (no group id)

Favourite rank and play count key off `header->id`, and each variant has a distinct
content-CRC id — so the stats are kept **in sync across the group's ids** rather than
moved under a synthetic group id. This keeps every value under the variant's real id, so
a group that shrinks to one leaves valid stats on the survivor.

- **On change** — the favourite-star handler (`BannerWindow`) and the ROM play-count bump
  (`GameWindow::BootGame`, the ROM short-circuit, via `PropagateRomPlayCount`) write the
  active variant's id, then copy the value to every member id.
- **At scan** — `LoadROMList` pulls every member up to the group **max** rank and **max**
  play count. **Max, not sum**: it is idempotent, so reconciling on every browse is safe
  and a newly added (0/0) variant inherits the group's stats. `GameStatistics.Save()` is
  guarded — a settled, in-sync library never rewrites the stats file on a plain browse.
- **Accepted edge:** a *lowered* value can be resurrected if a member missed the
  propagation (its file was offline at change-time) and the next scan pulls the group back
  up to its max. Max is the safe direction (never silently drops a rating); not worth
  last-write-wins timestamps.

**Archiving** is shared the same way: archiving a grouped game flips `<archived>` (and the
cache flag) on **every** variant, so a later version switch can't resurrect it (§10).

### UI (`BannerWindow`)

`RomList::GetVariants(header)` returns the group's `RomVariant` list (path, id, archived,
region label) for the shown active header, or NULL when not grouped. The detail banner
then moves the **Play Count** to the left and lists the **version labels** right-aligned,
the active one highlighted (blue, larger). The per-game **Settings** button opens a 3-way
prompt — **Switch Version** (advances the active flag to the next variant, writing the two
`<activevariant>` sidecars + the cache via `SetActiveSwitch`, then reloads), **Archive /
Un-archive** (whole group), **Cancel** — while a single-version ROM keeps the plain
archive prompt from §10.
