// ui_art_test.cpp - unit test of composite/ui_art_format.h (the UI art store format and texture hash) and composite/ui_art.cpp
// (the compositor's art switch, on WARP D3D11 devices). Written 2026-12-06 for this repository (GPL-3.0-or-later). Synthetic data
// only; started by shell/tests/test_ui_art.py on the tests' hidden desktop.
// Sections: format (sizes, hash and its parity vector, index and file header parsing, lookup, file names); then the art switch,
// each on a synthetic store under <scratch>\<section>\<a non-ASCII folder, kStoreLeaf>: pick, record, notrecorded, reused, viewonly, held, bindargs, written,
// rebind, shadow, otherdevice, damaged, thread, late, early (recognition at first bind: textures made before the switch loaded),
// earlycap (the bind queue's cap), bc (block-compressed originals), mipchain (mipped originals), audit (the map-draw audit),
// queuedwrite (a write to a texture waiting for its check), misses (Task 21: the miss list at UI draws and the audit with a second UI
// vertex shader, through ui_scale.cpp's real UI-draw test), missestwin (Task 23: a twin's draw with vertex-shader constant buffers is a
// UI draw; the audit line described outside g_cs); codec (Task 22: codec 1's filter, its golden layout, the codec round
// trip and the reader's negatives, no device) and codec1 (codec-1 stores on WARP: the same pixels as codec 0, damaged files,
// Cabinet missing); pipeline (Task 24: ui_art_pipeline.h's order, reservations, stop and pool, no device) and threads (threaded
// switches: the same substitutes as a serial one, damaged files, Cabinet missing, the buffers released, the game letting go of
// textures during the load, a stop, the switch off afterwards); workerfail (fix round 1: exceptions and a failed allocation on a
// decode thread fail only their texture; UiArt_ResetForTest puts the Task 24 hooks back).
// Usage: ui_art_test.exe <scratch folder> [--expect-fail]. Prints "ui_art_test: <section>: done" per section and
// "ui_art_test: OK <n> checks" with exit 0, or every failed check and exit 1; exit 2 without the scratch folder.
// --expect-fail adds one check that must fail (the runner's own negative).
#include <windows.h>
#include <d3d11.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <new>
#include <thread>
#include <vector>
#include "ui_art_format.h"
#include "ui_art_codec.h"
#include "ui_art_pipeline.h"
#include "ui_art.h"
#include "ui_scale.h"   // the UI-draw test the miss list and the audit use (UiBias_IsUiDraw), linked in (Task 21)
#include "VSFullscreen.h"
#include "VSGrid.h"
#include "PSHostUi.h"
#include "PSMipProbe.h"

static int g_checks, g_fails;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// shared with the x64 generator's test: 3x2 pixels, bytes i*37+11 mod 256, row pitch 16
static const uint64_t kParityHash = 0xebbc7cf685f1e2f5ull;

typedef std::vector<uint8_t> Bytes;

static Bytes MakeIndex(uint32_t pct, const std::vector<UiArtFmt::IndexRecord>& recs)
{
	UiArtFmt::IndexHeader h = {};
	memcpy(h.magic, UiArtFmt::kIndexMagic, 8);
	h.version = 2; h.pct = pct; h.count = (uint32_t)recs.size();
	Bytes b(32 + 32 * recs.size());
	memcpy(&b[0], &h, 32);
	if (!recs.empty()) memcpy(&b[32], &recs[0], 32 * recs.size());
	return b;
}

static UiArtFmt::IndexRecord Rec(uint64_t hash, uint32_t w, uint32_t h, uint32_t pct, uint32_t format = 27, uint32_t mips = 1)
{
	UiArtFmt::IndexRecord r = {};
	r.hash = hash; r.w = w; r.h = h; r.format = format; r.mips = (uint16_t)mips;
	r.outW = UiArtFmt::OutSize(w, (int)pct); r.outH = UiArtFmt::OutSize(h, (int)pct);
	return r;
}

static Bytes MakeFile(const UiArtFmt::IndexRecord& r, uint32_t codec, uint32_t storedBytes, size_t payload)
{
	UiArtFmt::FileHeader f = {};
	memcpy(f.magic, UiArtFmt::kFileMagic, 8);
	f.version = 2; f.outW = r.outW; f.outH = r.outH; f.format = 27; f.codec = (uint16_t)codec; f.storedBytes = storedBytes;
	f.levels = (uint16_t)(r.mips > 1 ? UiArtFmt::ChainLevels(r.outW, r.outH) : 1);
	Bytes b(32 + payload);
	memcpy(&b[0], &f, 32);
	return b;
}

static bool Parse(const Bytes& b, const char** err)
{
	UiArtFmt::IndexHeader h; const UiArtFmt::IndexRecord* r = nullptr;
	return UiArtFmt::ParseIndex(b.data(), b.size(), &h, &r, err);
}

static void TestFormat()
{
	using namespace UiArtFmt;
	CHECK(sizeof(IndexHeader) == 32 && sizeof(IndexRecord) == 32 && sizeof(FileHeader) == 32);
	CHECK(OutSize(45, 150) == 68 && OutSize(45, 125) == 56 && OutSize(64, 200) == 128 && OutSize(22, 250) == 55);
	CHECK(OutSize(0xffffffffu, 300) == (uint32_t)(((uint64_t)0xffffffffu * 300 + 50) / 100));   // no 32-bit wrap
	CHECK(IsSize(150) && !IsSize(175) && !IsSize(100));
	CHECK(kSizeCount == 5 && sizeof kSizes / sizeof kSizes[0] == (size_t)kSizeCount);
	for (int i = 0; i < kSizeCount; ++i) CHECK(IsSize(kSizes[i]));
	CHECK(!IsSize(0) && !IsSize(-150) && !IsSize(301));

	// hash
	uint8_t vec[32], vecTight[24];
	for (int i = 0; i < 32; ++i) vec[i] = (uint8_t)(i * 37 + 11);
	for (int y = 0; y < 2; ++y) memcpy(vecTight + y * 12, vec + y * 16, 12);
	CHECK(HashRows(vec, 16, 3, 2) == kParityHash);
	CHECK(HashRows(vec, 16, 3, 2) == HashRows(vecTight, 12, 3, 2));   // padding ignored
	CHECK(HashRows(vec, 16, 3, 2) != HashRows(vec, 16, 3, 1));
	CHECK(HashRows(vec, 16, 0, 0) == 0xcbf29ce484222325ull);          // empty = the offset basis
	uint8_t one[4] = { 0, 0, 0, 0 };
	CHECK(HashRows(one, 4, 1, 1) == ((((0xcbf29ce484222325ull * 0x100000001b3ull) * 0x100000001b3ull) * 0x100000001b3ull) * 0x100000001b3ull));   // x ^= 0 each byte
	Bytes vec2(vec, vec + 32);
	vec2[13] ^= 1;   // a padding byte (row 0, byte 13 of 16): not hashed
	CHECK(HashRows(vec2.data(), 16, 3, 2) == kParityHash);
	vec2[5] ^= 1;    // a pixel byte
	CHECK(HashRows(vec2.data(), 16, 3, 2) != kParityHash);

	// file names
	char name[48];
	FileName(name, 0x1234, 45, 45);
	CHECK(!strcmp(name, "0000000000001234_45x45.uia"));
	FileName(name, 0xfedcba9876543210ull, 1024, 8);
	CHECK(!strcmp(name, "fedcba9876543210_1024x8.uia"));

	// ParseIndex
	const char* err = nullptr;
	std::vector<IndexRecord> good = { Rec(5, 45, 45, 150), Rec(5, 45, 46, 150), Rec(5, 46, 1, 150), Rec(9, 8, 8, 150, 27), Rec(9, 8, 8, 150, 70) };
	Bytes gi = MakeIndex(150, good);
	IndexHeader hdr = {}; const IndexRecord* recs = nullptr;
	CHECK(ParseIndex(gi.data(), gi.size(), &hdr, &recs, &err) && hdr.count == 5 && hdr.pct == 150 && recs && recs->hash == 5);
	CHECK(ParseIndex(gi.data(), gi.size(), nullptr, nullptr, nullptr));   // outputs optional
	CHECK(MakeIndex(150, {}).size() == 32 && Parse(MakeIndex(150, {}), &err));   // an empty store is fine
	for (int p = 0; p < kSizeCount; ++p) CHECK(Parse(MakeIndex((uint32_t)kSizes[p], { Rec(1, 45, 45, (uint32_t)kSizes[p]) }), &err));

	err = nullptr;
	Bytes bad = gi; bad[0] = 'X';
	CHECK(!Parse(bad, &err) && err);
	bad = gi; bad[7] = 'A';   // magic's NUL replaced
	CHECK(!Parse(bad, &err));
	bad = gi; bad[8] = 3;     // version 3
	CHECK(!Parse(bad, &err));
	err = nullptr;
	CHECK(!Parse(MakeIndex(175, { Rec(1, 45, 45, 175) }), &err) && err);
	CHECK(!Parse(MakeIndex(100, { Rec(1, 45, 45, 100) }), &err));
	bad = gi; bad.pop_back();
	err = nullptr;
	CHECK(!Parse(bad, &err) && err);
	bad = gi; bad.push_back(0);
	CHECK(!Parse(bad, &err));
	CHECK(!Parse(Bytes(gi.begin(), gi.begin() + 16), &err));   // shorter than the header
	CHECK(!UiArtFmt::ParseIndex(nullptr, 0, &hdr, &recs, &err));
	std::vector<IndexRecord> order = good; std::swap(order[0], order[1]);
	CHECK(!Parse(MakeIndex(150, order), &err));
	order = good; order[1] = order[0];   // a duplicate key is not sorted either
	CHECK(!Parse(MakeIndex(150, order), &err));
	order = good; std::swap(order[3], order[4]);   // only the format out of order
	CHECK(!Parse(MakeIndex(150, order), &err));
	order = good; order[2].outW += 1;
	CHECK(!Parse(MakeIndex(150, order), &err));
	order = good; order[2].outH -= 1;
	CHECK(!Parse(MakeIndex(150, order), &err));
	CHECK(!Parse(MakeIndex(200, good), &err));   // sizes of 150 under a 200 header
	// a count that wraps 32 + 32 * count on x86 (0x08000001 * 32 = 0x100000020 -> 0x20)
	Bytes wrap(64, 0);
	{
		IndexHeader h = {};
		memcpy(h.magic, kIndexMagic, 8);
		h.version = 2; h.pct = 150; h.count = 0x08000001u;
		memcpy(&wrap[0], &h, 32);
		IndexRecord r = Rec(1, 45, 45, 150);
		memcpy(&wrap[32], &r, 32);
	}
	err = nullptr;
	CHECK(!Parse(wrap, &err) && err);

	// Find
	for (size_t i = 0; i < good.size(); ++i)
	{
		const IndexRecord* f = Find(&good[0], (uint32_t)good.size(), good[i].hash, good[i].w, good[i].h, good[i].format);
		CHECK(f == &good[i]);
	}
	CHECK(!Find(&good[0], 5, 5, 45, 47, 27));
	CHECK(!Find(&good[0], 5, 4, 45, 45, 27));
	CHECK(!Find(&good[0], 5, 10, 8, 8, 27));
	CHECK(!Find(&good[0], 5, 9, 8, 8, 29));
	CHECK(!Find(&good[0], 5, 5, 45, 45, 70));
	CHECK(!Find(&good[0], 0, 5, 45, 45, 27));
	CHECK(!Find(nullptr, 0, 5, 45, 45, 27));

	// ParseFileHeader
	const IndexRecord want = Rec(5, 45, 45, 150);   // 68 x 68
	const size_t px = 68 * 68 * 4;
	FileHeader fh = {};
	Bytes file = MakeFile(want, 0, (uint32_t)px, px);
	err = nullptr;
	CHECK(ParseFileHeader(file.data(), file.size(), want, &fh, &err) && fh.outW == 68 && fh.outH == 68 && fh.storedBytes == px);
	CHECK(ParseFileHeader(file.data(), file.size(), want, nullptr, nullptr));
	err = nullptr;
	file[0] = 'X';
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err) && err);
	file = MakeFile(want, 0, (uint32_t)px, px); file[8] = 3;
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px);
	IndexRecord wrongW = want; wrongW.outW = 69;
	CHECK(!ParseFileHeader(file.data(), file.size(), wrongW, &fh, &err));
	IndexRecord wrongH = want; wrongH.outH = 69;
	CHECK(!ParseFileHeader(file.data(), file.size(), wrongH, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px); file[20] = 76;   // the substitute's format is always 27
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px);
	file = MakeFile(want, 1, 100, 104);   // codec 1 (Task 22): a stream of storedBytes, then its 4-byte check
	CHECK(ParseFileHeader(file.data(), file.size(), want, &fh, &err) && fh.codec == 1 && fh.storedBytes == 100);
	file = MakeFile(want, 1, 101, 104);   // storedBytes larger than the file holds
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 1, 99, 104);    // storedBytes smaller than the stream
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 1, 0, 4);       // no stream
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 1, 100, 100);   // no check after the stream
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 2, (uint32_t)px, px);   // codec 2 is not a codec
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 2, 100, 104);
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px - 4, px);   // storedBytes mismatch
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px - 4);   // short payload
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px + 4);   // long payload
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	CHECK(!ParseFileHeader(file.data(), 16, want, &fh, &err));
	CHECK(!ParseFileHeader(nullptr, 0, want, &fh, &err));
	// outW * outH * 4 wraps in 32 bits (0x10000 * 0x10000 * 4): a small buffer must not pass
	IndexRecord huge = want; huge.outW = huge.outH = 0x10000;
	file = MakeFile(huge, 0, 0, 0);   // storedBytes 0 = the wrapped product
	CHECK(!ParseFileHeader(file.data(), file.size(), huge, &fh, &err));
	// version 2: a 1-mip RGBA record, a BC3 record and a mipped record all parse; each negative is refused
	{
		const std::vector<IndexRecord> ok = { Rec(1, 16, 16, 150, 27, 1), Rec(2, 16, 16, 150, 76, 1), Rec(3, 16, 16, 150, 70, 5), Rec(4, 16, 16, 150, 73, 3) };
		CHECK(Parse(MakeIndex(150, ok), &err));
		err = nullptr;
		CHECK(!Parse(MakeIndex(150, { Rec(1, 16, 16, 150, 28, 1) }), &err) && err);      // not an art format
		CHECK(!Parse(MakeIndex(150, { Rec(1, 16, 16, 150, 0, 1) }), &err));
		CHECK(!Parse(MakeIndex(150, { Rec(1, 16, 16, 150, 27, 0) }), &err));             // mips 0
		CHECK(!Parse(MakeIndex(150, { Rec(1, 16, 16, 150, 27, 6) }), &err));             // the chain of 16 x 16 is 5 levels
		CHECK(Parse(MakeIndex(150, { Rec(1, 16, 16, 150, 27, 5) }), &err));
		CHECK(!Parse(MakeIndex(150, { Rec(1, 64, 3, 150, 76, 8) }), &err));              // the larger side counts: 7
		CHECK(Parse(MakeIndex(150, { Rec(1, 64, 3, 150, 76, 7) }), &err));
		Bytes old = MakeIndex(150, ok); old[8] = 1;                                       // a version 1 index
		CHECK(!Parse(old, &err));
	}
	// IsArtFormat, ChainLevels, LevelBytes
	CHECK(IsArtFormat(27) && IsArtFormat(70) && IsArtFormat(73) && IsArtFormat(76) && !IsArtFormat(28) && !IsArtFormat(0) && !IsArtFormat(71));
	CHECK(ChainLevels(1, 1) == 1 && ChainLevels(45, 45) == 6 && ChainLevels(64, 3) == 7 && ChainLevels(0xffffffffu, 1) == 32 && ChainLevels(0, 0) == 0);
	CHECK(LevelBytes(5, 3, 0) == 60 && LevelBytes(5, 3, 1) == 8 && LevelBytes(5, 3, 2) == 4 && LevelBytes(5, 3, 31) == 4 && LevelBytes(5, 3, 40) == 4);
	CHECK(LevelBytes(0x10000, 0x10000, 0) == 0x10000ull * 0x10000ull * 4);   // no 32-bit wrap
	// HashBlocks: pinned from a Python standard library FNV over the same bytes (byte i = i * 37 + 11 mod 256)
	{
		uint8_t v[64];
		for (int i = 0; i < 64; ++i) v[i] = (uint8_t)(i * 37 + 11);
		CHECK(HashBlocks(v, 16, 8, 4, 8) == 0xabe96772d4e34c95ull);     // BC1, one row of 2 blocks
		CHECK(HashBlocks(v, 32, 8, 4, 16) == 0x98005e0e1048b9c5ull);    // BC3
		CHECK(HashBlocks(v, 32, 5, 4, 16) == 0x98005e0e1048b9c5ull);    // 5 wide is still 2 blocks
		CHECK(HashBlocks(v, 24, 8, 5, 8) == 0x036aa717866c1f85ull);     // 2 block rows, 8 bytes of padding per row ignored
		CHECK(HashBlocks(v, 16, 8, 4, 8) != HashBlocks(v, 16, 8, 4, 16));
		CHECK(HashBlocks(v, 16, 0, 0, 8) == 0xcbf29ce484222325ull);     // empty = the offset basis
	}
	// version 2 files: one level, a BC3 original stored as 32-bit art, and the whole chain for a mipped record
	{
		const IndexRecord rgba = Rec(1, 16, 16, 150), bc3 = Rec(2, 16, 16, 150, 76), mip = Rec(3, 16, 16, 150, 70, 5);   // 24 x 24 out
		const size_t one = (size_t)LevelBytes(24, 24, 0);
		size_t chain = 0;
		for (uint32_t l = 0; l < ChainLevels(24, 24); ++l) chain += (size_t)LevelBytes(24, 24, l);
		CHECK(chain == (576 + 144 + 36 + 9 + 1) * 4);
		FileHeader fh = {};
		Bytes f = MakeFile(rgba, 0, (uint32_t)one, one);
		CHECK(ParseFileHeader(f.data(), f.size(), rgba, &fh, &err) && fh.levels == 1 && fh.format == 27);
		f = MakeFile(bc3, 0, (uint32_t)one, one);
		CHECK(ParseFileHeader(f.data(), f.size(), bc3, &fh, &err));
		f = MakeFile(mip, 0, (uint32_t)chain, chain);
		CHECK(ParseFileHeader(f.data(), f.size(), mip, &fh, &err) && fh.levels == ChainLevels(24, 24) && fh.storedBytes == chain);
		// negatives: levels against the record, stored bytes against the levels, a short payload
		f = MakeFile(mip, 0, (uint32_t)one, one);                    // level 0 only, for a mipped record
		{ const uint16_t n = 1; memcpy(&f[26], &n, 2); }
		CHECK(!ParseFileHeader(f.data(), f.size(), mip, &fh, &err));
		f = MakeFile(mip, 0, (uint32_t)chain, chain);                 // a chain, for a 1-mip record
		CHECK(!ParseFileHeader(f.data(), f.size(), rgba, &fh, &err));
		f = MakeFile(mip, 0, (uint32_t)chain, chain);                 // one level too few
		{ const uint16_t n = 4; memcpy(&f[26], &n, 2); }
		CHECK(!ParseFileHeader(f.data(), f.size(), mip, &fh, &err));
		f = MakeFile(mip, 0, (uint32_t)chain, chain - 4);
		CHECK(!ParseFileHeader(f.data(), f.size(), mip, &fh, &err));
		f = MakeFile(mip, 0, (uint32_t)chain - 4, chain);
		CHECK(!ParseFileHeader(f.data(), f.size(), mip, &fh, &err));
	}
	printf("ui_art_test: format: done\n");
}

