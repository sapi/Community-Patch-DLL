// produce.cpp - one texture at one size (the game's larger art, else the constrained upscale; the check and the no-gain test), and one
// texture at every size into the stores.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Spec 5.3: order (steps 1-2), the check (step 4), un-premultiply (step 5).
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include "c5r/gamefs/gamefiles.h"
#include "vp64_fonts.h"
#include <math.h>
#include <stdio.h>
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

namespace
{
// Whether the larger copy serves a target of scale nx / dx across and ny / dy down: its whole size at least the target's (its cell size
// at least the target's cell size when its layout has a remainder, as the image sizes then differ by the remainder).
bool LargerServes(const Rgba& src, const std::vector<Cell>& cells, const Rgba* larger, const std::vector<Cell>* largerCells, bool remainder,
                  int64_t nx, int64_t dx, int64_t ny, int64_t dy)
{
	if (!larger) return false;
	if (remainder && largerCells && !largerCells->empty() && !cells.empty())
		return (int64_t)(*largerCells)[0].w * dx >= nx * cells[0].w && (int64_t)(*largerCells)[0].h * dy >= ny * cells[0].h;
	return (int64_t)larger->w * dx >= nx * src.w && (int64_t)larger->h * dy >= ny * src.h;
}

// Pixels of pm (outW x outH, premultiplied) outside every out cell: the nearest pixel of src (straight), premultiplied (spec 5.3 step 6).
void NearestOutside(Rgba& pm, const Rgba& src, const std::vector<Cell>& outCells)
{
	std::vector<char> in((size_t)pm.w * pm.h, 0);
	for (size_t k = 0; k < outCells.size(); ++k)
	{
		const int x0 = std::max(outCells[k].x, 0), y0 = std::max(outCells[k].y, 0);
		const int x1 = std::min(outCells[k].x + outCells[k].w, pm.w), y1 = std::min(outCells[k].y + outCells[k].h, pm.h);
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x) in[(size_t)y * pm.w + x] = 1;
	}
	for (int y = 0; y < pm.h; ++y)
	{
		const int sy = (int)(((int64_t)2 * y + 1) * src.h / ((int64_t)2 * pm.h));
		for (int x = 0; x < pm.w; ++x)
		{
			if (in[(size_t)y * pm.w + x]) continue;
			const int sx = (int)(((int64_t)2 * x + 1) * src.w / ((int64_t)2 * pm.w));
			const float* s = &src.px[((size_t)sy * src.w + sx) * 4];
			float* d = &pm.px[((size_t)y * pm.w + x) * 4];
			for (int c = 0; c < 3; ++c) d[c] = s[c] * s[3] / 255.0f;
			d[3] = s[3];
		}
	}
}

// g (straight) mapped cell by cell onto outW x outH: out cell k from g's cell k (gCells and outCells of the same length, each clipped to
// its image). A cell of the same size is copied; else it is area-downscaled premultiplied and unpremultiplied within the cell. Later
// cells win. Pixels outside every out cell are the nearest pixel of fill (straight: the original's level 0, spec 5.3 step 6). For a
// larger copy laid out with a remainder, whose extent is not proportional to the original's.
Rgba CellByCell(const Rgba& g, const std::vector<Cell>& gCells, int outW, int outH, const std::vector<Cell>& outCells, const Rgba& fill)
{
	if (gCells.size() != outCells.size()) throw std::invalid_argument("CellByCell: the cell lists differ in length");
	Rgba out;
	out.w = outW;
	out.h = outH;
	out.px.assign((size_t)outW * outH * 4, 0.0f);
	std::vector<char> in((size_t)outW * outH, 0);
	const auto clip = [](const Cell& c, int w, int h, Cell& r) {
		const int x0 = std::max(c.x, 0), y0 = std::max(c.y, 0), x1 = std::min(c.x + c.w, w), y1 = std::min(c.y + c.h, h);
		r = Cell{x0, y0, x1 - x0, y1 - y0};
		return x1 > x0 && y1 > y0;
	};
	for (size_t k = 0; k < outCells.size(); ++k)
	{
		Cell G, O;
		if (!clip(gCells[k], g.w, g.h, G) || !clip(outCells[k], outW, outH, O)) continue;
		Rgba crop;
		crop.w = G.w;
		crop.h = G.h;
		crop.px.resize((size_t)G.w * G.h * 4);
		for (int y = 0; y < G.h; ++y)
			memcpy(&crop.px[(size_t)y * G.w * 4], &g.px[((size_t)(G.y + y) * g.w + G.x) * 4], (size_t)G.w * 4 * sizeof(float));
		if (G.w != O.w || G.h != O.h)
		{
			Premultiply(crop);
			crop = AreaDownCells(crop, std::vector<Cell>(), 1, O.w, O.h);
			Unpremultiply(crop, std::vector<Cell>());
		}
		for (int y = 0; y < O.h; ++y)
		{
			memcpy(&out.px[((size_t)(O.y + y) * outW + O.x) * 4], &crop.px[(size_t)y * O.w * 4], (size_t)O.w * 4 * sizeof(float));
			memset(&in[(size_t)(O.y + y) * outW + O.x], 1, (size_t)O.w);
		}
	}
	for (int y = 0; y < outH; ++y)
	{
		const int sy = (int)(((int64_t)2 * y + 1) * fill.h / ((int64_t)2 * outH));
		for (int x = 0; x < outW; ++x)
		{
			if (in[(size_t)y * outW + x]) continue;
			const int sx = (int)(((int64_t)2 * x + 1) * fill.w / ((int64_t)2 * outW));
			memcpy(&out.px[((size_t)y * outW + x) * 4], &fill.px[((size_t)sy * fill.w + sx) * 4], 4 * sizeof(float));
		}
	}
	return out;
}

