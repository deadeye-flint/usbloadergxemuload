/****************************************************************************
 * Abstract sink for a CustomBanner's low-level setter calls.
 *
 * Lets a composed banner be recorded without CustomBanner knowing any particular
 * record format. The ROM banner cache provides the concrete implementation (see
 * RomBannerCompose.cpp); the stock banner code only ever sees this interface, so
 * CustomBanner carries no dependency on the ROM-cache module.
 ****************************************************************************/
#ifndef BANNER_RECORDER_H_
#define BANNER_RECORDER_H_

#include <gctypes.h>

class IBannerRecorder
{
public:
	virtual ~IBannerRecorder() {}
	//! A texture was injected on a pane (data is the GX-tiled buffer; the texel
	//! length is GX_GetTexBufferSize(width, height, fmt)).
	virtual void recTexture(const char *name, const u8 *data, float width, float height, u8 fmt) = 0;
	//! A textbox string was set.
	virtual void recText(const char *name, const char *text) = 0;
	//! A pane's visibility was set.
	virtual void recVis(const char *name, bool visible) = 0;
};

#endif /* BANNER_RECORDER_H_ */