// ---- codec 1 (Task 22): the filter, its golden layout, the codec round trip and the reader's negatives (no device) ----------
static Bytes Lcg(size_t n, uint32_t seed)
{
	Bytes b(n);
	uint32_t x = seed * 2654435761u + 1;
	for (size_t i = 0; i < n; ++i) { x = x * 1664525u + 1013904223u; b[i] = (uint8_t)(x >> 24); }
	return b;
}
static Bytes Smooth(uint32_t w, uint32_t h, uint32_t levels)
{
	Bytes b;
	for (uint32_t l = 0; l < levels; ++l)
	{
		const uint32_t lw = (std::max)(1u, w >> l), lh = (std::max)(1u, h >> l);
		for (uint32_t y = 0; y < lh; ++y)
			for (uint32_t x = 0; x < lw; ++x)
			{
				b.push_back((uint8_t)(x * 255 / lw)); b.push_back((uint8_t)(y * 255 / lh));
				b.push_back((uint8_t)((x + y) * 127 / (lw + lh))); b.push_back((uint8_t)(255 - x * 64 / lw));
			}
	}
	return b;
}
static bool RoundTrips(const Bytes& raw, uint32_t w, uint32_t h, uint32_t levels)
{
	if ((uint64_t)raw.size() != UiArtFmt::ChainBytes(w, h, levels)) return false;
	Bytes f(raw.size(), 0xcd), back(raw.size(), 0xab);
	UiArtFmt::FilterLevels(raw.data(), f.data(), w, h, levels);
	UiArtFmt::UnfilterLevels(f.data(), back.data(), w, h, levels);
	return back == raw;
}
static const UiArtCodec::Api* SystemCodec()
{
	static UiArtCodec::Api a;
	static const bool ok = UiArtCodec::LoadSystem(&a);
	return ok ? &a : nullptr;
}
// a codec-1 body of `bytes` exactly as given (no filter): the stream and its check; storedBytes into *stored
static Bytes RawStream(const Bytes& bytes, uint32_t* stored)
{
	Bytes b(bytes.size() + 4096);
	const size_t n = SystemCodec() ? UiArtCodec::Compress(*SystemCodec(), bytes.data(), bytes.size(), b.data(), b.size()) : 0;
	b.resize(n);
	const uint32_t c = UiArtFmt::StreamCheck(b.data(), n);
	b.insert(b.end(), (const uint8_t*)&c, (const uint8_t*)&c + 4);
	*stored = (uint32_t)n;
	return b;
}

static void TestCodecPure()
{
	using namespace UiArtFmt;
	CHECK(ChainBytes(24, 24, 5) == (576 + 144 + 36 + 9 + 1) * 4 && ChainBytes(5, 3, 1) == 60 && ChainBytes(5, 3, 0) == 0);
	// golden: the filter's byte layout, pinned (the same vectors as the x64 generator's test)
	{
		const uint8_t px[16] = { 10, 20, 30, 40, 15, 18, 30, 50, 0, 255, 1, 2, 1, 0, 1, 2 };
		const uint8_t want[16] = { 10, 5, 0, 1, 20, 254, 255, 1, 30, 0, 1, 0, 40, 10, 2, 0 };
		uint8_t got[16] = {}, back[16] = {};
		FilterLevels(px, got, 2, 2, 1);
		CHECK(!memcmp(got, want, 16));
		UnfilterLevels(want, back, 2, 2, 1);
		CHECK(!memcmp(back, px, 16));
		const uint8_t cpx[12] = { 1, 2, 3, 4, 5, 7, 9, 11, 100, 101, 102, 103 };
		const uint8_t cwant[12] = { 1, 4, 2, 5, 3, 6, 4, 7, 100, 101, 102, 103 };
		uint8_t cgot[12] = {};
		FilterLevels(cpx, cgot, 2, 1, 2);
		CHECK(!memcmp(cgot, cwant, 12));
		const uint8_t a1[1] = { 'a' };
		CHECK(StreamCheck(a1, 0) == 0x811c9dc5u && StreamCheck(a1, 1) == 0xe40c292cu);
	}
	// round trips: 1x1, 1xN, Nx1, odd sizes, full chains down to 1x1, random, constant and smooth images
	const uint32_t dims[][2] = { { 1, 1 }, { 1, 7 }, { 7, 1 }, { 5, 3 }, { 13, 9 }, { 64, 3 }, { 3, 64 }, { 33, 17 } };
	uint32_t seed = 1;
	for (const auto& d : dims)
		for (uint32_t levels : { 1u, ChainLevels(d[0], d[1]) })
		{
			const size_t n = (size_t)ChainBytes(d[0], d[1], levels);
			CHECK(RoundTrips(Lcg(n, seed++), d[0], d[1], levels));
			CHECK(RoundTrips(Bytes(n, 0x7f), d[0], d[1], levels));
			CHECK(RoundTrips(Smooth(d[0], d[1], levels), d[0], d[1], levels));
		}

	// the codec through x86 Cabinet.dll: byte-identical, more than 3x smaller for a smooth image; noise is not smaller
	const UiArtCodec::Api* api = SystemCodec();
	CHECK(api && UiArtCodec::CanEncode(api));
	if (!api) { printf("ui_art_test: codec: done\n"); return; }
	const uint32_t w = 120, h = 80, levels = ChainLevels(w, h);
	const Bytes raw = Smooth(w, h, levels);
	Bytes body;
	CHECK(UiArtCodec::Encode(api, raw.data(), raw.size(), w, h, levels, &body) == UiArtCodec::ENC_CODEC1 && body.size() * 3 < raw.size());
	FileHeader f = {};
	f.outW = w; f.outH = h; f.codec = 1; f.levels = (uint16_t)levels; f.storedBytes = (uint32_t)(body.size() - kStreamCheckBytes);
	Bytes out(raw.size()), scratch(raw.size());
	const char* err = nullptr;
	CHECK(body.size() > kStreamCheckBytes && UiArtCodec::DecodeBody(api, f, body.data(), body.size(), out.data(), scratch.data(), &err) && out == raw);
	const Bytes noise = Lcg((size_t)ChainBytes(64, 64, 1), 9);
	Bytes nb;
	CHECK(UiArtCodec::Encode(api, noise.data(), noise.size(), 64, 64, 1, &nb) == UiArtCodec::ENC_NOT_SMALLER && nb.empty());
	if (body.size() <= kStreamCheckBytes + 16) { printf("ui_art_test: codec: done\n"); return; }

	// the reader's negatives: each a clean false
	err = nullptr;
	{   // a truncated stream (its check made to match, so the decompressor itself sees it short)
		Bytes cut = body;
		FileHeader g = f;
		cut.resize(cut.size() - kStreamCheckBytes - 9);
		g.storedBytes = (uint32_t)cut.size();
		const uint32_t c = StreamCheck(cut.data(), cut.size());
		cut.insert(cut.end(), (const uint8_t*)&c, (const uint8_t*)&c + 4);
		CHECK(!UiArtCodec::DecodeBody(api, g, cut.data(), cut.size(), out.data(), scratch.data(), &err) && err);
	}
	bool allFlipsRefused = true;   // one byte flipped anywhere in the stream or its check
	for (size_t i = 0; i < body.size(); i += 1 + body.size() / 61)
	{
		Bytes bad = body;
		bad[i] ^= 0x40;
		allFlipsRefused = allFlipsRefused && !UiArtCodec::DecodeBody(api, f, bad.data(), bad.size(), out.data(), scratch.data(), &err);
	}
	{ Bytes bad = body; bad.back() ^= 1; allFlipsRefused = allFlipsRefused && !UiArtCodec::DecodeBody(api, f, bad.data(), bad.size(), out.data(), scratch.data(), &err); }
	CHECK(allFlipsRefused);
	{   // storedBytes larger than the body holds, and smaller than the stream
		FileHeader g = f; g.storedBytes += 1;
		CHECK(!UiArtCodec::DecodeBody(api, g, body.data(), body.size(), out.data(), scratch.data(), &err));
		g = f; g.storedBytes -= 1;
		CHECK(!UiArtCodec::DecodeBody(api, g, body.data(), body.size(), out.data(), scratch.data(), &err));
	}
	{   // a stream that decodes to fewer, or more, bytes than the levels hold (its check valid: only the decoded size is wrong)
		const size_t one = (size_t)ChainBytes(16, 16, 1);
		FileHeader g = {};
		g.outW = 16; g.outH = 16; g.codec = 1; g.levels = 1;
		Bytes o(one), sc(one);
		uint32_t st = 0;
		const Bytes img = Smooth(16, 16, 1);
		Bytes s1 = RawStream(img, &st);
		g.storedBytes = st;
		CHECK(UiArtCodec::DecodeBody(api, g, s1.data(), s1.size(), o.data(), sc.data(), &err));   // the control: exactly the size
		Bytes s2 = RawStream(Bytes(img.begin(), img.end() - 4), &st);
		g.storedBytes = st;
		CHECK(!UiArtCodec::DecodeBody(api, g, s2.data(), s2.size(), o.data(), sc.data(), &err));
		Bytes large = img;
		large.resize(large.size() + 64, 3);
		Bytes s3 = RawStream(large, &st);
		g.storedBytes = st;
		CHECK(!UiArtCodec::DecodeBody(api, g, s3.data(), s3.size(), o.data(), sc.data(), &err));
	}
	{   // codec 2; codec 1 without a decompressor
		FileHeader g = f; g.codec = 2;
		CHECK(!UiArtCodec::DecodeBody(api, g, body.data(), body.size(), out.data(), scratch.data(), &err));
		UiArtCodec::Api none = {};
		err = nullptr;
		CHECK(!UiArtCodec::DecodeBody(&none, f, body.data(), body.size(), out.data(), scratch.data(), &err) && err && !strcmp(err, "file: codec 1 unavailable"));
		CHECK(!UiArtCodec::DecodeBody(nullptr, f, body.data(), body.size(), out.data(), scratch.data(), &err));
	}
	printf("ui_art_test: codec: done\n");
}

// ---- the decode pipeline (Task 24, ui_art_pipeline.h; no device): order, reservations, stop, the pool freed -----------------
struct PipeItem { size_t cost; uint8_t* data; DWORD thread; LONG activeSeen; bool ok; };
struct PipeCtx { std::vector<PipeItem>* items; volatile LONG active; volatile LONG finis; size_t hugeAt; volatile LONG held, mostHeld; };
// the reserved cost the test can see (items under the budget only): added once an item is claimed, taken off just before the
// pipeline gives it back (Release, Done), so it never exceeds what the pipeline holds reserved
static void PipeHold(PipeCtx& x, LONG d)
{
	const LONG now = InterlockedExchangeAdd(&x.held, d) + d;
	for (LONG m = x.mostHeld; now > m; m = x.mostHeld)
		if (InterlockedCompareExchange(&x.mostHeld, now, m) == m) break;
}
static void PipePrepare(void* c, UiArtPipe::Run& run, size_t i, void** slot)
{
	PipeCtx& x = *(PipeCtx*)c;
	PipeItem& it = (*x.items)[i];
	const LONG a = InterlockedIncrement(&x.active);
	if (i != x.hugeAt) PipeHold(x, (LONG)it.cost);
	if (!*slot) *slot = new int(0);   // the worker's own state, freed by PipeFini
	++*(int*)*slot;
	it.thread = GetCurrentThreadId();
	const size_t half = it.cost / 2;
	it.data = run.Take(half);
	uint8_t* scratch = run.Take(it.cost - half);
	it.ok = it.data && scratch;
	if (it.ok)
	{
		for (size_t k = 0; k < half; ++k) it.data[k] = (uint8_t)(i * 7 + k);
		memset(scratch, 0x5a, it.cost - half);
	}
	if (i % 17 == 0 || i == x.hugeAt) Sleep(i == x.hugeAt ? 30 : 1);   // spread the items over the workers; the huge one lingers
	it.activeSeen = (std::max)(a, (LONG)x.active);
	run.Give(scratch);
	if (i != x.hugeAt) { PipeHold(x, -(LONG)(it.cost - half)); run.Release(i, it.cost - half); }
	InterlockedDecrement(&x.active);
}
static void PipeFini(void* c, void* slot) { InterlockedIncrement(&((PipeCtx*)c)->finis); delete (int*)slot; }

static void TestPipelinePure()
{
	const size_t kBudget = 1 << 20;
	for (int mode = 0; mode < 3; ++mode)   // 0: 4 workers; 1: inline; 2: 4 workers stopped early
	{
		const size_t n = 300, hugeAt = 150;
		std::vector<PipeItem> items(n);
		std::vector<size_t> cost(n);
		size_t biggest = 0;
		for (size_t i = 0; i < n; ++i)
		{
			cost[i] = i == hugeAt ? 3 * kBudget : 1000 + (i * 7919) % (kBudget / 2);   // up to half the budget; one item over it
			items[i].cost = cost[i];
			biggest = (std::max)(biggest, cost[i]);
		}
		PipeCtx c = { &items, 0, 0, hugeAt, 0, 0 };
		size_t pool = 0, peak = 0;
		bool inOrder = true, dataOk = true;
		size_t consumed = 0;
		unsigned workers = 0;
		{
			UiArtPipe::Run run;
			run.Start(n, mode == 1 ? 0 : 4, kBudget, cost.data(), PipePrepare, PipeFini, &c);
			workers = run.Workers();
			for (size_t i = 0; i < n; ++i)
			{
				if (mode == 2 && i == 40) break;
				if (!run.Wait(i)) { inOrder = false; break; }
				PipeItem& it = items[i];
				if (!it.ok) dataOk = false;
				else for (size_t k = 0; k < it.cost / 2; ++k) if (it.data[k] != (uint8_t)(i * 7 + k)) { dataOk = false; break; }
				run.Give(it.data);
				if (i != hugeAt) PipeHold(c, -(LONG)(it.cost / 2));
				run.Done(i);
				++consumed;
			}
			run.Stop();
			pool = run.PoolBytes();
			peak = run.PeakBytes();
			run.FreeAll();
			CHECK(run.PoolBytes() == 0);
		}
		CHECK(workers == (mode == 1 ? 0u : 4u));
		CHECK(inOrder && dataOk && consumed == (mode == 2 ? 40u : n));
		CHECK(pool > 0 && peak >= pool);
		// the pool stays within 5/4 of max(budget, the largest cost), plus 64 KiB per buffer (at most 2 per item in flight)
		CHECK(peak <= biggest * 5 / 4 + 2 * 64 * 1024 * 16);
		CHECK(c.finis == (LONG)(mode == 1 ? 1 : workers));   // every worker's state went (and the inline one once)
		// the budget gate: the items under the budget never held more than the budget reserved at once (4 workers on items of up
		// to half the budget would pass it without the gate), and they came close to it
		CHECK(c.mostHeld <= (LONG)kBudget);
		if (mode == 0) CHECK(c.mostHeld > (LONG)(kBudget / 2));
		if (mode == 0)
		{
			CHECK(items[hugeAt].activeSeen == 1);   // the item over the budget ran alone
			std::vector<DWORD> ids;
			for (const PipeItem& it : items) if (std::find(ids.begin(), ids.end(), it.thread) == ids.end()) ids.push_back(it.thread);
			CHECK(ids.size() >= 2 && std::find(ids.begin(), ids.end(), GetCurrentThreadId()) == ids.end());   // on the workers
			LONG most = 0;
			for (size_t i = 0; i < n; ++i) if (i != hugeAt) most = (std::max)(most, items[i].activeSeen);
			CHECK(most >= 2);   // items overlapped
		}
		if (mode == 1)
			for (const PipeItem& it : items) CHECK(it.thread == GetCurrentThreadId());
	}
	// one item: never a thread
	{
		std::vector<PipeItem> items(1);
		size_t cost = 100;
		items[0].cost = cost;
		PipeCtx c = { &items, 0, 0, (size_t)-1, 0, 0 };
		UiArtPipe::Run run;
		run.Start(1, 4, kBudget, &cost, PipePrepare, PipeFini, &c);
		CHECK(run.Workers() == 0 && run.Wait(0) && items[0].ok && items[0].thread == GetCurrentThreadId());
		run.Give(items[0].data);
		run.Done(0);
	}
	CHECK(UiArtPipe::DefaultWorkers() <= 4);
	printf("ui_art_test: pipeline: done\n");
}

// =========================================================================================================================
// The art switch (ui_art.cpp) on WARP devices and synthetic stores
// =========================================================================================================================
static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static std::wstring g_scratch;
static const wchar_t kStoreLeaf[] = L"\u00fcn\u00ef c\u00f6d\u00e9";   // the store root's last folder (non-ASCII, with a space)

static std::string g_logText;
static void Log(const char* fmt, ...)
{
	char b[2048];
	va_list ap; va_start(ap, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, ap); va_end(ap);
	g_logText += b; g_logText += "\n";
}
static bool LogHas(const char* s) { return g_logText.find(s) != std::string::npos; }
static __declspec(thread) int t_own;
static int* OwnFlag() { return &t_own; }

// a synthetic w x h image of seed s (4x4 unless said), and its art at pct (OutSize(w, pct) x OutSize(h, pct))
static Bytes PixelsOf(int seed, uint32_t w = 4, uint32_t h = 4)
{
	Bytes b((size_t)w * h * 4);
	for (size_t i = 0; i < b.size(); ++i) b[i] = (uint8_t)(i * 29 + seed * 53 + 7);
	return b;
}
static void Pixels(uint8_t* p, int seed) { const Bytes b = PixelsOf(seed); memcpy(p, b.data(), b.size()); }
static uint64_t PixHash(int seed, uint32_t w = 4, uint32_t h = 4) { return UiArtFmt::HashRows(PixelsOf(seed, w, h).data(), w * 4, w, h); }
static Bytes ArtBytes(int seed, uint32_t pct, uint32_t w = 4, uint32_t h = 4)
{
	Bytes b((size_t)UiArtFmt::OutSize(w, (int)pct) * UiArtFmt::OutSize(h, (int)pct) * 4);
	for (size_t i = 0; i < b.size(); ++i) b[i] = (uint8_t)(i * 13 + seed * 7 + pct);
	return b;
}

static bool WriteAll(const std::wstring& path, const Bytes& b)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
	const bool ok = b.empty() || fwrite(b.data(), 1, b.size(), f) == b.size();
	fclose(f);
	return ok;
}

enum ImgKind { IK_GOOD, IK_DELETED, IK_TRUNCATED, IK_WRONG_W };
struct StoreImg { int seed; ImgKind kind; uint32_t w, h; };
static void WriteStore(const std::wstring& root, uint32_t pct, const std::vector<StoreImg>& imgs)
{
	const std::wstring dir = root + L"\\" + std::to_wstring(pct);
	CreateDirectoryW(dir.c_str(), nullptr);
	std::vector<UiArtFmt::IndexRecord> recs;
	for (const StoreImg& m : imgs) recs.push_back(Rec(PixHash(m.seed, m.w ? m.w : 4, m.h ? m.h : 4), m.w ? m.w : 4, m.h ? m.h : 4, pct));
	std::sort(recs.begin(), recs.end(), UiArtFmt::Less);
	CHECK(WriteAll(dir + L"\\index.bin", MakeIndex(pct, recs)));
	for (const StoreImg& m : imgs)
	{
		if (m.kind == IK_DELETED) continue;
		const uint32_t w = m.w ? m.w : 4, h = m.h ? m.h : 4;
		const UiArtFmt::IndexRecord r = Rec(PixHash(m.seed, w, h), w, h, pct);
		const Bytes art = ArtBytes(m.seed, pct, w, h);
		Bytes f = MakeFile(r, 0, (uint32_t)art.size(), art.size());
		memcpy(&f[32], art.data(), art.size());
		if (m.kind == IK_TRUNCATED) f.resize(f.size() - 5);
		if (m.kind == IK_WRONG_W) { const uint32_t ow = r.outW + 1; memcpy(&f[12], &ow, 4); }
		char name[48];
		UiArtFmt::FileName(name, r.hash, w, h);
		CHECK(WriteAll(dir + L"\\" + std::wstring(name, name + strlen(name)), f));
	}
}

static std::wstring MakeRoot(const wchar_t* section)
{
	std::wstring d = g_scratch + L"\\" + section;
	CreateDirectoryW(g_scratch.c_str(), nullptr);
	CreateDirectoryW(d.c_str(), nullptr);
	d += L"\\"; d += kStoreLeaf;
	CreateDirectoryW(d.c_str(), nullptr);
	return d;
}

// the standard store: seed 1 at 150 and 200; seed 2 is in no store
static std::wstring StdRoot(const wchar_t* section)
{
	const std::wstring root = MakeRoot(section);
	WriteStore(root, 150, { { 1, IK_GOOD } });
	WriteStore(root, 200, { { 1, IK_GOOD } });
	return root;
}

static int Begin(const std::wstring& root, bool listMisses = false)
{
	UiArt_ResetForTest();
	UiArtEnv e;
	e.log = Log; e.ownFlag = OwnFlag; e.storeRoot = root; e.listMisses = listMisses;
	UiArt_SetEnv(e);
	const int n = UiArt_LoadStores();
	g_logText.clear();
	return n;
}

