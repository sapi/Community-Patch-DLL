// synth_font.cpp - builds the synthetic font install (see synth_font.h for the shape model). SPDX-License-Identifier: GPL-3.0-or-later
#include "synth_font.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

using namespace Vp64Fonts;

namespace
{
struct Op
{
	char k;  // 'B' box (a,b,c,d = x0,y0,x1,y1), 'R' ring (a,b = centre; c,d = outer radii; e = thickness), 'S' segment (a..d = ends, e = thickness)
	bool cut;
	double a, b, c, d, e;
};
Op B(double x0, double y0, double x1, double y1) { Op o = {'B', false, x0, y0, x1, y1, 0}; return o; }
Op R(double cx, double cy, double rx, double ry, double t) { Op o = {'R', false, cx, cy, rx, ry, t}; return o; }
Op S(double x0, double y0, double x1, double y1, double t) { Op o = {'S', false, x0, y0, x1, y1, t}; return o; }
Op cB(double x0, double y0, double x1, double y1) { Op o = B(x0, y0, x1, y1); o.cut = true; return o; }

struct GlyphDef
{
	double adv;
	std::vector<Op> ops;
};
typedef std::map<int, GlyphDef> Defs;

void Def(Defs& m, char ch, double adv, std::vector<Op> ops)
{
	GlyphDef g;
	g.adv = adv;
	g.ops = ops;
	m[(unsigned char)ch] = g;
}

const double T = 2.4;

const Defs& Table()
{
	static Defs m;
	if (!m.empty()) return m;
	Def(m, ' ', 6, {});
	Def(m, '0', 12.5, {R(6, 8.5, 5.5, 8.5, T)});
	Def(m, '1', 12.5, {B(5, 0, 7.4, 17), B(2.5, 14.6, 5, 17)});
	Def(m, '2', 12.5, {B(1, 14.6, 11, 17), B(8.6, 9, 11, 17), S(10, 10, 1.5, 2.4, T), B(1, 0, 11, 2.4)});
	Def(m, '3', 12.5, {R(6, 12.8, 4.4, 4.2, T), R(6, 4.6, 4.8, 4.6, T), cB(-1, 3.5, 4.2, 13.5)});
	Def(m, '4', 12.5, {B(8, 0, 10.4, 17), S(1, 5.6, 9.2, 15, 2.2), B(0, 3.6, 12, 6)});
	Def(m, '5', 12.5, {B(2, 14.6, 10.5, 17), B(2, 9, 4.4, 17), R(6, 5.2, 5, 5.2, T), cB(-1, 6.5, 3.5, 8.2)});
	Def(m, '6', 12.5, {R(6, 5.2, 5, 5.2, T), S(1.6, 6, 7.8, 15.8, T)});
	Def(m, '7', 12.5, {B(1, 14.6, 11, 17), S(10, 15.5, 4, 0.5, T)});
	Def(m, '8', 12.5, {R(6, 12.8, 4.2, 4.2, T), R(6, 4.6, 5, 4.6, T)});
	Def(m, '9', 12.5, {R(6, 11.8, 5, 5.2, T), R(6, 3.2, 4.4, 4.7, T), cB(1.6, 3.4, 8, 6.4), B(9.6, 3.2, 12, 11.8)});
	Def(m, 'A', 15, {S(1.7, 1.2, 7.5, 15.8, T), S(13.3, 1.2, 7.5, 15.8, T), B(4, 5, 11, 7)});
	Def(m, 'B', 13, {B(1, 0, 3.4, 17), R(5.5, 12.7, 4.3, 4.3, T), R(5.8, 4.5, 4.9, 4.5, T)});
	Def(m, 'C', 14, {R(7, 8.5, 6.5, 8.5, T), cB(8, 5, 15, 12)});
	Def(m, 'D', 15, {R(5.5, 8.5, 7, 8.5, T), cB(0, -1, 4.5, 18), B(1, 0, 3.4, 17)});
	Def(m, 'E', 12, {B(1, 0, 3.4, 17), B(1, 14.6, 10.5, 17), B(1, 7.2, 9, 9.6), B(1, 0, 10.5, 2.4)});
	Def(m, 'F', 11.5, {B(1, 0, 3.4, 17), B(1, 14.6, 10.5, 17), B(1, 7.2, 9, 9.6)});
	Def(m, 'G', 14.5, {R(7, 8.5, 6.5, 8.5, T), cB(8, 9.5, 15, 12.5), B(7, 5.5, 13.5, 7.9)});
	Def(m, 'H', 14, {B(1, 0, 3.4, 17), B(10.2, 0, 12.6, 17), B(1, 7.3, 12.6, 9.7)});
	Def(m, 'I', 5, {B(1, 0, 3.4, 17)});
	Def(m, 'J', 11, {R(5.7, 4, 4.7, 4, T), cB(0, 4, 12, 9), B(8, 3.2, 10.4, 17)});
	Def(m, 'K', 13.5, {B(1, 0, 3.4, 17), S(10.8, 15.6, 3.2, 8.6, T), S(5.6, 9.6, 11.2, 1.2, T)});
	Def(m, 'L', 11, {B(1, 0, 3.4, 17), B(1, 0, 10, 2.4)});
	Def(m, 'M', 17.5, {B(1, 0, 3.4, 17), B(13.6, 0, 16, 17), S(2.8, 15.8, 8.2, 3.5, T), S(13.6, 15.8, 8.2, 3.5, T)});
	Def(m, 'N', 16, {B(1, 0, 3.4, 17), B(11.6, 0, 14, 17), S(2.8, 15.8, 12.8, 1.2, T)});
	Def(m, 'O', 15, {R(7.5, 8.5, 7, 8.5, T)});
	Def(m, 'P', 12.5, {B(1, 0, 3.4, 17), R(5.8, 12.4, 4.6, 4.6, T)});
	Def(m, 'Q', 15.5, {R(7.5, 8.5, 7, 8.5, T), S(9, 5, 13.5, -3.5, T)});
	Def(m, 'R', 13.5, {B(1, 0, 3.4, 17), R(5.8, 12.4, 4.6, 4.6, T), S(5.5, 8, 11, 1.2, T)});
	Def(m, 'S', 12, {R(6.2, 12.8, 4.6, 4.2, T), cB(7, 8.6, 12, 12), R(6.2, 4.5, 5, 4.5, T), cB(0.5, 5, 5, 9)});
	Def(m, 'T', 12, {B(0.5, 14.6, 11.5, 17), B(4.8, 0, 7.2, 17)});
	Def(m, 'U', 14, {R(6.8, 5, 5.8, 5, T), cB(0, 5.01, 14, 18), B(1, 5, 3.4, 17), B(10.2, 5, 12.6, 17)});
	Def(m, 'V', 14, {S(1.6, 15.8, 7, 1.2, T), S(12.4, 15.8, 7, 1.2, T)});
	Def(m, 'W', 18, {S(1.5, 15.8, 5, 1.2, T), S(5, 1.2, 9, 14, T), S(9, 14, 13, 1.2, T), S(13, 1.2, 16.5, 15.8, T)});
	Def(m, 'X', 13, {S(1.8, 15.8, 11.2, 1.2, T), S(11.2, 15.8, 1.8, 1.2, T)});
	Def(m, 'Y', 13, {S(1.8, 15.8, 6.5, 8.5, T), S(11.2, 15.8, 6.5, 8.5, T), B(5.3, 0, 7.7, 8.5)});
	Def(m, 'Z', 12, {B(1, 14.6, 11, 17), B(1, 0, 11, 2.4), S(10, 13.5, 2.5, 3.5, T)});
	Def(m, 'a', 11, {R(5.2, 6, 4.8, 6, 2.2), B(8.2, 0, 10.4, 12)});
	Def(m, 'b', 11.5, {B(1, 0, 3.4, 17), R(6.2, 6, 4.8, 6, 2.2)});
	Def(m, 'c', 10.5, {R(5.5, 6, 5, 6, 2.2), cB(6.5, 3.5, 11, 8.5)});
	Def(m, 'd', 11.5, {R(5.2, 6, 4.8, 6, 2.2), B(8.2, 0, 10.4, 17)});
	Def(m, 'e', 11, {R(5.5, 6, 5, 6, 2.2), cB(6.5, 2.8, 11, 4.9), B(1, 5, 10, 7.2)});
	Def(m, 'f', 7, {B(3.6, 0, 6, 15), B(1.5, 9.6, 9, 12), S(4.8, 15.8, 9, 15.8, T)});
	Def(m, 'g', 11, {R(5.2, 6, 4.8, 6, 2.2), R(5.2, -2.2, 5, 2.8, 2.2), cB(0, -2.2, 12, 1), B(8.2, -3, 10.4, 12)});
	Def(m, 'h', 11.5, {R(6, 6.5, 4.6, 5.5, 2.2), cB(0, 0, 12, 6.5), B(1, 0, 3.4, 17), B(8.4, 0, 10.6, 6.5)});
	Def(m, 'i', 5, {B(1.3, 0, 3.7, 12), R(2.5, 15.2, 1.7, 1.7, 3)});
	Def(m, 'j', 5.5, {B(1.3, -3, 3.7, 12), R(2.5, 15.2, 1.7, 1.7, 3), S(2.5, -3.8, -1.5, -3.8, T)});
	Def(m, 'k', 10.5, {B(1, 0, 3.4, 17), S(9.6, 10.8, 3.2, 5.8, 2.2), S(5.4, 7, 10, 1.2, 2.2)});
	Def(m, 'l', 5, {B(1.3, 0, 3.7, 17)});
	Def(m, 'm', 18, {R(5.9, 7.4, 3.7, 4.6, 2.2), R(12.6, 7.4, 3.7, 4.6, 2.2), cB(0, 0, 20, 7.4), B(1, 0, 3.2, 12),
	                 B(7.7, 0, 9.9, 7.4), B(14.4, 0, 16.5, 7.4)});
	Def(m, 'n', 11.5, {R(6, 7, 4.6, 5, 2.2), cB(0, 0, 12, 7), B(1, 0, 3.4, 12), B(8.4, 0, 10.6, 7)});
	Def(m, 'o', 11.5, {R(5.8, 6, 5, 6, 2.2)});
	Def(m, 'p', 11.5, {B(1, -5, 3.4, 12), R(6.2, 6, 4.8, 6, 2.2)});
	Def(m, 'q', 11.5, {R(5.2, 6, 4.8, 6, 2.2), B(8.2, -5, 10.4, 12)});
	Def(m, 'r', 8, {R(7.6, 7.4, 4.6, 4.6, 2.2), cB(0, 0, 14, 7.4), B(1, 0, 3.4, 12)});
	Def(m, 's', 10, {R(5.4, 9.2, 4.4, 2.8, 2.2), cB(5.4, 6.4, 11, 9.2), R(5.4, 3, 4.8, 3, 2.2), cB(0, 3, 5.4, 5.6)});
	Def(m, 't', 8, {B(3.2, 2, 5.6, 16), B(1, 9.6, 8.6, 12), S(5.6, 1.2, 8.6, 1.2, T)});
	Def(m, 'u', 11.5, {R(6, 5, 4.6, 5, 2.2), cB(0, 5, 12, 12), B(1, 5, 3.4, 12), B(8.4, 0, 10.6, 12)});
	Def(m, 'v', 11, {S(1.4, 10.8, 5.6, 1.2, 2.2), S(9.8, 10.8, 5.6, 1.2, 2.2)});
	Def(m, 'w', 15, {S(1.4, 10.8, 4.4, 1.2, 2.2), S(4.4, 1.2, 7.5, 10.8, 2.2), S(7.5, 10.8, 10.6, 1.2, 2.2), S(10.6, 1.2, 13.6, 10.8, 2.2)});
	Def(m, 'x', 11, {S(1.6, 10.8, 9.6, 1.2, 2.2), S(9.6, 10.8, 1.6, 1.2, 2.2)});
	Def(m, 'y', 11, {S(1.4, 10.8, 5.4, 1.8, 2.2), S(10, 10.8, 3.2, -3.8, 2.2)});
	Def(m, 'z', 10.5, {B(1, 9.6, 9.5, 12), B(1, 0, 9.5, 2.4), S(8.6, 10, 2, 2, 2.2)});
	return m;
}

bool Contains(const Op& o, double x, double y)
{
	switch (o.k)
	{
	case 'B': return x >= o.a && x <= o.c && y >= o.b && y <= o.d;
	case 'R':
	{
		const double ex = (x - o.a) / o.c, ey = (y - o.b) / o.d;
		if (ex * ex + ey * ey > 1.0) return false;
		if (o.c > o.e && o.d > o.e)
		{
			const double ix = (x - o.a) / (o.c - o.e), iy = (y - o.b) / (o.d - o.e);
			if (ix * ix + iy * iy < 1.0) return false;
		}
		return true;
	}
	default:
	{
		const double dx = o.c - o.a, dy = o.d - o.b, l2 = dx * dx + dy * dy;
		double t = l2 > 0 ? ((x - o.a) * dx + (y - o.b) * dy) / l2 : 0.0;
		t = std::min(1.0, std::max(0.0, t));
		const double px = o.a + t * dx - x, py = o.b + t * dy - y;
		return px * px + py * py <= o.e * o.e / 4.0;
	}
	}
}

bool Inside(const GlyphDef& g, double x, double y)
{
	bool in = false;
	for (size_t i = 0; i < g.ops.size(); ++i)
	{
		const bool c = Contains(g.ops[i], x, y);
		if (g.ops[i].cut) in = in && !c;
		else in = in || c;
	}
	return in;
}

// Bounding box of what the glyph adds (cuts ignored).
bool Bounds(const GlyphDef& g, double& x0, double& y0, double& x1, double& y1)
{
	bool any = false;
	for (size_t i = 0; i < g.ops.size(); ++i)
	{
		const Op& o = g.ops[i];
		if (o.cut) continue;
		double a, b, c, d;
		if (o.k == 'B') a = o.a, b = o.b, c = o.c, d = o.d;
		else if (o.k == 'R') a = o.a - o.c, b = o.b - o.d, c = o.a + o.c, d = o.b + o.d;
		else a = std::min(o.a, o.c) - o.e / 2, b = std::min(o.b, o.d) - o.e / 2, c = std::max(o.a, o.c) + o.e / 2, d = std::max(o.b, o.d) + o.e / 2;
		if (!any) x0 = a, y0 = b, x1 = c, y1 = d;
		else x0 = std::min(x0, a), y0 = std::min(y0, b), x1 = std::max(x1, c), y1 = std::max(y1, d);
		any = true;
	}
	return any;
}

float Round(float v)
{
	if (!(v > 0.0f)) return 0.0f;
	if (v >= 255.0f) return 255.0f;
	return nearbyintf(v);
}
void Quantize(Image& im)
{
	for (size_t i = 0; i < im.px.size(); ++i) im.px[i] = Round(im.px[i]);
}

// The cell of glyph ch at size pt, without u and v.
Glyph MakeCell(int ch, double pt, bool drop9)
{
	Glyph g;
	g.ch = ch;
	const GlyphDef& d = Table().find(ch)->second;
	const double s = pt / 24.0;
	double x0, y0, x1, y1;
	const int adv = (int)floor(d.adv * s + 0.5);
	if (!Bounds(d, x0, y0, x1, y1))
	{
		g.a = 0, g.b = 0, g.c = adv;
		return g;
	}
	const int left = (int)floor(x0 * s) - 1, right = (int)ceil(x1 * s) + 1;
	const int top = (int)ceil(y1 * s) + 1, bottom = (int)floor(y0 * s) - 1;
	g.originx = left;
	g.originy = top;
	g.width = right - left;
	g.height = top - bottom + (drop9 && ch == '9' ? 1 : 0);
	g.a = left;
	g.b = g.width;
	g.c = adv - g.a - g.b;
	return g;
}

void Put32(std::vector<uint8_t>& b, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i)));
}
void Set32(std::vector<uint8_t>& b, size_t p, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b[p + (size_t)i] = (uint8_t)(v >> (8 * i));
}

