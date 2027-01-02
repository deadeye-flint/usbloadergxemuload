#ifndef _ROM_ID_H_
#define _ROM_ID_H_

#include <gctypes.h>
#include <string>

//! CRC-derived game IDs and per-ROM GameTDB-style sidecar XML for the ROM
//! launcher. The sibling tool ArtFetcher GX (../artfetchergx) generates the
//! same IDs and a richer sidecar; these routines MUST stay byte-for-byte
//! compatible with it so both tools agree on the ID for a given ROM.
//! See ../artfetchergx/source/cover.{h,cpp} (crc_to_game_id, build_meta_xml)
//! and ../artfetchergx/source/main.cpp (rom_header_skip, crc32_file).

#ifdef __cplusplus
extern "C"
{
#endif

//! Derive a 6-char game ID from a ROM's CRC32. out must hold >= 7 bytes;
//! produces a NUL-terminated string. Base-62 over 6 chars (lossless for a
//! 32-bit CRC); every ID starts lowercase 'a'-'e', so it can never collide
//! with a real uppercase Wii/GC disc ID. Keep identical to ArtFetcher.
void crc_to_game_id(u32 crc, char *out);

#ifdef __cplusplus
}

//! Compute the No-Intro-compatible CRC32 of a ROM: strips a SNES 512-byte
//! copier header (filesize % 1024 == 512) or a 16-byte iNES header (magic
//! "NES\x1a"); all other systems hash clean. Returns 0xFFFFFFFF on error.
u32 RomComputeCRC(const char *rompath);

//! Build the sidecar path for a ROM: "<meta_path>/<basename>.xml", where
//! meta_path is the ROM's system metadata folder (default sibling "<roms>-meta").
//! Returns false if it would not fit.
bool RomSidecarPath(const char *rompath, char *out, size_t outsz);

//! Normalize a display title for regional-variant grouping: strip the first
//! No-Intro-style " (…)" / " […]" tag group and trailing whitespace
//! ("Zelda (USA)" / "Zelda (Europe) (En,De)" -> "Zelda"). out (>= 1 byte) gets a
//! NUL-terminated string, truncated to fit. The minimal-sidecar writer stores the
//! normalized form in <title> (matching ArtFetcher's already-clean title), and
//! RomList re-applies it at scan time as the canonical, self-healing group key —
//! so mixed/old/hand-authored sidecars still bucket correctly. See
//! docs/features/ROM_LAUNCHER.md §11.
void RomNormalizeTitle(const char *in, char *out, size_t outsz);

//! Art-lookup key for a ROM: the bare filename without directory or extension.
//! ArtFetcher GX names every art PNG after the ROM filename (== the sidecar's
//! <game name> attribute), NOT the human-readable <title>. Cover/icon/banner
//! lookups MUST key off this, not header->title, which may carry a prettier
//! title copied from the sidecar. out (>= 1 byte) receives a NUL-terminated
//! string, truncated to fit.
void RomArtName(const char *rompath, char *out, size_t outsz);

//! Resolve the 6-char game ID for a ROM, writing it NUL-terminated into
//! id (>= 7 bytes).
//!  - If a sidecar exists, read its <id> (the hash is cached by the file's
//!    existence); never rewrites it (ArtFetcher may have written a richer file).
//!    If present, the display title (<locale> EN <title>, else <game name>) is
//!    copied into *sidecarTitle.
//!  - If absent, hash the ROM, synthesize the ID and write a MINIMAL sidecar.
//! *hashed (if non-null) is set true when the ROM had to be hashed (for
//! progress accounting). rom_filename is the bare dir-entry name.
//! *players (if non-null) receives the sidecar's <input players=".."> count,
//! or 1 when absent / the ROM had to be hashed.
//! *archived (if non-null) receives the sidecar's <archived> flag (see
//! RomSetArchived); false when absent / the ROM had to be hashed.
//! *active (if non-null) receives the sidecar's <activevariant> flag (see
//! RomSetActiveVariant); false when absent / the ROM had to be hashed.
//! Returns false only on a hard failure (id left untouched).
bool ResolveRomGameID(const char *rompath, const char *rom_filename,
                      char *id, std::string *sidecarTitle, bool *hashed,
                      int *players = NULL, bool *archived = NULL, bool *active = NULL);

//! Does a ROM already have a sidecar XML? (cheap pre-count for the progress bar)
bool RomSidecarExists(const char *rompath);

//! Set or clear the ROM's durable "archived" flag, stored as an <archived>
//! element on the sidecar's <game> node. This is the source of truth that
//! survives a cache clear: a cold rebuild re-reads it via ResolveRomGameID.
//! Archiving NEVER moves or renames the ROM file. If no sidecar exists yet it
//! is created first (via ResolveRomGameID) so there is a file to edit.
//! <archived> is additive metadata only: it does NOT affect the CRC, the id, or
//! any of the minimal-sidecar fields that mirror ArtFetcher GX (see the parity
//! constraint at the top of this header). An external ArtFetcher GX rewrite that
//! drops the element would simply un-archive the game; the user can re-archive.
//! Returns true on success.
bool RomSetArchived(const char *rompath, bool archived);

//! Set or clear the ROM's durable "active variant" flag, stored as an
//! <activevariant> element on the sidecar's <game> node. When regional-variant
//! grouping is on (see docs/features/ROM_LAUNCHER.md §11), exactly one ROM per
//! group is active and shown; the rest are hidden from the library list. This is
//! the source of truth (survives a cache clear). Like <archived> it is additive
//! metadata only — it does NOT affect the CRC, the id, or any ArtFetcher-mirrored
//! field. If no sidecar exists yet it is created first (via ResolveRomGameID).
//! Returns true on success.
bool RomSetActiveVariant(const char *rompath, bool active);

#endif

#endif
