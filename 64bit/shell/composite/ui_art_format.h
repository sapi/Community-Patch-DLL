// ui_art_format.h - the on-disk store format and texture hash shared by the x64 UI art generator and the x86 compositor.
// SPDX-License-Identifier: GPL-3.0-or-later
// Header-only, C++14, no Windows headers. A store is one folder: an index (UiArtFmt::IndexHeader, then IndexRecord[count],
// sorted strictly by (hash, w, h, format)) and one file per image (FileHeader, then every level, largest first, tight rows, raw
// RGBA). Version 2: a record names the ORIGINAL's format (27, or BC1/BC2/BC3_TYPELESS 70, 73, 76) and mip count; the file always
// holds 32-bit art (format 27): one level, or the whole chain down to 1x1 when the original has more than one mip.
// Codec (Task 22): 0 stores those levels raw (storedBytes = their sum); 1 stores FilterLevels of them compressed with XPRESS_HUFF
// (storedBytes = the stream's size), then a 4-byte FNV-1a 32 of the stream; ui_art_codec.h checks it, decodes, and checks the
// decoded size against the levels' sum.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace UiArtFmt
{
	const int kSizeCount = 5;
	const int kSizes[kSizeCount] = { 125, 150, 200, 250, 300 };   // percent

	struct IndexHeader { char magic[8]; uint32_t version, pct, count, reserved[3]; };                 // magic "VP64UIA\0", version 2
	struct IndexRecord { uint64_t hash; uint32_t w, h, format, outW, outH; uint16_t mips, reserved; };   // w, h, format, mips: the original's
	struct FileHeader  { char magic[8]; uint32_t version, outW, outH, format; uint16_t codec, levels; uint32_t storedBytes; };  // magic "VP64UIT\0"; format 27; codec 0 raw, 1 filter + XPRESS_HUFF (ui_art_codec.h)

	static_assert(sizeof(IndexHeader) == 32, "IndexHeader is 32 bytes");
	static_assert(sizeof(IndexRecord) == 32, "IndexRecord is 32 bytes");
	static_assert(sizeof(FileHeader) == 32, "FileHeader is 32 bytes");

	const uint32_t kVersion = 2;
	const char kIndexMagic[8] = { 'V', 'P', '6', '4', 'U', 'I', 'A', '\0' };
	const char kFileMagic[8] = { 'V', 'P', '6', '4', 'U', 'I', 'T', '\0' };

	inline bool IsSize(int pct)
	{
		for (int i = 0; i < kSizeCount; ++i)
			if (kSizes[i] == pct) return true;
		return false;
	}

	inline uint32_t OutSize(uint32_t n, int pct) { return (uint32_t)(((uint64_t)n * (uint64_t)pct + 50) / 100); }

	// FNV-1a 64 over w * 4 bytes of each of h rows (rowPitch apart)
	inline uint64_t HashRows(const uint8_t* p, uint32_t rowPitch, uint32_t w, uint32_t h)
	{
		uint64_t x = 0xcbf29ce484222325ull;
		const size_t rowBytes = (size_t)w * 4;
		for (uint32_t y = 0; y < h; ++y)
		{
			const uint8_t* row = p + (size_t)y * rowPitch;
			for (size_t i = 0; i < rowBytes; ++i) { x ^= row[i]; x *= 0x100000001b3ull; }
		}
		return x;
	}

	// FNV-1a 64 over block rows: ceil(w / 4) blocks of blockBytes (8 BC1, 16 BC2 and BC3) in each of ceil(h / 4) rows (rowPitch apart)
	inline uint64_t HashBlocks(const uint8_t* p, uint32_t rowPitch, uint32_t w, uint32_t h, uint32_t blockBytes)
	{
		uint64_t x = 0xcbf29ce484222325ull;
		const uint64_t rowBytes = (uint64_t)((w + 3ull) / 4) * blockBytes;   // 64-bit: no wrap on x86
		const uint32_t rows = (uint32_t)((h + 3ull) / 4);
		for (uint32_t y = 0; y < rows; ++y)
		{
			const uint8_t* row = p + (size_t)y * rowPitch;
			for (uint64_t i = 0; i < rowBytes; ++i) { x ^= row[i]; x *= 0x100000001b3ull; }
		}
		return x;
	}

	// DXGI_FORMAT_R8G8B8A8_TYPELESS, BC1_TYPELESS, BC2_TYPELESS, BC3_TYPELESS: the formats an original may have
	inline bool IsArtFormat(uint32_t f) { return f == 27 || f == 70 || f == 73 || f == 76; }

	// the full mip chain's level count down to 1x1 (0 for an empty image)
	inline uint32_t ChainLevels(uint32_t w, uint32_t h)
	{
		uint32_t n = 0;
		for (uint32_t v = w > h ? w : h; v; v >>= 1) ++n;
		return n;
	}

	// RGBA bytes of one level (level 0 is w x h; each next level halves, to at least 1)
	inline uint64_t LevelBytes(uint32_t w, uint32_t h, uint32_t level)
	{
		uint64_t lw = level < 32 ? (w >> level) : 0, lh = level < 32 ? (h >> level) : 0;
		if (!lw) lw = 1;
		if (!lh) lh = 1;
		return lw * lh * 4;
	}

	// RGBA bytes of levels 0 .. levels - 1 (64-bit: no wrap on x86)
	inline uint64_t ChainBytes(uint32_t w, uint32_t h, uint32_t levels)
	{
		uint64_t n = 0;
		for (uint32_t l = 0; l < levels; ++l) n += LevelBytes(w, h, l);
		return n;
	}

	// ---- codec 1 (Task 22) -----------------------------------------------------------------------------------------------------
	// A codec-1 file is FileHeader, the XPRESS_HUFF stream (storedBytes), then StreamCheck of the stream (4 bytes, little-endian).
	// XPRESS_HUFF has no check of its own: most single flipped bytes still decode to the right length with wrong pixels.
	const uint32_t kStreamCheckBytes = 4;
	// FNV-1a 32 over n bytes: any one changed byte changes it (each step is a bijection of the state)
	inline uint32_t StreamCheck(const uint8_t* p, size_t n)
	{
		uint32_t x = 0x811c9dc5u;
		for (size_t i = 0; i < n; ++i) { x ^= p[i]; x *= 0x01000193u; }
		return x;
	}

	// ---- codec 1's filter: pure byte functions, the same copy on both sides ----------------------------------------
	// FilterLevels: raw holds `levels` levels of a w x h chain (tight RGBA rows, largest first); out (the same ChainBytes) gets, for
	// each level in file order, its planes R, G, B, A, each the level's rows in order with every byte replaced by cur - left
	// (mod 256; left = 0 for a row's first pixel). UnfilterLevels is its exact inverse. raw and out must not overlap.
	inline void FilterLevels(const uint8_t* raw, uint8_t* out, uint32_t w, uint32_t h, uint32_t levels)
	{
		for (uint32_t l = 0; l < levels; ++l)
		{
			const size_t lw = (size_t)(LevelBytes(w, 1, l) / 4), lh = (size_t)(LevelBytes(1, h, l) / 4), plane = lw * lh;
			for (size_t y = 0; y < lh; ++y)
			{
				const uint8_t* row = raw + y * lw * 4;
				uint8_t* o0 = out + y * lw; uint8_t* o1 = o0 + plane; uint8_t* o2 = o1 + plane; uint8_t* o3 = o2 + plane;
				uint8_t r = 0, g = 0, b = 0, a = 0;
				for (size_t x = 0; x < lw; ++x, row += 4)
				{
					o0[x] = (uint8_t)(row[0] - r); o1[x] = (uint8_t)(row[1] - g); o2[x] = (uint8_t)(row[2] - b); o3[x] = (uint8_t)(row[3] - a);
					r = row[0]; g = row[1]; b = row[2]; a = row[3];
				}
			}
			raw += plane * 4;
			out += plane * 4;
		}
	}
	inline void UnfilterLevels(const uint8_t* filtered, uint8_t* out, uint32_t w, uint32_t h, uint32_t levels)
	{
		for (uint32_t l = 0; l < levels; ++l)
		{
			const size_t lw = (size_t)(LevelBytes(w, 1, l) / 4), lh = (size_t)(LevelBytes(1, h, l) / 4), plane = lw * lh;
			for (size_t y = 0; y < lh; ++y)
			{
				uint8_t* row = out + y * lw * 4;
				const uint8_t* f0 = filtered + y * lw; const uint8_t* f1 = f0 + plane; const uint8_t* f2 = f1 + plane; const uint8_t* f3 = f2 + plane;
				uint8_t r = 0, g = 0, b = 0, a = 0;
				for (size_t x = 0; x < lw; ++x, row += 4)
				{
					r = (uint8_t)(r + f0[x]); g = (uint8_t)(g + f1[x]); b = (uint8_t)(b + f2[x]); a = (uint8_t)(a + f3[x]);
					row[0] = r; row[1] = g; row[2] = b; row[3] = a;
				}
			}
			filtered += plane * 4;
			out += plane * 4;
		}
	}

	inline void FileName(char out[48], uint64_t hash, uint32_t w, uint32_t h)
	{
		snprintf(out, 48, "%016llx_%ux%u.uia", (unsigned long long)hash, (unsigned)w, (unsigned)h);
	}

	inline bool Fail(const char** err, const char* why) { if (err) *err = why; return false; }

	inline bool Less(const IndexRecord& a, const IndexRecord& b)
	{
		if (a.hash != b.hash) return a.hash < b.hash;
		if (a.w != b.w) return a.w < b.w;
		if (a.h != b.h) return a.h < b.h;
		return a.format < b.format;
	}

	// *recs points into data (x86 and x64 read the 8-byte fields unaligned without trouble)
	inline bool ParseIndex(const uint8_t* data, size_t n, IndexHeader* hdr, const IndexRecord** recs, const char** err)
	{
		if (!data || n < sizeof(IndexHeader)) return Fail(err, "index: too short");
		IndexHeader h;
		memcpy(&h, data, sizeof h);
		if (memcmp(h.magic, kIndexMagic, 8) != 0) return Fail(err, "index: bad magic");
		if (h.version != kVersion) return Fail(err, "index: bad version");
		if (!IsSize((int)h.pct)) return Fail(err, "index: bad size");
		if ((uint64_t)n != 32ull + 32ull * h.count) return Fail(err, "index: size does not match the count");   // 64-bit: no wrap on x86
		const IndexRecord* r = (const IndexRecord*)(data + sizeof(IndexHeader));
		for (uint32_t i = 0; i < h.count; ++i)
		{
			IndexRecord a;
			memcpy(&a, &r[i], sizeof a);
			if (!IsArtFormat(a.format)) return Fail(err, "index: bad format");
			if (a.mips < 1 || a.mips > ChainLevels(a.w, a.h)) return Fail(err, "index: bad mip count");
			if (a.outW != OutSize(a.w, (int)h.pct) || a.outH != OutSize(a.h, (int)h.pct)) return Fail(err, "index: wrong output size");
			if (i)
			{
				IndexRecord b;
				memcpy(&b, &r[i - 1], sizeof b);
				if (!Less(b, a)) return Fail(err, "index: not sorted");
			}
		}
		if (hdr) *hdr = h;
		if (recs) *recs = r;
		return true;
	}

	// The record with this key, or null. Records are read with memcpy (recs may point into an unaligned buffer): callers copy the
	// result out with memcpy too.
	inline const IndexRecord* Find(const IndexRecord* recs, uint32_t count, uint64_t hash, uint32_t w, uint32_t h, uint32_t format)
	{
		if (!recs) return nullptr;
		IndexRecord key = {};
		key.hash = hash; key.w = w; key.h = h; key.format = format;
		uint32_t lo = 0, hi = count;
		while (lo < hi)
		{
			const uint32_t mid = lo + (hi - lo) / 2;
			IndexRecord m;
			memcpy(&m, &recs[mid], sizeof m);
			if (Less(m, key)) lo = mid + 1;
			else hi = mid;
		}
		if (lo < count)
		{
			IndexRecord m;
			memcpy(&m, &recs[lo], sizeof m);
			if (!Less(key, m)) return &recs[lo];
		}
		return nullptr;
	}

	inline bool ParseFileHeader(const uint8_t* data, size_t n, const IndexRecord& want, FileHeader* out, const char** err)
	{
		if (!data || n < sizeof(FileHeader)) return Fail(err, "file: too short");
		FileHeader f;
		memcpy(&f, data, sizeof f);
		if (memcmp(f.magic, kFileMagic, 8) != 0) return Fail(err, "file: bad magic");
		if (f.version != kVersion) return Fail(err, "file: bad version");
		if (f.outW != want.outW || f.outH != want.outH) return Fail(err, "file: wrong size");
		if (f.format != 27) return Fail(err, "file: wrong format");   // the substitute is always 32-bit
		if (f.codec != 0 && f.codec != 1) return Fail(err, "file: unsupported codec");
		const uint32_t levels = want.mips > 1 ? ChainLevels(f.outW, f.outH) : 1;
		if (f.levels != levels) return Fail(err, "file: wrong level count");
		const uint64_t bytes = ChainBytes(f.outW, f.outH, levels);   // 64-bit: no wrap
		// codec 0: the raw levels; codec 1 (ui_art_codec.h): a stream of exactly storedBytes and its 4-byte check, decoded to `bytes`
		// by DecodeBody
		const uint64_t body = (uint64_t)(n - sizeof(FileHeader));
		if (f.codec == 0 ? ((uint64_t)f.storedBytes != bytes || body != bytes)
		                 : (f.storedBytes == 0 || (uint64_t)f.storedBytes + kStreamCheckBytes != body))
			return Fail(err, "file: stored size mismatch");
		if (out) *out = f;
		return true;
	}
}
