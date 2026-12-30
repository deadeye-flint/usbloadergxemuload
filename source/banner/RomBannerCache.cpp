/****************************************************************************
 * ROM banner cache — see RomBannerCache.h and docs/features/ROM_BANNER_CACHE.md.
 *
 * Step 1: buildTPL + a round-trip self-test. Kept free of libogc so it compiles
 * on the host (g++ -DHOST_TEST) and runs without a Wii; tools/tpl_roundtrip_test
 * drives it and diffs against the proven Python packer (tools/png2tpl.py).
 ****************************************************************************/
#include "RomBannerCache.h"

#include <string.h>
#include <stdio.h>

#ifdef HOST_TEST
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
u64 get_u64(const u8 *p)
{
	u64 v = 0;
	for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
	return v;
}

const u32 TPL_MAGIC = 0x0020AF30;
const u32 TPL_DATA_OFF = 64; // 32-aligned; header fields end at 0x38

const u32 RBC_MAGIC = 0x52424331;  // 'RBC1'
const u16 RBC_VERSION = 2;         // v2 added the 8-byte art stamp at offset 0x10
const u32 RBC_HEADER_SIZE = 24;    // magic..opCount + reserved(0x0A..0x0F) + artStamp(0x10..0x17)

// Append big-endian primitives to a growing byte buffer.
void aU8(std::vector<u8> &b, u8 v) { b.push_back(v); }
void aU16(std::vector<u8> &b, u16 v) { b.push_back((u8)(v >> 8)); b.push_back((u8)v); }
void aU32(std::vector<u8> &b, u32 v)
{
	b.push_back((u8)(v >> 24));
	b.push_back((u8)(v >> 16));
	b.push_back((u8)(v >> 8));
	b.push_back((u8)v);
}
void aU64(std::vector<u8> &b, u64 v)
{
	for (int s = 56; s >= 0; s -= 8) b.push_back((u8)(v >> s));
}
void aBytes(std::vector<u8> &b, const u8 *p, u32 n) { b.insert(b.end(), p, p + n); }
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

bool WriteRomBannerCache(const char *path, const BannerOpLog &log,
                         u8 layout, u8 templateId, u8 contentRev,
                         u64 artStamp)
{
	if (log.size() > 255)
		return false; // opCount must fit a byte (ROM icons/banners have ~4-10 ops)

	std::vector<u8> buf;
	aU32(buf, RBC_MAGIC);
	aU16(buf, RBC_VERSION);
	aU8(buf, layout);
	aU8(buf, templateId);
	aU8(buf, contentRev);
	aU8(buf, (u8)log.size());
	while (buf.size() < 16) // reserved bytes 0x0A..0x0F
		buf.push_back(0);
	aU64(buf, artStamp);    // 0x10..0x17 -> buf.size() == RBC_HEADER_SIZE

	for (size_t i = 0; i < log.size(); i++)
	{
		const BannerOp &op = log[i];
		if (op.name.size() > 255)
			return false;
		aU8(buf, op.type);
		aU8(buf, (u8)op.name.size());
		aBytes(buf, (const u8 *)op.name.data(), (u32)op.name.size());
		switch (op.type)
		{
		case BOP_TEX:
			aU32(buf, (u32)op.tpl.size());
			if (!op.tpl.empty())
				aBytes(buf, &op.tpl[0], (u32)op.tpl.size());
			break;
		case BOP_TEXT:
			if (op.text.size() > 0xFFFF)
				return false;
			aU16(buf, (u16)op.text.size());
			aBytes(buf, (const u8 *)op.text.data(), (u32)op.text.size());
			break;
		case BOP_VIS:
			aU8(buf, op.visible ? 1 : 0);
			break;
		default:
			return false;
		}
	}

	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	size_t wrote = fwrite(buf.empty() ? (const void *)"" : &buf[0], 1, buf.size(), f);
	fclose(f);
	return wrote == buf.size();
}

