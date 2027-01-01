#include <ogcsys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <string>
#include <map>

#include "CRomConfig.h"
#include "settings/CSettings.h"
#include "FileOperations/fileops.h"
#include "xml/pugixml.hpp"
#include "gecko.h"

CRomConfig RomConfig;


CRomConfig::CRomConfig()
{
}

CRomConfig::~CRomConfig()
{
}

// A built-in id is a bare token ("snes"); anything with a path separator or a
// device prefix (sd:/, usb1:/) is a custom file path.
static bool IsCustomPath(const char *s)
{
	return s && (strchr(s, '/') != NULL || strchr(s, ':') != NULL ||
	             strchr(s, '\\') != NULL);
}

bool RomIconIsCustom(const char *icon)
{
	return IsCustomPath(icon);
}

bool RomOverlayIsCustom(const char *overlay)
{
	return IsCustomPath(overlay);
}

void CRomConfig::RemoveAll()
{
	SystemList.clear();
	std::vector<RomSystem>().swap(SystemList);
}

//! ------------------------------------------------------------------ helpers

//! Map an emulator loadDevice/saveDevice integer to a device prefix
//! (1 = SD, 2 = USB). Mirrors RomArtPaths.cpp DeviceForSaveDevice.
static const char * DeviceForDev(int dev)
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

static void StripTrailingSlash(std::string &s)
{
	while (!s.empty() && s[s.size() - 1] == '/')
		s.erase(s.size() - 1);
}

//! Default metadata folder for a ROM path: a sibling of the ROM folder named
//! "<romfolder>-meta" (e.g. "usb1:/roms/gba/" -> "usb1:/roms/gba-meta/"). Empty
//! out when roms_path is empty.
static void DefaultMetaPath(const char *roms_path, char *out, size_t outsz)
{
	if (outsz == 0)
		return;
	out[0] = '\0';
	if (!roms_path || roms_path[0] == '\0')
		return;

	std::string s = roms_path;
	StripTrailingSlash(s);
	s += "-meta/";
	snprintf(out, outsz, "%s", s.c_str());
}

//! Collect every <setting name=".." value=".."> descendant into out, name
//! lower-cased. The GX emulators nest these under <file><section>..., so recurse.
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

//! ------------------------------------------------------------------ load/save

bool CRomConfig::Load(const char *path)
{
	RemoveAll();
	ConfigPath = path ? path : "";

	gprintf("CRomConfig::Load: opening '%s'\n", ConfigPath.c_str());

	pugi::xml_document doc;
	if (!doc.load_file(ConfigPath.c_str()))
	{
		gprintf("CRomConfig::Load: could not open/parse '%s'\n", ConfigPath.c_str());
		return false;
	}

	pugi::xml_node root = doc.child("RomConfig");
	if (!root)
		root = doc;

	for (pugi::xml_node node = root.child("System"); node; node = node.next_sibling("System"))
	{
		RomSystem sys;
		memset(&sys, 0, sizeof(RomSystem));

		snprintf(sys.name, sizeof(sys.name), "%s", node.attribute("name").value());
		if (sys.name[0] == '\0')
			continue;

		snprintf(sys.dol,             sizeof(sys.dol),             "%s", node.child("dol").text().as_string(""));
		snprintf(sys.roms_path,       sizeof(sys.roms_path),       "%s", node.child("roms").text().as_string(""));
		snprintf(sys.meta_path,       sizeof(sys.meta_path),       "%s", node.child("meta").text().as_string(""));
		snprintf(sys.cover_path,      sizeof(sys.cover_path),      "%s", node.child("cover").text().as_string(""));
		snprintf(sys.screenshot_path, sizeof(sys.screenshot_path), "%s", node.child("screenshots").text().as_string(""));
		snprintf(sys.logo_path,       sizeof(sys.logo_path),       "%s", node.child("logos").text().as_string(""));
		snprintf(sys.title_path,      sizeof(sys.title_path),      "%s", node.child("titles").text().as_string(""));
		snprintf(sys.effect,          sizeof(sys.effect),          "%s", node.child("effect").text().as_string(""));
		snprintf(sys.icon,            sizeof(sys.icon),            "%s", node.child("icon").text().as_string(""));
		snprintf(sys.overlay,         sizeof(sys.overlay),         "%s", node.child("overlay").text().as_string(""));

		// Self-populate the metadata folder for configs predating <meta> (and
		// hand-edits that omit it) so it is always concrete from here on.
		if (sys.meta_path[0] == '\0')
			DefaultMetaPath(sys.roms_path, sys.meta_path, sizeof(sys.meta_path));

		SystemList.push_back(sys);
	}

	gprintf("CRomConfig::Load: parsed %u system(s)\n", (unsigned int)SystemList.size());
	return true;
}

