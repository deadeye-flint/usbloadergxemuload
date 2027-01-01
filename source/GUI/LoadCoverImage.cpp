#include <gd.h>
#include <sys/stat.h>

#include "GUI/gui.h"
#include "usbloader/disc.h"
#include "FileOperations/fileops.h"
#include "settings/CSettings.h"
#include "settings/CRomConfig.h"
#include "settings/RomArtPaths.h"
#include "usbloader/RomID.h"
#include "themes/CTheme.h"
#include "themes/Resources.h"

// ROM covers come in wildly different per-system (and per-game) resolutions and
// aspect ratios, so they look ragged side by side in the grid/list. We normalise
// every ROM box cover to the standard Wii flat-cover size and, for systems that
// ship one, composite a per-system frame/overlay on top. The result is cached to
// SD as a plain PNG so repeat views skip the decode + resample + composite.
#define ROM_COVER_W 160 // standard Wii flat (2D) cover width
#define ROM_COVER_H 224 // standard Wii flat (2D) cover height
// Bump to invalidate every on-SD composed cover after a composition-logic or
// baked-overlay change (old-rev files are orphaned until the cache is cleared).
#define ROM_COVER_REV 1

// Read a whole file into a freshly malloc'd buffer. Returns bytes read (>0) or 0.
static u32 ReadAll(const char *path, u8 **out)
{
	u32 size = 0;
	*out = NULL;
	if (LoadFileToMem(path, out, &size) < 0)
		return 0;
	return size;
}

static time_t FileMTime(const char *path)
{
	struct stat st;
	return (stat(path, &st) == 0) ? st.st_mtime : 0;
}

// Scale the source cover to fill ROM_COVER_W x ROM_COVER_H (centre-crop the
// overflow, like CSS object-fit: cover) and composite the optional per-system
// overlay on top. Returns the composed image as PNG bytes (gdFree the result),
// *pngSize set, or NULL on failure.
static void *ComposeRomCoverPng(const u8 *coverBuf, u32 coverSize,
                                const u8 *overlayBuf, u32 overlaySize, int *pngSize)
{
	gdImagePtr src = gdImageCreateFromPngPtr((int)coverSize, (void *)coverBuf);
	if (!src)
		return NULL;

	int w = gdImageSX(src), h = gdImageSY(src);
	if (w <= 0 || h <= 0)
	{
		gdImageDestroy(src);
		return NULL;
	}

	// Centre-crop a region matching the target aspect so the cover fills the
	// whole canvas with no distortion; the long dimension is cropped.
	const float targetAspect = (float)ROM_COVER_W / (float)ROM_COVER_H;
	const float srcAspect = (float)w / (float)h;
	int cw = w, ch = h, sx = 0, sy = 0;
	if (srcAspect > targetAspect) // too wide -> crop left/right
	{
		cw = (int)((float)h * targetAspect + 0.5f);
		if (cw < 1) cw = 1;
		if (cw > w) cw = w;
		sx = (w - cw) / 2;
	}
	else if (srcAspect < targetAspect) // too tall -> crop top/bottom
	{
		ch = (int)((float)w / targetAspect + 0.5f);
		if (ch < 1) ch = 1;
		if (ch > h) ch = h;
		sy = (h - ch) / 2;
	}

	gdImagePtr canvas = gdImageCreateTrueColor(ROM_COVER_W, ROM_COVER_H);
	if (!canvas)
	{
		gdImageDestroy(src);
		return NULL;
	}

	// Lay the cover down as the opaque base (replace, not blend).
	gdImageAlphaBlending(canvas, 0);
	gdImageCopyResampled(canvas, src, 0, 0, sx, sy, ROM_COVER_W, ROM_COVER_H, cw, ch);
	gdImageDestroy(src);

	// Composite the per-system overlay (stretched to the full canvas) over the
	// cover, honouring its alpha.
	if (overlayBuf && overlaySize)
	{
		gdImagePtr ov = gdImageCreateFromPngPtr((int)overlaySize, (void *)overlayBuf);
		if (ov)
		{
			gdImageAlphaBlending(canvas, 1);
			gdImageCopyResampled(canvas, ov, 0, 0, 0, 0,
			                     ROM_COVER_W, ROM_COVER_H, gdImageSX(ov), gdImageSY(ov));
			gdImageDestroy(ov);
		}
	}

	void *png = gdImagePngPtr(canvas, pngSize);
	gdImageDestroy(canvas);
	return png;
}

