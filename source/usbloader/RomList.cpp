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
#include <ctype.h>
#include <dirent.h>

#include "RomList.h"
#include "RomID.h"
#include "settings/CRomConfig.h"
#include "settings/CSettings.h"
#include "settings/CGameStatistics.h"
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
	variantGroups.clear();
	pathToGroupKey.clear();
}

// --- Regional-variant grouping helpers (see docs/features/ROM_LAUNCHER.md §11) --
//
// Title normalization lives in RomID (RomNormalizeTitle): it is written into the
// minimal sidecar's <title> at generation AND re-applied here at scan time as the
// canonical, self-healing group key, so one set of rules serves both.

// The per-variant label shown in the detail banner: the first parenthesized tag
// of the filename ("Zelda (USA).sfc" -> "USA"), else the filename without ext.
static void RomVariantLabel(const char *rompath, std::string &out)
{
	const char *base = strrchr(rompath, '/');
	base = base ? base + 1 : rompath;

	const char *op = strchr(base, '(');
	if (op)
	{
		const char *cp = strchr(op, ')');
		if (cp && cp > op + 1)
		{
			out.assign(op + 1, cp - (op + 1));
			return;
		}
	}

	std::string s(base);
	size_t dot = s.rfind('.');
	if (dot != std::string::npos)
		s.erase(dot);
	out = s;
}

// Preference order for auto-picking a group's active variant when none is set
// (lower = preferred). Purely the initial default — once a user picks a variant
// it sticks. Substring match on the lower-cased region label.
static int RomRegionRank(const std::string &label)
{
	std::string l;
	for (size_t i = 0; i < label.size(); ++i)
		l += (char)tolower((unsigned char)label[i]);

	if (l.find("germany") != std::string::npos) return 0;
	if (l.find("europe")  != std::string::npos) return 1;
	if (l.find("world")   != std::string::npos) return 2;
	if (l.find("usa")     != std::string::npos) return 3;
	if (l.find("japan")   != std::string::npos) return 4;
	return 5;
}

