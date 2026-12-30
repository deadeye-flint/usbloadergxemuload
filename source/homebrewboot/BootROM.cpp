#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gctypes.h>

#include "BootROM.h"
#include "BootHomebrew.h"
#include "settings/CRomConfig.h"
#include "FileOperations/fileops.h"
#include "banner/BannerAsync.h"
#include "GUI/gui_image_async.h"
#include "memory/mem2.h"
#include "sys.h"
#include "gecko.h"

int BootROM(struct discHdr *header)
{
	if (!header)
		return -1;

	// Full ROM path was stored directly in header->path by RomList::LoadROMList().
	const RomSystem *sys = RomConfig.GetSystemForROM(header->path);
	if (!sys)
	{
		gprintf("BootROM: no emulator configured for '%s'\n", header->path);
		return -1;
	}

	// Quiet the background icon generator *before* the (possibly multi-MB) emulator
	// DOL read below. In channel view the BannerAsync thread is still decoding
	// ROM-art PNGs from the same SD/USB device, and that I/O contention is most of
	// why pressing Start feels sluggish -- the screen only tears down once ExitApp()
	// is reached, i.e. after the load finishes. HaltThread lets it finish the icon
	// in flight and parks it; the ExitApp() teardown further down stops it for good.
	// (The thread stays parked -- the grid behind this window can re-queue work but
	// cannot wake a halted thread.)
	BannerAsync::HaltThread();

	u8 *buffer = NULL;
	u32 filesize = 0;
	LoadFileToMem(sys->dol, &buffer, &filesize);
	if (!buffer)
	{
		gprintf("BootROM: failed to load emulator DOL '%s'\n", sys->dol);
		return -1;
	}

	// Diagnostic: the DOL is copied to fixed addresses that sit *inside* the MEM2
	// general-purpose heap (copy target 0x92000000, booter 0x93000000, argv
	// 0x93200000; heap ~0x90200000..0x93300000). On a big ROM library the icon
	// textures push the heap high-water mark up, so the DOL buffer below can be
	// malloc'd straight into that boot window. If it is, the copy smashes its own
	// source / the booter / the argv and the emulator boots garbage (black screen).
	// Log where the buffer actually landed so a big-library failure can be confirmed
	// against sd:/debug.txt instead of guessed at.
	{
		u32 bufLo = (u32)buffer;
		u32 bufHi = bufLo + filesize;
		bool overlapsBootWindow = (bufLo < 0x93300000) && (bufHi > 0x92000000);
		gprintf("BootROM: DOL buffer %08x..%08x (size %u) MEM2 free %u -- boot window "
		        "[0x92000000..0x93300000] overlap=%s\n",
		        bufLo, bufHi, filesize, MEM2_freesize(),
		        overlapsBootWindow ? "YES" : "no");
	}

	// Build the argv (string work only -- no bearing on the heap) up front, while
	// the loader is still fully alive.
	//
	// GX emulators expect two args: ROM directory (no trailing slash) then
	// filename. See docs/features/ROM_LAUNCHER.md §5 "GX emulator argv convention".
	char dir[260];
	char filename[256];
	strncpy(dir, header->path, sizeof(dir) - 1);
	dir[sizeof(dir) - 1] = '\0';

	char *slash = strrchr(dir, '/');
	if (slash)
	{
		strncpy(filename, slash + 1, sizeof(filename) - 1);
		filename[sizeof(filename) - 1] = '\0';
		*slash = '\0';
	}
	else
	{
		strncpy(filename, dir, sizeof(filename) - 1);
		filename[sizeof(filename) - 1] = '\0';
		dir[0] = '\0';
	}

	// USB Loader GX mounts partitions as "usb1:", "usb2:", ... but the GX
	// emulators mount the first USB partition simply as "usb:". Strip the
	// trailing partition digits from the device name so the emulator can
	// resolve the path and auto-load the ROM instead of dropping to its own
	// file browser. (SD stays "sd:".)
	char *colon = strchr(dir, ':');
	if (colon && colon > dir)
	{
		char *digit = colon;
		while (digit > dir && digit[-1] >= '0' && digit[-1] <= '9')
			--digit;
		if (digit < colon) // there were trailing digits before the colon
			memmove(digit, colon, strlen(colon) + 1);
	}

	FreeHomebrewBuffer();        // resets the homebrew buffer and clears old argv
	AddBootArgument(sys->dol);   // argv[0] = DOL path
	AddBootArgument(dir);        // argv[1] = ROM directory
	AddBootArgument(filename);   // argv[2] = ROM filename

	gprintf("BootROM: '%s' dir='%s' file='%s'\n", sys->dol, dir, filename);

	// The emulator DOL is copied to EXECUTE_ADDR (0x92000000), which lies *inside*
	// the live CMEM2Alloc general-purpose heap (base ~0x90200000 .. ~0x93200000) --
	// and in channel view that region still holds the ROM banner-icon textures (the
	// grid is never torn down before launch). The copy overwrites their allocator
	// SBlock headers, corrupting the free list; anything that then walks it (the
	// free() storm inside RunAppbooter's ExitApp, or free(buffer)) dereferences a
	// wild pointer. This is what crashed -- not the banner thread itself, so merely
	// stopping it never helped.
	//
	// The Wii/GC path never hits this: it loads via the apploader + booter at
	// 0x93000000 and never writes into the MEM2 heap, and it calls AppCleanUp()
	// before any boot-memory writes. Standard homebrew survives the same 0x92000000
	// copy only because the homebrew browser has no textures up there, so it is free
	// space.
	//
	// So do the entire ExitApp() teardown HERE, before the copy: every free() runs
	// against the still-intact heap, and afterwards nothing walks the MEM2 free list
	// again (RunAppbooter's own ExitApp() is then a no-op; we deliberately do not
	// free(buffer)). The smashed banner textures are simply abandoned -- we are
	// booting away and never touch them again.
	//
	// The cover loader (GuiImageAsync, the async decoder used in list view) is not
	// covered by ExitApp, and could be mid-decode -- i.e. inside allocate(), holding
	// the allocator mutex and walking the free list -- at the instant the copy hits.
	// The mutex does not protect against a raw memcpy, so park that worker first.
	GuiImageAsync::HaltThread();
	ExitApp();

	CopyHomebrewMemory(buffer, 0, filesize);
	// NB: no free(buffer) -- releasing it now would walk the just-smashed free list.

	return BootHomebrewFromMem();
}
