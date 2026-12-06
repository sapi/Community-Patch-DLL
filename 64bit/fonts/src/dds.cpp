// dds.cpp - the DDS subset the game's font textures use: plain 8/16 bit surfaces, block-tagged atlases, A8 with mip levels.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <math.h>

namespace Vp64Fonts
{
namespace
{
uint32_t U32(const std::vector<uint8_t>& d, size_t p)
{
	return (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
}
void PutU32(std::vector<uint8_t>& d, size_t p, uint32_t v)
{
	for (int i = 0; i < 4; ++i) d[p + (size_t)i] = (uint8_t)(v >> (8 * i));
}

// The top level of an uncompressed single-channel DDS (8 or 16 bit) as integers.
bool Plain(const std::vector<uint8_t>& b, const std::string& name, int& w, int& h, std::vector<uint32_t>& v, std::string& err)
{
	if (b.size() < 128 || b[0] != 'D' || b[1] != 'D' || b[2] != 'S' || b[3] != ' ')
	{
		err = name + ": not a DDS file";
		return false;
	}
	const uint32_t hh = U32(b, 12), ww = U32(b, 16), bits = U32(b, 88);
	if (bits != 8 && bits != 16)
	{
		err = name + ": not an 8 or 16 bit surface";
		return false;
	}
	if (hh == 0 || ww == 0 || hh > 65536 || ww > 65536 || (uint64_t)hh * ww * (bits / 8) > b.size() - 128)
	{
		err = name + ": surface size does not fit the file";
		return false;
	}
	w = (int)ww;
	h = (int)hh;
	v.resize((size_t)w * (size_t)h);
	for (size_t i = 0; i < v.size(); ++i)
		v[i] = bits == 8 ? b[128 + i] : (uint32_t)b[128 + 2 * i] | ((uint32_t)b[129 + 2 * i] << 8);
	return true;
}

uint8_t Q(float v)
{
	if (!(v > 0.0f)) return 0;  // also NaN
	if (v >= 255.0f) return 255;
	return (uint8_t)nearbyintf(v);  // default rounding mode: half to even
}
}  // namespace

int BlockTag(const std::vector<uint8_t>& dds)
{
	if (dds.size() < 0x79 || dds[0x74] != 'B' || dds[0x75] != 'C' || dds[0x76] != '0') return 0;
	if (dds[0x77] < '0' || dds[0x77] > '9' || dds[0x78] < '0' || dds[0x78] > '9') return 0;
	return (dds[0x77] - '0') * 10 + (dds[0x78] - '0');
}

bool LoadTexture(const Pack& pack, const std::string& name, Image& out, std::string& err)
{
	Pack::const_iterator it = pack.find(name);
	if (it == pack.end())
	{
		err = name + ": not in the pack";
		return false;
	}
	int aw, ah;
	std::vector<uint32_t> atlas;
	if (!Plain(it->second, name, aw, ah, atlas, err)) return false;
	const int n = BlockTag(it->second);
	if (n == 0)
	{
		out = Image(aw, ah);
		for (size_t i = 0; i < atlas.size(); ++i) out.px[i] = (float)atlas[i];
		return true;
	}
	const std::string idxName = (name.size() > 4 ? name.substr(0, name.size() - 4) : name) + "-index.dds";
	Pack::const_iterator ii = pack.find(idxName);
	if (ii == pack.end())
	{
		err = name + ": block-tagged but " + idxName + " is missing";
		return false;
	}
	int iw, ih;
	std::vector<uint32_t> ix;
	if (!Plain(ii->second, idxName, iw, ih, ix, err)) return false;
	if (U32(ii->second, 88) != 16)
	{
		err = idxName + ": index is not 16 bit";
		return false;
	}
	if (aw < n)
	{
		err = name + ": atlas narrower than one tile";
		return false;
	}
	const int tpr = aw / n, trows = ah / n;
	// n is up to 99 and the index is only bounded by its file: cap the rebuilt size before allocating (64-bit math).
	const uint64_t lw = (uint64_t)iw * (uint64_t)n, lh = (uint64_t)ih * (uint64_t)n;
	if (lw > 16384 || lh > 16384 || lw * lh > ((uint64_t)1 << 26))
	{
		err = name + ": the rebuilt texture would be too large";
		return false;
	}
	Image r((int)lw, (int)lh);
	for (int y = 0; y < ih; ++y)
		for (int x = 0; x < iw; ++x)
		{
			const int t = (int)ix[(size_t)y * (size_t)iw + (size_t)x];
			const int ty = t / tpr, tx = t % tpr;
			if (ty >= trows)
			{
				err = idxName + ": a tile index lies outside the atlas";
				return false;
			}
			for (int j = 0; j < n; ++j)
				for (int i = 0; i < n; ++i)
					r.at(x * n + i, y * n + j) = (float)atlas[(size_t)(ty * n + j) * (size_t)aw + (size_t)(tx * n + i)];
		}
	out = r;
	return true;
}

std::vector<uint8_t> WriteA8Levels(const std::vector<uint8_t>& origHeader, const std::vector<const Image*>& levels)
{
	std::vector<uint8_t> o(128, 0);
	for (size_t i = 0; i < 128 && i < origHeader.size(); ++i) o[i] = origHeader[i];
	const Image empty;
	const Image& top = levels.empty() || !levels[0] ? empty : *levels[0];
	PutU32(o, 12, (uint32_t)top.h);
	PutU32(o, 16, (uint32_t)top.w);
	PutU32(o, 20, 0);
	PutU32(o, 8, U32(o, 8) | 0x20000);
	PutU32(o, 28, (uint32_t)levels.size());
	PutU32(o, 108, U32(o, 108) | 0x400008);
	for (size_t i = 0x74; i < 0x7C; ++i) o[i] = 0;
	size_t total = 128;
	for (size_t l = 0; l < levels.size(); ++l)
		if (levels[l]) total += levels[l]->px.size();
	o.reserve(total);
	for (size_t l = 0; l < levels.size(); ++l)
		if (levels[l])
			for (size_t i = 0; i < levels[l]->px.size(); ++i) o.push_back(Q(levels[l]->px[i]));
	return o;
}

std::vector<uint8_t> WriteA8WithMip(const std::vector<uint8_t>& origHeader, const Image& lvl0, const Image& lvl1)
{
	std::vector<const Image*> levels;
	levels.push_back(&lvl0);
	levels.push_back(&lvl1);
	return WriteA8Levels(origHeader, levels);
}
}  // namespace Vp64Fonts
