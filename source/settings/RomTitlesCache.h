#ifndef _ROM_TITLES_CACHE_H_
#define _ROM_TITLES_CACHE_H_

#include <map>
#include <vector>
#include <string>
#include <gccore.h> // u32, ATTRIBUTE_PACKED

//! On-disk cache of the per-ROM metadata that the ROM launcher needs at list
//! build time: the content-addressed game ID, the display title, and the player
//! count. Without it every boot re-opens and parses each ROM's sidecar XML just
//! to read these three values; with it a settled library is served from one flat
//! binary read (no sidecar parse, no hash).
//!
//! This mirrors the Wii game list's TitlesCache.bin convention exactly: a flat
//! array of fixed-size records with a small version header, living in the same
//! folder (Settings.titlestxt_path) and gated by the same "Cache Titles" option.
//! Records are keyed by the ROM's full path; a file-size token invalidates an
//! entry whose ROM has changed on disk. See docs/features/ROM_IDS_AND_METADATA.md.

typedef struct _RomCacheEntry
{
	char Path[260]; // keyed by full ROM path (matches discHdr.path capacity)
	char GameID[7]; // 6-char base-62 id, NUL-terminated
	char Title[64]; // display title (matches discHdr.title capacity)
	int Players;    // from the sidecar's <input players=".."> (1 if unknown)
	u32 Size;       // ROM file size: validity token for the cached id/title

} ATTRIBUTE_PACKED RomCacheEntry;

class CRomTitlesCache
{
	public:
		CRomTitlesCache() : dirty(false) {}

		//! Load RomTitlesCache.bin from dir (the folder that also holds the Wii
		//! TitlesCache). Safe when the file is absent or stale: lookups then miss.
		void Load(const char *dir);
		//! Fast in-memory lookup by ROM path. On a hit whose size token matches,
		//! fills id (>= 7 bytes), title and players and returns true.
		bool Lookup(const char *rompath, u32 size, char *id, std::string &title, int &players);
		//! Record a ROM's resolved metadata so Save() can persist it. Call for
		//! every current ROM (hit or miss) so removed ROMs drop out of the file.
		void Add(const char *rompath, u32 size, const char *id, const char *title, int players);
		//! Write RomTitlesCache.bin if the set changed since Load().
		void Save(const char *dir);

	private:
		static void CachePath(const char *dir, std::string &out);

		std::map<std::string, RomCacheEntry> Old; //!< loaded snapshot (lookups)
		std::vector<RomCacheEntry> New;           //!< current ROMs (persisted)
		bool dirty;                               //!< New differs from Old
};

#endif
