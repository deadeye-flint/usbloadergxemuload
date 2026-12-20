#include "GUI/gui.h"
#include "usbloader/disc.h"
#include "FileOperations/fileops.h"
#include "settings/CSettings.h"
#include "settings/CRomConfig.h"
#include "settings/RomArtPaths.h"
#include "themes/CTheme.h"

/****************************************************************************
 * LoadCoverImage
 ***************************************************************************/
GuiImageData *LoadCoverImage(struct discHdr *header, bool Prefere3D, bool noCover)
{
	if (!header)
		return NULL;

	// ROMs have no GameTDB ID; covers are looked up by filename instead.
	if (header->type == TYPE_GAME_ROM)
	{
		GuiImageData *RomCover = NULL;
		char RomPath[300];
		const RomSystem *sys = RomConfig.GetSystemForROM(header->path);

		// 1. Art folder discovered from the emulator (settings.xml) or the
		//    optional art_path override. Settings.RomImageType selects which of
		//    the three folders feeds these cover-style views (docs/ROM_ARTWORK.md §7).
		if (sys)
		{
			const RomArtFolders &art = GetRomArtFolders(sys);
			const std::string *folder =
				(Settings.RomImageType == ROM_IMAGE_COVER)   ? &art.cover :
				(Settings.RomImageType == ROM_IMAGE_ARTWORK) ? &art.artwork :
				                                               &art.screenshot;
			if (!folder->empty())
			{
				snprintf(RomPath, sizeof(RomPath), "%s%s.png", folder->c_str(), header->title);
				if (CheckFile(RomPath))
					RomCover = new (std::nothrow) GuiImageData(RomPath);
			}
		}

		// 2. Per-ROM cover by filename: {ConfigPath}images/roms/{title}.png
		if (!RomCover || !RomCover->GetImage())
		{
			delete RomCover;
			RomCover = NULL;
			snprintf(RomPath, sizeof(RomPath), "%simages/roms/%s.png", Settings.ConfigPath, header->title);
			if (CheckFile(RomPath))
				RomCover = new (std::nothrow) GuiImageData(RomPath);
		}

		// 3. Per-system fallback cover from roms.conf
		if (!RomCover || !RomCover->GetImage())
		{
			if (sys && sys->fallback_cover[0] != '\0' && CheckFile(sys->fallback_cover))
			{
				delete RomCover;
				RomCover = new (std::nothrow) GuiImageData(sys->fallback_cover);
			}
		}

		// 4. Generic no-cover image
		if (noCover && (!RomCover || !RomCover->GetImage()))
		{
			bool romFlag = Prefere3D;
			for (int i = 0; i < 2; ++i)
			{
				delete RomCover;
				RomCover = Resources::GetImageData(romFlag ? "nocover.png" : "nocoverFlat.png");
				if (RomCover && RomCover->GetImage())
					break;
				romFlag = !romFlag;
			}
		}

		if (RomCover && !RomCover->GetImage())
		{
			delete RomCover;
			RomCover = NULL;
		}
		return RomCover;
	}

	GuiImageData *Cover = NULL;
	char ID3[4] = {};
	char IDfull[7];
	char Path[255];
	bool flag = Prefere3D;

	memcpy(ID3, (char *)header->id, sizeof(ID3) - 1);
	snprintf(IDfull, sizeof(IDfull), "%s", (char *)header->id);

	for (int i = 0; i < 2; ++i)
	{
		char *coverPath = flag ? Settings.covers_path : Settings.covers2d_path;
		flag = !flag;
		//Load full id image
		snprintf(Path, sizeof(Path), "%s%s.png", coverPath, IDfull);

		if (!CheckFile(Path))
		{
			snprintf(Path, sizeof(Path), "%s%s.png", coverPath, ID3);
			if (!CheckFile(Path))
				continue;
		}

		delete Cover;
		Cover = new (std::nothrow) GuiImageData(Path);
		//Load short id image
		if (!Cover || !Cover->GetImage())
		{
			snprintf(Path, sizeof(Path), "%s%s.png", coverPath, ID3);
			delete Cover;
			Cover = new (std::nothrow) GuiImageData(Path);
		}
		if (Cover && Cover->GetImage())
			break;
	}
	//Load no image
	if (noCover && (!Cover || !Cover->GetImage()))
	{
		flag = Prefere3D;
		for (int i = 0; i < 2; ++i)
		{
			delete Cover;
			Cover = Resources::GetImageData(flag ? "nocover.png" : "nocoverFlat.png");
			if (Cover && Cover->GetImage())
				break;
			flag = !flag;
		}
	}
	if (Cover && !Cover->GetImage())
	{
		delete Cover;
		Cover = NULL;
	}
	return Cover;
}
