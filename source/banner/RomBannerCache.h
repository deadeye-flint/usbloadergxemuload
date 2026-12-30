/****************************************************************************
 * ROM banner cache — composed ROM icon/banner cached as a TPL replay log.
 * See docs/features/ROM_BANNER_CACHE.md for the full design.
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
typedef uint64_t u64;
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
//! list of these (see docs/features/ROM_BANNER_CACHE.md §1-2): the expensive image ops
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

//! .rbc header field values (docs/features/ROM_BANNER_CACHE.md §3-4).
enum { RBC_LAYOUT_ICON = 0, RBC_LAYOUT_BANNER = 1 };
enum { RBC_TPL_BASE = 0, RBC_TPL_TV = 1, RBC_TPL_DMG = 2 };

//! Content-revision guard stored in the header and re-checked on read. Bump this
//! whenever the composition logic changes in a way that should rebuild every
//! cached icon/banner (an entry built by an older loader then reads as a miss and
//! self-corrects). Complements the format `version`: version guards the file
//! layout, contentRev guards the pixels. (Was the per-ROM art-type preference,
//! which no longer exists — the icon always uses the screenshot folder now.)
#define RBC_CONTENT_REV 0

//! Serialize a recorded op list to <path> (an .rbc file). The caller must have
//! created the containing directory (kept filesystem-util-free so the module is
//! host-testable). layout/templateId/contentRev are stored in the header and
//! re-checked on read. artStamp is an opaque caller-computed signature of the
//! source art (0 if unused, e.g. the grid icons); it is stored verbatim and
//! handed back by ReadRomBannerCache for the caller to compare. Returns false on
//! an I/O error or if the log is too large (op count must fit a byte). Overwrites
//! any existing file.
bool WriteRomBannerCache(const char *path, const BannerOpLog &log,
                         u8 layout, u8 templateId, u8 contentRev,
                         u64 artStamp = 0);

//! Load an .rbc file into log. Returns false — a cache MISS — if the file is
//! absent, malformed, a different format version, or if any of layout /
//! templateId / contentRev disagree with the want* arguments (the header-guard
//! invalidation; see §3). On false, log is left empty. If artStampOut is non-NULL
//! it receives the stored art signature (so the caller can detect source art that
//! changed on disk, which the header guard alone would not); set only on success.
bool ReadRomBannerCache(const char *path, BannerOpLog &log,
                        u8 wantLayout, u8 wantTemplateId, u8 wantContentRev,
                        u64 *artStampOut = NULL);

//! Round-trip self-test: build a TPL from a synthetic texel buffer, re-parse the
//! header by its documented offsets, and verify every field + the texel payload.
//! If scratchPath is non-NULL, additionally round-trips a BannerOpLog through
//! Write/ReadRomBannerCache (writing to that file) and checks the header-guard
//! miss. Returns true on success. Logs each check (gprintf device, printf host).
bool RomBannerCacheSelfTest(const char *scratchPath = NULL);

#endif /* ROM_BANNER_CACHE_H_ */