static D3D11_TEXTURE2D_DESC Desc4()
{
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = 4; td.Height = 4; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
	td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	return td;
}

// creates the texture (seed's pixels; a second level of 2x2 for 2 mips) and calls the hook
static ID3D11Texture2D* Create(ID3D11Device* d, const D3D11_TEXTURE2D_DESC& td, int seed, bool data = true)
{
	uint8_t px[64], px1[16];
	Pixels(px, seed);
	memset(px1, 0x5a, sizeof px1);
	D3D11_SUBRESOURCE_DATA sd[2] = { { px, 16, 0 }, { px1, 8, 0 } };
	ID3D11Texture2D* t = nullptr;
	const HRESULT hr = d->CreateTexture2D(&td, data ? sd : nullptr, &t);
	CHECK(SUCCEEDED(hr) && t);
	if (t) UiArt_OnCreateTex2D(d, &td, data ? sd : nullptr, t);
	return t;
}
static ID3D11Texture2D* Create(int seed) { return Create(g_dev, Desc4(), seed); }

static D3D11_SHADER_RESOURCE_VIEW_DESC ViewDesc()
{
	D3D11_SHADER_RESOURCE_VIEW_DESC vd = {};
	vd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; vd.Texture2D.MipLevels = 1;
	return vd;
}
// hookNullDesc: the hook is told the view had no description (a null description on a TYPELESS texture is refused by D3D11, so
// the view itself is made with one)
static ID3D11ShaderResourceView* View(ID3D11Device* d, ID3D11Texture2D* t, bool hookNullDesc = false)
{
	const D3D11_SHADER_RESOURCE_VIEW_DESC vd = ViewDesc();
	ID3D11ShaderResourceView* v = nullptr;
	const HRESULT hr = d->CreateShaderResourceView(t, &vd, &v);
	CHECK(SUCCEEDED(hr) && v);
	if (v) UiArt_OnCreateSRV(d, t, hookNullDesc ? nullptr : &vd, v);
	return v;
}
static ID3D11ShaderResourceView* View(ID3D11Texture2D* t, bool hookNullDesc = false) { return View(g_dev, t, hookNullDesc); }

static UINT TexWidth(ID3D11ShaderResourceView* v)
{
	ID3D11Resource* r = nullptr;
	v->GetResource(&r);
	ID3D11Texture2D* t = nullptr;
	UINT w = 0;
	if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)))
	{
		D3D11_TEXTURE2D_DESC td;
		t->GetDesc(&td);
		w = td.Width;
		t->Release();
	}
	if (r) r->Release();
	return w;
}

// the substitute's texture holds exactly the stored art of seed at pct
static bool ArtMatches(ID3D11ShaderResourceView* v, int seed, uint32_t pct)
{
	ID3D11Resource* r = nullptr;
	v->GetResource(&r);
	ID3D11Texture2D* t = nullptr;
	bool ok = false;
	if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)))
	{
		D3D11_TEXTURE2D_DESC td;
		t->GetDesc(&td);
		const uint32_t n = UiArtFmt::OutSize(4, (int)pct);
		D3D11_TEXTURE2D_DESC sd = td;
		sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
		ID3D11Texture2D* st = nullptr;
		if (td.Width == n && td.Height == n && SUCCEEDED(g_dev->CreateTexture2D(&sd, nullptr, &st)))
		{
			g_ctx->CopyResource(st, t);
			D3D11_MAPPED_SUBRESOURCE m;
			if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
			{
				const Bytes want = ArtBytes(seed, pct);
				ok = true;
				for (uint32_t y = 0; y < n; ++y)
					if (memcmp((const uint8_t*)m.pData + (size_t)y * m.RowPitch, &want[(size_t)y * n * 4], n * 4)) ok = false;
				g_ctx->Unmap(st, 0);
			}
			st->Release();
		}
		t->Release();
	}
	if (r) r->Release();
	return ok;
}

// the width of v's substitute at bind, 0 when BeginBind passes it through; *matches: its art is seed 1's at pct
static UINT SubWidth(ID3D11ShaderResourceView* v, uint32_t pct = 0, bool* matches = nullptr)
{
	UiArtBind b;
	ID3D11ShaderResourceView* in[1] = { v };
	UINT w = 0;
	if (UiArt_BeginBind(0, 1, in, &b))
	{
		if (b.n == 1 && b.views[0] && b.views[0] != v && b.nHeld == 1 && b.held[0] == b.views[0]) w = TexWidth(b.views[0]);
		if (matches) *matches = w && ArtMatches(b.views[0], 1, pct);
	}
	UiArt_EndBind(&b);
	CHECK(b.nHeld == 0);
	return w;
}

static void Rel(IUnknown* p) { if (p) p->Release(); }

// -------------------------------------------------------------------------------------------------------------------------
static void TestPickPct()
{
	int b[] = { 150, 200 };
	CHECK(UiArtPickPct(200, b, 2) == 200 && UiArtPickPct(187, b, 2) == 150 && UiArtPickPct(150, b, 2) == 150);
	CHECK(UiArtPickPct(141, b, 2) == 0 && UiArtPickPct(0, b, 2) == 0 && UiArtPickPct(100, b, 2) == 0 && UiArtPickPct(300, b, 2) == 200);
	int one[] = { 100 };
	CHECK(UiArtPickPct(150, one, 1) == 0);   // 100 is never a size in use
	CHECK(UiArtPickPct(200, nullptr, 0) == 0 && UiArtPickPct(-5, b, 2) == 0);
	int unsorted[] = { 250, 125, 200 };
	CHECK(UiArtPickPct(240, unsorted, 3) == 200 && UiArtPickPct(124, unsorted, 3) == 0);
	// ui_art_linear: between whole sizes, the smallest built whole size above; a whole scale or none above as UiArtPickPct
	CHECK(UiArtPickPctWhole(150, b, 2) == 200 && UiArtPickPctWhole(125, b, 2) == 200 && UiArtPickPctWhole(175, b, 2) == 200);
	CHECK(UiArtPickPctWhole(200, b, 2) == 200 && UiArtPickPctWhole(250, b, 2) == 200 && UiArtPickPctWhole(300, b, 2) == 200);
	CHECK(UiArtPickPctWhole(100, b, 2) == 0 && UiArtPickPctWhole(0, b, 2) == 0 && UiArtPickPctWhole(-5, b, 2) == 0);
	CHECK(UiArtPickPctWhole(150, nullptr, 0) == 0);
	int only150[] = { 150 };
	CHECK(UiArtPickPctWhole(150, only150, 1) == 150 && UiArtPickPctWhole(125, only150, 1) == 0);   // no whole size: as before
	int three[] = { 300, 150, 250, 200 };
	CHECK(UiArtPickPctWhole(250, three, 4) == 300 && UiArtPickPctWhole(150, three, 4) == 200 && UiArtPickPctWhole(125, three, 4) == 200);
	CHECK(UiArtPickPctWhole(300, three, 4) == 300 && UiArtPickPctWhole(350, three, 4) == 300);
	printf("ui_art_test: pick: done\n");
}

static void TestRecordAndSubstitute()
{
	CHECK(Begin(StdRoot(L"record")) == 2);
	ID3D11Texture2D* t = Create(1);
	CHECK(UiArt_Counts().recorded == 1);
	ID3D11ShaderResourceView* v = View(t);
	CHECK(UiArt_ViewCountForTest() == 1);
	CHECK(UiArt_CurrentPct() == 0 && SubWidth(v) == 0);   // no size in use
	bool m = false;
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_CurrentPct() == 200);
	CHECK(SubWidth(v, 200, &m) == 8 && m);
	UiArt_Tick(g_dev, g_ctx, 150);
	m = false;
	CHECK(UiArt_CurrentPct() == 150 && SubWidth(v, 150, &m) == 6 && m);
	UiArt_Tick(g_dev, g_ctx, 0);
	CHECK(UiArt_CurrentPct() == 0 && SubWidth(v) == 0);   // the original view comes back
	const UiArtCounts c = UiArt_Counts();
	CHECK(c.switched == 3 && c.failed == 0 && c.oom == 0 && c.substitutedBinds == 2);
	Rel(v); Rel(t);
	CHECK(UiArt_Counts().recorded == 0 && UiArt_ViewCountForTest() == 0);
	printf("ui_art_test: record: done\n");
}

static void TestNotRecorded()
{
	const std::wstring root = StdRoot(L"notrecorded");
	CHECK(Begin(root) == 2);
	D3D11_TEXTURE2D_DESC td;
	std::vector<ID3D11Texture2D*> keep;
	keep.push_back(Create(2));   // pixels in no store
	CHECK(UiArt_Counts().recorded == 0 && UiArt_Counts().notInStore == 1 && g_logText.empty());
	td = Desc4(); td.Usage = D3D11_USAGE_DYNAMIC; td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	keep.push_back(Create(g_dev, td, 1));
	CHECK(UiArt_Counts().recorded == 0);
	td = Desc4(); td.BindFlags |= D3D11_BIND_RENDER_TARGET;
	keep.push_back(Create(g_dev, td, 1));
	CHECK(UiArt_Counts().recorded == 0);
	td = Desc4(); td.MipLevels = 2;   // qualifies (both levels have data), but the store's record has 1 mip: a miss
	keep.push_back(Create(g_dev, td, 1));
	CHECK(UiArt_Counts().recorded == 0 && UiArt_Counts().notInStore == 2);
	td = Desc4(); td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	keep.push_back(Create(g_dev, td, 1));
	CHECK(UiArt_Counts().recorded == 0);
	keep.push_back(Create(g_dev, Desc4(), 1, false));   // no initial data
	CHECK(UiArt_Counts().recorded == 0);
	t_own = 1;
	keep.push_back(Create(1));   // our own creation
	t_own = 0;
	CHECK(UiArt_Counts().recorded == 0);
	{
		td = Desc4();
		uint8_t px[64]; Pixels(px, 1);
		D3D11_SUBRESOURCE_DATA sd = { px, 16, 0 };
		UiArt_OnCreateTex2D(g_dev, &td, &sd, nullptr);   // a validation call
		UiArt_OnCreateTex2D(g_dev, nullptr, &sd, keep[0]);
		// CPU access on its own (D3D11 refuses it with DEFAULT usage, so only the hook sees this description)
		td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		UiArt_OnCreateTex2D(g_dev, &td, &sd, keep[0]);
		td = Desc4(); td.ArraySize = 2;   // an array (hook only)
		UiArt_OnCreateTex2D(g_dev, &td, &sd, keep[0]);
		td = Desc4(); td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0;   // staging (hook only)
		UiArt_OnCreateTex2D(g_dev, &td, &sd, keep[0]);
		td = Desc4(); td.BindFlags |= D3D11_BIND_DEPTH_STENCIL;   // depth (hook only)
		UiArt_OnCreateTex2D(g_dev, &td, &sd, keep[0]);
		td = Desc4();
		const D3D11_SUBRESOURCE_DATA noPixels = { nullptr, 16, 0 };
		UiArt_OnCreateTex2D(g_dev, &td, &noPixels, keep[0]);
		const D3D11_SUBRESOURCE_DATA shortPitch = { px, 12, 0 };   // a pitch below the row (hook only)
		UiArt_OnCreateTex2D(g_dev, &td, &shortPitch, keep[0]);
	}
	CHECK(UiArt_Counts().recorded == 0 && UiArt_Counts().notInStore == 2 && g_logText.empty());
	keep.push_back(Create(1));   // the control: the same pixels, qualifying
	CHECK(UiArt_Counts().recorded == 1 && UiArt_Counts().notInStore == 2);
	for (ID3D11Texture2D* t : keep) Rel(t);
	keep.clear();

	CHECK(Begin(root, true) == 2);   // listMisses: counted at creation, listed only at a UI draw (Task 21; section misses)
	keep.push_back(Create(2));
	CHECK(g_logText.empty() && UiArt_Counts().notInStore == 1);
	{
		ID3D11ShaderResourceView* mv = View(keep.back());
		UiArt_NoteUiDraw(1, &mv);
		char want[96];
		snprintf(want, sizeof want, "ui art: miss %016llx %ux%u\n", (unsigned long long)PixHash(2), 4u, 4u);
		CHECK(g_logText == want && UiArt_Counts().missAtUiDraw == 1);
		Rel(mv);
	}
	g_logText.clear();
	td = Desc4(); td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	keep.push_back(Create(g_dev, td, 2));   // not qualifying: no miss line
	CHECK(g_logText.empty() && UiArt_Counts().notInStore == 1);
	for (ID3D11Texture2D* t : keep) Rel(t);
	printf("ui_art_test: notrecorded: done\n");
}

static void* g_keyA;
static void* g_keyB;
static void* g_keyVA;
static void* g_keyVB;
static void* ReuseMap(void* o)
{
	if (o && (o == g_keyA || o == g_keyB)) return (void*)0x1000;
	if (o && (o == g_keyVA || o == g_keyVB)) return (void*)0x2000;
	return o;
}

static void TestReusedAddressNotSubstituted()
{
	CHECK(Begin(StdRoot(L"reused")) == 2);
	UiArt_SetKeyMapForTest(ReuseMap);
	const D3D11_TEXTURE2D_DESC td = Desc4();
	uint8_t px[64]; Pixels(px, 1);
	const D3D11_SUBRESOURCE_DATA sd = { px, 16, 0 };
	const D3D11_SHADER_RESOURCE_VIEW_DESC vd = ViewDesc();
	ID3D11Texture2D* a = nullptr;
	ID3D11ShaderResourceView* va = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &a)));
	g_keyA = a;
	UiArt_OnCreateTex2D(g_dev, &td, &sd, a);
	CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(a, &vd, &va)));
	g_keyVA = va;
	UiArt_OnCreateSRV(g_dev, a, &vd, va);
	CHECK(UiArt_Counts().recorded == 1 && UiArt_ViewCountForTest() == 1);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(SubWidth(va) == 8);
	Rel(va); Rel(a);
	CHECK(UiArt_Counts().recorded == 0 && UiArt_ViewCountForTest() == 0);   // the record is gone

	// a new texture and view with the old ones' keys, never recorded (the same pixels, but no OnCreateTex2D)
	ID3D11Texture2D* b = nullptr;
	ID3D11ShaderResourceView* vb = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &b)));
	g_keyB = b;
	CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(b, &vd, &vb)));
	g_keyVB = vb;
	UiArt_OnCreateSRV(g_dev, b, &vd, vb);
	CHECK(ReuseMap(b) == ReuseMap(g_keyA) && ReuseMap(vb) == ReuseMap(g_keyVA));
	CHECK(UiArt_ViewCountForTest() == 0 && SubWidth(vb) == 0);   // passed through
	UiArt_OnWrite(b);
	CHECK(UiArt_Counts().droppedWritten == 0);
	UiArt_SetKeyMapForTest(nullptr);
	Rel(vb); Rel(b);
	g_keyA = g_keyB = g_keyVA = g_keyVB = nullptr;
	printf("ui_art_test: reused: done\n");
}