// Normalise a ROM box cover (and apply the per-system overlay), using an on-SD
// PNG cache keyed by the ROM id. Returns a ready GuiImageData, or NULL to let the
// caller fall through to the generic no-cover image.
static GuiImageData *LoadComposedRomCover(struct discHdr *header,
                                          const char *coverPath, const RomSystem *sys)
{
	char id[7];
	snprintf(id, sizeof(id), "%.6s", (char *)header->id);

	// Resolve the per-system cover overlay (user-selectable in ROM Settings). The
	// system's `overlay` field is either a built-in id (baked in as
	// cover_overlay/ovl_<id>.png) or a custom file path on SD/USB; "" = no overlay.
	// A custom file factors into cache freshness below; built-in overlays change
	// only with the app, which ROM_COVER_REV covers.
	const char *customOverlay = NULL;    // non-NULL -> a custom overlay file to read
	char builtinOverlay[64] = {};        // non-empty -> a baked Resources key
	if (sys && sys->overlay[0])
	{
		if (RomOverlayIsCustom(sys->overlay))
			customOverlay = sys->overlay;
		else
			snprintf(builtinOverlay, sizeof(builtinOverlay), "ovl_%s.png", sys->overlay);
	}

	char cachePath[128] = {};
	const bool useCache = Settings.CacheRomBNRFiles && Settings.RomBNRCachePath[0];
	if (useCache)
		snprintf(cachePath, sizeof(cachePath), "%s%s.cv%d.png",
		         Settings.RomBNRCachePath, id, ROM_COVER_REV);

	// Cache hit: the composed PNG exists and is at least as new as every source it
	// was built from (the cover, plus a custom overlay file if any).
	if (useCache && CheckFile(cachePath))
	{
		time_t stamp = FileMTime(coverPath);
		if (customOverlay)
		{
			time_t o = FileMTime(customOverlay);
			if (o > stamp) stamp = o;
		}
		if (FileMTime(cachePath) >= stamp)
		{
			GuiImageData *img = new (std::nothrow) GuiImageData(cachePath);
			if (img && img->GetImage())
				return img;
			delete img;
		}
	}

	u8 *coverBuf = NULL;
	u32 coverSize = ReadAll(coverPath, &coverBuf);
	if (!coverSize)
		return NULL;

	// Overlay bytes: baked Resources (borrowed, must not free) or a custom file
	// (owned, freed after compose).
	const u8 *overlayBuf = NULL;
	u32 overlaySize = 0;
	u8 *overlayOwned = NULL;
	if (builtinOverlay[0])
	{
		overlayBuf = Resources::GetFile(builtinOverlay);
		overlaySize = Resources::GetFileSize(builtinOverlay);
	}
	else if (customOverlay && CheckFile(customOverlay))
	{
		overlaySize = ReadAll(customOverlay, &overlayOwned);
		overlayBuf = overlayOwned;
	}

	int pngSize = 0;
	void *png = ComposeRomCoverPng(coverBuf, coverSize, overlayBuf, overlaySize, &pngSize);
	free(coverBuf);
	if (overlayOwned)
		free(overlayOwned);
	if (!png)
		return NULL;

	if (useCache)
	{
		CreateSubfolder(Settings.RomBNRCachePath);
		FILE *f = fopen(cachePath, "wb");
		if (f)
		{
			fwrite(png, 1, pngSize, f);
			fclose(f);
		}
	}

	GuiImageData *img = new (std::nothrow) GuiImageData((const u8 *)png, pngSize, false);
	gdFree(png);
	if (img && !img->GetImage())
	{
		delete img;
		img = NULL;
	}
	return img;
}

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

		// 1. Box art from the system's configured cover folder (roms.xml). The
		//    box views always use the box cover; if it's missing we fall through
		//    to the generic no-cover image below.
		if (sys)
		{
			const RomArtFolders &art = GetRomArtFolders(sys);
			if (!art.cover.empty())
			{
				char artName[256];
				RomArtName(header->path, artName, sizeof(artName));
				snprintf(RomPath, sizeof(RomPath), "%s%s.png", art.cover.c_str(), artName);
				if (CheckFile(RomPath))
					// Normalise to the standard cover size + per-system overlay
					// (cached to SD). See LoadComposedRomCover above.
					RomCover = LoadComposedRomCover(header, RomPath, sys);
			}
		}

		// 2. Generic no-cover image (nocover.png / nocoverFlat.png), exactly as the
		//    Wii/GC modes do below. ROMs deliberately do not use a per-system cover
		//    fallback here.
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
