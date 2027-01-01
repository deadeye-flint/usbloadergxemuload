/****************************************************************************
 * ROM launcher game list.
 *
 * Extracted from GameList so the ROM source sits alongside GCGames / Channels
 * as its own owner, rather than sharing GameList's Wii-disc container. GameList
 * only references it (GetGameListHeaders, MODE_ROMS).
 ***************************************************************************/
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <dirent.h>

#include "RomList.h"
#include "RomID.h"
#include "settings/CRomConfig.h"
#include "settings/CSettings.h"
#include "settings/GameTitles.h"
#include "settings/RomTitlesCache.h"
#include "settings/SettingsEnums.h"
#include "prompts/ProgressWindow.h"
#include "language/gettext.h"
#include "gecko.h"

RomList *RomList::instance = NULL;

bool RomList::isRomFile(const char *filename)
{
	const char *ext = strrchr(filename, '.');
	if (!ext)
		return false;
	ext++;

	// Extensions handled by the four confirmed GX emulators
	// (Snes9x GX, FCE Ultra GX, VBA GX, Genesis Plus GX), plus zip.
	static const char *romExts[] = {
		"sfc", "smc", "fig", "swc",                 // SNES
		"nes", "fds", "unf", "unif", "nez",         // NES
		"gb", "gbc", "sgb", "gba", "agb",           // Game Boy / GBA
		"md", "smd", "gen", "bin", "sms", "gg", "sg", // Genesis / SMS / GG
		"zip",
		NULL
	};

	for (int i = 0; romExts[i] != NULL; ++i)
	{
		if (strcasecmp(ext, romExts[i]) == 0)
			return true;
	}

	return false;
}

std::vector<struct discHdr> & RomList::GetHeaders(void)
{
	if (HeaderList.empty())
		LoadROMList();

	return HeaderList;
}

void RomList::clear(void)
{
	HeaderList.clear();
	std::vector<struct discHdr>().swap(HeaderList);
}

void RomList::LoadROMList(void)
{
	HeaderList.clear();
	std::vector<struct discHdr>().swap(HeaderList);

	gprintf("LoadROMList: %u system(s) configured\n", (unsigned int)RomConfig.Count());

	for (u32 s = 0; s < RomConfig.Count(); ++s)
	{
		const RomSystem *sys = RomConfig.GetSystem(s);
		if (!sys || sys->roms_path[0] == '\0')
		{
			gprintf("LoadROMList: system %u skipped (no roms path)\n", (unsigned int)s);
			continue;
		}

		// roms_path may or may not end with a slash
		size_t len = strlen(sys->roms_path);
		const char *sep = (len > 0 && sys->roms_path[len - 1] == '/') ? "" : "/";

		DIR *dir_iter = opendir(sys->roms_path);
		if (!dir_iter)
		{
			gprintf("LoadROMList: [%s] could not open dir '%s'\n", sys->name, sys->roms_path);
			continue;
		}

		u32 systemCount = 0;
		struct dirent *dirent;
		while ((dirent = readdir(dir_iter)) != 0)
		{
			const char *name = dirent->d_name;

			if (name[0] == '.')
				continue;
			if (!isRomFile(name))
				continue;

			struct discHdr header;
			memset(&header, 0, sizeof(header));

			header.type = TYPE_GAME_ROM;

			// Title = filename without extension
			char title[64];
			snprintf(title, sizeof(title), "%s", name);
			char *dot = strrchr(title, '.');
			if (dot)
				*dot = '\0';
			snprintf(header.title, sizeof(header.title), "%s", title);

			// The 6-byte ID is a CRC32-derived base-62 code resolved below (from
			// the ROM's content, via its sidecar XML). It keys per-game state —
			// play count, favorite/star rank — so it must be content-stable.

			// Full path to the ROM file lives directly in the header
			snprintf(header.path, sizeof(header.path), "%s%s%s", sys->roms_path, sep, name);

			HeaderList.push_back(header);
			++systemCount;
		}

		closedir(dir_iter);

		gprintf("LoadROMList: [%s] found %u ROM(s) in '%s'\n",
		        sys->name, (unsigned int)systemCount, sys->roms_path);
	}

	// Resolve each ROM's content-addressed game ID plus the two other values the
	// list needs: display title and player count. With "Cache Titles" on these
	// are persisted in RomTitlesCache.bin (next to the Wii TitlesCache), so a
	// settled library needs neither a sidecar parse nor a hash on later boots.
	// Covers key off the filename, so the list is fully served from the cache;
	// the sidecar's richer metadata is only parsed when a game's banner is shown.
	CRomTitlesCache cache;
	const bool useCache = (Settings.CacheTitles != 0);
	if (useCache)
		cache.Load(Settings.titlestxt_path);

	std::vector<char> resolved(HeaderList.size(), 0);

	// First pass: serve cache hits by path. No per-file stat() — the cache is
	// trusted as long as the filename is still present (the readdir above already
	// told us that), so a warm boot does zero stat()s. The cost is that an
	// in-place replacement under the same filename isn't noticed until the cache
	// is cleared; see docs/features/ROM_IDS_AND_METADATA.md §3. Pre-count only the
	// ROMs that will actually hash (cache miss AND no sidecar) so the progress bar
	// is sized to the slow subset. Hashing a 32MB GBA ROM is ~1-2s off USB/SD.
	u32 toHash = 0;
	for (u32 i = 0; i < HeaderList.size(); ++i)
	{
		struct discHdr &header = HeaderList[i];

		char id[7];
		std::string title;
		int players = 1;
		if (useCache && cache.Lookup(header.path, id, title, players))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated in the header
			if (!title.empty())
				snprintf(header.title, sizeof(header.title), "%s", title.c_str());
			// Register id->players so the "players" sort works (it reads GameTitles).
			GameTitles.SetGameTitle(id, header.title, TITLETYPE_DEFAULT, "NULL", -1, players);
			cache.Add(header.path, id, header.title, players);
			resolved[i] = 1;
			continue;
		}

		if (!RomSidecarExists(header.path))
			++toHash;
	}

	if (toHash > 0)
		StartProgress(tr("Generating game IDs..."), "", "", false, false);

	// Second pass: resolve whatever the cache couldn't (sidecar read, else hash).
	u32 hashed = 0;
	for (u32 i = 0; i < HeaderList.size(); ++i)
	{
		if (resolved[i])
			continue;

		struct discHdr &header = HeaderList[i];
		const char *name = strrchr(header.path, '/');
		name = name ? name + 1 : header.path;

		char id[7];
		std::string sidecarTitle;
		bool didHash = false;
		int players = 1;
		if (ResolveRomGameID(header.path, name, id, &sidecarTitle, &didHash, &players))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated
			// Prefer the sidecar's canonical title over the raw filename.
			if (!sidecarTitle.empty())
				snprintf(header.title, sizeof(header.title), "%s", sidecarTitle.c_str());
			GameTitles.SetGameTitle(id, header.title, TITLETYPE_DEFAULT, "NULL", -1, players);
			if (useCache)
				cache.Add(header.path, id, header.title, players);
		}

		if (didHash)
			ShowProgress(++hashed, toHash);
	}

	if (toHash > 0)
		ProgressStop();

	// We appended ROM id->title/players rows to GameTitles above; restore the
	// by-GameID ordering its binary-search GetTitle() relies on.
	GameTitles.SortTitleList();

	if (useCache)
		cache.Save(Settings.titlestxt_path);

	gprintf("LoadROMList: %u ROM(s) total (%u hashed)\n",
	        (unsigned int)HeaderList.size(), (unsigned int)hashed);
}
