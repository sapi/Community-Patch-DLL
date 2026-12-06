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
		if (out.outW == w * K && out.outH == h * K)
			out.bytes = std::move(kBytes);
		else
		{
			kBytes = std::vector<uint8_t>();
			Rgba made = AreaDownCells(pmK, cells, K, out.outW, out.outH);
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
	if (WithinTwo(out.bytes, NearestBytes(srcBytes, w, h, out.outW, out.outH)))
	{
		out.how = "no gain";
		return false;
	}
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
                   Original* orig)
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
	return LoadUiTexture(b, haveIndex ? &ib : NULL, img, err, orig);
}

void MakeTexture(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const Candidate& c, int w, int h, uint64_t hash,
                 const std::vector<int>& sizes, StoreWriter& store, TextureResult& oc, uint32_t format)
{
	oc.how.assign(sizes.size(), std::string());
	oc.made.assign(sizes.size(), 0);
	oc.notes.clear();
	Rgba src;
	std::string err;
	if (!LoadCandidate(fs, lock, c.name, c.candIndex, src, err) || src.w != w || src.h != h)
		throw std::runtime_error(c.origin + ": changed while the generator ran (" + err + ")");
	// the game's larger copy beside this candidate (same pack or folder), when it has this atlas's layout at largerSize
	Rgba larger;
	std::vector<Cell> largerCells;
	bool haveLarger = false;
	if (!c.larger.empty() && c.largerSize > 0 && !c.cells.empty() && c.cells[0].w > 0)
	{
		const int s = c.cells[0].w, L = c.largerSize;
		int beside;
		{
			std::lock_guard<std::mutex> g(lock);
			beside = Beside(fs, c.name, c.candIndex, c.larger);
		}
		std::string lerr;
		if (beside < 0)
			oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: none beside it");
		else if (!LoadCandidate(fs, lock, c.larger, (size_t)beside, larger, lerr))
			oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + lerr);
		else if ((int64_t)larger.w * s != (int64_t)src.w * L || (int64_t)larger.h * s != (int64_t)src.h * L)
			oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + std::to_string(larger.w) + "x" +
			                   std::to_string(larger.h) + " is not " + std::to_string(L) + "/" + std::to_string(s) + " of " +
			                   std::to_string(src.w) + "x" + std::to_string(src.h));
		else
		{
			haveLarger = true;
			for (size_t k = 0; k < c.cells.size(); ++k)
				largerCells.push_back(Cell{(int)((int64_t)c.cells[k].x * L / s), (int)((int64_t)c.cells[k].y * L / s),
				                           (int)((int64_t)c.cells[k].w * L / s), (int)((int64_t)c.cells[k].h * L / s)});
		}
		if (!haveLarger) larger = Rgba();
	}
	// by K, so one K x image serves every size of its K
	std::vector<int> order = sizes;
	std::stable_sort(order.begin(), order.end(), [](int x, int y) { return (x + 99) / 100 < (y + 99) / 100; });
	Rgba kx;
	int kxK = 0;
	for (size_t o = 0; o < order.size(); ++o)
	{
		const int pct = order[o];
		const size_t si = (size_t)(std::find(sizes.begin(), sizes.end(), pct) - sizes.begin());
		const int K = (pct + 99) / 100;
		if (K != kxK) kx = Rgba(), kxK = 0;
		if ((int64_t)UiArtFmt::OutSize((uint32_t)w, pct) > kMaxSide || (int64_t)UiArtFmt::OutSize((uint32_t)h, pct) > kMaxSide)
		{
			oc.how[si] = "too large for D3D11";
			continue;
		}
		const bool fromLarger = haveLarger && (int64_t)larger.w * 100 >= (int64_t)pct * w && (int64_t)larger.h * 100 >= (int64_t)pct * h;
		if (!fromLarger && kxK == 0)
		{
			kx = UpscaleCells(src, c.cells, K);
			kxK = K;
		}
		Made m;
		if (!MakeSize(src, c.cells, haveLarger ? &larger : NULL, haveLarger ? &largerCells : NULL, pct, fromLarger ? NULL : &kx, m))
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
		r.mips = 1;
		r.outW = (uint32_t)m.outW;
		r.outH = (uint32_t)m.outH;
		store.Add(pct, r, m.bytes);
		oc.how[si] = m.how;
		oc.made[si] = 1;
	}
}
}  // namespace Vp64UiArt
