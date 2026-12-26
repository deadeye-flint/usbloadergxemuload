#ifndef _ROM_CONFIG_H_
#define _ROM_CONFIG_H_

#include <string>
#include <stdio.h>
#include <gctypes.h>
#include <vector>

//! One emulated system entry parsed from roms.conf.
//! The section `name` is only a label (logs + banner fallback text); a ROM's
//! synthetic game id is derived from the ROM content (CRC32), not the name.
typedef struct _RomSystem
{
	char name[32];          // "snes", "nes", ...
	char dol[150];          // path to emulator DOL
	char roms_path[150];    // root directory of ROMs for this system
	char art_path[150];     // OPTIONAL art root override; empty = auto-discover via settings.xml
	char icon[150];         // per-system console icon (e.g. 32x32 png) for the channel banner
	char effect[16];        // OPTIONAL channel-icon effect family: "tv" (CRT), else base (empty/none)
} RomSystem;

//! INI-like parser for roms.conf:
//!   [snes]
//!   dol  = sd:/apps/snes9xgx/boot.dol
//!   roms = usb:/roms/snes/
//!   art_path = sd:/snes9xgx    (optional; overrides settings.xml art discovery)
class CRomConfig
{
	public:
		CRomConfig();
		~CRomConfig();

		//! Parse the file at the given full path. Clears any previous entries.
		bool Load(const char *path);
		//! Drop all loaded systems.
		void RemoveAll();

		u32 Count() const { return SystemList.size(); }
		const RomSystem * GetSystem(u32 index) const;

		//! Match a system by its short name ("snes"), case-insensitive.
		const RomSystem * GetSystemByName(const char *name) const;
		//! Find the system whose roms_path is a prefix of the given ROM path.
		const RomSystem * GetSystemForROM(const char *rompath) const;

	protected:
		void ParseLine(RomSystem &sys, char *line);
		void TrimLine(char *dest, const char *src, int size);

		std::string ConfigPath;
		std::vector<RomSystem> SystemList;
};

extern CRomConfig RomConfig;

#endif
