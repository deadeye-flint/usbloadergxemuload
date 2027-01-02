/****************************************************************************
 * ROM Settings menu — see RomSettingsMenu.hpp.
 ****************************************************************************/
#include <string.h>
#include <strings.h>

#include "RomSettingsMenu.hpp"
#include "settings/CSettings.h"
#include "settings/CRomConfig.h"
#include "settings/RomArtPaths.h"
#include "usbloader/RomList.h"
#include "prompts/PromptWindows.h"
#include "prompts/filebrowser.h"
#include "language/gettext.h"
#include "FileOperations/fileops.h"
#include "menu.h"

static const char * OnOffText[] =
{
	trNOOP( "OFF" ),
	trNOOP( "ON" )
};

//! Effect families the user can cycle through ("" = plain base animation).
static const char * kEffects[] = { "", "tv", "dmg" };
static const int    kNumEffects = sizeof(kEffects) / sizeof(kEffects[0]);

//! Built-in channel icons baked into the app (data/images/icon_system/<id>.png).
//! Keep in sync with that folder. The menu cycles these plus a "Custom" slot.
static const char * kBuiltinIcons[] =
{
	"snes", "nes", "gb", "gbc", "gba", "genesis", "mastersystem", "gamegear"
};
static const int kNumBuiltinIcons = sizeof(kBuiltinIcons) / sizeof(kBuiltinIcons[0]);

//! Built-in cover overlays baked into the app (data/images/cover_overlay/ovl_<id>.png).
//! Keep in sync with that folder. The menu cycles "(none)" + these + a "Custom" slot.
static const char * kBuiltinOverlays[] =
{
	"gb", "gba", "gbc", "genesis", "nes", "snes"
};
static const int kNumBuiltinOverlays = sizeof(kBuiltinOverlays) / sizeof(kBuiltinOverlays[0]);