bool CRomConfig::Save()
{
	if (ConfigPath.empty())
		return false;

	// Ensure the containing directory exists.
	std::string dir = ConfigPath;
	size_t slash = dir.find_last_of('/');
	if (slash != std::string::npos)
		CreateSubfolder(dir.substr(0, slash).c_str());

	pugi::xml_document doc;
	pugi::xml_node decl = doc.append_child(pugi::node_declaration);
	decl.append_attribute("version")  = "1.0";
	decl.append_attribute("encoding") = "UTF-8";

	pugi::xml_node root = doc.append_child("RomConfig");

	for (u32 i = 0; i < SystemList.size(); ++i)
	{
		const RomSystem &sys = SystemList[i];

		pugi::xml_node node = root.append_child("System");
		node.append_attribute("name") = sys.name;
		node.append_child("dol").append_child(pugi::node_pcdata).set_value(sys.dol);
		node.append_child("roms").append_child(pugi::node_pcdata).set_value(sys.roms_path);
		node.append_child("meta").append_child(pugi::node_pcdata).set_value(sys.meta_path);
		node.append_child("cover").append_child(pugi::node_pcdata).set_value(sys.cover_path);
		node.append_child("screenshots").append_child(pugi::node_pcdata).set_value(sys.screenshot_path);
		node.append_child("logos").append_child(pugi::node_pcdata).set_value(sys.logo_path);
		node.append_child("titles").append_child(pugi::node_pcdata).set_value(sys.title_path);
		node.append_child("effect").append_child(pugi::node_pcdata).set_value(sys.effect);
		node.append_child("icon").append_child(pugi::node_pcdata).set_value(sys.icon);
		node.append_child("overlay").append_child(pugi::node_pcdata).set_value(sys.overlay);
	}

	bool ok = doc.save_file(ConfigPath.c_str());
	gprintf("CRomConfig::Save: wrote %u system(s) to '%s' (%s)\n",
	        (unsigned int)SystemList.size(), ConfigPath.c_str(), ok ? "ok" : "FAILED");
	return ok;
}

//! ------------------------------------------------------------------ mutation

int CRomConfig::AddSystem(const char *name)
{
	if (!name || name[0] == '\0')
		return -1;
	if (GetSystemByName(name) != NULL)
		return -1;

	RomSystem sys;
	memset(&sys, 0, sizeof(RomSystem));
	snprintf(sys.name, sizeof(sys.name), "%s", name);
	SystemList.push_back(sys);
	return (int)SystemList.size() - 1;
}

void CRomConfig::RemoveSystem(u32 index)
{
	if (index < SystemList.size())
		SystemList.erase(SystemList.begin() + index);
}

bool CRomConfig::RenameSystem(u32 index, const char *newName)
{
	if (index >= SystemList.size() || !newName || newName[0] == '\0')
		return false;

	// Reject a name already used by a different system.
	for (u32 i = 0; i < SystemList.size(); ++i)
	{
		if (i != index && strcasecmp(newName, SystemList[i].name) == 0)
			return false;
	}

	snprintf(SystemList[index].name, sizeof(SystemList[index].name), "%s", newName);
	return true;
}

RomSystem * CRomConfig::GetSystemMutable(u32 index)
{
	if (index >= SystemList.size())
		return NULL;
	return &SystemList[index];
}

//! ------------------------------------------------------------------ scanner

//! A GX emulator we know how to detect, and the system(s) it serves. `effect`
//! is the channel-icon family: "dmg" for handhelds, "tv" for consoles. `leaf`
//! is the per-system art/ROM subfolder for data-folder emulators (see KnownEmu
//! below); it is NULL for the settings.xml emulators, which derive their folders
//! from the XML instead.
struct KnownSystem { const char *name; const char *effect; const char *leaf; };

