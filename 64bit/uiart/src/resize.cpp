// resize.cpp - the per-cell resamplers of vp64uiart: the area downscale to a fractional size and the bicubic shrink of the game's larger art.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Spec 5.3 steps 1 and 3. Neither ever blends across cells: a target texel takes only the cell that holds its centre.
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include <math.h>
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
Rgba Make(int w, int h)
{
	Rgba r;
	r.w = w;
	r.h = h;
	r.px.assign((size_t)w * h * 4, 0.0f);
	return r;
}

void RequireImage(const Rgba& img, const char* who)
{
	if (img.w <= 0 || img.h <= 0 || img.px.size() != (size_t)img.w * img.h * 4) throw std::invalid_argument(std::string(who) + ": bad image");
}

// The source pixel (of n) that holds the centre of target texel o (of outN): floor((o + 0.5) * n / outN). OutEdge is its inverse,
// so a texel belongs to the output cell that holds its centre.
inline int CentreOf(int o, int outN, int n)
{
	return std::min((int)(((int64_t)2 * o + 1) * n / ((int64_t)2 * outN)), n - 1);
}

// A cell clipped to w x h; false when nothing of it is left.
bool Clip(const Cell& c, int w, int h, Cell& out)
{
	const int x0 = std::max(c.x, 0), y0 = std::max(c.y, 0);
	const int x1 = std::min(c.x + c.w, w), y1 = std::min(c.y + c.h, h);
	if (x1 <= x0 || y1 <= y0) return false;
	out = Cell{x0, y0, x1 - x0, y1 - y0};
	return true;
}

// The index of the cell that owns each pixel of w x h (the later cell wins), -1 outside every cell.
std::vector<int> OwnerMap(const std::vector<Cell>& cells, int w, int h)
{
	std::vector<int> own((size_t)w * h, -1);
	for (size_t k = 0; k < cells.size(); ++k)
	{
		Cell c;
		if (!Clip(cells[k], w, h, c)) continue;
		for (int y = c.y; y < c.y + c.h; ++y)
			std::fill(own.begin() + (ptrdiff_t)((size_t)y * w + c.x), own.begin() + (ptrdiff_t)((size_t)y * w + c.x + c.w), (int)k);
	}
	return own;
}

// The area resample of img to outW x outH. cells are in a cell space of cellW x cellH; img is that space times K (whole). Target
// texel j covers img [j * img.w / outW, (j + 1) * img.w / outW), clamped to the K-scaled bounds of the cell that holds its centre
// (none: the whole image), weighted by exact overlap.
Rgba Area(const Rgba& img, const std::vector<Cell>& cells, int cellW, int cellH, int K, int outW, int outH)
{
	if (outW <= 0 || outH <= 0) throw std::invalid_argument("AreaDownCells: bad output size");
	Rgba out = Make(outW, outH);
	const std::vector<int> own = cells.empty() ? std::vector<int>() : OwnerMap(cells, cellW, cellH);
	std::vector<Cell> clipped(cells.size(), Cell{0, 0, 0, 0});
	for (size_t k = 0; k < cells.size(); ++k) Clip(cells[k], cellW, cellH, clipped[k]);
	const double sx = (double)img.w / outW, sy = (double)img.h / outH;
	for (int oy = 0; oy < outH; ++oy)
	{
		const int cy = CentreOf(oy, outH, cellH);
		for (int ox = 0; ox < outW; ++ox)
		{
			const int cx = CentreOf(ox, outW, cellW);
			double x0 = ox * sx, x1 = (ox + 1) * sx, y0 = oy * sy, y1 = (oy + 1) * sy;
			const int k = own.empty() ? -1 : own[(size_t)cy * cellW + cx];
			if (k >= 0)
			{
				const Cell& c = clipped[(size_t)k];
				x0 = std::max(x0, (double)c.x * K), x1 = std::min(x1, (double)(c.x + c.w) * K);
				y0 = std::max(y0, (double)c.y * K), y1 = std::min(y1, (double)(c.y + c.h) * K);
			}
			double acc[4] = {0, 0, 0, 0}, wsum = 0;
			const int ix0 = std::max((int)floor(x0), 0), ix1 = std::min((int)ceil(x1), img.w);
			const int iy0 = std::max((int)floor(y0), 0), iy1 = std::min((int)ceil(y1), img.h);
			for (int y = iy0; y < iy1; ++y)
			{
				const double wy = std::min(y1, (double)y + 1) - std::max(y0, (double)y);
				if (wy <= 0) continue;
				for (int x = ix0; x < ix1; ++x)
				{
					const double wx = std::min(x1, (double)x + 1) - std::max(x0, (double)x);
					if (wx <= 0) continue;
					const float* p = &img.px[((size_t)y * img.w + x) * 4];
					const double wgt = wx * wy;
					for (int c = 0; c < 4; ++c) acc[c] += wgt * p[c];
					wsum += wgt;
				}
			}
			float* q = &out.px[((size_t)oy * outW + ox) * 4];
			if (wsum > 0)
				for (int c = 0; c < 4; ++c) q[c] = (float)(acc[c] / wsum);
			else  // cannot happen (the centre lies inside the clamp); the pixel under the centre
			{
				const int px = std::min((int)((ox + 0.5) * sx), img.w - 1), py = std::min((int)((oy + 0.5) * sy), img.h - 1);
				for (int c = 0; c < 4; ++c) q[c] = img.px[((size_t)py * img.w + px) * 4 + (size_t)c];
			}
		}
	}
	return out;
}

