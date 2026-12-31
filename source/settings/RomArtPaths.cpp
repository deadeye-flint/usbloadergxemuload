#include <map>
#include <string>
#include <strings.h>

#include "RomArtPaths.h"
#include "CRomConfig.h"
#include "gecko.h"

static std::map<std::string, RomArtFolders> ArtCache;

void ClearRomArtCache()
{
	ArtCache.clear();
}

static void EnsureSlash(std::string &s)
{
	if (!s.empty() && s[s.size() - 1] != '/')
		s += '/';
}

//! Build the art folders from the system's stored, absolute paths. The folders
//! are resolved once at config-generation time (CRomConfig::GenerateDefaults
//! reads the emulator's settings.xml) and edited in the ROM settings menu, so
//! here we just take cover/screenshot/logo/title verbatim. Artwork has no
//! configured path, so it is derived as a sibling of the cover folder; a system
//! whose title path is unset falls back to the same cover-sibling default.
const RomArtFolders & GetRomArtFolders(const RomSystem *sys)
{
	static RomArtFolders empty;

	if (!sys)
		return empty;

	std::map<std::string, RomArtFolders>::iterator it = ArtCache.find(sys->name);
	if (it != ArtCache.end())
		return it->second;

	RomArtFolders folders;

	folders.cover      = sys->cover_path;
	folders.screenshot = sys->screenshot_path;
	folders.logo       = sys->logo_path;
	folders.title      = sys->title_path;
	EnsureSlash(folders.cover);
	EnsureSlash(folders.screenshot);
	EnsureSlash(folders.logo);
	EnsureSlash(folders.title);

	// Artwork has no configured path, so derive it as a sibling of the cover
	// folder (e.g. <emu>/covers/ -> <emu>/artwork/). A config that predates the
	// configurable title path (empty title) falls back to the same sibling rule.
	if (!folders.cover.empty())
	{
		std::string c = folders.cover;
		if (c[c.size() - 1] == '/')
			c.erase(c.size() - 1);
		size_t slash = c.find_last_of('/');
		if (slash != std::string::npos)
		{
			folders.artwork = c.substr(0, slash + 1) + "artwork/";
			if (folders.title.empty())
				folders.title = c.substr(0, slash + 1) + "titles/";
		}
	}

	folders.resolved = !folders.cover.empty() || !folders.screenshot.empty() ||
	                   !folders.logo.empty();

	gprintf("RomArt[%s]: resolved=%d cover='%s' screenshot='%s' artwork='%s' logo='%s' title='%s'\n",
	        sys->name, folders.resolved, folders.cover.c_str(), folders.screenshot.c_str(),
	        folders.artwork.c_str(), folders.logo.c_str(), folders.title.c_str());

	ArtCache[sys->name] = folders;
	return ArtCache[sys->name];
}
