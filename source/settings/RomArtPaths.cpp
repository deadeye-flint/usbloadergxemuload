#include <map>
#include <string>
#include <strings.h>
#include <ctype.h>
#include <stdlib.h>

#include "RomArtPaths.h"
#include "CRomConfig.h"
#include "FileOperations/fileops.h"
#include "xml/pugixml.hpp"
#include "gecko.h"

static std::map<std::string, RomArtFolders> ArtCache;

void ClearRomArtCache()
{
	ArtCache.clear();
}

//! Map the emulator's saveDevice integer to a USB Loader GX device prefix
//! (1 = SD, 2 = USB). See docs/ROM_ARTWORK.md §2c.
static const char * DeviceForSaveDevice(int dev)
{
	switch (dev)
	{
		case 2:  return "usb1:/";
		case 1:
		default: return "sd:/";
	}
}

static void EnsureSlash(std::string &s)
{
	if (!s.empty() && s[s.size() - 1] != '/')
		s += '/';
}

//! Directory part of a path, without the trailing slash
//! (e.g. "sd:/apps/fceugx/boot.dol" -> "sd:/apps/fceugx").
static std::string DirOf(const char *path)
{
	std::string p = path ? path : "";
	size_t slash = p.find_last_of('/');
	if (slash == std::string::npos)
		return "";
	return p.substr(0, slash);
}

//! Collect every <setting name=".." value=".."> descendant into out, with the
//! name attribute lower-cased so lookups are case-insensitive. The GX emulators
//! nest these under <file><section>..., so recurse rather than assume depth.
static void CollectSettings(const pugi::xml_node &node, std::map<std::string, std::string> &out)
{
	for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling())
	{
		if (strcasecmp(child.name(), "setting") == 0)
		{
			const char *n = child.attribute("name").value();
			if (n && *n)
			{
				std::string key = n;
				for (size_t i = 0; i < key.size(); ++i)
					key[i] = tolower((unsigned char)key[i]);
				out[key] = child.attribute("value").value();
			}
		}
		CollectSettings(child, out);
	}
}

static bool ResolveFromSettingsXml(const RomSystem *sys, RomArtFolders &out)
{
	std::string dir = DirOf(sys->dol);
	if (dir.empty())
		return false;

	std::string xmlPath = dir + "/settings.xml";
	if (!CheckFile(xmlPath.c_str()))
		return false;

	pugi::xml_document doc;
	if (!doc.load_file(xmlPath.c_str()))
	{
		gprintf("RomArt: failed to parse '%s'\n", xmlPath.c_str());
		return false;
	}

	std::map<std::string, std::string> s;
	CollectSettings(doc, s);

	// Relative folders resolve against the device named by saveDevice
	// (saveMode is a different setting and is deliberately ignored).
	int saveDev = 1;
	std::map<std::string, std::string>::iterator it = s.find("savedevice");
	if (it != s.end() && !it->second.empty())
		saveDev = atoi(it->second.c_str());
	const char *devPrefix = DeviceForSaveDevice(saveDev);

	const char *folderKeys[3] = { "coverfolder", "screenshotsfolder", "artworkfolder" };
	std::string *targets[3]   = { &out.cover, &out.screenshot, &out.artwork };

	bool any = false;
	for (int i = 0; i < 3; ++i)
	{
		std::map<std::string, std::string>::iterator f = s.find(folderKeys[i]);
		if (f == s.end() || f->second.empty())
			continue;
		std::string abs = std::string(devPrefix) + f->second;
		EnsureSlash(abs);
		*targets[i] = abs;
		any = true;
	}

	// Logo and title folders (not in settings.xml): siblings of the cover folder.
	if (!out.cover.empty())
	{
		std::string c = out.cover;
		if (c[c.size() - 1] == '/')
			c.erase(c.size() - 1);
		size_t slash = c.find_last_of('/');
		if (slash != std::string::npos)
		{
			out.logo  = c.substr(0, slash + 1) + "logos/";
			out.title = c.substr(0, slash + 1) + "titles/";
		}
	}

	return any;
}

static bool ResolveFromArtPath(const RomSystem *sys, RomArtFolders &out)
{
	if (sys->art_path[0] == '\0')
		return false;

	std::string base = sys->art_path;
	EnsureSlash(base);
	out.cover      = base + "covers/";
	out.screenshot = base + "screenshots/";
	out.artwork    = base + "artwork/";
	out.logo       = base + "logos/";
	out.title      = base + "titles/";
	return true;
}

const RomArtFolders & GetRomArtFolders(const RomSystem *sys)
{
	static RomArtFolders empty;

	if (!sys)
		return empty;

	std::map<std::string, RomArtFolders>::iterator it = ArtCache.find(sys->name);
	if (it != ArtCache.end())
		return it->second;

	RomArtFolders folders;

	// settings.xml discovery first, then the optional art_path override.
	if (ResolveFromSettingsXml(sys, folders))
		folders.resolved = true;
	else if (ResolveFromArtPath(sys, folders))
		folders.resolved = true;

	gprintf("RomArt[%s]: resolved=%d cover='%s' screenshot='%s' artwork='%s' logo='%s' title='%s'\n",
	        sys->name, folders.resolved, folders.cover.c_str(), folders.screenshot.c_str(),
	        folders.artwork.c_str(), folders.logo.c_str(), folders.title.c_str());

	ArtCache[sys->name] = folders;
	return ArtCache[sys->name];
}
