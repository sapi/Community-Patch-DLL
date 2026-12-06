// upscale.cpp - the constrained upscale of vp64uiart: directional cubic convolution, back-projection, neighbourhood clamp.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Spec 5.3 step 2. DCCI (directional cubic convolution interpolation, Zhou, Shen and Zeng 2012) with the constants, tap sets and
// gradient pair sets pinned from the image spike: threshold 1.15, exponent 5, taps (-1, 9, 9, -1) / 16, a guide of luma plus half
// alpha on premultiplied colour. Two lattice passes give a 1/4-px lattice that is sampled at the output pixel centres.
#include "vp64_uiart.h"
#include <limits.h>
#include <math.h>
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
const int kPad = 4;             // edge padding of the source before the lattice passes
const int kTile = 128;          // UpscaleK works on tiles of this many source pixels...
const int kTileMargin = 8;      // ...each with this much real context around it (the dependence reaches about 4.5 px)
const double kThreshold = 1.15;
const double kExponent = 5.0;
const float kTap[4] = {-1.0f / 16, 9.0f / 16, 9.0f / 16, -1.0f / 16};

void RequireK(int K)
{
	if (K != 2 && K != 3) throw std::invalid_argument("upscale: K must be 2 or 3");
}

Rgba Make(int w, int h)
{
	Rgba r;
	r.w = w;
	r.h = h;
	r.px.assign((size_t)w * h * 4, 0.0f);
	return r;
}

