// Host-side driver for buildTPL (source/banner/RomBannerCache.cpp).
//
// Build:  c++ -DHOST_TEST -I ../source/banner ../source/banner/RomBannerCache.cpp \
//              tpl_roundtrip_test.cpp -o /tmp/tpltest
// Run:    /tmp/tpltest /tmp/cpp.tpl
//
// Runs the in-tree round-trip self-test, then writes a TPL for a fixed synthetic
// input so it can be diffed byte-for-byte against the proven Python packer
// (tools/png2tpl.py build_tpl) — see tpl_roundtrip_test.py / the shell wrapper.
#include "RomBannerCache.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

int main(int argc, char **argv)
{
	bool ok = RomBannerCacheSelfTest("/tmp/rbc_selftest.rbc");

	// Same synthetic input the Python reference uses: 8x4 RGBA8, texel[i]=i*7+1.
	const int w = 8, h = 4;
	const unsigned char fmt = 6;
	const unsigned len = (unsigned)(w * h * 4);
	std::vector<unsigned char> texels(len);
	for (unsigned i = 0; i < len; ++i)
		texels[i] = (unsigned char)(i * 7 + 1);

	std::vector<u8> tpl = buildTPL(&texels[0], len, w, h, fmt);

	if (argc > 1)
	{
		FILE *f = fopen(argv[1], "wb");
		if (!f) { perror("fopen"); return 2; }
		fwrite(&tpl[0], 1, tpl.size(), f);
		fclose(f);
		printf("wrote %s (%zu bytes)\n", argv[1], tpl.size());
	}

	return ok ? 0 : 1;
}
