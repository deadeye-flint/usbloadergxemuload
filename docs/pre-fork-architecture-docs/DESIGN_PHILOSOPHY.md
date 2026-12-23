# Design Philosophy & Review Checklist

Distilled from the baseline (`enhanced` @ `e25c4f35`). Use this to judge whether the
`emulator-support` ROM-launcher code follows the original design, or fights it.

## The recurring principles

1. **One descriptor to rule them all.** Everything launchable is a `struct discHdr` with a
   `type`. The browser, filters, covers, settings, stats, and booter all speak `discHdr*`. New
   capabilities are expressed as *new `type` values + new source + new boot backend*, not as a
   parallel data model bolted onto the UI.

2. **Sources are self-owned modules exposed as `vector<discHdr>`.** WBFS is the exception
   (`GameList` owns it); every other source (`GCGames`, `Channels`) is a singleton that owns its
   own header vector, populates it lazily, and hands back references. `GameList` only *borrows*
   pointers. Lifetime: the source's vector must outlive the browser.

3. **One dispatch table per concern, extended by one branch.** There is exactly one place that
   knows all sources (`GameList::GetGameListHeaders`), one that dispatches boot by type
   (`GameBooter::BootGame`), one that resolves covers (`LoadCoverImage`). The idiomatic extension
   is to *add a branch to the existing switch/if-ladder*, not to scatter type checks across the
   codebase or duplicate the funnel.

4. **Enums, not magic numbers; `_MAX` sentinels for cycling.** All modes/types/choices live in
   `SettingsEnums.h`. `MODE_*` is a bitmask; `TYPE_*` is per-record; `DISP_*` is the display
   filter — keep them distinct.

5. **Config is forgiving plain text under `ConfigPath`.** `key = value`, `#` comments,
   reset-to-default-then-overlay, unknown keys ignored. List-shaped data gets its own loader
   class (like `CGameSettings`), flat tunables go on `Settings`.

6. **The GUI thread is sacred.** Mutate the element tree only inside `HaltGui()`…`ResumeGui()`
   (or `LOCK`). Long work goes on helper threads. The launch funnel's freeze/unfreeze
   (`SetState(STATE_DISABLED)`, `SetAllowDim`, `wiilight`, `rockout`, `WDVD_StopMotor`) is
   boilerplate to preserve, not reinvent.

7. **Assets by name through `Resources`/themes; user content by path.** Built-in art is a
   themeable name in `filelist.h`. Only user-supplied, ID-keyed content (covers) builds
   filesystem paths — and only in `LoadCoverImage`.

8. **Reuse the homebrew boot path for external executables.** `BootHomebrew` +
   `AddBootArgument` + `RunAppbooter` is the sanctioned DOL/ELF + HBC-argv mechanism. Launching
   an emulator should go through it, not a bespoke loader.

9. **House style.** License header on every file; `PascalCase` methods; `fooBtn`/`fooBtnImg`/
   `fooBtnTT` widget triads; `INHERIT` (-1) for "fall back to global"; `int`(<0=err)/`bool`
   returns, no exceptions for flow; `gprintf` logging; `tr()` for user-visible strings.

## Review checklist for the ROM launcher

### Data model
- [ ] Is there a single new `TYPE_GAME_ROM` in `SettingsEnums.h`, and is it used consistently as
      `discHdr::type` for every ROM record?
- [ ] Is `MODE_ROMS` a distinct, non-overlapping bit in the `MODE_*` mask? Is `DISP_ROMS`
      distinct in `DISP_*`? (They must not collide with existing values — check the hex.)
- [ ] Do ROM `discHdr`s set a **stable, collision-resistant `id`**? (It keys covers, settings,
      stats, titles, categories — a bad ID silently cross-contaminates those subsystems.)
- [ ] Is `path`/filename stored where launch can recover it (on the `discHdr`, or via a parallel
      path list like `GCGames::PathList`)?

### Source module
- [ ] Is the ROM source a self-owned module that owns its `vector<discHdr>` and exposes a lazy
      `GetHeaders()`-style accessor, mirroring `GCGames`/`Channels`? (Or is it instead jammed
      into `GameList`'s owned `FullGameList`, which is reserved for WBFS?)
- [ ] Is it wired into `GameList::GetGameListHeaders` as **one** `if (LoaderMode & MODE_ROMS)`
      branch appending pointers — not special-cased elsewhere?
- [ ] Does the source's backing vector outlive the browser (lifetime/ownership correct)?
- [ ] Does it degrade gracefully through `InternalFilterList` (which runs on all headers)? ROMs
      have no GameTDB/category data — confirm they aren't accidentally filtered out.

### Config
- [ ] Does `roms.conf` follow the plain-text, `#`-comment, unknown-key-tolerant idiom, and live
      under `ConfigPath`?
- [ ] Is it loaded in the `StartUpProcess::Execute` config block (`:361-367`) with matching
      done/failed `gprintf` logging — before the first menu draws?
- [ ] Is list-shaped data in its own loader class rather than piled onto `CSettings`?

### Browser / UI
- [ ] If there's a new toolbar control, does it follow the `fooBtn`/`fooBtnImg`/`fooBtnTT`
      triad, get allocated/freed in the same places as siblings, and use `tr()` + themeable
      named assets?
- [ ] Does toggling the ROM source go through `gameList.FilterList()` + `ReloadBrowser()` like
      every other source toggle?

### Launch
- [ ] Does a ROM click reuse the `OpenClickedGame` funnel (freeze/unfreeze boilerplate intact),
      rather than a side path?
- [ ] Is ROM boot an **early-return backend** in `GameBooter::BootGame` (like the GC early-return
      at `:293`), so it doesn't fall through the Wii-image settings resolution that's meaningless
      for an emulator?
- [ ] Does it launch via `AddBootArgument` + `BootHomebrew`/`RunAppbooter` (argv[1]=ROM dir,
      argv[2]=ROM file, per project convention), not a custom loader?
- [ ] Are devices/IOS handled the same way the homebrew path expects (the reuse should give this
      for free — verify nothing is bypassed)?

### Covers & art
- [ ] Is ROM cover lookup hooked into `LoadCoverImage`, branching on `type == TYPE_GAME_ROM`
      before the ID-path logic, rather than a separate loader?
- [ ] Does the fallback use a `Resources`/themeable built-in (like `nocover.png`) rather than a
      hardcoded path?

### House style
- [ ] License header on every new file?
- [ ] `int`/`bool` status returns, `gprintf` logging, no exceptions-for-flow?
- [ ] Naming and file placement consistent with the subsystem each file lives in?

## Smells that indicate fighting the architecture

- A parallel "ROM list" data structure the browser reads directly instead of `discHdr` via
  `gameList`.
- `type == TYPE_GAME_ROM` checks sprinkled across many files instead of concentrated at the
  three dispatch points (list assembly, boot, cover).
- A bespoke executable loader duplicating `BootHomebrew`/`RunAppbooter`.
- ROM launch skipping the `OpenClickedGame` freeze/unfreeze bookkeeping.
- ROM settings added as flat members of `CSettings` when they're really a per-ROM/per-system
  *list*.
- Hardcoded asset paths instead of themeable `Resources` names.
- Reusing an existing `MODE_`/`DISP_`/`TYPE_` value for ROMs (collision) instead of allocating a
  new one.
</content>
