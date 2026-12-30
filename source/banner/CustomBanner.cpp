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
#include <malloc.h>
#include "CustomBanner.h"
#include "ImageOperations/TextureConverter.h"
#include "utils/StringTools.h"
#include "gecko.h"


CustomBanner::CustomBanner()
	: nearestFilter(false), recorder(NULL)
{
}

//! Append a TEX op for a texture just set on either layout. data is the GX-tiled
//! buffer LoadTextureData copied, so we grab exactly GX_GetTexBufferSize bytes
//! (what the live path uses) and wrap them in a TPL. See docs/ROM_BANNER_CACHE.md.
void CustomBanner::recordTexture(const char *name, const u8 *data, float width, float height, u8 fmt)
{
	if(!recorder || !name || !data)
		return;

	u32 texelLen = GX_GetTexBufferSize((u16)width, (u16)height, fmt, GX_FALSE, 0);
	BannerOp op;
	op.type = BOP_TEX;
	op.name = name;
	op.tpl = buildTPL(data, texelLen, (int)width, (int)height, fmt);
	recorder->push_back(op);
}

void CustomBanner::recordText(const char *name, const char *text)
{
	if(!recorder || !name)
		return;
	BannerOp op;
	op.type = BOP_TEXT;
	op.name = name;
	op.text = text ? text : "";
	recorder->push_back(op);
}

void CustomBanner::recordVis(const char *name, bool visible)
{
	if(!recorder || !name)
		return;
	BannerOp op;
	op.type = BOP_VIS;
	op.name = name;
	op.visible = visible;
	recorder->push_back(op);
}

//! Replay a recorded op list onto this banner (see SetRecorder). The recorder is
//! not touched here (it is detached during replay), so these setter calls don't
//! re-record. TEX ops are parsed back to texels and re-applied through the same
//! LoadTextureData path as the live composition, so GX_NEAR filtering is kept.
void CustomBanner::ReplayOps(const BannerOpLog &log, bool icon)
{
	for(size_t i = 0; i < log.size(); i++)
	{
		const BannerOp &op = log[i];
		switch(op.type)
		{
		case BOP_TEX:
		{
			int w = 0, h = 0;
			u8 fmt = 0;
			const u8 *texels = NULL;
			u32 texelLen = 0;
			if(op.tpl.empty() ||
			   !parseTPL(&op.tpl[0], (u32)op.tpl.size(), &w, &h, &fmt, &texels, &texelLen))
				break;
			if(icon)
				SetIconTexture(op.name.c_str(), texels, (float)w, (float)h, fmt);
			else
				SetBannerTexture(op.name.c_str(), texels, (float)w, (float)h, fmt);
			break;
		}
		case BOP_TEXT:
			if(icon)
				SetIconText(op.name.c_str(), op.text.c_str());
			else
				SetBannerText(op.name.c_str(), op.text.c_str());
			break;
		case BOP_VIS:
			if(icon)
				SetIconPaneVisible(op.name.c_str(), op.visible);
			else
				SetBannerPaneVisible(op.name.c_str(), op.visible);
			break;
		}
	}
}

CustomBanner::~CustomBanner()
{
	// text_list is owned and freed by ~Banner now (so it can swap with layouts).
}

void CustomBanner::SetBannerTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt)
{
	if(!layout_banner)
		return;

	Texture *texture = layout_banner->FindTexture( tex_name );
	if(texture != NULL && data != NULL) {
		texture->LoadTextureData(data, width, height, fmt, nearestFilter);
		recordTexture(tex_name, data, width, height, fmt);
	}
}

void CustomBanner::SetBannerText(const char *text_name, const char *text)
{
	if(!layout_banner || !text)
		return;

	Textbox *tbox = dynamic_cast<Textbox *>(layout_banner->FindPane(text_name));
	if(tbox)
	{
		const wchar_t *wText = wfmt("%s", text);
		int len = wcslen(wText);
		u16 *text_char16 = new u16[len+1];

		for(int i = 0; i < len; i++)
			text_char16[i] = (u16) wText[i];
		text_char16[len] = 0;

		tbox->SetText(text_char16);
		text_list.push_back(text_char16);
		recordText(text_name, text);
	}
}

