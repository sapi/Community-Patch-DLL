// placement.cpp - each glyph's ink at its design place across its advance (Task 28), see vp64_fonts.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>
#include <algorithm>

namespace Vp64Fonts
{
namespace
{
const int kM = 4;            // Outline::Cell's margin (1x px)
const double kCutMax = 0.01;  // the most of a glyph's ink a move may add to what lies outside its advance
const double kStep = 1.0 / 64;  // the move is tried in steps of this (1x px)
const double kMoved = 1.0 / 64.0;

// The coverage-weighted centroid across columns [x0, x1) of rows [y0, y1) of img, in img px from x0; false when there is no ink.
bool Centroid(const Image& img, int x0, int y0, int x1, int y1, double& c)
{
	double s = 0, sx = 0;
	for (int y = std::max(y0, 0); y < std::min(y1, img.h); ++y)
		for (int x = std::max(x0, 0); x < std::min(x1, img.w); ++x)
		{
			const double v = img.at(x, y);
			s += v;
			sx += v * ((double)(x - x0) + 0.5);
		}
	if (!(s > 0)) return false;
	c = sx / s;
	return true;
}
// The ink of column sums col (texture px) moved right by m texture px (linear between columns) that falls outside [x0, x1).
double CutAt(const std::vector<double>& col, double m, int x0, int x1)
{
	double cut = 0;
	const int fl = (int)floor(m);
	const double f = m - fl;
	for (size_t x = 0; x < col.size(); ++x)
	{
		if (col[x] == 0) continue;
		// column x lands on x + fl (weight 1 - f) and x + fl + 1 (weight f)
		const int a = (int)x + fl, b = a + 1;
		if (a < x0 || a >= x1) cut += col[x] * (1 - f);
		if (b < x0 || b >= x1) cut += col[x] * f;
	}
	return cut;
}
// The rows of g's rectangle (from its top, 1x px) above which InkOffset leaves the ink out: originy - body when the glyph rises above the
// x-height box and reaches down to the baseline, else 0 (all of it).
int SkipRows(const Glyph& g, int body)
{
	return body > 0 && g.originy > body && g.height - g.originy >= 0 ? g.originy - body : 0;
}
}  // namespace

int XHeightRows(const Font& f)
{
	int r = 0;
	for (size_t i = 0; i < f.glyphs.size(); ++i)
		if (f.glyphs[i].ch == 'x' && f.glyphs[i].width != 0) r = std::max(f.glyphs[i].originy, 0);  // a repeated character keeps the last
	return r;
}

bool InkOffset(const Glyph& g, const Image& img, int K, double& off, int body)
{
	if (K < 1 || g.width <= 0 || g.height <= 0) return false;
	double c;
	if (!Centroid(img, K * g.u, K * (g.v + SkipRows(g, body)), K * (g.u + g.width), K * (g.v + g.height), c)) return false;
	off = g.originx + c / K - (g.a + g.b + g.c) / 2.0;
	return true;
}

std::map<int, double> DesignOffsets(const std::vector<const Font*>& fonts, const std::vector<const Image*>& base1x)
{
	std::map<int, std::pair<double, int> > sum;
	for (size_t f = 0; f < fonts.size() && f < base1x.size(); ++f)
	{
		if (!fonts[f] || !base1x[f] || !(fonts[f]->pt > 0)) continue;
		const int body = XHeightRows(*fonts[f]);
		std::map<int, double> last;  // a repeated character keeps the last
		for (size_t i = 0; i < fonts[f]->glyphs.size(); ++i)
		{
			const Glyph& g = fonts[f]->glyphs[i];
			if (g.width == 0) continue;
			double off;
			if (InkOffset(g, *base1x[f], 1, off, body))
				last[g.ch] = off / fonts[f]->pt;
			else
				last.erase(g.ch);
		}
		for (std::map<int, double>::const_iterator it = last.begin(); it != last.end(); ++it)
		{
			std::pair<double, int>& s = sum[it->first];
			s.first += it->second;
			s.second += 1;
		}
	}
	std::map<int, double> out;
	for (std::map<int, std::pair<double, int> >::const_iterator it = sum.begin(); it != sum.end(); ++it)
		out[it->first] = it->second.first / it->second.second;
	return out;
}

Placement PlaceByDesign(const Outline& outline, const Font& target, const std::map<int, double>& design, FitResult& fit, int threads)
{
	const int K = 2;
	const int body = XHeightRows(target);
	// the last glyph of each character, as the fit and RenderBase key the shifts by character
	std::map<int, size_t> byCh;
	for (size_t i = 0; i < target.glyphs.size(); ++i)
		if (target.glyphs[i].width != 0) byCh[target.glyphs[i].ch] = i;
	std::vector<size_t> todo;
	for (std::map<int, size_t>::const_iterator it = byCh.begin(); it != byCh.end(); ++it)
		if (design.count(it->first)) todo.push_back(it->second);
	std::vector<double> delta(todo.size(), 0.0);
	std::vector<char> held(todo.size(), 0);
	ParallelRun((int)todo.size(), threads, [&](int t) {
		const Glyph& g = target.glyphs[todo[(size_t)t]];
		std::map<int, std::pair<double, double> >::const_iterator s = fit.shift.find(g.ch);
		const double dx = s == fit.shift.end() ? 0.0 : s->second.first, dy = s == fit.shift.end() ? 0.0 : s->second.second;
		const Image c = outline.Cell(g, fit.sx, fit.sy, dx, dy, K);
		double cx;
		// the body only, as DesignOffsets measured it (the cell starts kM 1x px above the rectangle)
		const int skip = SkipRows(g, body);
		if (!Centroid(c, 0, skip ? K * (kM + skip) : 0, c.w, c.h, cx)) return;
		// the cell starts kM 1x px left of the rectangle
		const double now = g.originx + cx / K - kM - (g.a + g.b + g.c) / 2.0;
		double d = design.find(g.ch)->second * target.pt - now;
		// The game draws a glyph past its rectangle (its own stroke, shadow and glow layers reach outside it), so the rectangle does
		// not bound the move; the advance does. Ink outside the advance (pen to pen + a + b + c) overlaps the neighbours' ink, and
		// ink outside the cell is lost: a move may add at most kCutMax of the glyph's ink to what lies outside either. A glyph
		// without an advance is bounded by its rectangle.
		std::vector<double> col((size_t)c.w, 0.0);
		double total = 0;
		for (int y = 0; y < c.h; ++y)
			for (int x = 0; x < c.w; ++x) col[(size_t)x] += c.at(x, y);
		for (size_t x = 0; x < col.size(); ++x) total += col[x];
		const int adv = g.a + g.b + g.c;
		const int lo = adv > 0 ? std::max(0, K * (kM - g.originx)) : K * kM;  // the pen is kM - originx 1x px into the cell
		const int hi = adv > 0 ? std::min(c.w, K * (kM - g.originx + adv)) : K * (kM + g.width);
		const double base = CutAt(col, 0.0, lo, hi);
		const double step = d < 0 ? -kStep : kStep;
		double ok = 0;
		for (double m = step; fabs(m) <= fabs(d) + 1e-12; m += step)
		{
			if (CutAt(col, m * K, lo, hi) - base > kCutMax * total) break;
			ok = m;
		}
		if (fabs(ok) + 1e-12 < fabs(d))
		{
			// the last step to d itself, when it is between two steps
			if (fabs(d - ok) < kStep && CutAt(col, d * K, lo, hi) - base <= kCutMax * total)
				ok = d;
			else
				held[(size_t)t] = 1;
		}
		else
			ok = d;
		d = ok;
		delta[(size_t)t] = d;
	});
	Placement p;
	for (size_t t = 0; t < todo.size(); ++t)
	{
		const Glyph& g = target.glyphs[todo[t]];
		std::pair<double, double>& s = fit.shift[g.ch];
		s.first += delta[t];
		if (fabs(delta[t]) > kMoved) ++p.moved;
		p.largest = std::max(p.largest, fabs(delta[t]));
		p.clamped += held[t];
	}
	return p;
}
}  // namespace Vp64Fonts
