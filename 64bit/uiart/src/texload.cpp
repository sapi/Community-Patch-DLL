// texload.cpp - the game's interface textures as RGBA floats: plain 32-bit surfaces, tile-tagged atlases (spec 5.6), DXT1/3/5 (5.8 fix 2),
// and every mip level (5.8 fix 3).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "vp64_fonts.h"
#include "../../shell/composite/ui_art_format.h"
#include <math.h>
#include <string.h>
#include <iterator>

namespace Vp64UiArt
{
namespace
{
const size_t kHeader = 128;
const uint64_t kMaxPixels = (uint64_t)1 << 26;  // 8192 x 8192
const uint32_t kMaxSide = 16384;

uint32_t U32(const std::vector<uint8_t>& d, size_t p)
{
	return (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
}
void PutU32(std::vector<uint8_t>& d, size_t p, uint32_t v)
{
	for (int i = 0; i < 4; ++i) d[p + (size_t)i] = (uint8_t)(v >> (8 * i));
}

// The top level of an uncompressed DDS: dimensions and bit count, with the data fitting the file.
struct Surface
{
	uint32_t w = 0, h = 0, bits = 0, pfFlags = 0;
};
bool Header(const std::vector<uint8_t>& b, const char* what, Surface& s, std::string& err)
{
	if (b.size() < kHeader || b[0] != 'D' || b[1] != 'D' || b[2] != 'S' || b[3] != ' ')
		return err = std::string(what) + ": not a DDS file", false;
	s.h = U32(b, 12);
	s.w = U32(b, 16);
	s.pfFlags = U32(b, 80);
	s.bits = U32(b, 88);
	if (s.pfFlags & 0x4)  // DDPF_FOURCC
	{
		std::string cc;
		for (int i = 0; i < 4; ++i)
			cc.push_back(b[84 + (size_t)i] >= 32 && b[84 + (size_t)i] < 127 ? (char)b[84 + (size_t)i] : '?');
		return err = std::string(what) + ": compressed or extended format " + cc + " is not supported", false;
	}
	if (s.w == 0 || s.h == 0 || s.w > kMaxSide || s.h > kMaxSide || (uint64_t)s.w * s.h > kMaxPixels)
		return err = std::string(what) + ": bad or too large a surface", false;
	if (s.bits != 8 && s.bits != 16 && s.bits != 32)
		return err = std::string(what) + ": " + std::to_string(s.bits) + "-bit surface is not supported", false;
	if ((uint64_t)s.w * s.h * (s.bits / 8) > b.size() - kHeader)
		return err = std::string(what) + ": surface data is shorter than its header says", false;
	return true;
}

bool IsA8R8G8B8(const std::vector<uint8_t>& b, const Surface& s)
{
	return s.bits == 32 && (s.pfFlags & 0x40) && U32(b, 92) == 0x00FF0000 && U32(b, 96) == 0x0000FF00 && U32(b, 100) == 0x000000FF &&
	       U32(b, 104) == 0xFF000000;
}

void Pixel(const std::vector<uint8_t>& b, size_t at, float* dst)
{
	dst[0] = (float)b[at + 2];  // file order is B, G, R, A
	dst[1] = (float)b[at + 1];
	dst[2] = (float)b[at + 0];
	dst[3] = (float)b[at + 3];
}

// The DXGI format of a DXT1, DXT3 or DXT5 FourCC file (70, 73, 76: as the EXE creates them), 0 for anything else.
uint32_t DxtFormat(const std::vector<uint8_t>& b)
{
	if (b.size() < kHeader || !(U32(b, 80) & 0x4)) return 0;
	if (memcmp(&b[84], "DXT1", 4) == 0) return 70;
	if (memcmp(&b[84], "DXT3", 4) == 0) return 73;
	if (memcmp(&b[84], "DXT5", 4) == 0) return 76;
	return 0;
}

// The header's mip count (0 counts as 1, as DirectXTex reads it; DDSD_MIPMAPCOUNT is not required).
uint32_t MipCount(const std::vector<uint8_t>& b)
{
	const uint32_t m = U32(b, 28);
	return m ? m : 1;
}

// The size of level l of w x h (each level floor(previous / 2), at least 1).
uint32_t Dim(uint32_t n, uint32_t l)
{
	const uint32_t v = l < 32 ? n >> l : 0;
	return v ? v : 1;
}

// mips levels of w x h, levelBytes(lw, lh) each, must fit after the header; false with err otherwise.
template <class F>
bool ChainFits(const std::vector<uint8_t>& b, uint32_t w, uint32_t h, uint32_t mips, F levelBytes, std::string& err)
{
	if (mips > UiArtFmt::ChainLevels(w, h)) return err = "texture: more mip levels than the chain has", false;
	uint64_t need = 0;
	for (uint32_t l = 0; l < mips; ++l) need += levelBytes(Dim(w, l), Dim(h, l));
	if (need > b.size() - kHeader) return err = "texture: mip data is shorter than its header says", false;
	return true;
}

uint64_t BcLevelBytes(uint32_t w, uint32_t h, uint32_t blockBytes)
{
	return (uint64_t)((w + 3) / 4) * ((h + 3) / 4) * blockBytes;
}

// Level 0 of a DXT1/DXT3/DXT5 file (format: DxtFormat), decoded, and its other levels into lower; orig gets the format, the hash of
// level 0's blocks and the mip count.
bool LoadBc(const std::vector<uint8_t>& b, uint32_t format, Rgba& out, std::string& err, Original* orig, std::vector<Rgba>* lower)
{
	if (b[0] != 'D' || b[1] != 'D' || b[2] != 'S' || b[3] != ' ') return err = "texture: not a DDS file", false;
	if (Vp64Fonts::BlockTag(b) != 0) return err = "texture: a tile-tagged block-compressed file is not supported", false;
	const uint32_t h = U32(b, 12), w = U32(b, 16);
	if (w == 0 || h == 0 || w > kMaxSide || h > kMaxSide || (uint64_t)w * h > kMaxPixels)
		return err = "texture: bad or too large a surface", false;
	const uint32_t blockBytes = format == 70 ? 8 : 16;
	const uint64_t rowBytes = (uint64_t)((w + 3) / 4) * blockBytes, need = rowBytes * ((h + 3) / 4);
	if (need > b.size() - kHeader) return err = "texture: block data is shorter than its header says", false;
	const uint32_t mips = MipCount(b);
	if (mips > 1 && !ChainFits(b, w, h, mips, [&](uint32_t lw, uint32_t lh) { return BcLevelBytes(lw, lh, blockBytes); }, err)) return false;
	size_t at = kHeader;
	std::vector<Rgba> levels;
	for (uint32_t l = 0; l < mips && (l == 0 || lower); ++l)
	{
		const uint32_t lw = Dim(w, l), lh = Dim(h, l);
		std::vector<uint8_t> rgba;
		if (!DecodeBc(format, &b[at], lw, lh, rgba)) return err = "texture: block data cannot be decoded", false;
		Rgba r;
		r.w = (int)lw;
		r.h = (int)lh;
		r.px.assign(rgba.begin(), rgba.end());  // already R,G,B,A, as 32-bit art after the EXE's swap
		levels.push_back(std::move(r));
		at += (size_t)BcLevelBytes(lw, lh, blockBytes);
	}
	out = std::move(levels[0]);
	if (lower) lower->assign(std::make_move_iterator(levels.begin() + 1), std::make_move_iterator(levels.end()));
	if (orig)
	{
		orig->format = format;
		orig->hash = UiArtFmt::HashBlocks(&b[kHeader], (uint32_t)rowBytes, w, h, blockBytes);
		orig->mips = mips;
	}
	return true;
}

// The upload hash of 32-bit art (its R,G,B,A rows).
void Hash32(const Rgba& img, Original* orig)
{
	if (!orig) return;
	std::vector<uint8_t> up(img.px.size());
	for (size_t i = 0; i < up.size(); ++i) up[i] = (uint8_t)img.px[i];  // whole values 0..255 as loaded
	orig->format = 27;
	orig->hash = UiArtFmt::HashRows(up.data(), (uint32_t)img.w * 4, (uint32_t)img.w, (uint32_t)img.h);
}

uint8_t Q(float v)
{
	if (!(v > 0.0f)) return 0;  // also NaN
	if (v >= 255.0f) return 255;
	return (uint8_t)nearbyintf(v);  // default rounding mode: half to even
}
}  // namespace

bool LoadUiTexture(const std::vector<uint8_t>& dds, const std::vector<uint8_t>* index, Rgba& out, std::string& err, Original* orig,
                   std::vector<Rgba>* lower)
{
	err.clear();
	if (lower) lower->clear();
	if (orig) *orig = Original();
	const uint32_t bc = DxtFormat(dds);
	if (bc) return LoadBc(dds, bc, out, err, orig, lower);
	Surface a;
	if (!Header(dds, "texture", a, err)) return false;
	if (!IsA8R8G8B8(dds, a))
		return err = "texture: only 32-bit A8R8G8B8 is supported (" + std::to_string(a.bits) + " bits, pixel format flags " +
		             std::to_string(a.pfFlags) + ")",
		       false;
	const int n = Vp64Fonts::BlockTag(dds);
	if (n == 0)
	{
		const uint32_t mips = MipCount(dds);
		if (mips > 1 && !ChainFits(dds, a.w, a.h, mips, [](uint32_t lw, uint32_t lh) { return (uint64_t)lw * lh * 4; }, err)) return false;
		size_t at = kHeader;
		std::vector<Rgba> levels;
		for (uint32_t l = 0; l < mips && (l == 0 || lower); ++l)
		{
			const uint32_t lw = Dim(a.w, l), lh = Dim(a.h, l);
			Rgba r;
			r.w = (int)lw;
			r.h = (int)lh;
			r.px.resize((size_t)lw * lh * 4);
			for (size_t i = 0; i < (size_t)lw * lh; ++i) Pixel(dds, at + i * 4, &r.px[i * 4]);
			levels.push_back(std::move(r));
			at += (size_t)lw * lh * 4;
		}
		out = std::move(levels[0]);
		if (lower) lower->assign(std::make_move_iterator(levels.begin() + 1), std::make_move_iterator(levels.end()));
		Hash32(out, orig);
		if (orig) orig->mips = mips;
		return true;
	}
	if (!index) return err = "texture: tile-tagged (BC" + std::to_string(n) + ") but its index texture is missing", false;
	Surface ix;
	if (!Header(*index, "index", ix, err)) return false;
	if (ix.bits != 8 && ix.bits != 16) return err = "index: " + std::to_string(ix.bits) + "-bit index is not supported (8 or 16)", false;
	// A stray tag (Task 30): a tagged file whose index is a single entry at tile 0 while its image is larger than one tile is drawn
	// whole by the game [L: an unmodified game, and the texture offsets its interface files use], so the logical image is the whole
	// atlas, read as one level; rebuilt by the tile rule it would be only the atlas's top-left n x n corner.
	const bool firstTile = ix.bits == 8 ? (*index)[kHeader] == 0 : ((*index)[kHeader] | (*index)[kHeader + 1]) == 0;
	if (ix.w == 1 && ix.h == 1 && firstTile && ((uint32_t)n < a.w || (uint32_t)n < a.h))
	{
		Rgba r;
		r.w = (int)a.w;
		r.h = (int)a.h;
		r.px.resize((size_t)a.w * a.h * 4);
		for (size_t i = 0; i < (size_t)a.w * a.h; ++i) Pixel(dds, kHeader + i * 4, &r.px[i * 4]);
		out = std::move(r);
		Hash32(out, orig);
		return true;
	}
	if ((uint32_t)n > a.w) return err = "texture: atlas narrower than one tile", false;
	const uint32_t tpr = a.w / (uint32_t)n, trows = a.h / (uint32_t)n;
	const uint64_t lw = (uint64_t)ix.w * (uint64_t)n, lh = (uint64_t)ix.h * (uint64_t)n;
	if (lw > kMaxSide || lh > kMaxSide || lw * lh > kMaxPixels) return err = "texture: the rebuilt image would be too large", false;
	Rgba r;
	r.w = (int)lw;
	r.h = (int)lh;
	r.px.assign((size_t)(lw * lh * 4), 0.0f);
	for (uint32_t y = 0; y < ix.h; ++y)
		for (uint32_t x = 0; x < ix.w; ++x)
		{
			const size_t at = kHeader + ((size_t)y * ix.w + x) * (ix.bits / 8);
			const uint32_t t = ix.bits == 8 ? (*index)[at] : (uint32_t)(*index)[at] | ((uint32_t)(*index)[at + 1] << 8);
			const uint32_t ty = t / tpr, tx = t % tpr;
			if (ty >= trows) return err = "index: a tile number lies outside the atlas", false;
			for (uint32_t j = 0; j < (uint32_t)n; ++j)
				for (uint32_t i = 0; i < (uint32_t)n; ++i)
				{
					const size_t src = kHeader + ((size_t)(ty * (uint32_t)n + j) * a.w + (tx * (uint32_t)n + i)) * 4;
					Pixel(dds, src, &r.px[((size_t)(y * (uint32_t)n + j) * (size_t)lw + (x * (uint32_t)n + i)) * 4]);
				}
		}
	out = r;
	Hash32(out, orig);
	return true;
}

std::vector<uint8_t> UploadBytes(const Rgba& img)
{
	std::vector<uint8_t> o(img.px.size());
	for (size_t i = 0; i < img.px.size(); ++i) o[i] = Q(img.px[i]);
	return o;
}

std::vector<uint8_t> WriteUntaggedA8R8G8B8(const Rgba& img)
{
	std::vector<uint8_t> o(kHeader, 0);
	o[0] = 'D', o[1] = 'D', o[2] = 'S', o[3] = ' ';
	PutU32(o, 4, 124);
	PutU32(o, 8, 0x100F);  // CAPS | HEIGHT | WIDTH | PITCH | PIXELFORMAT
	PutU32(o, 12, (uint32_t)img.h);
	PutU32(o, 16, (uint32_t)img.w);
	PutU32(o, 20, (uint32_t)img.w * 4);
	PutU32(o, 28, 1);
	PutU32(o, 76, 32);
	PutU32(o, 80, 0x41);  // RGB | ALPHAPIXELS
	PutU32(o, 88, 32);
	PutU32(o, 92, 0x00FF0000);
	PutU32(o, 96, 0x0000FF00);
	PutU32(o, 100, 0x000000FF);
	PutU32(o, 104, 0xFF000000);
	PutU32(o, 108, 0x1000);  // TEXTURE
	o.reserve(kHeader + img.px.size());
	for (size_t i = 0; i + 3 < img.px.size(); i += 4)
	{
		o.push_back(Q(img.px[i + 2]));
		o.push_back(Q(img.px[i + 1]));
		o.push_back(Q(img.px[i + 0]));
		o.push_back(Q(img.px[i + 3]));
	}
	return o;
}
}  // namespace Vp64UiArt
