# Wii memory map, DOL boot & the HBC argv protocol (general reference)

Reusable notes on Wii memory, how USB Loader GX boots another DOL/ELF, and the
Homebrew Channel argument protocol. Applies to any homebrew-launch work. For the
ROM launcher's specific use (launching GX emulators), see
[../features/ROM_LAUNCHER.md](../features/ROM_LAUNCHER.md).

---

## 1. Hardware & memory

- Broadway PPC @ 729 MHz, Hollywood GPU.
- **MEM1 = 24 MB**, **MEM2 = 64 MB**. No hardware H.264/MPEG-4 decoder (relevant to
  video; see [../ideas/VIDEO_PREVIEWS.md](../ideas/VIDEO_PREVIEWS.md)).

### The MEM2 general-purpose heap

USB Loader GX runs its general allocator (`CMEM2Alloc`, `source/memory/mem2.*`) in
MEM2. With `MEM2_init(48)` the heap spans roughly **`0x90200000 .. 0x93300000`**.
Banner/cover textures, decoded PNGs, etc. are allocated here. `MEM2_freesize()`
reports the current free bytes.

---

## 2. DOL boot memory layout

`source/homebrewboot/BootHomebrew.cpp` boots a DOL/ELF by copying it to fixed
physical addresses and jumping to an app-booter stub:

| Address | Contents | Symbol |
|---|---|---|
| `0x92000000` | the DOL/ELF image | `EXECUTE_ADDR` |
| `0x93000000` | app_booter stub | `BOOTER_ADDR` |
| `0x93200000` | HBC `__argv` struct + string buffer | — |

**⚠ These addresses sit *inside* the live MEM2 heap** (`0x90200000..0x93300000`
above). This is the single most important boot trap — see §4.

---

## 3. The HBC `__argv` protocol

The app-booter passes a pointer to `0x93200000` to the launched program, which reads
it as libogc's standard `__argv`:

```c
struct __argv {
    u32    argvMagic;     // must equal ARGV_MAGIC
    char  *commandLine;   // null-separated strings in the same allocation
    int    length;        // total byte length of commandLine
    int    argc;
    char **argv;          // pointers into commandLine
    char **endARGV;
};
```

- `argv[0]` is conventionally the DOL path; `argv[1..]` are extra arguments.
- Build it with the loader's helpers:

```cpp
int  BootHomebrew(const char *filepath);   // load DOL + set argv[0] + boot (argv[0] ONLY)
int  BootHomebrewFromMem();                // boot whatever is already in the buffer
void AddBootArgument(const char *arg);     // append one argv string
void FreeHomebrewBuffer();                 // reset buffer + argv list
int  CopyHomebrewMemory(u8 *src, u32 pos, u32 len);  // copy DOL bytes into the buffer
// typical load: LoadFileToMem(path, &buf, &size)
```

**To pass argv[1]+ you must use the manual path** (`LoadFileToMem` +
`CopyHomebrewMemory` + `AddBootArgument ×n` + `BootHomebrewFromMem`).
`BootHomebrew(path)` only sets argv[0] and gives no way to inject further args.
The homebrew browser (`HomebrewBrowser.cpp`) is the reference: load → copy →
`AddBootArgument(path)` → one `AddBootArgument` per `meta.xml` argument → boot.

---

## 4. ⚠ The boot-memory-overwrite trap (and the invariant that avoids it)

Because the DOL copy target (`0x92000000`) is inside the live MEM2 heap, copying the
DOL **overwrites whatever the allocator currently has resident there** — including
its own `SBlock` allocation headers. That corrupts the free list. The crash is never
the copy itself; it's **whatever next walks the free list**: a `free()`, an
allocator call on another thread, or the `free()` storm during app teardown. The
faulting address looks like a wild pointer (often PPC code bytes), which misdirects
diagnosis toward whatever thread happened to be walking the list.

**Why some paths never crash:**
- The Wii/GC disc path loads via the apploader + booter at `0x93000000`, never writes
  into the MEM2 heap, and calls `AppCleanUp()` *before* any boot-memory writes.
- Plain homebrew survives the `0x92000000` copy only because the homebrew browser has
  no textures resident up there — that region happens to be free.

A frontend that **keeps a textured UI resident** (e.g. a game grid with banner
icons) and then copies a DOL over it will smash those allocations.

**The invariant that makes a DOL launch safe:**

> Do every heap operation (allocations, `free`s, full UI teardown) **before** the
> boot-memory overwrite, and ensure **nothing walks the MEM2 free list after** it.

Concretely: build argv (string work, no heap bearing) → `FreeHomebrewBuffer` +
`AddBootArgument` → **park any worker threads that allocate** (banner/cover decoders)
→ run the **full app teardown** (`ExitApp()`) on the still-intact heap →
`CopyHomebrewMemory` → `BootHomebrewFromMem`. Crucially, **do not `free(buffer)`
after the copy** — releasing it would walk the just-smashed list. The smashed UI
textures are simply abandoned; you are booting away and never touch them again. Any
teardown the boot path would normally do (e.g. a second `ExitApp`) is then a no-op.

(Residual: a post-copy IOS reload can allocate a little MEM2, but after teardown the
*low* heap has room, so it stays out of the smashed high region — the same assumption
stock homebrew boot relies on.)

---

## 5. IOS reload on launch

`RunAppbooter()` reloads **IOS 58** before handing off (falling back to
`Settings.EntryIOS`). IOS 58 provides USB 2.0 access, which is usually what a USB-
loading homebrew app needs. If a launched app requires a *different* IOS, call
`IosLoader::ReloadIosSafe(ios_num)` before `BootHomebrewFromMem()`.
