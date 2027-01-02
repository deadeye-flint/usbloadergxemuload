#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h> // crc32()

#include "RomID.h"
#include "xml/pugixml.hpp"
#include "settings/CRomConfig.h"
#include "FileOperations/fileops.h"
#include "gecko.h"

// --- CRC-derived game ID (keep byte-for-byte identical to ArtFetcher) --------

void crc_to_game_id(u32 crc, char *out)
{
	// 62 symbols; natural order puts 'a'-'e' at indices 0-4, so the leading
	// digit (always 0-4, since 2^32 < 5 * 62^5) renders as lowercase 'a'-'e'.
	static const char alphabet[] =
		"abcdefghijklmnopqrstuvwxyz"
		"ABCDEFGHIJKLMNOPQRSTUVWXYZ"
		"0123456789";
	u32 v = crc;
	for (int i = 5; i >= 0; --i) // least-significant digit last
	{
		out[i] = alphabet[v % 62];
		v /= 62;
	}
	out[6] = '\0';
}

// --- CRC32 over a ROM (header-stripped the same way ArtFetcher / No-Intro do) -

// Bytes to skip so the CRC32 matches No-Intro (which hashes the HEADERLESS ROM).
//   SNES .smc/.sfc : 512-byte copier header when (filesize % 1024) == 512.
//   NES  .nes      : 16-byte iNES header (magic "NES\x1a").
//   GB/GBC/GBA/Genesis: clean, no stripping.
static long rom_header_skip(const char *path, long filesize)
{
	const char *dot = strrchr(path, '.');
	if (!dot)
		return 0;

	if ((strcasecmp(dot, ".smc") == 0 || strcasecmp(dot, ".sfc") == 0) &&
		(filesize % 1024) == 512)
		return 512;

	if (strcasecmp(dot, ".nes") == 0)
	{
		FILE *f = fopen(path, "rb");
		if (f)
		{
			unsigned char h[4];
			size_t n = fread(h, 1, 4, f);
			fclose(f);
			if (n == 4 && h[0] == 'N' && h[1] == 'E' && h[2] == 'S' && h[3] == 0x1A)
				return 16;
		}
	}
	return 0;
}

u32 RomComputeCRC(const char *rompath)
{
	struct stat st;
	if (stat(rompath, &st) != 0)
		return 0xFFFFFFFF;

	long skip = rom_header_skip(rompath, (long)st.st_size);

	FILE *f = fopen(rompath, "rb");
	if (!f)
		return 0xFFFFFFFF;
	if (skip > 0)
		fseek(f, skip, SEEK_SET);

	uLong crc = crc32(0L, Z_NULL, 0);
	static unsigned char buf[32 * 1024];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		crc = crc32(crc, buf, (uInt)n);

	fclose(f);
	return (u32)crc;
}

// --- Sidecar path / read / write ---------------------------------------------

bool RomSidecarPath(const char *rompath, char *out, size_t outsz)
{
	if (!rompath)
		return false;

	// Sidecars live in the ROM system's metadata folder ("<roms>-meta" by
	// default), named after the ROM's base filename. Read and write both go here.
	const RomSystem *sys = RomConfig.GetSystemForROM(rompath);
	if (sys && sys->meta_path[0])
	{
		char base[256];
		RomArtName(rompath, base, sizeof(base));
		int n = snprintf(out, outsz, "%s%s.xml", sys->meta_path, base);
		return n > 0 && (size_t)n < outsz;
	}

	// Safety net: a path matching no configured system (shouldn't happen for a
	// listed ROM) keeps the legacy next-to-ROM form rather than failing.
	const char *dot = strrchr(rompath, '.');
	int stem = dot ? (int)(dot - rompath) : (int)strlen(rompath);
	int n = snprintf(out, outsz, "%.*s.xml", stem, rompath);
	return n > 0 && (size_t)n < outsz;
}

void RomNormalizeTitle(const char *in, char *out, size_t outsz)
{
	if (outsz == 0)
		return;

	// Cut at the first " (" / " [" tag group (region/language/flags).
	const char *cut = NULL;
	for (const char *p = in; p[0]; ++p)
	{
		if (p[0] == ' ' && (p[1] == '(' || p[1] == '['))
		{
			cut = p;
			break;
		}
	}

	size_t len = cut ? (size_t)(cut - in) : strlen(in);
	while (len > 0 && (in[len - 1] == ' ' || in[len - 1] == '\t'))
		--len;
	if (len >= outsz)
		len = outsz - 1;
	memcpy(out, in, len);
	out[len] = '\0';
}

