# ROM launcher — future ideas (unbuilt)

Small, not-yet-implemented features, kept separate from the shipped feature docs. These
are deliberate "later" items, not bugs; on-device calibration TODOs for *shipped* work
live with their feature (e.g. [../features/ROM_ARTWORK.md](../features/ROM_ARTWORK.md)
§9), not here.

The large research idea (video previews) has its own doc:
[VIDEO_PREVIEWS.md](VIDEO_PREVIEWS.md).

---

## Hand-made per-ROM `.bnr` override
Let a ROM supply a bespoke banner/animation: if `{art}/banners/{name}.bnr` exists, load
it via `OpeningBNR::Load` instead of composing; else compose as today. GC games already
get this through the disc-banner cache, but the ROM path never calls `Load()` (see
[../features/ROM_ARTWORK.md](../features/ROM_ARTWORK.md) §1, §9). Would give ROMs fully
custom channel animation.

## Per-ROM emulator override
Today the emulator DOL is per-*system* (`RomSystem.dol`, matched by `roms_path` prefix).
Allow a single ROM to pin a different emulator (e.g. a per-ROM sidecar field or a system
variant), for cases where one ROM needs a patched/alternate core.

## Favourites view / sort-by-system
Favourites already persist (keyed by the CRC `header->id`). A dedicated favourites view
and/or a "group by system" sort would make large multi-system libraries easier to browse.
Sorting hooks exist via `GameTitles` (see
[../features/ROM_IDS_AND_METADATA.md](../features/ROM_IDS_AND_METADATA.md) §4).

## Skip ROMs whose emulator DOL is missing
At list-build time (`RomList::LoadROMList`), optionally skip a system whose `dol` doesn't
exist on disk, so ROMs that can't launch don't appear. Currently they list and fail at
launch with a `WindowPrompt` (see [../features/ROM_LAUNCHER.md](../features/ROM_LAUNCHER.md)
§5, §8).
