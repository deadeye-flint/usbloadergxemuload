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
{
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
		texture->LoadTextureData(data, width, height, fmt);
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
	}
}

void CustomBanner::SetIconPaneVisible(const char *pane, bool visible)
{
	if(!layout_icon || !pane)
		return;

	Pane *p = layout_icon->FindPane(pane);
	if(p)
		p->SetVisible(visible);
}

void CustomBanner::SetIconTexture(const char *tex_name, const u8 *data, float width, float height, u8 fmt)
{
	if(!layout_icon)
		return;

	Texture *texture = layout_icon->FindTexture( tex_name );
	if(texture != NULL && data != NULL) {
		texture->LoadTextureData(data, width, height, fmt);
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

u8 *CustomBanner::LoadTextureFromPngPadded(const u8 * img, u32 imgSize, float targetAspect, int *width, int *height)
{
	if(!img)
		return NULL;

	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	int w = gdImageSX(gdImg);
	int h = gdImageSY(gdImg);
	if(w <= 0 || h <= 0 || targetAspect <= 0.0f)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}

	// Canvas sized to the target aspect, never smaller than the source, so the
	// logo keeps its pixels and gains transparent bars on the short dimension.
	float srcAspect = (float)w / (float)h;
	int cw = w, ch = h;
	if(srcAspect > targetAspect)
		ch = (int)((float)w / targetAspect + 0.5f);   // too wide -> bars top/bottom
	else if(srcAspect < targetAspect)
		cw = (int)((float)h * targetAspect + 0.5f);    // too tall -> bars left/right

	if(cw == w && ch == h)
	{
		// already matches the pane aspect, no padding needed
		u8 *texture = GDImageToRGBA8(&gdImg, width, height);
		gdImageDestroy(gdImg);
		return texture;
	}

	gdImagePtr canvas = gdImageCreateTrueColor(cw, ch);
	if(!canvas)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}
	// no blending while we build: copy source alpha verbatim onto a transparent fill
	gdImageAlphaBlending(canvas, 0);
	gdImageSaveAlpha(canvas, 1);
	int transparent = gdImageColorAllocateAlpha(canvas, 0, 0, 0, 127); // fully transparent
	gdImageFilledRectangle(canvas, 0, 0, cw - 1, ch - 1, transparent);
	gdImageCopy(canvas, gdImg, (cw - w) / 2, (ch - h) / 2, 0, 0, w, h);

	gdImageDestroy(gdImg);

	u8 *texture = GDImageToRGBA8(&canvas, width, height);
	gdImageDestroy(canvas);
	return texture;
}

void CustomBanner::SetIconPngImageAspect(const char *tex_name, const u8 * img, u32 imgSize, float targetAspect)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPngPadded(img, imgSize, targetAspect, &pngWidth, &pngHeight);

	if(texData)
	{
		SetIconTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
	}
	else
	{
		gprintf("SetIconPngImageAspect: decode FAILED for '%s' (%u bytes src) -- "
		        "pane keeps embedded template texture\n", tex_name, imgSize);
	}
}

u8 *CustomBanner::LoadTextureFromPngCropped(const u8 * img, u32 imgSize, float targetAspect, int *width, int *height)
{
	if(!img)
		return NULL;

	gdImagePtr gdImg = gdImageCreateFromPngPtr(imgSize, (u8 *)img);
	if(!gdImg)
		return NULL;

	int w = gdImageSX(gdImg);
	int h = gdImageSY(gdImg);
	if(w <= 0 || h <= 0 || targetAspect <= 0.0f)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}

	// Crop a centred region whose aspect matches the pane, so the image fills the
	// pane (which stretches 0..1) without distortion; the overflow on the long
	// dimension is cropped off (cf. CSS object-fit: cover).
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

	if(cw == w && ch == h)
	{
		// already matches the pane aspect, no crop needed
		u8 *texture = GDImageToRGBA8(&gdImg, width, height);
		gdImageDestroy(gdImg);
		return texture;
	}

	gdImagePtr canvas = gdImageCreateTrueColor(cw, ch);
	if(!canvas)
	{
		gdImageDestroy(gdImg);
		return NULL;
	}
	// copy source pixels (incl. alpha) verbatim into the crop canvas
	gdImageAlphaBlending(canvas, 0);
	gdImageSaveAlpha(canvas, 1);
	gdImageCopy(canvas, gdImg, 0, 0, sx, sy, cw, ch);

	gdImageDestroy(gdImg);

	u8 *texture = GDImageToRGBA8(&canvas, width, height);
	gdImageDestroy(canvas);
	return texture;
}

void CustomBanner::SetIconPngImageCropped(const char *tex_name, const u8 * img, u32 imgSize, float targetAspect)
{
	int pngWidth;
	int pngHeight;

	u8 * texData = LoadTextureFromPngCropped(img, imgSize, targetAspect, &pngWidth, &pngHeight);

	if(texData)
	{
		SetIconTexture(tex_name, texData, pngWidth, pngHeight, GX_TF_RGBA8);
		free(texData);
	}
	else
	{
		// PNG decode/crop failed (likely OOM): pane keeps its embedded template
		// texture, so a placeholder shows instead of the intended image.
		gprintf("SetIconPngImageCropped: decode FAILED for '%s' (%u bytes src) -- "
		        "pane keeps embedded template texture\n", tex_name, imgSize);
	}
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
		pane->SetVisible(visible);
}