void CustomBanner::SetIconText(const char *text_name, const char *text)
{
	if(!layout_icon || !text)
		return;

	Textbox *tbox = dynamic_cast<Textbox *>(layout_icon->FindPane(text_name));
	if(tbox)
	{
		const wchar_t *wText = wfmt("%s", text);
		int len = wcslen(wText);
		u16 *text_char16 = new u16[len+1];

		for(int i = 0; i < len; i++)
			text_char16[i] = (u16) wText[i];
		text_char16[len] = 0;

		tbox->SetText(text_char16);
		text_list.push_back(text_char16);
		recordText(text_name, text);
	}
}

void CustomBanner::SetIconPaneVisible(const char *pane, bool visible)
{
	if(!layout_icon || !pane)
		return;

	Pane *p = layout_icon->FindPane(pane);
	if(p)
	{
		p->SetVisible(visible);
		recordVis(pane, visible);
	}
}

void CustomBanner::SetIconTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt)
{
	if(!layout_icon)
		return;

	Texture *texture = layout_icon->FindTexture( tex_name );
	if(texture != NULL && data != NULL) {
		texture->LoadTextureData(data, width, height, fmt, nearestFilter);
		recordTexture(tex_name, data, width, height, fmt);
	}
}

u8 *CustomBanner::LoadTextureFromPng(const u8 * img, u32 imgSize, int *width, int *height)
{
	if(!img)
		return NULL;

	// load png
	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	u8 *texture = GDImageToRGBA8(&gdImg, width, height);

	// free image object
	gdImageDestroy( gdImg );

	return texture;
}

void CustomBanner::SetBannerPngImage(const char *tex_name, const u8 * img, u32 imgSize)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPng(img, imgSize, &pngWidth, &pngHeight);

	if(texData)
	{
		SetBannerTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
	}
}

void CustomBanner::SetIconPngImage(const char *tex_name, const u8 * img, u32 imgSize)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPng(img, imgSize, &pngWidth, &pngHeight);

	if(texData)
	{
		SetIconTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
	}
}

//! Round up to a multiple of 4 so the RGBA8 texture tiles (4x4 blocks) are fully
//! covered by the canvas we paint -- no uninitialised padding rows/cols at the edge.
static inline int AlignUp4(int v)
{
	return (v + 3) & ~3;
}

u8 *CustomBanner::LoadTextureFromPngPadded(const u8 * img, u32 imgSize, int targetW, int targetH, int *width, int *height, bool topLeft)
{
	if(!img)
		return NULL;

	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	int w = gdImageSX(gdImg);
	int h = gdImageSY(gdImg);
	if(w <= 0 || h <= 0 || targetW <= 0 || targetH <= 0)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}

	// Output is exactly the pane size (padded to the RGBA8 tile grid). Scale the
	// source to *fit inside* the pane (contain), centred, with transparent bars on
	// the short axis -- the logo keeps its whole shape, just at pane resolution.
	int ow = AlignUp4(targetW);
	int oh = AlignUp4(targetH);

	float scale = ((float)ow / (float)w < (float)oh / (float)h)
	            ? (float)ow / (float)w : (float)oh / (float)h;
	int sw = (int)((float)w * scale + 0.5f);
	int sh = (int)((float)h * scale + 0.5f);
	if(sw < 1) sw = 1; if(sw > ow) sw = ow;
	if(sh < 1) sh = 1; if(sh > oh) sh = oh;

	gdImagePtr canvas = gdImageCreateTrueColor(ow, oh);
	if(!canvas)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}
	// no blending while we build: resample source alpha verbatim onto a transparent fill
	gdImageAlphaBlending(canvas, 0);
	gdImageSaveAlpha(canvas, 1);
	int transparent = gdImageColorAllocateAlpha(canvas, 0, 0, 0, 127); // fully transparent
	gdImageFilledRectangle(canvas, 0, 0, ow - 1, oh - 1, transparent);
	// Centre the fitted image in the pane, or (topLeft) anchor it at the pane's
	// top-left corner so the transparent pad lands on the right/bottom only.
	int dstX = topLeft ? 0 : (ow - sw) / 2;
	int dstY = topLeft ? 0 : (oh - sh) / 2;
	gdImageCopyResampled(canvas, gdImg, dstX, dstY, 0, 0, sw, sh, w, h);

	gdImageDestroy(gdImg);

	u8 *texture = GDImageToRGBA8(&canvas, width, height);
	gdImageDestroy(canvas);
	return texture;
}

