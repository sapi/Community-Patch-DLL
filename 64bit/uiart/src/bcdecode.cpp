// bcdecode.cpp - BC1, BC2 and BC3 blocks to R,G,B,A bytes (spec 5.8 fix 2): the generator's own decoder, by the D3D rules.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"

namespace Vp64UiArt
{
namespace
{
uint32_t Le16(const uint8_t* p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

// The four colours of a colour block (R, G, B, A each). fourAlways: BC2 and BC3, whose colour block never has the 3-colour mode.
void Palette(const uint8_t* b, bool fourAlways, uint8_t pal[4][4])
{
	const uint32_t c[2] = {Le16(b), Le16(b + 2)};
	const bool four = fourAlways || c[0] > c[1];
	uint32_t e[2][3];
	for (int k = 0; k < 2; ++k)
	{
		const uint32_t r = (c[k] >> 11) & 31, g = (c[k] >> 5) & 63, bl = c[k] & 31;
		e[k][0] = (r << 3) | (r >> 2);
		e[k][1] = (g << 2) | (g >> 4);
		e[k][2] = (bl << 3) | (bl >> 2);
	}
	for (int ch = 0; ch < 3; ++ch)
	{
		pal[0][ch] = (uint8_t)e[0][ch];
		pal[1][ch] = (uint8_t)e[1][ch];
		if (four)
		{
			pal[2][ch] = (uint8_t)((2 * e[0][ch] + e[1][ch] + 1) / 3);  // thirds, rounded to nearest
			pal[3][ch] = (uint8_t)((e[0][ch] + 2 * e[1][ch] + 1) / 3);
		}
		else
		{
			pal[2][ch] = (uint8_t)((e[0][ch] + e[1][ch] + 1) / 2);  // the half way point, rounded up
			pal[3][ch] = 0;
		}
	}
	pal[0][3] = pal[1][3] = pal[2][3] = 255;
	pal[3][3] = four ? 255 : 0;  // BC1's 3-colour mode: index 3 is transparent black
}

// The 16 alpha values of a BC3 alpha block, pixel p = 4 y + x.
void Bc3Alpha(const uint8_t* b, uint8_t a[16])
{
	const uint32_t a0 = b[0], a1 = b[1];
	uint32_t v[8];
	v[0] = a0;
	v[1] = a1;
	if (a0 > a1)
		for (uint32_t i = 2; i < 8; ++i) v[i] = ((8 - i) * a0 + (i - 1) * a1 + 3) / 7;  // sevenths, rounded to nearest
	else
	{
		for (uint32_t i = 2; i < 6; ++i) v[i] = ((6 - i) * a0 + (i - 1) * a1 + 2) / 5;  // fifths, rounded to nearest
		v[6] = 0;
		v[7] = 255;
	}
	uint64_t bits = 0;
	for (int i = 0; i < 6; ++i) bits |= (uint64_t)b[2 + i] << (8 * i);
	for (int p = 0; p < 16; ++p) a[p] = (uint8_t)v[(bits >> (3 * p)) & 7];
}
}  // namespace

bool DecodeBc(uint32_t dxgiFormat, const uint8_t* blocks, uint32_t w, uint32_t h, std::vector<uint8_t>& rgba)
{
	int kind;  // 1, 2, 3: BC1, BC2, BC3
	if (dxgiFormat >= 70 && dxgiFormat <= 72)
		kind = 1;
	else if (dxgiFormat >= 73 && dxgiFormat <= 75)
		kind = 2;
	else if (dxgiFormat >= 76 && dxgiFormat <= 78)
		kind = 3;
	else
		return false;
	if (w == 0 || h == 0 || !blocks) return false;
	const size_t blockBytes = kind == 1 ? 8 : 16;
	const uint32_t bw = (w + 3) / 4, bh = (h + 3) / 4;
	rgba.assign((size_t)w * h * 4, 0);
	for (uint32_t by = 0; by < bh; ++by)
		for (uint32_t bx = 0; bx < bw; ++bx)
		{
			const uint8_t* b = blocks + ((size_t)by * bw + bx) * blockBytes;
			uint8_t alpha[16] = {0};
			if (kind == 2)
				for (int p = 0; p < 16; ++p) alpha[p] = (uint8_t)(((b[p / 2] >> (4 * (p % 2))) & 15) * 17);
			else if (kind == 3)
				Bc3Alpha(b, alpha);
			const uint8_t* cb = kind == 1 ? b : b + 8;
			uint8_t pal[4][4];
			Palette(cb, kind != 1, pal);
			const uint32_t idx = (uint32_t)cb[4] | ((uint32_t)cb[5] << 8) | ((uint32_t)cb[6] << 16) | ((uint32_t)cb[7] << 24);
			for (uint32_t j = 0; j < 4 && by * 4 + j < h; ++j)
				for (uint32_t i = 0; i < 4 && bx * 4 + i < w; ++i)
				{
					const uint32_t p = j * 4 + i;
					const uint8_t* c = pal[(idx >> (2 * p)) & 3];
					uint8_t* o = &rgba[((size_t)(by * 4 + j) * w + (bx * 4 + i)) * 4];
					o[0] = c[0];
					o[1] = c[1];
					o[2] = c[2];
					o[3] = kind == 1 ? c[3] : alpha[p];
				}
		}
	return true;
}
}  // namespace Vp64UiArt