//! Last path component (for displaying a custom icon compactly).
static const char * BaseName(const char *p)
{
	const char *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

//! Confirm, run a bulk archive op over every ROM, then report how many changed.
static void DoBulkArchive(RomList::BulkArchive mode, const char *title, const char *confirm)
{
	if (WindowPrompt(title, confirm, tr("Yes"), tr("Cancel")) != 1)
		return;

	int n = RomList::Instance()->ArchiveBulk(mode);

	char msg[128];
	snprintf(msg, sizeof(msg), "%i %s", n, tr("game(s) updated."));
	WindowPrompt(title, msg, tr("OK"));
}

RomSettingsMenu::RomSettingsMenu()
	: SettingsMenu(tr("ROM Settings"), &GuiOptions, MENU_NONE)
{
	BuildOptions();
	SetOptionValues();
}

//! Rebuild every row from the current RomConfig state, recording each row's
//! action in `rows`. Call whenever the system list changes structurally.
void RomSettingsMenu::BuildOptions()
{
	HaltGui();

	Options->ClearList();
	rows.clear();

	//! --- Library ---
	AddRow(ROW_NONE,            -1, tr("=== Library"));
	AddRow(ROW_GROUP_VARIANTS,  -1, tr("Group Regional Variants"));
	AddRow(ROW_ARCHIVE_MODE,    -1, tr("Show Archived Games"));
	AddRow(ROW_ARCHIVE_ALL,     -1, tr("Archive All Games"));
	AddRow(ROW_UNARCHIVE_ALL,   -1, tr("Un-archive All Games"));
	AddRow(ROW_ARCHIVE_UNRATED, -1, tr("Archive Non-rated Games"));
	AddRow(ROW_UNARCHIVE_RATED, -1, tr("Un-archive Rated Games"));

	//! --- Banner cache ---
	AddRow(ROW_NONE,           -1, tr("=== Banner Cache"));
	AddRow(ROW_BNR_CACHE_PATH, -1, tr("Banner Cache Path"));
	AddRow(ROW_CACHE_TOGGLE,   -1, tr("Cache ROM Banners"));
	AddRow(ROW_CLEAR_CACHE,    -1, tr("Clear ROM Banner Cache"));

	//! --- Systems ---
	AddRow(ROW_NONE,       -1, tr("=== Systems"));
	AddRow(ROW_AUTODETECT, -1, tr("Auto-detect Emulators"));
	AddRow(ROW_ADD_SYSTEM, -1, tr("Add System"));

	for (u32 i = 0; i < RomConfig.Count(); ++i)
	{
		const RomSystem *sys = RomConfig.GetSystem(i);
		if (!sys)
			continue;

		char header[64];
		snprintf(header, sizeof(header), "--==   %s", sys->name);
		AddRow(ROW_NONE, (int)i, header);

		AddRow(ROW_SYS_NAME,       (int)i, tr("Name"));
		AddRow(ROW_SYS_DOL,        (int)i, tr("Emulator DOL"));
		AddRow(ROW_SYS_ROMS,       (int)i, tr("ROMs Path"));
		AddRow(ROW_SYS_META,       (int)i, tr("Metadata Folder"));
		AddRow(ROW_SYS_COVER,      (int)i, tr("Cover Folder"));
		AddRow(ROW_SYS_SCREENSHOT, (int)i, tr("Screenshots Folder"));
		AddRow(ROW_SYS_LOGO,       (int)i, tr("Logos Folder"));
		AddRow(ROW_SYS_TITLE,      (int)i, tr("Titles Folder"));
		AddRow(ROW_SYS_EFFECT,     (int)i, tr("Effect"));
		AddRow(ROW_SYS_ICON,       (int)i, tr("Icon"));
		AddRow(ROW_SYS_OVERLAY,    (int)i, tr("Cover Overlay"));
		AddRow(ROW_SYS_REMOVE,     (int)i, tr("Remove System"));
	}

	ResumeGui();
}

void RomSettingsMenu::AddRow(RomRowType type, int sysIndex, const char *name)
{
	int idx = (int)rows.size();
	Options->SetName(idx, "%s", name);

	RomRow r = { type, sysIndex };
	rows.push_back(r);
}

void RomSettingsMenu::SetOptionValues()
{
	for (u32 i = 0; i < rows.size(); ++i)
	{
		const RomRow &row = rows[i];
		const RomSystem *sys = (row.sysIndex >= 0) ? RomConfig.GetSystem(row.sysIndex) : NULL;

		switch (row.type)
		{
			case ROW_NONE:
				Options->SetValue(i, "==--   ");
				break;

			case ROW_GROUP_VARIANTS:
				// ON collapses regional variants (USA/Europe/…) of the same game
				// into one library entry; OFF lists every ROM file separately.
				Options->SetValue(i, "%s", tr(OnOffText[Settings.RomGroupVariants ? 1 : 0]));
				break;

			case ROW_ARCHIVE_MODE:
				// Any nonzero reads as ON (self-heals via the MAX_ON_OFF wrap in
				// GetMenuInternal, same as the cache toggle below).
				Options->SetValue(i, "%s", tr(OnOffText[Settings.RomArchiveMode ? 1 : 0]));
				break;

			case ROW_BNR_CACHE_PATH:
				Options->SetValue(i, "%s", Settings.RomBNRCachePath);
				break;

			case ROW_CACHE_TOGGLE:
				// Guard the array index: a hand-edited config could hold a value
				// outside [0,1]; any nonzero reads as ON. (A real toggle self-heals
				// via the MAX_ON_OFF wrap in GetMenuInternal.)
				Options->SetValue(i, "%s", tr(OnOffText[Settings.CacheRomBNRFiles ? 1 : 0]));
				break;

			case ROW_SYS_NAME:
				Options->SetValue(i, "%s", sys ? sys->name : "");
				break;
			case ROW_SYS_DOL:
				Options->SetValue(i, "%s", (sys && sys->dol[0]) ? sys->dol : tr("(not set)"));
				break;
			case ROW_SYS_ROMS:
				Options->SetValue(i, "%s", (sys && sys->roms_path[0]) ? sys->roms_path : tr("(not set)"));
				break;
			case ROW_SYS_META:
				Options->SetValue(i, "%s", (sys && sys->meta_path[0]) ? sys->meta_path : tr("(not set)"));
				break;
			case ROW_SYS_COVER:
				Options->SetValue(i, "%s", (sys && sys->cover_path[0]) ? sys->cover_path : tr("(not set)"));
				break;
			case ROW_SYS_SCREENSHOT:
				Options->SetValue(i, "%s", (sys && sys->screenshot_path[0]) ? sys->screenshot_path : tr("(not set)"));
				break;
			case ROW_SYS_LOGO:
				Options->SetValue(i, "%s", (sys && sys->logo_path[0]) ? sys->logo_path : tr("(not set)"));
				break;
			case ROW_SYS_TITLE:
				Options->SetValue(i, "%s", (sys && sys->title_path[0]) ? sys->title_path : tr("(not set)"));
				break;
			case ROW_SYS_EFFECT:
				Options->SetValue(i, "%s", (sys && sys->effect[0]) ? sys->effect : tr("none"));
				break;
			case ROW_SYS_ICON:
				if (sys && RomIconIsCustom(sys->icon))
					Options->SetValue(i, "%s", BaseName(sys->icon));
				else
					Options->SetValue(i, "%s", (sys && sys->icon[0]) ? sys->icon : tr("(none)"));
				break;
			case ROW_SYS_OVERLAY:
				if (!sys || !sys->overlay[0])
					Options->SetValue(i, "%s", tr("(none)"));
				else if (RomOverlayIsCustom(sys->overlay))
					Options->SetValue(i, "%s", BaseName(sys->overlay));
				else
					Options->SetValue(i, "%s", sys->overlay);
				break;

			//! Action rows have no value column.
			case ROW_ARCHIVE_ALL:
			case ROW_UNARCHIVE_ALL:
			case ROW_ARCHIVE_UNRATED:
			case ROW_UNARCHIVE_RATED:
			case ROW_CLEAR_CACHE:
			case ROW_AUTODETECT:
			case ROW_ADD_SYSTEM:
			case ROW_SYS_REMOVE:
			default:
				Options->SetValue(i, " ");
				break;
		}
	}
}

int RomSettingsMenu::BrowseFor(char *buf, int size, bool folder)
{
	char entered[300];
	snprintf(entered, sizeof(entered), "%s", (buf && buf[0]) ? buf : "sd:/");

	HaltGui();
	GuiWindow *parent = (GuiWindow *) parentElement;
	if (parent) parent->SetState(STATE_DISABLED);
	this->SetState(STATE_DEFAULT);
	this->Remove(optionBrowser);
	ResumeGui();

	int result = folder
		? BrowseDevice(entered, sizeof(entered), FB_DEFAULT, noFILES)
		: BrowseDevice(entered, sizeof(entered), FB_DEFAULT);

	if (parent) parent->SetState(STATE_DEFAULT);
	this->Append(optionBrowser);

	if (result == 1)
	{
		if (folder && entered[0] && entered[strlen(entered) - 1] != '/')
			strcat(entered, "/");
		snprintf(buf, size, "%s", entered);
	}

	return result;
}

void RomSettingsMenu::InvalidateRomBanners()
{
	ClearRomArtCache();
	if (Settings.RomBNRCachePath[0])
		RemoveDirectory(Settings.RomBNRCachePath);
}

int RomSettingsMenu::GetMenuInternal()
{
	int ret = optionBrowser->GetClickedOption();
	if (ret < 0 || ret >= (int)rows.size())
		return MENU_NONE;

	const RomRow row = rows[ret];
	RomSystem *sys = (row.sysIndex >= 0) ? RomConfig.GetSystemMutable(row.sysIndex) : NULL;
	bool rebuild = false;

	switch (row.type)
	{
		case ROW_GROUP_VARIANTS:
			// Toggle regional-variant grouping. Drop the list so the next browse
			// rebuilds it: ON regroups and reconciles active flags, OFF lists every
			// ROM file flat again (see RomList::LoadROMList).
			if (++Settings.RomGroupVariants >= MAX_ON_OFF) Settings.RomGroupVariants = 0;
			RomList::Instance()->clear();
			break;

		case ROW_ARCHIVE_MODE:
			// Global filter: OFF shows the normal library (non-archived ROMs),
			// ON shows only archived ones. Drop the list so it rebuilds with the
			// new filter on the next browse (see RomList::LoadROMList).
			if (++Settings.RomArchiveMode >= MAX_ON_OFF) Settings.RomArchiveMode = 0;
			RomList::Instance()->clear();
			break;

		case ROW_ARCHIVE_ALL:
			DoBulkArchive(RomList::BULK_ARCHIVE_ALL, tr("Archive All Games"),
				tr("Archive every game? They stay installed (files are not moved) but drop out of your normal library."));
			break;

		case ROW_UNARCHIVE_ALL:
			DoBulkArchive(RomList::BULK_UNARCHIVE_ALL, tr("Un-archive All Games"),
				tr("Un-archive every game so they all show in your normal library again?"));
			break;

		case ROW_ARCHIVE_UNRATED:
			DoBulkArchive(RomList::BULK_ARCHIVE_UNRATED, tr("Archive Non-rated Games"),
				tr("Archive every game that has no favorite star rating? Rated games stay in your normal library."));
			break;

		case ROW_UNARCHIVE_RATED:
			DoBulkArchive(RomList::BULK_UNARCHIVE_RATED, tr("Un-archive Rated Games"),
				tr("Un-archive every game that has a favorite star rating?"));
			break;

		case ROW_BNR_CACHE_PATH:
			BrowseFor(Settings.RomBNRCachePath, sizeof(Settings.RomBNRCachePath), true);
			break;

		case ROW_CACHE_TOGGLE:
			if (++Settings.CacheRomBNRFiles >= MAX_ON_OFF) Settings.CacheRomBNRFiles = 0;
			break;

		case ROW_CLEAR_CACHE:
		{
			int choice = WindowPrompt(tr("Clear ROM Banner Cache"),
				tr("Delete all cached ROM banners? They are rebuilt automatically the next time each ROM is browsed."),
				tr("Yes"), tr("Cancel"));
			if (choice == 1)
			{
				if (Settings.RomBNRCachePath[0])
					RemoveDirectory(Settings.RomBNRCachePath);
				WindowPrompt(tr("Clear ROM Banner Cache"), tr("ROM banner cache cleared."), tr("OK"));
			}
			break;
		}

		case ROW_AUTODETECT:
		{
			int choice = WindowPrompt(tr("Auto-detect Emulators"),
				tr("Scan for installed GX emulators and rebuild the system list? This replaces all current ROM systems."),
				tr("Yes"), tr("Cancel"));
			if (choice == 1)
			{
				if (RomConfig.GenerateDefaults())
				{
					RomConfig.Save();
					InvalidateRomBanners();
					WindowPrompt(tr("Auto-detect Emulators"), tr("System list rebuilt from the installed emulators."), tr("OK"));
				}
				else
				{
					WindowPrompt(tr("Auto-detect Emulators"), tr("No GX emulators were found on SD or USB."), tr("OK"));
				}
				rebuild = true;
			}
			break;
		}

		case ROW_ADD_SYSTEM:
		{
			char name[32] = "";
			if (OnScreenKeyboard(name, sizeof(name), 0))
			{
				if (RomConfig.AddSystem(name) < 0)
					WindowPrompt(tr("Add System"), tr("That name is empty or already in use."), tr("OK"));
				else
				{
					RomConfig.Save();
					rebuild = true;
				}
			}
			break;
		}

		case ROW_SYS_NAME:
		{
			if (!sys) break;
			char name[32];
			snprintf(name, sizeof(name), "%s", sys->name);
			if (OnScreenKeyboard(name, sizeof(name), 0))
			{
				if (!RomConfig.RenameSystem(row.sysIndex, name))
					WindowPrompt(tr("Name"), tr("That name is empty or already in use."), tr("OK"));
				else
				{
					ClearRomArtCache(); // name keys the art cache
					RomConfig.Save();
					rebuild = true;     // the section header text changes
				}
			}
			break;
		}

		case ROW_SYS_DOL:
			if (sys && BrowseFor(sys->dol, sizeof(sys->dol), false) == 1)
				RomConfig.Save();
			break;

		case ROW_SYS_ROMS:
			if (sys && BrowseFor(sys->roms_path, sizeof(sys->roms_path), true) == 1)
				RomConfig.Save();
			break;

		case ROW_SYS_META:
			if (sys && BrowseFor(sys->meta_path, sizeof(sys->meta_path), true) == 1)
				RomConfig.Save();
			break;

		case ROW_SYS_COVER:
			if (sys && BrowseFor(sys->cover_path, sizeof(sys->cover_path), true) == 1)
			{
				RomConfig.Save();
				InvalidateRomBanners();
			}
			break;

		case ROW_SYS_SCREENSHOT:
			if (sys && BrowseFor(sys->screenshot_path, sizeof(sys->screenshot_path), true) == 1)
			{
				RomConfig.Save();
				InvalidateRomBanners();
			}
			break;

		case ROW_SYS_LOGO:
			if (sys && BrowseFor(sys->logo_path, sizeof(sys->logo_path), true) == 1)
			{
				RomConfig.Save();
				InvalidateRomBanners();
			}
			break;

		case ROW_SYS_TITLE:
			if (sys && BrowseFor(sys->title_path, sizeof(sys->title_path), true) == 1)
			{
				RomConfig.Save();
				InvalidateRomBanners();
			}
			break;

		case ROW_SYS_EFFECT:
		{
			if (!sys) break;
			int cur = 0;
			for (int i = 0; i < kNumEffects; ++i)
				if (strcasecmp(sys->effect, kEffects[i]) == 0) { cur = i; break; }
			cur = (cur + 1) % kNumEffects;
			snprintf(sys->effect, sizeof(sys->effect), "%s", kEffects[cur]);
			RomConfig.Save();
			InvalidateRomBanners();
			break;
		}

		case ROW_SYS_ICON:
		{
			if (!sys) break;
			// Determine the current slot: a built-in index, or the Custom slot.
			int cur = kNumBuiltinIcons; // default to Custom if unmatched
			if (!RomIconIsCustom(sys->icon))
			{
				cur = 0;
				for (int i = 0; i < kNumBuiltinIcons; ++i)
					if (strcasecmp(sys->icon, kBuiltinIcons[i]) == 0) { cur = i; break; }
			}
			int next = (cur + 1) % (kNumBuiltinIcons + 1);
			if (next < kNumBuiltinIcons)
				snprintf(sys->icon, sizeof(sys->icon), "%s", kBuiltinIcons[next]);
			else
			{
				// Custom slot: pick a PNG from disk; a cancel advances to the first
				// built-in (the slot after Custom) so the cycle never gets stuck on
				// the last built-in.
				char path[150];
				snprintf(path, sizeof(path), "%s", RomIconIsCustom(sys->icon) ? sys->icon : "sd:/");
				if (BrowseFor(path, sizeof(path), false) == 1)
					snprintf(sys->icon, sizeof(sys->icon), "%s", path);
				else
					snprintf(sys->icon, sizeof(sys->icon), "%s", kBuiltinIcons[0]);
			}
			RomConfig.Save();
			InvalidateRomBanners();
			break;
		}

		case ROW_SYS_OVERLAY:
		{
			if (!sys) break;
			// Cycle order: built-in overlays (0..N-1) -> (none) -> Custom -> wrap.
			// (none) sits before Custom so it's reachable by plain clicking, never
			// gated behind the file browser; cancelling the browser advances to the
			// first built-in rather than trapping on the Custom slot.
			const int kNone   = kNumBuiltinOverlays;     // "(none)" slot
			const int kCustom = kNumBuiltinOverlays + 1; // "Custom" slot
			const int kSlots  = kNumBuiltinOverlays + 2;
			int cur;
			if (!sys->overlay[0])
				cur = kNone;
			else if (RomOverlayIsCustom(sys->overlay))
				cur = kCustom;
			else
			{
				cur = kCustom; // unmatched bare token -> treat as Custom
				for (int i = 0; i < kNumBuiltinOverlays; ++i)
					if (strcasecmp(sys->overlay, kBuiltinOverlays[i]) == 0) { cur = i; break; }
			}
			int next = (cur + 1) % kSlots;
			if (next < kNumBuiltinOverlays)
				snprintf(sys->overlay, sizeof(sys->overlay), "%s", kBuiltinOverlays[next]);
			else if (next == kNone)
				sys->overlay[0] = '\0';
			else
			{
				// Custom slot: pick a PNG from disk; a cancel advances to the first
				// built-in (the slot after Custom) so the cycle never gets stuck.
				char path[150];
				snprintf(path, sizeof(path), "%s", RomOverlayIsCustom(sys->overlay) ? sys->overlay : "sd:/");
				if (BrowseFor(path, sizeof(path), false) == 1)
					snprintf(sys->overlay, sizeof(sys->overlay), "%s", path);
				else
					snprintf(sys->overlay, sizeof(sys->overlay), "%s", kBuiltinOverlays[0]);
			}
			RomConfig.Save();
			InvalidateRomBanners();
			break;
		}

		case ROW_SYS_REMOVE:
		{
			if (!sys) break;
			int choice = WindowPrompt(tr("Remove System"),
				tr("Remove this system from the ROM launcher?"),
				tr("Yes"), tr("Cancel"));
			if (choice == 1)
			{
				ClearRomArtCache();
				RomConfig.RemoveSystem(row.sysIndex);
				RomConfig.Save();
				rebuild = true;
			}
			break;
		}

		case ROW_NONE:
		default:
			break;
	}

	if (rebuild)
		BuildOptions();

	SetOptionValues();

	return MENU_NONE;
}
