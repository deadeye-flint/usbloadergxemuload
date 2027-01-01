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
//! Records are keyed by the ROM's full path: an entry is trusted as long as that
//! path is still present in the ROM folder (from the readdir the list build does
//! anyway), so a warm boot needs NO per-file stat(). The cost is that an in-place
//! replacement under the same filename is not noticed until the cache is cleared.
//! See docs/features/ROM_IDS_AND_METADATA.md §3.

typedef struct _RomCacheEntry
{
	char Path[260]; // keyed by full ROM path (matches discHdr.path capacity)
	char GameID[7]; // 6-char base-62 id, NUL-terminated
	char Title[64]; // display title (matches discHdr.title capacity)
	int Players;    // from the sidecar's <input players=".."> (1 if unknown)
	int Archived;   // mirrors the sidecar's <archived> flag (fast path; 0 = no)

} ATTRIBUTE_PACKED RomCacheEntry;

class CRomTitlesCache
{
	public:
		CRomTitlesCache() : dirty(false) {}

		//! Load RomTitlesCache.bin from dir (the folder that also holds the Wii
		//! TitlesCache). Safe when the file is absent or stale: lookups then miss.
		void Load(const char *dir);
		//! Fast in-memory lookup by ROM path. On a hit, fills id (>= 7 bytes),
		//! title, players and archived and returns true. Presence of the path is
		//! the only validity test (no size token) — see the class note above.
		bool Lookup(const char *rompath, char *id, std::string &title, int &players, bool &archived);
		//! Record a ROM's resolved metadata so Save() can persist it. Call for
		//! every current ROM (hit or miss) so removed ROMs drop out of the file.
		void Add(const char *rompath, const char *id, const char *title, int players, bool archived);
		//! Flip one existing record's archived flag in the on-disk cache (the
		//! fast path) to match the sidecar after a per-game toggle, then persist.
		//! A no-op if the path isn't cached (next scan resolves it). Loads/saves
		//! the single file; keeps it consistent so the next scan is a pure hit.
		//! (Convenience wrapper around Load + FlipArchived + CommitArchived.)
		void SetArchived(const char *dir, const char *rompath, bool archived);
		//! In-memory flip of one loaded record's archived flag (no write). Pairs
		//! with CommitArchived() to batch many flips (a bulk archive operation)
		//! into a single file rewrite. No-op if the path isn't loaded.
		void FlipArchived(const char *rompath, bool archived);
		//! Persist the loaded set if FlipArchived changed it (single rewrite).
		void CommitArchived(const char *dir);
		//! Write RomTitlesCache.bin if the set changed since Load().
		void Save(const char *dir);

	private:
		static void CachePath(const char *dir, std::string &out);

		std::map<std::string, RomCacheEntry> Old; //!< loaded snapshot (lookups)
		std::vector<RomCacheEntry> New;           //!< current ROMs (persisted)
		bool dirty;                               //!< New differs from Old
};

#endif
