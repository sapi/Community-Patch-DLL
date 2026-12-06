// outline.cpp - glyph outlines rebuilt from the 24 pt bitmaps, with the band (ported from the spike's rebuild.py BitmapOutline).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>
#include <algorithm>
#include <memory>

namespace Vp64Fonts
{
namespace
{
const int kMS = 6;          // source cell margin (1x px) so the upsampling has room
const int kU = 12;          // upsample factor
const double kSigma = 0.35;  // smoothing, source px
const float kT = 128.0f;     // threshold
const int kM = 4;           // target cell margin (1x px)
const int kK = 2;           // texture px per 1x px of the cells
const int kSS = 4;          // supersampling per texture px
const double kOver = 0.02;  // how far past the band a band glyph may reach, as a fraction of the band height
const char kFlat[] = "12457EFHILTZ";

bool InBand(int ch)
{
	return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'P') || (ch >= 'R' && ch <= 'Z');
}

// scipy map_coordinates order=1, mode='constant' on a binary mask: a point outside [0, n-1] gives 0.
inline float Bilinear(const uint8_t* m, int w, int h, double x, double y)
{
	if (!(x >= 0.0 && x <= (double)(w - 1) && y >= 0.0 && y <= (double)(h - 1))) return 0.0f;
	int x0 = (int)x, y0 = (int)y;
	const float fx = (float)(x - x0), fy = (float)(y - y0);
	const int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
	const uint8_t* r0 = m + (size_t)y0 * (size_t)w;
	const uint8_t* r1 = m + (size_t)y1 * (size_t)w;
	const float a = r0[x0] + (r0[x1] - r0[x0]) * fx, b = r1[x0] + (r1[x1] - r1[x0]) * fx;
	return a + (b - a) * fy;
}
}  // namespace

SourceMasks::SourceMasks(const Font& src24, const Image& base24) : src(src24)
{
	for (size_t gi = 0; gi < src24.glyphs.size(); ++gi)
	{
		const Glyph& g = src24.glyphs[gi];
		if (g.width == 0) continue;  // a repeated character keeps the last (the spike's dict)
		// the cell +- MS, zeros outside the texture
		Image c(g.width + 2 * kMS, g.height + 2 * kMS);
		for (int y = 0; y < c.h; ++y)
			for (int x = 0; x < c.w; ++x)
			{
				const int X = g.u - kMS + x, Y = g.v - kMS + y;
				if (X >= 0 && Y >= 0 && X < base24.w && Y < base24.h) c.at(x, y) = base24.at(X, Y);
			}
		Image z = ZoomCubic(c, kU);
		Gaussian(z, kSigma * kU, Edge::Reflect);
		Mask m;
		m.w = z.w, m.h = z.h, m.src = g;
		m.ink.resize(z.px.size());
		int first = -1, last = -1;
		for (int y = 0; y < z.h; ++y)
		{
			bool any = false;
			for (int x = 0; x < z.w; ++x)
			{
				const bool on = z.at(x, y) >= kT;
				m.ink[(size_t)y * (size_t)z.w + (size_t)x] = on ? 1 : 0;
				any = any || on;
			}
			if (any)
			{
				if (first < 0) first = y;
				last = y;
			}
		}
		if (first >= 0)
		{
			m.hasInk = true;
			m.top = (double)first / kU - kMS;
			m.bottom = (double)(last + 1) / kU - kMS;
		}
		masks[g.ch] = m;
	}
	std::vector<double> h;
	for (const char* p = kFlat; *p; ++p)
	{
		std::map<int, Mask>::const_iterator it = masks.find((unsigned char)*p);
		if (it != masks.end() && it->second.hasInk) h.push_back(it->second.src.originy - it->second.top);
	}
	if (!h.empty())
	{
		std::sort(h.begin(), h.end());
		const size_t n = h.size();
		flatHeight = n % 2 ? h[n / 2] : 0.5 * (h[n / 2 - 1] + h[n / 2]);  // numpy's median
	}
}

Outline::Outline(const Font& src24, const Image& base24, const Font& target, bool band)
    : sm_(std::make_shared<const SourceMasks>(src24, base24)), pt_(target.pt), band_(band)
{
}

Outline::Outline(std::shared_ptr<const SourceMasks> source, const Font& target, bool band)
    : sm_(source), pt_(target.pt), band_(band)
{
}

