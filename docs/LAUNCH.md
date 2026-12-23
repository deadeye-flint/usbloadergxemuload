# DOL launching and argv passing

## How homebrew launching works

`source/homebrewboot/BootHomebrew.cpp` owns the whole launch path.

### Memory layout
| Address       | Contents                                  |
|---------------|-------------------------------------------|
| `0x92000000`  | DOL/ELF image (`EXECUTE_ADDR`)            |
| `0x93000000`  | app_booter stub (`BOOTER_ADDR`)           |
| `0x93200000`  | HBC `__argv` struct + string buffer       |

### Key functions

```cpp
// Load a DOL from disk, add its path as argv[0], boot it
int BootHomebrew(const char *filepath);

// Boot whatever is already in homebrewbuffer (loaded via CopyHomebrewMemory)
int BootHomebrewFromMem();

// Add a string argument to the pending argv list
void AddBootArgument(const char *argv);
void AddBootArgument(const char *argv, unsigned int size);

// Reset homebrewbuffer and argument list
void FreeHomebrewBuffer();

// Copy a chunk of a DOL into homebrewbuffer at offset pos
int CopyHomebrewMemory(u8 *temp, u32 pos, u32 len);
```

### HBC argv protocol (`struct __argv`)
The app_booter stub passes a pointer to `0x93200000` to the launched app. The
launched app (emulator) reads argv from there using the standard `__argv` struct
from libogc. `argvMagic` must equal `ARGV_MAGIC`. The struct is:

```c
struct __argv {
    u32    argvMagic;
    char  *commandLine;   // points into same allocation, null-separated strings
    int    length;        // total byte length of commandLine
    int    argc;
    char **argv;          // array of pointers into commandLine
    char **endARGV;
};
```

argv[0] is conventionally the DOL path; argv[1] onward are extra args.

## Launching a ROM via an emulator

The correct pattern (taken from HomebrewBrowser) is:

```cpp
u8 *buffer = NULL;
u32 filesize = 0;
LoadFileToMem(emulator_dol_path, &buffer, &filesize);

FreeHomebrewBuffer();
CopyHomebrewMemory(buffer, 0, filesize);
free(buffer);

AddBootArgument(emulator_dol_path);  // argv[0] — DOL path
// emulator-specific args follow (see "GX emulator argv conventions" below)

BootHomebrewFromMem();
```

Do **not** use `BootHomebrew(path)` for ROM launching — it only passes argv[0]
and there is no way to inject argv[1] from outside.

## GX emulator argv conventions

All four GX-family emulators (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX)
use the **same two-argument protocol**. The WiiFlow plugin `.ini` files for all
four are also identical in structure.

### argv layout (all GX emulators)

| argv index | Content | Example |
|------------|---------|---------|
| argv[0] | DOL path (set by the boot mechanism) | `sd:/apps/snes9xgx/boot.dol` |
| argv[1] | ROM **directory**, no trailing slash | `sd:/roms/snes` |
| argv[2] | ROM **filename** with extension | `Super Game.sfc` |

Both argv[1] and argv[2] must be present. The ROM can be uncompressed, `.zip`,
or `.7z` (first file inside is loaded). A partial filename matches the first
file containing it.

```cpp
AddBootArgument(emulator_dol_path);   // argv[0]
AddBootArgument(rom_dir);             // argv[1]  "sd:/roms/snes"
AddBootArgument(rom_filename);        // argv[2]  "Super Game.sfc"
```

WiiFlow plugin `.ini` equivalent (same split, `|` as separator):
```
dolFile=apps/snes9xgx/boot.dol
arguments={device}:/{path}|{name}
```

### Per-emulator details

| Emulator | App folder | ROM extensions |
|----------|-----------|----------------|
| Snes9x GX | `apps/snes9xgx/` | `.sfc`, `.smc`, `.swc`, `.fig`, `.bs`, `.zip`, `.7z` |
| FCE Ultra GX | `apps/fceugx/` | `.nes`, `.fds`, `.unf`, `.unif`, `.nez`, `.zip`, `.7z` |
| VBA GX | `apps/vbagx/` | `.gba`, `.gb`, `.gbc`, `.sgb`, `.zip`, `.7z` |
| Genesis Plus GX | `apps/genplus/` | `.md`, `.gen`, `.smd`, `.sg`, `.sms`, `.gg`, `.zip`, `.7z` |

