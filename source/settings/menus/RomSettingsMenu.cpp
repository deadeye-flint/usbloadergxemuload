/****************************************************************************
 * ROM Settings menu — see RomSettingsMenu.hpp and docs/ROM_BANNER_CACHE.md.
 ****************************************************************************/
#include "RomSettingsMenu.hpp"
#include "settings/CSettings.h"
#include "prompts/PromptWindows.h"
#include "language/gettext.h"
#include "FileOperations/fileops.h"

static const char * OnOffText[] =
{
	trNOOP( "OFF" ),
	trNOOP( "ON" )
};

RomSettingsMenu::RomSettingsMenu()
	: SettingsMenu(tr("ROM Settings"), &GuiOptions, MENU_NONE)
{
	int Idx = 0;
	Options->SetName(Idx++, "%s", tr( "Cache ROM Banners" ));
	Options->SetName(Idx++, "%s", tr( "Clear ROM Banner Cache" ));

	SetOptionValues();
}

void RomSettingsMenu::SetOptionValues()
{
	int Idx = 0;

	//! Settings: Cache ROM Banners
	Options->SetValue(Idx++, "%s", tr(OnOffText[Settings.CacheRomBNRFiles]));

	//! Settings: Clear ROM Banner Cache (action row — no value)
	Options->SetValue(Idx++, " ");
}

int RomSettingsMenu::GetMenuInternal()
{
	int ret = optionBrowser->GetClickedOption();

	if (ret < 0)
		return MENU_NONE;

	int Idx = -1;

	//! Settings: Cache ROM Banners
	if (ret == ++Idx)
	{
		if (++Settings.CacheRomBNRFiles >= MAX_ON_OFF) Settings.CacheRomBNRFiles = 0;
	}

	//! Settings: Clear ROM Banner Cache
	else if (ret == ++Idx)
	{
		int choice = WindowPrompt(tr("Clear ROM Banner Cache"),
			tr("Delete all cached ROM banners? They are rebuilt automatically the next time each ROM is browsed."),
			tr("Yes"), tr("Cancel"));
		if (choice == 1)
		{
			RemoveDirectory(Settings.RomBNRCachePath);
			WindowPrompt(tr("Clear ROM Banner Cache"), tr("ROM banner cache cleared."), tr("OK"));
		}
	}

	SetOptionValues();

	return MENU_NONE;
}