// src at outW x outH (spec 5.3 steps 1-4): larger (non-null: use it) as it is when largerExact, else shrunk per cell; otherwise the
// upscale at K (kxCache: UpscaleCells(src, cells, K), or null), area-downscaled when the target is not K x, with the check. noGain:
// MakeSize's no-gain test.
bool MakeAt(const Rgba& src, const std::vector<Cell>& cells, const Rgba* larger, const std::vector<Cell>* largerCells, bool largerExact,
            bool largerRemainder, int outW, int outH, int K, const Rgba* kxCache, Made& out, double checkTol, bool noGain)
{
	const int w = src.w, h = src.h;
	out.outW = outW;
	out.outH = outH;
	out.bytes.clear();
	out.how.clear();
	out.levelHow.clear();
	const std::vector<Cell> outCells = CellsTo(cells, w, h, outW, outH);
	const std::vector<uint8_t> srcBytes = UploadBytes(src);
	if (larger)
	{
		// 1. the game's own larger art: as it is when exactly the size, else shrunk per cell; authored, so not checked
		out.how = "game larger";
		if (largerExact)
			out.bytes = UploadBytes(*larger);
		else
		{
			Rgba pmL = *larger;
			Premultiply(pmL);
			const std::vector<Cell> none;
			Rgba made = BicubicDownCells(pmL, largerCells ? *largerCells : none, outCells, outW, outH);
			pmL = Rgba();
			// a layout with a remainder: the remainder lies outside every cell, so it is replicated from the source, not stretched
			// from the larger image as a whole
			if (largerRemainder) NearestOutside(made, src, outCells);
			Unpremultiply(made, outCells);
			out.bytes = UploadBytes(made);
		}
	}
	else
	{
		// 2. the constrained upscale at K, then the area filter to a size that is not K x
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
			Rgba ks;
			if (kx == &own)
				ks = std::move(own);
			else
				ks = *kx;
			kx = NULL;
			Unpremultiply(ks, kCells);
			kBytes = UploadBytes(ks);
		}
		// pmK, that image premultiplied again, is what the check verifies, and the source of a fractional output
		Rgba pmK = FromBytes(kBytes, w * K, h * K);
		Premultiply(pmK);
		if (outW == w * K && outH == h * K)
			out.bytes = std::move(kBytes);
		else
		{
			kBytes = std::vector<uint8_t>();
			Rgba made = AreaDownCells(pmK, cells, K, outW, outH);
			Unpremultiply(made, outCells);
			out.bytes = UploadBytes(made);
		}
		// 4. the check of the synthesis: pmK shrunk back to 1x (AreaDownCells at K, a box per cell) against the source. A fractional
		// output is the area filter of that checked image (it invents nothing and cannot overshoot); shrinking it back cannot return a
		// hard edge that falls inside a texel, so it is not checked again.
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
	if (noGain && WithinTwo(out.bytes, NearestBytes(srcBytes, w, h, outW, outH)))
	{
		out.how = "no gain";
		return false;
	}
	return true;
}
}  // namespace