void RomArtName(const char *rompath, char *out, size_t outsz)
{
	if (outsz == 0)
		return;
	const char *base = strrchr(rompath, '/');
	base = base ? base + 1 : rompath;
	const char *dot = strrchr(base, '.');
	size_t len = dot ? (size_t)(dot - base) : strlen(base);
	if (len >= outsz)
		len = outsz - 1;
	memcpy(out, base, len);
	out[len] = '\0';
}

bool RomSidecarExists(const char *rompath)
{
	char xmlpath[260];
	if (!RomSidecarPath(rompath, xmlpath, sizeof(xmlpath)))
		return false;
	return CheckFile(xmlpath);
}

// Read the display title from a loaded sidecar: EN <locale> <title>, falling
// back to the <game name> attribute. Empty if neither is present.
static void ReadSidecarTitle(const pugi::xml_node &game, std::string &title)
{
	pugi::xml_node locale = game.find_child_by_attribute("locale", "lang", "EN");
	const char *t = locale.child_value("title");
	if (!t || !t[0])
		t = game.child_value("title"); // some sidecars put title at top level
	if ((!t || !t[0]))
		t = game.attribute("name").value();
	if (t && t[0])
		title = t;
}

// Write a minimal sidecar: <id>, name=filename, <crc>. Matches the subset of
// ArtFetcher's build_meta_xml that we can produce without the metadata map.
static bool WriteMinimalRomSidecar(const char *xmlpath, const char *rom_filename,
								   u32 crc)
{
	// Title = filename without extension.
	char name[256];
	snprintf(name, sizeof(name), "%s", rom_filename);
	char *dot = strrchr(name, '.');
	if (dot)
		*dot = '\0';

	char id[7];
	crc_to_game_id(crc, id);

	pugi::xml_document doc;
	pugi::xml_node decl = doc.append_child(pugi::node_declaration);
	decl.append_attribute("version") = "1.0";
	decl.append_attribute("encoding") = "UTF-8";

	pugi::xml_node game = doc.append_child("game");
	game.append_attribute("name") = name;
	game.append_child("id").text().set(id);

	char crchex[9];
	snprintf(crchex, sizeof(crchex), "%08X", (unsigned)crc);
	game.append_child("crc").text().set(crchex);

	// The <game name> attribute keeps the raw filename (the art-lookup key), but
	// the display <title> is normalized — region/language tags stripped — so it
	// matches ArtFetcher's already-clean title and seeds the grouping key (§11).
	char normTitle[64];
	RomNormalizeTitle(name, normTitle, sizeof(normTitle));

	pugi::xml_node locale = game.append_child("locale");
	locale.append_attribute("lang") = "EN";
	locale.append_child("title").text().set(normTitle);

	if (!doc.save_file(xmlpath, "\t", pugi::format_default, pugi::encoding_utf8))
	{
		gprintf("RomID: failed to write sidecar '%s'\n", xmlpath);
		return false;
	}
	return true;
}

// Copy a NUL-terminated id string into out (>=7) if it looks like a 6-char id.
static bool CopyValidID(const char *src, char *out)
{
	if (!src)
		return false;
	int i = 0;
	for (; i < 6 && src[i]; ++i)
		out[i] = src[i];
	if (i != 6)
		return false;
	out[6] = '\0';
	return true;
}

