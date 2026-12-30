# Project brief: ROM launcher mode for USB Loader GX

## Background
I have a hacked Wii that boots straight into USB Loader GX, which is cloned in this repo. I have the GX family of emulators installed (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX, etc.). I want to launch specific emulated games directly from an icon in USB Loader GX, like channels or Wii games. They don't need to appear in the stock Wii Menu.

## Options considered and decision
1. Existing forwarder tools: rejected. Every game needs a WAD installed to NAND (clutter, brick risk), and the tooling is clunky without Windows.
2. A forwarder generator app (Android): rejected for now. The banner/animation editor is a lot of work and still produces NAND clutter.
3. **Modify USB Loader GX to add a ROM launcher mode: CHOSEN.**
4. A brand-new launcher: rejected. It would rebuild what GX already does well (theming, channels, discs, cIOS handling).

WiiFlow was already tried and rejected. I prefer GX's channel-like look.

## Planned design (to be validated against the real code)
- A new "ROMs" category in GX's existing grid/list views, with each ROM as an icon.
- A config file on SD/USB maps each system to an emulator DOL and a ROM folder, e.g. `snes` -> `sd:/apps/snes9xgx/boot.dol`, ROMs in `usb:/roms/snes/`. Adding an emulator means editing the file, with no rebuild.
- Launching reuses GX's existing homebrew DOL launch path and passes the ROM path as argv (Homebrew Channel-style argument block), after loading the IOS the emulator needs.
- Artwork: look for `<romname>.png` in a configurable folder, with a generic per-system icon as the fallback.
- Later extras: favorites, per-ROM emulator override, sorting by system.

## Key risk
The whole design depends on whether each GX emulator loads a ROM passed via argv, or ignores it and shows its file browser. This is not yet verified for any emulator. It must be tested before the UI work. If an emulator ignores argv, fallbacks are patching it to read argv or writing a small config file it picks up.

## Constraints
- Not on Windows. Check which of devkitPPC, libogc and make are installed before assuming anything. If a local toolchain is a problem, a GitHub Actions build workflow is an acceptable alternative.
- On a Pro plan, so keep token use efficient. Don't re-read the whole source repeatedly.
- Testing is on real hardware; Claude cannot test directly.

## Implementation phases

### Phase 1: analyze and document (no code changes)
Use plan mode. Explore the repo and write a concise `CLAUDE.md` (aim for 1-2 pages). Put deeper notes in `docs/*.md` and reference them from `CLAUDE.md`. Cover:
- Exact build instructions and current build state.
- Architecture map: which directories/files own which job.
- How homebrew/DOL launching works and how arguments are passed.
- How game lists, covers and the grid/list views are built and populated.
- How settings and config files are stored and loaded.
- Candidate hook points for a ROM category and for ROM launching.
- Code conventions to follow.

### Phase 2: argv test (outside the GX source)
In `tools/argv-test/`, write a small test DOL that mounts SD/USB, builds the HBC-style argument block, and boots a given emulator DOL with a given ROM path. User tests each emulator on hardware and reports: ROM loads / file browser appears / crash.

**Status — superseded/deferred.** The standalone argv-test DOL was not needed as a
gate: Phase 2 became "build setup" (CI fork + Actions) so implementation could be
tested incrementally on hardware. The argv contract itself was confirmed from the
emulator sources (see `docs/LAUNCH.md`). If an emulator ignores argv on real
hardware, the fix is contained to `BootROM.cpp`.

### Phase 3: implement
Config parser → argv launch path → UI entry for ROMs → artwork.

**Status — core complete.** All of the above is implemented end-to-end
(`roms.xml` config, `BootROM` argv launch, source picker + `DISP_ROMS`
display-type button with ROM icon, filename-based covers, startup load). The
config is now fully user-managed from Settings → ROM Settings (add/remove
systems, per-system paths, effect + icon, banner-cache path) and auto-generated
on first run by scanning the installed GX emulators. Full per-file status and
deviations: `docs/HOOKS.md`. Remaining work is iteration: optional skipping of
ROMs whose emulator DOL is missing, and on-hardware testing.