const std::vector<RomVariant> *RomList::GetVariants(const struct discHdr *header)
{
	if (!header)
		return NULL;

	std::map<std::string, std::string>::iterator g = pathToGroupKey.find(header->path);
	if (g == pathToGroupKey.end())
		return NULL;

	std::map<std::string, std::vector<RomVariant> >::iterator v = variantGroups.find(g->second);
	if (v == variantGroups.end() || v->second.size() < 2)
		return NULL;

	return &v->second;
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
	std::vector<char> activeVec;  // sidecar <activevariant> flag (grouping)
	std::vector<int> sysVec;      // owning system index (grouping is per-system)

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
			activeVec.push_back(0);
			sysVec.push_back((int)s);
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
		bool active = false;
		if (useCache && cache.Lookup(header.path, id, title, players, archived, active))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated in the header
			if (!title.empty())
				snprintf(header.title, sizeof(header.title), "%s", title.c_str());
			playersVec[i] = players;
			archivedVec[i] = archived ? 1 : 0;
			activeVec[i] = active ? 1 : 0;
			// The cache is (re)built in a single pass after grouping below, which
			// may reconcile the active flag — so it is not Add()ed here.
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
		bool active = false;
		if (ResolveRomGameID(header.path, name, id, &sidecarTitle, &didHash, &players, &archived, &active))
		{
			memcpy(header.id, id, 6); // id[6] is not null-terminated
			// Prefer the sidecar's canonical title over the raw filename.
			if (!sidecarTitle.empty())
				snprintf(header.title, sizeof(header.title), "%s", sidecarTitle.c_str());
			playersVec[i] = players;
			archivedVec[i] = archived ? 1 : 0;
			activeVec[i] = active ? 1 : 0;
			// cache.Add is deferred to the single post-grouping pass below.
		}

		if (didHash)
			ShowProgress(++hashed, toHash);
	}

	if (toHash > 0)
		ProgressStop();

	// --- Regional-variant grouping + shared-state reconcile (docs §11) ---------
	// With grouping on, ROMs that normalize to the same title within one system
	// are variants of one game: only the active variant is shown, and favourite
	// rank + play count are kept in sync across the group (max-merge, idempotent).
	std::vector<char> hiddenVec(scanned.size(), 0);
	variantGroups.clear();
	pathToGroupKey.clear();
	bool statsDirty = false;

	if (Settings.RomGroupVariants)
	{
		std::map<std::string, std::vector<u32> > buckets;
		for (u32 i = 0; i < scanned.size(); ++i)
		{
			char norm[64];
			RomNormalizeTitle(scanned[i].title, norm, sizeof(norm));
			char pfx[16];
			snprintf(pfx, sizeof(pfx), "%d\x1f", sysVec[i]);
			std::string key = pfx;
			for (const char *p = norm; *p; ++p)
				key += (char)tolower((unsigned char)*p);
			buckets[key].push_back(i);
		}

		for (std::map<std::string, std::vector<u32> >::iterator it = buckets.begin();
		     it != buckets.end(); ++it)
		{
			std::vector<u32> &mem = it->second;
			if (mem.size() < 2)
				continue; // a lone game is shown as-is (never hidden or normalized)

			// 1. Sync favourite rank + play count to the group max. Idempotent, so
			//    it self-heals a newly added (0/0) variant or an out-of-band edit.
			int maxRank = 0, maxPlay = 0;
			for (u32 k = 0; k < mem.size(); ++k)
			{
				struct discHdr &h = scanned[mem[k]];
				if (!h.id[0])
					continue;
				char id[7]; memcpy(id, h.id, 6); id[6] = '\0';
				int r = GameStatistics.GetFavoriteRank(id);
				int p = GameStatistics.GetPlayCount(id);
				if (r > maxRank) maxRank = r;
				if (p > maxPlay) maxPlay = p;
			}
			for (u32 k = 0; k < mem.size(); ++k)
			{
				struct discHdr &h = scanned[mem[k]];
				if (!h.id[0])
					continue;
				char id[7]; memcpy(id, h.id, 6); id[6] = '\0';
				if (GameStatistics.GetFavoriteRank(id) != maxRank)
				{ GameStatistics.SetFavoriteRank(id, maxRank); statsDirty = true; }
				if (GameStatistics.GetPlayCount(id) != maxPlay)
				{ GameStatistics.SetPlayCount(id, maxPlay); statsDirty = true; }
			}

			// 2. Reconcile the active flag: exactly one member must be active.
			//    Keep an existing single choice; otherwise pick deterministically
			//    (region preference, then filename) so the pick is stable across
			//    boots. This also promotes a survivor if the old active was removed.
			int activeCount = 0, onlyActive = -1;
			for (u32 k = 0; k < mem.size(); ++k)
				if (activeVec[mem[k]]) { ++activeCount; onlyActive = (int)mem[k]; }

			int chosen;
			if (activeCount == 1)
			{
				chosen = onlyActive;
			}
			else
			{
				chosen = (int)mem[0];
				std::string bestLbl; RomVariantLabel(scanned[chosen].path, bestLbl);
				int bestRank = RomRegionRank(bestLbl);
				for (u32 k = 1; k < mem.size(); ++k)
				{
					std::string lbl; RomVariantLabel(scanned[mem[k]].path, lbl);
					int rnk = RomRegionRank(lbl);
					if (rnk < bestRank ||
					    (rnk == bestRank && strcasecmp(scanned[mem[k]].path, scanned[chosen].path) < 0))
					{ chosen = (int)mem[k]; bestRank = rnk; }
				}
			}

			// Apply: write the durable sidecar only where the flag actually flips.
			for (u32 k = 0; k < mem.size(); ++k)
			{
				u32 idx = mem[k];
				bool shouldActive = ((int)idx == chosen);
				if ((activeVec[idx] != 0) != shouldActive)
				{
					RomSetActiveVariant(scanned[idx].path, shouldActive);
					activeVec[idx] = shouldActive ? 1 : 0;
				}
				hiddenVec[idx] = shouldActive ? 0 : 1;
			}

			// 3. Record the variant list for the detail banner (keyed by every
			//    member path so GetVariants resolves from the shown header).
			std::vector<RomVariant> vs;
			for (u32 k = 0; k < mem.size(); ++k)
			{
				u32 idx = mem[k];
				RomVariant v;
				v.path = scanned[idx].path;
				memcpy(v.id, scanned[idx].id, 6); v.id[6] = '\0';
				v.archived = archivedVec[idx] != 0;
				RomVariantLabel(scanned[idx].path, v.label);
				vs.push_back(v);
				pathToGroupKey[scanned[idx].path] = it->first;
			}
			variantGroups[it->first] = vs;
		}
	}

	// Build the display list: a ROM is shown when its archived state matches the
	// current mode AND it is not a hidden (non-active) variant of a group. EVERY
	// ROM is still recorded in the cache (so removed ROMs drop out and warm boots
	// know each variant's active flag). GameTitles id->title/players is registered
	// for displayed entries only (hidden/archived ROMs need no sort row).
	const bool archiveMode = (Settings.RomArchiveMode != 0);
	for (u32 i = 0; i < scanned.size(); ++i)
	{
		struct discHdr &header = scanned[i];

		if (useCache)
		{
			char id[7]; memcpy(id, header.id, 6); id[6] = '\0';
			cache.Add(header.path, id, header.title, playersVec[i],
			          archivedVec[i] != 0, activeVec[i] != 0);
		}

		if ((archivedVec[i] != 0) != archiveMode)
			continue;
		if (hiddenVec[i])
			continue;

		// The active variant of a group shows the normalized (region-tag-free)
		// name in the grid; the per-variant label lives in the detail banner.
		if (pathToGroupKey.find(header.path) != pathToGroupKey.end())
		{
			char norm[64];
			RomNormalizeTitle(header.title, norm, sizeof(norm));
			snprintf(header.title, sizeof(header.title), "%s", norm);
		}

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

	// Persist any stats the group-sync changed (guarded so a settled, in-sync
	// library never rewrites the stats file on a plain browse).
	if (statsDirty)
		GameStatistics.Save();

	gprintf("LoadROMList: %u ROM(s) shown of %u scanned (%u hashed, archive mode %s)\n",
	        (unsigned int)HeaderList.size(), (unsigned int)scanned.size(),
	        (unsigned int)hashed, archiveMode ? "ON" : "off");
}

