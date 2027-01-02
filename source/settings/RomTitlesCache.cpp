#include <stdio.h>
#include <string.h>

#include "RomTitlesCache.h"
#include "gecko.h"

// Bumped if the record layout changes; a mismatch discards the whole file.
// v2 dropped the per-ROM Size token (path-presence is now the only validity
// test), so a v1 file is discarded and rebuilt once on the next boot.
// v3 added the Archived flag (the fast path for the sidecar's <archived>
// element); a v2 file is discarded and re-resolved once from the sidecars.
// v4 added the Active flag (the fast path for the sidecar's <activevariant>
// element); a v3 file is discarded and re-resolved once from the sidecars.
#define ROM_CACHE_VERSION 4

void CRomTitlesCache::CachePath(const char *dir, std::string &out)
{
	out = dir ? dir : "";
	if (out.empty() || out[out.size() - 1] != '/')
		out += '/';
	out += "RomTitlesCache.bin";
}

void CRomTitlesCache::Load(const char *dir)
{
	Old.clear();
	New.clear();
	dirty = false;

	std::string path;
	CachePath(dir, path);

	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		return;

	u32 version = 0;
	u32 count = 0;
	if (fread(&version, 1, 4, f) != 4 || version != ROM_CACHE_VERSION ||
		fread(&count, 1, 4, f) != 4)
	{
		fclose(f);
		return;
	}

	for (u32 i = 0; i < count; ++i)
	{
		RomCacheEntry e;
		if (fread(&e, 1, sizeof(e), f) != sizeof(e))
			break;
		e.Path[sizeof(e.Path) - 1] = '\0';
		e.GameID[sizeof(e.GameID) - 1] = '\0';
		e.Title[sizeof(e.Title) - 1] = '\0';
		Old[e.Path] = e;
	}

	fclose(f);

	gprintf("RomTitlesCache: loaded %u entry(s) from '%s'\n",
	        (unsigned int)Old.size(), path.c_str());
}

bool CRomTitlesCache::Lookup(const char *rompath, char *id, std::string &title, int &players, bool &archived, bool &active)
{
	if (!rompath)
		return false;

	std::map<std::string, RomCacheEntry>::iterator it = Old.find(rompath);
	if (it == Old.end())
		return false;

	memcpy(id, it->second.GameID, 6);
	id[6] = '\0';
	title = it->second.Title;
	players = it->second.Players > 0 ? it->second.Players : 1;
	archived = it->second.Archived != 0;
	active = it->second.Active != 0;
	return true;
}

void CRomTitlesCache::Add(const char *rompath, const char *id, const char *title, int players, bool archived, bool active)
{
	if (!rompath || !id)
		return;

	RomCacheEntry e;
	memset(&e, 0, sizeof(e));
	snprintf(e.Path, sizeof(e.Path), "%s", rompath);
	snprintf(e.GameID, sizeof(e.GameID), "%s", id);
	snprintf(e.Title, sizeof(e.Title), "%s", title ? title : "");
	e.Players = players > 0 ? players : 1;
	e.Archived = archived ? 1 : 0;
	e.Active = active ? 1 : 0;

	New.push_back(e);

	// Dirty if this ROM is new, or its id/title/players/archived/active changed.
	std::map<std::string, RomCacheEntry>::iterator it = Old.find(rompath);
	if (it == Old.end() ||
		memcmp(it->second.GameID, e.GameID, sizeof(e.GameID)) != 0 ||
		it->second.Players != e.Players ||
		it->second.Archived != e.Archived ||
		it->second.Active != e.Active ||
		strncmp(it->second.Title, e.Title, sizeof(e.Title)) != 0)
	{
		dirty = true;
	}
}

void CRomTitlesCache::SetArchived(const char *dir, const char *rompath, bool archived)
{
	// Load the single cache file, flip the one record, and write it back. The
	// next scan then serves this ROM as a pure cache hit with the updated flag
	// (no sidecar re-read), staying consistent with the durable sidecar.
	Load(dir);
	FlipArchived(rompath, archived);
	Commit(dir);
}

void CRomTitlesCache::FlipArchived(const char *rompath, bool archived)
{
	if (!rompath)
		return;

	std::map<std::string, RomCacheEntry>::iterator it = Old.find(rompath);
	if (it == Old.end())
		return; // not cached yet — the next scan resolves it from the sidecar

	if ((it->second.Archived != 0) == archived)
		return; // already in sync

	it->second.Archived = archived ? 1 : 0;
	dirty = true;
}

void CRomTitlesCache::SetActiveSwitch(const char *dir, const char *oldActivePath, const char *newActivePath)
{
	// Mirror the two <activevariant> sidecar writes in the cache fast path so the
	// next scan serves both ROMs as pure cache hits with the new active variant.
	Load(dir);
	FlipActive(oldActivePath, false);
	FlipActive(newActivePath, true);
	Commit(dir);
}

void CRomTitlesCache::FlipActive(const char *rompath, bool active)
{
	if (!rompath)
		return;

	std::map<std::string, RomCacheEntry>::iterator it = Old.find(rompath);
	if (it == Old.end())
		return; // not cached yet — the next scan resolves it from the sidecar

	if ((it->second.Active != 0) == active)
		return; // already in sync

	it->second.Active = active ? 1 : 0;
	dirty = true;
}

void CRomTitlesCache::Commit(const char *dir)
{
	if (!dirty)
		return;

	// Rewrite the whole file from the loaded snapshot (with the flipped flags).
	New.clear();
	for (std::map<std::string, RomCacheEntry>::iterator i = Old.begin(); i != Old.end(); ++i)
		New.push_back(i->second);
	Save(dir);
}

void CRomTitlesCache::Save(const char *dir)
{
	// A smaller current set than the loaded one means ROMs were removed.
	if (New.size() != Old.size())
		dirty = true;

	if (!dirty)
		return;

	std::string path;
	CachePath(dir, path);

	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
	{
		gprintf("RomTitlesCache: failed to write '%s'\n", path.c_str());
		return;
	}

	u32 version = ROM_CACHE_VERSION;
	u32 count = New.size();
	fwrite(&version, 1, 4, f);
	fwrite(&count, 1, 4, f);
	for (u32 i = 0; i < count; ++i)
		fwrite(&New[i], 1, sizeof(RomCacheEntry), f);

	fclose(f);

	gprintf("RomTitlesCache: wrote %u entry(s) to '%s'\n",
	        (unsigned int)count, path.c_str());
}