std::vector<uint8_t> DdsHeader(int w, int h, int bits, const char* tag)
{
	std::vector<uint8_t> b(128, 0);
	memcpy(&b[0], "DDS ", 4);
	Set32(b, 4, 124);
	Set32(b, 8, 0x1007);  // caps, height, width, pixel format
	Set32(b, 12, (uint32_t)h);
	Set32(b, 16, (uint32_t)w);
	Set32(b, 20, (uint32_t)(w * bits / 8));
	Set32(b, 28, 0);
	Set32(b, 76, 32);
	Set32(b, 80, bits == 8 ? 2u : 0x20000u);  // alpha only / luminance
	Set32(b, 88, (uint32_t)bits);
	if (bits == 8) Set32(b, 104, 0xFF);
	else Set32(b, 92, 0xFFFF);
	Set32(b, 108, 0x1000);
	for (size_t i = 0; tag[i]; ++i) b[0x74 + i] = (uint8_t)tag[i];
	return b;
}

// A texture as a block-tagged (n = 4) atlas plus its 16 bit index; false when the size is not a multiple of 4.
bool TileTexture(const Image& im, std::vector<uint8_t>& atlas, std::vector<uint8_t>& index)
{
	const int n = 4;
	if (im.w % n || im.h % n) return false;
	const int tw = im.w / n, th = im.h / n, tpr = 64;
	std::map<std::vector<uint8_t>, int> seen;
	std::vector<std::vector<uint8_t> > tiles;
	std::vector<int> ids((size_t)tw * (size_t)th);
	for (int ty = 0; ty < th; ++ty)
		for (int tx = 0; tx < tw; ++tx)
		{
			std::vector<uint8_t> t(16);
			for (int j = 0; j < n; ++j)
				for (int i = 0; i < n; ++i) t[(size_t)(j * n + i)] = (uint8_t)im.at(tx * n + i, ty * n + j);
			std::map<std::vector<uint8_t>, int>::iterator it = seen.find(t);
			if (it == seen.end())
			{
				it = seen.insert(std::make_pair(t, (int)tiles.size())).first;
				tiles.push_back(t);
			}
			ids[(size_t)ty * (size_t)tw + (size_t)tx] = it->second;
		}
	const int arows = ((int)tiles.size() + tpr - 1) / tpr;
	atlas = DdsHeader(tpr * n, arows * n, 8, "BC004");
	atlas.resize(128 + (size_t)(tpr * n) * (size_t)(arows * n), 0);
	for (size_t t = 0; t < tiles.size(); ++t)
	{
		const int tx = (int)t % tpr, ty = (int)t / tpr;
		for (int j = 0; j < n; ++j)
			for (int i = 0; i < n; ++i) atlas[128 + (size_t)(ty * n + j) * (size_t)(tpr * n) + (size_t)(tx * n + i)] = tiles[t][(size_t)(j * n + i)];
	}
	index = DdsHeader(tw, th, 16, "");
	for (size_t i = 0; i < ids.size(); ++i) index.push_back((uint8_t)ids[i]), index.push_back((uint8_t)(ids[i] >> 8));
	return true;
}

