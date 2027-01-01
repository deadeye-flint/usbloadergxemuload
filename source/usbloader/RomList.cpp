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

	// Every ROM on disk is scanned into `scanned` (and always recorded in the
	// cache), but only those whose archived state matches the current mode are
	// appended to HeaderList below — the display list is filtered, the library
	// is not. Archived ROMs stay in their folders, so readdir sees them either
	// way. `players`/`archived` are parallel to `scanned` (discHdr has no slot
	// for them) and feed the cache + the GameTitles registration of survivors.
	std::vector<struct discHdr> scanned;
	std::vector<int> playersVec;
	std::vector<char> archivedVec;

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

			scanned.push_back(header);
			playersVec.push_back(1);
			archivedVec.push_back(0);
			++systemCount;
		}

		closedir(dir_iter);

		gprintf("LoadROMList: [%s] found %u ROM(s) in '%s'\n",
		        sys->name, (unsigned int)systemCount, sys->roms_path);
	}

	// Resolve each ROM's content-addressed game ID plus the other values the
	// list needs: display title, player count, and the archived flag. With
	// "Cache Titles" on these are persisted in RomTitlesCache.bin (next to the
	// Wii TitlesCache), so a settled library needs neither a sidecar parse nor a
	// hash on later boots. Covers key off the filename, so the list is fully
	// served from the cache; the sidecar's richer metadata is only parsed when a
	// game's banner is shown.
	CRomTitlesCache cache;
	const bool useCache = (Settings.CacheTitles != 0);
	if (useCache)
		cache.Load(Settings.titlestxt_path);

	std::vector<char> resolved(scanned.size(), 0);

	// First pass: serve cache hits by path. No per-file stat() — the cache is
	// trusted as long as the filename is still present (the readdir above already
	// told us that), so a warm boot does zero stat()s. The cost is that an
	// in-place replacement under the same filename isn't noticed until the cache
	// is cleared; see docs/features/ROM_IDS_AND_METADATA.md §3. Pre-count only the
	// ROMs that will actually hash (cache miss AND no sidecar) so the progress bar
	// is sized to the slow subset. Hashing a 32MB GBA ROM is ~1-2s off USB/SD.
	u32 toHash = 0;
	for (u32 i = 0; i < scanned.size(); ++i)
	{
		struct discHdr &header = scanned[i];

		char id[7];
		std::string title;
		int players = 1;
		bool archived = false;
		if (useCache && cache.Lookup(header.path, id, title, players, archived))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated in the header
			if (!title.empty())
				snprintf(header.title, sizeof(header.title), "%s", title.c_str());
			playersVec[i] = players;
			archivedVec[i] = archived ? 1 : 0;
			// The cache always holds every ROM (archived or not), regardless of
			// the display mode; the mode only filters HeaderList below.
			cache.Add(header.path, id, header.title, players, archived);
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
	for (u32 i = 0; i < scanned.size(); ++i)
	{
		if (resolved[i])
			continue;

		struct discHdr &header = scanned[i];
		const char *name = strrchr(header.path, '/');
		name = name ? name + 1 : header.path;

		char id[7];
		std::string sidecarTitle;
		bool didHash = false;
		int players = 1;
		bool archived = false;
		if (ResolveRomGameID(header.path, name, id, &sidecarTitle, &didHash, &players, &archived))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated
			// Prefer the sidecar's canonical title over the raw filename.
			if (!sidecarTitle.empty())
				snprintf(header.title, sizeof(header.title), "%s", sidecarTitle.c_str());
			playersVec[i] = players;
			archivedVec[i] = archived ? 1 : 0;
			if (useCache)
				cache.Add(header.path, id, header.title, players, archived);
		}

		if (didHash)
			ShowProgress(++hashed, toHash);
	}

	if (toHash > 0)
		ProgressStop();

	// Build the display list: only the ROMs whose archived state matches the
	// current mode. Normal mode (Settings.RomArchiveMode == 0) shows unarchived
	// ROMs; archive mode shows only archived ones. GameTitles id->title/players
	// is registered for displayed entries only (hidden ROMs need no sort row).
	const bool archiveMode = (Settings.RomArchiveMode != 0);
	for (u32 i = 0; i < scanned.size(); ++i)
	{
		if ((archivedVec[i] != 0) != archiveMode)
			continue;

		struct discHdr &header = scanned[i];
		// Register id->players so the "players" sort works (it reads GameTitles).
		// A CRC-derived id always starts 'a'-'e' (nonzero); a zero first byte
		// means resolution hard-failed, so skip registration (GetTitle falls back
		// to header->title) — matching the pre-archive behaviour.
		if (header.id[0])
		{
			char id[7];
			memcpy(id, header.id, 6);
			id[6] = '\0';
			GameTitles.SetGameTitle(id, header.title, TITLETYPE_DEFAULT, "NULL", -1, playersVec[i]);
		}
		HeaderList.push_back(header);
	}

	// We appended ROM id->title/players rows to GameTitles above; restore the
	// by-GameID ordering its binary-search GetTitle() relies on.
	GameTitles.SortTitleList();

	if (useCache)
		cache.Save(Settings.titlestxt_path);

	gprintf("LoadROMList: %u ROM(s) shown of %u scanned (%u hashed, archive mode %s)\n",
	        (unsigned int)HeaderList.size(), (unsigned int)scanned.size(),
	        (unsigned int)hashed, archiveMode ? "ON" : "off");
}