double LargerMismatch(const Rgba& src, const std::vector<Cell>& cells, const Rgba& larger, const std::vector<Cell>& largerCells, size_t* worstCell)
{
	if (cells.empty() || cells.size() != largerCells.size()) throw std::invalid_argument("LargerMismatch: the cell lists are empty or differ in length");
	Rgba pmL = larger;
	Premultiply(pmL);
	const Rgba shrunk = BicubicDownCells(pmL, largerCells, cells, src.w, src.h);
	pmL = Rgba();
	double worst = 0;
	size_t at = 0;
	for (size_t k = 0; k < cells.size(); ++k)
	{
		const int x0 = std::max(cells[k].x, 0), y0 = std::max(cells[k].y, 0);
		const int x1 = std::min(cells[k].x + cells[k].w, src.w), y1 = std::min(cells[k].y + cells[k].h, src.h);
		if (x1 <= x0 || y1 <= y0) continue;
		size_t off = 0;
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x)
			{
				const size_t i = ((size_t)y * src.w + x) * 4 + 3;
				if (fabs((double)shrunk.px[i] - (double)src.px[i]) > kAlphaFlip) ++off;
			}
		const double share = (double)off / ((double)(x1 - x0) * (y1 - y0));
		if (share > worst) worst = share, at = k;
	}
	if (worstCell) *worstCell = at;
	return worst;
}

bool MakeSize(const Rgba& src, const std::vector<Cell>& cells, const Rgba* larger, const std::vector<Cell>* largerCells, int pct,
              const Rgba* kxCache, Made& out, double checkTol, bool largerRemainder)
{
	if (!UiArtFmt::IsSize(pct)) throw std::invalid_argument("MakeSize: not a size");
	if (src.w <= 0 || src.h <= 0 || src.px.size() != (size_t)src.w * src.h * 4) throw std::invalid_argument("MakeSize: bad image");
	const int w = src.w, h = src.h;
	const bool useLarger = LargerServes(src, cells, larger, largerCells, largerRemainder, pct, 100, pct, 100);
	const bool exact = useLarger && !largerRemainder && (int64_t)larger->w * 100 == (int64_t)pct * w && (int64_t)larger->h * 100 == (int64_t)pct * h;
	return MakeAt(src, cells, useLarger ? larger : NULL, largerCells, exact, largerRemainder, (int)UiArtFmt::OutSize((uint32_t)w, pct),
	              (int)UiArtFmt::OutSize((uint32_t)h, pct), (pct + 99) / 100, kxCache, out, checkTol, true);
}