bool WriteBytes(const std::wstring& path, const std::string& s)
{
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) return false;
	const bool ok = s.empty() || fwrite(s.data(), 1, s.size(), f) == s.size();
	return fclose(f) == 0 && ok;
}

std::wstring Widen(const std::string& s)
{
	std::wstring w;
	for (size_t i = 0; i < s.size(); ++i) w += (wchar_t)(unsigned char)s[i];
	return w;
}

std::string GgxmlText(const Font& f)
{
	char buf[512];
	std::string s = "<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n<!-- synthetic font for the tests of vp64fonts; not derived from any game file -->\n<glyphgen>\n";
	snprintf(buf, sizeof(buf), "\t<textures width=\"%d\" height=\"%d\">\n", f.texW, f.texH);
	s += buf;
	for (size_t i = 0; i < f.textures.size(); ++i)
		s += "\t\t<texture name=\"" + f.textures[i].first + "\" src=\"" + f.textures[i].second + "\" allowcolor=\"1\" alloweffects=\"1\" inuse=\"1\" />\n";
	s += "\t</textures>\n\t<styles count=\"6\">\n";
	// Six styles, eleven layer elements in all (1 + 2 + 2 + 2 + 2 + 2).
	const int nl[6] = {1, 2, 2, 2, 2, 2};
	for (int i = 0; i < 6; ++i)
	{
		snprintf(buf, sizeof(buf), "\t\t<style name=\"style%d\">\n\t\t\t<layers count=\"%d\">", i, nl[i]);
		s += buf;
		for (int k = 0; k < nl[i]; ++k)
		{
			const std::string& t = f.textures[(size_t)((i + k) % (int)f.textures.size())].first;
			s += "<layer tex=\"" + t + "\" />";
		}
		s += "</layers>\n\t\t</style>\n";
	}
	s += "\t</styles>\n";
	snprintf(buf, sizeof(buf), "\t<glyphs fudgeadv=\"0\" ascadj=\"0\" spacing=\"0\" count=\"%d\" height=\"%d\" ascent=\"%d\" descent=\"%d\">\n",
	         (int)f.glyphs.size(), (int)(f.pt * 1.3), (int)(f.pt * 0.9), (int)(f.pt * 0.25));
	s += buf;
	for (size_t i = 0; i < f.glyphs.size(); ++i)
	{
		const Glyph& g = f.glyphs[i];
		snprintf(buf, sizeof(buf), "\t\t<glyph ch=\"%d\" u=\"%d\" v=\"%d\" width=\"%d\" height=\"%d\" a=\"%d\" b=\"%d\" c=\"%d\" originx=\"%d\" originy=\"%d\" />\n",
		         g.ch, g.u, g.v, g.width, g.height, g.a, g.b, g.c, g.originx, g.originy);
		s += buf;
	}
	s += "\t</glyphs>\n\t<imports count=\"0\" />\n\t<toolonly>\n";
	snprintf(buf, sizeof(buf),
	         "\t\t<metainfo pt=\"%g\" width=\"%d\" height=\"%d\" alphabias=\"0\" maxsize=\"512\" bestfit=\"0\" pow2=\"1\" freetype=\"1\" fontsrc=\"synthetic\" />\n",
	         f.pt, f.texW, f.texH);
	s += buf;
	s += "\t\t<glyphsets><set name=\"ascii\" /><set name=\"range\" start=\"32\" count=\"95\" /></glyphsets>\n\t</toolonly>\n</glyphgen>\n";
	return s;
}
}  // namespace