//! `dir` is the app folder under <device>/apps/. `dataDir`, when non-NULL, names
//! a top-level data folder <device>/<dataDir>/ that the emulator keeps separate
//! from its app folder and may place on a different device than the boot.dol
//! (Genesis Plus GX: app "genplus-gx", data "genplus"). Such emulators have no
//! settings.xml and use a hardcoded folder layout (snaps/<leaf>, ...) instead.
struct KnownEmu { const char *dir; const char *dataDir; KnownSystem systems[4]; }; // name==NULL terminates

static const KnownEmu kKnownEmus[] =
{
	{ "snes9xgx",   NULL,      { { "snes", "tv", NULL }, { NULL, NULL, NULL } } },
	{ "fceugx",     NULL,      { { "nes",  "tv", NULL }, { NULL, NULL, NULL } } },
	{ "vbagx",      NULL,      { { "gb", "dmg", NULL }, { "gbc", "dmg", NULL }, { "gba", "dmg", NULL }, { NULL, NULL, NULL } } },
	// Genesis Plus GX: no settings.xml; data folder "genplus" at a device root,
	// screenshots hardcoded to snaps/<leaf> (md/ms/gg). Covers/logos don't exist
	// in the emulator, so we mirror the same leaf under invented covers/ & logos/.
	{ "genplus-gx", "genplus", { { "genesis", "tv", "md" }, { "mastersystem", "tv", "ms" }, { "gamegear", "dmg", "gg" }, { NULL, NULL, NULL } } },
};

//! Device prefixes ("sd:/", "usb1:/", ...) to scan, the loader's own device
//! first so that when an emulator or its data folder is present on several
//! devices the loader's device wins. Unmounted devices are harmless: the
//! CheckFile() probes against them simply fail.
static void BuildDeviceList(std::vector<std::string> &out)
{
	static const char *kAll[] =
		{ "sd:/", "usb1:/", "usb2:/", "usb3:/", "usb4:/",
		  "usb5:/", "usb6:/", "usb7:/", "usb8:/" };

	std::string boot = Settings.BootDevice;      // e.g. "sd:" or "usb1:"
	if (!boot.empty() && boot[boot.size() - 1] != '/')
		boot += '/';
	if (!boot.empty())
		out.push_back(boot);

	for (size_t i = 0; i < sizeof(kAll) / sizeof(kAll[0]); ++i)
		if (boot != kAll[i])
			out.push_back(kAll[i]);
}

