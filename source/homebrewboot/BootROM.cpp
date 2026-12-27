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

	u8 *buffer = NULL;
	u32 filesize = 0;
	LoadFileToMem(sys->dol, &buffer, &filesize);
	if (!buffer)
	{
		gprintf("BootROM: failed to load emulator DOL '%s'\n", sys->dol);
		return -1;
	}

	// The emulator DOL is copied to EXECUTE_ADDR (0x92000000), which lies *inside*
	// the live CMEM2Alloc general-purpose heap (base ~0x90200000 .. ~0x93200000).
	// In channel/banner view the BannerAsync thread is still running CreateROMIcon
	// and allocating from that same MEM2 region; if we memcpy the DOL over it while
	// it is mid-build, the copied code bytes smash the allocator's SBlock headers /
	// free-list pointers and the thread's next allocate() dereferences a wild
	// pointer. (ExitApp(), which stops this thread, otherwise only runs later inside
	// BootHomebrewFromMem — too late.) Halt the thread first so it finishes its
	// current icon and goes idle before we touch MEM2. List view never starts this
	// thread, which is why the crash only shows up launching from channel view.
	//
	// The cover loader (GuiImageAsync) decodes PNGs into MEM2 the same way and is
	// the async thread active in *list* view, so halt it too and the DOL copy is
	// safe from either view.
	BannerAsync::HaltThread();
	GuiImageAsync::HaltThread();

	FreeHomebrewBuffer();
	CopyHomebrewMemory(buffer, 0, filesize);
	free(buffer);

	// GX emulators expect two args: ROM directory (no trailing slash) then
	// filename. See docs/LAUNCH.md "GX emulator argv conventions".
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

	AddBootArgument(sys->dol);   // argv[0] = DOL path
	AddBootArgument(dir);        // argv[1] = ROM directory
	AddBootArgument(filename);   // argv[2] = ROM filename

	gprintf("BootROM: '%s' dir='%s' file='%s'\n", sys->dol, dir, filename);

	return BootHomebrewFromMem();
}