bool MakeDirs(const std::wstring& dir)
{
	for (size_t i = 0; i <= dir.size(); ++i)
		if (i == dir.size() || dir[i] == L'\\' || dir[i] == L'/')
		{
			const std::wstring part = dir.substr(0, i);
			if (part.empty() || (part.size() == 2 && part[1] == L':')) continue;
			CreateDirectoryW(part.c_str(), NULL);
		}
	const DWORD a = GetFileAttributesW(dir.c_str());
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool WriteSynthPack(const std::wstring& path, const std::vector<std::pair<std::string, std::vector<uint8_t> > >& es)
{
	std::vector<uint8_t> b;
	Put32(b, 1);
	b.push_back('F'), b.push_back('P'), b.push_back('K'), b.push_back('_');
	b.push_back(0), b.push_back(0);
	Put32(b, (uint32_t)es.size());
	size_t indexLen = 0;
	for (size_t i = 0; i < es.size(); ++i) indexLen += 4 + es[i].first.size() + ((4 - (es[i].first.size() & 3)) & 3) + 16;
	size_t off = 14 + indexLen;
	for (size_t i = 0; i < es.size(); ++i)
	{
		Put32(b, (uint32_t)es[i].first.size());
		b.insert(b.end(), es[i].first.begin(), es[i].first.end());
		for (size_t k = es[i].first.size(); k & 3; ++k) b.push_back(0);
		Put32(b, 0);
		Put32(b, 0);
		Put32(b, (uint32_t)es[i].second.size());
		Put32(b, (uint32_t)off);
		off += es[i].second.size();
	}
	for (size_t i = 0; i < es.size(); ++i) b.insert(b.end(), es[i].second.begin(), es[i].second.end());
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) return false;
	const bool ok = fwrite(&b[0], 1, b.size(), f) == b.size();
	return fclose(f) == 0 && ok;
}