bool Outline::Extent(int ch, double& top, double& bottom) const
{
	std::map<int, SourceMasks::Mask>::const_iterator it = sm_->masks.find(ch);
	if (it == sm_->masks.end() || !it->second.hasInk) return false;
	top = it->second.top, bottom = it->second.bottom;
	return true;
}

void Outline::Sample(const Glyph& g, const double* xs, int nx, const double* ys, int ny, double sx, double sy, double dx, double dy,
                     double K, float* out) const
{
	const size_t total = (size_t)nx * (size_t)ny;
	std::map<int, SourceMasks::Mask>::const_iterator it = g.width == 0 ? sm_->masks.end() : sm_->masks.find(g.ch);
	if (it == sm_->masks.end())
	{
		std::fill(out, out + total, 0.0f);
		return;
	}
	const SourceMasks::Mask& m = it->second;
	const Glyph& sg = m.src;
	const double hs = sm_->flatHeight;
	const double r = sm_->src.pt / pt_;  // source px per target px
	// target box -> target pen (x right, y down from the baseline) -> source pen -> source box -> mask index (b + MS) * U - 0.5.
	// x: box centre to box centre (the game rounded side bearings differently per size); y: baseline to baseline.
	// Both maps are affine, so index = coordinate * scale + offset.
	const double ax = r / sx * kU, bx = (-g.width / 2.0 - dx) * r / sx * kU + (sg.width / 2.0 + kMS) * kU - 0.5;
	double ay, by;
	if (band_ && hs > 0 && InBand(g.ch) && m.hasInk)
	{
		// Digits and capitals: one band for all. The flat height scaled to a whole texture pixel; anything past the band (a digit
		// drawn off the line, the hinting's stray pixels) squeezed back to within `over` of it. The per-glyph dy is ignored so that
		// every band glyph shares the baseline.
		double t0 = (m.top - sg.originy) * sy / r, b0 = (m.bottom - sg.originy) * sy / r;  // natural extents, target pen y (down)
		const double hn = hs * sy / r;
		const double ht = std::max(nearbyint(hn * K), 1.0) / K, f = ht / hn;
		t0 *= f, b0 *= f;
		const double eps = kOver * ht;
		const double t1 = std::max(t0, -ht - eps), b1 = std::min(b0, eps);
		if (b1 - t1 > 1e-9)
		{
			// by = ((t0 + (y - oy - t1) * (b0 - t0) / (b1 - t1)) / f) * r / sy + soy
			const double q = (b0 - t0) / (b1 - t1);
			ay = q / f * r / sy * kU;
			by = ((t0 + (-g.originy - t1) * q) / f * r / sy + sg.originy + kMS) * kU - 0.5;
		}
		else
			ay = r / sy * kU, by = ((-g.originy - dy) * r / sy + sg.originy + kMS) * kU - 0.5;
	}
	else
		ay = r / sy * kU, by = ((-g.originy - dy) * r / sy + sg.originy + kMS) * kU - 0.5;
	const uint8_t* mk = m.ink.empty() ? NULL : &m.ink[0];
	for (int j = 0; j < ny; ++j)
	{
		const double iy = ys[j] * ay + by;
		float* row = out + (size_t)j * (size_t)nx;
		for (int i = 0; i < nx; ++i) row[i] = Bilinear(mk, m.w, m.h, xs[i] * ax + bx, iy) * 255.0f;
	}
}

Image Outline::Cell(const Glyph& g, double sx, double sy, double dx, double dy) const
{
	const int H = kK * (g.height + 2 * kM), W = kK * (g.width + 2 * kM);
	std::vector<double> xs((size_t)W * kSS), ys((size_t)H * kSS);
	for (size_t i = 0; i < xs.size(); ++i) xs[i] = ((double)i + 0.5) / (kK * kSS) - kM;
	for (size_t j = 0; j < ys.size(); ++j) ys[j] = ((double)j + 0.5) / (kK * kSS) - kM;
	Image big(W * kSS, H * kSS);
	if (!big.px.empty()) Sample(g, &xs[0], W * kSS, &ys[0], H * kSS, sx, sy, dx, dy, (double)kK, &big.px[0]);
	return BoxDown(big, kSS);
}
}  // namespace Vp64Fonts
