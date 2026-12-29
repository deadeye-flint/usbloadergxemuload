/****************************************************************************
 * ROM Settings menu — ROM-launcher options (currently the ROM banner cache).
 * A future home for the roms.conf path and related options too.
 ****************************************************************************/
#ifndef ROMSETTINGS_MENU_HPP_
#define ROMSETTINGS_MENU_HPP_

#include "SettingsMenu.hpp"

class RomSettingsMenu : public SettingsMenu
{
	public:
		RomSettingsMenu();
	protected:
		void SetOptionValues();
		int GetMenuInternal();

		OptionList GuiOptions;
};

#endif
