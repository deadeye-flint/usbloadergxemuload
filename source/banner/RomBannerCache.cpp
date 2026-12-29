/****************************************************************************
 * ROM banner cache — see RomBannerCache.h and docs/ROM_BANNER_CACHE.md.
 *
 * Step 1: buildTPL + a round-trip self-test. Kept free of libogc so it compiles
 * on the host (g++ -DHOST_TEST) and runs without a Wii; tools/tpl_roundtrip_test
 * drives it and diffs against the proven Python packer (tools/png2tpl.py).
 ****************************************************************************/
#include "RomBannerCache.h"

#include <string.h>

#ifdef HOST_TEST
#include <stdio.h>
#define rbc_log printf
#else
#include "gecko.h"
#define rbc_log gprintf
#endif

namespace
{
//! TPL header is big-endian; the Wii is big-endian but the host test may not be,
//! so pack explicitly byte-by-byte rather than casting.
void put_u16(u8 *p, u16 v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)(v);
}
void put_u32(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 24);
	p[1] = (u8)(v >> 16);
	p[2] = (u8)(v >> 8);
	p[3] = (u8)(v);
}
u16 get_u16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
u32 get_u32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

const u32 TPL_MAGIC = 0x0020AF30;
const u32 TPL_DATA_OFF = 64; // 32-aligned; header fields end at 0x38
} // namespace

std::vector<u8> buildTPL(const u8 *texels, u32 texelLen, int w, int h, u8 fmt,
                         u32 wrapS, u32 wrapT)
{
	std::vector<u8> out(TPL_DATA_OFF + texelLen, 0);
	u8 *hdr = &out[0];

	put_u32(hdr + 0x00, TPL_MAGIC); // magic
	put_u32(hdr + 0x04, 1);         // num_textures
	put_u32(hdr + 0x08, 12);        // header_size (-> TPL_Texture list at 0x0C)
	put_u32(hdr + 0x0C, 20);        // texture_offset (-> TPL_Texture_Header at 0x14)
	put_u32(hdr + 0x10, 0);         // palette_offset
	put_u16(hdr + 0x14, (u16)h);    // height
	put_u16(hdr + 0x16, (u16)w);    // width
	put_u32(hdr + 0x18, fmt);       // format
	put_u32(hdr + 0x1C, TPL_DATA_OFF); // data offset
	put_u32(hdr + 0x20, wrapS);     // wrap_s
	put_u32(hdr + 0x24, wrapT);     // wrap_t
	put_u32(hdr + 0x28, RBC_GX_LINEAR); // min filter (overridden to GX_NEAR on load)
	put_u32(hdr + 0x2C, RBC_GX_LINEAR); // mag filter
	put_u32(hdr + 0x30, 0);         // lod_bias (0.0f)
	// 0x34 edge_lod, 0x35 min_lod, 0x36 max_lod, 0x37 unpacked — already zero.

	if (texels && texelLen)
		memcpy(hdr + TPL_DATA_OFF, texels, texelLen);

	return out;
}

bool parseTPL(const u8 *tpl, u32 tplLen, int *w, int *h, u8 *fmt,
              const u8 **texels, u32 *texelLen)
{
	if (!tpl || tplLen < TPL_DATA_OFF)
		return false;
	if (get_u32(tpl + 0x00) != TPL_MAGIC)
		return false;

	u32 texOff = get_u32(tpl + 0x0C); // TPL_Texture.texture_offset
	if (texOff + 0x0C > tplLen)
		return false;
	const u8 *th = tpl + texOff; // TPL_Texture_Header

	u32 dataOff = get_u32(th + 0x08);
	if (dataOff > tplLen)
		return false;

	if (h) *h = get_u16(th + 0x00);
	if (w) *w = get_u16(th + 0x02);
	if (fmt) *fmt = (u8)get_u32(th + 0x04);
	if (texels) *texels = tpl + dataOff;
	if (texelLen) *texelLen = tplLen - dataOff;
	return true;
}

bool RomBannerCacheSelfTest()
{
	const int w = 8, h = 4;
	const u8 fmt = 6; // GX_TF_RGBA8
	// RGBA8 is 4 bytes/texel, tiled in 4x4 blocks; w,h here are tile-aligned so
	// the payload is exactly w*h*4. Content is opaque to buildTPL — any bytes do.
	const u32 texelLen = (u32)(w * h * 4);
	u8 texels[8 * 4 * 4];
	for (u32 i = 0; i < texelLen; ++i)
		texels[i] = (u8)(i * 7 + 1);

	std::vector<u8> tpl = buildTPL(texels, texelLen, w, h, fmt);

	bool ok = true;
	#define CHECK(cond, label) do { \
		if (!(cond)) { rbc_log("RBC selftest FAIL: %s\n", label); ok = false; } \
	} while (0)

	CHECK(tpl.size() == TPL_DATA_OFF + texelLen, "total size");

	const u8 *p = &tpl[0];
	CHECK(get_u32(p + 0x00) == TPL_MAGIC, "magic");
	CHECK(get_u32(p + 0x04) == 1, "num_textures");
	CHECK(get_u32(p + 0x08) == 12, "header_size");

	// Follow the pointers exactly as Texture::Load does.
	u32 texOff = get_u32(p + 0x0C);
	CHECK(texOff == 20, "texture_offset");
	const u8 *th = p + texOff; // TPL_Texture_Header
	CHECK(get_u16(th + 0x00) == (u16)h, "height");
	CHECK(get_u16(th + 0x02) == (u16)w, "width");
	CHECK(get_u32(th + 0x04) == fmt, "format");
	u32 dataOff = get_u32(th + 0x08);
	CHECK(dataOff == TPL_DATA_OFF, "data offset");
	CHECK(get_u32(th + 0x0C) == RBC_GX_CLAMP, "wrap_s");
	CHECK(get_u32(th + 0x10) == RBC_GX_CLAMP, "wrap_t");

	CHECK(memcmp(p + dataOff, texels, texelLen) == 0, "texel payload");

	// And via parseTPL (the path ReplayOps uses).
	int pw = 0, ph = 0;
	u8 pfmt = 0;
	const u8 *ptex = NULL;
	u32 ptexLen = 0;
	CHECK(parseTPL(p, (u32)tpl.size(), &pw, &ph, &pfmt, &ptex, &ptexLen), "parseTPL ok");
	CHECK(pw == w && ph == h && pfmt == fmt, "parseTPL fields");
	CHECK(ptexLen == texelLen && ptex && memcmp(ptex, texels, texelLen) == 0, "parseTPL texels");

	#undef CHECK
	rbc_log("RBC selftest: %s (tpl=%u bytes, %dx%d fmt=%d)\n",
	        ok ? "OK" : "FAILED", (unsigned)tpl.size(), w, h, fmt);
	return ok;
}
