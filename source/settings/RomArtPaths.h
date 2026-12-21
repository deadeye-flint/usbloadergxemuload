#ifndef _ROM_ART_PATHS_H_
#define _ROM_ART_PATHS_H_

#include <string>

struct _RomSystem;
typedef struct _RomSystem RomSystem;

//! Resolved absolute art folders for one emulated system.
//! Each non-empty folder ends with a trailing '/'.
//! See docs/ROM_ARTWORK.md §2c / §3b.
struct RomArtFolders
{
	RomArtFolders() : resolved(false) {}

	std::string cover;        // <emu>/covers/
	std::string screenshot;   // <emu>/screenshots/
	std::string artwork;      // <emu>/artwork/
	std::string logo;         // <emu>/logos/   (sibling of covers)
	std::string title;        // <emu>/titles/  (sibling of covers)
	bool resolved;            // true if at least one folder was determined
};

//! Resolve (and cache) the art folders for a system:
//!   1. parse {dir(dol)}/settings.xml (coverFolder/screenshotsFolder/
//!      artworkFolder, resolved against saveDevice);
//!   2. else the optional art_path override from roms.conf.
//! The returned reference stays valid until ClearRomArtCache().
const RomArtFolders & GetRomArtFolders(const RomSystem *sys);

//! Drop the cache (call when roms.conf is (re)loaded).
void ClearRomArtCache();

#endif
