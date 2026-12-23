/****************************************************************************
 * Copyright (C) 2012 Dimok
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 ****************************************************************************/
#ifndef CUSTOM_BANNER_H_
#define CUSTOM_BANNER_H_

#include <vector>
#include "Banner.h"

class CustomBanner : public Banner
{
public:

	CustomBanner();
	virtual ~CustomBanner();
	void SetBannerText(const char *text_name, const char *text);
	//! Set the string of a text pane in the icon layout (fallback text panes).
	void SetIconText(const char *text_name, const char *text);
	void SetBannerPngImage(const char *tex_name, const u8 * img, u32 imgSize);
	void SetIconPngImage(const char *tex_name, const u8 * img, u32 imgSize);
	//! Like SetIconPngImage but letterbox/pillarbox the PNG onto a transparent
	//! canvas of the given width:height aspect first, so a logo whose shape does
	//! not match its (fixed) pane is centred and padded instead of stretched.
	void SetIconPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, float targetAspect);
	//! Like SetIconPngImage but crop the PNG to the given width:height aspect first
	//! (centred), so the image fills its (fixed) pane with no distortion -- the
	//! overflow on the long dimension is cropped (cf. CSS object-fit: cover).
	void SetIconPngImageCropped(const char *tex_name, const u8 * img, u32 imgSize, float targetAspect);
	//! width/height aspect of an icon-layout pane by name (0 if not found).
	float GetIconPaneAspect(const char *pane_name);
	void SetBannerTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt);
	void SetIconTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt);
	void SetBannerTextureScale(float scale);
	void SetBannerPaneVisible(const char *pane, bool visible);
	//! Show/hide a pane in the icon layout (used to pick image vs fallback text).
	void SetIconPaneVisible(const char *pane, bool visible);
private:
	u8 *LoadTextureFromPng(const u8 * img, u32 imgSize, int *width, int *height);
	u8 *LoadTextureFromPngPadded(const u8 * img, u32 imgSize, float targetAspect, int *width, int *height);
	u8 *LoadTextureFromPngCropped(const u8 * img, u32 imgSize, float targetAspect, int *width, int *height);
	// text_list now lives in Banner so it swaps with the layouts (see Banner::swap).
};

#endif /*CUSTOM_BANNER_H_*/