bool ReadRomBannerCache(const char *path, BannerOpLog &log,
                        u8 wantLayout, u8 wantTemplateId, u8 wantContentRev,
                        u64 *artStampOut)
{
	log.clear();

	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	long fsize = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (fsize < (long)RBC_HEADER_SIZE)
	{
		fclose(f);
		return false;
	}
	std::vector<u8> buf((size_t)fsize);
	size_t got = fread(&buf[0], 1, (size_t)fsize, f);
	fclose(f);
	if (got != (size_t)fsize)
		return false;

	const u8 *p = &buf[0];
	if (get_u32(p + 0x00) != RBC_MAGIC)
		return false;
	if (get_u16(p + 0x04) != RBC_VERSION)
		return false;
	// Header-guard invalidation: any mismatch is a (self-correcting) miss.
	if (p[0x06] != wantLayout || p[0x07] != wantTemplateId || p[0x08] != wantContentRev)
		return false;
	u8 opCount = p[0x09];
	if (artStampOut)
		*artStampOut = get_u64(p + 0x10);

	size_t pos = RBC_HEADER_SIZE;
	#define NEED(n) do { if (pos + (n) > buf.size()) { log.clear(); return false; } } while (0)

	for (u8 i = 0; i < opCount; i++)
	{
		NEED(2);
		u8 type = buf[pos++];
		u8 nameLen = buf[pos++];
		NEED(nameLen);
		std::string name((const char *)&buf[pos], nameLen);
		pos += nameLen;

		BannerOp op;
		op.type = type;
		op.name = name;
		switch (type)
		{
		case BOP_TEX:
		{
			NEED(4);
			u32 tplLen = get_u32(&buf[pos]);
			pos += 4;
			NEED(tplLen);
			op.tpl.assign(&buf[pos], &buf[pos] + tplLen);
			pos += tplLen;
			break;
		}
		case BOP_TEXT:
		{
			NEED(2);
			u16 strLen = get_u16(&buf[pos]);
			pos += 2;
			NEED(strLen);
			op.text.assign((const char *)&buf[pos], strLen);
			pos += strLen;
			break;
		}
		case BOP_VIS:
			NEED(1);
			op.visible = buf[pos++] != 0;
			break;
		default:
			log.clear();
			return false;
		}
		log.push_back(op);
	}

	#undef NEED
	return true;
}

bool RomBannerCacheSelfTest(const char *scratchPath)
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

	// And via parseTPL (the path ReplayBannerOps uses).
	int pw = 0, ph = 0;
	u8 pfmt = 0;
	const u8 *ptex = NULL;
	u32 ptexLen = 0;
	CHECK(parseTPL(p, (u32)tpl.size(), &pw, &ph, &pfmt, &ptex, &ptexLen), "parseTPL ok");
	CHECK(pw == w && ph == h && pfmt == fmt, "parseTPL fields");
	CHECK(ptexLen == texelLen && ptex && memcmp(ptex, texels, texelLen) == 0, "parseTPL texels");

	// .rbc serialization round-trip (one op of each kind) + header-guard miss.
	if (scratchPath)
	{
		BannerOpLog in;
		BannerOp t; t.type = BOP_TEX; t.name = "Screenshot.tpl"; t.tpl = tpl; in.push_back(t);
		BannerOp x; x.type = BOP_TEXT; x.name = "T_Gamelogo"; x.text = "Hello World"; in.push_back(x);
		BannerOp v; v.type = BOP_VIS; v.name = "P_Gamelogo"; v.visible = false; in.push_back(v);

		const u64 stamp = 0x0123456789abcdefULL;
		CHECK(WriteRomBannerCache(scratchPath, in, RBC_LAYOUT_ICON, RBC_TPL_TV, 2, stamp), "rbc write");

		BannerOpLog out;
		u64 outStamp = 0;
		CHECK(ReadRomBannerCache(scratchPath, out, RBC_LAYOUT_ICON, RBC_TPL_TV, 2, &outStamp), "rbc read");
		CHECK(outStamp == stamp, "rbc art stamp");
		CHECK(out.size() == in.size(), "rbc op count");
		if (out.size() == in.size())
		{
			CHECK(out[0].type == BOP_TEX && out[0].name == "Screenshot.tpl" &&
			      out[0].tpl == in[0].tpl, "rbc TEX op");
			CHECK(out[1].type == BOP_TEXT && out[1].name == "T_Gamelogo" &&
			      out[1].text == "Hello World", "rbc TEXT op");
			CHECK(out[2].type == BOP_VIS && out[2].name == "P_Gamelogo" &&
			      out[2].visible == false, "rbc VIS op");
		}

		// A different contentRev must read as a miss (self-correcting staleness).
		BannerOpLog miss;
		CHECK(!ReadRomBannerCache(scratchPath, miss, RBC_LAYOUT_ICON, RBC_TPL_TV, 0), "rbc guard miss");
		CHECK(miss.empty(), "rbc guard clears log");
	}

	#undef CHECK
	rbc_log("RBC selftest: %s (tpl=%u bytes, %dx%d fmt=%d)\n",
	        ok ? "OK" : "FAILED", (unsigned)tpl.size(), w, h, fmt);
	return ok;
}