inline int Clamp(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

inline float Guide(const float* p)
{
	return 0.299f * p[0] + 0.587f * p[1] + 0.114f * p[2] + 0.5f * p[3];
}

// floor((2j + 1 - K) / (2K)): the source pixel at or left of output j's centre t = (j + 0.5) / K - 0.5, and the fraction t - floor(t).
inline int SrcFloor(int j, int K)
{
	const int n = 2 * j + 1 - K, d = 2 * K;
	return n >= 0 ? n / d : -((-n + d - 1) / d);
}
inline float SrcFrac(int j, int K)
{
	return (float)(2 * j + 1 - K - 2 * K * SrcFloor(j, K)) / (float)(2 * K);
}

// Edge-padded copy: pad pixels of replication on every side.
Rgba PadEdge(const Rgba& s, int pad)
{
	Rgba r = Make(s.w + 2 * pad, s.h + 2 * pad);
	for (int y = 0; y < r.h; ++y)
	{
		const float* srow = &s.px[(size_t)Clamp(y - pad, 0, s.h - 1) * s.w * 4];
		float* d = &r.px[(size_t)y * r.w * 4];
		for (int x = 0; x < r.w; ++x)
		{
			const float* p = srow + (size_t)Clamp(x - pad, 0, s.w - 1) * 4;
			d[x * 4 + 0] = p[0];
			d[x * 4 + 1] = p[1];
			d[x * 4 + 2] = p[2];
			d[x * 4 + 3] = p[3];
		}
	}
	return r;
}

struct Offset
{
	int dy, dx;
};
struct Pair
{
	Offset a, b;
};

// The spike's tap and pair sets, in grid offsets relative to the point being filled.
struct DcciSets
{
	Offset d45[4], d135[4], dh[4], dv[4];
	std::vector<Pair> p45, p135, ph, pv;
	DcciSets()
	{
		const int o[4] = {-3, -1, 1, 3};
		for (int k = 0; k < 4; ++k)
		{
			d45[k] = Offset{o[k], -o[k]};  // (-3,3), (-1,1), (1,-1), (3,-3)
			d135[k] = Offset{o[k], o[k]};  // (-3,-3), (-1,-1), (1,1), (3,3)
			dh[k] = Offset{0, o[k]};
			dv[k] = Offset{o[k], 0};
		}
		for (int i = 0; i < 4; ++i)
			for (int j = 0; j < 4; ++j)
			{
				const int y = o[i], x = o[j];
				if (y - 2 >= -3 && x + 2 <= 3) p45.push_back(Pair{Offset{y, x}, Offset{y - 2, x + 2}});
				if (y + 2 <= 3 && x + 2 <= 3) p135.push_back(Pair{Offset{y, x}, Offset{y + 2, x + 2}});
			}
		for (int dy = -2; dy <= 2; ++dy)
			for (int dx = -3; dx <= 1; ++dx)
				if ((dy + dx) % 2 != 0) ph.push_back(Pair{Offset{dy, dx}, Offset{dy, dx + 2}});
		for (int dx = -2; dx <= 2; ++dx)
			for (int dy = -3; dy <= 1; ++dy)
				if ((dy + dx) % 2 != 0) pv.push_back(Pair{Offset{dy, dx}, Offset{dy + 2, dx}});
	}
};
const DcciSets& Sets()
{
	static const DcciSets s;
	return s;
}

// A lattice index clamped into 0..n-1 (n odd) with its parity kept, so a clamped read still lands on a point of the same kind.
// Only the edge-padded border reads out of range; nothing it affects reaches the sampled output (the spike wrapped there instead).
inline int ClampParity(int i, int n)
{
	if (i < 0) return i & 1;
	if (i >= n) return (n - 1) - ((i - (n - 1)) & 1);
	return i;
}

// Fills the points of L (lw x lh) selected by sel with the two directional candidates (taps t1, t2) and gradients (pairs q1, q2).
template <class Sel>
void DirInterp(std::vector<float>& L, const std::vector<float>& G, int lw, int lh, const Offset* t1, const Offset* t2,
               const std::vector<Pair>& q1, const std::vector<Pair>& q2, Sel sel)
{
	for (int y = 0; y < lh; ++y)
		for (int x = sel(y); x < lw; x += 2)
		{
			float c1[4] = {0, 0, 0, 0}, c2[4] = {0, 0, 0, 0};
			for (int k = 0; k < 4; ++k)
			{
				const float* a = &L[((size_t)ClampParity(y + t1[k].dy, lh) * lw + ClampParity(x + t1[k].dx, lw)) * 4];
				const float* b = &L[((size_t)ClampParity(y + t2[k].dy, lh) * lw + ClampParity(x + t2[k].dx, lw)) * 4];
				for (int c = 0; c < 4; ++c)
				{
					c1[c] += kTap[k] * a[c];
					c2[c] += kTap[k] * b[c];
				}
			}
			double g1 = 0, g2 = 0;
			for (size_t k = 0; k < q1.size(); ++k)
			{
				const Pair& p = q1[k];
				g1 += fabsf(G[(size_t)ClampParity(y + p.a.dy, lh) * lw + ClampParity(x + p.a.dx, lw)] -
				            G[(size_t)ClampParity(y + p.b.dy, lh) * lw + ClampParity(x + p.b.dx, lw)]);
			}
			for (size_t k = 0; k < q2.size(); ++k)
			{
				const Pair& p = q2[k];
				g2 += fabsf(G[(size_t)ClampParity(y + p.a.dy, lh) * lw + ClampParity(x + p.a.dx, lw)] -
				            G[(size_t)ClampParity(y + p.b.dy, lh) * lw + ClampParity(x + p.b.dx, lw)]);
			}
			// g1 is the variation along direction 1: a large g1 means the edge runs along direction 2
			float* d = &L[((size_t)y * lw + x) * 4];
			const double r12 = (1 + g1) / (1 + g2);
			if (r12 > kThreshold)
				for (int c = 0; c < 4; ++c) d[c] = c2[c];
			else if (1 / r12 > kThreshold)
				for (int c = 0; c < 4; ++c) d[c] = c1[c];
			else
			{
				const double w1 = 1 / (1 + pow(g1, kExponent)), w2 = 1 / (1 + pow(g2, kExponent));
				for (int c = 0; c < 4; ++c) d[c] = (float)((w1 * c1[c] + w2 * c2[c]) / (w1 + w2));
			}
		}
}

void ComputeGuide(const std::vector<float>& L, std::vector<float>& G)
{
	G.resize(L.size() / 4);
	for (size_t i = 0; i < G.size(); ++i) G[i] = Guide(&L[i * 4]);
}

// One DCCI pass: P (w x h, w and h >= 2) to the lattice (2w - 1) x (2h - 1), L[2i][2j] = P[i][j], the rest edge-directed.
Rgba DcciLattice(const Rgba& P)
{
	const DcciSets& s = Sets();
	Rgba L = Make(2 * P.w - 1, 2 * P.h - 1);
	for (int y = 0; y < P.h; ++y)
		for (int x = 0; x < P.w; ++x)
			for (int c = 0; c < 4; ++c) L.px[((size_t)(2 * y) * L.w + 2 * x) * 4 + c] = P.px[((size_t)y * P.w + x) * 4 + c];
	const int big = L.w;  // a start column past the row: nothing to fill
	std::vector<float> G;
	// step 1: (odd, odd) points along the 45 and 135 degree diagonals (the guide is read only at (even, even) points)
	ComputeGuide(L.px, G);
	DirInterp(L.px, G, L.w, L.h, s.d45, s.d135, s.p45, s.p135, [big](int y) { return (y & 1) ? 1 : big; });
	// step 2: (even, odd) and (odd, even) points, horizontally and vertically, on the guide recomputed after step 1
	ComputeGuide(L.px, G);
	DirInterp(L.px, G, L.w, L.h, s.dh, s.dv, s.ph, s.pv, [](int y) { return (y & 1) ? 0 : 1; });
	return L;
}

Rgba CropImg(const Rgba& s, int x0, int y0, int w, int h)
{
	Rgba r = Make(w, h);
	for (int y = 0; y < h; ++y)
		std::copy(&s.px[((size_t)(y0 + y) * s.w + x0) * 4], &s.px[((size_t)(y0 + y) * s.w + x0 + w) * 4], &r.px[(size_t)y * w * 4]);
	return r;
}

// The 1/4-px lattice of pm edge-padded by kPad: Q[4i][4j] = padded[i][j]. Two passes; the first lattice is edge-padded by 2 before
// the second and the second cropped by 4, as in the spike.
Rgba QuarterLattice(const Rgba& pm)
{
	const Rgba L1 = DcciLattice(PadEdge(pm, kPad));
	const Rgba L2 = DcciLattice(PadEdge(L1, 2));
	return CropImg(L2, 4, 4, L2.w - 8, L2.h - 8);
}

// Lattice coordinate of output j: u = 4 ((j + 0.5) / K - 0.5 + kPad) = (2 (2j + 1) + (4 kPad - 2) K) / K, as index and fraction.
void LatticeAxis(int n, int K, std::vector<int>& idx, std::vector<float>& frac)
{
	idx.resize((size_t)n * K);
	frac.resize((size_t)n * K);
	for (int j = 0; j < n * K; ++j)
	{
		const int num = 2 * (2 * j + 1) + (4 * kPad - 2) * K;
		idx[j] = num / K;
		frac[j] = (float)(num % K) / (float)K;
	}
}

// The K x estimate of a whole image (no tiling): the 1/4-px lattice sampled bilinearly at the output pixel centres (for K = 2
// every fraction is 0: the lattice points themselves).
Rgba UpscaleDirect(const Rgba& pm, int K)
{
	const Rgba Q = QuarterLattice(pm);
	Rgba out = Make(pm.w * K, pm.h * K);
	std::vector<int> ix, iy;
	std::vector<float> fx, fy;
	LatticeAxis(pm.w, K, ix, fx);
	LatticeAxis(pm.h, K, iy, fy);
	for (int y = 0; y < out.h; ++y)
	{
		const float* r0 = &Q.px[(size_t)iy[y] * Q.w * 4];
		const float* r1 = &Q.px[(size_t)std::min(iy[y] + 1, Q.h - 1) * Q.w * 4];
		float* d = &out.px[(size_t)y * out.w * 4];
		for (int x = 0; x < out.w; ++x)
		{
			const int x0 = ix[x] * 4, x1 = std::min(ix[x] + 1, Q.w - 1) * 4;
			for (int c = 0; c < 4; ++c)
			{
				const float top = (1 - fx[x]) * r0[x0 + c] + fx[x] * r0[x1 + c];
				const float bot = (1 - fx[x]) * r1[x0 + c] + fx[x] * r1[x1 + c];
				d[x * 4 + c] = (1 - fy[y]) * top + fy[y] * bot;
			}
		}
	}
	return out;
}

// Centre-aligned resampling by K along both axes: output j reads source a0[j], a1[j] = clamp(floor(t)), clamp(floor(t) + 1) with
// weight f[j] on a1, t = (j + 0.5) / K - 0.5.
struct Axis
{
	std::vector<int> a0, a1;
	std::vector<float> f;
	Axis(int n, int K) : a0((size_t)n * K), a1((size_t)n * K), f((size_t)n * K)
	{
		for (int j = 0; j < n * K; ++j)
		{
			const int t = SrcFloor(j, K);
			a0[j] = Clamp(t, 0, n - 1);
			a1[j] = Clamp(t + 1, 0, n - 1);
			f[j] = SrcFrac(j, K);
		}
	}
};

// tmp (h rows of W = w * K pixels) = r upsampled horizontally.
void LinUpRows(const float* r, int w, int h, const Axis& ax, float* tmp)
{
	const int W = (int)ax.f.size();
	for (int y = 0; y < h; ++y)
	{
		const float* s = r + (size_t)y * w * 4;
		float* d = tmp + (size_t)y * W * 4;
		for (int X = 0; X < W; ++X)
		{
			const float f = ax.f[X];
			const float* p = s + ax.a0[X] * 4;
			const float* q = s + ax.a1[X] * 4;
			for (int c = 0; c < 4; ++c) d[X * 4 + c] = (1 - f) * p[c] + f * q[c];
		}
	}
}

// floor(a / b) for b > 0
inline long long FloorDiv(long long a, long long b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

// The exact finish of Constrain: each K x K block of X (W wide), per channel, moved to the nearest values whose mean is P's pixel
// while staying in [lo, hi]: x_j = clamp(x_j + lambda, lo_j, hi_j), lambda solved exactly (the sum is piecewise linear and
// non-decreasing in lambda). Blocks already within 1e-4 are left. The back-projection alone can stall for K = 3 where hard edges
// meet: neighbouring blocks' corrections pull against each other through the shared bilinear weights.
void ProjectBlocks(float* X, const float* lo, const float* hi, const float* P, int w, int h, int K)
{
	const int W = w * K, n = K * K;
	double xv[9], lv[9], hv[9], bp[18];
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			for (int c = 0; c < 4; ++c)
			{
				double sum = 0;
				for (int j = 0; j < n; ++j)
				{
					const size_t o = ((size_t)(y * K + j / K) * W + x * K + j % K) * 4 + c;
					xv[j] = X[o];
					lv[j] = lo[o];
					hv[j] = hi[o];
					sum += xv[j];
				}
				const double target = (double)P[((size_t)y * w + x) * 4 + c] * n;
				if (fabs(sum - target) <= 1e-4 * n) continue;
				for (int j = 0; j < n; ++j)
				{
					bp[2 * j] = lv[j] - xv[j];
					bp[2 * j + 1] = hv[j] - xv[j];
				}
				std::sort(bp, bp + 2 * n);
				auto total = [&](double lam) {
					double s = 0;
					for (int j = 0; j < n; ++j) s += std::min(std::max(xv[j] + lam, lv[j]), hv[j]);
					return s;
				};
				double lam = bp[2 * n - 1], prevB = bp[0], prevS = total(bp[0]);
				if (prevS >= target)
					lam = bp[0];
				else
					for (int k = 1; k < 2 * n; ++k)
					{
						const double s = total(bp[k]);
						if (s >= target)
						{
							lam = s > prevS ? prevB + (target - prevS) * (bp[k] - prevB) / (s - prevS) : bp[k];
							break;
						}
						prevB = bp[k];
						prevS = s;
					}
				for (int j = 0; j < n; ++j)
				{
					const size_t o = ((size_t)(y * K + j / K) * W + x * K + j % K) * 4 + c;
					X[o] = (float)std::min(std::max(xv[j] + lam, lv[j]), hv[j]);
				}
			}
}
}  // namespace

void Premultiply(Rgba& img)
{
	for (size_t i = 0; i + 3 < img.px.size(); i += 4)
	{
		const float a = img.px[i + 3] / 255.0f;
		img.px[i] *= a;
		img.px[i + 1] *= a;
		img.px[i + 2] *= a;
	}
}

void Unpremultiply(Rgba& img, const std::vector<Cell>& cellsIn)
{
	const int w = img.w, h = img.h;
	if (img.px.size() != (size_t)(w > 0 ? w : 0) * (h > 0 ? h : 0) * 4) throw std::invalid_argument("Unpremultiply: bad image");
	if (w <= 0 || h <= 0) return;
	// every visible pixel is divided (its straight colour does not depend on the cell); the rest is filled per cell from them
	std::vector<unsigned char> vis((size_t)w * h);
	for (size_t i = 0; i < vis.size(); ++i)
	{
		float* p = &img.px[i * 4];
		vis[i] = p[3] > 0.5f;
		if (vis[i])
			for (int c = 0; c < 3; ++c) p[c] = std::min(std::max(p[c] * 255.0f / p[3], 0.0f), 255.0f);
	}
	std::vector<Cell> cells = cellsIn;
	if (cells.empty()) cells.push_back(Cell{0, 0, w, h});
	std::vector<int> nrow, stack, start;
	for (size_t k = 0; k < cells.size(); ++k)
	{
		const int x0 = std::max(cells[k].x, 0), y0 = std::max(cells[k].y, 0);
		const int x1 = std::min(cells[k].x + cells[k].w, w), y1 = std::min(cells[k].y + cells[k].h, h);
		if (x1 <= x0 || y1 <= y0) continue;
		const int cw = x1 - x0, ch = y1 - y0;
		auto visible = [&](int lx, int ly) { return vis[(size_t)(y0 + ly) * w + x0 + lx] != 0; };
		// columns: the nearest visible row of each pixel's own column (ties: the upper one), -1 when the column has none
		nrow.assign((size_t)cw * ch, -1);
		bool any = false;
		for (int lx = 0; lx < cw; ++lx)
		{
			int last = -1;
			for (int ly = 0; ly < ch; ++ly)
			{
				if (visible(lx, ly)) last = ly;
				nrow[(size_t)ly * cw + lx] = last;
			}
			if (last >= 0) any = true;
			last = -1;
			for (int ly = ch - 1; ly >= 0; --ly)
			{
				if (visible(lx, ly)) last = ly;
				int& n = nrow[(size_t)ly * cw + lx];
				if (last >= 0 && (n < 0 || last - ly < ly - n)) n = last;
			}
		}
		if (!any) continue;  // no visible pixel in this cell: left as it is
		// rows: the lower envelope of the columns' parabolas (x - x')^2 + dy(x')^2 over whole columns x, with the tie order (row, column)
		stack.resize((size_t)cw);
		start.resize((size_t)cw);
		for (int ly = 0; ly < ch; ++ly)
		{
			const int* nr = &nrow[(size_t)ly * cw];
			int top = -1;
			for (int q = 0; q < cw; ++q)
			{
				if (nr[q] < 0) continue;
				const long long fq = (long long)(ly - nr[q]) * (ly - nr[q]);
				long long s = 0;
				while (top >= 0)
				{
					// v = stack[top] (column v < q) wins at x while 2x(q - v) < C, and at equality when its key (row, column) is less
					const int v = stack[top];
					const long long fv = (long long)(ly - nr[v]) * (ly - nr[v]);
					const long long C = (fq + (long long)q * q) - (fv + (long long)v * v), D = 2LL * (q - v);
					long long b = FloorDiv(C, D);
					if (b * D == C && nr[v] > nr[q]) --b;
					s = b + 1;  // the first x where q wins over v
					if (s <= start[top])
						--top;
					else
						break;
				}
				++top;
				stack[top] = q;
				start[top] = top == 0 ? INT_MIN : (int)std::min<long long>(s, INT_MAX);  // s > the previous start here
			}
			int k2 = 0;
			for (int lx = 0; lx < cw; ++lx)
			{
				while (k2 < top && start[k2 + 1] <= lx) ++k2;
				if (visible(lx, ly)) continue;
				const int q = stack[k2];
				const float* src = &img.px[((size_t)(y0 + nr[q]) * w + x0 + q) * 4];
				float* d = &img.px[((size_t)(y0 + ly) * w + x0 + lx) * 4];
				d[0] = src[0];
				d[1] = src[1];
				d[2] = src[2];
			}
		}
	}
}

Rgba Dcci2x(const Rgba& pm)
{
	if (pm.w <= 0 || pm.h <= 0 || pm.px.size() != (size_t)pm.w * pm.h * 4) throw std::invalid_argument("upscale: bad image");
	return UpscaleDirect(pm, 2);
}

Rgba UpscaleK(const Rgba& pm, int K)
{
	RequireK(K);
	if (pm.w <= 0 || pm.h <= 0 || pm.px.size() != (size_t)pm.w * pm.h * 4) throw std::invalid_argument("upscale: bad image");
	if (pm.w <= kTile + 2 * kTileMargin && pm.h <= kTile + 2 * kTileMargin) return UpscaleDirect(pm, K);
	// tiles of kTile source pixels, each upscaled with kTileMargin of real context (the lattice of a whole large image would
	// need about 16 times the image's memory); the context's own padded border never reaches the part kept
	Rgba out = Make(pm.w * K, pm.h * K);
	for (int ty = 0; ty < pm.h; ty += kTile)
		for (int tx = 0; tx < pm.w; tx += kTile)
		{
			const int tw = std::min(kTile, pm.w - tx), th = std::min(kTile, pm.h - ty);
			const int cx = std::max(tx - kTileMargin, 0), cy = std::max(ty - kTileMargin, 0);
			const int cw = std::min(tx + tw + kTileMargin, pm.w) - cx, ch = std::min(ty + th + kTileMargin, pm.h) - cy;
			const Rgba part = UpscaleDirect(CropImg(pm, cx, cy, cw, ch), K);
			for (int y = 0; y < th * K; ++y)
			{
				const float* s = &part.px[((size_t)((ty - cy) * K + y) * part.w + (tx - cx) * K) * 4];
				std::copy(s, s + (size_t)tw * K * 4, &out.px[((size_t)(ty * K + y) * out.w + tx * K) * 4]);
			}
		}
	return out;
}

Rgba BoxDown(const Rgba& img, int K)
{
	if (K < 1 || img.w % K || img.h % K || img.px.size() != (size_t)img.w * img.h * 4)
		throw std::invalid_argument("BoxDown: size is not a multiple of K");
	Rgba r = Make(img.w / K, img.h / K);
	const float inv = 1.0f / (float)(K * K);
	for (int y = 0; y < r.h; ++y)
		for (int x = 0; x < r.w; ++x)
		{
			float sum[4] = {0, 0, 0, 0};
			for (int dy = 0; dy < K; ++dy)
			{
				const float* s = &img.px[((size_t)(y * K + dy) * img.w + x * K) * 4];
				for (int dx = 0; dx < K * 4; ++dx) sum[dx & 3] += s[dx];
			}
			float* d = &r.px[((size_t)y * r.w + x) * 4];
			for (int c = 0; c < 4; ++c) d[c] = sum[c] * inv;
		}
	return r;
}

Rgba LinUp(const Rgba& img, int K)
{
	if (K < 1 || img.w <= 0 || img.h <= 0 || img.px.size() != (size_t)img.w * img.h * 4) throw std::invalid_argument("LinUp: bad image");
	const Axis ax(img.w, K), ay(img.h, K);
	const int W = img.w * K;
	std::vector<float> tmp((size_t)img.h * W * 4);
	LinUpRows(&img.px[0], img.w, img.h, ax, &tmp[0]);
	Rgba out = Make(W, img.h * K);
	for (int Y = 0; Y < out.h; ++Y)
	{
		const float f = ay.f[Y];
		const float* t0 = &tmp[(size_t)ay.a0[Y] * W * 4];
		const float* t1 = &tmp[(size_t)ay.a1[Y] * W * 4];
		float* d = &out.px[(size_t)Y * W * 4];
		for (int i = 0; i < W * 4; ++i) d[i] = (1 - f) * t0[i] + f * t1[i];
	}
	return out;
}

Rgba Constrain(const Rgba& estimate, const Rgba& pmSrc, int K, int rounds, bool exactFinish)
{
	RequireK(K);
	const int w = pmSrc.w, h = pmSrc.h, W = w * K, H = h * K;
	if (w <= 0 || h <= 0 || pmSrc.px.size() != (size_t)w * h * 4 || estimate.w != W || estimate.h != H ||
	    estimate.px.size() != (size_t)W * H * 4)
		throw std::invalid_argument("Constrain: the estimate is not K times the source");
	const Axis ax(w, K), ay(h, K);
	// each output pixel's range: its 2x2 source neighbourhood
	std::vector<float> lo((size_t)W * H * 4), hi((size_t)W * H * 4);
	for (int Y = 0; Y < H; ++Y)
		for (int X = 0; X < W; ++X)
		{
			const float* s[4] = {&pmSrc.px[((size_t)ay.a0[Y] * w + ax.a0[X]) * 4], &pmSrc.px[((size_t)ay.a0[Y] * w + ax.a1[X]) * 4],
			                     &pmSrc.px[((size_t)ay.a1[Y] * w + ax.a0[X]) * 4], &pmSrc.px[((size_t)ay.a1[Y] * w + ax.a1[X]) * 4]};
			const size_t o = ((size_t)Y * W + X) * 4;
			for (int c = 0; c < 4; ++c)
			{
				lo[o + c] = std::min(std::min(s[0][c], s[1][c]), std::min(s[2][c], s[3][c]));
				hi[o + c] = std::max(std::max(s[0][c], s[1][c]), std::max(s[2][c], s[3][c]));
			}
		}
	Rgba X = estimate;
	for (size_t i = 0; i < X.px.size(); ++i) X.px[i] = std::min(std::max(X.px[i], lo[i]), hi[i]);
	std::vector<float> R((size_t)w * h * 4), tmp((size_t)h * W * 4);
	const float inv = 1.0f / (float)(K * K);
	for (int round = 0; round < rounds; ++round)
	{
		// R = P - BoxDown(X)
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x)
			{
				float sum[4] = {0, 0, 0, 0};
				for (int dy = 0; dy < K; ++dy)
				{
					const float* s = &X.px[((size_t)(y * K + dy) * W + x * K) * 4];
					for (int dx = 0; dx < K * 4; ++dx) sum[dx & 3] += s[dx];
				}
				const size_t o = ((size_t)y * w + x) * 4;
				for (int c = 0; c < 4; ++c) R[o + c] = pmSrc.px[o + c] - sum[c] * inv;
			}
		// X = clamp(X + LinUp(R), lo, hi)
		LinUpRows(&R[0], w, h, ax, &tmp[0]);
		for (int Y = 0; Y < H; ++Y)
		{
			const float f = ay.f[Y];
			const float* t0 = &tmp[(size_t)ay.a0[Y] * W * 4];
			const float* t1 = &tmp[(size_t)ay.a1[Y] * W * 4];
			const size_t o = (size_t)Y * W * 4;
			float* d = &X.px[o];
			for (int i = 0; i < W * 4; ++i)
				d[i] = std::min(std::max(d[i] + (1 - f) * t0[i] + f * t1[i], lo[o + i]), hi[o + i]);
		}
	}
	if (exactFinish) ProjectBlocks(&X.px[0], &lo[0], &hi[0], &pmSrc.px[0], w, h, K);
	return X;
}

