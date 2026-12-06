// effects.cpp - the glyph layer formulas: alpha-over, shadow, soft glow, stroke (ported from the spike's effects.py).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>
#include <algorithm>
#include <thread>

namespace Vp64Fonts
{
Image Over(const Image& top, const Image& under)
{
	if (top.w != under.w || top.h != under.h) return Image();
	Image o(top.w, top.h);
	for (size_t i = 0; i < o.px.size(); ++i) o.px[i] = top.px[i] + under.px[i] * (1.0f - top.px[i] / 255.0f);
	return o;
}

Image Shadow(const Image& base, double off, double op)
{
	Image s = ShiftBilinear(base, off, off);
	for (size_t i = 0; i < s.px.size(); ++i) s.px[i] = (float)(s.px[i] * op);
	return Over(base, s);
}

Image Soft(const Image& base, double sigma, double gain)
{
	Image g = base;
	Gaussian(g, sigma, Edge::Zero);
	for (size_t i = 0; i < g.px.size(); ++i) g.px[i] = std::min(255.0f, std::max(0.0f, (float)(g.px[i] * gain)));
	return Over(base, g);
}

Image Stroke(const Image& cov, double r)
{
	const int U = 8;
	Image out(cov.w, cov.h);
	int x0 = cov.w, y0 = cov.h, x1 = -1, y1 = -1;
	for (int y = 0; y < cov.h; ++y)
		for (int x = 0; x < cov.w; ++x)
			if (cov.at(x, y) != 0.0f)
			{
				x0 = std::min(x0, x), x1 = std::max(x1, x);
				y0 = std::min(y0, y), y1 = std::max(y1, y);
			}
	if (x1 < 0) return out;
	const int m = (int)ceil(r) + 1;
	x0 = std::max(0, x0 - m), y0 = std::max(0, y0 - m);
	x1 = std::min(cov.w - 1, x1 + m), y1 = std::min(cov.h - 1, y1 + m);
	Image crop(x1 - x0 + 1, y1 - y0 + 1);
	for (int y = 0; y < crop.h; ++y)
		for (int x = 0; x < crop.w; ++x) crop.at(x, y) = cov.at(x0 + x, y0 + y);
	const Image z = ZoomCubic(crop, U);
	std::vector<uint8_t> ink(z.px.size());
	for (size_t i = 0; i < ink.size(); ++i) ink[i] = z.px[i] >= 127.5f ? 1 : 0;
	const std::vector<float> d = DistanceToInk(ink, z.w, z.h);
	Image mask(z.w, z.h);
	const double lim = r * U;
	for (size_t i = 0; i < d.size(); ++i) mask.px[i] = (double)d[i] <= lim ? 255.0f : 0.0f;
	const Image down = BoxDown(mask, U);
	for (int y = 0; y < crop.h; ++y)
		for (int x = 0; x < crop.w; ++x) out.at(x0 + x, y0 + y) = down.at(x, y);
	return out;
}
Image StrokeTiled(const Image& cov, double r, int threads)
{
	Image out(cov.w, cov.h);
	if (cov.w <= 0 || cov.h <= 0) return out;
	const int kTile = 128, kMaxThreads = 8;  // a tile's work holds about 60 MB at r 10
	// ceil(r) + 1 reaches all the ink a pixel can see; 24 more px put the prefilter's tail (0.268^24 ~ 2e-14) below float precision
	const int m = (int)ceil(std::max(r, 0.0)) + 25;
	const int tx = (cov.w + kTile - 1) / kTile, ty = (cov.h + kTile - 1) / kTile;
	int T = threads > 0 ? threads : (int)std::thread::hardware_concurrency();
	T = std::max(1, std::min(T, kMaxThreads));
	ParallelRun(tx * ty, T, [&](int t) {
		const int x0 = (t % tx) * kTile, y0 = (t / tx) * kTile;
		const int x1 = std::min(cov.w, x0 + kTile), y1 = std::min(cov.h, y0 + kTile);
		const int cx0 = std::max(0, x0 - m), cy0 = std::max(0, y0 - m);
		const int cx1 = std::min(cov.w, x1 + m), cy1 = std::min(cov.h, y1 + m);
		Image crop(cx1 - cx0, cy1 - cy0);
		bool any = false;
		for (int y = 0; y < crop.h; ++y)
			for (int x = 0; x < crop.w; ++x) any = (crop.at(x, y) = cov.at(cx0 + x, cy0 + y)) != 0.0f || any;
		if (!any) return;  // no ink within reach: the tile stays 0
		const Image s = Stroke(crop, r);
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x) out.at(x, y) = s.at(x - cx0, y - cy0);  // each task writes only its own tile
	});
	return out;
}
namespace
{
// rms of (model - obs) over the pixels where either is non-zero (the spike's scoring), a huge value when none is.
double RmsUnion(const float* model, const float* obs, size_t n)
{
	double sum = 0;
	size_t cnt = 0;
	for (size_t i = 0; i < n; ++i)
		if (model[i] > 0.0f || obs[i] > 0.0f)
		{
			const double d = (double)model[i] - (double)obs[i];
			sum += d * d;
			++cnt;
		}
	return cnt ? sqrt(sum / (double)cnt) : 1e30;
}

// The error of Soft(base, sigma, gain) with the Gaussian of base already made; no allocation.
double SoftError(const Image& base, const Image& blur, double gain, const Image& obs)
{
	double sum = 0;
	size_t cnt = 0;
	for (size_t i = 0; i < base.px.size(); ++i)
	{
		const float b = base.px[i];
		const float g = std::min(255.0f, std::max(0.0f, (float)(blur.px[i] * gain)));
		const float m = b + g * (1.0f - b / 255.0f);
		const float o = obs.px[i];
		if (m > 0.0f || o > 0.0f)
		{
			const double d = (double)m - (double)o;
			sum += d * d;
			++cnt;
		}
	}
	return cnt ? sqrt(sum / (double)cnt) : 1e30;
}

double Grid(double lo, double step, int k)
{
	return floor((lo + step * k) * 1e6 + 0.5) / 1e6;
}
}  // namespace

