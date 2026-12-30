#ifndef _ROMLIST_H_
#define _ROMLIST_H_

#include <vector>
#include <gccore.h>
#include "usbloader/disc.h"

//! Owns the ROM-launcher game list: the synthesized discHdr entries built by
//! scanning the roms.xml directories (one per configured system). This is a
//! peer of GCGames / Channels — GameList merges it into the filtered view via
//! GetGameListHeaders(MODE_ROMS) but does not own it. See docs/features/ROM_LAUNCHER.md.
class RomList
{
public:
	static RomList *Instance(void) { if (!instance) instance = new RomList(); return instance; }
	static void DestroyInstance(void) { if (instance) delete instance; instance = NULL; }

	//! Lazily scans + resolves IDs on first access (mirrors GCGames::GetHeaders).
	std::vector<struct discHdr> & GetHeaders(void);
	//! Force a (re)scan of every configured ROM directory into the header list.
	void LoadROMList(void);
	//! Drop the list and release its memory.
	void clear(void);

	//! Is this dir-entry name a ROM one of the GX emulators can launch?
	static bool isRomFile(const char *filename);

private:
	static RomList *instance;
	std::vector<struct discHdr> HeaderList;
};

#endif
