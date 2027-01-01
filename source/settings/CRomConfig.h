#ifndef _ROM_CONFIG_H_
#define _ROM_CONFIG_H_

#include <string>
#include <stdio.h>
#include <gctypes.h>
#include <vector>

//! One emulated system entry stored in roms.xml.
//! `name` is the system's identity AND display label (menu section header,
//! banner fallback text, log id). It must be UNIQUE: it keys the art-folder
//! cache (RomArtPaths) and identifies the system in the settings menu. A ROM's
//! synthetic game id is derived from the ROM content (CRC32), not the name.
typedef struct _RomSystem
{
	char name[32];            // "snes", "nes", ... (unique identity + label)
	char dol[150];            // path to emulator DOL
	char roms_path[150];      // root directory of ROMs for this system
	char meta_path[150];      // per-ROM sidecar XML folder (default: sibling "<roms>-meta")
	char cover_path[150];     // absolute covers folder
	char screenshot_path[150];// absolute screenshots folder
	char logo_path[150];      // absolute logos folder (default: sibling of cover)
	char title_path[150];     // absolute title-screens folder (default: sibling of cover)
	char effect[16];          // channel-icon effect family: "tv" | "dmg" | "" (base)
	char icon[150];           // built-in icon id ("snes") OR a file path (custom)
	char overlay[150];        // cover overlay: built-in id ("snes" -> ovl_snes.png)
	                          // OR a file path (custom); "" = no overlay
} RomSystem;

//! True if `icon` names a custom file (contains a path separator or device
//! prefix); false if it is a bare built-in resource id resolved as <icon>.png.
bool RomIconIsCustom(const char *icon);

//! True if `overlay` names a custom file (path separator / device prefix);
//! false if it is a bare built-in id resolved as cover_overlay/ovl_<id>.png.
bool RomOverlayIsCustom(const char *overlay);

//! XML config store for roms.xml (<RomConfig><System name="..">..</System>..</>).
//! The settings menu is the primary editor: Load() parses, Save() writes back,
//! and the Add/Remove/Rename/GetSystemMutable API lets the menu mutate the list.
class CRomConfig
{
	public:
		CRomConfig();
		~CRomConfig();

		//! Parse roms.xml at the given full path. Clears any previous entries.
		bool Load(const char *path);
		//! Write the current list back to the configured path.
		bool Save();
		//! Drop all loaded systems.
		void RemoveAll();

		//! Scan every mounted device (SD + usb1..usb8, the loader's own device
		//! first) for the known GX emulators and (re)build the system list with
		//! sensible defaults: paths come from each emulator's settings.xml, or,
		//! for Genesis Plus GX, from its hardcoded "genplus" data-folder layout
		//! (located independently of the boot.dol, possibly on another device).
		//! Replaces any current entries. Caller is expected to Save() afterwards.
		bool GenerateDefaults();

		u32 Count() const { return SystemList.size(); }
		const RomSystem * GetSystem(u32 index) const;
		//! Mutable access for the settings menu. NULL if index out of range.
		RomSystem * GetSystemMutable(u32 index);

		//! Append a new system with the given (unique) name. Returns its index,
		//! or -1 if the name is empty or already in use.
		int AddSystem(const char *name);
		//! Remove the system at index.
		void RemoveSystem(u32 index);
		//! Rename the system at index; fails if newName is empty/duplicate.
		bool RenameSystem(u32 index, const char *newName);

		//! Match a system by its short name ("snes"), case-insensitive.
		const RomSystem * GetSystemByName(const char *name) const;
		//! Find the system whose roms_path is a prefix of the given ROM path.
		const RomSystem * GetSystemForROM(const char *rompath) const;

		const std::string & GetConfigPath() const { return ConfigPath; }

	protected:
		std::string ConfigPath;
		std::vector<RomSystem> SystemList;
};

extern CRomConfig RomConfig;

#endif
