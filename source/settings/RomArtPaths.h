#ifndef _ROM_ART_PATHS_H_
#define _ROM_ART_PATHS_H_

#include <string>

struct _RomSystem;
typedef struct _RomSystem RomSystem;

//! Resolved absolute art folders for one emulated system.
//! Each non-empty folder ends with a trailing '/'.
//! See docs/features/ROM_ARTWORK.md §2.
struct RomArtFolders
{
	RomArtFolders() : resolved(false) {}

	std::string cover;        // <emu>/covers/
	std::string screenshot;   // <emu>/screenshots/
	std::string artwork;      // <emu>/artwork/ (sibling of covers)
	std::string logo;         // <emu>/logos/
	std::string title;        // <emu>/titles/
	bool resolved;            // true if at least one folder was determined
};

//! Resolve (and cache) the art folders for a system from its stored, absolute
//! cover/screenshot/logo/title paths (set in roms.xml, auto-filled at config
//! generation from the emulator's settings.xml). The artwork folder has no
//! stored path and is derived as a sibling of the cover folder. The returned
//! reference stays valid until ClearRomArtCache().
const RomArtFolders & GetRomArtFolders(const RomSystem *sys);

//! Drop the cache (call when roms.xml is (re)loaded or edited).
void ClearRomArtCache();

#endif