Effects FitEffects(const Image& base1x, const Image& stroke1x, const Image& shadow1x, const Image& soft1x)
{
	Effects e = {0, 0, 0, 0};
	const size_t n = base1x.px.size();
	if (n == 0 || stroke1x.px.size() != n || shadow1x.px.size() != n || soft1x.px.size() != n) return e;

	// Shadow: offset 1 px, opacity 0.30..0.70 step 0.05.
	double best = 1e300;
	for (int k = 0; k <= 8; ++k)
	{
		const double op = Grid(0.30, 0.05, k);
		const double err = RmsUnion(Shadow(base1x, 1.0, op).px.data(), shadow1x.px.data(), n);
		if (err < best) best = err, e.shadowOp = op;
	}

	// Soft: coarse sigma x gain, then +-0.2 step 0.05 around the best. One Gaussian per sigma serves every gain.
	best = 1e300;
	double bs = 0, bg = 0;
	for (int i = 0; i <= 8; ++i)
	{
		const double sigma = Grid(1.0, 0.25, i);
		Image blur = base1x;
		Gaussian(blur, sigma, Edge::Zero);
		for (int j = 0; j <= 7; ++j)
		{
			const double gain = Grid(0.75, 0.25, j);
			const double err = SoftError(base1x, blur, gain, soft1x);
			if (err < best) best = err, bs = sigma, bg = gain;
		}
	}
	const double cs = bs, cg = bg;
	for (int i = 0; i <= 8; ++i)
	{
		const double sigma = Grid(cs - 0.2, 0.05, i);
		if (sigma <= 0.0) continue;
		Image blur = base1x;
		Gaussian(blur, sigma, Edge::Zero);
		for (int j = 0; j <= 8; ++j)
		{
			const double gain = Grid(cg - 0.2, 0.05, j);
			const double err = SoftError(base1x, blur, gain, soft1x);
			if (err < best) best = err, bs = sigma, bg = gain;
		}
	}
	e.softSigma = bs, e.softGain = bg;

	// Stroke: r 1.0..2.5 step 0.1. The upsample and distance transform do not depend on r, so they are made once (the same
	// steps and crop margin as Stroke, which gives the same pixels for any r <= 2.5).
	int x0 = base1x.w, y0 = base1x.h, x1 = -1, y1 = -1;
	for (int y = 0; y < base1x.h; ++y)
		for (int x = 0; x < base1x.w; ++x)
			if (base1x.at(x, y) != 0.0f)
			{
				x0 = std::min(x0, x), x1 = std::max(x1, x);
				y0 = std::min(y0, y), y1 = std::max(y1, y);
			}
	e.strokeR = 1.0;
	if (x1 < 0) return e;
	const int U = 8, m = 4;
	x0 = std::max(0, x0 - m), y0 = std::max(0, y0 - m);
	x1 = std::min(base1x.w - 1, x1 + m), y1 = std::min(base1x.h - 1, y1 + m);
	Image crop(x1 - x0 + 1, y1 - y0 + 1);
	for (int y = 0; y < crop.h; ++y)
		for (int x = 0; x < crop.w; ++x) crop.at(x, y) = base1x.at(x0 + x, y0 + y);
	const Image z = ZoomCubic(crop, U);
	std::vector<uint8_t> ink(z.px.size());
	for (size_t i = 0; i < ink.size(); ++i) ink[i] = z.px[i] >= 127.5f ? 1 : 0;
	const std::vector<float> d = DistanceToInk(ink, z.w, z.h);
	Image mask(z.w, z.h);
	best = 1e300;
	for (int k = 0; k <= 15; ++k)
	{
		const double r = Grid(1.0, 0.1, k);
		const double lim = r * U;
		for (size_t i = 0; i < d.size(); ++i) mask.px[i] = (double)d[i] <= lim ? 255.0f : 0.0f;
		const Image down = BoxDown(mask, U);
		Image model(base1x.w, base1x.h);
		for (int y = 0; y < crop.h; ++y)
			for (int x = 0; x < crop.w; ++x) model.at(x0 + x, y0 + y) = down.at(x, y);
		const double err = RmsUnion(model.px.data(), stroke1x.px.data(), n);
		if (err < best) best = err, e.strokeR = r;
	}
	return e;
}
}  // namespace Vp64Fonts