static void TestViewOnlyDestroyed()
{
	CHECK(Begin(StdRoot(L"viewonly")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v1 = View(t);
	ID3D11ShaderResourceView* v2 = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_ViewCountForTest() == 2 && SubWidth(v1) == 8 && SubWidth(v2) == 8);
	ID3D11ShaderResourceView* gone = v1;
	Rel(v1);
	CHECK(UiArt_ViewCountForTest() == 1 && UiArt_Counts().recorded == 1);
	CHECK(SubWidth(v2) == 8);
	{
		UiArtBind b;
		ID3D11ShaderResourceView* in[1] = { gone };   // the freed view's pointer value only: never dereferenced
		CHECK(!UiArt_BeginBind(0, 1, in, &b));
		UiArt_EndBind(&b);
	}
	Rel(v2); Rel(t);
	CHECK(UiArt_Counts().recorded == 0 && UiArt_ViewCountForTest() == 0);
	printf("ui_art_test: viewonly: done\n");
}

static DWORD WINAPI SwitchOffThread(void*)
{
	UiArt_Tick(g_dev, g_ctx, 0);
	return 0;
}

static void TestBindHeldAcrossSwitch()
{
	CHECK(Begin(StdRoot(L"held")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	UiArtBind b;
	ID3D11ShaderResourceView* in[1] = { v };
	CHECK(UiArt_BeginBind(0, 1, in, &b) && b.nHeld == 1 && b.views[0] != v);
	ID3D11ShaderResourceView* s = b.views[0];
	// ui_art_linear's per-draw test: the substitute's slot only, never the game's original
	{
		ID3D11ShaderResourceView* slots[3] = { nullptr, s, v };
		CHECK(UiArt_SubstituteMask(3, slots) == 2u && UiArt_SubstituteMask(1, in) == 0u && UiArt_SubstituteMask(3, nullptr) == 0u);
	}
	HANDLE h = CreateThread(nullptr, 0, SwitchOffThread, nullptr, 0, nullptr);
	CHECK(h != nullptr);
	if (h)
	{
		CHECK(WaitForSingleObject(h, 10000) == WAIT_OBJECT_0);   // no deadlock
		CloseHandle(h);
	}
	CHECK(UiArt_CurrentPct() == 0);
	{
		ID3D11ShaderResourceView* slots[1] = { s };
		CHECK(UiArt_SubstituteMask(1, slots) == 0u);   // no size in use: nothing is a substitute
	}
	if (b.nHeld == 1)
	{
		const ULONG up = s->AddRef();   // still a live object: the bind's reference holds it
		const ULONG down = s->Release();
		CHECK(up >= 2 && down >= 1);
		CHECK(TexWidth(s) == 8);
	}
	UiArt_EndBind(&b);
	CHECK(b.nHeld == 0 && SubWidth(v) == 0);
	Rel(v); Rel(t);
	printf("ui_art_test: held: done\n");
}

static void TestBindArgs()
{
	CHECK(Begin(StdRoot(L"bindargs")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	ID3D11ShaderResourceView* v0 = View(t, true);   // the hook sees a null description
	UiArt_Tick(g_dev, g_ctx, 200);
	ID3D11ShaderResourceView* arr[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT] = {};
	arr[127] = v;
	UiArtBind b;
	CHECK(!UiArt_BeginBind(0, 1, nullptr, &b) && b.nHeld == 0);
	UiArt_EndBind(&b);
	CHECK(!UiArt_BeginBind(1, 128, arr, &b) && b.nHeld == 0);    // start + n = 129
	CHECK(!UiArt_BeginBind(0, 129, arr, &b) && b.nHeld == 0);
	CHECK(!UiArt_BeginBind(0xffffffffu, 2, arr, &b) && b.nHeld == 0);   // wraps in 32 bits
	CHECK(UiArt_BeginBind(0, 128, arr, &b) && b.n == 128 && b.nHeld == 1 && b.views[127] != v && !b.views[0] && !b.views[126]);
	UiArt_EndBind(&b);
	CHECK(UiArt_BeginBind(127, 1, &arr[127], &b) && b.nHeld == 1);
	UiArt_EndBind(&b);
	CHECK(SubWidth(v0) == 8);   // a null description is the texture's default view
	t_own = 1;
	CHECK(!UiArt_BeginBind(0, 1, &v, &b) && b.nHeld == 0);   // our own call
	UiArt_EndBind(&b);
	t_own = 0;
	ID3D11ShaderResourceView* none[2] = {};
	CHECK(!UiArt_BeginBind(0, 2, none, &b) && b.nHeld == 0);   // nothing to substitute
	UiArt_EndBind(&b);
	Rel(v0); Rel(v); Rel(t);
	printf("ui_art_test: bindargs: done\n");
}

static void TestWrittenDropped()
{
	CHECK(Begin(StdRoot(L"written")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11Texture2D* other = Create(2);
	ID3D11ShaderResourceView* v = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(SubWidth(v) == 8);
	UiArt_OnWrite(nullptr);
	UiArt_OnWrite(other);   // not recorded
	CHECK(UiArt_Counts().droppedWritten == 0 && SubWidth(v) == 8);
	UiArt_OnWrite(t);
	CHECK(UiArt_Counts().droppedWritten == 1 && UiArt_Counts().recorded == 0 && UiArt_ViewCountForTest() == 0);
	CHECK(SubWidth(v) == 0);
	UiArt_OnWrite(t);   // once only
	CHECK(UiArt_Counts().droppedWritten == 1);
	Rel(v); Rel(other); Rel(t);
	printf("ui_art_test: written: done\n");
}

static void TestRebindAtSwitch()
{
	CHECK(Begin(StdRoot(L"rebind")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	g_ctx->PSSetShaderResources(3, 1, &v);
	ID3D11ShaderResourceView* s = nullptr;
	UiArt_Tick(g_dev, g_ctx, 200);
	g_ctx->PSGetShaderResources(3, 1, &s);
	CHECK(s && s != v && TexWidth(s) == 8);
	Rel(s); s = nullptr;
	UiArt_Tick(g_dev, g_ctx, 150);   // an old substitute is replaced by the new one
	g_ctx->PSGetShaderResources(3, 1, &s);
	CHECK(s && s != v && TexWidth(s) == 6);
	Rel(s); s = nullptr;
	UiArt_Tick(g_dev, g_ctx, 0);
	g_ctx->PSGetShaderResources(3, 1, &s);
	CHECK(s == v);
	Rel(s);
	ID3D11ShaderResourceView* null1 = nullptr;
	g_ctx->PSSetShaderResources(3, 1, &null1);
	Rel(v); Rel(t);
	printf("ui_art_test: rebind: done\n");
}

// what the composite's PSSetShaderResources hook does on the immediate context
static void HookBind(UINT slot, ID3D11ShaderResourceView* v)
{
	UiArtBind b;
	ID3D11ShaderResourceView* in[1] = { v };
	const bool c = UiArt_BeginBind(slot, 1, in, &b);
	g_ctx->PSSetShaderResources(slot, 1, c ? b.views : in);
	UiArt_AfterImmediateBind(slot, 1, in, c, &b);
	UiArt_EndBind(&b);
}

static ID3D11ShaderResourceView* Slot(UINT i)   // the view in PS slot i (our reference released at once: compared by address only)
{
	ID3D11ShaderResourceView* s = nullptr;
	g_ctx->PSGetShaderResources(i, 1, &s);
	if (s) s->Release();
	return s;
}

static void TestShadowRebind()
{
	CHECK(Begin(StdRoot(L"shadow")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	HookBind(3, v);
	ID3D11ShaderResourceView* s = Slot(3);
	CHECK(s && s != v && TexWidth(s) == 8);
	// the game lets go of the original while its substitute is bound: the slot's own reference keeps it
	ID3D11ShaderResourceView* const orig = v;
	Rel(v); Rel(t);
	v = nullptr; t = nullptr;
	CHECK(UiArt_ViewCountForTest() == 1 && UiArt_Counts().recorded == 1);
	UiArt_Tick(g_dev, g_ctx, 0);   // the original comes back from that reference
	ID3D11ShaderResourceView* back = nullptr;
	g_ctx->PSGetShaderResources(3, 1, &back);
	CHECK(back == orig);
	if (back)
	{
		const ULONG up = back->AddRef();
		const ULONG down = back->Release();
		CHECK(up >= 2 && down >= 1);   // a live object
		back->Release();
	}
	ID3D11ShaderResourceView* null1 = nullptr;
	g_ctx->PSSetShaderResources(3, 1, &null1);
	g_ctx->Flush();   // D3D11 destroys an object that was bound at the context's next flush
	CHECK(UiArt_ViewCountForTest() == 0 && UiArt_Counts().recorded == 0);   // unbound: the last reference went (no leak)

	// an old substitute bound without the hook (no reference to its original): the next size's substitute, then null when off
	ID3D11Texture2D* t2 = Create(1);
	ID3D11ShaderResourceView* v2 = View(t2);
	UiArt_Tick(g_dev, g_ctx, 200);
	{
		UiArtBind b;
		CHECK(UiArt_BeginBind(5, 1, &v2, &b));
		g_ctx->PSSetShaderResources(5, 1, b.views);
		UiArt_EndBind(&b);
	}
	UiArt_Tick(g_dev, g_ctx, 150);
	CHECK(Slot(5) && Slot(5) != v2 && TexWidth(Slot(5)) == 6);
	UiArt_Tick(g_dev, g_ctx, 0);
	CHECK(Slot(5) == nullptr);

	// a slot bound again drops its reference: unsubstituted, then null
	UiArt_Tick(g_dev, g_ctx, 200);
	HookBind(4, v2);
	CHECK(Slot(4) != v2 && TexWidth(Slot(4)) == 8);
	HookBind(4, nullptr);
	CHECK(Slot(4) == nullptr);
	ID3D11Texture2D* t3 = Create(1);
	ID3D11ShaderResourceView* v3 = View(t3);
	HookBind(6, v3);
	HookBind(7, v2);
	HookBind(8, v2);
	{
		// slot 7: our own bind (the rebind's PSSetShaderResources goes through the hook with the own flag) leaves its reference alone
		t_own = 1;
		ID3D11ShaderResourceView* s7 = Slot(7);
		UiArt_AfterImmediateBind(7, 1, &s7, false, nullptr);
		t_own = 0;
		// slot 8: bound behind the hook's back to v3's substitute; its reference (to v2) is not that view's original
		UiArtBind b;
		CHECK(UiArt_BeginBind(8, 1, &v3, &b));
		g_ctx->PSSetShaderResources(8, 1, b.views);
		UiArt_EndBind(&b);
	}
	UiArt_Tick(g_dev, g_ctx, 0);
	CHECK(Slot(6) == v3 && Slot(7) == v2);
	CHECK(Slot(8) == nullptr);   // never the wrong original
	HookBind(6, nullptr);
	HookBind(7, nullptr);
	t_own = 1;
	HookBind(7, v2);   // our own calls keep no reference (and are not substituted)
	t_own = 0;
	CHECK(Slot(7) == v2);
	g_ctx->PSSetShaderResources(7, 1, &null1);
	const int views = UiArt_ViewCountForTest();
	Rel(v2); Rel(t2);
	g_ctx->Flush();
	CHECK(UiArt_ViewCountForTest() == views - 1);   // no reference left in slot 4's or 7's shadow
	Rel(v3); Rel(t3);
	g_ctx->Flush();
	CHECK(UiArt_ViewCountForTest() == 0 && UiArt_Counts().recorded == 0);

	// UiArt_ReleaseDevice lets go of a slot's reference too
	CHECK(Begin(StdRoot(L"shadow2")) == 2);
	t = Create(1);
	v = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	HookBind(2, v);
	g_ctx->PSSetShaderResources(2, 1, &null1);   // unbound behind the hook's back: slot 2 still holds its reference to v
	CHECK(v->AddRef() == 3 && v->Release() == 2);
	UiArt_ReleaseDevice();
	CHECK(UiArt_ViewCountForTest() == 0 && UiArt_CurrentPct() == 0);
	CHECK(v->AddRef() == 2 && v->Release() == 1);   // only ours is left
	Rel(v); Rel(t);
	printf("ui_art_test: shadow: done\n");
}

// The switch turned off at run time (ui_art=0 in the ini): the composite's tick calls UiArt_SwitchOff once, which binds the
// originals again and lets go of every art object and record, since the write hooks may go off with the switch. A texture
// written while the switch is off is then never substituted with art from before the write once the switch is on again.
static void TestSwitchOff()
{
	CHECK(Begin(StdRoot(L"switchoff")) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	UiArt_Tick(g_dev, g_ctx, 200);
	HookBind(3, v);
	CHECK(Slot(3) != v && TexWidth(Slot(3)) == 8);
	CHECK(v->AddRef() == 3 && v->Release() == 2);   // ours and the slot's own reference (its substitute is bound)
	UiArt_SwitchOff(g_dev, g_ctx);
	CHECK(Slot(3) == v);   // the original is bound again
	CHECK(UiArt_CurrentPct() == 0 && UiArt_Counts().recorded == 0 && UiArt_ViewCountForTest() == 0);
	ID3D11ShaderResourceView* null1 = nullptr;
	g_ctx->PSSetShaderResources(3, 1, &null1);
	CHECK(v->AddRef() == 2 && v->Release() == 1);   // unbound: only ours is left (the slot's own reference went)
	// a write while the switch is off: the hooks may be off, so nothing is told
	uint8_t px[64];
	memset(px, 0x33, sizeof px);
	g_ctx->UpdateSubresource(t, 0, nullptr, px, 16, 0);
	UiArt_Tick(g_dev, g_ctx, 200);   // the switch on again
	CHECK(UiArt_CurrentPct() == 200);
	CHECK(SubWidth(v) == 0);   // never the art from before the write
	UiArtBind b;
	CHECK(!UiArt_BeginBind(3, 1, &v, &b));
	UiArt_EndBind(&b);
	// a texture created after the switch is on again gets its art
	ID3D11Texture2D* t2 = Create(1);
	ID3D11ShaderResourceView* v2 = View(t2);
	CHECK(SubWidth(v2) == 8);
	// off twice, and off with nothing recorded: no harm
	UiArt_SwitchOff(g_dev, g_ctx);
	UiArt_SwitchOff(g_dev, g_ctx);
	UiArt_SwitchOff(nullptr, nullptr);
	CHECK(UiArt_CurrentPct() == 0 && UiArt_ViewCountForTest() == 0 && SubWidth(v2) == 0);
	Rel(v2); Rel(t2); Rel(v); Rel(t);
	printf("ui_art_test: switchoff: done\n");
}

static void TestOtherDevicePassesThrough()
{
	CHECK(Begin(StdRoot(L"otherdevice")) == 2);
	ID3D11Device* d2 = nullptr;
	ID3D11DeviceContext* c2 = nullptr;
	CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d2, nullptr, &c2)));
	if (!d2) return;
	ID3D11Texture2D* t = Create(1);   // the first device seen
	CHECK(UiArt_Counts().recorded == 1);
	ID3D11Texture2D* t2 = Create(d2, Desc4(), 1);
	ID3D11ShaderResourceView* v2 = View(d2, t2);
	CHECK(UiArt_Counts().recorded == 1 && UiArt_ViewCountForTest() == 0);
	UiArt_Tick(d2, c2, 200);   // another device: nothing
	CHECK(UiArt_CurrentPct() == 0 && UiArt_Counts().switched == 0);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_CurrentPct() == 200 && SubWidth(v2) == 0);
	UiArt_OnWrite(t2);
	CHECK(UiArt_Counts().droppedWritten == 0);
	Rel(v2); Rel(t2); Rel(t);

	// a Tick before any texture latches its device: another device's Tick and creations are then ignored
	CHECK(Begin(StdRoot(L"otherdevice2")) == 2);
	UiArt_Tick(g_dev, g_ctx, 0);
	UiArt_Tick(d2, c2, 200);
	CHECK(UiArt_CurrentPct() == 0 && UiArt_Counts().switched == 0);
	t2 = Create(d2, Desc4(), 1);
	CHECK(UiArt_Counts().recorded == 0);
	t = Create(1);
	CHECK(UiArt_Counts().recorded == 1);
	Rel(t2); Rel(t); Rel(c2); Rel(d2);
	printf("ui_art_test: otherdevice: done\n");
}

static void TestDamagedStore()
{
	const std::wstring root = MakeRoot(L"damaged");
	WriteStore(root, 150, { { 1, IK_GOOD } });
	// seed 6 is 8200 x 1: its art at 200 would be 16400 wide, above D3D11's limit (the file itself is sound)
	WriteStore(root, 200, { { 1, IK_GOOD }, { 3, IK_DELETED }, { 4, IK_TRUNCATED }, { 5, IK_WRONG_W }, { 6, IK_GOOD, 8200, 1 } });
	WriteStore(root, 250, { { 1, IK_GOOD } });
	CHECK(Begin(root) == 3);
	ID3D11Texture2D* t[4] = { Create(1), Create(3), Create(4), Create(5) };
	ID3D11ShaderResourceView* v[4] = { View(t[0]), View(t[1]), View(t[2]), View(t[3]) };
	ID3D11Texture2D* wide = nullptr;
	ID3D11ShaderResourceView* wv = nullptr;
	{
		D3D11_TEXTURE2D_DESC td = Desc4();
		td.Width = 8200; td.Height = 1;
		const Bytes px = PixelsOf(6, 8200, 1);
		const D3D11_SUBRESOURCE_DATA sd = { px.data(), 8200 * 4, 0 };
		CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &wide)) && wide);
		if (wide) { UiArt_OnCreateTex2D(g_dev, &td, &sd, wide); wv = View(wide); }
	}
	CHECK(UiArt_Counts().recorded == 5);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_Counts().failed == 4 && UiArt_Counts().oom == 0);
	CHECK(LogHas("16400x2 refused"));   // refused by size, before any read or creation
	CHECK(SubWidth(v[0]) == 8 && SubWidth(v[1]) == 0 && SubWidth(v[2]) == 0 && SubWidth(v[3]) == 0 && wv && SubWidth(wv) == 0);
	UiArt_Tick(g_dev, g_ctx, 300);   // no store folder for 300: everything original
	CHECK(UiArt_CurrentPct() == 0);
	for (int i = 0; i < 4; ++i) CHECK(SubWidth(v[i]) == 0);
	UiArt_Tick(g_dev, g_ctx, 250);   // seeds 3..5 are not in 250's store: not failures
	CHECK(UiArt_CurrentPct() == 250 && SubWidth(v[0]) == 10 && SubWidth(v[1]) == 0 && UiArt_Counts().failed == 4);
	for (int i = 0; i < 4; ++i) { Rel(v[i]); Rel(t[i]); }
	Rel(wv); Rel(wide);

	// 250's index short by one byte: that size is not loaded, and a tick to it leaves everything original
	{
		const std::wstring idx = root + L"\\250\\index.bin";
		FILE* f = nullptr;
		Bytes b;
		if (!_wfopen_s(&f, idx.c_str(), L"rb") && f)
		{
			uint8_t buf[256];
			size_t n;
			while ((n = fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
			fclose(f);
		}
		CHECK(b.size() == 64);
		if (!b.empty()) b.pop_back();
		CHECK(WriteAll(idx, b));
	}
	g_logText.clear();
	UiArt_ResetForTest();
	UiArtEnv e;
	e.log = Log; e.ownFlag = OwnFlag; e.storeRoot = root; e.listMisses = false;
	UiArt_SetEnv(e);
	CHECK(UiArt_LoadStores() == 2);
	CHECK(LogHas("index: size does not match the count") && LogHas("250"));
	{
		int sz[5] = { 0, 0, 0, 0, 0 };
		CHECK(UiArt_LoadedSizes(sz, 5) == 2 && sz[0] == 150 && sz[1] == 200);   // the refused 250 is not among them
		CHECK(UiArt_LoadedSizes(sz, 1) == 1 && sz[0] == 150 && UiArt_LoadedSizes(nullptr, 0) == 0);
	}
	ID3D11Texture2D* t1 = Create(1);
	ID3D11ShaderResourceView* v1 = View(t1);
	UiArt_Tick(g_dev, g_ctx, 250);
	CHECK(UiArt_CurrentPct() == 0 && SubWidth(v1) == 0);
	UiArt_Tick(g_dev, g_ctx, 150);
	CHECK(UiArt_CurrentPct() == 150 && SubWidth(v1) == 6);
	Rel(v1); Rel(t1);

	// an index that cannot be opened (a folder in its place) is refused as unreadable, with the error, not as missing
	{
		const std::wstring r2 = MakeRoot(L"unreadable");
		CreateDirectoryW((r2 + L"\\125").c_str(), nullptr);
		CreateDirectoryW((r2 + L"\\125\\index.bin").c_str(), nullptr);
		Begin(r2);
		g_logText.clear();
		CHECK(UiArt_LoadStores() == 0);
		CHECK(LogHas("store 125% refused: index: unreadable (5)") && !LogHas("missing"));
	}

	// no store at all
	CHECK(Begin(MakeRoot(L"empty")) == 0);
	{
		int sz[5] = { 0, 0, 0, 0, 0 };
		CHECK(UiArt_LoadedSizes(sz, 5) == 0);
	}
	t1 = Create(1);
	CHECK(UiArt_Counts().recorded == 0 && UiArt_Counts().notInStore == 0);   // no size of any store
	Rel(t1);
	printf("ui_art_test: damaged: done\n");
}

static void TestSecondThread()
{
	CHECK(Begin(StdRoot(L"thread")) == 2);
	ID3D11Texture2D* t = nullptr;
	ID3D11ShaderResourceView* v = nullptr;
	std::thread th([&] { t = Create(1); v = View(t); });
	th.join();
	CHECK(UiArt_Counts().recorded == 1 && UiArt_ViewCountForTest() == 1);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(SubWidth(v) == 8);
	Rel(v); Rel(t);
	printf("ui_art_test: thread: done\n");
}

static void TestLateCreation()
{
	CHECK(Begin(StdRoot(L"late")) == 2);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_CurrentPct() == 200);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	bool m = false;
	CHECK(SubWidth(v, 200, &m) == 8 && m);   // at once
	ID3D11ShaderResourceView* v2 = View(t);  // a second view: the same art
	CHECK(SubWidth(v2) == 8);
	ID3D11Texture2D* t2 = nullptr;
	ID3D11ShaderResourceView* w2 = nullptr;
	std::thread th([&] { t2 = Create(1); w2 = View(t2); });   // late, on another thread
	th.join();
	CHECK(SubWidth(w2) == 8);
	UiArt_Tick(g_dev, g_ctx, 150);
	CHECK(SubWidth(v) == 6 && SubWidth(v2) == 6 && SubWidth(w2) == 6);
	Rel(w2); Rel(t2); Rel(v2); Rel(v); Rel(t);
	printf("ui_art_test: late: done\n");
}

// ---- recognition at first bind (the design's 5.8 fix 1) ------------------------------------------------------------------
// a texture made without the creation hook (the game made it before the DLL loaded), and a view of it made the same way
static ID3D11Texture2D* CreateEarly(int seed, D3D11_TEXTURE2D_DESC td = Desc4())
{
	uint8_t px[64];
	Pixels(px, seed);
	const D3D11_SUBRESOURCE_DATA sd = { px, 16, 0 };
	ID3D11Texture2D* t = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &t)) && t);
	return t;
}
// hook: the view is made after the DLL loaded, so the creation hook sees it (UiArt_OnCreateSRV: a view of an unrecorded texture is
// not recorded, but its address leaves the bind cache); without: made before, like the texture
static ID3D11ShaderResourceView* ViewEarly(ID3D11Texture2D* t, bool hook = true)
{
	const D3D11_SHADER_RESOURCE_VIEW_DESC vd = ViewDesc();
	ID3D11ShaderResourceView* v = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(t, &vd, &v)) && v);
	if (v && hook) UiArt_OnCreateSRV(g_dev, t, &vd, v);
	return v;
}
static void Note(ID3D11ShaderResourceView* v) { ID3D11ShaderResourceView* in[1] = { v }; UiArt_NoteBind(0, 1, in); }
// the composite's PSSetShaderResources hook on context c: NoteBind, then the bind (the shadows on the immediate context only)
static void GameBind(ID3D11DeviceContext* c, UINT slot, ID3D11ShaderResourceView* v)
{
	ID3D11ShaderResourceView* in[1] = { v };
	UiArt_NoteBind(slot, 1, in);
	UiArtBind b;
	const bool s = UiArt_BeginBind(slot, 1, in, &b);
	c->PSSetShaderResources(slot, 1, s ? b.views : in);
	if (c->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE) UiArt_AfterImmediateBind(slot, 1, in, s, &b);
	UiArt_EndBind(&b);
}
static void Check() { UiArt_CheckQueued(g_dev, g_ctx, kUiArtChecksPerFrame); }

