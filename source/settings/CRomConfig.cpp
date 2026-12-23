#include <ogcsys.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "CRomConfig.h"
#include "gecko.h"

CRomConfig RomConfig;


CRomConfig::CRomConfig()
{
}

CRomConfig::~CRomConfig()
{
}

void CRomConfig::RemoveAll()
{
	SystemList.clear();
	std::vector<RomSystem>().swap(SystemList);
}

bool CRomConfig::Load(const char *path)
{
	char line[1024];

	RemoveAll();

	ConfigPath = path;

	gprintf("CRomConfig::Load: opening '%s'\n", path);

	FILE *file = fopen(path, "r");
	if (!file)
	{
		gprintf("CRomConfig::Load: could not open '%s'\n", path);
		return false;
	}

	RomSystem sys;
	memset(&sys, 0, sizeof(RomSystem));
	bool haveSection = false;

	while (fgets(line, sizeof(line), file))
	{
		char *ptr = line;
		while (*ptr == ' ' || *ptr == '\t')
			ptr++;

		if (*ptr == '#' || *ptr == ';' || *ptr == '\n' || *ptr == '\r' || *ptr == '\0')
			continue;

		if (*ptr == '[')
		{
			// Flush the previous section before starting a new one.
			if (haveSection && sys.name[0] != '\0')
				SystemList.push_back(sys);

			memset(&sys, 0, sizeof(RomSystem));
			haveSection = true;

			ptr++;
			char *end = strchr(ptr, ']');
			if (end) *end = '\0';
			TrimLine(sys.name, ptr, sizeof(sys.name));
			continue;
		}

		if (haveSection)
			ParseLine(sys, ptr);
	}

	if (haveSection && sys.name[0] != '\0')
		SystemList.push_back(sys);

	fclose(file);

	gprintf("CRomConfig::Load: parsed %u system(s) from '%s'\n",
	        (unsigned int)SystemList.size(), path);
	for (u32 i = 0; i < SystemList.size(); ++i)
	{
		gprintf("CRomConfig::Load:   [%s] dol='%s' roms='%s'\n",
		        SystemList[i].name, SystemList[i].dol, SystemList[i].roms_path);
	}

	return true;
}

void CRomConfig::ParseLine(RomSystem &sys, char *line)
{
	char *eq = strchr(line, '=');
	if (!eq)
		return;

	char name[256], value[256];
	*eq = '\0';
	TrimLine(name, line, sizeof(name));
	TrimLine(value, eq + 1, sizeof(value));

	if (strcasecmp(name, "dol") == 0)
		snprintf(sys.dol, sizeof(sys.dol), "%s", value);
	else if (strcasecmp(name, "roms") == 0)
		snprintf(sys.roms_path, sizeof(sys.roms_path), "%s", value);
	else if (strcasecmp(name, "cover_fallback") == 0)
		snprintf(sys.fallback_cover, sizeof(sys.fallback_cover), "%s", value);
	else if (strcasecmp(name, "art_path") == 0)
		snprintf(sys.art_path, sizeof(sys.art_path), "%s", value);
	else if (strcasecmp(name, "icon") == 0)
		snprintf(sys.icon, sizeof(sys.icon), "%s", value);
	else if (strcasecmp(name, "effect") == 0)
		snprintf(sys.effect, sizeof(sys.effect), "%s", value);
}

void CRomConfig::TrimLine(char *dest, const char *src, int size)
{
	// Skip leading whitespace.
	while (*src == ' ' || *src == '\t')
		src++;

	int i = 0;
	for (i = 0; i < size - 1; i++, src++)
	{
		if (*src == '\n' || *src == '\r' || *src == '\0')
			break;

		dest[i] = *src;
	}

	// Strip trailing whitespace.
	while (i > 0 && (dest[i - 1] == ' ' || dest[i - 1] == '\t'))
		i--;

	dest[i] = '\0';
}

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
		    (rompath[len] == '/' || rompath[len] == '\0'))
			return &SystemList[i];
	}

	return NULL;
}
