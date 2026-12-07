// fit.cpp - scale and per-glyph registration of a rebuilt font against the game's 1x Base layer (ported from the spike's score_rebuild.py).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>
#include <algorithm>
#include <exception>
#include <functional>
#include <thread>

namespace Vp64Fonts
{
// An exception thrown by fn on a worker is held until every thread has finished, then the first one (lowest thread index) is rethrown
// here; letting it leave a std::thread would end the program (std::terminate). Failing to start a thread joins the ones already
// started and throws std::system_error.
void ParallelRun(int n, int threads, const std::function<void(int)>& fn)
{
	int T = threads > 0 ? threads : (int)std::thread::hardware_concurrency();
	if (T < 1) T = 1;
	if (T > n) T = n;
	if (T <= 1)
	{
		for (int i = 0; i < n; ++i) fn(i);
		return;
	}
	std::vector<std::thread> th;
	std::vector<std::exception_ptr> ex((size_t)T);
	try
	{
		for (int k = 0; k < T; ++k)
			th.push_back(std::thread([&fn, &ex, k, T, n]() {
				try
				{
					for (int i = k; i < n; i += T) fn(i);
				}
				catch (...)
				{
					ex[(size_t)k] = std::current_exception();
				}
			}));
	}
	catch (...)
	{
		for (size_t k = 0; k < th.size(); ++k) th[k].join();
		throw;
	}
	for (size_t k = 0; k < th.size(); ++k) th[k].join();
	for (size_t k = 0; k < ex.size(); ++k)
		if (ex[k]) std::rethrow_exception(ex[k]);
}

namespace
{
const int kM = 4;  // target cell margin (1x px)
const int kK = 2;  // texture px per 1x px

// start + i * step, rounded to 1e-6 so that 0.98 and 1.02 are hit exactly (never an accumulated +=).
double GridVal(double start, double step, int i)
{
	return floor((start + i * step) * 1e6 + 0.5) / 1e6;
}

// Runs fn(i) for i in [0, n) on up to `threads` threads (0 = hardware concurrency), i split by stride. Every fn(i) writes only its own
// slot, so the result does not depend on the thread count.
template <class F>
void ParallelFor(int n, int threads, F fn)
{
	ParallelRun(n, threads, std::function<void(int)>(std::ref(fn)));
}

struct Target
{
	const Outline* o;
	std::vector<Image> cell;  // the game's 1x cell +- M of each glyph (parallel to the glyph list)
	std::vector<Glyph> g;
};

// mean squared difference of the 2x cell box-averaged to 1x vs the game's 1x cell
double CellErr(const Target& t, size_t i, double sx, double sy, double dx, double dy)
{
	const Image d = BoxDown(t.o->Cell(t.g[i], sx, sy, dx, dy, kK), kK);
	const Image& o = t.cell[i];
	double s = 0;
	const size_t n = std::min(d.px.size(), o.px.size());
	for (size_t p = 0; p < n; ++p)
	{
		const double e = (double)d.px[p] - (double)o.px[p];
		s += e * e;
	}
	return n ? s / (double)n : 0.0;
}

// The least error over the dx in sh (first minimum wins), with dy = 0: the glyph stays on the baseline its outline gives it (Task 29).
// The 1x bitmaps put every glyph on whole pixels by hinting, a glyph's ink up to a pixel up or down from its design place; a vertical
// shift fitted to that put the 2x glyphs on different baselines (the 'i' half a pixel low at 16, 18 and 22 pt).
double BestOver(const Target& t, size_t i, double sx, double sy, const std::vector<double>& sh, double& bdx, double& bdy)
{
	double best = 0;
	bool have = false;
	bdy = 0;
	for (size_t a = 0; a < sh.size(); ++a)
	{
		const double e = CellErr(t, i, sx, sy, sh[a], 0.0);
		if (!have || e < best) best = e, bdx = sh[a], have = true;
	}
	return best;
}

// Mean over the subset of each glyph's best error, for every (sx, sy) of `scales`; summed in subset order.
size_t ArgMinScale(const Target& t, const std::vector<size_t>& sub, const std::vector<std::pair<double, double> >& scales,
                   const std::vector<double>& sh, int threads)
{
	const int G = (int)sub.size();
	std::vector<double> err(scales.size() * (size_t)G);
	ParallelFor((int)err.size(), threads, [&](int task) {
		const size_t c = (size_t)task / (size_t)G, gi = (size_t)task % (size_t)G;
		double dx, dy;
		err[(size_t)task] = BestOver(t, sub[gi], scales[c].first, scales[c].second, sh, dx, dy);
	});
	size_t best = 0;
	double bestMean = 0;
	for (size_t c = 0; c < scales.size(); ++c)
	{
		double s = 0;
		for (int gi = 0; gi < G; ++gi) s += err[c * (size_t)G + (size_t)gi];
		const double mean = s / G;
		if (c == 0 || mean < bestMean) best = c, bestMean = mean;
	}
	return best;
}

double Percentile(std::vector<double> v, double q)  // numpy's linear interpolation
{
	if (v.empty()) return 0;
	std::sort(v.begin(), v.end());
	const double pos = q * (double)(v.size() - 1);
	const size_t lo = (size_t)floor(pos);
	const size_t hi = std::min(lo + 1, v.size() - 1);
	return v[lo] + (v[hi] - v[lo]) * (pos - (double)lo);
}
}  // namespace

FitResult FitFont(const Outline& outline, const Font& target, const Image& base1x, int threads)
{
	FitResult res;
	Target t;
	t.o = &outline;
	std::vector<size_t> scored;  // indices into t.g of the glyphs with width >= 3 and 33 <= ch < 127
	for (size_t i = 0; i < target.glyphs.size(); ++i)
	{
		const Glyph& g = target.glyphs[i];
		if (g.width == 0) continue;
		if (g.width >= 3 && g.ch >= 33 && g.ch < 127) scored.push_back(t.g.size());
		t.g.push_back(g);
		Image c(g.width + 2 * kM, g.height + 2 * kM);
		for (int y = 0; y < c.h; ++y)
			for (int x = 0; x < c.w; ++x)
			{
				const int X = g.u - kM + x, Y = g.v - kM + y;
				if (X >= 0 && Y >= 0 && X < base1x.w && Y < base1x.h) c.at(x, y) = base1x.at(X, Y);
			}
		t.cell.push_back(c);
	}
	if (scored.empty()) return res;

	std::vector<size_t> sub;
	for (size_t i = 0; i < scored.size(); i += 4) sub.push_back(scored[i]);
	std::vector<double> coarse, coarse2;
	for (int i = 0; i < 9; ++i) coarse.push_back(-1.0 + i * 0.25);
	for (size_t i = 0; i < coarse.size(); i += 2) coarse2.push_back(coarse[i]);

	std::vector<std::pair<double, double> > scales;
	for (int i = 0; i < 8; ++i)
		for (int j = 0; j < 8; ++j) scales.push_back(std::make_pair(GridVal(0.86, 0.04, i), GridVal(0.86, 0.04, j)));
	const std::pair<double, double> s0 = scales[ArgMinScale(t, sub, scales, coarse2, threads)];
	scales.clear();
	for (int i = 0; i < 7; ++i)
		for (int j = 0; j < 7; ++j)
			scales.push_back(std::make_pair(GridVal(s0.first - 0.03, 0.01, i), GridVal(s0.second - 0.03, 0.01, j)));
	const std::pair<double, double> s1 = scales[ArgMinScale(t, sub, scales, coarse, threads)];
	res.sx = s1.first, res.sy = s1.second;

	// per glyph: best coarse x shift, then +-0.1875 step 0.0625 around it; never a y shift (every glyph on the font's one baseline)
	std::vector<double> rmse(t.g.size());
	std::vector<std::pair<double, double> > sh(t.g.size());
	ParallelFor((int)t.g.size(), threads, [&](int gi) {
		const size_t i = (size_t)gi;
		double dx = 0, dy = 0;
		BestOver(t, i, res.sx, res.sy, coarse, dx, dy);
		double best = 0, bx = dx;
		bool have = false;
		for (int a = 0; a < 7; ++a)
		{
			const double ax = dx - 0.1875 + a * 0.0625;
			const double e = CellErr(t, i, res.sx, res.sy, ax, 0.0);
			if (!have || e < best) best = e, bx = ax, have = true;
		}
		rmse[i] = sqrt(best);
		sh[i] = std::make_pair(bx, 0.0);
	});
	for (size_t i = 0; i < t.g.size(); ++i) res.shift[t.g[i].ch] = sh[i];  // a repeated character keeps the last
	std::vector<double> r;
	for (size_t k = 0; k < scored.size(); ++k) r.push_back(rmse[scored[k]]);
	res.medianRmse = Percentile(r, 0.5);
	res.p90Rmse = Percentile(r, 0.9);
	return res;
}

Image RenderBase(const Outline& outline, const Font& target, const FitResult& fit, int K)
{
	if (K < 1) return Image();
	Image full(target.texW * K, target.texH * K);
	for (size_t i = 0; i < target.glyphs.size(); ++i)
	{
		const Glyph& g = target.glyphs[i];
		if (g.width == 0) continue;
		std::map<int, std::pair<double, double> >::const_iterator s = fit.shift.find(g.ch);
		const double dx = s == fit.shift.end() ? 0.0 : s->second.first, dy = s == fit.shift.end() ? 0.0 : s->second.second;
		const Image c = outline.Cell(g, fit.sx, fit.sy, dx, dy, K);
		const int y0 = K * (g.v - kM), x0 = K * (g.u - kM);
		for (int y = 0; y < c.h; ++y)
		{
			if (y0 + y < 0 || y0 + y >= full.h) continue;
			for (int x = 0; x < c.w; ++x)
			{
				if (x0 + x < 0 || x0 + x >= full.w) continue;
				float& p = full.at(x0 + x, y0 + y);
				p = std::max(p, c.at(x, y));
			}
		}
	}
	return full;
}

Image RenderBase2x(const Outline& outline, const Font& target, const FitResult& fit)
{
	return RenderBase(outline, target, fit, kK);
}
}  // namespace Vp64Fonts