// tells when the object it is attached to (SetPrivateDataInterface) is destroyed
static const GUID kSentinelGuid = { 0x5c1f0a77, 0x2d4e, 0x4b8a, { 0x91, 0x6e, 0x0f, 0x3a, 0x52, 0xc8, 0x7d, 0x14 } };
class Sentinel : public IUnknown
{
public:
	explicit Sentinel(bool* gone) : m_ref(1), m_gone(gone) { *gone = false; }
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
	{
		if (riid == __uuidof(IUnknown)) { *out = this; AddRef(); return S_OK; }
		*out = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
	ULONG STDMETHODCALLTYPE Release() override
	{
		const LONG r = InterlockedDecrement(&m_ref);
		if (!r) { *m_gone = true; delete this; }
		return (ULONG)r;
	}
private:
	volatile LONG m_ref;
	bool* m_gone;
};
static void Watch(ID3D11DeviceChild* o, bool* gone)
{
	Sentinel* s = new Sentinel(gone);
	o->SetPrivateDataInterface(kSentinelGuid, s);
	s->Release();
}

static void TestEarly()
{
	// a texture and its view made before the switch's services and stores (UiArt_SetEnv / UiArt_LoadStores)
	ID3D11Texture2D* t = CreateEarly(1);
	ID3D11ShaderResourceView* v = ViewEarly(t, false);
	ID3D11ShaderResourceView* v2 = ViewEarly(t, false);   // a second view, also made before
	CHECK(Begin(StdRoot(L"early")) == 2);
	CHECK(UiArt_QueueCountForTest() == 0);
	Note(v);
	CHECK(UiArt_QueueCountForTest() == 1 && UiArt_Counts().recorded == 0 && UiArt_Counts().checkedAtBind == 0);   // only queued
	Note(v);
	CHECK(UiArt_QueueCountForTest() == 1);   // deduplicated
	Check();
	UiArtCounts c = UiArt_Counts();
	CHECK(UiArt_QueueCountForTest() == 0 && c.recorded == 1 && UiArt_ViewCountForTest() == 1 && c.checkedAtBind == 1 && c.recordedAtBind == 1);
	CHECK(LogHas("ui art: bind check: 1 checked, 1 recorded"));
	CHECK(SubWidth(v) == 0);   // no size in use yet
	UiArt_Tick(g_dev, g_ctx, 200);
	bool m = false;
	CHECK(SubWidth(v, 200, &m) == 8 && m);   // the next bind substitutes
	// the other view of the late-recorded texture: recorded when it is seen at a bind, substituted at that bind
	CHECK(SubWidth(v2) == 0);
	GameBind(g_ctx, 2, v2);
	CHECK(UiArt_ViewCountForTest() == 2 && Slot(2) != v2 && Slot(2) && TexWidth(Slot(2)) == 8 && UiArt_QueueCountForTest() == 0);
	HookBind(2, nullptr);
	// the written-later rule from the recording on: dropped and marked (no bind queues it again, also through a new view)
	UiArt_OnWrite(t);
	CHECK(UiArt_Counts().droppedWritten == 1 && UiArt_Counts().recorded == 0 && SubWidth(v) == 0 && SubWidth(v2) == 0);
	ID3D11ShaderResourceView* v3 = ViewEarly(t);
	Note(v); Note(v3);
	CHECK(UiArt_QueueCountForTest() == 0);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == 1);
	Rel(v3); Rel(v2); Rel(v); Rel(t);

	// a size already in use: the check loads the art at once and rebinds the slot that holds the original
	ID3D11Texture2D* t4 = CreateEarly(1);
	ID3D11ShaderResourceView* v4 = ViewEarly(t4);
	GameBind(g_ctx, 3, v4);
	CHECK(Slot(3) == v4 && UiArt_QueueCountForTest() == 1);
	Check();
	CHECK(Slot(3) != v4 && Slot(3) && TexWidth(Slot(3)) == 8);
	UiArt_Tick(g_dev, g_ctx, 0);
	CHECK(Slot(3) == v4);   // the original comes back from the slot's own reference
	HookBind(3, nullptr);

	// a non-matching early texture is checked once
	ID3D11Texture2D* t5 = CreateEarly(2);
	ID3D11ShaderResourceView* v5 = ViewEarly(t5);
	c = UiArt_Counts();
	Note(v5);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 1 && UiArt_Counts().notInStore == c.notInStore + 1 && UiArt_Counts().recordedAtBind == c.recordedAtBind);
	ID3D11ShaderResourceView* v5b = ViewEarly(t5);
	Note(v5); Note(v5b);
	CHECK(UiArt_QueueCountForTest() == 0);   // a second bind queues nothing (the marker, also for a new view)
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 1);

	// negative: a DYNAMIC texture (seed 1's pixels) is never read back, and marked
	D3D11_TEXTURE2D_DESC dd = Desc4();
	dd.Usage = D3D11_USAGE_DYNAMIC; dd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	ID3D11Texture2D* t6 = CreateEarly(1, dd);
	ID3D11ShaderResourceView* v6 = ViewEarly(t6);
	c = UiArt_Counts();
	Note(v6);
	CHECK(UiArt_QueueCountForTest() == 1);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind && UiArt_Counts().refusedAtBind == c.refusedAtBind + 1 && UiArt_Counts().recorded == c.recorded);
	Note(v6);
	CHECK(UiArt_QueueCountForTest() == 0);
	// a 2-mip texture (seed 1's level 0) qualifies by its description and is read back (level 0), but the store's record has
	// 1 mip: a miss
	dd = Desc4(); dd.MipLevels = 2;
	ID3D11Texture2D* t6m = nullptr;
	{
		uint8_t px[64], px1[16];
		Pixels(px, 1);
		memset(px1, 0, sizeof px1);
		const D3D11_SUBRESOURCE_DATA sd[2] = { { px, 16, 0 }, { px1, 8, 0 } };
		CHECK(SUCCEEDED(g_dev->CreateTexture2D(&dd, sd, &t6m)) && t6m);
	}
	D3D11_SHADER_RESOURCE_VIEW_DESC vdm = ViewDesc();
	ID3D11ShaderResourceView* v6m = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(t6m, &vdm, &v6m)) && v6m);
	// made after the DLL loaded, as ViewEarly's default: the creation hook takes the address out of the bind cache. Without it a view
	// that reuses the address of one released above (v, v2 or v3, cached as settled) is skipped at its bind (about 1 run in 5).
	if (v6m) UiArt_OnCreateSRV(g_dev, t6m, &vdm, v6m);
	Note(v6m);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 1 && UiArt_Counts().refusedAtBind == c.refusedAtBind + 1 && UiArt_QueueCountForTest() == 0);
	CHECK(UiArt_Counts().notInStore == c.notInStore + 1 && UiArt_Counts().recorded == c.recorded);
	// negative: a BC4 texture is refused by its description (not an art format)
	ID3D11Texture2D* t6b = nullptr;
	ID3D11ShaderResourceView* v6b = nullptr;
	{
		D3D11_TEXTURE2D_DESC bd = Desc4(); bd.Format = DXGI_FORMAT_BC4_TYPELESS;
		uint8_t blk[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
		const D3D11_SUBRESOURCE_DATA sd = { blk, 8, 0 };
		CHECK(SUCCEEDED(g_dev->CreateTexture2D(&bd, &sd, &t6b)) && t6b);
		D3D11_SHADER_RESOURCE_VIEW_DESC bv = ViewDesc(); bv.Format = DXGI_FORMAT_BC4_UNORM;
		CHECK(t6b && SUCCEEDED(g_dev->CreateShaderResourceView(t6b, &bv, &v6b)) && v6b);
		if (v6b) UiArt_OnCreateSRV(g_dev, t6b, &bv, v6b);   // as v6m
	}
	Note(v6b);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 1 && UiArt_Counts().refusedAtBind == c.refusedAtBind + 2 && UiArt_QueueCountForTest() == 0);

	// textures the hooks saw created are marked (or recorded): their binds queue nothing
	ID3D11Texture2D* h1 = Create(2);   // in no store
	D3D11_TEXTURE2D_DESC hd = Desc4(); hd.MipLevels = 2;
	ID3D11Texture2D* h2 = Create(g_dev, hd, 1);   // mips not as the store's record: a miss
	t_own = 1;
	ID3D11Texture2D* h3 = Create(1);   // the compositor's own
	t_own = 0;
	ID3D11Texture2D* h4 = Create(1);   // recorded
	ID3D11ShaderResourceView* hv[4] = { ViewEarly(h1), nullptr, ViewEarly(h3), View(h4) };
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC vd = ViewDesc();
		CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(h2, &vd, &hv[1])));
	}
	UiArt_NoteBind(0, 4, hv);
	CHECK(UiArt_QueueCountForTest() == 0);
	// the art's own substitute bound by the game (after PSGetShaderResources, say): its texture is marked
	UiArt_Tick(g_dev, g_ctx, 200);
	{
		UiArtBind b;
		CHECK(UiArt_BeginBind(0, 1, &hv[3], &b));
		Note(b.views[0]);
		UiArt_EndBind(&b);
	}
	CHECK(UiArt_QueueCountForTest() == 0);
	// arguments: refused as BeginBind refuses them; our own binds are not looked at
	ID3D11Texture2D* t7 = CreateEarly(1);
	ID3D11ShaderResourceView* e7 = ViewEarly(t7);
	UiArt_NoteBind(0, 1, nullptr);
	UiArt_NoteBind(128, 1, &e7);
	UiArt_NoteBind(0xffffffffu, 2, &e7);
	t_own = 1;
	Note(e7);
	t_own = 0;
	CHECK(UiArt_QueueCountForTest() == 0);
	ID3D11ShaderResourceView* nullv[2] = {};
	UiArt_NoteBind(0, 2, nullv);
	CHECK(UiArt_QueueCountForTest() == 0);

	// negative: a deferred-context bind only queues (no readback, no record); the check on the render thread records it
	ID3D11DeviceContext* dc = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &dc)) && dc);
	c = UiArt_Counts();
	if (dc)
	{
		GameBind(dc, 0, e7);
		CHECK(UiArt_QueueCountForTest() == 1 && UiArt_Counts().recorded == c.recorded && UiArt_Counts().checkedAtBind == c.checkedAtBind);
		Check();
		CHECK(UiArt_Counts().recorded == c.recorded + 1 && UiArt_Counts().recordedAtBind == c.recordedAtBind + 1);
		GameBind(dc, 0, e7);   // substituted on the deferred context now
		ID3D11ShaderResourceView* s = nullptr;
		dc->PSGetShaderResources(0, 1, &s);
		CHECK(s && s != e7 && TexWidth(s) == 8);
		Rel(s);
		ID3D11CommandList* cl = nullptr;
		dc->FinishCommandList(FALSE, &cl);
		Rel(cl);
		Rel(dc);
	}
	// from another thread
	ID3D11Texture2D* t8 = CreateEarly(1);
	ID3D11ShaderResourceView* v8 = ViewEarly(t8);
	std::thread th([&] { Note(v8); });
	th.join();
	CHECK(UiArt_QueueCountForTest() == 1);
	Check();
	CHECK(SubWidth(v8) == 8);

	// negative: a texture freed while queued: the queue's reference keeps it until the check, and the record goes with it
	ID3D11Texture2D* t9 = CreateEarly(1);
	ID3D11ShaderResourceView* v9 = ViewEarly(t9);
	bool gone9 = false;
	Watch(t9, &gone9);
	Note(v9);
	const LONG rec = UiArt_Counts().recorded;
	const int views = UiArt_ViewCountForTest();
	Rel(v9); Rel(t9);
	g_ctx->Flush();
	CHECK(!gone9 && UiArt_QueueCountForTest() == 1);
	Check();
	g_ctx->Flush();
	CHECK(gone9 && UiArt_QueueCountForTest() == 0 && UiArt_Counts().recorded == rec && UiArt_ViewCountForTest() == views);
	// ... and one freed while queued when the device goes, or the switch goes off: released, no leak
	ID3D11Texture2D* t10 = CreateEarly(1);
	ID3D11ShaderResourceView* v10 = ViewEarly(t10);
	bool gone10 = false;
	Watch(t10, &gone10);
	Note(v10);
	Rel(v10); Rel(t10);
	CHECK(!gone10 && UiArt_QueueCountForTest() == 1);
	UiArt_SwitchOff(g_dev, g_ctx);
	g_ctx->Flush();
	CHECK(gone10 && UiArt_QueueCountForTest() == 0);
	ID3D11Texture2D* t11 = CreateEarly(1);
	ID3D11ShaderResourceView* v11 = ViewEarly(t11);
	bool gone11 = false;
	Watch(t11, &gone11);
	Note(v11);
	Rel(v11); Rel(t11);
	UiArt_ReleaseDevice();
	g_ctx->Flush();
	CHECK(gone11 && UiArt_QueueCountForTest() == 0);
	// the switch on again: a texture recorded before (released with every record) is checked again at its next bind
	Note(v8);
	CHECK(UiArt_QueueCountForTest() == 1);
	Check();
	UiArt_Tick(g_dev, g_ctx, 150);
	CHECK(SubWidth(v8) == 6);

	Rel(v8); Rel(t8); Rel(e7); Rel(t7);
	for (ID3D11ShaderResourceView* x : hv) Rel(x);
	Rel(h1); Rel(h2); Rel(h3); Rel(h4);
	Rel(v6b); Rel(t6b); Rel(v6m); Rel(t6m); Rel(v6); Rel(t6); Rel(v5b); Rel(v5); Rel(t5); Rel(v4); Rel(t4);
	g_ctx->Flush();
	printf("ui_art_test: early: done\n");
}

// 300 distinct early textures bound every frame: the queue never grows past its cap, and none is lost
static void TestEarlyCap()
{
	CHECK(Begin(StdRoot(L"earlycap")) == 2);
	const int N = 300;
	std::vector<ID3D11Texture2D*> ts;
	std::vector<ID3D11ShaderResourceView*> vs;
	for (int i = 0; i < N; ++i) { ts.push_back(CreateEarly(1000 + i)); vs.push_back(ViewEarly(ts.back())); }
	int maxQueue = 0, frames = 0;
	for (; frames < 200; ++frames)
	{
		for (int i = 0; i < N; ++i) Note(vs[i]);
		maxQueue = (std::max)(maxQueue, UiArt_QueueCountForTest());
		if (!UiArt_QueueCountForTest()) break;
		Check();
	}
	const UiArtCounts c = UiArt_Counts();
	CHECK(maxQueue == kUiArtQueueCap && c.queueFull > 0);
	CHECK(c.checkedAtBind == N && frames >= N / kUiArtChecksPerFrame && frames < 200);
	// seeds 1000 + i with i = 25, 281 have seed 1's pixels (the pattern repeats every 256 seeds): those two are recorded
	CHECK(c.recordedAtBind == 2 && c.recorded == 2 && c.notInStore == N - 2);
	for (int i = 0; i < N; ++i) Note(vs[i]);
	CHECK(UiArt_QueueCountForTest() == 0);
	for (int i = 0; i < N; ++i) { Rel(vs[i]); Rel(ts[i]); }
	printf("ui_art_test: earlycap: done\n");
}

// ---- block-compressed and mipped originals (the design's 5.8 fixes 2 and 3), the switch's log line, the map-draw audit ----
// level l of seed's art at pct for an output of outW x outH (level 0 is ArtBytes)
static Bytes ArtLevel(int seed, uint32_t pct, uint32_t outW, uint32_t outH, uint32_t l)
{
	Bytes b((size_t)UiArtFmt::LevelBytes(outW, outH, l));
	for (size_t i = 0; i < b.size(); ++i) b[i] = (uint8_t)(i * 13 + seed * 7 + pct + l * 41);
	return b;
}
// one record of a version 2 store: the original's key, format and mips; the file holds every level of seed's art
struct ArtRec { uint64_t hash; uint32_t w, h, format, mips; int seed; };
static void WriteStore2(const std::wstring& root, uint32_t pct, const std::vector<ArtRec>& arts)
{
	const std::wstring dir = root + L"\\" + std::to_wstring(pct);
	CreateDirectoryW(dir.c_str(), nullptr);
	std::vector<UiArtFmt::IndexRecord> recs;
	for (const ArtRec& a : arts) recs.push_back(Rec(a.hash, a.w, a.h, pct, a.format, a.mips));
	std::sort(recs.begin(), recs.end(), UiArtFmt::Less);
	CHECK(WriteAll(dir + L"\\index.bin", MakeIndex(pct, recs)));
	for (const ArtRec& a : arts)
	{
		const UiArtFmt::IndexRecord r = Rec(a.hash, a.w, a.h, pct, a.format, a.mips);
		const uint32_t levels = a.mips > 1 ? UiArtFmt::ChainLevels(r.outW, r.outH) : 1;
		Bytes px;
		for (uint32_t l = 0; l < levels; ++l) { const Bytes b = ArtLevel(a.seed, pct, r.outW, r.outH, l); px.insert(px.end(), b.begin(), b.end()); }
		Bytes f = MakeFile(r, 0, (uint32_t)px.size(), px.size());
		memcpy(&f[32], px.data(), px.size());
		char name[48];
		UiArtFmt::FileName(name, r.hash, a.w, a.h);
		CHECK(WriteAll(dir + L"\\" + std::wstring(name, name + strlen(name)), f));
	}
}

// BC level 0 bytes of seed (any bytes are valid BC blocks): ceil(w / 4) x ceil(h / 4) blocks of bb bytes, tight
static Bytes BlocksOf(int seed, uint32_t w, uint32_t h, uint32_t bb)
{
	Bytes b((size_t)((w + 3) / 4) * ((h + 3) / 4) * bb);
	for (size_t i = 0; i < b.size(); ++i) b[i] = (uint8_t)(i * 29 + seed * 53 + 7);
	return b;
}
static uint64_t BlockHash(int seed, uint32_t w, uint32_t h, uint32_t bb) { return UiArtFmt::HashBlocks(BlocksOf(seed, w, h, bb).data(), (w + 3) / 4 * bb, w, h, bb); }

// A texture of format f (27 or BC), w x h, mips levels: level 0 is seed's (pixels or blocks), the others filler. hook: the
// creation hook sees it (noData: the hook is told level noData has no data; the texture itself is made with all of it).
static ID3D11Texture2D* CreateArt(DXGI_FORMAT f, int seed, uint32_t w, uint32_t h, UINT mips, bool hook = true, int noData = -1, UINT pitch0 = 0)
{
	const uint32_t bb = f == DXGI_FORMAT_BC1_TYPELESS ? 8 : (f == DXGI_FORMAT_BC2_TYPELESS || f == DXGI_FORMAT_BC3_TYPELESS) ? 16 : 0;
	std::vector<Bytes> lv;
	std::vector<D3D11_SUBRESOURCE_DATA> sd;
	for (UINT l = 0; l < mips; ++l)
	{
		const uint32_t lw = (std::max)(1u, w >> l), lh = (std::max)(1u, h >> l);
		const UINT pitch = bb ? (lw + 3) / 4 * bb : lw * 4;
		if (l == 0) lv.push_back(bb ? BlocksOf(seed, lw, lh, bb) : PixelsOf(seed, lw, lh));
		else lv.push_back(Bytes((size_t)pitch * (bb ? (lh + 3) / 4 : lh), (uint8_t)(0x40 + l)));
		sd.push_back({ lv.back().data(), pitch, 0 });
	}
	for (UINT l = 0; l < mips; ++l) sd[l].pSysMem = lv[l].data();
	D3D11_TEXTURE2D_DESC td = Desc4();
	td.Width = w; td.Height = h; td.MipLevels = mips; td.Format = f;
	ID3D11Texture2D* t = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, sd.data(), &t)) && t);
	if (t && hook)
	{
		std::vector<D3D11_SUBRESOURCE_DATA> told = sd;
		if (noData >= 0) told[noData].pSysMem = nullptr;
		if (pitch0) told[0].SysMemPitch = pitch0;
		UiArt_OnCreateTex2D(g_dev, &td, told.data(), t);
	}
	return t;
}
// a view of format f over mips [most, most + n) (n = -1: to the end); hook: the creation hook sees it
static ID3D11ShaderResourceView* ViewOf(ID3D11Texture2D* t, DXGI_FORMAT f, UINT most = 0, UINT n = (UINT)-1, bool hook = true, bool array = false)
{
	D3D11_SHADER_RESOURCE_VIEW_DESC vd = {};
	vd.Format = f;
	if (array)
	{
		vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
		vd.Texture2DArray.MostDetailedMip = most; vd.Texture2DArray.MipLevels = n; vd.Texture2DArray.FirstArraySlice = 0; vd.Texture2DArray.ArraySize = 1;
	}
	else
	{
		vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		vd.Texture2D.MostDetailedMip = most; vd.Texture2D.MipLevels = n;
	}
	ID3D11ShaderResourceView* v = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateShaderResourceView(t, &vd, &v)) && v);
	if (v && hook) UiArt_OnCreateSRV(g_dev, t, &vd, v);
	return v;
}
// v's substitute at bind (our reference), or null when passed through
static ID3D11ShaderResourceView* SubOf(ID3D11ShaderResourceView* v)
{
	UiArtBind b;
	ID3D11ShaderResourceView* s = nullptr;
	if (UiArt_BeginBind(0, 1, &v, &b) && b.views[0] != v) { s = b.views[0]; s->AddRef(); }
	UiArt_EndBind(&b);
	return s;
}
// the substitute's texture: R8G8B8A8_TYPELESS, outW x outH, levels levels, each holding exactly seed's art of that level at pct
static bool SubLevelsMatch(ID3D11ShaderResourceView* sub, int seed, uint32_t pct, uint32_t outW, uint32_t outH, UINT levels)
{
	if (!sub) return false;
	ID3D11Resource* r = nullptr;
	sub->GetResource(&r);
	ID3D11Texture2D* t = nullptr;
	bool ok = false;
	if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)))
	{
		D3D11_TEXTURE2D_DESC td;
		t->GetDesc(&td);
		D3D11_TEXTURE2D_DESC sd = td;
		sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
		ID3D11Texture2D* st = nullptr;
		if (td.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS && td.Width == outW && td.Height == outH && td.MipLevels == levels &&
		    SUCCEEDED(g_dev->CreateTexture2D(&sd, nullptr, &st)))
		{
			g_ctx->CopyResource(st, t);
			ok = true;
			for (UINT l = 0; l < levels; ++l)
			{
				const uint32_t lw = (std::max)(1u, outW >> l), lh = (std::max)(1u, outH >> l);
				const Bytes want = ArtLevel(seed, pct, outW, outH, l);
				D3D11_MAPPED_SUBRESOURCE m;
				if (FAILED(g_ctx->Map(st, l, D3D11_MAP_READ, 0, &m))) { ok = false; break; }
				for (uint32_t y = 0; y < lh; ++y)
					if (memcmp((const uint8_t*)m.pData + (size_t)y * m.RowPitch, &want[(size_t)y * lw * 4], lw * 4)) ok = false;
				g_ctx->Unmap(st, l);
			}
			st->Release();
		}
		t->Release();
	}
	if (r) r->Release();
	return ok;
}
static D3D11_SHADER_RESOURCE_VIEW_DESC DescOf(ID3D11ShaderResourceView* v) { D3D11_SHADER_RESOURCE_VIEW_DESC d = {}; if (v) v->GetDesc(&d); return d; }
static bool WholeChain(const D3D11_SHADER_RESOURCE_VIEW_DESC& d, UINT levels)
{
	return d.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? d.Texture2D.MostDetailedMip == 0 && (d.Texture2D.MipLevels == (UINT)-1 || d.Texture2D.MipLevels == levels)
	     : d.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY && d.Texture2DArray.MostDetailedMip == 0 && (d.Texture2DArray.MipLevels == (UINT)-1 || d.Texture2DArray.MipLevels == levels);
}
static size_t Count(const std::string& hay, const char* needle)
{
	size_t n = 0;
	for (size_t p = hay.find(needle); p != std::string::npos; p = hay.find(needle, p + 1)) ++n;
	return n;
}