Genesis Plus GX arg support was added in v1.7.5 ("Added game auto-load support
through DOL args, compatible with WiiFlow plugin arguments"). The source reference
is `gcwii/main.c` in ekeeke's repository: argv[1] = directory, argv[2] = filename
— identical to the other three emulators.

### Behaviour when autobooted (all three)

- The in-game menu shows **Exit** (returns to the loader) instead of **Main Menu**.
- `Load Device` **and** `Save Device` are set to the drive in argv[1] and saved to `settings.xml`.
- If the ROM cannot be loaded, the emulator opens normally with its file browser.

#### Why `saveDevice` always follows the ROM drive (and why we can't change it)

This is emulator-side and intentional, not a loader bug. Traced in the GX
sources (`fceugx/source/fceugx.cpp`, `snes9xgx/source/snes9xgx.cpp`): when
`argc > 2`, the autoboot block runs

```c
LoadPrefs();                                   // loads the existing settings.xml
if      (strncmp(argv[1], "sd",  2) == 0) { saveDevice = loadDevice = DEVICE_SD;  }
else if (strncmp(argv[1], "usb", 3) == 0) { saveDevice = loadDevice = DEVICE_USB; }
SavePrefs();                                   // writes it straight back
AutoloadGame(argv[1], argv[2]);
```

So on every ROM launch the emulator **welds save-device to load-device** (the
ROM's drive) and persists it. ROMs on USB ⇒ `saveDevice = 2` (USB), even if the
user wanted saves on SD. The GX emulators simply don't support a split
USB-load / SD-save when a frontend autoboots them.

There is **no loader-side workaround**: `AutoloadGame` → `StripDevice` returns
`nullptr` for any device-less path (which blanks `loadFolder`), so a device
prefix is mandatory for autoload — and the only Wii prefixes (`sd:`/`usb:`) are
exactly what the `strncmp` override catches. Any argv[1] that successfully
autoloads necessarily triggers the overwrite. Post-launch rewriting the file is
also pointless: the save device is chosen in memory *before* the game runs, so
that session's autosave/SRAM already goes to the ROM drive, and the next launch
overwrites the file again.

**Consequence / accepted trade-off:** `saveDevice` is therefore *stable* at the
ROM drive, not flip-flopping. Our artwork lookup (`source/settings/RomArtPaths.cpp`,
which reads `saveDevice` to resolve `covers/ screenshots/ artwork/`) correctly
follows it to where the emulator actually stored the art. The project accepts
that ROMs, saves, and emulator art all live together on one drive (USB). Pinning
art elsewhere via `roms.conf art_path` would point at empty folders, since the
emulator writes art to the save device. See the memory note
`emulator-savedevice-override` for the full trace.

## Path splitting helper

Because GX emulators want directory and filename as separate args, `BootROM` will
need to split `header->path`:

```cpp
// Given: "sd:/roms/snes/Super Game.sfc"
// Produce dir = "sd:/roms/snes"  filename = "Super Game.sfc"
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
```

## Device-name normalization (important gotcha)

USB Loader GX mounts USB partitions as `usb1:`, `usb2:`, … (partition-numbered),
but the GX-family emulators mount the **first** USB partition simply as `usb:`.
If argv[1] is passed through unchanged as `usb1:/roms/snes`, the emulator cannot
resolve the device and silently drops to its own file browser instead of
auto-loading the ROM (the same "ROM cannot be loaded" fallback described above —
the emulator boots fine, it just doesn't start the game).

`BootROM` therefore strips the trailing partition digits from the device token of
argv[1] before launching:

```
usb1:/roms/snes_select  ->  usb:/roms/snes_select   (passed to emulator)
sd:/roms/snes           ->  sd:/roms/snes            (unchanged)
```

```cpp
// After splitting, normalize "usbN:" -> "usb:" in the directory arg.
char *colon = strchr(dir, ':');
if (colon && colon > dir) {
    char *digit = colon;
    while (digit > dir && digit[-1] >= '0' && digit[-1] <= '9')
        --digit;
    if (digit < colon) // trailing digits before the colon
        memmove(digit, colon, strlen(colon) + 1);
}
```

Caveats:
- Assumes the ROMs live on the **first** USB partition (the common case). If they
  are on a later partition, the emulator's `usb:` will not point there.
- The directory USB Loader GX stores in `roms.conf` must stay partition-numbered
  (`usb1:/…`) so the loader's own `opendir()` can enumerate the ROMs; only the
  copy handed to the emulator is normalized.

## IOS reload

`RunAppbooter()` reloads IOS 58 before handing off (or falls back to
`Settings.EntryIOS`). For emulators that need a specific IOS (e.g. IOS 58 for
USB access), this is usually fine. If a GX emulator needs a different IOS, an
explicit `IosLoader::ReloadIosSafe(ios_num)` call before `BootHomebrewFromMem()`
would be needed.

## Existing homebrew browser launch flow (reference)

`HomebrewBrowser.cpp:334-354`:
1. Calls `LoadFileToMem(path, &buffer, &filesize)`.
2. Calls `CopyHomebrewMemory(buffer, 0, filesize)`.
3. Calls `AddBootArgument(path)` (argv[0]).
4. Iterates `MetaXML.GetArguments()` and calls `AddBootArgument()` for each.
5. Calls `BootHomebrewFromMem()`.

The ROM launcher will follow the same pattern with `rom_path` as the extra arg.