bool CRomConfig::GenerateDefaults()
{
	RemoveAll();

	std::vector<std::string> devList;
	BuildDeviceList(devList);

	for (size_t d = 0; d < devList.size(); ++d)
	{
		const std::string &emuDev = devList[d];

		for (size_t e = 0; e < sizeof(kKnownEmus) / sizeof(kKnownEmus[0]); ++e)
		{
			const KnownEmu &emu = kKnownEmus[e];

			std::string emuDir = std::string(emuDev) + "apps/" + emu.dir; // sd:/apps/snes9xgx
			std::string dolPath = emuDir + "/boot.dol";
			if (!CheckFile(dolPath.c_str()))
				continue;

			// Count the systems this emulator serves (single vs multi affects the
			// ROM-path default below).
			int sysCount = 0;
			while (emu.systems[sysCount].name)
				++sysCount;

			// Data-folder emulators (Genesis Plus GX): no settings.xml. The data
			// folder <device>/<dataDir>/ may sit on a different device than the
			// boot.dol, so locate it across all devices (loader device first);
			// fall back to the app's own device if it isn't found anywhere yet.
			if (emu.dataDir)
			{
				std::string dataPrefix = emuDev;
				for (size_t k = 0; k < devList.size(); ++k)
				{
					std::string cand = devList[k] + emu.dataDir; // sd:/genplus
					if (CheckFile(cand.c_str()))
					{
						dataPrefix = devList[k];
						break;
					}
				}

				std::string base = dataPrefix + emu.dataDir + "/"; // sd:/genplus/

				for (int i = 0; i < sysCount; ++i)
				{
					const KnownSystem &ks = emu.systems[i];
					if (GetSystemByName(ks.name))
						continue; // already added from an earlier (loader-first) device

					RomSystem sys;
					memset(&sys, 0, sizeof(RomSystem));
					snprintf(sys.name,    sizeof(sys.name),    "%s", ks.name);
					snprintf(sys.icon,    sizeof(sys.icon),    "%s", ks.name); // built-in <name>.png
					snprintf(sys.overlay, sizeof(sys.overlay), "%s", ks.name); // built-in ovl_<name>.png (if present)
					snprintf(sys.effect,  sizeof(sys.effect),  "%s", ks.effect);
					snprintf(sys.dol,    sizeof(sys.dol),    "%s", dolPath.c_str());

					// ROMs: one subfolder per system under the data folder, keyed
					// by the full system name (genplus has no ROM folder of its own).
					snprintf(sys.roms_path, sizeof(sys.roms_path), "%sroms/%s/", base.c_str(), ks.name);
					DefaultMetaPath(sys.roms_path, sys.meta_path, sizeof(sys.meta_path));

					// Screenshots map to the emulator's hardcoded snaps/<leaf>;
					// covers/logos/titles don't exist in genplus, so mirror the same
					// leaf under invented covers/, logos/ and titles/ folders.
					snprintf(sys.screenshot_path, sizeof(sys.screenshot_path), "%ssnaps/%s/",  base.c_str(), ks.leaf);
					snprintf(sys.cover_path,      sizeof(sys.cover_path),      "%scovers/%s/", base.c_str(), ks.leaf);
					snprintf(sys.logo_path,       sizeof(sys.logo_path),       "%slogos/%s/",  base.c_str(), ks.leaf);
					snprintf(sys.title_path,      sizeof(sys.title_path),      "%stitles/%s/", base.c_str(), ks.leaf);

					SystemList.push_back(sys);
					gprintf("CRomConfig::GenerateDefaults: [%s] dol='%s' roms='%s'\n",
					        sys.name, sys.dol, sys.roms_path);
				}

				continue;
			}

			// Parse the emulator's settings.xml (best effort).
			std::map<std::string, std::string> s;
			std::string xmlPath = emuDir + "/settings.xml";
			pugi::xml_document doc;
			if (CheckFile(xmlPath.c_str()) && doc.load_file(xmlPath.c_str()))
				CollectSettings(doc, s);

			// Art folders: resolved against saveDevice, shared across the family.
			int saveDev = 1;
			if (s.count("savedevice") && !s["savedevice"].empty())
				saveDev = atoi(s["savedevice"].c_str());
			const char *saveDevPrefix = DeviceForDev(saveDev);

			std::string coverF, shotF, logoF, titleF;
			if (s.count("coverfolder") && !s["coverfolder"].empty())
			{
				coverF = std::string(saveDevPrefix) + s["coverfolder"];
				EnsureSlash(coverF);
			}
			if (s.count("screenshotsfolder") && !s["screenshotsfolder"].empty())
			{
				shotF = std::string(saveDevPrefix) + s["screenshotsfolder"];
				EnsureSlash(shotF);
			}
			// Logos and titles: siblings of the cover folder.
			if (!coverF.empty())
			{
				std::string c = coverF;
				StripTrailingSlash(c);
				size_t sl = c.find_last_of('/');
				if (sl != std::string::npos)
				{
					logoF  = c.substr(0, sl + 1) + "logos/";
					titleF = c.substr(0, sl + 1) + "titles/";
				}
			}

			// ROM-path base from loadDevice/loadFolder (a starting default only).
			int loadDev = saveDev;
			if (s.count("loaddevice") && !s["loaddevice"].empty())
				loadDev = atoi(s["loaddevice"].c_str());
			const char *loadDevPrefix = DeviceForDev(loadDev);
			std::string loadFolder = s.count("loadfolder") ? s["loadfolder"] : "";

			// Fallbacks (settings.xml missing/empty): everything under
			// <emulator-device>:/<app-dir>/. emuDev ends with '/', so this is
			// e.g. "sd:/snes9xgx".
			std::string fallbackBase = std::string(emuDev) + emu.dir;

			for (int i = 0; i < sysCount; ++i)
			{
				const KnownSystem &ks = emu.systems[i];
				if (GetSystemByName(ks.name))
					continue; // already added from an earlier (loader-first) device

				RomSystem sys;
				memset(&sys, 0, sizeof(RomSystem));
				snprintf(sys.name,    sizeof(sys.name),    "%s", ks.name);
				snprintf(sys.icon,    sizeof(sys.icon),    "%s", ks.name); // built-in <name>.png
				snprintf(sys.overlay, sizeof(sys.overlay), "%s", ks.name); // built-in ovl_<name>.png (if present)
				snprintf(sys.effect,  sizeof(sys.effect),  "%s", ks.effect);
				snprintf(sys.dol,     sizeof(sys.dol),     "%s", dolPath.c_str());

				// ROMs path.
				std::string romsPath;
				if (!loadFolder.empty())
				{
					if (sysCount == 1)
					{
						// Single-system: use the emulator's loadFolder literally.
						romsPath = std::string(loadDevPrefix) + loadFolder;
					}
					else
					{
						// Multi-system: the one loadFolder can't serve several
						// systems, so take its parent and append the system name
						// to give each a distinct, non-nested directory.
						std::string lf = loadFolder;
						StripTrailingSlash(lf);
						size_t sl = lf.find_last_of('/');
						std::string parent = (sl != std::string::npos) ? lf.substr(0, sl + 1) : "";
						romsPath = std::string(loadDevPrefix) + parent + ks.name + "/";
					}
				}
				else
				{
					// No settings.xml: <emulator-device>:/<app-dir>/[<name>/].
					romsPath = fallbackBase + "/";
					if (sysCount > 1)
						romsPath += std::string(ks.name) + "/";
				}
				EnsureSlash(romsPath);
				snprintf(sys.roms_path, sizeof(sys.roms_path), "%s", romsPath.c_str());
				DefaultMetaPath(sys.roms_path, sys.meta_path, sizeof(sys.meta_path));

				// Art folders (fall back under the emulator dir when settings.xml
				// gave us nothing).
				std::string cov = coverF, shot = shotF, logo = logoF, title = titleF;
				if (cov.empty())   cov   = fallbackBase + "/covers/";
				if (shot.empty())  shot  = fallbackBase + "/screenshots/";
				if (logo.empty())  logo  = fallbackBase + "/logos/";
				if (title.empty()) title = fallbackBase + "/titles/";
				snprintf(sys.cover_path,      sizeof(sys.cover_path),      "%s", cov.c_str());
				snprintf(sys.screenshot_path, sizeof(sys.screenshot_path), "%s", shot.c_str());
				snprintf(sys.logo_path,       sizeof(sys.logo_path),       "%s", logo.c_str());
				snprintf(sys.title_path,      sizeof(sys.title_path),      "%s", title.c_str());

				SystemList.push_back(sys);
				gprintf("CRomConfig::GenerateDefaults: [%s] dol='%s' roms='%s'\n",
				        sys.name, sys.dol, sys.roms_path);
			}
		}
	}

	gprintf("CRomConfig::GenerateDefaults: detected %u system(s)\n",
	        (unsigned int)SystemList.size());
	return !SystemList.empty();
}