static void TestBlockCompressed()
{
	// seed 11: BC3 8x8; seed 12: BC1 8x4; seed 13: BC2 8x8; seed 14: BC1 8x8 with 2 mips (both fixes)
	const std::wstring root = MakeRoot(L"bc");
	const uint64_t h3 = BlockHash(11, 8, 8, 16), h1 = BlockHash(12, 8, 4, 8), h2 = BlockHash(13, 8, 8, 16), h1m = BlockHash(14, 8, 8, 8);
	WriteStore2(root, 200, { { h3, 8, 8, 76, 1, 11 }, { h1, 8, 4, 70, 1, 12 }, { h2, 8, 8, 73, 1, 13 }, { h1m, 8, 8, 70, 2, 14 } });
	CHECK(Begin(root) == 1);
	ID3D11Texture2D* t3 = CreateArt(DXGI_FORMAT_BC3_TYPELESS, 11, 8, 8, 1);
	CHECK(UiArt_Counts().recorded == 1 && UiArt_Counts().notInStore == 0);
	ID3D11ShaderResourceView* v3 = ViewOf(t3, DXGI_FORMAT_BC3_UNORM);
	ID3D11ShaderResourceView* v3s = ViewOf(t3, DXGI_FORMAT_BC3_UNORM_SRGB, 0, 1);   // SRGB, MipLevels 1 = the whole (1-level) chain
	ID3D11ShaderResourceView* v3a = ViewOf(t3, DXGI_FORMAT_BC3_UNORM, 0, 1, true, true);   // a 2D array view of the one slice
	ID3D11Texture2D* t1 = CreateArt(DXGI_FORMAT_BC1_TYPELESS, 12, 8, 4, 1);
	ID3D11ShaderResourceView* v1 = ViewOf(t1, DXGI_FORMAT_BC1_UNORM_SRGB);
	ID3D11Texture2D* t2 = CreateArt(DXGI_FORMAT_BC2_TYPELESS, 13, 8, 8, 1);
	ID3D11ShaderResourceView* v2 = ViewOf(t2, DXGI_FORMAT_BC2_UNORM);
	ID3D11Texture2D* t1m = CreateArt(DXGI_FORMAT_BC1_TYPELESS, 14, 8, 8, 2);
	ID3D11ShaderResourceView* v1m = ViewOf(t1m, DXGI_FORMAT_BC1_UNORM);
	ID3D11ShaderResourceView* v1m0 = ViewOf(t1m, DXGI_FORMAT_BC1_UNORM, 0, 1);   // level 0 only: a part of the chain
	CHECK(UiArt_Counts().recorded == 4 && UiArt_ViewCountForTest() == 7 && UiArt_Counts().viewsRefused == 1);
	CHECK(Count(g_logText, "gets no substitute") == 1);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_Counts().failed == 0 && UiArt_Counts().oom == 0);
	CHECK(LogHas("ui art: size 200%: 4 textures switched in ") && LogHas(" ms, 0 not in the store, 0 failed"));
	ID3D11ShaderResourceView* s = SubOf(v3);
	CHECK(SubLevelsMatch(s, 11, 200, 16, 16, 1));   // the art, as R8G8B8A8
	CHECK(DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM && WholeChain(DescOf(s), 1));
	Rel(s);
	s = SubOf(v3s);
	CHECK(SubLevelsMatch(s, 11, 200, 16, 16, 1) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);   // SRGB maps to SRGB
	Rel(s);
	s = SubOf(v3a);
	CHECK(SubLevelsMatch(s, 11, 200, 16, 16, 1) && DescOf(s).ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM);
	Rel(s);
	s = SubOf(v1);
	CHECK(SubLevelsMatch(s, 12, 200, 16, 8, 1) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
	Rel(s);
	s = SubOf(v2);
	CHECK(SubLevelsMatch(s, 13, 200, 16, 16, 1) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM);
	Rel(s);
	s = SubOf(v1m);
	CHECK(SubLevelsMatch(s, 14, 200, 16, 16, 5) && WholeChain(DescOf(s), 5));   // block-compressed and mipped: the full chain
	Rel(s);
	s = SubOf(v1m0);
	CHECK(!s);   // a view of part of the chain: no substitute
	Rel(s);
	g_ctx->PSSetShaderResources(0, 1, &v3);
	UiArt_Tick(g_dev, g_ctx, 0);   // off: the line, and the original stays bound
	CHECK(LogHas("ui art: off: art released for 4 textures in "));
	// the game-end line's kinds (Task 21): the art in use until the switch off, 4 block-compressed, 1 of them mipped
	CHECK(UiArt_Counts().artBefore == 4 && UiArt_Counts().artBeforeBc == 4 && UiArt_Counts().artBeforeMipped == 1);
	CHECK(Slot(0) == v3);
	ID3D11ShaderResourceView* null1 = nullptr;
	g_ctx->PSSetShaderResources(0, 1, &null1);

	// negatives at creation: a BC4 texture, a BC3 with a short pitch, the wrong format in the store (BC3 bytes made as BC2), a
	// typed BC3 format (BC3_UNORM is not the game's typeless format): none recorded
	const LONG miss = UiArt_Counts().notInStore;
	ID3D11Texture2D* n4 = nullptr;
	{
		D3D11_TEXTURE2D_DESC bd = Desc4(); bd.Width = 8; bd.Height = 8; bd.Format = DXGI_FORMAT_BC4_TYPELESS;
		const Bytes blk = BlocksOf(11, 8, 8, 8);
		const D3D11_SUBRESOURCE_DATA sd = { blk.data(), 16, 0 };
		CHECK(SUCCEEDED(g_dev->CreateTexture2D(&bd, &sd, &n4)) && n4);
		if (n4) UiArt_OnCreateTex2D(g_dev, &bd, &sd, n4);
	}
	ID3D11Texture2D* nPitch = CreateArt(DXGI_FORMAT_BC3_TYPELESS, 11, 8, 8, 1, true, -1, 16);   // the hook is told pitch 16 < 32
	ID3D11Texture2D* nFmt = CreateArt(DXGI_FORMAT_BC2_TYPELESS, 11, 8, 8, 1);   // same bytes, another format: a miss
	ID3D11Texture2D* nTyped = CreateArt(DXGI_FORMAT_BC3_UNORM, 11, 8, 8, 1);
	CHECK(UiArt_Counts().recorded == 4 && UiArt_Counts().notInStore == miss + 1);

	// at first bind: a BC3 texture made before the switch loaded is read back (its block rows) and recorded
	ID3D11Texture2D* e3 = CreateArt(DXGI_FORMAT_BC3_TYPELESS, 11, 8, 8, 1, false);
	ID3D11ShaderResourceView* ev3 = ViewOf(e3, DXGI_FORMAT_BC3_UNORM_SRGB, 0, (UINT)-1, false);
	ID3D11Texture2D* e1m = CreateArt(DXGI_FORMAT_BC1_TYPELESS, 14, 8, 8, 2, false);
	ID3D11ShaderResourceView* ev1m = ViewOf(e1m, DXGI_FORMAT_BC1_UNORM, 0, (UINT)-1, false);
	const UiArtCounts c = UiArt_Counts();
	Note(ev3); Note(ev1m);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 2 && UiArt_Counts().recordedAtBind == c.recordedAtBind + 2);
	UiArt_Tick(g_dev, g_ctx, 200);
	s = SubOf(ev3);
	CHECK(SubLevelsMatch(s, 11, 200, 16, 16, 1) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
	Rel(s);
	s = SubOf(ev1m);
	CHECK(SubLevelsMatch(s, 14, 200, 16, 16, 5));
	Rel(s);
	Rel(ev1m); Rel(e1m); Rel(ev3); Rel(e3);
	Rel(nTyped); Rel(nFmt); Rel(nPitch); Rel(n4);
	Rel(v1m0); Rel(v1m); Rel(t1m); Rel(v2); Rel(t2); Rel(v1); Rel(t1); Rel(v3a); Rel(v3s); Rel(v3); Rel(t3);
	g_ctx->Flush();
	CHECK(UiArt_ViewCountForTest() == 0 && UiArt_Counts().recorded == 0 && UiArt_Counts().recordedTotal == 6);
	// the game-end line's count: every recording since the start (6, all freed by now: not alive, still counted), then from the
	// previous call on
	CHECK(UiArt_TakeGameRecorded() == 6 && UiArt_TakeGameRecorded() == 0);
	ID3D11Texture2D* g1 = CreateArt(DXGI_FORMAT_BC3_TYPELESS, 11, 8, 8, 1);
	ID3D11Texture2D* g2 = CreateArt(DXGI_FORMAT_BC2_TYPELESS, 13, 8, 8, 1);
	Rel(g1);
	CHECK(UiArt_Counts().recorded == 1 && UiArt_TakeGameRecorded() == 2 && UiArt_Counts().recordedTotal == 8);
	CHECK(UiArt_TakeGameRecorded() == 0);
	Rel(g2);
	UiArt_ResetForTest();
	CHECK(UiArt_TakeGameRecorded() == 0);   // a reset starts from 0 again
	printf("ui_art_test: bc: done\n");
}

static void TestMipChain()
{
	// seed 21: 8x8 R8G8B8A8, full chain (4 levels); seed 22: 8x8 with 2 of its 4 levels; seed 23: in the store with 1 mip only
	const std::wstring root = MakeRoot(L"mipchain");
	const uint64_t h21 = PixHash(21, 8, 8), h22 = PixHash(22, 8, 8), h23 = PixHash(23, 8, 8);
	WriteStore2(root, 150, { { h21, 8, 8, 27, 4, 21 }, { h22, 8, 8, 27, 2, 22 }, { h23, 8, 8, 27, 1, 23 } });
	WriteStore2(root, 200, { { h21, 8, 8, 27, 4, 21 }, { h22, 8, 8, 27, 2, 22 } });
	CHECK(Begin(root, true) == 2);
	const DXGI_FORMAT R = DXGI_FORMAT_R8G8B8A8_TYPELESS;
	ID3D11Texture2D* t = CreateArt(R, 21, 8, 8, 4);
	ID3D11Texture2D* tp = CreateArt(R, 22, 8, 8, 2);
	CHECK(UiArt_Counts().recorded == 2 && UiArt_Counts().notInStore == 0);
	ID3D11ShaderResourceView* vAll = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM);            // MipLevels -1
	ID3D11ShaderResourceView* vFour = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 0, 4); // the full count, SRGB
	ID3D11ShaderResourceView* vOne = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 1);       // level 0 only
	ID3D11ShaderResourceView* vLow = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM, 1);          // levels 1.. only
	ID3D11ShaderResourceView* vp = ViewOf(tp, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 2);        // the partial original's whole chain
	CHECK(UiArt_ViewCountForTest() == 5 && UiArt_Counts().viewsRefused == 2);
	CHECK(Count(g_logText, "gets no substitute") == 1);   // logged once per texture
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_Counts().failed == 0);
	ID3D11ShaderResourceView* s = SubOf(vAll);
	CHECK(SubLevelsMatch(s, 21, 200, 16, 16, 5) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM && WholeChain(DescOf(s), 5));   // every level
	Rel(s);
	s = SubOf(vFour);
	CHECK(SubLevelsMatch(s, 21, 200, 16, 16, 5) && DescOf(s).Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && WholeChain(DescOf(s), 5));
	Rel(s);
	s = SubOf(vp);
	CHECK(SubLevelsMatch(s, 22, 200, 16, 16, 5) && WholeChain(DescOf(s), 5));   // 2 levels in the original, the full chain in the art
	Rel(s);
	CHECK(!SubOf(vOne) && !SubOf(vLow));   // a part of the chain: no substitute
	UiArt_Tick(g_dev, g_ctx, 150);
	s = SubOf(vAll);
	CHECK(SubLevelsMatch(s, 21, 150, 12, 12, 4));   // 12 x 12: 4 levels
	Rel(s);
	// a view made while a size is in use: substituted at once with the whole chain; a part-of-chain one counted, not logged again
	ID3D11ShaderResourceView* vLate = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM);
	ID3D11ShaderResourceView* vLate1 = ViewOf(t, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 2);
	s = SubOf(vLate);
	CHECK(SubLevelsMatch(s, 21, 150, 12, 12, 4));
	Rel(s);
	CHECK(!SubOf(vLate1) && UiArt_Counts().viewsRefused == 3 && Count(g_logText, "gets no substitute") == 1);

	// negatives: mips not as the store's (seed 23's record has 1 mip, the texture 4; seed 21 made with 3 levels); initial data for
	// level 0 only; another texture's view refused never stops this one
	g_logText.clear();
	const LONG miss = UiArt_Counts().notInStore;
	ID3D11Texture2D* n23 = CreateArt(R, 23, 8, 8, 4);
	ID3D11Texture2D* n21 = CreateArt(R, 21, 8, 8, 3);
	CHECK(UiArt_Counts().notInStore == miss + 2 && !LogHas("ui art: miss "));   // listed only at a UI draw (Task 21)
	ID3D11Texture2D* nLevel0 = CreateArt(R, 21, 8, 8, 4, true, 1);   // the hook is told level 1 has no data
	ID3D11Texture2D* nLast = CreateArt(R, 21, 8, 8, 4, true, 3);
	CHECK(UiArt_Counts().recorded == 2 && UiArt_Counts().notInStore == miss + 2);   // not qualifying: no miss either
	// a 1-mip texture of seed 23 is recorded (the control)
	ID3D11Texture2D* c23 = CreateArt(R, 23, 8, 8, 1);
	CHECK(UiArt_Counts().recorded == 3);
	// MipLevels 0 in the description means the full chain (4 here): the data must cover it
	{
		std::vector<Bytes> lv;
		std::vector<D3D11_SUBRESOURCE_DATA> sd;
		for (UINT l = 0; l < 4; ++l)
		{
			const uint32_t lw = 8 >> l;
			lv.push_back(l ? Bytes((size_t)lw * lw * 4, 9) : PixelsOf(21, 8, 8));
			sd.push_back({ lv.back().data(), lw * 4, 0 });
		}
		D3D11_TEXTURE2D_DESC td = Desc4(); td.Width = 8; td.Height = 8; td.MipLevels = 0;
		ID3D11Texture2D* z = nullptr;
		CHECK(SUCCEEDED(g_dev->CreateTexture2D(&td, sd.data(), &z)) && z);
		if (z) UiArt_OnCreateTex2D(g_dev, &td, sd.data(), z);
		CHECK(UiArt_Counts().recorded == 4);
		Rel(z);
	}

	// at first bind: a mipped texture made before the switch loaded is read back (level 0 only) and recorded with its mips
	ID3D11Texture2D* e = CreateArt(R, 21, 8, 8, 4, false);
	ID3D11ShaderResourceView* ev = ViewOf(e, DXGI_FORMAT_R8G8B8A8_UNORM, 0, (UINT)-1, false);
	const UiArtCounts c = UiArt_Counts();
	Note(ev);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 1 && UiArt_Counts().recordedAtBind == c.recordedAtBind + 1);
	s = SubOf(ev);
	CHECK(SubLevelsMatch(s, 21, 150, 12, 12, 4));
	Rel(s);
	// ... and one whose mips are not the store's: read back, a miss
	ID3D11Texture2D* e3 = CreateArt(R, 21, 8, 8, 3, false);
	ID3D11ShaderResourceView* ev3 = ViewOf(e3, DXGI_FORMAT_R8G8B8A8_UNORM, 0, (UINT)-1, false);
	Note(ev3);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind + 2 && UiArt_Counts().recordedAtBind == c.recordedAtBind + 1 && UiArt_Counts().notInStore == c.notInStore + 1);
	Rel(ev3); Rel(e3); Rel(ev); Rel(e);
	Rel(c23); Rel(nLast); Rel(nLevel0); Rel(n21); Rel(n23);
	Rel(vLate1); Rel(vLate); Rel(vp); Rel(vLow); Rel(vOne); Rel(vFour); Rel(vAll); Rel(tp); Rel(t);
	g_ctx->Flush();
	CHECK(UiArt_ViewCountForTest() == 0 && UiArt_Counts().recorded == 0);
	printf("ui_art_test: mipchain: done\n");
}

