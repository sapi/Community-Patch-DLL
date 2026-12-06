// imageops.cpp - the image operations of vp64fonts: cubic B-spline zoom, Gaussian, Euclidean distance, bilinear sampling,
// box down-sampling, sub-pixel shift. They match the scipy.ndimage calls of the spike (see vp64_fonts.h).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>
#include <algorithm>

namespace Vp64Fonts
{
namespace
{
const int kPad = 12;  // scipy pads 12 zeros before prefiltering for 'grid-constant'

// In-place cubic B-spline prefilter of a line c[0..n) with mirror (whole-sample symmetric) boundaries.
void PrefilterLine(double* c, int n)
{
	if (n < 2) return;
	const double z = sqrt(3.0) - 2.0;
	for (int i = 0; i < n; ++i) c[i] *= 6.0;  // gain (1 - z)(1 - 1/z)
	// causal initial value: exact mirror sum
	double zn = pow(z, n - 1), zi = z, sum = c[0] + zn * c[n - 1];
	for (int i = 1; i < n - 1; ++i)
	{
		sum += (zi + pow(z, 2 * n - 2 - i)) * c[i];
		zi *= z;
	}
	c[0] = sum / (1.0 - zn * zn);
	for (int i = 1; i < n; ++i) c[i] += z * c[i - 1];
	c[n - 1] = z / (z * z - 1.0) * (c[n - 1] + z * c[n - 2]);
	for (int i = n - 2; i >= 0; --i) c[i] = z * (c[i + 1] - c[i]);
}

// The four cubic B-spline taps of padded coordinate x: first index and weights.
void Taps(double x, int& first, double w[4])
{
	double f = floor(x);
	double t = x - f;
	first = (int)f - 1;
	double t2 = t * t, t3 = t2 * t;
	w[0] = (1.0 - t) * (1.0 - t) * (1.0 - t) / 6.0;
	w[1] = (3.0 * t3 - 6.0 * t2 + 4.0) / 6.0;
	w[2] = (-3.0 * t3 + 3.0 * t2 + 3.0 * t + 1.0) / 6.0;
	w[3] = t3 / 6.0;
}
}  // namespace

Image ZoomCubic(const Image& src, int U)
{
	if (U < 1 || src.w <= 0 || src.h <= 0) return Image();
	const int pw = src.w + 2 * kPad, ph = src.h + 2 * kPad;
	std::vector<double> c((size_t)pw * (size_t)ph, 0.0);
	for (int y = 0; y < src.h; ++y)
		for (int x = 0; x < src.w; ++x) c[(size_t)(y + kPad) * pw + (size_t)(x + kPad)] = src.at(x, y);
	for (int y = 0; y < ph; ++y) PrefilterLine(&c[(size_t)y * pw], pw);
	std::vector<double> col((size_t)ph);
	for (int x = 0; x < pw; ++x)
	{
		for (int y = 0; y < ph; ++y) col[(size_t)y] = c[(size_t)y * pw + (size_t)x];
		PrefilterLine(&col[0], ph);
		for (int y = 0; y < ph; ++y) c[(size_t)y * pw + (size_t)x] = col[(size_t)y];
	}
	const int ow = src.w * U, oh = src.h * U;
	// Taps per output column / row (coefficients outside the padded array are 0, as scipy's grid-constant).
	std::vector<int> fx((size_t)ow), fy((size_t)oh);
	std::vector<double> wx((size_t)ow * 4), wy((size_t)oh * 4);
	for (int i = 0; i < ow; ++i) Taps((i + 0.5) / U - 0.5 + kPad, fx[(size_t)i], &wx[(size_t)i * 4]);
	for (int i = 0; i < oh; ++i) Taps((i + 0.5) / U - 0.5 + kPad, fy[(size_t)i], &wy[(size_t)i * 4]);
	// Pass 1: along x for every padded row -> tmp[ph][ow]; pass 2: along y.
	std::vector<double> tmp((size_t)ph * (size_t)ow);
	for (int y = 0; y < ph; ++y)
	{
		const double* row = &c[(size_t)y * pw];
		for (int i = 0; i < ow; ++i)
		{
			double s = 0;
			for (int k = 0; k < 4; ++k)
			{
				int xx = fx[(size_t)i] + k;
				if (xx >= 0 && xx < pw) s += wx[(size_t)i * 4 + (size_t)k] * row[xx];
			}
			tmp[(size_t)y * ow + (size_t)i] = s;
		}
	}
	Image out(ow, oh);
	for (int j = 0; j < oh; ++j)
		for (int i = 0; i < ow; ++i)
		{
			double s = 0;
			for (int k = 0; k < 4; ++k)
			{
				int yy = fy[(size_t)j] + k;
				if (yy >= 0 && yy < ph) s += wy[(size_t)j * 4 + (size_t)k] * tmp[(size_t)yy * ow + (size_t)i];
			}
			out.at(i, j) = (float)s;
		}
	return out;
}

void Gaussian(Image& img, double sigma, Edge edge)
{
	if (img.w <= 0 || img.h <= 0 || !(sigma > 0)) return;
	const int r = (int)(4.0 * sigma + 0.5);
	std::vector<double> k((size_t)(2 * r + 1));
	double sum = 0;
	for (int i = -r; i <= r; ++i) sum += (k[(size_t)(i + r)] = exp(-0.5 * (double)i * i / (sigma * sigma)));
	for (size_t i = 0; i < k.size(); ++i) k[i] /= sum;
	const int w = img.w, h = img.h;
	const int n = std::max(w, h);
	std::vector<double> line((size_t)n), res((size_t)n);
	for (int pass = 0; pass < 2; ++pass)
	{
		const int len = pass == 0 ? w : h, lines = pass == 0 ? h : w;
		for (int l = 0; l < lines; ++l)
		{
			for (int i = 0; i < len; ++i) line[(size_t)i] = pass == 0 ? img.at(i, l) : img.at(l, i);
			for (int i = 0; i < len; ++i)
			{
				double s = 0;
				if (edge == Edge::Reflect)
				{
					const int period = 2 * len;  // half-sample symmetric: d c b a | a b c d | d c b a
					for (int j = -r; j <= r; ++j)
					{
						int m = ((i + j) % period + period) % period;
						if (m >= len) m = period - 1 - m;
						s += k[(size_t)(j + r)] * line[(size_t)m];
					}
				}
				else
				{
					int a = std::max(-r, -i), b = std::min(r, len - 1 - i);
					for (int j = a; j <= b; ++j) s += k[(size_t)(j + r)] * line[(size_t)(i + j)];
				}
				res[(size_t)i] = s;
			}
			for (int i = 0; i < len; ++i)
			{
				if (pass == 0)
					img.at(i, l) = (float)res[(size_t)i];
				else
					img.at(l, i) = (float)res[(size_t)i];
			}
		}
	}
}

namespace
{
// Felzenszwalb-Huttenlocher squared distance transform of f[0..n) in place; v, z are scratch (n and n + 1 entries).
void Dt1(double* f, int n, int* v, double* z, double* d)
{
	int k = 0;
	v[0] = 0;
	z[0] = -1e30;
	z[1] = 1e30;
	for (int q = 1; q < n; ++q)
	{
		double s;
		for (;;)  // z[0] is -1e30, so k never goes below 0
		{
			int p = v[k];
			s = ((f[q] + (double)q * q) - (f[p] + (double)p * p)) / (2.0 * q - 2.0 * p);
			if (s <= z[k])
				--k;
			else
				break;
		}
		++k;
		v[k] = q;
		z[k] = s;
		z[k + 1] = 1e30;
	}
	k = 0;
	for (int q = 0; q < n; ++q)
	{
		while (z[k + 1] < q) ++k;
		d[q] = (double)(q - v[k]) * (q - v[k]) + f[v[k]];
	}
	for (int q = 0; q < n; ++q) f[q] = d[q];
}
}  // namespace

std::vector<float> DistanceToInk(const std::vector<uint8_t>& ink, int w, int h)
{
	std::vector<float> out((size_t)std::max(w, 0) * (size_t)std::max(h, 0), 1e9f);
	if (w <= 0 || h <= 0 || ink.size() < out.size()) return out;
	bool any = false;
	for (size_t i = 0; i < out.size(); ++i) any = any || ink[i] != 0;
	if (!any) return out;
	const double kInf = 1e20;
	std::vector<double> g(out.size());
	for (size_t i = 0; i < g.size(); ++i) g[i] = ink[i] ? 0.0 : kInf;
	const int n = std::max(w, h);
	std::vector<int> v((size_t)n);
	std::vector<double> z((size_t)n + 1), d((size_t)n), line((size_t)n);
	for (int x = 0; x < w; ++x)
	{
		for (int y = 0; y < h; ++y) line[(size_t)y] = g[(size_t)y * w + (size_t)x];
		Dt1(&line[0], h, &v[0], &z[0], &d[0]);
		for (int y = 0; y < h; ++y) g[(size_t)y * w + (size_t)x] = line[(size_t)y];
	}
	for (int y = 0; y < h; ++y) Dt1(&g[(size_t)y * w], w, &v[0], &z[0], &d[0]);
	for (size_t i = 0; i < out.size(); ++i) out[i] = (float)sqrt(g[i]);
	return out;
}

float SampleBilinear(const Image& img, double x, double y)
{
	// scipy map_coordinates(order=1, mode='constant'): 0 outside [0, n-1], inside only real pixels are interpolated.
	if (img.w <= 0 || img.h <= 0 || !(x >= 0) || !(y >= 0) || x > img.w - 1 || y > img.h - 1) return 0.0f;
	int x0 = (int)floor(x), y0 = (int)floor(y);
	int x1 = std::min(x0 + 1, img.w - 1), y1 = std::min(y0 + 1, img.h - 1);
	double tx = x - x0, ty = y - y0;
	double top = img.at(x0, y0) * (1 - tx) + img.at(x1, y0) * tx;
	double bot = img.at(x0, y1) * (1 - tx) + img.at(x1, y1) * tx;
	return (float)(top * (1 - ty) + bot * ty);
}

Image BoxDown(const Image& img, int k)
{
	if (k < 1) return Image();
	Image out(img.w / k, img.h / k);
	const double inv = 1.0 / ((double)k * k);
	for (int y = 0; y < out.h; ++y)
		for (int x = 0; x < out.w; ++x)
		{
			double s = 0;
			for (int j = 0; j < k; ++j)
				for (int i = 0; i < k; ++i) s += img.at(x * k + i, y * k + j);
			out.at(x, y) = (float)(s * inv);
		}
	return out;
}

Image ShiftBilinear(const Image& img, double dx, double dy)
{
	Image out(img.w, img.h);
	for (int y = 0; y < img.h; ++y)
		for (int x = 0; x < img.w; ++x)
		{
			// scipy shift(order=1, mode='constant'): a source point outside [0, n-1] is 0, inside it interpolates real pixels only.
			double sx = x - dx, sy = y - dy;
			if (sx < 0 || sy < 0 || sx > img.w - 1 || sy > img.h - 1) continue;
			int x0 = (int)floor(sx), y0 = (int)floor(sy);
			int x1 = std::min(x0 + 1, img.w - 1), y1 = std::min(y0 + 1, img.h - 1);
			double tx = sx - x0, ty = sy - y0;
			double top = img.at(x0, y0) * (1 - tx) + img.at(x1, y0) * tx;
			double bot = img.at(x0, y1) * (1 - tx) + img.at(x1, y1) * tx;
			out.at(x, y) = (float)(top * (1 - ty) + bot * ty);
		}
	return out;
}
}  // namespace Vp64Fonts