Image RenderSynthGlyphs(const Font& cells, double sx, double sy, const std::map<int, std::pair<double, double> >* shifts, bool drop9)
{
	Image img(cells.texW, cells.texH);
	const double s = cells.pt / 24.0, SX = s * sx, SY = s * sy;
	const int N = 8;
	for (size_t gi = 0; gi < cells.glyphs.size(); ++gi)
	{
		const Glyph& g = cells.glyphs[gi];
		Defs::const_iterator it = Table().find(g.ch);
		if (it == Table().end()) continue;
		double dx = 0, dy = 0;
		if (shifts)
		{
			std::map<int, std::pair<double, double> >::const_iterator sh = shifts->find(g.ch);
			if (sh != shifts->end()) dx = sh->second.first, dy = sh->second.second;
		}
		if (drop9 && g.ch == '9') dy += 1.0;
		for (int row = 0; row < g.height; ++row)
			for (int col = 0; col < g.width; ++col)
			{
				const int X = g.u + col, Y = g.v + row;
				if (X < 0 || Y < 0 || X >= img.w || Y >= img.h) continue;
				int count = 0;
				for (int j = 0; j < N; ++j)
					for (int i = 0; i < N; ++i)
					{
						const double px = col + (i + 0.5) / N, py = row + (j + 0.5) / N;
						if (Inside(it->second, (g.originx + px - dx) / SX, (g.originy - (py - dy)) / SY)) ++count;
					}
				img.at(X, Y) = Round((float)(count * 255.0 / (N * N)));
			}
	}
	return img;
}

