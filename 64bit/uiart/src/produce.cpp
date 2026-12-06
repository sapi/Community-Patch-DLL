// produce.cpp - one texture at one size: the game's larger art, else the constrained upscale; the shrink-back check and the no-gain test.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Spec 5.3: order (steps 1-2), the check (step 4), un-premultiply (step 5).
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
Rgba FromBytes(const std::vector<uint8_t>& b, int w, int h)
{
	Rgba r;
	r.w = w;
	r.h = h;
	r.px.resize(b.size());
	for (size_t i = 0; i < b.size(); ++i) r.px[i] = b[i];
	return r;
}

// Largest per-channel difference between two premultiplied images of one size.
double MaxDiff(const Rgba& a, const Rgba& b)
{
	double m = 0;
	for (size_t i = 0; i < a.px.size(); ++i) m = std::max(m, (double)fabsf(a.px[i] - b.px[i]));
	return m;
}

// true when a and b (R,G,B,A bytes) are within 2 in alpha and in every premultiplied colour channel
bool WithinTwo(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b)
{
	for (size_t i = 0; i < a.size(); i += 4)
	{
		if (abs((int)a[i + 3] - (int)b[i + 3]) > 2) return false;
		for (int c = 0; c < 3; ++c)
			if (fabs((double)a[i + (size_t)c] * a[i + 3] - (double)b[i + (size_t)c] * b[i + 3]) > 2.0 * 255.0) return false;
	}
	return true;
}
}  // namespace

std::vector<uint8_t> NearestBytes(const std::vector<uint8_t>& bytes, int w, int h, int outW, int outH)
{
	if (w <= 0 || h <= 0 || outW <= 0 || outH <= 0 || bytes.size() != (size_t)w * h * 4)
		throw std::invalid_argument("NearestBytes: bad size");
	std::vector<uint8_t> out((size_t)outW * outH * 4);
	std::vector<int> sx((size_t)outW);
	for (int x = 0; x < outW; ++x) sx[(size_t)x] = (int)(((int64_t)2 * x + 1) * w / ((int64_t)2 * outW));
	for (int y = 0; y < outH; ++y)
	{
		const int syy = (int)(((int64_t)2 * y + 1) * h / ((int64_t)2 * outH));
		for (int x = 0; x < outW; ++x)
			memcpy(&out[((size_t)y * outW + x) * 4], &bytes[((size_t)syy * w + sx[(size_t)x]) * 4], 4);
	}
	return out;
}

bool MakeSize(const Rgba& src, const std::vector<Cell>& cells, const Rgba* larger, const std::vector<Cell>* largerCells, int pct,
              const Rgba* kxCache, Made& out, double checkTol)
{
	if (!UiArtFmt::IsSize(pct)) throw std::invalid_argument("MakeSize: not a size");
	if (src.w <= 0 || src.h <= 0 || src.px.size() != (size_t)src.w * src.h * 4) throw std::invalid_argument("MakeSize: bad image");
	const int w = src.w, h = src.h;
	out.outW = (int)UiArtFmt::OutSize((uint32_t)w, pct);
	out.outH = (int)UiArtFmt::OutSize((uint32_t)h, pct);
	out.bytes.clear();
	out.how.clear();
	const std::vector<Cell> outCells = OutCells(cells, pct, w, h);
	const std::vector<uint8_t> srcBytes = UploadBytes(src);
	if (larger && (int64_t)larger->w * 100 >= (int64_t)pct * w && (int64_t)larger->h * 100 >= (int64_t)pct * h)
	{
		// 1. the game's own larger art: as it is when exactly the size, else shrunk per cell; authored, so not checked
		out.how = "game larger";
		if ((int64_t)larger->w * 100 == (int64_t)pct * w && (int64_t)larger->h * 100 == (int64_t)pct * h)
			out.bytes = UploadBytes(*larger);
		else
		{
			Rgba pmL = *larger;
			Premultiply(pmL);
			const std::vector<Cell> none;
			Rgba made = BicubicDownCells(pmL, largerCells ? *largerCells : none, outCells, out.outW, out.outH);
			pmL = Rgba();
			Unpremultiply(made, outCells);
			out.bytes = UploadBytes(made);
		}
	}
	else
	{
		// 2. the constrained upscale at K = ceil(k), then the area filter to a fractional size
		const int K = (pct + 99) / 100;
		Rgba own;
		const Rgba* kx = kxCache;
		if (kx && (kx->w != w * K || kx->h != h * K)) throw std::invalid_argument("MakeSize: the K x image is of another size");
		if (!kx)
		{
			own = UpscaleCells(src, cells, K);
			kx = &own;
		}
		// the K x image as it would be shipped (unpremultiplied per K x cell, in bytes): at a whole k it is the output
		std::vector<Cell> kCells(cells);
		for (size_t i = 0; i < kCells.size(); ++i) kCells[i] = Cell{cells[i].x * K, cells[i].y * K, cells[i].w * K, cells[i].h * K};
		std::vector<uint8_t> kBytes;
		{
			Rgba ks = *kx;
			Unpremultiply(ks, kCells);
			kBytes = UploadBytes(ks);
		}
		if (out.outW == w * K && out.outH == h * K)
			out.bytes = kBytes;
		else
		{
			Rgba made = AreaDownCells(*kx, cells, K, out.outW, out.outH);
			Unpremultiply(made, outCells);
			out.bytes = UploadBytes(made);
		}
		own = Rgba();
		// 4. the check of the synthesis: the K x bytes, premultiplied and shrunk back to 1x (AreaDownCells at K, a box per cell), against
		// the source. A fractional output is the area filter of that checked image (it invents nothing and cannot overshoot); shrinking
		// it back cannot return a hard edge that falls inside a texel, so it is not checked again.
		Rgba pmK = FromBytes(kBytes, w * K, h * K);
		kBytes = std::vector<uint8_t>();
		Premultiply(pmK);
		const Rgba back = AreaDownCells(pmK, cells, K, w, h);
		pmK = Rgba();
		Rgba pmSrc = FromBytes(srcBytes, w, h);
		Premultiply(pmSrc);
		if (MaxDiff(back, pmSrc) > checkTol)
		{
			out.how = "check failed";
			return false;
		}
		out.how = "upscale";
	}
	// no gain: what nearest replication shows anyway
	if (WithinTwo(out.bytes, NearestBytes(srcBytes, w, h, out.outW, out.outH)))
	{
		out.how = "no gain";
		return false;
	}
	return true;
}
}  // namespace Vp64UiArt