double Keys(double t)
{
	const double a = -0.5;
	t = fabs(t);
	if (t < 1) return ((a + 2) * t - (a + 3)) * t * t + 1;
	if (t < 2) return ((a * t - 5 * a) * t + 8 * a) * t - 4 * a;
	return 0;
}

// One axis of the bicubic: for each of n target samples, the source taps (clamped to [lo, lo + len)) and normalised weights.
struct Taps
{
	std::vector<int> first, count, idx;
	std::vector<double> wgt;
};
Taps MakeTaps(int lo, int len, int n)
{
	Taps t;
	const double r = (double)len / n, s = std::max(r, 1.0);
	for (int u = 0; u < n; ++u)
	{
		const double c = lo + (u + 0.5) * r - 0.5;
		const int i0 = (int)floor(c - 2 * s) + 1, i1 = (int)floor(c + 2 * s);
		t.first.push_back((int)t.idx.size());
		double sum = 0;
		const size_t at = t.wgt.size();
		for (int i = i0; i <= i1; ++i)
		{
			const double w = Keys((i - c) / s);
			if (w == 0) continue;
			t.idx.push_back(std::min(std::max(i, lo), lo + len - 1));
			t.wgt.push_back(w);
			sum += w;
		}
		for (size_t k = at; k < t.wgt.size(); ++k) t.wgt[k] /= sum;
		t.count.push_back((int)(t.idx.size() - (size_t)t.first.back()));
	}
	return t;
}

// The bicubic of src's rectangle L to out's rectangle O, written where own == id (or everywhere own allows when id < 0).
void BicubicRect(const Rgba& src, const Cell& L, Rgba& out, const Cell& O, const std::vector<int>& own, int id)
{
	const Taps tx = MakeTaps(L.x, L.w, O.w), ty = MakeTaps(L.y, L.h, O.h);
	std::vector<double> tmp((size_t)O.w * L.h * 4, 0.0);  // horizontal pass: O.w x L.h
	for (int y = 0; y < L.h; ++y)
		for (int u = 0; u < O.w; ++u)
		{
			double acc[4] = {0, 0, 0, 0};
			for (int k = 0; k < tx.count[(size_t)u]; ++k)
			{
				const size_t t = (size_t)tx.first[(size_t)u] + (size_t)k;
				const float* p = &src.px[((size_t)(L.y + y) * src.w + tx.idx[t]) * 4];
				for (int c = 0; c < 4; ++c) acc[c] += tx.wgt[t] * p[c];
			}
			for (int c = 0; c < 4; ++c) tmp[((size_t)y * O.w + u) * 4 + (size_t)c] = acc[c];
		}
	for (int v = 0; v < O.h; ++v)
		for (int u = 0; u < O.w; ++u)
		{
			const int ox = O.x + u, oy = O.y + v;
			if (own[(size_t)oy * out.w + ox] != id) continue;
			double acc[4] = {0, 0, 0, 0};
			for (int k = 0; k < ty.count[(size_t)v]; ++k)
			{
				const size_t t = (size_t)ty.first[(size_t)v] + (size_t)k;
				const double* p = &tmp[((size_t)(ty.idx[t] - L.y) * O.w + u) * 4];
				for (int c = 0; c < 4; ++c) acc[c] += ty.wgt[t] * p[c];
			}
			float* q = &out.px[((size_t)oy * out.w + ox) * 4];
			const double a = std::min(std::max(acc[3], 0.0), 255.0);
			for (int c = 0; c < 3; ++c) q[c] = (float)std::min(std::max(acc[c], 0.0), a);
			q[3] = (float)a;
		}
}
}  // namespace

