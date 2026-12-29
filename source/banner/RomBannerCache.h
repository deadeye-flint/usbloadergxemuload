/****************************************************************************
 * ROM banner cache — composed ROM icon/banner cached as a TPL replay log.
 * See docs/ROM_BANNER_CACHE.md for the full design.
 *
 * Step 1 surface: buildTPL — wrap already-GX-tiled texels in a standalone
 * single-texture TPL (the C++ port of tools/png2tpl.py build_tpl). The loader's
 * own Texture::Load (source/banner/Texture.cpp) parses the result.
 ****************************************************************************/
#ifndef ROM_BANNER_CACHE_H_
#define ROM_BANNER_CACHE_H_

#ifdef HOST_TEST
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#else
#include <gctypes.h>
#endif

#include <vector>
#include <string>

//! GX texture-filter / wrap constants (match libogc; duplicated so buildTPL has
//! no libogc dependency and stays host-testable).
#define RBC_GX_CLAMP 0
#define RBC_GX_LINEAR 1

//! One recorded composition op. A composed ROM icon/banner is a short ordered
//! list of these (see docs/ROM_BANNER_CACHE.md §1-2): the expensive image ops
//! carry a standalone TPL; text/visibility are the cheap decisions that would
//! otherwise need filesystem probing on a cache hit.
enum BannerOpType
{
	BOP_TEX = 0,  //! set a named texture — payload is a standalone TPL (tpl)
	BOP_TEXT = 1, //! set a named textbox string (text)
	BOP_VIS = 2   //! set a named pane's visibility (visible)
};

struct BannerOp
{
	u8 type;             //! BannerOpType
	std::string name;    //! pane / texture name
	std::vector<u8> tpl; //! BOP_TEX: the TPL blob
	std::string text;    //! BOP_TEXT: UTF-8 string
	bool visible;        //! BOP_VIS

	BannerOp() : type(BOP_VIS), visible(false) {}
};

typedef std::vector<BannerOp> BannerOpLog;

//! Wrap an already-GX-tiled texel buffer in a single-texture TPL. texels/texelLen
//! must be exactly what Texture::LoadTextureData copied — i.e.
//! GX_GetTexBufferSize(w, h, fmt) bytes — so the caller passes the length rather
//! than recomputing it, keeping the cache in lockstep with the live path. fmt is
//! a GX_TF_* value (RGBA8 = 6). Output is big-endian regardless of host byte
//! order (the Wii is big-endian; the host test may not be).
std::vector<u8> buildTPL(const u8 *texels, u32 texelLen, int w, int h, u8 fmt,
                         u32 wrapS = RBC_GX_CLAMP, u32 wrapT = RBC_GX_CLAMP);

//! Parse a TPL produced by buildTPL (or any single-texture TPL): fills w/h/fmt
//! and points *texels at the payload inside the buffer (not a copy), with
//! *texelLen the remaining bytes. Returns false if the buffer is too short or
//! the magic/offsets are wrong. Does not validate texelLen against the format.
bool parseTPL(const u8 *tpl, u32 tplLen, int *w, int *h, u8 *fmt,
              const u8 **texels, u32 *texelLen);

//! Round-trip self-test: build a TPL from a synthetic texel buffer, re-parse the
//! header by its documented offsets, and verify every field + the texel payload.
//! Returns true on success. Logs each check (gprintf on device, printf on host).
bool RomBannerCacheSelfTest();

#endif /* ROM_BANNER_CACHE_H_ */
