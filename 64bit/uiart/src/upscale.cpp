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

// The 1/4-px lattice of pm edge-padded by kPad, uncropped: Q[4i][4j] = padded[i][j] is at L2[4 + 4i][4 + 4j] (kQuarterCrop). Two
// passes; the first lattice is edge-padded by 2 before the second, as in the spike. Each stage frees what it no longer needs
// (DirectPeakBytes counts the same stages).
const int kQuarterCrop = 4;
Rgba QuarterLattice(const Rgba& pm)
{
	Rgba L1;
	{
		const Rgba padded = PadEdge(pm, kPad);
		L1 = DcciLattice(padded);
	}
	const Rgba L1p = PadEdge(L1, 2);
	L1 = Rgba();
	return DcciLattice(L1p);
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
	const Rgba L2 = QuarterLattice(pm);
	const int cr = kQuarterCrop, qw = L2.w - 2 * cr, qh = L2.h - 2 * cr;  // the cropped lattice, read in place
	Rgba out = Make(pm.w * K, pm.h * K);
	std::vector<int> ix, iy;
	std::vector<float> fx, fy;
	LatticeAxis(pm.w, K, ix, fx);
	LatticeAxis(pm.h, K, iy, fy);
	for (int y = 0; y < out.h; ++y)
	{
		const float* r0 = &L2.px[((size_t)(cr + iy[y]) * L2.w + cr) * 4];
		const float* r1 = &L2.px[((size_t)(cr + std::min(iy[y] + 1, qh - 1)) * L2.w + cr) * 4];
		float* d = &out.px[(size_t)y * out.w * 4];
		for (int x = 0; x < out.w; ++x)
		{
			const int x0 = ix[x] * 4, x1 = std::min(ix[x] + 1, qw - 1) * 4;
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
// weight f[j] on a1, t = (j + 0.5) / K - 0.5. p[j] = floor(t) + 1 (0..n) numbers the pair (a0, a1): the neighbourhood ranges are
// kept per pair, (w + 1) x (h + 1), instead of per output pixel.
struct Axis
{
	std::vector<int> a0, a1, p;
	std::vector<float> f;
	Axis(int n, int K) : a0((size_t)n * K), a1((size_t)n * K), p((size_t)n * K), f((size_t)n * K)
	{
		for (int j = 0; j < n * K; ++j)
		{
			const int t = SrcFloor(j, K);
			a0[j] = Clamp(t, 0, n - 1);
			a1[j] = Clamp(t + 1, 0, n - 1);
			p[j] = t + 1;
			f[j] = SrcFrac(j, K);
		}
	}
	static size_t Bytes(int n, int K) { return (size_t)n * K * (3 * sizeof(int) + sizeof(float)); }
};

// One source row s (w pixels) upsampled horizontally into d (W = w * K pixels).
void LinUpRow(const float* s, const Axis& ax, float* d)
{
	const int W = (int)ax.f.size();
	for (int X = 0; X < W; ++X)
	{
		const float f = ax.f[X];
		const float* p = s + ax.a0[X] * 4;
		const float* q = s + ax.a1[X] * 4;
		for (int c = 0; c < 4; ++c) d[X * 4 + c] = (1 - f) * p[c] + f * q[c];
	}
}

// The per-channel min and max of the source pixels of every (row pair, column pair): (w + 1) x (h + 1) x 4 each. Output pixel
// (X, Y) has its range at index (ay.p[Y] * (w + 1) + ax.p[X]) * 4.
void PairRanges(const Rgba& P, std::vector<float>& lo, std::vector<float>& hi)
{
	const int w = P.w, h = P.h;
	lo.assign((size_t)(w + 1) * (h + 1) * 4, 0.0f);
	hi.assign(lo.size(), 0.0f);
	for (int py = 0; py <= h; ++py)
		for (int px = 0; px <= w; ++px)
		{
			const int y0 = Clamp(py - 1, 0, h - 1), y1 = Clamp(py, 0, h - 1), x0 = Clamp(px - 1, 0, w - 1), x1 = Clamp(px, 0, w - 1);
			const float* s[4] = {&P.px[((size_t)y0 * w + x0) * 4], &P.px[((size_t)y0 * w + x1) * 4], &P.px[((size_t)y1 * w + x0) * 4],
			                     &P.px[((size_t)y1 * w + x1) * 4]};
			const size_t o = ((size_t)py * (w + 1) + px) * 4;
			for (int c = 0; c < 4; ++c)
			{
				lo[o + c] = std::min(std::min(s[0][c], s[1][c]), std::min(s[2][c], s[3][c]));
				hi[o + c] = std::max(std::max(s[0][c], s[1][c]), std::max(s[2][c], s[3][c]));
			}
		}
}

// A premultiplied colour's upper bound at a pixel whose alpha is a: the neighbourhood's hi, but never above a (never below lo, which
// is at most the neighbourhood's smallest alpha, since the source has colour <= alpha).
inline float ColourHi(float l, float u, float a)
{
	return std::max(l, std::min(u, a));
}

// floor(a / b) for b > 0
inline long long FloorDiv(long long a, long long b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

// The lambda of one channel of one block: clamp(xv_j + lambda, lv_j, hv_j) sums to target (the sum is piecewise linear and
// non-decreasing in lambda); the largest breakpoint when even that falls short (the block saturates), the smallest when even that
// is over.
double SolveLambda(const double* xv, const double* lv, const double* hv, int n, double target)
{
	double bp[18];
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
	return lam;
}

// The exact finish of Constrain: each K x K block of X (W wide) moved to the nearest values whose mean is P's pixel while staying
// in [lo, hi], per channel: x_j = clamp(x_j + lambda, lo_j, hi_j), lambda solved exactly. Blocks already within 1e-4 (and in range)
// are left. The back-projection alone can stall for K = 3 where hard edges meet: neighbouring blocks' corrections pull against each
// other through the shared bilinear weights. Alpha is solved first; each colour's upper bound is then min(hi, alpha) per pixel.
// Where alpha's projection leaves too little room for a colour's mean (alpha gathered in a few pixels), the block's alpha and its
// colours' starting values move toward the replicated source pixel (which meets every constraint) by the smallest fraction t
// (bisection) that gives every colour room, and the colours are solved again.
void ProjectBlocks(float* X, const std::vector<float>& lo, const std::vector<float>& hi, const Axis& ax, const Axis& ay,
                   const float* P, int w, int h, int K)
{
	const int W = w * K, n = K * K;
	double xv[4][9], lv[4][9], uv[4][9], hv[9], out[4][9];
	size_t at[9];
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
		{
			double target[4];
			for (int j = 0; j < n; ++j)
			{
				const int Y = y * K + j / K, Xc = x * K + j % K;
				const size_t r = ((size_t)ay.p[Y] * (w + 1) + ax.p[Xc]) * 4;
				at[j] = ((size_t)Y * W + Xc) * 4;
				for (int c = 0; c < 4; ++c)
				{
					xv[c][j] = out[c][j] = X[at[j] + c];
					lv[c][j] = lo[r + c];
					uv[c][j] = hi[r + c];
				}
			}
			for (int c = 0; c < 4; ++c) target[c] = (double)P[((size_t)y * w + x) * 4 + c] * n;
			// alpha
			{
				double sum = 0;
				for (int j = 0; j < n; ++j) sum += xv[3][j];
				if (fabs(sum - target[3]) > 1e-4 * n)
				{
					const double lam = SolveLambda(xv[3], lv[3], uv[3], n, target[3]);
					for (int j = 0; j < n; ++j) out[3][j] = std::min(std::max(xv[3][j] + lam, lv[3][j]), uv[3][j]);
				}
			}
			// the colours against it; room: the largest sum each can reach under alpha
			auto room = [&](const double* a, int c) {
				double s = 0;
				for (int j = 0; j < n; ++j) s += ColourHi((float)lv[c][j], (float)uv[c][j], (float)a[j]);
				return s;
			};
			bool short_ = false;
			for (int c = 0; c < 3; ++c) short_ = short_ || room(out[3], c) < target[c] - 1e-4 * n;
			double start[3][9];
			for (int c = 0; c < 3; ++c)
				for (int j = 0; j < n; ++j) start[c][j] = xv[c][j];
			if (short_)
			{
				double alo = 0, ahi = 1, a[9];
				for (int it = 0; it < 40; ++it)
				{
					const double t = 0.5 * (alo + ahi);
					for (int j = 0; j < n; ++j) a[j] = (1 - t) * out[3][j] + t * target[3] / n;
					bool ok = true;
					for (int c = 0; c < 3; ++c) ok = ok && room(a, c) >= target[c] - 1e-4 * n;
					(ok ? ahi : alo) = t;
				}
				for (int j = 0; j < n; ++j)
				{
					out[3][j] = (1 - ahi) * out[3][j] + ahi * target[3] / n;
					for (int c = 0; c < 3; ++c) start[c][j] = (1 - ahi) * xv[c][j] + ahi * target[c] / n;
				}
			}
			for (int c = 0; c < 3; ++c)
			{
				double sum = 0;
				bool inside = !short_;
				for (int j = 0; j < n; ++j)
				{
					hv[j] = ColourHi((float)lv[c][j], (float)uv[c][j], (float)out[3][j]);
					inside = inside && start[c][j] <= hv[j];
					sum += start[c][j];
				}
				if (inside && fabs(sum - target[c]) <= 1e-4 * n) continue;
				const double lam = SolveLambda(start[c], lv[c], hv, n, target[c]);
				for (int j = 0; j < n; ++j) out[c][j] = std::min(std::max(start[c][j] + lam, lv[c][j]), hv[j]);
			}
			for (int j = 0; j < n; ++j)
				for (int c = 0; c < 4; ++c) X[at[j] + c] = (float)out[c][j];
		}
}

size_t ImgBytes(int w, int h)
{
	return (size_t)w * h * 4 * sizeof(float);
}

// UpscaleDirect's peak (its own output included): padded + L1 + guide, L1 + L1 padded, L1 padded + L2 + guide, L2 + the output and
// its lattice tables.
size_t DirectPeakBytes(int w, int h, int K)
{
	const int pw = w + 2 * kPad, ph = h + 2 * kPad, l1w = 2 * pw - 1, l1h = 2 * ph - 1, qw = l1w + 4, qh = l1h + 4;
	const int l2w = 2 * qw - 1, l2h = 2 * qh - 1;
	const size_t a = ImgBytes(pw, ph) + ImgBytes(l1w, l1h) + (size_t)l1w * l1h * sizeof(float);
	const size_t b = ImgBytes(l1w, l1h) + ImgBytes(qw, qh);
	const size_t c = ImgBytes(qw, qh) + ImgBytes(l2w, l2h) + (size_t)l2w * l2h * sizeof(float);
	const size_t d = ImgBytes(l2w, l2h) + ImgBytes(w * K, h * K) + (size_t)(w + h) * K * (sizeof(int) + sizeof(float));
	return std::max(std::max(a, b), std::max(c, d));
}

bool Tiled(int w, int h)
{
	return w > kTile + 2 * kTileMargin || h > kTile + 2 * kTileMargin;
}

// fn(tx, ty, tw, th, cx, cy, cw, ch) for each tile (tx, ty, tw, th) and its context (cx, cy, cw, ch).
template <class Fn>
void ForEachTile(int w, int h, Fn fn)
{
	for (int ty = 0; ty < h; ty += kTile)
		for (int tx = 0; tx < w; tx += kTile)
		{
			const int tw = std::min(kTile, w - tx), th = std::min(kTile, h - ty);
			const int cx = std::max(tx - kTileMargin, 0), cy = std::max(ty - kTileMargin, 0);
			fn(tx, ty, tw, th, cx, cy, std::min(tx + tw + kTileMargin, w) - cx, std::min(ty + th + kTileMargin, h) - cy);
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
	if (!Tiled(pm.w, pm.h)) return UpscaleDirect(pm, K);
	// tiles of kTile source pixels, each upscaled with kTileMargin of real context (the lattice of a whole large image would
	// need about 16 times the image's memory); the context's own padded border never reaches the part kept
	Rgba out = Make(pm.w * K, pm.h * K);
	ForEachTile(pm.w, pm.h, [&](int tx, int ty, int tw, int th, int cx, int cy, int cw, int ch) {
		const Rgba part = UpscaleDirect(CropImg(pm, cx, cy, cw, ch), K);
		for (int y = 0; y < th * K; ++y)
		{
			const float* s = &part.px[((size_t)((ty - cy) * K + y) * part.w + (tx - cx) * K) * 4];
			std::copy(s, s + (size_t)tw * K * 4, &out.px[((size_t)(ty * K + y) * out.w + tx * K) * 4]);
		}
	});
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
	for (int y = 0; y < img.h; ++y) LinUpRow(&img.px[(size_t)y * img.w * 4], ax, &tmp[(size_t)y * W * 4]);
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

Rgba Constrain(Rgba X, const Rgba& pmSrc, int K, int rounds, bool exactFinish)
{
	RequireK(K);
	const int w = pmSrc.w, h = pmSrc.h, W = w * K, H = h * K;
	if (w <= 0 || h <= 0 || pmSrc.px.size() != (size_t)w * h * 4 || X.w != W || X.h != H || X.px.size() != (size_t)W * H * 4)
		throw std::invalid_argument("Constrain: the estimate is not K times the source");
	const Axis ax(w, K), ay(h, K);
	// each output pixel's range is that of its 2x2 source neighbourhood, kept per (row pair, column pair)
	std::vector<float> lo, hi;
	PairRanges(pmSrc, lo, hi);
	const size_t rw = (size_t)(w + 1) * 4;
	for (int Y = 0; Y < H; ++Y)
	{
		float* d = &X.px[(size_t)Y * W * 4];
		const float* l = &lo[ay.p[Y] * rw];
		const float* u = &hi[ay.p[Y] * rw];
		for (int Xc = 0; Xc < W; ++Xc)
		{
			const size_t r = (size_t)ax.p[Xc] * 4;
			float* q = &d[Xc * 4];
			q[3] = std::min(std::max(q[3], l[r + 3]), u[r + 3]);
			for (int c = 0; c < 3; ++c) q[c] = std::min(std::max(q[c], l[r + c]), ColourHi(l[r + c], u[r + c], q[3]));
		}
	}
	// the residual at source size, and two of its rows upsampled horizontally (rows move monotonically with Y)
	std::vector<float> R((size_t)w * h * 4), rows((size_t)2 * W * 4);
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
		int rowOf[2] = {-1, -1};
		auto row = [&](int r) {
			float* d = &rows[(size_t)(r & 1) * W * 4];
			if (rowOf[r & 1] != r)
			{
				LinUpRow(&R[(size_t)r * w * 4], ax, d);
				rowOf[r & 1] = r;
			}
			return d;
		};
		for (int Y = 0; Y < H; ++Y)
		{
			const float f = ay.f[Y];
			const float* t0 = row(ay.a0[Y]);
			const float* t1 = row(ay.a1[Y]);
			float* d = &X.px[(size_t)Y * W * 4];
			const float* l = &lo[ay.p[Y] * rw];
			const float* u = &hi[ay.p[Y] * rw];
			for (int Xc = 0; Xc < W; ++Xc)
			{
				const int i = Xc * 4;
				const size_t r = (size_t)ax.p[Xc] * 4;
				d[i + 3] = std::min(std::max(d[i + 3] + (1 - f) * t0[i + 3] + f * t1[i + 3], l[r + 3]), u[r + 3]);
				for (int c = 0; c < 3; ++c)
					d[i + c] = std::min(std::max(d[i + c] + (1 - f) * t0[i + c] + f * t1[i + c], l[r + c]), ColourHi(l[r + c], u[r + c], d[i + 3]));
			}
		}
	}
	if (exactFinish) ProjectBlocks(&X.px[0], lo, hi, ax, ay, &pmSrc.px[0], w, h, K);
	return X;
}

Rgba UpscaleCells(const Rgba& straight, const std::vector<Cell>& cellsIn, int K)
{
	RequireK(K);
	const int w = straight.w, h = straight.h;
	if (w <= 0 || h <= 0 || straight.px.size() != (size_t)w * h * 4) throw std::invalid_argument("UpscaleCells: bad image");
	// pixels outside every cell: nearest-replicated (premultiplied as Premultiply does)
	Rgba out = Make(w * K, h * K);
	for (int Y = 0; Y < out.h; ++Y)
		for (int X = 0; X < out.w; ++X)
		{
			const float* s = &straight.px[((size_t)(Y / K) * w + X / K) * 4];
			float* d = &out.px[((size_t)Y * out.w + X) * 4];
			const float a = s[3] / 255.0f;
			d[0] = s[0] * a;
			d[1] = s[1] * a;
			d[2] = s[2] * a;
			d[3] = s[3];
		}
	std::vector<Cell> cells = cellsIn;
	if (cells.empty()) cells.push_back(Cell{0, 0, w, h});
	for (size_t k = 0; k < cells.size(); ++k)
	{
		const int x0 = std::max(cells[k].x, 0), y0 = std::max(cells[k].y, 0);
		const int x1 = std::min(cells[k].x + cells[k].w, w), y1 = std::min(cells[k].y + cells[k].h, h);
		if (x1 <= x0 || y1 <= y0) continue;
		Rgba sub = CropImg(straight, x0, y0, x1 - x0, y1 - y0);
		Premultiply(sub);
		const Rgba up = Constrain(UpscaleK(sub, K), sub, K);  // the estimate moves into Constrain, which works on it in place
		for (int y = 0; y < up.h; ++y)
			std::copy(&up.px[(size_t)y * up.w * 4], &up.px[(size_t)(y + 1) * up.w * 4], &out.px[((size_t)(y0 * K + y) * out.w + x0 * K) * 4]);
	}
	return out;
}

size_t UpscalePeakBytes(int cw, int ch, int K)
{
	RequireK(K);
	if (cw <= 0 || ch <= 0) return 0;
	const size_t sub = ImgBytes(cw, ch), est = ImgBytes(cw * K, ch * K);
	// the estimate: one lattice, or the whole estimate plus one tile at a time (a tile's crop and its lattice)
	size_t upscale = 0;
	if (!Tiled(cw, ch))
		upscale = DirectPeakBytes(cw, ch, K);
	else
		ForEachTile(cw, ch, [&](int, int, int, int, int, int, int tcw, int tch) {
			upscale = std::max(upscale, est + ImgBytes(tcw, tch) + DirectPeakBytes(tcw, tch, K));
		});
	// Constrain: the estimate worked in place, the pair ranges, the residual, two upsampled rows, the axis tables
	const size_t constrain = est + 2 * ImgBytes(cw + 1, ch + 1) + sub + 2 * ImgBytes(cw * K, 1) + Axis::Bytes(cw, K) + Axis::Bytes(ch, K);
	return sub + std::max(upscale, constrain);
}
}  // namespace Vp64UiArt