int RomList::ArchiveBulk(BulkArchive mode)
{
	// Operates on EVERY ROM on disk (both archived and not), independent of the
	// current display mode — archived ROMs stay in their folders, so readdir
	// sees them either way. Flips the durable sidecar flag per ROM and batches
	// the title-cache fast-path updates into a single rewrite at the end.
	CRomTitlesCache cache;
	const bool useCache = (Settings.CacheTitles != 0);
	if (useCache)
		cache.Load(Settings.titlestxt_path);

	// Pre-count for the progress bar (cheap: readdir only, no per-file stat()).
	u32 total = 0;
	for (u32 s = 0; s < RomConfig.Count(); ++s)
	{
		const RomSystem *sys = RomConfig.GetSystem(s);
		if (!sys || sys->roms_path[0] == '\0')
			continue;
		DIR *d = opendir(sys->roms_path);
		if (!d)
			continue;
		struct dirent *e;
		while ((e = readdir(d)) != 0)
			if (e->d_name[0] != '.' && isRomFile(e->d_name))
				++total;
		closedir(d);
	}

	if (total > 0)
		StartProgress(tr("Updating archive..."), "", "", false, false);

	int changed = 0;
	u32 done = 0;
	for (u32 s = 0; s < RomConfig.Count(); ++s)
	{
		const RomSystem *sys = RomConfig.GetSystem(s);
		if (!sys || sys->roms_path[0] == '\0')
			continue;

		size_t len = strlen(sys->roms_path);
		const char *sep = (len > 0 && sys->roms_path[len - 1] == '/') ? "" : "/";

		DIR *dir_iter = opendir(sys->roms_path);
		if (!dir_iter)
			continue;

		struct dirent *dirent;
		while ((dirent = readdir(dir_iter)) != 0)
		{
			const char *name = dirent->d_name;
			if (name[0] == '.' || !isRomFile(name))
				continue;

			if (total > 0)
				ShowProgress(++done, total);

			char path[300];
			snprintf(path, sizeof(path), "%s%s%s", sys->roms_path, sep, name);

			// Resolve id + current archived state (cache first, else sidecar).
			char id[7];
			std::string title;
			int players = 1;
			bool archived = false;
			bool active = false;
			bool haveId = false;
			if (useCache && cache.Lookup(path, id, title, players, archived, active))
				haveId = true;
			else
			{
				bool didHash = false;
				if (ResolveRomGameID(path, name, id, &title, &didHash, &players, &archived, &active))
					haveId = true;
			}

			// Decide the new state. The RATED variants need the id to read the
			// favorite star rank; without one they leave the ROM unchanged.
			bool newState = archived;
			switch (mode)
			{
				case BULK_ARCHIVE_ALL:   newState = true;  break;
				case BULK_UNARCHIVE_ALL: newState = false; break;
				case BULK_ARCHIVE_UNRATED:
					if (haveId && GameStatistics.GetFavoriteRank(id) == 0)
						newState = true;
					break;
				case BULK_UNARCHIVE_RATED:
					if (haveId && GameStatistics.GetFavoriteRank(id) > 0)
						newState = false;
					break;
			}

			if (newState == archived)
				continue;

			if (RomSetArchived(path, newState))
			{
				if (useCache)
					cache.FlipArchived(path, newState); // in-memory; committed below
				++changed;
			}
		}
		closedir(dir_iter);
	}

	if (total > 0)
		ProgressStop();

	if (useCache)
		cache.Commit(Settings.titlestxt_path); // single rewrite

	clear(); // next browse rebuilds the filtered list

	gprintf("RomList::ArchiveBulk: mode %d, %d ROM(s) changed of %u\n",
	        (int)mode, changed, (unsigned int)total);
	return changed;
}
