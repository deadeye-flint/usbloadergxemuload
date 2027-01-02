/****************************************************************************
 * ROM Settings menu — ROM-launcher options: banner cache + user-managed
 * systems (add/remove, per-system paths, effect, channel icon and cover
 * overlay). The menu is
 * the primary editor of roms.xml (see CRomConfig). Built as a dynamic,
 * sectioned OptionList (LoaderSettings style), so the rows are rebuilt whenever
 * the system list changes; a parallel `rows` table maps each visible row to the
 * action it performs.
 ****************************************************************************/
#ifndef ROMSETTINGS_MENU_HPP_
#define ROMSETTINGS_MENU_HPP_

#include <vector>
#include "SettingsMenu.hpp"

class RomSettingsMenu : public SettingsMenu
{
	public:
		RomSettingsMenu();
	protected:
		//! What a visible option row does when clicked. SYS_* rows carry a
		//! system index; the rest ignore it. NONE rows are separators/headers.
		enum RomRowType
		{
			ROW_NONE = 0,
			ROW_GROUP_VARIANTS,
			ROW_ARCHIVE_MODE,
			ROW_ARCHIVE_ALL,
			ROW_UNARCHIVE_ALL,
			ROW_ARCHIVE_UNRATED,
			ROW_UNARCHIVE_RATED,
			ROW_BNR_CACHE_PATH,
			ROW_CACHE_TOGGLE,
			ROW_CLEAR_CACHE,
			ROW_AUTODETECT,
			ROW_ADD_SYSTEM,
			ROW_SYS_NAME,
			ROW_SYS_DOL,
			ROW_SYS_ROMS,
			ROW_SYS_META,
			ROW_SYS_COVER,
			ROW_SYS_SCREENSHOT,
			ROW_SYS_LOGO,
			ROW_SYS_TITLE,
			ROW_SYS_EFFECT,
			ROW_SYS_ICON,
			ROW_SYS_OVERLAY,
			ROW_SYS_REMOVE
		};
		struct RomRow { RomRowType type; int sysIndex; };

		void BuildOptions();
		void SetOptionValues();
		int GetMenuInternal();

		//! Append one row: set its name and record its action in `rows`.
		void AddRow(RomRowType type, int sysIndex, const char *name);
		//! Modal device browser into `buf` (folder picker when `folder`, else a
		//! file picker). Returns 1 when a path was chosen. Mirrors
		//! CustomPathsSM::ChangePath.
		int BrowseFor(char *buf, int size, bool folder);
		//! Drop the on-disk ROM banner cache after a render-affecting edit
		//! (icon/effect/art path), so banners rebuild with the new settings.
		void InvalidateRomBanners();

		OptionList GuiOptions;
		std::vector<RomRow> rows;
};

#endif