bool CustomBanner::SetIconPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPngPadded(img, imgSize, targetW, targetH, &pngWidth, &pngHeight);

	if(texData)
	{
		SetIconTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
		return true;
	}

	gprintf("SetIconPngImageAspect: decode FAILED for '%s' (%u bytes src) -- "
	        "pane keeps embedded template texture\n", tex_name, imgSize);
	return false;
}

u8 *CustomBanner::LoadTextureFromPngCropped(const u8 * img, u32 imgSize, int targetW, int targetH, int *width, int *height)
{
	if(!img)
		return NULL;

	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	int w = gdImageSX(gdImg);
	int h = gdImageSY(gdImg);
	if(w <= 0 || h <= 0 || targetW <= 0 || targetH <= 0)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}

	// Crop a centred region whose aspect matches the pane, so the image fills the
	// pane (which stretches 0..1) without distortion; the overflow on the long
	// dimension is cropped off (cf. CSS object-fit: cover).
	float targetAspect = (float)targetW / (float)targetH;
	float srcAspect = (float)w / (float)h;
	int cw = w, ch = h, sx = 0, sy = 0;
	if(srcAspect > targetAspect)        // too wide -> crop left/right
	{
		cw = (int)((float)h * targetAspect + 0.5f);
		if(cw < 1) cw = 1;
		if(cw > w) cw = w;
		sx = (w - cw) / 2;
	}
	else if(srcAspect < targetAspect)   // too tall -> crop top/bottom
	{
		ch = (int)((float)w / targetAspect + 0.5f);
		if(ch < 1) ch = 1;
		if(ch > h) ch = h;
		sy = (h - ch) / 2;
	}

	// Output is exactly the pane size (padded to the RGBA8 tile grid): crop + scale
	// in one resample. An icon is drawn tiny, so keeping the crop at source
	// resolution wastes megabytes per pane and makes GX bilinear-undersample (no
	// mipmaps); scaling down up front is both smaller and cleaner.
	int ow = AlignUp4(targetW);
	int oh = AlignUp4(targetH);

	gdImagePtr canvas = gdImageCreateTrueColor(ow, oh);
	if(!canvas)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}
	// resample the cropped source region (incl. alpha) straight to the pane size
	gdImageAlphaBlending(canvas, 0);
	gdImageSaveAlpha(canvas, 1);
	gdImageCopyResampled(canvas, gdImg, 0, 0, sx, sy, ow, oh, cw, ch);

	gdImageDestroy(gdImg);

	u8 *texture = GDImageToRGBA8(&canvas, width, height);
	gdImageDestroy(canvas);
	return texture;
}

bool CustomBanner::SetIconPngImageCropped(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPngCropped(img, imgSize, targetW, targetH, &pngWidth, &pngHeight);

	if(texData)
	{
		SetIconTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
		return true;
	}

	// PNG missing/invalid (e.g. an empty stub) or OOM: pane would otherwise keep
	// its embedded template texture, so report failure and let the caller fall back.
	gprintf("SetIconPngImageCropped: decode FAILED for '%s' (%u bytes src) -- "
	        "pane keeps embedded template texture\n", tex_name, imgSize);
	return false;
}

float CustomBanner::GetIconPaneAspect(const char *pane_name)
{
	if(!layout_icon || !pane_name)
		return 0.0f;

	Pane *pane = layout_icon->FindPane(pane_name);
	if(!pane)
		return 0.0f;

	float h = pane->GetHeight();
	if(h <= 0.0f)
		return 0.0f;

	return pane->GetWidth() / h;
}

bool CustomBanner::GetIconPaneSize(const char *pane_name, int *w, int *h)
{
	if(!layout_icon || !pane_name)
		return false;

	Pane *pane = layout_icon->FindPane(pane_name);
	if(!pane)
		return false;

	float pw = pane->GetWidth();
	float ph = pane->GetHeight();
	if(pw <= 0.0f || ph <= 0.0f)
		return false;

	if(w) *w = (int)(pw + 0.5f);
	if(h) *h = (int)(ph + 0.5f);
	return true;
}