// the map-draw audit: a substitute bound at a draw that is not a UI draw is logged once per texture hash, with ui_art_misses=1
static void TestAudit()
{
	const std::wstring root = StdRoot(L"audit");
	CHECK(Begin(root, true) == 2);
	ID3D11Texture2D* t = Create(1);
	ID3D11ShaderResourceView* v = View(t);
	ID3D11ShaderResourceView* v2 = View(t);
	ID3D11Texture2D* o = Create(2);   // in no store
	ID3D11ShaderResourceView* ov = View(o);
	ID3D11ShaderResourceView* slots[3] = { ov, v, nullptr };
	UiArt_NoteNonUiDraw(3, slots);   // no size in use: no substitute bound
	CHECK(!LogHas("non-ui draw"));
	UiArt_Tick(g_dev, g_ctx, 200);
	ID3D11ShaderResourceView* s = SubOf(v);
	ID3D11ShaderResourceView* s2 = SubOf(v2);
	UiArt_NoteNonUiDraw(3, slots);   // the game's original bound (not substituted): nothing
	CHECK(!LogHas("non-ui draw"));
	ID3D11ShaderResourceView* bound[3] = { ov, s, nullptr };
	UiArt_NoteNonUiDraw(3, bound);
	char want[96];
	snprintf(want, sizeof want, "ui art: non-ui draw %016llx 4x4", (unsigned long long)PixHash(1));
	CHECK(Count(g_logText, want) == 1 && UiArt_Counts().nonUiDraw == 1);
	ID3D11ShaderResourceView* bound2[2] = { s2, s };
	UiArt_NoteNonUiDraw(2, bound2);   // the same hash again (another view): once per hash
	UiArt_Tick(g_dev, g_ctx, 150);
	ID3D11ShaderResourceView* s150 = SubOf(v);
	UiArt_NoteNonUiDraw(1, &s150);    // another size, the same hash: still once
	CHECK(Count(g_logText, want) == 1 && UiArt_Counts().nonUiDraw == 1);
	UiArt_NoteNonUiDraw(0, nullptr);
	UiArt_NoteNonUiDraw(200, bound);  // more than the slot count: nothing
	// negative: without ui_art_misses nothing is logged
	CHECK(Begin(root, false) == 2);
	ID3D11Texture2D* t3 = Create(1);
	ID3D11ShaderResourceView* v3 = View(t3);
	UiArt_Tick(g_dev, g_ctx, 200);
	ID3D11ShaderResourceView* s3 = SubOf(v3);
	UiArt_NoteNonUiDraw(1, &s3);
	CHECK(s3 && !LogHas("non-ui draw") && UiArt_Counts().nonUiDraw == 0);
	Rel(s3); Rel(v3); Rel(t3);
	Rel(s150); Rel(s2); Rel(s); Rel(ov); Rel(o); Rel(v2); Rel(v); Rel(t);
	printf("ui_art_test: audit: done\n");
}

// Task 21: the miss list and the audit at draws, with ui_scale.cpp's real UI-draw test. A miss is listed only at a UI draw that samples
// the texture, once per hash; a texture sampled only by map draws is never listed; a UI draw through a second UI vertex shader (learned
// from a constant-free draw on the UI context, not from a clip program) is never audited as a non-UI draw.
static void BeginUi(const std::wstring& root, bool listMisses)
{
	CHECK(Begin(root, listMisses) == 2);
	UiArtEnv e;
	e.log = Log; e.ownFlag = OwnFlag; e.storeRoot = root; e.listMisses = listMisses;
	e.isUiDraw = UiBias_IsUiDraw; e.uiDrawKnown = UiBias_VsCount; e.describeDraw = UiBias_DescribeDraw;
	UiArt_SetEnv(e);
}
static void SetDraw(ID3D11VertexShader* vs, ID3D11Buffer* vcb, ID3D11PixelShader* ps, ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b)
{
	g_ctx->VSSetShader(vs, nullptr, 0);
	g_ctx->VSSetConstantBuffers(0, 1, &vcb);
	g_ctx->PSSetShader(ps, nullptr, 0);
	ID3D11ShaderResourceView* v[2] = { a, b };
	g_ctx->PSSetShaderResources(0, 2, v);
}
static void TestMisses()
{
	const std::wstring root = StdRoot(L"misses");
	ID3D11VertexShader *vsUi = nullptr, *vs2 = nullptr, *vsMap = nullptr;
	ID3D11PixelShader *psClip = nullptr, *psUi = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vsUi)));
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vs2)) && vs2 != vsUi);
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSGrid, sizeof(g_VSGrid), nullptr, &vsMap)));
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &psClip)));
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSMipProbe, sizeof(g_PSMipProbe), nullptr, &psUi)));
	float cbd[16] = {};
	D3D11_BUFFER_DESC bd = { sizeof cbd, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
	D3D11_SUBRESOURCE_DATA cd = { cbd, 0, 0 };
	ID3D11Buffer* cb = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateBuffer(&bd, &cd, &cb)));
	UiBias_ResetForTest();
	UiClip_ResetForTest();
	void* objs[kUiClipN] = {};
	objs[0] = psClip;   // a clip program (88345e21)
	UiClip_SetObjects(objs);

	BeginUi(root, true);
	ID3D11Texture2D* t = Create(1);          // in the stores: recorded
	ID3D11ShaderResourceView* v = View(t);
	ID3D11Texture2D* mt = Create(2);         // qualifies, in no store: a miss
	ID3D11ShaderResourceView* mv = View(mt);
	ID3D11Texture2D* mapt = Create(3);       // qualifies, in no store, sampled only by map draws
	ID3D11ShaderResourceView* mapv = View(mapt);
	CHECK(UiArt_Counts().notInStore == 2 && !LogHas("ui art: miss"));   // counted at creation, not listed
	char want[96], wantMap[96], wantAudit[96];
	snprintf(want, sizeof want, "ui art: miss %016llx 4x4", (unsigned long long)PixHash(2));
	snprintf(wantMap, sizeof wantMap, "ui art: miss %016llx 4x4", (unsigned long long)PixHash(3));
	snprintf(wantAudit, sizeof wantAudit, "ui art: non-ui draw %016llx 4x4", (unsigned long long)PixHash(1));
	// no UI vertex shader known yet: a draw through vs2 sampling the miss lists nothing (it could not be told from a map draw)
	SetDraw(vs2, nullptr, psUi, mv, nullptr);
	UiArt_OnDraw(g_ctx);
	CHECK(!LogHas("ui art: miss") && UiBias_VsCount() == 0);
	// a clip program's draw (the recorded texture): the first UI vertex shader learned, nothing listed
	SetDraw(vsUi, nullptr, psClip, v, nullptr);
	UiArt_OnDraw(g_ctx);
	CHECK(UiBias_VsCount() == 1 && !LogHas("ui art: miss"));
	// negative: map draws (their vertex shader with a constant buffer) sampling a qualifying texture: no miss line, before and while
	// a size is in use, and no audit line (no substitute)
	SetDraw(vsMap, cb, psUi, mapv, nullptr);
	UiArt_OnDraw(g_ctx);
	UiArt_Tick(g_dev, g_ctx, 200);
	ID3D11ShaderResourceView* s = SubOf(v);
	CHECK(s != nullptr);
	UiArt_OnDraw(g_ctx);
	UiArt_OnDraw(g_ctx);
	CHECK(!LogHas(wantMap) && !LogHas("non-ui draw") && UiBias_VsCount() == 1);
	// a UI draw through the second UI vertex shader (constant-free, a non-clip program), sampling the miss and the substitute: the
	// miss listed exactly once, and the audit reports nothing
	SetDraw(vs2, nullptr, psUi, mv, s);
	UiArt_OnDraw(g_ctx);
	CHECK(UiBias_VsCount() == 2 && Count(g_logText, want) == 1 && !LogHas("non-ui draw"));
	UiArt_OnDraw(g_ctx);
	SetDraw(vsUi, nullptr, psUi, mv, s);
	UiArt_OnDraw(g_ctx);
	CHECK(Count(g_logText, want) == 1 && !LogHas("non-ui draw") && UiArt_Counts().missAtUiDraw == 1 && UiArt_Counts().nonUiDraw == 0);
	// another texture with the same pixels: still once per hash
	ID3D11Texture2D* mt2 = Create(2);
	ID3D11ShaderResourceView* mv2 = View(mt2);
	SetDraw(vs2, nullptr, psUi, mv2, nullptr);
	UiArt_OnDraw(g_ctx);
	CHECK(Count(g_logText, want) == 1 && !LogHas(wantMap));
	// the map draw with the substitute bound: audited (the real map-draw case), with the draw described
	SetDraw(vsMap, cb, psUi, s, nullptr);
	UiArt_OnDraw(g_ctx);
	CHECK(Count(g_logText, wantAudit) == 1 && LogHas("1 vs constant buffers") && UiArt_Counts().nonUiDraw == 1);
	// our own draws: nothing
	ID3D11Texture2D* mt4 = Create(4);
	ID3D11ShaderResourceView* mv4 = View(mt4);
	SetDraw(vs2, nullptr, psUi, mv4, nullptr);
	*OwnFlag() = 1;
	UiArt_OnDraw(g_ctx);
	*OwnFlag() = 0;
	char want4[96];
	snprintf(want4, sizeof want4, "ui art: miss %016llx 4x4", (unsigned long long)PixHash(4));
	CHECK(!LogHas(want4));
	UiArt_OnDraw(g_ctx);   // and the same draw made by the game: listed
	CHECK(Count(g_logText, want4) == 1);
	g_ctx->ClearState();
	Rel(mv4); Rel(mt4); Rel(mv2); Rel(mt2); Rel(s);

	// negative: without ui_art_misses nothing is listed or audited, even at a UI draw
	BeginUi(root, false);
	ID3D11Texture2D* q = Create(2);
	ID3D11ShaderResourceView* qv = View(q);
	SetDraw(vs2, nullptr, psUi, qv, nullptr);
	UiArt_OnDraw(g_ctx);
	CHECK(UiArt_Counts().notInStore == 1 && !LogHas("ui art: miss") && UiArt_Counts().missAtUiDraw == 0);
	g_ctx->ClearState();
	Rel(qv); Rel(q);
	Rel(mapv); Rel(mapt); Rel(mv); Rel(mt); Rel(v); Rel(t);
	UiBias_ResetForTest();
	UiClip_ResetForTest();
	UiArt_ResetForTest();
	Rel(cb); Rel(psUi); Rel(psClip); Rel(vsMap); Rel(vs2); Rel(vsUi);
	printf("ui_art_test: misses: done\n");
}

// Task 23: the second live run's audit false positives. The grid9 frames and scrollbars draw through a UI vertex shader with 2 vertex-
// shader constant buffers and the unclipped twin of clip program 01864711, before any clip program drew through that vertex shader:
// recognised as UI draws by the twin (the miss listed, no audit line); a map draw with its constant buffers on the same context is
// still audited. The audit line's description is made outside g_cs (the Task 21 review: D3D calls under the registry lock).
static volatile LONG g_describeSawLock = -1;
static DWORD WINAPI CountsThread(void*) { UiArt_Counts(); return 0; }
static void DescribeProbe(ID3D11DeviceContext* c, char* buf, size_t n)
{
	// another thread takes g_cs (UiArt_Counts): it finishes at once unless this call is made under the lock
	HANDLE th = CreateThread(nullptr, 0, CountsThread, nullptr, 0, nullptr);
	const DWORD w = th ? WaitForSingleObject(th, 2000) : WAIT_FAILED;
	if (th) { if (w != WAIT_OBJECT_0) WaitForSingleObject(th, INFINITE); CloseHandle(th); }
	InterlockedExchange(&g_describeSawLock, w == WAIT_OBJECT_0 ? 0 : 1);
	UiBias_DescribeDraw(c, buf, n);
}
static void TestMissesTwin()
{
	const std::wstring root = StdRoot(L"missestwin");
	ID3D11VertexShader *vsGrid = nullptr, *vsMap = nullptr;
	ID3D11PixelShader *psTwin = nullptr, *psOther = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vsGrid)));
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSGrid, sizeof(g_VSGrid), nullptr, &vsMap)));
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSMipProbe, sizeof(g_PSMipProbe), nullptr, &psTwin)));
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &psOther)));
	float cbd[16] = {};
	D3D11_BUFFER_DESC bd = { sizeof cbd, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
	D3D11_SUBRESOURCE_DATA cd = { cbd, 0, 0 };
	ID3D11Buffer* cb = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateBuffer(&bd, &cd, &cb)));
	UiBias_ResetForTest();
	UiClip_ResetForTest();
	void* twins[kUiClipN] = {};
	twins[12] = psTwin;   // 6717b304, the twin of 01864711
	UiClip_SetTwinObjects(twins);

	CHECK(Begin(root, true) == 2);
	UiArtEnv e;
	e.log = Log; e.ownFlag = OwnFlag; e.storeRoot = root; e.listMisses = true;
	e.isUiDraw = UiBias_IsUiDraw; e.uiDrawKnown = UiBias_VsCount; e.describeDraw = DescribeProbe;
	UiArt_SetEnv(e);
	ID3D11Texture2D* t = Create(1);          // in the stores: substituted at 200
	ID3D11ShaderResourceView* v = View(t);
	ID3D11Texture2D* mt = Create(2);         // in no store: a miss
	ID3D11ShaderResourceView* mv = View(mt);
	UiArt_Tick(g_dev, g_ctx, 200);
	ID3D11ShaderResourceView* s = SubOf(v);
	CHECK(s != nullptr);
	char want[96], wantAudit[96];
	snprintf(want, sizeof want, "ui art: miss %016llx 4x4", (unsigned long long)PixHash(2));
	snprintf(wantAudit, sizeof wantAudit, "ui art: non-ui draw %016llx 4x4", (unsigned long long)PixHash(1));
	// the grid9 frame: 2 vertex-shader constant buffers, the twin, the substitute and the miss; no clip program has drawn
	ID3D11Buffer* two[2] = { cb, cb };
	g_ctx->VSSetShader(vsGrid, nullptr, 0);
	g_ctx->VSSetConstantBuffers(0, 2, two);
	g_ctx->PSSetShader(psTwin, nullptr, 0);
	ID3D11ShaderResourceView* sv[2] = { s, mv };
	g_ctx->PSSetShaderResources(0, 2, sv);
	UiArt_OnDraw(g_ctx);
	CHECK(UiBias_VsCount() == 1 && Count(g_logText, want) == 1 && !LogHas("non-ui draw") && UiArt_Counts().nonUiDraw == 0);
	// the same vertex shader through another pixel shader (the shader it taught): still a UI draw
	g_ctx->PSSetShader(psOther, nullptr, 0);
	UiArt_OnDraw(g_ctx);
	CHECK(!LogHas("non-ui draw"));
	// negative: a map draw with its constant buffers on the same context, the substitute bound: audited, described outside g_cs
	g_ctx->VSSetShader(vsMap, nullptr, 0);
	UiArt_OnDraw(g_ctx);
	CHECK(Count(g_logText, wantAudit) == 1 && LogHas("2 vs constant buffers") && UiArt_Counts().nonUiDraw == 1);
	CHECK(g_describeSawLock == 0);
	g_ctx->ClearState();
	Rel(s); Rel(mv); Rel(mt); Rel(v); Rel(t);
	{
		void* none[kUiClipN] = {};
		UiClip_SetTwinObjects(none);
	}
	UiBias_ResetForTest();
	UiClip_ResetForTest();
	UiArt_ResetForTest();
	Rel(cb); Rel(psOther); Rel(psTwin); Rel(vsMap); Rel(vsGrid);
	printf("ui_art_test: missestwin: done\n");
}

// the Task 18 review's minors: a write to a queued texture (M3); the bind cache after a failed view record (M1)
static void TestQueuedWrite()
{
	CHECK(Begin(StdRoot(L"queuedwrite")) == 2);
	ID3D11Texture2D* t = CreateEarly(1);
	ID3D11ShaderResourceView* v = ViewEarly(t);
	bool gone = false;
	Watch(t, &gone);
	Note(v);
	CHECK(UiArt_QueueCountForTest() == 1);
	UiArt_OnWrite(t);   // a write while it waits (a deferred context, say): dropped from the queue, its references released, marked
	CHECK(UiArt_QueueCountForTest() == 0);
	Check();
	Note(v);
	CHECK(UiArt_QueueCountForTest() == 0 && UiArt_Counts().checkedAtBind == 0 && UiArt_Counts().recorded == 0);
	Rel(v); Rel(t);
	g_ctx->Flush();
	CHECK(gone);   // the queue's references went
	printf("ui_art_test: queuedwrite: done\n");
}

// ---- codec-1 stores on WARP (Task 22): the same pixels as codec 0, damaged files, Cabinet missing -------------------------
enum Damage { DMG_NONE, DMG_RAW, DMG_TRUNC, DMG_FLIP, DMG_STORED_LARGE, DMG_STORED_SMALL, DMG_DEC_SMALL, DMG_DEC_LARGE, DMG_CODEC2 };
struct C1Img { int seed; uint32_t mips; Damage dmg; };   // 64 x 64 R8G8B8A8 originals of seed's pixels
// a store of every image's art (ArtLevel, every level of a mipped one): codec 1 (Encode, as the generator writes it) unless
// DMG_RAW (codec 0), then the damage
static void WriteStoreC(const std::wstring& root, uint32_t pct, const std::vector<C1Img>& imgs)
{
	const std::wstring dir = root + L"\\" + std::to_wstring(pct);
	CreateDirectoryW(dir.c_str(), nullptr);
	std::vector<UiArtFmt::IndexRecord> recs;
	for (const C1Img& m : imgs) recs.push_back(Rec(PixHash(m.seed, 64, 64), 64, 64, pct, 27, m.mips));
	std::sort(recs.begin(), recs.end(), UiArtFmt::Less);
	CHECK(WriteAll(dir + L"\\index.bin", MakeIndex(pct, recs)));
	for (const C1Img& m : imgs)
	{
		const UiArtFmt::IndexRecord r = Rec(PixHash(m.seed, 64, 64), 64, 64, pct, 27, m.mips);
		const uint32_t levels = m.mips > 1 ? UiArtFmt::ChainLevels(r.outW, r.outH) : 1;
		Bytes px;
		for (uint32_t l = 0; l < levels; ++l) { const Bytes b = ArtLevel(m.seed, pct, r.outW, r.outH, l); px.insert(px.end(), b.begin(), b.end()); }
		Bytes f;
		if (m.dmg == DMG_RAW)
		{
			f = MakeFile(r, 0, (uint32_t)px.size(), px.size());
			memcpy(&f[32], px.data(), px.size());
		}
		else
		{
			Bytes body;
			uint32_t stored = 0;
			if (m.dmg == DMG_DEC_SMALL || m.dmg == DMG_DEC_LARGE)
			{
				Bytes wrong = px;
				if (m.dmg == DMG_DEC_SMALL) wrong.resize(wrong.size() - 4);
				else wrong.resize(wrong.size() + 64, 5);
				body = RawStream(wrong, &stored);
			}
			else
			{
				CHECK(UiArtCodec::Encode(SystemCodec(), px.data(), px.size(), r.outW, r.outH, levels, &body) == UiArtCodec::ENC_CODEC1);
				stored = (uint32_t)(body.size() - UiArtFmt::kStreamCheckBytes);
			}
			CHECK(body.size() * 3 < px.size());
			if (m.dmg == DMG_STORED_LARGE) stored += 50;
			if (m.dmg == DMG_STORED_SMALL) stored -= 3;
			f = MakeFile(r, m.dmg == DMG_CODEC2 ? 2 : 1, stored, body.size());
			memcpy(&f[32], body.data(), body.size());
			if (m.dmg == DMG_TRUNC) f.resize(f.size() - 7);
			if (m.dmg == DMG_FLIP) f[32 + body.size() / 2] ^= 0x10;
		}
		char name[48];
		UiArtFmt::FileName(name, r.hash, 64, 64);
		CHECK(WriteAll(dir + L"\\" + std::wstring(name, name + strlen(name)), f));
	}
}
static bool NoCabinet(UiArtCodec::Api* a) { memset(a, 0, sizeof *a); return false; }   // Windows 7: no Cabinet.dll