//! ------------------------------------------------------------------ lookups

const RomSystem * CRomConfig::GetSystem(u32 index) const
{
	if (index >= SystemList.size())
		return NULL;

	return &SystemList[index];
}

const RomSystem * CRomConfig::GetSystemByName(const char *name) const
{
	if (!name)
		return NULL;

	for (u32 i = 0; i < SystemList.size(); ++i)
	{
		if (strcasecmp(name, SystemList[i].name) == 0)
			return &SystemList[i];
	}

	return NULL;
}

const RomSystem * CRomConfig::GetSystemForROM(const char *rompath) const
{
	if (!rompath)
		return NULL;

	// Longest-prefix match: if a user configures nested roms_paths (e.g. a parent
	// "usb:/roms/" and a child "usb:/roms/nes/"), a ROM under the child must resolve
	// to the child, not whichever system happens to come first in the list.
	const RomSystem *best = NULL;
	size_t bestLen = 0;

	for (u32 i = 0; i < SystemList.size(); ++i)
	{
		const char *base = SystemList[i].roms_path;
		size_t len = strlen(base);
		if (len == 0)
			continue;

		// Ignore a trailing slash so "usb:/roms/snes" and "usb:/roms/snes/" both match.
		if (base[len - 1] == '/')
			len--;

		if (strncasecmp(rompath, base, len) == 0 &&
		    (rompath[len] == '/' || rompath[len] == '\0') &&
		    len > bestLen)
		{
			best = &SystemList[i];
			bestLen = len;
		}
	}

	return best;
}