int OutEdge(int x, int n, int pct)
{
	return EdgeTo(x, n, (int)UiArtFmt::OutSize((uint32_t)n, pct));
}

std::vector<Cell> OutCells(const std::vector<Cell>& cells, int pct, int w, int h)
{
	return CellsTo(cells, w, h, (int)UiArtFmt::OutSize((uint32_t)w, pct), (int)UiArtFmt::OutSize((uint32_t)h, pct));
}

int EdgeTo(int x, int n, int outN)
{
	if (x <= 0) return 0;
	if (x >= n) return outN;
	// ceil(x * outN / n - 0.5) = ceil((2 x outN - n) / 2n): the first texel o whose centre (o + 0.5) * n / outN is at or past x
	return (int)(((int64_t)2 * x * outN + n - 1) / ((int64_t)2 * n));
}

std::vector<Cell> CellsTo(const std::vector<Cell>& cells, int w, int h, int outW, int outH)
{
	std::vector<Cell> out;
	out.reserve(cells.size());
	for (size_t k = 0; k < cells.size(); ++k)
	{
		Cell c;
		if (!Clip(cells[k], w, h, c))
		{
			out.push_back(Cell{0, 0, 0, 0});
			continue;
		}
		const int x0 = EdgeTo(c.x, w, outW), x1 = EdgeTo(c.x + c.w, w, outW);
		const int y0 = EdgeTo(c.y, h, outH), y1 = EdgeTo(c.y + c.h, h, outH);
		out.push_back(Cell{x0, y0, x1 - x0, y1 - y0});
	}
	return out;
}

Rgba AreaDownCells(const Rgba& pm, const std::vector<Cell>& srcCells, int K, int outW, int outH)
{
	RequireImage(pm, "AreaDownCells");
	if (K < 1 || pm.w % K || pm.h % K) throw std::invalid_argument("AreaDownCells: the image is not K x");
	return Area(pm, srcCells, pm.w / K, pm.h / K, K, outW, outH);
}

Rgba BicubicDownCells(const Rgba& pmLarge, const std::vector<Cell>& largeCells, const std::vector<Cell>& outCells, int outW, int outH)
{
	RequireImage(pmLarge, "BicubicDownCells");
	if (outW <= 0 || outH <= 0) throw std::invalid_argument("BicubicDownCells: bad output size");
	if (largeCells.size() != outCells.size()) throw std::invalid_argument("BicubicDownCells: the cell lists differ in length");
	Rgba out = Make(outW, outH);
	const std::vector<int> own = OwnerMap(outCells, outW, outH);
	for (size_t k = 0; k < outCells.size(); ++k)
	{
		Cell L, O;
		if (!Clip(largeCells[k], pmLarge.w, pmLarge.h, L) || !Clip(outCells[k], outW, outH, O)) continue;
		BicubicRect(pmLarge, L, out, O, own, (int)k);
	}
	if (std::find(own.begin(), own.end(), -1) != own.end())  // pixels outside every cell: the whole image
		BicubicRect(pmLarge, Cell{0, 0, pmLarge.w, pmLarge.h}, out, Cell{0, 0, outW, outH}, own, -1);
	return out;
}
}  // namespace Vp64UiArt