bool MakeChain(const Art& a, int pct, KxImages* kx, Made& out, double checkTol)
{
	if (!UiArtFmt::IsSize(pct)) throw std::invalid_argument("MakeChain: not a size");
	const Rgba& src = a.src;
	if (src.w <= 0 || src.h <= 0 || src.px.size() != (size_t)src.w * src.h * 4) throw std::invalid_argument("MakeChain: bad image");
	KxImages local;
	KxImages& cache = kx ? *kx : local;
	const auto kxOf = [&](int K) -> const Rgba* {
		if (cache.byK[K].w == 0) cache.byK[K] = UpscaleCells(src, a.cells, K);
		return &cache.byK[K];
	};
	const Rgba* larger = a.haveLarger ? &a.larger : NULL;
	const std::vector<Cell>* largerCells = a.haveLarger ? &a.largerCells : NULL;
	const int w = src.w, h = src.h, K0 = (pct + 99) / 100;
	const bool topFromLarger = LargerServes(src, a.cells, larger, largerCells, a.largerRemainder, pct, 100, pct, 100);
	if (a.lower.empty())
	{
		// a one-level original: one level, as MakeSize makes it
		const bool ok = MakeSize(src, a.cells, larger, largerCells, pct, topFromLarger ? NULL : kxOf(K0), out, checkTol, a.largerRemainder);
		out.levelHow.clear();
		if (ok) out.levelHow.push_back(out.how);
		return ok;
	}

	// the game's own images: the original's levels, then the larger copy's, each with its cells in its own coordinates
	struct Game
	{
		const Rgba* img;
		std::vector<Cell> cells;
		const char* how;
		bool byCell;  // a larger copy laid out with a remainder: mapped cell by cell (CellByCell), never as a whole
	};
	std::vector<Game> game;
	game.push_back(Game{&src, a.cells, "game", false});
	for (size_t l = 0; l < a.lower.size(); ++l)
		game.push_back(Game{&a.lower[l], CellsTo(a.cells, w, h, a.lower[l].w, a.lower[l].h), "game", false});
	if (larger)
	{
		const bool byCell = a.largerRemainder && !a.cells.empty();
		game.push_back(Game{larger, a.largerCells, "game larger", byCell});
		for (size_t l = 0; l < a.largerLower.size(); ++l)
			game.push_back(Game{&a.largerLower[l], CellsTo(a.largerCells, larger->w, larger->h, a.largerLower[l].w, a.largerLower[l].h), "game larger",
			                    byCell});
	}

	const int outW = (int)UiArtFmt::OutSize((uint32_t)w, pct), outH = (int)UiArtFmt::OutSize((uint32_t)h, pct);
	const uint32_t n = UiArtFmt::ChainLevels((uint32_t)outW, (uint32_t)outH);
	Made res;
	res.outW = outW;
	res.outH = outH;
	uint64_t total = 0;
	for (uint32_t i = 0; i < n; ++i) total += UiArtFmt::LevelBytes((uint32_t)outW, (uint32_t)outH, i);
	res.bytes.reserve((size_t)total);
	for (uint32_t i = 0; i < n; ++i)
	{
		const int wi = std::max(outW >> i, 1), hi = std::max(outH >> i, 1);
		// 1. an image of the game of exactly that size, unchanged
		const Game* exact = NULL;
		for (size_t g = 0; g < game.size() && !exact; ++g)
			if (game[g].img->w == wi && game[g].img->h == hi) exact = &game[g];
		// 3. else, below the original's size, the smallest game image at least that size
		const Game* from = NULL;
		if (!exact && !(wi >= w && hi >= h))
			for (size_t g = 0; g < game.size(); ++g)
				if (game[g].img->w >= wi && game[g].img->h >= hi &&
				    (!from || (int64_t)game[g].img->w * game[g].img->h < (int64_t)from->img->w * from->img->h))
					from = &game[g];
		std::vector<uint8_t> lb;
		std::string how;
		if (exact)
		{
			// unchanged; a remainder layout's cells sit elsewhere, so cell by cell (the same bytes inside the cells when they agree)
			lb = exact->byCell ? UploadBytes(CellByCell(*exact->img, exact->cells, wi, hi, CellsTo(a.cells, w, h, wi, hi), src))
			                   : UploadBytes(*exact->img);
			how = exact->how;
			if (i == 0 && WithinTwo(lb, NearestBytes(UploadBytes(src), w, h, outW, outH)))
			{
				out = Made();
				out.how = "no gain";
				return false;
			}
		}
		else if (from && from->byCell)
		{
			lb = UploadBytes(CellByCell(*from->img, from->cells, wi, hi, CellsTo(a.cells, w, h, wi, hi), src));
			how = "area";
		}
		else if (from)
		{
			Rgba pm = *from->img;
			Premultiply(pm);
			Rgba o = AreaDownCells(pm, from->cells, 1, wi, hi);
			pm = Rgba();
			Unpremultiply(o, CellsTo(a.cells, w, h, wi, hi));
			lb = UploadBytes(o);
			how = "area";
		}
		else
		{
			// 2. made as any size is made, with the check (and the no-gain test at the top)
			Made m;
			bool ok;
			if (i == 0)
				ok = MakeSize(src, a.cells, larger, largerCells, pct, topFromLarger ? NULL : kxOf(K0), m, checkTol, a.largerRemainder);
			else
			{
				if ((int64_t)wi > 3 * (int64_t)w || (int64_t)hi > 3 * (int64_t)h) throw std::logic_error("MakeChain: a level above 3x");
				const int K = (int64_t)wi <= 2 * (int64_t)w && (int64_t)hi <= 2 * (int64_t)h ? 2 : 3;
				const bool useLarger = LargerServes(src, a.cells, larger, largerCells, a.largerRemainder, wi, w, hi, h);
				ok = MakeAt(src, a.cells, useLarger ? larger : NULL, largerCells, false, a.largerRemainder, wi, hi, K, useLarger ? NULL : kxOf(K), m,
				            checkTol, false);
			}
			if (!ok)
			{
				out = Made();
				out.how = m.how;
				return false;
			}
			lb = std::move(m.bytes);
			how = m.how;
		}
		res.bytes.insert(res.bytes.end(), lb.begin(), lb.end());
		res.levelHow.push_back(how);
	}
	res.how = res.levelHow[0];
	out = std::move(res);
	return true;
}