bool CustomBanner::SetBannerPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, int targetW, int targetH, bool topLeft)
{
	int pngWidth, pngHeight;
	u8 *texData = LoadTextureFromPngPadded(img, imgSize, targetW, targetH, &pngWidth, &pngHeight, topLeft);
	if(texData)
	{
		SetBannerTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
		return true;
	}
	gprintf("SetBannerPngImageAspect: decode FAILED for '%s' (%u bytes src)\n", tex_name, imgSize);
	return false;
}

//! Crop to the aspect aspectW:aspectH (centred) but keep the cropped region near
//! its source resolution (aligned up to the RGBA8 4x4 tile grid) -- no downscale.
//! GX then scales the native-res crop to the pane with the nearest filter, so the
//! screenshot keeps its pixels (a CPU resample here would blur them first) and the
//! texture stays small (native crop ~200 KB vs ~1 MB at full banner size).
u8 *CustomBanner::LoadTextureFromPngCroppedNative(const u8 * img, u32 imgSize, int aspectW, int aspectH, int *width, int *height)
{
	if(!img)
		return NULL;

	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	int w = gdImageSX(gdImg);
	int h = gdImageSY(gdImg);
	if(w <= 0 || h <= 0 || aspectW <= 0 || aspectH <= 0)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}

	float targetAspect = (float)aspectW / (float)aspectH;
	float srcAspect = (float)w / (float)h;
	int cw = w, ch = h, sx = 0, sy = 0;
	if(srcAspect > targetAspect)        // too wide -> crop left/right
	{
		cw = (int)((float)h * targetAspect + 0.5f);
		if(cw < 1) cw = 1;
		if(cw > w) cw = w;
		sx = (w - cw) / 2;
	}
	else if(srcAspect < targetAspect)   // too tall -> crop top/bottom
	{
		ch = (int)((float)w / targetAspect + 0.5f);
		if(ch < 1) ch = 1;
		if(ch > h) ch = h;
		sy = (h - ch) / 2;
	}

	int ow = AlignUp4(cw);
	int oh = AlignUp4(ch);

	gdImagePtr canvas = gdImageCreateTrueColor(ow, oh);
	if(!canvas)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}
	gdImageAlphaBlending(canvas, 0);
	gdImageSaveAlpha(canvas, 1);
	// crop region -> output; ow/oh differ from cw/ch by <=3px (tile alignment only)
	gdImageCopyResampled(canvas, gdImg, 0, 0, sx, sy, ow, oh, cw, ch);

	gdImageDestroy(gdImg);

	u8 *texture = GDImageToRGBA8(&canvas, width, height);
	gdImageDestroy(canvas);
	return texture;
}

bool CustomBanner::SetBannerPngImageCroppedNative(const char *tex_name, const u8 * img, u32 imgSize, int aspectW, int aspectH)
{
	int pngWidth, pngHeight;
	u8 *texData = LoadTextureFromPngCroppedNative(img, imgSize, aspectW, aspectH, &pngWidth, &pngHeight);
	if(texData)
	{
		SetBannerTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
		return true;
	}
	gprintf("SetBannerPngImageCroppedNative: decode FAILED for '%s' (%u bytes src)\n", tex_name, imgSize);
	return false;
}

bool CustomBanner::GetBannerPaneSize(const char *pane_name, int *w, int *h)
{
	if(!layout_banner || !pane_name)
		return false;

	Pane *pane = layout_banner->FindPane(pane_name);
	if(!pane)
		return false;

	float pw = pane->GetWidth();
	float ph = pane->GetHeight();
	if(pw <= 0.0f || ph <= 0.0f)
		return false;

	if(w) *w = (int)(pw + 0.5f);
	if(h) *h = (int)(ph + 0.5f);
	return true;
}

void CustomBanner::SetBannerTextureScale(float scale)
{
	Pane *pane = layout_banner->FindPane("HBPic");
	if(pane)
		pane->SetScale(scale);

	pane = layout_banner->FindPane("HBPicSha");
	if(pane)
		pane->SetScale(scale);
}

void CustomBanner::SetBannerPaneVisible(const char *pane_name, bool visible)
{
	Pane *pane = layout_banner->FindPane(pane_name);
	if(pane)
	{
		pane->SetVisible(visible);
		recordVis(pane_name, visible);
	}
}