static void TestCodec1Switch()
{
	const DXGI_FORMAT R = DXGI_FORMAT_R8G8B8A8_TYPELESS, U = DXGI_FORMAT_R8G8B8A8_UNORM;
	// the same art (seed 41: one level; seed 42: the whole chain) from a codec-0 store and from a codec-1 store: the same pixels
	const std::wstring r0 = MakeRoot(L"codec1 raw"), r1 = MakeRoot(L"codec1");
	WriteStoreC(r0, 200, { { 41, 1, DMG_RAW }, { 42, 7, DMG_RAW } });
	WriteStoreC(r1, 200, { { 41, 1, DMG_NONE }, { 42, 7, DMG_NONE } });
	for (int k = 0; k < 2; ++k)
	{
		CHECK(Begin(k ? r1 : r0) == 1);
		ID3D11Texture2D* t1 = CreateArt(R, 41, 64, 64, 1);
		ID3D11Texture2D* t2 = CreateArt(R, 42, 64, 64, 7);
		ID3D11ShaderResourceView* v1 = ViewOf(t1, U);
		ID3D11ShaderResourceView* v2 = ViewOf(t2, U);
		CHECK(UiArt_Counts().recorded == 2);
		UiArt_Tick(g_dev, g_ctx, 200);
		CHECK(UiArt_Counts().failed == 0);
		ID3D11ShaderResourceView* s = SubOf(v1);
		CHECK(SubLevelsMatch(s, 41, 200, 128, 128, 1));
		Rel(s);
		s = SubOf(v2);
		CHECK(SubLevelsMatch(s, 42, 200, 128, 128, 8));
		Rel(s);
		// the switch line keeps its form, with the decode time after it
		CHECK(LogHas("ui art: size 200%: 2 textures switched in ") && LogHas(" ms, 0 not in the store, 0 failed, decode ") && !LogHas("codec 1 needs"));
		UiArt_Tick(g_dev, g_ctx, 0);
		Rel(v1); Rel(v2); Rel(t1); Rel(t2);
	}

	// damaged codec-1 files: each a clean failure with no art; the good codec-1 and codec-0 files beside them load
	const std::wstring r2 = MakeRoot(L"codec1 damaged");
	const std::vector<C1Img> dmg = { { 51, 1, DMG_TRUNC }, { 52, 1, DMG_FLIP }, { 53, 1, DMG_STORED_LARGE }, { 54, 1, DMG_STORED_SMALL },
	                                 { 55, 1, DMG_DEC_SMALL }, { 56, 7, DMG_DEC_LARGE }, { 57, 1, DMG_CODEC2 }, { 58, 7, DMG_NONE }, { 59, 1, DMG_RAW } };
	WriteStoreC(r2, 200, dmg);
	CHECK(Begin(r2) == 1);
	std::vector<ID3D11Texture2D*> ts;
	std::vector<ID3D11ShaderResourceView*> vs;
	for (const C1Img& m : dmg) { ts.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); vs.push_back(ViewOf(ts.back(), U)); }
	CHECK(UiArt_Counts().recorded == (LONG)dmg.size());
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_Counts().failed == 7);
	for (size_t i = 0; i < 7; ++i) CHECK(!SubOf(vs[i]));
	ID3D11ShaderResourceView* s = SubOf(vs[7]);
	CHECK(SubLevelsMatch(s, 58, 200, 128, 128, 8));
	Rel(s);
	s = SubOf(vs[8]);
	CHECK(SubLevelsMatch(s, 59, 200, 128, 128, 1));
	Rel(s);
	CHECK(LogHas("ui art: size 200%: 2 textures switched in ") && LogHas(" 7 failed, decode "));
	CHECK(Count(g_logText, ": file: stored size mismatch") == 3 && Count(g_logText, ": file: stream check mismatch") == 1 &&
	      Count(g_logText, ": file: corrupt stream") == 2 && Count(g_logText, ": file: unsupported codec") == 1);
	UiArt_Tick(g_dev, g_ctx, 0);
	for (size_t i = 0; i < ts.size(); ++i) { Rel(vs[i]); Rel(ts[i]); }

	// Cabinet missing (the loader injected): codec-1 files fail cleanly with one line for the session; codec 0 still loads
	const std::wstring r3 = MakeRoot(L"codec1 no cabinet");
	WriteStoreC(r3, 200, { { 41, 1, DMG_NONE }, { 42, 7, DMG_NONE }, { 43, 1, DMG_RAW } });
	CHECK(Begin(r3) == 1);
	UiArt_SetCodecLoaderForTest(NoCabinet);
	ID3D11Texture2D* a = CreateArt(R, 41, 64, 64, 1);
	ID3D11Texture2D* b = CreateArt(R, 42, 64, 64, 7);
	ID3D11Texture2D* c = CreateArt(R, 43, 64, 64, 1);
	ID3D11ShaderResourceView* va = ViewOf(a, U);
	ID3D11ShaderResourceView* vb = ViewOf(b, U);
	ID3D11ShaderResourceView* vc = ViewOf(c, U);
	UiArt_Tick(g_dev, g_ctx, 200);
	CHECK(UiArt_Counts().failed == 2 && !SubOf(va) && !SubOf(vb));
	s = SubOf(vc);
	CHECK(SubLevelsMatch(s, 43, 200, 128, 128, 1));
	Rel(s);
	CHECK(Count(g_logText, "ui art: codec 1 needs Windows 8 or later; 2 textures without art") == 1 && !LogHas("codec 1 unavailable"));
	CHECK(LogHas("ui art: size 200%: 1 textures switched in ") && LogHas(" 2 failed, decode "));
	UiArt_Tick(g_dev, g_ctx, 0);
	UiArt_Tick(g_dev, g_ctx, 200);   // a second switch: counted again, never logged again
	CHECK(UiArt_Counts().failed == 4 && Count(g_logText, "codec 1 needs Windows 8") == 1);
	UiArt_Tick(g_dev, g_ctx, 0);
	Rel(va); Rel(vb); Rel(vc); Rel(a); Rel(b); Rel(c);
	UiArt_ResetForTest();   // the system loader again
	printf("ui_art_test: codec1: done\n");
}

// ---- threaded switches (Task 24): the same substitutes as a serial one, failures, Cabinet missing, buffers released, a stop ---
static std::vector<std::string> TexLines()   // the per-texture lines of the log, in order ("ui art: 200%\<file>: ...")
{
	std::vector<std::string> out;
	size_t at = 0;
	while (at < g_logText.size())
	{
		size_t e = g_logText.find('\n', at);
		if (e == std::string::npos) e = g_logText.size();
		const std::string line = g_logText.substr(at, e - at);
		if (line.compare(0, 13, "ui art: 200%\\") == 0) out.push_back(line);
		at = e + 1;
	}
	return out;
}
static std::vector<ID3D11Texture2D*> g_hookTex;
static std::vector<ID3D11ShaderResourceView*> g_hookViews;
static size_t g_hookAt;
static LONG g_hookLive;
static bool g_hookStop;
// at texture g_hookAt: the game lets go of every second texture and view on another thread (their records drop during the load),
// and the decode buffers in use are noted; with g_hookStop, that texture is out of video memory instead
static std::vector<size_t> g_hookSeen;
static bool LoadHook(size_t i)
{
	g_hookSeen.push_back(i);
	if (i != g_hookAt) return false;
	g_hookLive = UiArt_DecodeStatsForTest().liveBytes;
	if (g_hookStop) return true;
	std::thread t([] {
		for (size_t k = 0; k < g_hookTex.size(); k += 2) { Rel(g_hookViews[k]); Rel(g_hookTex[k]); g_hookViews[k] = nullptr; g_hookTex[k] = nullptr; }
	});
	t.join();
	return false;
}

static void TestThreadedSwitch()
{
	const DXGI_FORMAT R = DXGI_FORMAT_R8G8B8A8_TYPELESS, U = DXGI_FORMAT_R8G8B8A8_UNORM;
	// 16 textures, single-level and mipped, codec 1 and codec 0, with damaged files among them
	std::vector<C1Img> imgs;
	for (int k = 0; k < 16; ++k)
	{
		const int seed = 70 + k;
		const Damage d = k == 5 ? DMG_FLIP : k == 9 ? DMG_TRUNC : k == 12 ? DMG_DEC_LARGE : k == 3 ? DMG_RAW : DMG_NONE;
		imgs.push_back({ seed, (k % 3 == 1) ? 7u : 1u, d });
	}
	const std::wstring root = MakeRoot(L"threads");
	WriteStoreC(root, 200, imgs);
	std::vector<std::string> lines[2];
	for (int mode = 0; mode < 2; ++mode)   // 0: serial (the switch's own thread), 1: 4 decode threads
	{
		CHECK(Begin(root) == 1);
		UiArt_SetDecodeThreadsForTest(mode ? 4 : 0);
		UiArt_CountArtForTest(true);
		std::vector<ID3D11Texture2D*> ts;
		std::vector<ID3D11ShaderResourceView*> vs;
		for (const C1Img& m : imgs) { ts.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); vs.push_back(ViewOf(ts.back(), U)); }
		UiArt_Tick(g_dev, g_ctx, 200);
		const UiArtDecodeStats st = UiArt_DecodeStatsForTest();
		CHECK(st.threads == (mode ? 4u : 0u));
		CHECK(st.liveBytes == 0 && st.peakBytes > 0);   // every decode buffer released at the switch's end
		CHECK(UiArt_Counts().failed == 3 && UiArt_ArtAliveForTest() == 13);
		for (size_t i = 0; i < imgs.size(); ++i)
		{
			ID3D11ShaderResourceView* sub = SubOf(vs[i]);
			if (imgs[i].dmg == DMG_NONE || imgs[i].dmg == DMG_RAW)
				CHECK(SubLevelsMatch(sub, imgs[i].seed, 200, 128, 128, imgs[i].mips > 1 ? 8 : 1));
			else
				CHECK(!sub);   // only the damaged files fail
			Rel(sub);
		}
		CHECK(LogHas("ui art: size 200%: 13 textures switched in ") && LogHas(" 3 failed, decode "));
		CHECK(LogHas(mode ? " on 4 threads" : " ms inline"));
		lines[mode] = TexLines();
		CHECK(lines[mode].size() == 3);
		UiArt_Tick(g_dev, g_ctx, 0);
		for (size_t i = 0; i < ts.size(); ++i) { Rel(vs[i]); Rel(ts[i]); }
		g_ctx->Flush();
		CHECK(UiArt_ArtAliveForTest() == 0);
	}
	// the same failures (the order follows the snapshot, the registry's hash order of each run's own texture pointers, so the two
	// runs are compared as sets; the hook below checks that a threaded switch finishes its textures in snapshot order)
	std::sort(lines[0].begin(), lines[0].end());
	std::sort(lines[1].begin(), lines[1].end());
	CHECK(lines[0] == lines[1]);

	// Cabinet missing with 4 threads: the same clean failure, one line
	CHECK(Begin(root) == 1);
	UiArt_SetDecodeThreadsForTest(4);
	UiArt_SetCodecLoaderForTest(NoCabinet);
	{
		std::vector<ID3D11Texture2D*> ts;
		std::vector<ID3D11ShaderResourceView*> vs;
		for (const C1Img& m : imgs) { ts.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); vs.push_back(ViewOf(ts.back(), U)); }
		UiArt_Tick(g_dev, g_ctx, 200);
		// codec 0 (k 3) loads; DMG_TRUNC fails on its length before the codec; the other 14 are codec 1 without a decoder
		CHECK(UiArt_Counts().failed == 15 && Count(g_logText, "ui art: codec 1 needs Windows 8 or later; ") == 1);
		CHECK(LogHas("ui art: codec 1 needs Windows 8 or later; 14 textures without art"));
		ID3D11ShaderResourceView* sub = SubOf(vs[3]);
		CHECK(SubLevelsMatch(sub, imgs[3].seed, 200, 128, 128, 1));
		Rel(sub);
		CHECK(UiArt_DecodeStatsForTest().liveBytes == 0);
		UiArt_Tick(g_dev, g_ctx, 0);
		for (size_t i = 0; i < ts.size(); ++i) { Rel(vs[i]); Rel(ts[i]); }
	}

	// during a threaded load the game lets go of half the textures (on another thread); then the switch goes off: nothing is left
	for (int stop = 0; stop < 2; ++stop)
	{
		CHECK(Begin(root) == 1);
		UiArt_SetDecodeThreadsForTest(4);
		UiArt_CountArtForTest(true);
		g_hookTex.clear(); g_hookViews.clear();
		for (const C1Img& m : imgs) { g_hookTex.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); g_hookViews.push_back(ViewOf(g_hookTex.back(), U)); }
		g_hookAt = 4; g_hookStop = stop != 0; g_hookLive = 0; g_hookSeen.clear();
		UiArt_SetLoadHookForTest(LoadHook);
		UiArt_Tick(g_dev, g_ctx, 200);
		UiArt_SetLoadHookForTest(nullptr);
		CHECK(g_hookLive > 0);   // decode buffers were in use during the load
		// the textures were finished on the switch's thread in snapshot order: 0, 1, 2, ... (up to the stop at 4, or all 16)
		bool inOrder = g_hookSeen.size() == (stop ? 5u : 16u);
		for (size_t k = 0; k < g_hookSeen.size(); ++k) if (g_hookSeen[k] != k) inOrder = false;
		CHECK(inOrder);
		CHECK(UiArt_DecodeStatsForTest().liveBytes == 0);
		if (stop)
		{
			// the stop at texture 4 (out of video memory): the 4 before it loaded or failed, the rest stay original
			const char* key = "ui art: out of video memory switching to 200%: ";
			const size_t at = g_logText.find(key);
			unsigned got = 99, of = 0;
			CHECK(at != std::string::npos && sscanf_s(g_logText.c_str() + at + strlen(key), "%u of %u textures loaded", &got, &of) == 2);
			CHECK(of == 16 && got + (unsigned)UiArt_Counts().failed == 4 && UiArt_Counts().oom == 1);
			CHECK(LogHas(", stopped by out of video memory") && UiArt_ArtAliveForTest() == (LONG)got);
		}
		else
		{
			CHECK(UiArt_Counts().oom == 0 && UiArt_Counts().recorded == 8);
			for (size_t i = 1; i < imgs.size(); i += 2)
				if (imgs[i].dmg == DMG_NONE || imgs[i].dmg == DMG_RAW)
				{
					ID3D11ShaderResourceView* sub = SubOf(g_hookViews[i]);
					CHECK(SubLevelsMatch(sub, imgs[i].seed, 200, 128, 128, imgs[i].mips > 1 ? 8 : 1));
					Rel(sub);
				}
		}
		UiArt_SwitchOff(g_dev, g_ctx);
		for (size_t i = 0; i < g_hookTex.size(); ++i) { Rel(g_hookViews[i]); Rel(g_hookTex[i]); }
		g_hookTex.clear(); g_hookViews.clear();
		g_ctx->Flush();
		CHECK(UiArt_ArtAliveForTest() == 0 && UiArt_ViewCountForTest() == 0 && UiArt_DecodeStatsForTest().liveBytes == 0);
	}
	UiArt_CountArtForTest(false);
	UiArt_SetDecodeThreadsForTest(-1);
	UiArt_ResetForTest();
	printf("ui_art_test: threads: done\n");
}

// a decode thread's failures (fix round 1): a std::bad_alloc and another exception thrown on the worker, and a decode buffer that
// cannot be allocated, each fail only their texture with their own reason; no "out of video memory", no stop, no terminate
static int g_prepCalls;
static int PrepHook(size_t i)
{
	InterlockedIncrement((volatile LONG*)&g_prepCalls);
	if (i == 2) throw std::bad_alloc();
	if (i == 5) throw 7;
	return i == 7 ? 1 : 0;
}
static int g_loadCalls;
static bool CountLoadHook(size_t) { ++g_loadCalls; return false; }

static void TestWorkerFailures()
{
	const DXGI_FORMAT R = DXGI_FORMAT_R8G8B8A8_TYPELESS, U = DXGI_FORMAT_R8G8B8A8_UNORM;
	std::vector<C1Img> imgs;
	for (int k = 0; k < 12; ++k) imgs.push_back({ 90 + k, (k % 2) ? 7u : 1u, DMG_NONE });
	const std::wstring root = MakeRoot(L"worker failures");
	WriteStoreC(root, 200, imgs);
	for (int mode = 0; mode < 2; ++mode)   // 0: 4 decode threads, 1: on the switch's thread
	{
		CHECK(Begin(root) == 1);
		UiArt_SetDecodeThreadsForTest(mode ? 0 : 4);
		UiArt_CountArtForTest(true);
		g_prepCalls = 0;
		UiArt_SetPrepareHookForTest(PrepHook);
		std::vector<ID3D11Texture2D*> ts;
		std::vector<ID3D11ShaderResourceView*> vs;
		for (const C1Img& m : imgs) { ts.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); vs.push_back(ViewOf(ts.back(), U)); }
		UiArt_Tick(g_dev, g_ctx, 200);
		UiArt_SetPrepareHookForTest(nullptr);
		CHECK(g_prepCalls == 12 && UiArt_DecodeStatsForTest().threads == (mode ? 0u : 4u));
		CHECK(UiArt_Counts().failed == 3 && UiArt_Counts().oom == 0 && !LogHas("out of video memory") && !LogHas("stopped by"));
		CHECK(Count(g_logText, ": decode buffers: out of memory") == 2 && Count(g_logText, ": decode failed (exception)") == 1);
		CHECK(LogHas("ui art: size 200%: 9 textures switched in ") && LogHas(" 3 failed, decode "));
		CHECK(UiArt_DecodeStatsForTest().liveBytes == 0 && UiArt_ArtAliveForTest() == 9);
		int good = 0;
		for (size_t i = 0; i < imgs.size(); ++i)
		{
			ID3D11ShaderResourceView* sub = SubOf(vs[i]);
			if (sub && SubLevelsMatch(sub, imgs[i].seed, 200, 128, 128, imgs[i].mips > 1 ? 8 : 1)) ++good;
			Rel(sub);
		}
		CHECK(good == 9);
		UiArt_Tick(g_dev, g_ctx, 0);
		for (size_t i = 0; i < ts.size(); ++i) { Rel(vs[i]); Rel(ts[i]); }
		g_ctx->Flush();
		CHECK(UiArt_ArtAliveForTest() == 0);
	}

	// UiArt_ResetForTest puts every Task 24 hook back: the default threads, no load or prepare hook, no art counter
	UiArt_SetDecodeThreadsForTest(0);
	g_loadCalls = 0; g_prepCalls = 0;
	UiArt_SetLoadHookForTest(CountLoadHook);
	UiArt_SetPrepareHookForTest(PrepHook);
	UiArt_CountArtForTest(true);
	CHECK(Begin(root) == 1);   // UiArt_ResetForTest
	{
		std::vector<ID3D11Texture2D*> ts;
		std::vector<ID3D11ShaderResourceView*> vs;
		for (const C1Img& m : imgs) { ts.push_back(CreateArt(R, m.seed, 64, 64, m.mips)); vs.push_back(ViewOf(ts.back(), U)); }
		UiArt_Tick(g_dev, g_ctx, 200);
		CHECK(UiArt_DecodeStatsForTest().threads == UiArtPipe::DefaultWorkers());
		CHECK(g_loadCalls == 0 && g_prepCalls == 0 && UiArt_Counts().failed == 0 && UiArt_ArtAliveForTest() == 0);
		UiArt_Tick(g_dev, g_ctx, 0);
		for (size_t i = 0; i < ts.size(); ++i) { Rel(vs[i]); Rel(ts[i]); }
	}
	UiArt_ResetForTest();
	printf("ui_art_test: workerfail: done\n");
}

static void TestArtSwitch(const char* scratch)
{
	wchar_t w[MAX_PATH];
	MultiByteToWideChar(CP_ACP, 0, scratch, -1, w, MAX_PATH);
	g_scratch = w;
	CreateDirectoryW(g_scratch.c_str(), nullptr);
	TestPickPct();
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
	CHECK(SUCCEEDED(hr) && g_dev && g_ctx);
	if (!g_dev) return;
	TestRecordAndSubstitute();
	TestNotRecorded();
	TestReusedAddressNotSubstituted();
	TestViewOnlyDestroyed();
	TestBindHeldAcrossSwitch();
	TestBindArgs();
	TestWrittenDropped();
	TestRebindAtSwitch();
	TestShadowRebind();
	TestSwitchOff();
	TestOtherDevicePassesThrough();
	TestDamagedStore();
	TestSecondThread();
	TestLateCreation();
	TestEarly();
	TestEarlyCap();
	TestBlockCompressed();
	TestMipChain();
	TestAudit();
	TestMisses();
	TestMissesTwin();
	TestQueuedWrite();
	TestCodec1Switch();
	TestThreadedSwitch();
	TestWorkerFailures();
	UiArt_ResetForTest();
	UiArtEnv quiet;
	quiet.log = nullptr; quiet.ownFlag = nullptr; quiet.listMisses = false;
	UiArt_SetEnv(quiet);   // no crash without a log or an own flag
	Rel(g_ctx); Rel(g_dev);
	g_ctx = nullptr; g_dev = nullptr;
}

int main(int argc, char** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc < 2 || !argv[1][0] || argv[1][0] == '-') { printf("usage: ui_art_test.exe <scratch folder> [--expect-fail]\n"); return 2; }
	const bool expectFail = argc > 2 && !strcmp(argv[2], "--expect-fail");
	TestFormat();
	TestCodecPure();
	TestPipelinePure();
	TestArtSwitch(argv[1]);
	if (expectFail) CHECK(!"--expect-fail: this check must fail");
	if (g_fails) { printf("ui_art_test: %d of %d checks FAILED\n", g_fails, g_checks); return 1; }
	printf("ui_art_test: OK %d checks\n", g_checks);
	return 0;
}