namespace
{
std::string Lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	return s;
}

// The candidate of other that sits beside candidate cand of name (same pack or folder: the same origin with the file name
// replaced), or -1.
int Beside(const c5r::gamefs::GameFiles& fs, const std::string& name, size_t cand, const std::string& other)
{
	const std::vector<c5r::gamefs::GameFiles::Candidate> cs = fs.candidates(name), os = fs.candidates(other);
	if (cand >= cs.size()) return -1;
	const std::string o = Lower(cs[cand].origin);
	if (o.size() < name.size() || o.compare(o.size() - name.size(), name.size(), name) != 0) return -1;
	const std::string want = o.substr(0, o.size() - name.size()) + other;
	int pick = -1;
	for (size_t i = 0; i < os.size(); ++i)
		if (Lower(os[i].origin) == want) pick = (int)i;
	return pick;
}

const int kMaxSide = 16384;  // D3D11
}  // namespace

bool LoadCandidate(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const std::string& name, size_t cand, Rgba& img, std::string& err,
                   Original* orig, std::vector<Rgba>* lower)
{
	std::vector<uint8_t> b, ib;
	bool haveIndex = false;
	{
		std::lock_guard<std::mutex> g(lock);
		const c5r::Status st = fs.readCandidate(name, cand, b);
		if (!st.ok()) return err = st.str(), false;
		if (Vp64Fonts::BlockTag(b) > 0 && name.size() > 4)
		{
			const std::string idx = name.substr(0, name.size() - 4) + "-index.dds";
			const int beside = Beside(fs, name, cand, idx);
			haveIndex = !fs.candidates(idx).empty() && fs.readCandidate(idx, beside >= 0 ? (size_t)beside : 0, ib).ok();
		}
	}
	return LoadUiTexture(b, haveIndex ? &ib : NULL, img, err, orig, lower);
}

