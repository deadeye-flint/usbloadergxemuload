/****************************************************************************
 * ROM channel-icon / detail-banner composition.
 *
 * Builds the libwiigui CustomBanner for a TYPE_GAME_ROM entry from its on-disk
 * artwork, reusing the rom_banner*.bnr templates. Split out of OpeningBNR.cpp so
 * that file stays the stock USB Loader GX banner loader; CreateROMIcon /
 * CreateROMBanner are still declared as OpeningBNR members (OpeningBNR.hpp,
 * mirroring CreateGCIcon) but defined here. The call sites are unchanged
 * (BNRInstance::Instance()->CreateROM*). See docs/features/ROM_ARTWORK.md and
 * docs/features/ROM_BANNER_CACHE.md.
 ****************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include "themes/CTheme.h"
#include "settings/CSettings.h"
#include "settings/GameTitles.h"
#include "settings/CRomConfig.h"
#include "settings/RomArtPaths.h"
#include "usbloader/RomID.h"
#include "xml/pugixml.hpp"
#include "FileOperations/fileops.h"
#include "OpeningBNR.hpp"
#include "CustomBanner.h"
#include "RomBannerCache.h"
#include "BannerRecorder.h"

namespace {

//! Concrete recorder: turns a CustomBanner's setter calls into a BannerOpLog.
//! The TPL wrapping of texels (the one step that knows the cache's on-disk
//! format) lives here, so CustomBanner stays free of any ROM-cache dependency.
class BannerOpRecorder : public IBannerRecorder
{
public:
	BannerOpLog log;

	void recTexture(const char *name, const u8 *data, float width, float height, u8 fmt)
	{
		if(!name || !data)
			return;
		u32 texelLen = GX_GetTexBufferSize((u16)width, (u16)height, fmt, GX_FALSE, 0);
		BannerOp op;
		op.type = BOP_TEX;
		op.name = name;
		op.tpl = buildTPL(data, texelLen, (int)width, (int)height, fmt);
		log.push_back(op);
	}
	void recText(const char *name, const char *text)
	{
		if(!name)
			return;
		BannerOp op;
		op.type = BOP_TEXT;
		op.name = name;
		op.text = text ? text : "";
		log.push_back(op);
	}
	void recVis(const char *name, bool visible)
	{
		if(!name)
			return;
		BannerOp op;
		op.type = BOP_VIS;
		op.name = name;
		op.visible = visible;
		log.push_back(op);
	}
};

//! Replay a recorded op list onto a freshly-templated banner. TEX ops are parsed
//! back to texels and re-applied through the same Set*Texture path as the live
//! composition, so the banner's GX_NEAR filtering is preserved. No recorder is
//! attached during replay, so these setter calls don't re-record.
void ReplayBannerOps(CustomBanner &banner, const BannerOpLog &log, bool icon)
{
	for(size_t i = 0; i < log.size(); i++)
	{
		const BannerOp &op = log[i];
		switch(op.type)
		{
		case BOP_TEX:
		{
			int w = 0, h = 0;
			u8 fmt = 0;
			const u8 *texels = NULL;
			u32 texelLen = 0;
			if(op.tpl.empty() ||
			   !parseTPL(&op.tpl[0], (u32)op.tpl.size(), &w, &h, &fmt, &texels, &texelLen))
				break;
			if(icon)
				banner.SetIconTexture(op.name.c_str(), texels, (float)w, (float)h, fmt);
			else
				banner.SetBannerTexture(op.name.c_str(), texels, (float)w, (float)h, fmt);
			break;
		}
		case BOP_TEXT:
			if(icon)
				banner.SetIconText(op.name.c_str(), op.text.c_str());
			else
				banner.SetBannerText(op.name.c_str(), op.text.c_str());
			break;
		case BOP_VIS:
			if(icon)
				banner.SetIconPaneVisible(op.name.c_str(), op.visible);
			else
				banner.SetBannerPaneVisible(op.name.c_str(), op.visible);
			break;
		}
	}
}

} // namespace

//! Fill a named icon texture with one opaque colour. GX_TF_RGBA8 is tiled in
//! 4x4 blocks (16 AR pairs then 16 GB pairs); for a solid colour a single tile
//! stretched over the pane is enough, so no PNG/asset is needed for the backdrop.
static void SetIconSolid(CustomBanner *banner, const char *tex, u8 r, u8 g, u8 b)
{
	u8 tile[64];
	for (int i = 0; i < 16; i++) { tile[i * 2] = 0xFF; tile[i * 2 + 1] = r; }      // A, R
	for (int i = 0; i < 16; i++) { tile[32 + i * 2] = g; tile[32 + i * 2 + 1] = b; } // G, B
	banner->SetIconTexture(tex, tile, 4, 4, GX_TF_RGBA8);
}

//! Load <folder><title>.png into a fresh buffer (caller frees), or NULL if the
//! folder is unset / the file is missing. If matchedPath is non-NULL (>=300 bytes)
//! it receives the path that was loaded.
static u8 *LoadRomArtPng(const discHdr *header, const std::string &folder, u32 *size, char *matchedPath = NULL)
{
	*size = 0;
	if (matchedPath)
		matchedPath[0] = '\0';
	if (folder.empty())
		return NULL;
	char path[300];
	char artName[256];
	RomArtName(header->path, artName, sizeof(artName));
	snprintf(path, sizeof(path), "%s%s.png", folder.c_str(), artName);
	u8 *data = NULL;
	if (CheckFile(path))
		LoadFileToMem(path, &data, size);
	if (data && matchedPath)
		snprintf(matchedPath, 300, "%s", path);
	return data;
}

// The icon's T_Gamelogo textbox has no auto-wrap and only fits a handful of
// 14px glyphs across the 128px tile, so a long game name bleeds off the sides.
// Textbox::Draw does honour embedded '\n' (per-line widths + frameHeight), so
// split a long title into two balanced lines at the word boundary nearest the
// midpoint (hard-split only when there's no space). Short titles pass through.
static std::string WrapIconTitle(const char *title)
{
	std::string t = title ? title : "";
	const size_t kMaxLine = 16;            // ~glyph budget for 14px across a 128px tile
	if (t.size() <= kMaxLine)
		return t;

	// Find the space closest to the midpoint so the two lines stay balanced.
	size_t mid = t.size() / 2;
	size_t best = std::string::npos;
	for (size_t off = 0; off <= mid; off++)
	{
		if (mid >= off && mid - off > 0 && t[mid - off] == ' ') { best = mid - off; break; }
		if (mid + off < t.size() && t[mid + off] == ' ') { best = mid + off; break; }
	}

	if (best != std::string::npos)
		t[best] = '\n';                    // replace the chosen space with a line break
	else
		t.insert(mid, "\n");               // no space: hard split at the midpoint
	return t;
}

// The banner's P_CoverText pane (180px wide, 22px font) also has no auto-wrap, so
// a long game name used as the cover fallback would overflow. Unlike the icon
// (two balanced lines) the taller pane fits several lines, so greedily word-wrap:
// pack words onto a line until the next one would exceed the glyph budget, then
// break. A single word longer than a line is hard-split. Short titles pass through.
static std::string WrapBannerTitle(const char *title)
{
	std::string t = title ? title : "";
	const size_t kMaxLine = 14;            // ~glyph budget for 22px across a 180px pane
	std::string out;
	size_t lineLen = 0;
	size_t i = 0;
	while (i < t.size())
	{
		size_t j = i;                      // [i, j) = the next word (run of non-spaces)
		while (j < t.size() && t[j] != ' ')
			j++;
		size_t wordLen = j - i;

		if (lineLen > 0 && lineLen + 1 + wordLen > kMaxLine)
		{
			out.push_back('\n');           // word won't fit: wrap to a fresh line
			lineLen = 0;
		}
		else if (lineLen > 0)
		{
			out.push_back(' ');            // keep the single separating space
			lineLen += 1;
		}

		if (wordLen > kMaxLine)
		{
			for (size_t k = i; k < j; k++) // word longer than a line: hard-split it
			{
				if (lineLen == kMaxLine) { out.push_back('\n'); lineLen = 0; }
				out.push_back(t[k]);
				lineLen++;
			}
		}
		else
		{
			out.append(t, i, wordLen);
			lineLen += wordLen;
		}

		i = j;                             // skip the run of spaces between words
		while (i < t.size() && t[i] == ' ')
			i++;
	}
	return out;
}

// Pick the ROM icon/banner template by the system's effect family (roms.xml
// `effect`). The base and every family share the same pane names, so the rest of
// composition is identical. Returns the resource filename and sets *templateId to
// the matching RBC_TPL_* (so the cache knows which template an entry was built
// against). Falls back to the clean base template when the variant is not
// embedded in this build -- and *templateId reflects the template actually used.
static const char *PickRomTemplate(const RomSystem *sys, u8 *templateId)
{
	*templateId = RBC_TPL_BASE;
	if (sys && sys->effect[0])
	{
		const char *variant = NULL;
		u8 vid = RBC_TPL_BASE;
		if (strcasecmp(sys->effect, "tv") == 0) { variant = "rom_banner_tv.bnr"; vid = RBC_TPL_TV; }
		else if (strcasecmp(sys->effect, "dmg") == 0) { variant = "rom_banner_dmg.bnr"; vid = RBC_TPL_DMG; }
		if (variant && Resources::GetFileSize(variant) > 0) { *templateId = vid; return variant; }
	}
	return "rom_banner.bnr";
}

// Build the .rbc cache path for a ROM icon/banner: <RomBNRCachePath><id6>.<lay>.rbc.
// Returns false if caching is off or the header has no id (then the caller skips
// the cache entirely and just composes).
static bool RomBannerCachePath(const discHdr *header, const char *layExt, char *out, size_t outSize)
{
	if (!Settings.CacheRomBNRFiles || !header || !header->id[0])
		return false;
	snprintf(out, outSize, "%s%.6s.%s.rbc", Settings.RomBNRCachePath, (const char *)header->id, layExt);
	return true;
}

CustomBanner *OpeningBNR::CreateROMIcon(const discHdr *header)
{
	const RomSystem *sys = header ? RomConfig.GetSystemForROM(header->path) : NULL;
	const RomArtFolders *art = sys ? &GetRomArtFolders(sys) : NULL;

	u8 templateId;
	const char *bnrFile = PickRomTemplate(sys, &templateId);

	CustomBanner *newBanner = new CustomBanner;
	newBanner->LoadIcon(Resources::GetFile(bnrFile), Resources::GetFileSize(bnrFile));
	// ROM art renders with nearest-neighbour filtering (native pixel look); every
	// texture injected below -- and on cache replay -- inherits this.
	newBanner->SetNearestFilter(true);

	// Cache hit? Replay the stored op log onto the fresh template and skip the
	// expensive PNG decode/resample below. The templateId + contentRev header
	// guard rebuilds the entry if the effect family or compose logic changed
	// (docs/features/ROM_BANNER_CACHE.md §3).
	char cachePath[300];
	bool cacheable = RomBannerCachePath(header, "icon", cachePath, sizeof(cachePath));
	if (cacheable)
	{
		BannerOpLog log;
		if (ReadRomBannerCache(cachePath, log, RBC_LAYOUT_ICON, templateId, RBC_CONTENT_REV))
		{
			ReplayBannerOps(*newBanner, log, true);
			return newBanner;
		}
	}

	// Miss: record the composition so it can be cached at the end.
	BannerOpRecorder rec;
	if (cacheable)
		newBanner->SetRecorder(&rec);

	// Ultimate fallback image for the screenshot/title layers.
	const u8 *deflt = Resources::GetFile("channel_rom_default_screen.png");
	u32 defltSize = Resources::GetFileSize("channel_rom_default_screen.png");

	// Screenshot art (screenshots/<title>.png) — also the title layer's fallback,
	// so load it once. No cover/artwork cascade: the screenshot pane shows the
	// screenshot art or the baked default screen, nothing else.
	u8 *preview = NULL;
	u32 previewSize = 0;
	char dbgPreview[300] = "";
	char dbgTitle[300] = "";
	char dbgLogo[300] = "";
	if (art)
		preview = LoadRomArtPng(header, art->screenshot, &previewSize, dbgPreview);

	// Screenshot/Title fill their panes by CROPPING to the pane aspect (object-fit:
	// cover), so wide (e.g. GBA) or tall art fills the tile without distortion
	// instead of stretching. The texture is scaled to the pane's own pixel size
	// (the icon is drawn tiny, so a source-res texture just wastes MEM2). Both panes
	// are authored 16:9 (170x96) and carry FLAG_WIDESCREEN: the crop target follows
	// the pane size, so this yields a 16:9 crop in every screen mode (cacheable --
	// no dependence on Settings.widescreen). In 16:9 the flag + anamorphic stretch
	// shows the whole thing; in 4:3 the tile scissor crops it to the centre 4:3.
	int shotW, shotH;
	if (!newBanner->GetIconPaneSize("P_Screenshot", &shotW, &shotH))
	{
		shotW = 170;
		shotH = 96;
	}
	int titleW, titleH;
	if (!newBanner->GetIconPaneSize("P_Title", &titleW, &titleH))
	{
		titleW = 170;
		titleH = 96;
	}

	// 1) Screenshot layer: preview, else the default screen. A failed decode (bad/
	//    empty art file) falls through to the default so the pane never keeps the
	//    bnr's embedded template texture.
	if (!preview || !newBanner->SetIconPngImageCropped("Screenshot.tpl", preview, previewSize, shotW, shotH))
		newBanner->SetIconPngImageCropped("Screenshot.tpl", deflt, defltSize, shotW, shotH);

	// 2) Title-screen layer: titles/<title>.png, else the screenshot, else default.
	//    Same decode-failure fall-through as the screenshot layer.
	u8 *titlePng = NULL;
	u32 titleSize = 0;
	if (art)
		titlePng = LoadRomArtPng(header, art->title, &titleSize, dbgTitle);
	bool titleOk = false;
	if (titlePng)
	{
		titleOk = newBanner->SetIconPngImageCropped("Title.tpl", titlePng, titleSize, titleW, titleH);
		free(titlePng);
	}
	if (!titleOk && preview)
		titleOk = newBanner->SetIconPngImageCropped("Title.tpl", preview, previewSize, titleW, titleH);
	if (!titleOk)
		newBanner->SetIconPngImageCropped("Title.tpl", deflt, defltSize, titleW, titleH);

	if (preview)
		free(preview);

	// 3) Game-logo layer: logos/<title>.png (aspect-padded); else the game name
	//    as text in the twin T_Gamelogo pane. Only the chosen twin stays visible.
	u8 *logoData = NULL;
	u32 logoSize = 0;
	if (art)
		logoData = LoadRomArtPng(header, art->logo, &logoSize, dbgLogo);
	bool logoOk = false;
	if (logoData)
	{
		int logoW, logoH;
		if (!newBanner->GetIconPaneSize("P_Gamelogo", &logoW, &logoH))
		{
			logoW = 128;
			logoH = 38;
		}
		logoOk = newBanner->SetIconPngImageAspect("Gamelogo.tpl", logoData, logoSize, logoW, logoH);
		free(logoData);
	}
	if (logoOk)
	{
		newBanner->SetIconPaneVisible("T_Gamelogo", false);
	}
	else
	{
		// No logo art, or it failed to decode (bad/empty file): show the game name
		// as text and hide the image pane so its template texture never bleeds.
		newBanner->SetIconText("T_Gamelogo", WrapIconTitle(GameTitles.GetTitle(header)).c_str());
		newBanner->SetIconPaneVisible("P_Gamelogo", false);
	}

	// 4) Solid black backdrop, visible behind the logo in the final stage. (The
	//    system/console badge was removed from the icon; the system icon now lives
	//    on the detail banner -- see CreateROMBanner.)
	SetIconSolid(newBanner, "Background.tpl", 0, 0, 0);

	// NB: no per-icon gprintf here. With DEBUG_TO_FILE every gprintf does a full
	// fopen("sd:/debug.txt","a")/fwrite/fclose -- the append seeks to EOF (libfat
	// walks the cluster chain) and fclose forces an SD write, both growing with the
	// file. Doing that for each of hundreds of ROM icons made generation crawl worse
	// over time (and never recover on a mode switch, since the log keeps growing) and
	// contended with the artwork PNG reads on the same card. The dbg* strings are
	// still filled above so this can be re-enabled briefly for artwork debugging.

	if (cacheable)
	{
		newBanner->SetRecorder(NULL);
		CreateSubfolder(Settings.RomBNRCachePath);
		WriteRomBannerCache(cachePath, rec.log, RBC_LAYOUT_ICON, templateId, RBC_CONTENT_REV);
	}

	return newBanner;
}

// --- ROM metadata for the detail banner (players + age rating) --------------
// The sidecar is wiitdb-shaped (<game><input players=..><rating type=.. value=..>).
// We read ratings directly (not via GameTDB) because the design maps USK/ESRB ages
// onto PEGI icons with a PEGI->USK->ESRB priority, and GameTDB models neither the
// priority nor USK. The rating icon is always a pegi_*.png; the label names the
// source board.
struct RomBannerMeta
{
	int players;             // 0 = unknown/absent (hide the players layers)
	const char *ratingPng;   // "pegi_16.png" etc., or NULL = no rating
	const char *ratingLabel; // "PEGI" / "USK" / "ESRB", or NULL
	char studioPng[80];      // matched studio-logo filename, or "" if none matched
	char publisher[80];      // raw <publisher> text (the fallback label), or ""
};

// Resolve a publisher name to a baked studio logo (data/images/logo_studio/<name>.png,
// embedded via Resources). Matching is case-insensitive (Resources::GetFileSize uses
// strcasecmp) and spaces in the name map to '_' in filenames. If the full name has no
// logo, retry with just the first word, so a sub-labelled publisher still resolves
// ("Konami Industry" -> konami.png) while a name whose full form IS baked keeps its own
// logo ("Square Enix" -> square_enix.png, not square.png). Fills `out` and returns true
// on a match; otherwise clears `out` and returns false.
static bool ResolveStudioPng(const char *publisher, char *out, size_t outSize)
{
	out[0] = '\0';
	if (!publisher || !publisher[0])
		return false;

	char name[80];
	snprintf(name, sizeof(name), "%s", publisher);
	for (char *p = name; *p; ++p)
		if (*p == ' ') *p = '_';

	snprintf(out, outSize, "%s.png", name);
	if (Resources::GetFileSize(out) > 0)
		return true;

	char *us = strchr(name, '_');  // first word only
	if (us)
	{
		*us = '\0';
		snprintf(out, outSize, "%s.png", name);
		if (Resources::GetFileSize(out) > 0)
			return true;
	}

	out[0] = '\0';
	return false;
}

static const char *PegiPngForPegi(const char *v)
{
	if (!v || !v[0]) return NULL;
	if (!strcmp(v, "3") || !strcmp(v, "4")) return "pegi_3.png";
	if (!strcmp(v, "7")) return "pegi_7.png";
	if (!strcmp(v, "12")) return "pegi_12.png";
	if (!strcmp(v, "15") || !strcmp(v, "16")) return "pegi_16.png";
	if (!strcmp(v, "18")) return "pegi_18.png";
	return NULL;
}

static const char *PegiPngForUsk(const char *v)
{
	if (!v || !v[0]) return NULL;
	if (!strcmp(v, "0")) return "pegi_3.png";
	if (!strcmp(v, "6")) return "pegi_7.png";
	if (!strcmp(v, "12")) return "pegi_12.png";
	if (!strcmp(v, "16")) return "pegi_16.png";
	if (!strcmp(v, "18")) return "pegi_18.png";
	return NULL;
}

static const char *PegiPngForEsrb(const char *v)
{
	if (!v || !v[0]) return NULL;
	if (!strcasecmp(v, "EC") || !strcasecmp(v, "E")) return "pegi_3.png";
	if (!strcasecmp(v, "E10+")) return "pegi_7.png";
	if (!strcasecmp(v, "T")) return "pegi_12.png";
	if (!strcasecmp(v, "M")) return "pegi_16.png";
	if (!strcasecmp(v, "A") || !strcasecmp(v, "AO")) return "pegi_18.png";
	return NULL;
}

static RomBannerMeta GetRomBannerMeta(const discHdr *header)
{
	RomBannerMeta m = { 0, NULL, NULL, { 0 }, { 0 } };

	char sidecar[300];
	if (!header || !RomSidecarPath(header->path, sidecar, sizeof(sidecar)))
		return m;

	pugi::xml_document doc;
	if (!doc.load_file(sidecar))
		return m;

	pugi::xml_node game = doc.child("game");
	if (!game)
		return m;

	m.players = game.child("input").attribute("players").as_int(); // 0 if absent

	// publisher -> studio logo (see ResolveStudioPng); keep the raw name for the
	// text fallback when no logo is baked.
	const char *pub = game.child_value("publisher");
	if (pub && pub[0])
	{
		snprintf(m.publisher, sizeof(m.publisher), "%s", pub);
		ResolveStudioPng(pub, m.studioPng, sizeof(m.studioPng));
	}

	// collect every rating element, then apply the PEGI->USK->ESRB priority
	const char *pegi = NULL, *usk = NULL, *esrb = NULL;
	for (pugi::xml_node r : game.children("rating"))
	{
		const char *type = r.attribute("type").value();
		const char *val = r.attribute("value").value();
		if (!strcasecmp(type, "PEGI")) pegi = val;
		else if (!strcasecmp(type, "USK")) usk = val;
		else if (!strcasecmp(type, "ESRB")) esrb = val;
	}

	if (PegiPngForPegi(pegi)) { m.ratingPng = PegiPngForPegi(pegi); m.ratingLabel = "PEGI"; }
	else if (PegiPngForUsk(usk)) { m.ratingPng = PegiPngForUsk(usk); m.ratingLabel = "USK"; }
	else if (PegiPngForEsrb(esrb)) { m.ratingPng = PegiPngForEsrb(esrb); m.ratingLabel = "ESRB"; }

	return m;
}

//! icon.png from the emulator's app directory (the DOL's folder). Caller frees.
static u8 *LoadEmulatorIcon(const RomSystem *sys, u32 *size)
{
	*size = 0;
	if (!sys || !sys->dol[0])
		return NULL;

	char path[300];
	snprintf(path, sizeof(path), "%s", sys->dol);
	char *slash = strrchr(path, '/');
	if (!slash)
		return NULL;
	slash[1] = '\0'; // keep the trailing slash, drop the DOL filename
	strncat(path, "icon.png", sizeof(path) - strlen(path) - 1);

	u8 *data = NULL;
	if (CheckFile(path))
		LoadFileToMem(path, &data, size);
	return data;
}

// --- ROM detail-banner art staleness stamp ----------------------------------
// FNV-1a over the on-disk inputs CreateROMBanner reads, folding (present, size,
// mtime) per file. An in-place art replacement (same path, new bytes) changes the
// stamp even though the .rbc header guard (id/template/contentRev) still matches,
// so the detail banner rebuilds. Only the detail banner validates this; the bulk
// grid icons stay on the manual "Clear ROM Banner Cache" model to keep their
// compose path stat-free. The folded ints are host-endian but only ever compared
// Wii-vs-Wii from the same cache, so byte order does not matter.
static void FnvFold(u64 &h, const void *data, u32 n)
{
	const u8 *p = (const u8 *)data;
	for (u32 i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001b3ULL; }
}

static void FnvFoldFile(u64 &h, const char *path)
{
	struct stat st;
	if (path && path[0] && stat(path, &st) == 0)
	{
		u8 present = 1;
		u32 sz = (u32)st.st_size;
		u32 mt = (u32)st.st_mtime;
		FnvFold(h, &present, 1);
		FnvFold(h, &sz, 4);
		FnvFold(h, &mt, 4);
	}
	else
	{
		u8 absent = 0;
		FnvFold(h, &absent, 1); // record "absent" so a later-added file flips the stamp
	}
}

// Keep this set in sync with the files CreateROMBanner actually reads. Baked
// resources (studio logos, built-in system icons, the default screen) are not
// stamped: they change only with the app binary, which RBC_CONTENT_REV covers.
static u64 ComputeRomBannerArtStamp(const discHdr *header, const RomSystem *sys, const RomArtFolders *art)
{
	u64 h = 0xcbf29ce484222325ULL; // FNV-1a 64-bit offset basis

	char artName[256];
	RomArtName(header->path, artName, sizeof(artName));
	char path[300];

	if (art)
	{
		const std::string *folders[4] = { &art->screenshot, &art->cover, &art->title, &art->logo };
		for (int i = 0; i < 4; ++i)
		{
			if (folders[i]->empty())
			{
				u8 unset = 0;
				FnvFold(h, &unset, 1);
				continue;
			}
			snprintf(path, sizeof(path), "%s%s.png", folders[i]->c_str(), artName);
			FnvFoldFile(h, path);
		}
	}

	// Emulator icon.png (same path LoadEmulatorIcon builds).
	if (sys && sys->dol[0])
	{
		snprintf(path, sizeof(path), "%s", sys->dol);
		char *slash = strrchr(path, '/');
		if (slash)
		{
			slash[1] = '\0';
			strncat(path, "icon.png", sizeof(path) - strlen(path) - 1);
			FnvFoldFile(h, path);
		}
	}

	// Custom system icon on disk (built-in icons are baked -> covered by contentRev).
	if (sys && sys->icon[0] && RomIconIsCustom(sys->icon))
		FnvFoldFile(h, sys->icon);

	// Sidecar drives players / rating / publisher / studio.
	char sidecar[300];
	if (RomSidecarPath(header->path, sidecar, sizeof(sidecar)))
		FnvFoldFile(h, sidecar);

	return h;
}

CustomBanner *OpeningBNR::CreateROMBanner(const discHdr *header)
{
	const RomSystem *sys = header ? RomConfig.GetSystemForROM(header->path) : NULL;
	const RomArtFolders *art = sys ? &GetRomArtFolders(sys) : NULL;

	u8 templateId;
	const char *bnrFile = PickRomTemplate(sys, &templateId);

	CustomBanner *banner = new CustomBanner;
	banner->LoadBanner(Resources::GetFile(bnrFile), Resources::GetFileSize(bnrFile));
	// ROM art renders with nearest-neighbour filtering (native pixel look); every
	// texture injected below -- and on cache replay -- inherits this.
	banner->SetNearestFilter(true);

	// Only touch the cache (and stat the art for its stamp) when caching is on.
	char cachePath[300];
	bool cacheable = RomBannerCachePath(header, "banner", cachePath, sizeof(cachePath));

	// Content stamp of every on-disk art input this banner reads. The detail banner
	// is composed one at a time (unlike the bulk grid icons), so it can afford to
	// stat its art and rebuild when a file was replaced in place -- the header guard
	// alone wouldn't notice (same id/template/rev). See docs/features/ROM_BANNER_CACHE.md.
	u64 artStamp = cacheable ? ComputeRomBannerArtStamp(header, sys, art) : 0;

	// Cache hit? Replay onto the fresh template (same design as CreateROMIcon), but
	// only while the art stamp still matches -- a mismatch means art changed on disk.
	if (cacheable)
	{
		BannerOpLog log;
		u64 cachedStamp = 0;
		if (ReadRomBannerCache(cachePath, log, RBC_LAYOUT_BANNER, templateId, RBC_CONTENT_REV, &cachedStamp) &&
		    cachedStamp == artStamp)
		{
			ReplayBannerOps(*banner, log, false);
			return banner;
		}
	}

	BannerOpRecorder rec;
	if (cacheable)
		banner->SetRecorder(&rec);

	const u8 *deflt = Resources::GetFile("channel_rom_default_screen.png");
	u32 defltSize = Resources::GetFileSize("channel_rom_default_screen.png");

	// 1) Screenshot: screenshots/<title>.png cropped to the pane aspect at native
	//    resolution so GX's nearest filter keeps the pixels crisp when it scales the
	//    quad to full width; else the baked default screen. Screenshot art only — no
	//    cover/artwork cascade. The pane is authored 16:9 (811x456) + FLAG_WIDESCREEN,
	//    so cropping to the pane size gives a 16:9 crop in every mode (cacheable); the
	//    flag fills the screen in 16:9 and the window scissor centre-crops it in 4:3.
	int shotW, shotH;
	if (!banner->GetBannerPaneSize("P_Screenshot", &shotW, &shotH)) { shotW = 811; shotH = 456; }
	u8 *shot = NULL;
	u32 shotSize = 0;
	if (art)
		shot = LoadRomArtPng(header, art->screenshot, &shotSize);
	if (!shot || !banner->SetBannerPngImageCroppedNative("Screenshot.tpl", shot, shotSize, shotW, shotH))
		banner->SetBannerPngImageCroppedNative("Screenshot.tpl", deflt, defltSize, shotW, shotH);
	if (shot)
		free(shot);

	// 2) Cover: covers/<title>.png, else title, else logo (all aspect-fit into the
	//    cover pane); the final fallback is the game name as text in the twin
	//    P_CoverText pane. Only the chosen twin stays visible.
	int coverW, coverH;
	if (!banner->GetBannerPaneSize("P_Cover", &coverW, &coverH)) { coverW = 180; coverH = 180; }
	bool coverOk = false;
	if (art)
	{
		const std::string *chain[3] = { &art->cover, &art->title, &art->logo };
		for (int i = 0; i < 3 && !coverOk; ++i)
		{
			u32 sz = 0;
			u8 *png = LoadRomArtPng(header, *chain[i], &sz);
			if (png)
			{
				coverOk = banner->SetBannerPngImageAspect("Cover.tpl", png, sz, coverW, coverH);
				free(png);
			}
		}
	}
	if (coverOk)
	{
		banner->SetBannerPaneVisible("P_CoverText", false);
	}
	else
	{
		// No cover/title/logo art (or all failed to decode): show the game name as
		// text and hide the image pane so its template texture never bleeds.
		banner->SetBannerPaneVisible("P_Cover", false);
		banner->SetBannerPaneVisible("P_CoverText", true);
		banner->SetBannerText("P_CoverText", WrapBannerTitle(GameTitles.GetTitle(header)).c_str());
	}

	// 3) Emulator logo: icon.png from the emulator's app dir, aspect-fit; hide if absent.
	int emuW, emuH;
	if (!banner->GetBannerPaneSize("P_EmuLogo", &emuW, &emuH)) { emuW = 95; emuH = 36; }
	u32 emuSize = 0;
	u8 *emu = LoadEmulatorIcon(sys, &emuSize);
	bool emuOk = false;
	if (emu)
	{
		emuOk = banner->SetBannerPngImageAspect("EmuLogo.tpl", emu, emuSize, emuW, emuH);
		free(emu);
	}
	if (!emuOk)
		banner->SetBannerPaneVisible("P_EmuLogo", false);

	RomBannerMeta meta = GetRomBannerMeta(header);

	// Publisher/studio logo: data/images/logo_studio/<name>.png (baked into the app;
	// see ResolveStudioPng for the matching rules). Falls back to the publisher name
	// as text in the twin P_StudioText pane; both hidden if there's no publisher.
	bool studioOk = false;
	if (meta.studioPng[0] && Resources::GetFileSize(meta.studioPng) > 0)
	{
		int stW, stH;
		if (!banner->GetBannerPaneSize("P_Studio", &stW, &stH)) { stW = 130; stH = 50; }
		// Top-left anchor: the P_Studio pane is left/top aligned (to the leftmost star
		// + PEGI top), so pad the fitted logo on the right/bottom only -- otherwise the
		// centred pad would float the logo away from that corner.
		studioOk = banner->SetBannerPngImageAspect("Studio.tpl",
			Resources::GetFile(meta.studioPng), Resources::GetFileSize(meta.studioPng), stW, stH, true);
	}
	if (studioOk)
	{
		banner->SetBannerPaneVisible("P_StudioText", false);
	}
	else
	{
		banner->SetBannerPaneVisible("P_Studio", false);
		if (meta.publisher[0])
		{
			banner->SetBannerPaneVisible("P_StudioText", true);
			banner->SetBannerText("P_StudioText", WrapBannerTitle(meta.publisher).c_str());
		}
		else
			banner->SetBannerPaneVisible("P_StudioText", false);
	}

	// 4/5) Players icon (wiimote1-4.png) + its black backing, only if known.
	if (meta.players >= 1)
	{
		int pc = meta.players > 4 ? 4 : meta.players;
		char wm[16];
		snprintf(wm, sizeof(wm), "wiimote%d.png", pc);
		banner->SetBannerPngImage("Players.tpl", Resources::GetFile(wm), Resources::GetFileSize(wm));
	}
	else
	{
		banner->SetBannerPaneVisible("P_PlayersBG", false);
		banner->SetBannerPaneVisible("P_Players", false);
	}

	// 6/7/8) Rating icon (pegi_*.png) + black bar + source label, only if rated.
	if (meta.ratingPng)
	{
		banner->SetBannerPngImage("Rating.tpl", Resources::GetFile(meta.ratingPng), Resources::GetFileSize(meta.ratingPng));
		banner->SetBannerText("P_RateLabel", meta.ratingLabel);
	}
	else
	{
		banner->SetBannerPaneVisible("P_Rating", false);
		banner->SetBannerPaneVisible("P_RateLabelBg", false);
		banner->SetBannerPaneVisible("P_RateLabel", false);
	}

	// System-icon badge, aspect-fit on a 40%-black backing. The icon is either a
	// built-in resource (data/images/icon_system/<icon>.png, baked into the app
	// and matched case-insensitively like the studio logos) or a custom PNG on
	// disk (sys->icon holds a path). Both panes hidden if there's no system or no
	// usable icon.
	bool sysOk = false;
	if (sys && sys->icon[0])
	{
		int siW, siH;
		if (!banner->GetBannerPaneSize("P_SystemIcon", &siW, &siH)) { siW = 64; siH = 64; }

		if (RomIconIsCustom(sys->icon))
		{
			// Custom icon: load the PNG from disk (malloc'd; free after use).
			u8 *icoBuf = NULL;
			u32 icoSize = 0;
			if (LoadFileToMem(sys->icon, &icoBuf, &icoSize) == 1 && icoBuf && icoSize > 0)
			{
				sysOk = banner->SetBannerPngImageAspect("SystemIcon.tpl", icoBuf, icoSize, siW, siH);
				free(icoBuf);
			}
		}
		else
		{
			// Built-in icon baked into the app.
			char icoPng[48];
			snprintf(icoPng, sizeof(icoPng), "%s.png", sys->icon);
			if (Resources::GetFileSize(icoPng) > 0)
				sysOk = banner->SetBannerPngImageAspect("SystemIcon.tpl",
					Resources::GetFile(icoPng), Resources::GetFileSize(icoPng), siW, siH);
		}
	}
	if (!sysOk)
	{
		banner->SetBannerPaneVisible("P_SystemIcon", false);
		banner->SetBannerPaneVisible("P_SystemIconBG", false);
	}

	if (cacheable)
	{
		banner->SetRecorder(NULL);
		CreateSubfolder(Settings.RomBNRCachePath);
		WriteRomBannerCache(cachePath, rec.log, RBC_LAYOUT_BANNER, templateId, RBC_CONTENT_REV, artStamp);
	}

	return banner;
}