bool ResolveRomGameID(const char *rompath, const char *rom_filename,
					  char *id, std::string *sidecarTitle, bool *hashed,
					  int *players, bool *archived, bool *active)
{
	if (hashed)
		*hashed = false;
	if (players)
		*players = 1;
	if (archived)
		*archived = false;
	if (active)
		*active = false;

	char xmlpath[260];
	if (!RomSidecarPath(rompath, xmlpath, sizeof(xmlpath)))
		return false;

	if (CheckFile(xmlpath))
	{
		// Sidecar present: the hash is cached by the file's existence. Read the
		// <id> (and title) and NEVER rewrite — ArtFetcher may own a richer file.
		pugi::xml_document doc;
		if (doc.load_file(xmlpath))
		{
			pugi::xml_node game = doc.child("game");
			if (sidecarTitle)
				ReadSidecarTitle(game, *sidecarTitle);
			if (players)
			{
				// GameTDB schema (ArtFetcher follows it): <input players="N">.
				int p = game.child("input").attribute("players").as_int();
				if (p > 0)
					*players = p;
			}
			if (archived)
			{
				// Additive loader-only flag (see RomSetArchived); absent == not
				// archived. Does not participate in the id/CRC or ArtFetcher parity.
				*archived = game.child("archived").text().as_int() != 0;
			}
			if (active)
			{
				// Additive loader-only flag (see RomSetActiveVariant); absent ==
				// not the active variant. The scan reconciles exactly one active
				// per group, so an absent flag is resolved on first grouping.
				*active = game.child("activevariant").text().as_int() != 0;
			}
			if (CopyValidID(game.child_value("id"), id))
				return true;
		}
		// Sidecar exists but is malformed / has no usable <id>: fall back to
		// hashing for a stable ID, but do not clobber the existing file.
		if (hashed)
			*hashed = true;
		crc_to_game_id(RomComputeCRC(rompath), id);
		return true;
	}

	// No sidecar: hash, synthesize the ID, and write a minimal sidecar so the
	// cost is paid once.
	if (hashed)
		*hashed = true;
	u32 crc = RomComputeCRC(rompath);
	crc_to_game_id(crc, id);

	// The metadata folder may not exist yet; create it before writing.
	char dir[260];
	snprintf(dir, sizeof(dir), "%s", xmlpath);
	char *slash = strrchr(dir, '/');
	if (slash)
	{
		*slash = '\0';
		CreateSubfolder(dir);
	}

	WriteMinimalRomSidecar(xmlpath, rom_filename, crc);
	return true;
}

bool RomSetArchived(const char *rompath, bool archived)
{
	if (!rompath)
		return false;

	char xmlpath[260];
	if (!RomSidecarPath(rompath, xmlpath, sizeof(xmlpath)))
		return false;

	// The sidecar is where the durable flag lives. If the ROM has none yet,
	// resolve it first so a minimal sidecar exists to edit (this also creates
	// the meta folder on demand).
	if (!CheckFile(xmlpath))
	{
		const char *name = strrchr(rompath, '/');
		name = name ? name + 1 : rompath;
		char id[7];
		if (!ResolveRomGameID(rompath, name, id, NULL, NULL, NULL, NULL))
			return false;
	}

	pugi::xml_document doc;
	if (!doc.load_file(xmlpath))
	{
		gprintf("RomID: failed to load sidecar '%s' for archive toggle\n", xmlpath);
		return false;
	}

	pugi::xml_node game = doc.child("game");
	if (!game)
		return false;

	// <archived> is additive: set/clear the single element, leaving the id/crc
	// and every ArtFetcher-mirrored field byte-for-byte untouched.
	pugi::xml_node node = game.child("archived");
	if (!node)
		node = game.append_child("archived");
	node.text().set(archived ? "1" : "0");

	if (!doc.save_file(xmlpath, "\t", pugi::format_default, pugi::encoding_utf8))
	{
		gprintf("RomID: failed to write sidecar '%s' for archive toggle\n", xmlpath);
		return false;
	}
	return true;
}

bool RomSetActiveVariant(const char *rompath, bool active)
{
	if (!rompath)
		return false;

	char xmlpath[260];
	if (!RomSidecarPath(rompath, xmlpath, sizeof(xmlpath)))
		return false;

	// As with <archived>, the sidecar is the durable home of the flag. Resolve
	// first if the ROM has no sidecar yet so there is a file to edit (this also
	// creates the meta folder on demand).
	if (!CheckFile(xmlpath))
	{
		const char *name = strrchr(rompath, '/');
		name = name ? name + 1 : rompath;
		char id[7];
		if (!ResolveRomGameID(rompath, name, id, NULL, NULL, NULL, NULL, NULL))
			return false;
	}

	pugi::xml_document doc;
	if (!doc.load_file(xmlpath))
	{
		gprintf("RomID: failed to load sidecar '%s' for active-variant toggle\n", xmlpath);
		return false;
	}

	pugi::xml_node game = doc.child("game");
	if (!game)
		return false;

	// <activevariant> is additive: set/clear the single element, leaving the
	// id/crc and every ArtFetcher-mirrored field byte-for-byte untouched.
	pugi::xml_node node = game.child("activevariant");
	if (!node)
		node = game.append_child("activevariant");
	node.text().set(active ? "1" : "0");

	if (!doc.save_file(xmlpath, "\t", pugi::format_default, pugi::encoding_utf8))
	{
		gprintf("RomID: failed to write sidecar '%s' for active-variant toggle\n", xmlpath);
		return false;
	}
	return true;
}