void MakeTexture(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const Candidate& c, int w, int h, uint64_t hash,
                 const std::vector<int>& sizes, StoreWriter& store, TextureResult& oc, uint32_t format)
{
	oc.how.assign(sizes.size(), std::string());
	oc.made.assign(sizes.size(), 0);
	oc.levels.assign(sizes.size(), std::vector<std::string>());
	oc.notes.clear();
	Art art;
	art.cells = c.cells;
	Original orig;
	std::string err;
	if (!LoadCandidate(fs, lock, c.name, c.candIndex, art.src, err, &orig, &art.lower) || art.src.w != w || art.src.h != h)
		throw std::runtime_error(c.origin + ": changed while the generator ran (" + err + ")");
	oc.mips = orig.mips;
	const Rgba& src = art.src;
	// the game's larger copy beside this candidate (same pack or folder), when it has this atlas's layout at largerSize: exactly, or the
	// table's grid with a remainder under one cell (an atlas may be a pixel or so larger than its rows and columns of cells)
	if (!c.larger.empty() && c.largerSize > 0 && !c.cells.empty() && c.cells[0].w > 0 && c.cells[0].h > 0)
	{
		const int s = c.cells[0].w, sh = c.cells[0].h, L = c.largerSize;
		int beside;
		{
			std::lock_guard<std::mutex> g(lock);
			beside = Beside(fs, c.name, c.candIndex, c.larger);
		}
		std::string lerr;
		Rgba& larger = art.larger;
		bool exact = false, remainder = false;
		if (beside < 0)
			oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: none beside it");
		else if (!LoadCandidate(fs, lock, c.larger, (size_t)beside, larger, lerr, NULL, &art.largerLower))
			oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + lerr);
		else
		{
			exact = (int64_t)larger.w * s == (int64_t)src.w * L && (int64_t)larger.h * s == (int64_t)src.h * L;
			if (!exact)
			{
				// the grid of the table's cells, at 1x and at the larger size; each image may exceed it by less than one cell
				int64_t gw = 0, gh = 0;
				for (size_t k = 0; k < c.cells.size(); ++k)
					gw = std::max(gw, (int64_t)c.cells[k].x + c.cells[k].w), gh = std::max(gh, (int64_t)c.cells[k].y + c.cells[k].h);
				const int64_t lgw = gw * L / s, lgh = gh * L / s, lch = (int64_t)sh * L / s;
				const auto under = [](int64_t img, int64_t grid, int64_t cell) { return img >= grid && img - grid < cell; };
				remainder = gw * L % s == 0 && gh * L % s == 0 && under(src.w, gw, s) && under(src.h, gh, sh) && under(larger.w, lgw, L) &&
				            under(larger.h, lgh, lch);
			}
			if (!exact && !remainder)
				oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + std::to_string(larger.w) + "x" +
				                   std::to_string(larger.h) + " is not " + std::to_string(L) + "/" + std::to_string(s) + " of " +
				                   std::to_string(src.w) + "x" + std::to_string(src.h));
		}
		if (exact || remainder)
		{
			for (size_t k = 0; k < c.cells.size(); ++k)
				art.largerCells.push_back(Cell{(int)((int64_t)c.cells[k].x * L / s), (int)((int64_t)c.cells[k].y * L / s),
				                               (int)((int64_t)c.cells[k].w * L / s), (int)((int64_t)c.cells[k].h * L / s)});
			// the table pairs files by atlas name only: the larger copy must also be the same art
			size_t worst = 0;
			const double d = LargerMismatch(src, c.cells, larger, art.largerCells, &worst);
			if (d > kLargerMismatchMax)
			{
				char buf[64];
				snprintf(buf, sizeof buf, "%.0f %% of cell %u", d * 100, (unsigned)worst);
				oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: not the same art (" + buf +
				                   " changes from clear to solid or back, more than " + std::to_string((int)(kLargerMismatchMax * 100)) + " %)");
				exact = remainder = false;
				art.largerCells.clear();
			}
		}
		if (exact || remainder)
		{
			art.haveLarger = true;
			art.largerRemainder = remainder;
		}
		else
		{
			art.larger = Rgba();
			art.largerLower.clear();
		}
	}
	// by K, so one K x image serves every size of its K; a mipped original keeps the 2 x image for the levels below a 3 x top
	std::vector<int> order = sizes;
	std::stable_sort(order.begin(), order.end(), [](int x, int y) { return (x + 99) / 100 < (y + 99) / 100; });
	KxImages kx;
	for (size_t o = 0; o < order.size(); ++o)
	{
		const int pct = order[o];
		const size_t si = (size_t)(std::find(sizes.begin(), sizes.end(), pct) - sizes.begin());
		const int K = (pct + 99) / 100;
		if (art.lower.empty())
			for (int k = 2; k < K; ++k) kx.byK[k] = Rgba();
		if ((int64_t)UiArtFmt::OutSize((uint32_t)w, pct) > kMaxSide || (int64_t)UiArtFmt::OutSize((uint32_t)h, pct) > kMaxSide)
		{
			oc.how[si] = "too large for D3D11";
			continue;
		}
		Made m;
		if (!MakeChain(art, pct, &kx, m))
		{
			oc.how[si] = m.how + " at " + std::to_string(pct);
			continue;
		}
		UiArtFmt::IndexRecord r;
		memset(&r, 0, sizeof r);
		r.hash = hash;
		r.w = (uint32_t)w;
		r.h = (uint32_t)h;
		r.format = format;  // the original's: 27, or 70 / 73 / 76 for decoded BC art
		r.mips = (uint16_t)(art.lower.empty() ? 1 : orig.mips);  // the original's; the file then holds the output's whole chain
		r.outW = (uint32_t)m.outW;
		r.outH = (uint32_t)m.outH;
		store.Add(pct, r, m.bytes);
		oc.how[si] = m.how;
		oc.made[si] = 1;
		oc.levels[si] = m.levelHow;
	}
}
}  // namespace Vp64UiArt
