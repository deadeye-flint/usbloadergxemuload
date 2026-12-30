# Debugging the ROM launcher

How to get log output when testing on a real Wii, and what the ROM launcher
logs at each stage.

## How logging works

All debug output in USB Loader GX goes through `gprintf()` (`source/gecko.c`).
It has two possible sinks, selected at compile time:

- **USB Gecko (default):** output is sent over a USB Gecko hardware debug adapter
  in the Wii's memory-card slot. If no Gecko is attached, `gprintf()` returns
  immediately and **nothing is recorded**.
- **File (`DEBUG_TO_FILE`):** when the `#define DEBUG_TO_FILE` at the top of
  `source/gecko.c` is enabled, every `gprintf()` call instead *appends* to
  **`sd:/debug.txt`** on the SD card. This needs no extra hardware and is the
  easiest way to debug on-device.

Note: the Makefile builds with `-DNDEBUG`, but that does **not** silence
`gprintf()`. Only defining `NO_DEBUG` (see `source/gecko.h`) compiles the calls
out entirely, and the Makefile does not do that — so the calls are always present
and just need a sink.

## Enabling file logging

In `source/gecko.c`, line ~8:

```c
#define DEBUG_TO_FILE
```

(Shipped commented out: `// #define DEBUG_TO_FILE`.)

Rebuild, run on the Wii, then pull the SD card and read `sd:/debug.txt` on your PC.

### Caveats

- The file is opened in **append** mode, so it accumulates across boots. Delete
  `sd:/debug.txt` between test runs to keep each run's log separate.
- It does `fopen`/`fwrite`/`fclose` on *every* `gprintf()` call — slow, fine for
  debugging, **not** for a release build.
- Messages emitted before the SD card is mounted are lost. The ROM-launcher logs
  all happen after mount, so they are captured.
- **Revert both `DEBUG_TO_FILE` and the verbose ROM logging before any release build.**

## What the ROM launcher logs

With file logging on, a session produces this trace (in order):

### 1. Config parsing — `source/settings/CRomConfig.cpp` (`CRomConfig::Load`)

| Message | Meaning |
|---------|---------|
| `CRomConfig::Load: opening '<path>'` | the exact `roms.xml` path attempted |
| `CRomConfig::Load: could not open/parse '<path>'` | file missing / not valid XML (first run then triggers `GenerateDefaults`) |
| `CRomConfig::Load: parsed N system(s) from '<path>'` | how many `[sections]` were read |
| `CRomConfig::Load:   [name] dol='...' roms='...'` | one line per parsed system — confirms parser saw what you expect |

### 2. List building — `source/usbloader/RomList.cpp` (`LoadROMList`)

| Message | Meaning |
|---------|---------|
| `LoadROMList: N system(s) configured` | did the config survive into the list build |
| `LoadROMList: system N skipped (no roms path)` | a section had no `roms=` entry |
| `LoadROMList: [name] could not open dir '<path>'` | the ROM folder doesn't exist / wrong device |
| `LoadROMList: [name] found N ROM(s) in '<path>'` | per-system count (0 = dir opens but no files matched the extension filter) |
| `LoadROMList: N ROM(s) total` | final count across all systems |

### 2b. Channel-icon composition — `source/banner/OpeningBNR.cpp` (`CreateROMIcon`)

Emitted once per ROM when its animated channel icon is composed for the banner-grid
view (and the first time it scrolls into range). Shows the exact file chosen for each
of the five icon layers, so a stray/unexpected picture (e.g. a "homebrew" image) can
be traced to the precise folder and layer feeding it. One block per ROM:

```
ROMIcon[<romname>] sys=<system> bnr=<rom_banner*.bnr>
    screenshot: <path>  | (default channel_rom_default_screen.png)
    title     : <path>  | (preview reused) | (default channel_rom_default_screen.png)
    logo      : <path>  | (text game name)
    console   : <system 'icon': built-in id or custom PNG path> | (text console name)
```

| Layer | Folder it reads (`RomArtPaths.cpp`) |
|-------|-------------------------------------|
| screenshot | `…/screenshots/<romname>.png` |
| title | `…/titles/<romname>.png` (sibling of the cover folder) |
| logo | `…/logos/<romname>.png` (sibling of the cover folder) |
| console | the system's `icon` (per-system, not per-ROM): built-in `icon_system/<id>.png` or a custom PNG path |

Each layer reads exactly one folder (no `RomImageType` cross-folder cascade — that
setting was removed). A path printed for a layer means a real file was found and
drawn; a `(…)` note means it fell back. Whichever layer prints the offending path
owns the picture you see.

> **Temporary:** this block (and the capture plumbing in `CreateROMIcon` /
> `LoadRomArtPng`) is a diagnostic — remove it once the stray-artwork question is
> settled.

### 3. Launch — `source/homebrewboot/BootROM.cpp`

| Message | Meaning |
|---------|---------|
| `BootROM: no emulator configured for '<path>'` | ROM's system had no matching emulator entry |
| `BootROM: failed to load emulator DOL '<dol>'` | the emulator `.dol` couldn't be loaded |
| `BootROM: '<dol>' dir='<dir>' file='<file>'` | the actual argv passed to the emulator (argv[1]=dir, argv[2]=file) |

## Diagnosing common failures

This chain covers the usual "it doesn't work" cases end to end:

- **No ROMs appear at all** → check stage 1/2. Wrong path → `could not open`;
  config read but empty → `parsed 0 system(s)`; folder missing → `could not open dir`;
  folder found but empty list → `found 0 ROM(s)` (extension filter mismatch — see
  `RomList::isRomFile()` in `RomList.cpp`).
- **ROMs appear but won't launch** → check stage 3. `no emulator configured` or
  `failed to load emulator DOL` pinpoint the broken step; the argv line confirms
  what was handed to the emulator.
