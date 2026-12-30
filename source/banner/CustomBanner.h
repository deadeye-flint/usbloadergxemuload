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
#include "RomBannerCache.h"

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
	//! canvas of the given target width:height first, so a logo whose shape does
	//! not match its (fixed) pane is centred and padded instead of stretched. The
	//! result is resampled to exactly targetW x targetH (the pane's own pixel size)
	//! -- an icon is drawn tiny, so holding a source-res texture wastes MEM2 and
	//! makes GX bilinear-undersample (no mipmaps); scaling down up front is both
	//! smaller and cleaner.
	//! Returns true if the image decoded and was applied; false (pane left on its
	//! embedded template texture) if the PNG was missing/invalid -- callers use this
	//! to fall back to text/default instead of letting the template bleed through.
	bool SetIconPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH);
	//! Like SetIconPngImage but crop the PNG to targetW:targetH (centred) and
	//! resample to exactly targetW x targetH, so the image fills its (fixed) pane
	//! with no distortion -- overflow on the long dimension is cropped (cf. CSS
	//! object-fit: cover). See SetIconPngImageAspect for why it scales to pane size
	//! and what the bool return means.
	bool SetIconPngImageCropped(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH);
	//! width/height aspect of an icon-layout pane by name (0 if not found).
	float GetIconPaneAspect(const char *pane_name);
	//! Pixel width/height of an icon-layout pane by name. Returns false (and leaves
	//! *w/*h untouched) if the pane is missing or degenerate.
	bool GetIconPaneSize(const char *pane_name, int *w, int *h);
	//! Banner-layout versions of the icon aspect/crop helpers (same semantics).
	//! Aspect = letterbox/pillarbox onto a transparent canvas of targetW x targetH.
	//! topLeft=true anchors the image at the pane's top-left (pad on right/bottom only)
	//! instead of centring it -- use it when the pane itself is top/left aligned so the
	//! visible logo hugs that corner rather than floating in the middle of the pad.
	bool SetBannerPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH, bool topLeft = false);
	//! Crop the PNG to aspectW:aspectH (centred) but keep it at ~source resolution
	//! (unlike the icon crop, which downsamples to the pane). The banner screenshot
	//! is drawn large and must stay crisp under the nearest-neighbour filter, so we
	//! let GX scale the native-res crop up to the pane instead of CPU-resampling it.
	bool SetBannerPngImageCroppedNative(const char *tex_name, const u8 * img, u32 imgSize, int aspectW, int aspectH);
	//! Pixel width/height of a banner-layout pane by name. False if missing/degenerate.
	bool GetBannerPaneSize(const char *pane_name, int *w, int *h);
	void SetBannerTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt);
	void SetIconTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt);
	void SetBannerTextureScale(float scale);
	void SetBannerPaneVisible(const char *pane, bool visible);
	//! Show/hide a pane in the icon layout (used to pick image vs fallback text).
	void SetIconPaneVisible(const char *pane, bool visible);

	//! ROM banner cache (docs/ROM_BANNER_CACHE.md). While a recorder is attached,
	//! the six lowest-level setters above append a BannerOp to it (all the higher-
	//! level PngImage helpers funnel through those, so the recording captures the
	//! post-resample texels, not PNGs). Pass NULL to stop recording.
	void SetRecorder(BannerOpLog *log) { recorder = log; }
	//! ROM banners inject runtime art that must render with nearest-neighbour
	//! filtering (native pixel look); every other banner keeps the framework's
	//! LINEAR default. Set once after Load*; it applies to every texture the
	//! Set*Texture setters inject (fresh compose and cache replay alike).
	void SetNearestFilter(bool on) { nearestFilter = on; }
	//! Replay a recorded op list onto this banner's icon (icon=true) or banner
	//! layout. TEX ops go through SetIcon/BannerTexture (preserving GX_NEAR); the
	//! caller must have LoadIcon/LoadBanner'd the matching template first.
	void ReplayOps(const BannerOpLog &log, bool icon);
private:
	u8 *LoadTextureFromPng(const u8 * img, u32 imgSize, int *width, int *height);
	u8 *LoadTextureFromPngPadded(const u8 * img, u32 imgSize, int targetW, int targetH, int *width, int *height, bool topLeft = false);
	u8 *LoadTextureFromPngCropped(const u8 * img, u32 imgSize, int targetW, int targetH, int *width, int *height);
	u8 *LoadTextureFromPngCroppedNative(const u8 * img, u32 imgSize, int aspectW, int aspectH, int *width, int *height);
	// text_list now lives in Banner so it swaps with the layouts (see Banner::swap).

	//! Append a BOP_TEX op (TPL-wrapped texels) to the recorder, if attached.
	void recordTexture(const char *name, const u8 *data, float width, float height, u8 fmt);
	//! Append a BOP_TEXT / BOP_VIS op to the recorder, if attached.
	void recordText(const char *name, const char *text);
	void recordVis(const char *name, bool visible);

	//! When true, Set*Texture inject textures with GX_NEAR filtering (see SetNearestFilter).
	bool nearestFilter;
	//! When non-NULL, the lowest-level setters append their op here (see SetRecorder).
	BannerOpLog *recorder;
};

#endif /*CUSTOM_BANNER_H_*/
