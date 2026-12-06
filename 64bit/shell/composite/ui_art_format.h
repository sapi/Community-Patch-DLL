// ui_art_format.h - the on-disk store format and texture hash shared by the x64 UI art generator and the x86 compositor.
// SPDX-License-Identifier: GPL-3.0-or-later
// Header-only, C++14, no Windows headers. A store is one folder: an index (UiArtFmt::IndexHeader, then IndexRecord[count],
// sorted strictly by (hash, w, h, format)) and one file per image (FileHeader, then outW * outH * 4 raw RGBA bytes).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace UiArtFmt
{
	const int kSizeCount = 5;
	const int kSizes[kSizeCount] = { 125, 150, 200, 250, 300 };   // percent

	struct IndexHeader { char magic[8]; uint32_t version, pct, count, reserved[3]; };                 // magic "VP64UIA\0", version 1
	struct IndexRecord { uint64_t hash; uint32_t w, h, format, outW, outH, reserved; };
	struct FileHeader  { char magic[8]; uint32_t version, outW, outH, format, codec, storedBytes; };  // magic "VP64UIT\0"; codec 0 raw, 1 XPRESS_HUFF (reserved)

	static_assert(sizeof(IndexHeader) == 32, "IndexHeader is 32 bytes");
	static_assert(sizeof(IndexRecord) == 32, "IndexRecord is 32 bytes");
	static_assert(sizeof(FileHeader) == 32, "FileHeader is 32 bytes");

	const uint32_t kVersion = 1;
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
		if (f.format != want.format) return Fail(err, "file: wrong format");
		if (f.codec != 0) return Fail(err, "file: unsupported codec");
		const uint64_t bytes = (uint64_t)f.outW * f.outH * 4;   // 64-bit: no wrap
		if ((uint64_t)f.storedBytes != bytes || (uint64_t)(n - sizeof(FileHeader)) != bytes) return Fail(err, "file: stored size mismatch");
		if (out) *out = f;
		return true;
	}
}