Rgba UpscaleCells(const Rgba& straight, const std::vector<Cell>& cellsIn, int K)
{
	RequireK(K);
	const int w = straight.w, h = straight.h;
	if (w <= 0 || h <= 0 || straight.px.size() != (size_t)w * h * 4) throw std::invalid_argument("UpscaleCells: bad image");
	Rgba pm = straight;
	Premultiply(pm);
	// pixels outside every cell: nearest-replicated
	Rgba out = Make(w * K, h * K);
	for (int Y = 0; Y < out.h; ++Y)
		for (int X = 0; X < out.w; ++X)
			std::copy(&pm.px[((size_t)(Y / K) * w + X / K) * 4], &pm.px[((size_t)(Y / K) * w + X / K) * 4] + 4,
			          &out.px[((size_t)Y * out.w + X) * 4]);
	std::vector<Cell> cells = cellsIn;
	if (cells.empty()) cells.push_back(Cell{0, 0, w, h});
	for (size_t k = 0; k < cells.size(); ++k)
	{
		const int x0 = std::max(cells[k].x, 0), y0 = std::max(cells[k].y, 0);
		const int x1 = std::min(cells[k].x + cells[k].w, w), y1 = std::min(cells[k].y + cells[k].h, h);
		if (x1 <= x0 || y1 <= y0) continue;
		const Rgba sub = CropImg(pm, x0, y0, x1 - x0, y1 - y0);
		const Rgba up = Constrain(UpscaleK(sub, K), sub, K);
		for (int y = 0; y < up.h; ++y)
			std::copy(&up.px[(size_t)y * up.w * 4], &up.px[(size_t)(y + 1) * up.w * 4], &out.px[((size_t)(y0 * K + y) * out.w + x0 * K) * 4]);
	}
	return out;
}
}  // namespace Vp64UiArt