const SynthFont* SynthInstall::Find(int pt) const
{
	for (size_t i = 0; i < fonts.size(); ++i)
		if (fonts[i].pt == pt) return &fonts[i];
	return NULL;
}

SynthInstall MakeSynthInstall(const std::wstring& root, const SynthOptions& opt)
{
	SynthInstall si;
	si.root = root;
	si.fpkPath = root + L"\\Resource\\DX9\\UITextures.fpk";
	si.fontDir = root + L"\\Assets\\UI\\Fonts\\Tw Cent MT";
	if (!MakeDirs(root + L"\\Resource\\DX9") || !MakeDirs(si.fontDir))
	{
		si.err = "cannot create the install folders";
		return si;
	}
	const int pts[6] = {14, 16, 18, 20, 22, 24};
	const SynthEffectParams fxs[6] = {{0.40, 1.40, 1.75, 1.2}, {0.45, 1.85, 1.25, 1.3}, {0.55, 2.35, 1.00, 1.7},
	                                  {0.60, 2.60, 2.25, 1.8}, {0.65, 1.15, 1.75, 2.2}, {0.35, 2.85, 1.25, 2.4}};  // invented, off the coarse grids
	std::vector<std::pair<std::string, std::vector<uint8_t> > > pack;
	for (int fi = 0; fi < 6; ++fi)
	{
		SynthFont sf;
		sf.pt = pts[fi];
		sf.fx = fxs[fi];
		Font& f = sf.font;
		f.pt = pts[fi];
		f.texW = f.texH = 512;
		// Glyph cells packed row by row.
		const int gutter = 6;
		int x = 4, y = 4, rowH = 0;
		for (Defs::const_iterator it = Table().begin(); it != Table().end(); ++it)
		{
			Glyph g = MakeCell(it->first, f.pt, opt.drop9);
			if (g.width > 0)
			{
				if (x + g.width + gutter > f.texW) x = 4, y += rowH + gutter, rowH = 0;
				g.u = x, g.v = y;
				x += g.width + gutter;
				rowH = std::max(rowH, g.height);
			}
			f.glyphs.push_back(g);
		}
		std::map<int, std::pair<double, double> > nudge;
		if (opt.nudgeI != 0 && sf.pt == 16) nudge['i'] = std::make_pair(opt.nudgeI, 0.0);
		sf.base = RenderSynthGlyphs(f, 1.0, 1.0, nudge.empty() ? NULL : &nudge, opt.drop9);
		sf.stroke = Stroke(sf.base, sf.fx.strokeR);
		sf.shadow = Shadow(sf.base, 1.0, sf.fx.shadowOp);
		sf.soft = Soft(sf.base, sf.fx.softSigma, sf.fx.softGain);
		Quantize(sf.stroke), Quantize(sf.shadow), Quantize(sf.soft);
		char nm[64];
		snprintf(nm, sizeof(nm), "TwCenMT%d", sf.pt);
		const std::string stem = nm;
		const char* roles[5] = {"", "Base", "Shadow", "Stroke", "Soft"};
		const Image* imgs[5] = {&sf.base, &sf.base, &sf.shadow, &sf.stroke, &sf.soft};
		for (int r = 0; r < 5; ++r)
		{
			// The role is the name's suffix; 18 pt's glow has a space in its name.
			const std::string tname = r == 0 ? std::string() : stem + ((sf.pt == 18 && r == 4) ? " " : "") + roles[r];
			const std::string src = r == 0 ? stem + ".dds" : tname + ".dds";
			f.textures.push_back(std::make_pair(tname, src));
			sf.bySrc[src] = *imgs[r];
			std::vector<uint8_t> atlas, index;
			if (!TileTexture(*imgs[r], atlas, index))
			{
				si.err = "internal: texture size is not a multiple of 4";
				return si;
			}
			pack.push_back(std::make_pair(src, atlas));
			pack.push_back(std::make_pair(src.substr(0, src.size() - 4) + "-index.dds", index));
		}
		if (opt.breakTexSize && sf.pt == 24) f.texW = f.texH = 256;
		if (opt.glyphOutside && sf.pt == 24)
			for (size_t i = 0; i < f.glyphs.size(); ++i)
				if (f.glyphs[i].ch == 'A') f.glyphs[i].u = f.texW - 2;
		sf.ggxmlPath = si.fontDir + L"\\" + Widen(stem) + L".ggxml";
		if (opt.missingFont != sf.pt && !WriteBytes(sf.ggxmlPath, GgxmlText(f)))
		{
			si.err = "cannot write a .ggxml file";
			return si;
		}
		si.fonts.push_back(sf);
	}
	if (!WriteSynthPack(si.fpkPath, pack))
	{
		si.err = "cannot write UITextures.fpk";
		return si;
	}
	si.ok = true;
	return si;
}
