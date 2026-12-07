// test_uiart.cpp - unit tests of vp64uiart (arguments, texture loading, the output contract, the hash shared with the compositor,
// the constrained upscale, each size and its checks, the stores).
// Synthetic data only: nothing here is derived from the game. Built by uiart/CMakeLists.txt (x64 tree); run by ctest and under
// AddressSanitizer by uiart/test_asan.py.
//
//   test_uiart <scratch folder>      files are written only under it. Exit 0 when every check passes, 1 otherwise, 2 on usage.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "synth_install.h"
#include "../../shell/composite/ui_art_format.h"
#include "../../shell/composite/ui_art_codec.h"
#include "vp64_fonts.h"
#include "c5r/gamefs/gamefiles.h"
#include "../../deps/sqlite/sqlite3.h"
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <new>
#include <map>
#include <mutex>
#include <sstream>

using namespace Vp64UiArt;

// Heap accounting for TestUpscalePeakBytes: the global operator new and delete of this program count the bytes of the blocks
// allocated while g_heapTrack is set (single-threaded use only: tracking is switched on around one call).
namespace
{
bool g_heapTrack = false;
size_t g_heapNow = 0, g_heapPeak = 0;
const size_t kHeapHeader = 16;  // keeps 16-byte alignment; holds the size and whether it was counted
void* CountedAlloc(size_t n)
{
	size_t* p = static_cast<size_t*>(malloc(n + kHeapHeader));
	if (!p) throw std::bad_alloc();
	p[0] = n;
	p[1] = g_heapTrack ? 1 : 0;
	if (g_heapTrack)
	{
		g_heapNow += n;
		g_heapPeak = std::max(g_heapPeak, g_heapNow);
	}
	return reinterpret_cast<char*>(p) + kHeapHeader;
}
void CountedFree(void* q)
{
	if (!q) return;
	size_t* p = reinterpret_cast<size_t*>(static_cast<char*>(q) - kHeapHeader);
	if (p[1]) g_heapNow -= p[0];
	free(p);
}
}  // namespace
void* operator new(size_t n)
{
	return CountedAlloc(n);
}
void* operator new[](size_t n)
{
	return CountedAlloc(n);
}
void operator delete(void* q) noexcept
{
	CountedFree(q);
}
void operator delete[](void* q) noexcept
{
	CountedFree(q);
}
void operator delete(void* q, size_t) noexcept
{
	CountedFree(q);
}
void operator delete[](void* q, size_t) noexcept
{
	CountedFree(q);
}

namespace
{
int g_fail = 0, g_pass = 0;
std::wstring g_scratch;

void Check(bool ok, const char* name, int line)
{
	if (ok)
		++g_pass;
	else
	{
		++g_fail;
		printf("FAIL line %d: %s\n", line, name);
	}
}
#define CHECK(x) Check((x), #x, __LINE__)

bool Exists(const std::wstring& p)
{
	return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
bool ReadAll(const std::wstring& p, Bytes& out)
{
	FILE* f = _wfopen(p.c_str(), L"rb");
	if (!f) return false;
	out.clear();
	uint8_t buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
	fclose(f);
	return true;
}
std::string Utf8(const std::wstring& w)
{
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
	std::string s((size_t)(n > 0 ? n : 0), '\0');
	if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
	return s;
}

// ---- ParseCommandLine ----
struct Cli
{
	bool ok;
	std::string err;
	GenArgs a;
};
Cli Parse(std::initializer_list<const wchar_t*> args)
{
	std::vector<std::wstring> store(args.begin(), args.end());
	std::vector<wchar_t*> argv;
	std::wstring prog = L"vp64uiart.exe";
	argv.push_back(&prog[0]);
	for (size_t i = 0; i < store.size(); ++i) argv.push_back(&store[i][0]);
	Cli c;
	c.ok = ParseCommandLine((int)argv.size(), &argv[0], c.a, c.err);
	return c;
}

void TestCli()
{
	Cli c = Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150,200"});
	CHECK(c.ok && c.a.game == L"G" && c.a.out == L"O" && c.a.sizes.size() == 2 && c.a.sizes[0] == 150 && c.a.sizes[1] == 200);
	CHECK(c.a.threads == 0 && c.a.failAfterWrites == -1 && c.a.mods.empty() && c.a.db.empty() && c.a.logFile.empty());
	c = Parse({L"--sizes", L"125", L"--out", L"O", L"--game", L"G", L"--mods", L"M", L"--db", L"D.db", L"--threads", L"3", L"--log", L"L.txt"});
	CHECK(c.ok && c.a.mods == L"M" && c.a.db == L"D.db" && c.a.threads == 3 && c.a.logFile == L"L.txt" && c.a.sizes.size() == 1);
	c = Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"125,150,200,250,300", L"--threads", L"0"});
	CHECK(c.ok && c.a.sizes.size() == 5 && c.a.threads == 0);
	// each negative
	CHECK(!Parse({L"--game", L"G", L"--out", L"O"}).ok);                                      // no --sizes
	CHECK(!Parse({L"--out", L"O", L"--sizes", L"150"}).ok);                                   // no --game
	CHECK(!Parse({L"--game", L"G", L"--sizes", L"150"}).ok);                                  // no --out
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"175"}).ok);                  // not a size
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150,150"}).ok);              // a repeat
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150,"}).ok);                 // an empty entry
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L""}).ok);
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150", L"--threads", L"-1"}).ok);
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150", L"--threads", L"x"}).ok);
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150", L"--bogus", L"1"}).ok);  // unknown option
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150", L"extra"}).ok);          // extra argument
	CHECK(!Parse({L"--game", L"", L"--out", L"O", L"--sizes", L"150"}).ok);                   // empty folder names
	CHECK(!Parse({L"--game", L"G", L"--out", L"", L"--sizes", L"150"}).ok);
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"150", L"--game", L"H"}).ok);  // repeated option
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--sizes"}).ok);                           // no value
	c = Parse({L"--game", L"G", L"--out", L"O", L"--sizes", L"175"});
	CHECK(!c.err.empty());
}

// ---- LoadUiTexture ----
void TestLoadPlain()
{
	Bytes px;  // B,G,R,A of two rows of three pixels
	for (int i = 0; i < 24; ++i) px.push_back((uint8_t)(i * 7 + 1));
	Rgba img;
	std::string err;
	CHECK(LoadUiTexture(MakeDds(3, 2, 32, "", px), NULL, img, err));
	CHECK(img.w == 3 && img.h == 2 && img.px.size() == 24);
	bool same = img.px.size() == 24;
	for (int i = 0; same && i < 6; ++i)
	{
		same = img.px[(size_t)i * 4 + 0] == (float)px[(size_t)i * 4 + 2] && img.px[(size_t)i * 4 + 1] == (float)px[(size_t)i * 4 + 1] &&
		       img.px[(size_t)i * 4 + 2] == (float)px[(size_t)i * 4 + 0] && img.px[(size_t)i * 4 + 3] == (float)px[(size_t)i * 4 + 3];
	}
	CHECK(same);
	// an index passed with an untagged texture is ignored
	Bytes idx = MakeDds(1, 1, 8, "", Bytes(1, 0));
	CHECK(LoadUiTexture(MakeDds(3, 2, 32, "", px), &idx, img, err) && img.w == 3);
	// round trip through the writer and the upload order
	CHECK(LoadUiTexture(MakeDds(3, 2, 32, "", px), NULL, img, err));
	const Bytes up = UploadBytes(img);
	CHECK(up.size() == 24 && up[0] == px[2] && up[1] == px[1] && up[2] == px[0] && up[3] == px[3]);
	const Bytes dds = WriteUntaggedA8R8G8B8(img);
	CHECK(dds.size() == 128 + 24 && memcmp(&dds[0], "DDS ", 4) == 0 && Vp64Fonts::BlockTag(dds) == 0 && memcmp(&dds[128], &px[0], 24) == 0);
	Rgba again;
	CHECK(LoadUiTexture(dds, NULL, again, err) && again.w == 3 && again.h == 2 && again.px == img.px);
}

// A 4-tile-per-row-of-2 atlas: 4 x 4 px with 2 px tiles, tile t = 4 px of value (t + 1) * 10 + k in the blue channel, k = 0..3 (x + 2 y).
Bytes TiledAtlas(const std::string& tag)
{
	Bytes d(4 * 4 * 4, 0);
	for (int t = 0; t < 4; ++t)
		for (int j = 0; j < 2; ++j)
			for (int i = 0; i < 2; ++i)
			{
				const int x = (t % 2) * 2 + i, y = (t / 2) * 2 + j;
				d[(size_t)(y * 4 + x) * 4 + 0] = (uint8_t)((t + 1) * 10 + i + 2 * j);
				d[(size_t)(y * 4 + x) * 4 + 3] = 255;
			}
	return MakeDds(4, 4, 32, tag, d);
}
// the logical 4x4 image a 2 x 2 index {3,0 / 1,2} gives: blue of pixel (x, y)
int ExpectBlue(int x, int y)
{
	static const int idx[4] = {3, 0, 1, 2};
	const int t = idx[(y / 2) * 2 + x / 2];
	return (t + 1) * 10 + x % 2 + 2 * (y % 2);
}
bool CheckRebuilt(const Rgba& img)
{
	if (img.w != 4 || img.h != 4 || img.px.size() != 64) return false;
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x)
			if (img.px[(size_t)(y * 4 + x) * 4 + 2] != (float)ExpectBlue(x, y) || img.px[(size_t)(y * 4 + x) * 4 + 3] != 255.0f) return false;
	return true;
}
void TestLoadTiled()
{
	Rgba img;
	std::string err;
	Bytes idx16, idx8;
	const int order[4] = {3, 0, 1, 2};
	for (int i = 0; i < 4; ++i)
	{
		idx16.push_back((uint8_t)order[i]), idx16.push_back(0);
		idx8.push_back((uint8_t)order[i]);
	}
	const Bytes i16 = MakeDds(2, 2, 16, "", idx16), i8 = MakeDds(2, 2, 8, "", idx8);
	CHECK(LoadUiTexture(TiledAtlas("BC002"), &i16, img, err) && CheckRebuilt(img));
	CHECK(LoadUiTexture(TiledAtlas("BC002"), &i8, img, err) && CheckRebuilt(img));
	// a 16-bit entry above 255 (the high byte matters)
	Bytes big16 = idx16;
	big16[1] = 1;  // entry 0 = 259: outside the 4 tiles
	const Bytes ib = MakeDds(2, 2, 16, "", big16);
	CHECK(!LoadUiTexture(TiledAtlas("BC002"), &ib, img, err) && !err.empty());
	// negatives
	CHECK(!LoadUiTexture(TiledAtlas("BC002"), NULL, img, err) && err.find("index") != std::string::npos);  // tagged, no index
	Bytes i4 = MakeDds(2, 2, 32, "", Bytes(16, 0));
	CHECK(!LoadUiTexture(TiledAtlas("BC002"), &i4, img, err) && !err.empty());                              // a 32-bit index
	CHECK(LoadUiTexture(MakeDxt5(8, 8), NULL, img, err) && img.w == 8 && img.h == 8);  // block-compressed art is decoded
	CHECK(!LoadUiTexture(Bytes(10, 0), NULL, img, err) && !err.empty());
	Bytes bad = MakeDds(3, 2, 32, "", Bytes(24, 0));
	bad.resize(100);
	CHECK(!LoadUiTexture(bad, NULL, img, err));
	Bytes shortData = MakeDds(3, 2, 32, "", Bytes(20, 0));  // fewer bytes than the header announces
	CHECK(!LoadUiTexture(shortData, NULL, img, err));
	Bytes eightBit = MakeDds(3, 2, 8, "", Bytes(6, 0));
	CHECK(!LoadUiTexture(eightBit, NULL, img, err) && !err.empty());  // a lone 8-bit surface is not an interface texture
	CHECK(LoadUiTexture(MakeDds(3, 2, 32, "BC000", Bytes(24, 0)), &i8, img, err) && img.w == 3);  // tile size 0 is no tag: a plain texture
}

// A stray tag (Task 30): a tagged file whose index is one entry (1 x 1, tile 0) and whose atlas is larger than one tile is a plain
// image; the game draws the whole atlas, so the logical image (and the package's untagged copy) is the whole atlas, not its top-left
// n x n corner. A single-tile file whose atlas is exactly one tile is unchanged by this, and so is an index naming another tile.
void TestLoadStrayTag()
{
	Bytes px(8 * 5 * 4);
	for (size_t i = 0; i < px.size(); ++i) px[i] = (uint8_t)(i * 7 + 3);
	const Bytes plain = MakeDds(8, 5, 32, "", px);
	Rgba want, img;
	Original wantKey, key;
	std::string err;
	CHECK(LoadUiTexture(plain, NULL, want, err, &wantKey) && want.w == 8 && want.h == 5);
	const Bytes one8 = MakeDds(1, 1, 8, "", Bytes(1, 0)), one16 = MakeDds(1, 1, 16, "", Bytes(2, 0));
	const char* tags[3] = {"BC004", "BC003", "BC005"};  // tile smaller than the atlas both ways; 3 (8 = 2.67 tiles); 5 (wider, not taller)
	for (int t = 0; t < 3; ++t)
	{
		CHECK(LoadUiTexture(MakeDds(8, 5, 32, tags[t], px), &one8, img, err, &key) && img.w == 8 && img.h == 5 && img.px == want.px);
		CHECK(key.hash == wantKey.hash && key.format == 27 && key.mips == 1);
		CHECK(LoadUiTexture(MakeDds(8, 5, 32, tags[t], px), &one16, img, err, &key) && img.w == 8 && img.h == 5 && img.px == want.px);
	}
	// an atlas of exactly one tile with a 1 x 1 index: the tile, as before
	const Bytes px4(4 * 4 * 4, 9);
	CHECK(LoadUiTexture(MakeDds(4, 4, 32, "BC004", px4), &one8, img, err) && img.w == 4 && img.h == 4);
	// a 1 x 1 index naming a tile other than 0 is not a stray tag: rebuilt as a tile atlas (tile 1 of the 2-per-row 4 x 4 atlas)
	const Bytes idx1 = MakeDds(1, 1, 8, "", Bytes(1, 1));
	CHECK(LoadUiTexture(TiledAtlas("BC002"), &idx1, img, err) && img.w == 2 && img.h == 2 && img.px[2] == 20.0f);
}

void TestHashParity()
{
	const uint64_t kParityHash = 0xebbc7cf685f1e2f5ull;
	uint8_t vec[32];
	for (int i = 0; i < 32; ++i) vec[i] = (uint8_t)(i * 37 + 11);
	CHECK(UiArtFmt::HashRows(vec, 16, 3, 2) == kParityHash);
	vec[5] ^= 1;
	CHECK(UiArtFmt::HashRows(vec, 16, 3, 2) != kParityHash);
}

// ---- store format version 2 (ui_art_format.h): the original's format and mip count, every level in a file ----
static Bytes V2File(const UiArtFmt::IndexRecord& r, uint32_t levels, uint32_t format, uint32_t storedBytes, size_t payload)
{
	UiArtFmt::FileHeader f;
	memset(&f, 0, sizeof f);
	memcpy(f.magic, UiArtFmt::kFileMagic, 8);
	f.version = 2; f.outW = r.outW; f.outH = r.outH; f.format = format; f.levels = (uint16_t)levels; f.storedBytes = storedBytes;
	Bytes b(sizeof f + payload);
	memcpy(&b[0], &f, sizeof f);
	return b;
}
static Bytes V2Index(uint32_t pct, const std::vector<UiArtFmt::IndexRecord>& recs)
{
	UiArtFmt::IndexHeader h;
	memset(&h, 0, sizeof h);
	memcpy(h.magic, UiArtFmt::kIndexMagic, 8);
	h.version = 2; h.pct = pct; h.count = (uint32_t)recs.size();
	Bytes b(sizeof h + recs.size() * sizeof(UiArtFmt::IndexRecord));
	memcpy(&b[0], &h, sizeof h);
	if (!recs.empty()) memcpy(&b[sizeof h], &recs[0], recs.size() * sizeof(UiArtFmt::IndexRecord));
	return b;
}
static UiArtFmt::IndexRecord V2Rec(uint64_t hash, uint32_t w, uint32_t h, uint32_t format, uint32_t mips, int pct)
{
	UiArtFmt::IndexRecord r;
	memset(&r, 0, sizeof r);
	r.hash = hash; r.w = w; r.h = h; r.format = format; r.mips = (uint16_t)mips;
	r.outW = UiArtFmt::OutSize(w, pct); r.outH = UiArtFmt::OutSize(h, pct);
	return r;
}
static bool V2Parses(const Bytes& b)
{
	UiArtFmt::IndexHeader h;
	const UiArtFmt::IndexRecord* r = NULL;
	const char* why = NULL;
	return UiArtFmt::ParseIndex(b.data(), b.size(), &h, &r, &why);
}
static bool V2Throws(StoreWriter& sw, int pct, const UiArtFmt::IndexRecord& r, size_t bytes)
{
	try { sw.Add(pct, r, Bytes(bytes, 9)); }
	catch (const std::invalid_argument&) { return true; }
	return false;
}

void TestStoreFormat2()
{
	using namespace UiArtFmt;
	CHECK(sizeof(IndexRecord) == 32 && sizeof(FileHeader) == 32 && kVersion == 2);
	// HashBlocks, pinned from a Python standard library FNV over the same bytes (bytes i * 37 + 11 mod 256)
	uint8_t v[64];
	for (int i = 0; i < 64; ++i) v[i] = (uint8_t)(i * 37 + 11);
	CHECK(HashBlocks(v, 16, 8, 4, 8) == 0xabe96772d4e34c95ull);     // BC1, one block row of 2 blocks
	CHECK(HashBlocks(v, 32, 8, 4, 16) == 0x98005e0e1048b9c5ull);    // BC3
	CHECK(HashBlocks(v, 32, 5, 4, 16) == 0x98005e0e1048b9c5ull);    // 5 wide is still 2 blocks
	CHECK(HashBlocks(v, 24, 8, 5, 8) == 0x036aa717866c1f85ull);     // 2 block rows, 8 bytes of padding per row ignored
	CHECK(HashBlocks(v, 16, 8, 4, 8) != HashBlocks(v, 16, 8, 4, 16));
	CHECK(HashBlocks(v, 16, 0, 0, 8) == 0xcbf29ce484222325ull);     // empty = the offset basis
	CHECK(IsArtFormat(27) && IsArtFormat(70) && IsArtFormat(73) && IsArtFormat(76));
	CHECK(!IsArtFormat(0) && !IsArtFormat(28) && !IsArtFormat(71) && !IsArtFormat(74) && !IsArtFormat(77));
	CHECK(ChainLevels(1, 1) == 1 && ChainLevels(2, 1) == 2 && ChainLevels(45, 45) == 6 && ChainLevels(64, 3) == 7 && ChainLevels(0, 0) == 0);
	CHECK(LevelBytes(5, 3, 0) == 60 && LevelBytes(5, 3, 1) == 2 * 1 * 4 && LevelBytes(5, 3, 2) == 4 && LevelBytes(5, 3, 3) == 4 && LevelBytes(5, 3, 40) == 4);
	CHECK(LevelBytes(0x10000, 0x10000, 0) == 0x10000ull * 0x10000ull * 4);   // no 32-bit wrap

	const int pct = 200;
	// ParseIndex: a 1-mip RGBA record, a BC3 record and a mipped one (the sort order is (hash, w, h, format))
	const IndexRecord rgba = V2Rec(1, 16, 16, 27, 1, pct), bc3 = V2Rec(2, 16, 16, 76, 1, pct), mipped = V2Rec(3, 16, 16, 70, 5, pct);
	CHECK(V2Parses(V2Index(pct, { rgba, bc3, mipped })));
	CHECK(V2Parses(V2Index(pct, { V2Rec(4, 16, 16, 73, 5, pct) })));
	// negatives: format, mips
	CHECK(!V2Parses(V2Index(pct, { V2Rec(1, 16, 16, 28, 1, pct) })));
	CHECK(!V2Parses(V2Index(pct, { V2Rec(1, 16, 16, 0, 1, pct) })));
	CHECK(!V2Parses(V2Index(pct, { V2Rec(1, 16, 16, 27, 0, pct) })));
	CHECK(!V2Parses(V2Index(pct, { V2Rec(1, 16, 16, 27, 6, pct) })));   // the chain of 16 x 16 has 5 levels
	CHECK(V2Parses(V2Index(pct, { V2Rec(1, 16, 16, 27, 5, pct) })));
	CHECK(!V2Parses(V2Index(pct, { V2Rec(1, 64, 3, 27, 8, pct) })));    // the chain follows the larger side: 7
	CHECK(V2Parses(V2Index(pct, { V2Rec(1, 64, 3, 27, 7, pct) })));
	{
		Bytes old = V2Index(pct, { rgba });
		old[8] = 1;   // a version 1 index is refused
		CHECK(!V2Parses(old));
	}

	// ParseFileHeader: one level, and the whole chain when the original is mipped
	const char* why = NULL;
	FileHeader fh;
	const size_t one = (size_t)LevelBytes(rgba.outW, rgba.outH, 0);
	size_t chain = 0;
	for (uint32_t l = 0; l < ChainLevels(mipped.outW, mipped.outH); ++l) chain += (size_t)LevelBytes(mipped.outW, mipped.outH, l);
	CHECK(chain == (32 * 32 + 16 * 16 + 8 * 8 + 4 * 4 + 2 * 2 + 1) * 4);
	Bytes f1 = V2File(rgba, 1, 27, (uint32_t)one, one);
	CHECK(ParseFileHeader(f1.data(), f1.size(), rgba, &fh, &why) && fh.levels == 1 && fh.storedBytes == one);
	Bytes f3 = V2File(bc3, 1, 27, (uint32_t)one, one);   // a BC3 original is stored as 32-bit art
	CHECK(ParseFileHeader(f3.data(), f3.size(), bc3, &fh, &why));
	Bytes fm = V2File(mipped, 6, 27, (uint32_t)chain, chain);
	CHECK(ParseFileHeader(fm.data(), fm.size(), mipped, &fh, &why) && fh.levels == 6);
	// negatives: the level count against the record, the stored bytes against the levels, a short payload, a bad format
	Bytes bad = V2File(mipped, 1, 27, (uint32_t)one, one);   // level 0 only, for a mipped record
	CHECK(!ParseFileHeader(bad.data(), bad.size(), mipped, &fh, &why));
	bad = V2File(rgba, 6, 27, (uint32_t)chain, chain);               // a chain, for a 1-mip record
	CHECK(!ParseFileHeader(bad.data(), bad.size(), rgba, &fh, &why));
	bad = V2File(mipped, 5, 27, (uint32_t)chain, chain);             // the wrong number of levels
	CHECK(!ParseFileHeader(bad.data(), bad.size(), mipped, &fh, &why));
	bad = V2File(mipped, 6, 27, (uint32_t)chain, chain - 4);         // a short payload
	CHECK(!ParseFileHeader(bad.data(), bad.size(), mipped, &fh, &why));
	bad = V2File(mipped, 6, 27, (uint32_t)chain - 4, chain);         // stored bytes short of the sum
	CHECK(!ParseFileHeader(bad.data(), bad.size(), mipped, &fh, &why));
	bad = V2File(rgba, 1, 76, (uint32_t)one, one);                   // the substitute is never block compressed
	CHECK(!ParseFileHeader(bad.data(), bad.size(), rgba, &fh, &why));
	bad = V2File(rgba, 1, 27, (uint32_t)one, one); bad[8] = 1;       // version 1
	CHECK(!ParseFileHeader(bad.data(), bad.size(), rgba, &fh, &why));

	// StoreWriter: version 2 files and index; a mipped 32-bit record carries the chain
	const std::wstring base = g_scratch + L"\\format2";
	CHECK(MakeDirs(base));
	{
		OutputWriter w(base + L"\\out", -1);
		StoreWriter sw(w, { pct }, 0);  // codec 0: the raw files as every store before Task 22 (still written and read)
		const IndexRecord plain = V2Rec(1, 16, 16, 27, 1, pct), mp = V2Rec(2, 16, 16, 27, 5, pct);
		sw.Add(pct, plain, Bytes(one, 1));
		sw.Add(pct, mp, Bytes(chain, 2));
		// negatives: a record the writer cannot store, or bytes that disagree with it
		sw.Add(pct, V2Rec(4, 16, 16, 76, 1, pct), Bytes(one, 3));         // a BC3 original, stored as 32-bit art
		sw.Add(pct, V2Rec(5, 16, 16, 76, 5, pct), Bytes(chain, 5));     // a mipped BC3 original: the chain, as for 32-bit art
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 76, 5, pct), one));    // level 0 only for a mipped BC record
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 28, 1, pct), one));    // not an original's format
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 71, 1, pct), one));
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 27, 0, pct), one));
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 27, 6, pct), chain));
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 27, 5, pct), one));    // level 0 only for a mipped record
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 27, 1, pct), chain));  // a chain for a 1-mip record
		CHECK(V2Throws(sw, pct, V2Rec(3, 16, 16, 27, 1, pct), one - 4));
		sw.Finish();
		w.Commit();
	}
	Bytes idx, fa, fb;
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\index.bin", idx) && idx.size() == 32 + 4 * 32 && idx[8] == 2);
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\0000000000000001_16x16.uia", fa) && fa.size() == 32 + one && fa[8] == 2);
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\0000000000000002_16x16.uia", fb) && fb.size() == 32 + chain);
	const IndexRecord* recs = NULL;
	IndexHeader ih;
	CHECK(ParseIndex(idx.data(), idx.size(), &ih, &recs, &why) && ih.count == 4 && recs[0].mips == 1 && recs[1].mips == 5 && recs[0].format == 27 &&
	      recs[2].format == 76 && recs[2].mips == 1 && recs[3].format == 76 && recs[3].mips == 5);
	Bytes fc;
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\0000000000000005_16x16.uia", fc) && fc.size() == 32 + chain &&
	      ParseFileHeader(fc.data(), fc.size(), recs[3], &fh, &why) && fh.levels == 6 && fh.format == 27);
	CHECK(ParseFileHeader(fa.data(), fa.size(), recs[0], &fh, &why) && fh.levels == 1);
	CHECK(ParseFileHeader(fb.data(), fb.size(), recs[1], &fh, &why) && fh.levels == 6);
}

// ---- RunGenerator ----
struct Gen
{
	int rc;
	std::string log;
};
Gen Run(const std::wstring& game, const std::wstring& out, std::initializer_list<int> sizes, int failAfter = -1, int threads = 1)
{
	GenArgs a;
	a.game = game;
	a.out = out;
	a.sizes.assign(sizes.begin(), sizes.end());
	a.threads = threads;
	a.failAfterWrites = failAfter;
	Gen g;
	g.rc = RunGenerator(a, g.log);
	return g;
}

void TestGeneratorWritesStores()
{
	const std::wstring base = g_scratch + L"\\gen r\u00fcn with spaces";
	const SynthInstall si = MakeSynthInstall(base + L"\\Civ V \u00fcber game");
	CHECK(si.ok);
	const std::wstring out = base + L"\\out \u00fc folder";
	const Gen g = Run(si.root, out, {150, 200});
	CHECK(g.rc == kExitOk);
	CHECK(!Exists(out + L".partial"));
	std::map<std::string, std::string> listed;
	Bytes ft;
	CHECK(ReadAll(out + L"\\files.txt", ft));
	std::istringstream in(std::string(ft.begin(), ft.end()));
	std::string line, prev;
	bool sorted = true;
	while (std::getline(in, line))
	{
		const size_t tab = line.find('\t');
		if (tab == std::string::npos) continue;
		const std::string rel = line.substr(0, tab);
		if (rel < prev) sorted = false;
		prev = rel;
		listed[rel] = line.substr(tab + 1);
	}
	CHECK(sorted && listed.size() > 2 && listed.count("ui-art/150/index.bin") == 1 && listed.count("ui-art/200/index.bin") == 1);
	size_t records = 0;
	const int pcts[2] = {150, 200};
	for (int k = 0; k < 2; ++k)
	{
		Bytes idx;
		CHECK(ReadAll(out + L"\\ui-art\\" + std::to_wstring(pcts[k]) + L"\\index.bin", idx));
		UiArtFmt::IndexHeader h;
		const UiArtFmt::IndexRecord* recs = NULL;
		const char* why = NULL;
		CHECK(UiArtFmt::ParseIndex(idx.data(), idx.size(), &h, &recs, &why) && h.count > 0 && (int)h.pct == pcts[k]);
		records += h.count;
		const std::string key = "ui-art/" + std::to_string(pcts[k]) + "/index.bin";
		CHECK(listed[key] == Vp64Fonts::Sha256Hex(idx.data(), idx.size()));
	}
	CHECK(listed.size() == 2 + records + 3);  // the two index.bin files, the images, and the package: two copies and its .Civ5Pkg
	CHECK(g.log.find("error") == std::string::npos);
	// --threads does not change the output
	const std::wstring out2 = base + L"\\out two";
	CHECK(Run(si.root, out2, {150, 200}, -1, 4).rc == kExitOk);
	Bytes ft2;
	CHECK(ReadAll(out2 + L"\\files.txt", ft2) && ft2 == ft);
	// a size that is listed once gives one store
	const std::wstring out3 = base + L"\\out three";
	CHECK(Run(si.root, out3, {125}).rc == kExitOk && Exists(out3 + L"\\ui-art\\125\\index.bin") && !Exists(out3 + L"\\ui-art\\150"));
}

void TestGeneratorFailures()
{
	const std::wstring base = g_scratch + L"\\genfail \u00fc";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a missing game folder
	const std::wstring o1 = base + L"\\out missing";
	CHECK(Run(base + L"\\no such game", o1, {150}).rc == kExitMissing && !Exists(o1) && !Exists(o1 + L".partial"));
	// a folder that is no install
	CHECK(MakeDirs(base + L"\\empty"));
	CHECK(Run(base + L"\\empty", o1, {150}).rc == kExitMissing && !Exists(o1) && !Exists(o1 + L".partial"));
	// the write seam
	const int fails[] = {0, 1, 2};
	for (int i = 0; i < 3; ++i)
	{
		const std::wstring o = base + L"\\out seam " + std::to_wstring(fails[i]);
		const Gen g = Run(si.root, o, {150, 200}, fails[i]);
		CHECK(g.rc == kExitOutput && !Exists(o) && !Exists(o + L".partial") && g.log.find("error:") != std::string::npos);
	}
	// an existing <out> is not touched
	const std::wstring o2 = base + L"\\out existing";
	CHECK(MakeDirs(o2) && WriteFileBytes(o2 + L"\\keep.txt", Bytes(3, 'k')));
	CHECK(Run(si.root, o2, {150}).rc == kExitOutput);
	Bytes keep;
	CHECK(ReadAll(o2 + L"\\keep.txt", keep) && keep.size() == 3 && !Exists(o2 + L".partial") && !Exists(o2 + L"\\files.txt"));
	// a leftover <out>.partial is not touched either
	const std::wstring o3 = base + L"\\out leftover";
	CHECK(MakeDirs(o3 + L".partial") && WriteFileBytes(o3 + L".partial\\old.txt", Bytes(2, 'o')));
	CHECK(Run(si.root, o3, {150}).rc == kExitOutput && Exists(o3 + L".partial\\old.txt") && !Exists(o3));
	// the parent of <out> does not exist
	const std::wstring o4 = base + L"\\no parent\\sub";
	CHECK(Run(si.root, o4, {150}).rc == kExitOutput && !Exists(o4) && !Exists(o4 + L".partial") && !Exists(base + L"\\no parent"));
}

void TestOutputWriter()
{
	const std::wstring base = g_scratch + L"\\writer";
	CHECK(MakeDirs(base));
	{
		OutputWriter w(base + L"\\a", -1);
		w.File("x/y.bin", Bytes(3, 7));
		w.File("z.txt", Bytes(), false);
		CHECK(Exists(base + L"\\a.partial\\x\\y.bin"));
		w.Commit();
	}
	CHECK(Exists(base + L"\\a\\x\\y.bin") && Exists(base + L"\\a\\files.txt") && !Exists(base + L"\\a.partial"));
	Bytes ft;
	CHECK(ReadAll(base + L"\\a\\files.txt", ft) && std::string(ft.begin(), ft.end()).substr(0, 8) == "x/y.bin\t");
	// not committed: removed
	{
		OutputWriter w(base + L"\\b", -1);
		w.File("q.bin", Bytes(1, 1));
	}
	CHECK(!Exists(base + L"\\b") && !Exists(base + L"\\b.partial"));
	// bad relative names are refused
	{
		OutputWriter w(base + L"\\c", -1);
		bool threw = false;
		try { w.File("../evil.bin", Bytes(1, 1)); } catch (const OutputError&) { threw = true; }
		CHECK(threw);
		threw = false;
		try { w.File("C:\\evil.bin", Bytes(1, 1)); } catch (const OutputError&) { threw = true; }
		CHECK(threw);
		threw = false;
		try { w.File("", Bytes(1, 1)); } catch (const OutputError&) { threw = true; }
		CHECK(threw);
	}
	CHECK(!Exists(base + L"\\c.partial") && !Exists(base + L"\\evil.bin"));
	// a second writer on an existing <out>
	bool threw = false;
	try { OutputWriter w(base + L"\\a", -1); } catch (const OutputError&) { threw = true; }
	CHECK(threw && Exists(base + L"\\a\\files.txt"));
}

// A mod's texture is a candidate only when something names it (spec 5.8 fix 4): <mods>/Names Mod/UI/Names.lua naming each of names
// (a space-separated list), replacing an earlier list. In a UI folder: only interface Lua names textures (Task 20).
bool NameInLua(const SynthInstall& si, const std::string& names)
{
	std::string list = names;  // each name its own string: a run of name characters gives only its last .dds name
	for (size_t i = 0; i < list.size(); ++i)
		if (list[i] == ' ') list.replace(i, 1, "', '"), i += 3;
	const std::string lua = "local names = { '" + list + "' }\n";
	return MakeDirs(si.mods + L"\\Names Mod\\UI") && WriteFileBytes(si.mods + L"\\Names Mod\\UI\\Names.lua", Bytes(lua.begin(), lua.end()));
}

// ---- Enumerate ----
struct Disc
{
	c5r::gamefs::GameFiles fs;
	std::vector<std::wstring> roots;
	bool ok = false;
};
void OpenDisc(Disc& d, const SynthInstall& si)
{
	d.roots = ModRoots(si.mods);
	std::string err;
	d.ok = OpenDiscovery(d.fs, si.root, d.roots, err);
	if (!d.ok) printf("OpenDiscovery: %s\n", err.c_str());
}
const Candidate* FindTodo(const Enumeration& e, const std::string& name, size_t k = 0)
{
	for (size_t i = 0; i < e.todo.size(); ++i)
		if (e.todo[i].name == name && k-- == 0) return &e.todo[i];
	return NULL;
}
std::string ReasonOf(const Enumeration& e, const std::string& name)
{
	for (size_t i = 0; i < e.excluded.size(); ++i)
		if (e.excluded[i].name == name) return e.excluded[i].reason;
	return "(not excluded)";
}
std::vector<std::string> TodoNames(const Enumeration& e)
{
	std::vector<std::string> v;
	for (size_t i = 0; i < e.todo.size(); ++i) v.push_back(e.todo[i].name);
	return v;
}

void TestEnumerateSyntheticInstall()
{
	const SynthInstall si = MakeSynthInstall(g_scratch + L"\\enum ü\\install");
	CHECK(si.ok);
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok && d.roots.size() == 1);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	CHECK(t.source == "xml" && t.atlases.size() == 2 && t.fontFiles.size() == 1 && t.fontFiles[0] == "SynthIcons");
	CHECK(t.atlases.size() == 2 && t.atlases[0].atlas == "SYNTH_ATLAS" && t.atlases[0].iconSize == 64 && t.atlases[0].file == "synthatlas64.dds" &&
	      t.atlases[0].perRow == 2 && t.atlases[0].perCol == 1 && t.atlases[1].iconSize == 128);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const char* want[] = {"dxt1.dds", "modtex.dds",   "plain_a.dds",  "plain_b.dds", "shared_fe.dds", "synthatlas128.dds",
	                      "synthatlas64.dds", "synthicons.dds", "tagged16.dds", "tagged8.dds", "xp2tex.dds"};
	const std::vector<std::string> names = TodoNames(e);
	CHECK(names == std::vector<std::string>(want, want + sizeof want / sizeof want[0]));
	CHECK(ReasonOf(e, "fe_only.dds") == "front end only");
	CHECK(ReasonOf(e, "loading_x.dds") == "loading screen");
	CHECK(ReasonOf(e, "dom_test.dds") == "loading screen");
	CHECK(ReasonOf(e, "synthfont14.dds") == "font");
	CHECK(ReasonOf(e, "a8.dds") == "8-bit");
	CHECK(ReasonOf(e, "onepx.dds") == "1x1");
	CHECK(ReasonOf(e, "r5g6b5.dds") == "format R5G6B5");
	CHECK(e.excluded.size() == 7);
	CHECK(e.seen == 18 && e.seen == e.todo.size() + e.excluded.size());
	// not candidates: index textures, a pack that is no UI pack, a name with no file, an atlas only the database knows
	CHECK(ReasonOf(e, "unlisted.dds") == "(not excluded)" && !FindTodo(e, "unlisted.dds"));
	CHECK(!FindTodo(e, "tagged16-index.dds") && !FindTodo(e, "tagged8-index.dds") && ReasonOf(e, "tagged8-index.dds") == "(not excluded)");
	CHECK(!FindTodo(e, "sqlonly.dds") && !FindTodo(e, "commented.dds"));
	// tags, cells, the larger copy, origins
	const Candidate* a64 = FindTodo(e, "synthatlas64.dds");
	const Candidate* a128 = FindTodo(e, "synthatlas128.dds");
	CHECK(a64 && a64->larger == "synthatlas128.dds" && a64->largerSize == 128 && a64->cells.size() == 2);
	CHECK(a64 && a64->cells.size() == 2 && a64->cells[0].x == 0 && a64->cells[1].x == 64 && a64->cells[1].y == 0 && a64->cells[1].w == 64 &&
	      a64->cells[1].h == 64);
	CHECK(a128 && a128->larger.empty() && a128->largerSize == 0 && a128->cells.size() == 2 && a128->cells[1].x == 128);
	const Candidate* ic = FindTodo(e, "synthicons.dds");
	CHECK(ic && ic->cells.size() == 3);
	CHECK(ic && ic->cells.size() == 3 && ic->cells[0].x == 0 && ic->cells[1].x == 8 && ic->cells[2].x == 16 && ic->cells[2].w == 8 &&
	      ic->cells[2].h == 8 && ic->cells[2].y == 0);
	const Candidate* t16 = FindTodo(e, "tagged16.dds");
	const Candidate* t8 = FindTodo(e, "tagged8.dds");
	const Candidate* pa = FindTodo(e, "plain_a.dds");
	CHECK(t16 && t16->tagged && t8 && t8->tagged && pa && !pa->tagged && pa->cells.empty() && pa->larger.empty());
	CHECK(pa && pa->origin == "Resource/DX9/UITextures.fpk:plain_a.dds" && pa->candIndex == 0);
	const Candidate* x2 = FindTodo(e, "xp2tex.dds");
	CHECK(x2 && x2->origin.find("Expansion2UITextures.fpk") != std::string::npos);
	const Candidate* mt = FindTodo(e, "modtex.dds");
	CHECK(mt && mt->origin.find("Synth Mod/Art/modtex.dds") != std::string::npos);
}

void TestShadowedCandidatesBothGenerated()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\shadow\\install");
	CHECK(si.ok);
	CHECK(MakeDirs(si.mods + L"\\Other Mod\\Art") && WriteFileBytes(si.mods + L"\\Other Mod\\Art\\Plain_A.dds", PlainDds(3, 2, 40)));
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok && d.roots.size() == 2);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* c0 = FindTodo(e, "plain_a.dds", 0);
	const Candidate* c1 = FindTodo(e, "plain_a.dds", 1);
	CHECK(c0 && c1 && !FindTodo(e, "plain_a.dds", 2));
	CHECK(c0 && c1 && c0->origin != c1->origin && c0->candIndex != c1->candIndex);
	CHECK(c0 && c1 && (c0->origin.find("Other Mod/Art/Plain_A.dds") != std::string::npos ||
	                   c1->origin.find("Other Mod/Art/Plain_A.dds") != std::string::npos));
	CHECK(c0 && c1 && (c0->origin == "Resource/DX9/UITextures.fpk:plain_a.dds" || c1->origin == "Resource/DX9/UITextures.fpk:plain_a.dds"));
	// the two candidates' bytes differ
	std::vector<uint8_t> b0, b1;
	CHECK(c0 && c1 && d.fs.readCandidate("plain_a.dds", c0->candIndex, b0).ok() && d.fs.readCandidate("plain_a.dds", c1->candIndex, b1).ok() &&
	      b0 != b1);
	CHECK(e.seen == 19 && e.seen == e.todo.size() + e.excluded.size());
}

// Spec 5.8 fix 4: a mod folder's .dds that no XML, Lua, SQL or table names (a 3D model's texture) is not seen at all.
void TestModelTextureNotCandidate()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\model tex\\install");
	CHECK(si.ok);
	CHECK(MakeDirs(si.mods + L"\\Inactive Mod\\Art\\Deep") && WriteFileBytes(si.mods + L"\\Inactive Mod\\Art\\Deep\\Orphan.dds", PlainDds(4, 2, 41)));
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok && d.roots.size() == 2);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	ReadAtlasSqlText(d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	CHECK(!FindTodo(e, "orphan.dds") && ReasonOf(e, "orphan.dds") == "(not excluded)");
	CHECK(e.seen == 18 && e.seen == e.todo.size() + e.excluded.size());
	// the mod's files that something names are still seen (modtex.dds and SynthFont14.dds through the mod's Lua)
	const Candidate* mt = FindTodo(e, "modtex.dds");
	CHECK(mt && mt->origin.find("Synth Mod/Art/modtex.dds") != std::string::npos);
	CHECK(ReasonOf(e, "synthfont14.dds") == "font");
	// the same file named by a Lua file of its (inactive) mod is a candidate
	const std::string panel = "t:SetTexture('Orphan.dds')\n";
	CHECK(MakeDirs(si.mods + L"\\Inactive Mod\\UI") &&
	      WriteFileBytes(si.mods + L"\\Inactive Mod\\UI\\Panel.lua", Bytes(panel.begin(), panel.end())));
	Disc d2;
	OpenDisc(d2, si);
	const Enumeration e2 = Enumerate(d2.fs, d2.roots, t);
	const Candidate* o = FindTodo(e2, "orphan.dds");
	CHECK(o && o->origin.find("Inactive Mod/Art/Deep/Orphan.dds") != std::string::npos && o->cells.empty() && e2.seen == 19);
	// without the mods folder no mod file is a candidate
	Disc bare;
	std::string err;
	CHECK(OpenDiscovery(bare.fs, si.root, std::vector<std::wstring>(), err));
	const Enumeration e3 = Enumerate(bare.fs, std::vector<std::wstring>(), t);
	CHECK(!FindTodo(e3, "orphan.dds") && !FindTodo(e3, "modtex.dds") && ReasonOf(e3, "synthfont14.dds") == "(not excluded)");
	CHECK(ModRoots(L"").empty() && ModRoots(g_scratch + L"\\no such mods").empty());
}

bool Exec(sqlite3* db, const char* sql)
{
	return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK;
}
bool MakeDb(const std::wstring& path, bool withFonts)
{
	sqlite3* db = NULL;
	if (sqlite3_open_v2(Utf8(path).c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK)
	{
		sqlite3_close(db);
		return false;
	}
	bool ok = Exec(db, "CREATE TABLE IconTextureAtlases (Atlas text, IconSize integer, Filename text, IconsPerRow integer, IconsPerColumn integer)") &&
	          Exec(db, "INSERT INTO IconTextureAtlases VALUES ('SYNTH_ATLAS', 64, 'synthatlas64.dds', 2, 1), "
	                   "('SYNTH_ATLAS', 128, 'synthatlas128.dds', 2, 1), ('SQL_ONLY_ATLAS', 4, 'SqlOnly.dds', 2, 2)");
	if (withFonts)
		ok = ok && Exec(db, "CREATE TABLE IconFontTextures (IconFontTexture text, IconFontTextureFile text)") &&
		     Exec(db, "INSERT INTO IconFontTextures VALUES ('ICON_FONT_TEXTURE_SYNTH', 'SynthIcons')");
	return sqlite3_close(db) == SQLITE_OK && ok;
}

void TestAtlasDbAndFallback()
{
	const std::wstring base = g_scratch + L"\\atlasdb ü";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	const std::wstring dbPath = base + L"\\Civ5DebugDatabase ü.db";
	CHECK(MakeDb(dbPath, true));
	AtlasTables t;
	std::string err;
	CHECK(ReadAtlasDb(dbPath, t, err) && t.source == "db" && t.atlases.size() == 3 && t.fontFiles.size() == 1 && t.fontFiles[0] == "SynthIcons");
	CHECK(t.atlases.size() == 3 && t.atlases[2].atlas == "SQL_ONLY_ATLAS" && t.atlases[2].file == "SqlOnly.dds" && t.atlases[2].iconSize == 4 &&
	      t.atlases[2].perRow == 2 && t.atlases[2].perCol == 2);
	Disc d;
	OpenDisc(d, si);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* sq = FindTodo(e, "sqlonly.dds");
	CHECK(sq && sq->cells.size() == 4 && sq->cells[3].x == 4 && sq->cells[3].y == 4 && sq->larger.empty());
	CHECK(e.seen == 19 && e.seen == e.todo.size() + e.excluded.size());
	AtlasTables x;
	ReadAtlasXml(d.fs, d.roots, x);
	CHECK(!FindTodo(Enumerate(d.fs, d.roots, x), "sqlonly.dds"));
	// negatives: no file, not a database, a database without the tables
	AtlasTables n;
	CHECK(!ReadAtlasDb(base + L"\\missing.db", n, err) && !err.empty());
	CHECK(WriteFileBytes(base + L"\\junk.db", Bytes(2048, 'j')));
	CHECK(!ReadAtlasDb(base + L"\\junk.db", n, err) && !err.empty());
	const std::wstring noFonts = base + L"\\nofonts.db";
	CHECK(MakeDb(noFonts, false));
	CHECK(!ReadAtlasDb(noFonts, n, err) && err.find("IconFontTextures") != std::string::npos);

	// the run: with the database, then with --db missing (the XML fallback, said so)
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.db = dbPath;
	a.sizes.push_back(150);
	a.threads = 1;
	a.out = base + L"\\out db";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("atlas tables: from the database") != std::string::npos && log.find("from XML") == std::string::npos);
	CHECK(log.find("candidates: 19 seen, 12 to make, 7 excluded") != std::string::npos);
	a.db = base + L"\\no such.db";
	a.out = base + L"\\out xml";
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("atlas tables: from XML (no database)") != std::string::npos);
	CHECK(log.find("candidates: 18 seen, 11 to make, 7 excluded") != std::string::npos);
	CHECK(log.find("excluded, loading screen: 2") != std::string::npos && log.find("excluded, format R5G6B5: 1") != std::string::npos);
	a.db.clear();
	a.out = base + L"\\out nodb";
	CHECK(RunGenerator(a, log) == kExitOk && log.find("atlas tables: from XML (no database)") != std::string::npos);
	// a database that cannot be read is malformed input
	a.db = base + L"\\junk.db";
	a.out = base + L"\\out junk";
	CHECK(RunGenerator(a, log) == kExitBadInput && !Exists(a.out) && !Exists(a.out + L".partial") && log.find("error:") != std::string::npos);
	// a mods folder that does not exist
	a.db.clear();
	a.mods = base + L"\\no mods";
	a.out = base + L"\\out nomods";
	CHECK(RunGenerator(a, log) == kExitMissing && !Exists(a.out));
}

void TestCoverageFails()
{
	const std::wstring base = g_scratch + L"\\coverage";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes.push_back(150);
	a.threads = 1;
	a.out = base + L"\\out";
	a.dropCandidateForTest = 1;
	std::string log;
	CHECK(RunGenerator(a, log) == kExitBadInput);
	CHECK(log.find("coverage: 1 candidates unaccounted") != std::string::npos);
	CHECK(!Exists(a.out) && !Exists(a.out + L".partial"));
	a.dropCandidateForTest = 0;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("unaccounted") == std::string::npos);
}

// ---- spec 5.8 fix 4: atlas rows from every mod's SQL, map art, the per-texture report ----
bool WriteTextFile(const std::wstring& path, const std::string& s)
{
	return WriteFileBytes(path, Bytes(s.begin(), s.end()));
}
const AtlasInfo* FindAtlas(const AtlasTables& t, const std::string& atlas, int size)
{
	for (size_t i = 0; i < t.atlases.size(); ++i)
		if (t.atlases[i].atlas == atlas && t.atlases[i].iconSize == size) return &t.atlases[i];
	return NULL;
}

// An atlas that only an inactive mod's .sql adds: the column-list and the positional forms, several rows per statement, quotes
// and comments.
void TestInactiveModSqlAtlas()
{
	const std::wstring base = g_scratch + L"\\sql atlas \u00fc";
	SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Inactive SQL Mod";
	CHECK(MakeDirs(mod + L"\\Art") && MakeDirs(mod + L"\\Core\\Deep"));
	CHECK(WriteFileBytes(mod + L"\\Art\\InactAtlas4.dds", PlainDds(8, 8, 50)) && WriteFileBytes(mod + L"\\Art\\InactAtlas8.dds", PlainDds(16, 16, 51)));
	const std::string sql =
	    "\xEF\xBB\xBF-- INSERT INTO IconTextureAtlases VALUES ('COMMENTED_SQL', 4, 'commented_sql.dds', 1, 1);\r\n"
	    "/* INSERT INTO IconTextureAtlases VALUES ('BLOCK_COMMENTED', 4, 'block_commented.dds', 1, 1); */\r\n"
	    "INSERT INTO IconTextureAtlases\r\n"
	    "\t\t(Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn) -- the columns\r\n"
	    "VALUES\t('INACT_ATLAS', 4, 'InactAtlas4.dds', '2', '2'), /* quoted numbers */\r\n"
	    "\t\t('INACT_ATLAS', 008, 'InactAtlas8.dds', 2, 2);\r\n"
	    "insert or replace into \"IconTextureAtlases\" values ('POS_ATLAS', 2, 'Pos''Atlas.dds', 3, 1), ('POS_ATLAS2', 2, "
	    "'semi;colon(paren)--x.dds', 1, 1);\n"
	    "INSERT INTO [IconTextureAtlases] (Filename, Atlas, IconSize, IconsPerRow, IconsPerColumn) VALUES ('Reordered.dds', 'REORDERED', 4, 1, 2);\n"
	    "INSERT INTO IconTextureAtlases VALUES ('SYNTH_ATLAS', 64, 'dupe_of_xml.dds', 2, 1);\n"
	    "INSERT INTO IconTextureAtlases VALUES ('SHORT_ROW', 4, 'short_row.dds');\n"
	    "INSERT INTO Units (Type, IconAtlas) VALUES ('UNIT_X', 'not_an_atlas.dds');\n"
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn) SELECT 'SEL', 4, 'selected.dds', 1, 1;\n"
	    "INSERT INTO IconFontTextures (IconFontTexture, IconFontTextureFile) VALUES ('ICON_FONT_TEXTURE_INACT', 'InactIcons');\n"
	    "INSERT INTO IconFontTextures VALUES ('ICON_FONT_TEXTURE_SYNTH2', 'synthicons');\n"
	    "UPDATE IconTextureAtlases SET Filename = 'updated.dds' WHERE Atlas = 'INACT_ATLAS';\n";
	CHECK(WriteTextFile(mod + L"\\Core\\Deep\\Atlases.sql", sql));
	// the same text in a file that is not .sql is no SQL source
	CHECK(WriteTextFile(mod + L"\\Core\\notes.txt", "INSERT INTO IconTextureAtlases VALUES ('TXT_ATLAS', 4, 'txt_atlas.dds', 1, 1);\n"));
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok && d.roots.size() == 2);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	CHECK(t.atlases.size() == 2 && t.fontFiles.size() == 1);
	ReadAtlasSqlText(d.roots, t);
	CHECK(t.source == "xml" && t.atlases.size() == 8 && t.fontFiles.size() == 2);
	const AtlasInfo* i4 = FindAtlas(t, "INACT_ATLAS", 4);
	const AtlasInfo* i8 = FindAtlas(t, "INACT_ATLAS", 8);
	CHECK(i4 && i4->file == "InactAtlas4.dds" && i4->perRow == 2 && i4->perCol == 2);
	CHECK(i8 && i8->file == "InactAtlas8.dds" && i8->perRow == 2 && i8->perCol == 2);
	const AtlasInfo* p1 = FindAtlas(t, "POS_ATLAS", 2);
	const AtlasInfo* p2 = FindAtlas(t, "POS_ATLAS2", 2);
	CHECK(p1 && p1->file == "Pos'Atlas.dds" && p1->perRow == 3 && p1->perCol == 1);
	CHECK(p2 && p2->file == "semi;colon(paren)--x.dds");
	const AtlasInfo* ro = FindAtlas(t, "REORDERED", 4);
	CHECK(ro && ro->file == "Reordered.dds" && ro->perRow == 1 && ro->perCol == 2);
	const AtlasInfo* dup = FindAtlas(t, "SYNTH_ATLAS", 64);
	CHECK(dup && dup->file == "synthatlas64.dds");  // (Atlas, IconSize) already known: the first row stays
	CHECK(!FindAtlas(t, "COMMENTED_SQL", 4) && !FindAtlas(t, "BLOCK_COMMENTED", 4) && !FindAtlas(t, "SHORT_ROW", 4) &&
	      !FindAtlas(t, "TXT_ATLAS", 4));
	const AtlasInfo* sel = FindAtlas(t, "SEL", 4);  // INSERT ... SELECT of literals is a row (review M3)
	CHECK(sel && sel->file == "selected.dds" && sel->perRow == 1 && sel->perCol == 1);
	// the duplicate's file is still a name (review M4)
	CHECK(std::find(t.files.begin(), t.files.end(), "dupe_of_xml.dds") != t.files.end());
	CHECK(t.fontFiles.size() == 2 && t.fontFiles[1] == "InactIcons");
	// the candidates: the SQL-only atlas with its cells and its larger size
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* a4 = FindTodo(e, "inactatlas4.dds");
	const Candidate* a8 = FindTodo(e, "inactatlas8.dds");
	CHECK(a4 && a4->origin.find("Inactive SQL Mod/Art/InactAtlas4.dds") != std::string::npos && a4->cells.size() == 4);
	CHECK(a4 && a4->cells.size() == 4 && a4->cells[3].x == 4 && a4->cells[3].y == 4 && a4->cells[3].w == 4 && a4->larger == "inactatlas8.dds" &&
	      a4->largerSize == 8);
	CHECK(a8 && a8->cells.size() == 4 && a8->cells[1].x == 8 && a8->larger.empty());
	CHECK(!FindTodo(e, "dupe_of_xml.dds") && !FindTodo(e, "not_an_atlas.dds"));
	// negative: without the SQL rows the atlas is not seen (no folder scan)
	AtlasTables x;
	ReadAtlasXml(d.fs, d.roots, x);
	const Enumeration ex = Enumerate(d.fs, d.roots, x);
	CHECK(!FindTodo(ex, "inactatlas4.dds") && ReasonOf(ex, "inactatlas4.dds") == "(not excluded)" && e.seen == ex.seen + 2);
	// no mod roots: nothing added
	AtlasTables y = x;
	ReadAtlasSqlText(std::vector<std::wstring>(), y);
	CHECK(y.atlases.size() == x.atlases.size() && y.fontFiles.size() == x.fontFiles.size());
	// the run: merged with the database's rows (deduplicated) and logged
	const std::wstring dbPath = base + L"\\db.db";
	CHECK(MakeDb(dbPath, true));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.db = dbPath;
	a.sizes.push_back(150);
	a.threads = 1;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("atlas tables: from the database (3 atlas rows, 1 icon fonts)") != std::string::npos);
	CHECK(log.find("atlas rows from mod SQL: 6 added, 1 icon fonts added") != std::string::npos);
	// 21 seen as before; block-compressed art is made now (Task 15), which moves the pack's DXT1 texture from excluded to made: 14 / 7
	CHECK(log.find("candidates: 21 seen, 14 to make, 7 excluded") != std::string::npos);
}

// Review M1: an interface image named only in a mod's SQL row of an interface table (not an atlas) is a candidate; ArtDefine_*,
// other tables, comments and files nothing names are not.
void TestSqlInterfaceImages()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\sql images\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Images Mod";
	CHECK(MakeDirs(mod + L"\\Art"));
	const char* const files[] = {"WonderNalandaSplash.dds", "GW_Thing.dds", "MapFoo512.dds", "VictoryBg.dds",
	                             "MonolithicChurchIcon_128.dds", "UnitOnly.dds", "CommentedSplash.dds", "YieldThing.dds"};
	for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i)
		CHECK(WriteFileBytes(mod + L"\\Art\\" + std::wstring(files[i], files[i] + strlen(files[i])), PlainDds(4, 4, 70 + (int)i)));
	const std::string sql =
	    "UPDATE Buildings SET WonderSplashImage = 'WonderNalandaSplash.dds' WHERE Type = 'BUILDING_PARTHENON';\n"
	    "INSERT INTO GreatWorks (Type, Image) VALUES ('GREAT_WORK_X', 'Art/Interface\\GW_Thing.dds');\n"
	    "INSERT INTO \"Civilizations\" (Type, MapImage, DawnOfManImage) VALUES ('CIVILIZATION_X', 'MapFoo512.dds', 'NotThere.dds');\n"
	    "insert or replace into Victories (Type, VictoryBackground) select 'VICTORY_X', 'VictoryBg.dds';\n"
	    "INSERT INTO ArtDefine_StrategicView (StrategicViewType, TileType, Asset) VALUES ('ART_DEF_X', 'Improvement', "
	    "'MonolithicChurchIcon_128.dds');\n"
	    "INSERT INTO Units (Type, Thing) VALUES ('UNIT_X', 'UnitOnly.dds');\n"
	    "INSERT INTO Yields (Type, ImageTexture) VALUES ('YIELD_X', 'YieldThing.dds');\n"
	    "-- UPDATE Buildings SET WonderSplashImage = 'CommentedSplash.dds';\n"
	    "UPDATE Buildings SET Description = 'TXT_KEY_X';\n";
	CHECK(MakeDirs(mod + L"\\Core") && WriteTextFile(mod + L"\\Core\\Images.sql", sql));
	Disc d;
	OpenDisc(d, si);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	ReadAtlasSqlText(d.roots, t);
	CHECK(t.atlases.size() == 2 && t.files.size() == 5);  // the five names of interface tables (NotThere.dds has no file)
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* ws = FindTodo(e, "wondernalandasplash.dds");
	CHECK(ws && ws->origin.find("Images Mod/Art/WonderNalandaSplash.dds") != std::string::npos && ws->cells.empty());
	CHECK(FindTodo(e, "gw_thing.dds") && FindTodo(e, "mapfoo512.dds") && FindTodo(e, "victorybg.dds"));
	// negatives: Strategic View art, other tables, map yields, a comment
	CHECK(ReasonOf(e, "monolithicchurchicon_128.dds") == "(not excluded)" && !FindTodo(e, "monolithicchurchicon_128.dds"));
	CHECK(!FindTodo(e, "unitonly.dds") && !FindTodo(e, "yieldthing.dds") && !FindTodo(e, "commentedsplash.dds"));
	CHECK(e.seen == 18 + 4 && e.seen == e.todo.size() + e.excluded.size());
	// without the SQL names they are not seen
	AtlasTables x;
	ReadAtlasXml(d.fs, d.roots, x);
	CHECK(!FindTodo(Enumerate(d.fs, d.roots, x), "wondernalandasplash.dds"));
}

// Review M3: INSERT ... SELECT <literals> [UNION [ALL] SELECT <literals>]... gives rows; a value that is not a literal is dropped.
void TestSqlInsertSelect()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\sql select\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Select Mod";
	CHECK(MakeDirs(mod + L"\\Art"));
	CHECK(WriteFileBytes(mod + L"\\Art\\SelAtlas4.dds", PlainDds(8, 8, 80)) && WriteFileBytes(mod + L"\\Art\\SelAtlas8.dds", PlainDds(16, 16, 81)));
	const std::string sql =
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn)\n"
	    "SELECT 'SEL_ATLAS', 4, 'SelAtlas4.dds', 2, 2 UNION ALL SELECT 'SEL_ATLAS', 8, 'SelAtlas8.dds', 2, 2\n"
	    "UNION SELECT 'SEL_ATLAS3' AS Atlas, 4 AS IconSize, 'SelAtlas3.dds' AS Filename, 1, 3;\n"
	    "INSERT INTO IconTextureAtlases SELECT Type || '_ATLAS', 64, Type || '.dds', 1, 1 FROM Units;\n"
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn) SELECT Type, 4, 'ColumnAtlas.dds', 1, 1 FROM Units;\n"
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn) SELECT 'COND_ATLAS', 4, 'Cond.dds', 1, 1\n"
	    "  WHERE EXISTS (SELECT 1 FROM Units UNION SELECT 2) UNION SELECT 'AFTER_WHERE', 4, 'AfterWhere.dds', 1, 1;\n"
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename) SELECT 'TOO_FEW', 4;\n"
	    "INSERT INTO IconFontTextures (IconFontTexture, IconFontTextureFile) SELECT 'ICON_FONT_SEL', 'SelIcons';\n";
	CHECK(MakeDirs(mod + L"\\Core") && WriteTextFile(mod + L"\\Core\\Select.sql", sql));
	Disc d;
	OpenDisc(d, si);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	ReadAtlasSqlText(d.roots, t);
	const AtlasInfo* s4 = FindAtlas(t, "SEL_ATLAS", 4);
	const AtlasInfo* s8 = FindAtlas(t, "SEL_ATLAS", 8);
	const AtlasInfo* s3 = FindAtlas(t, "SEL_ATLAS3", 4);
	CHECK(s4 && s4->file == "SelAtlas4.dds" && s4->perRow == 2 && s4->perCol == 2 && s8 && s8->file == "SelAtlas8.dds");
	CHECK(s3 && s3->file == "SelAtlas3.dds" && s3->perRow == 1 && s3->perCol == 3);
	const AtlasInfo* c = FindAtlas(t, "COND_ATLAS", 4);
	const AtlasInfo* aw = FindAtlas(t, "AFTER_WHERE", 4);
	CHECK(c && c->file == "Cond.dds" && aw && aw->file == "AfterWhere.dds");
	// negatives: non-literal values give no row (a column as the Atlas: the file is named only), a short list no row
	CHECK(t.atlases.size() == 2 + 5 && !FindAtlas(t, "TOO_FEW", 4) && !FindAtlas(t, "", 64) && !FindAtlas(t, "", 4));
	CHECK(t.files.size() == 1 && t.files[0] == "ColumnAtlas.dds");
	CHECK(t.fontFiles.size() == 2 && t.fontFiles[1] == "SelIcons");
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* a4 = FindTodo(e, "selatlas4.dds");
	CHECK(a4 && a4->cells.size() == 4 && a4->larger == "selatlas8.dds" && a4->largerSize == 8);
}

// Review M4: a row whose (Atlas, IconSize) is already known keeps the known grid, but its own file is still generated (no cells);
// a row without an Atlas name is never merged under "" but its file is named.
void TestAtlasDedupKeepsFile()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\sql dedup\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Dedup Mod";
	CHECK(MakeDirs(mod + L"\\Art") && MakeDirs(mod + L"\\Core"));
	CHECK(WriteFileBytes(mod + L"\\Art\\OtherAtlas64.dds", PlainDds(128, 64, 90)) && WriteFileBytes(mod + L"\\Art\\NoAtlas.dds", PlainDds(4, 4, 91)) &&
	      WriteFileBytes(mod + L"\\Art\\NoAtlas2.dds", PlainDds(4, 4, 92)) && WriteFileBytes(mod + L"\\Art\\Orphan2.dds", PlainDds(4, 4, 93)));
	const std::string sql =
	    "INSERT INTO IconTextureAtlases (Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn) VALUES\n"
	    "  ('SYNTH_ATLAS', 64, 'OtherAtlas64.dds', 2, 1), ('', 4, 'NoAtlas.dds', 1, 1), ('NOATLAS_B', 4, 'NoAtlas2.dds', 1, 1),\n"
	    "  ('NOATLAS_C', 4, 'NoAtlas3.dds', 1, 1);\n"
	    "INSERT INTO IconTextureAtlases (IconSize, Filename, IconsPerRow, IconsPerColumn) VALUES (4, 'NoAtlas2.dds', 1, 1);\n";
	CHECK(WriteTextFile(mod + L"\\Core\\Dedup.sql", sql));
	Disc d;
	OpenDisc(d, si);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	ReadAtlasSqlText(d.roots, t);
	const AtlasInfo* s64 = FindAtlas(t, "SYNTH_ATLAS", 64);
	CHECK(s64 && s64->file == "synthatlas64.dds" && !FindAtlas(t, "", 4));
	CHECK(t.atlases.size() == 2 + 2 && FindAtlas(t, "NOATLAS_B", 4) && FindAtlas(t, "NOATLAS_C", 4));
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* oa = FindTodo(e, "otheratlas64.dds");
	CHECK(oa && oa->origin.find("Dedup Mod/Art/OtherAtlas64.dds") != std::string::npos && oa->cells.empty() && oa->larger.empty());
	const Candidate* a64 = FindTodo(e, "synthatlas64.dds");
	CHECK(a64 && a64->cells.size() == 2 && a64->larger == "synthatlas128.dds");  // the known grid is unchanged
	const Candidate* na = FindTodo(e, "noatlas.dds");
	CHECK(na && na->cells.empty());
	const Candidate* nb = FindTodo(e, "noatlas2.dds");
	CHECK(nb && nb->cells.size() == 1);  // its own row (NOATLAS_B) gives the grid; the row without an Atlas adds nothing
	// negative: a file no row names stays unseen
	CHECK(!FindTodo(e, "orphan2.dds") && ReasonOf(e, "orphan2.dds") == "(not excluded)");
	// MergeAtlasTables: the same for rows of the other table
	AtlasTables into, more;
	AtlasInfo r;
	r.atlas = "A";
	r.iconSize = 4;
	r.file = "a4.dds";
	into.atlases.push_back(r);
	r.file = "a4b.dds";
	more.atlases.push_back(r);
	r.atlas.clear();
	r.file = "blank.dds";
	more.atlases.push_back(r);
	more.files.push_back("named.dds");
	MergeAtlasTables(into, more);
	CHECK(into.atlases.size() == 1 && into.atlases[0].file == "a4.dds" && into.files.size() == 3 && into.files[0] == "a4b.dds" &&
	      into.files[1] == "blank.dds" && into.files[2] == "named.dds");
}

// Map art by name: sv_* and yieldatlas*, case-insensitive, before any format rule.
void TestMapArtExcluded()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\map art\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Map Mod";
	CHECK(MakeDirs(mod + L"\\Art") && MakeDirs(mod + L"\\UI"));
	CHECK(WriteFileBytes(mod + L"\\Art\\SV_Unit.dds", PlainDds(4, 4, 60)) && WriteFileBytes(mod + L"\\Art\\YieldAtlas.dds", MakeFourCC(8, 8, "DXT1")) &&
	      WriteFileBytes(mod + L"\\Art\\yieldatlas_128.dds", PlainDds(4, 4, 61)) && WriteFileBytes(mod + L"\\Art\\csv_icons.dds", PlainDds(4, 4, 62)) &&
	      WriteFileBytes(mod + L"\\Art\\myyieldatlas.dds", PlainDds(4, 4, 63)) && WriteFileBytes(mod + L"\\Art\\sv.dds", PlainDds(4, 4, 64)));
	CHECK(WriteTextFile(mod + L"\\UI\\Map.lua", "a = 'SV_Unit.dds'\nb = 'YieldAtlas.dds'\nc = 'YIELDATLAS_128.DDS'\nd = 'csv_icons.dds'\n"
	                                            "e = 'myyieldatlas.dds'\nf = 'sv.dds'\n"));
	Disc d;
	OpenDisc(d, si);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	CHECK(ReasonOf(e, "sv_unit.dds") == "map art" && !FindTodo(e, "sv_unit.dds"));
	CHECK(ReasonOf(e, "yieldatlas.dds") == "map art");  // block-compressed too: the name rule comes first
	CHECK(ReasonOf(e, "yieldatlas_128.dds") == "map art");
	// negatives: the prefix only
	CHECK(FindTodo(e, "csv_icons.dds") && FindTodo(e, "myyieldatlas.dds") && FindTodo(e, "sv.dds"));
	CHECK(e.seen == 24 && e.seen == e.todo.size() + e.excluded.size());
}

// Task 20 (spec 5.8 fix 4): .dds names come only from interface files (a <Context> or <StyleSheet> XML; a Lua in a UI folder or
// referenced by an interface file) and from the image tables of GameData. Data XML (overlays, farm types, leader scenes, a pack's
// terrain XML, other GameData tables) names nothing. The Task 19 live run found map art made through such files.
void TestInterfaceFilesOnly()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\interface only\\install");
	CHECK(si.ok);
	const std::wstring mod = si.mods + L"\\Data Mod";
	const char* const dirs[] = {"Art", "Overlays", "Core Changes", "Screens", "Lib", "Scripts", "Styles", "Data", "Leaders", "UI"};
	for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i) CHECK(MakeDirs(mod + L"\\" + std::wstring(dirs[i], dirs[i] + strlen(dirs[i]))));
	const char* const art[] = {"hex_contour9.dds", "crops_test_01_d.dds", "ctx_img.dds",   "ui_lua.dds",     "paired.dds",
	                           "inc.dds",          "popup.dds",           "gameplay.dds",  "style.dds",      "civmap.dds",
	                           "civmap2.dds",      "notimage.dds",        "leaderfb.dds"};
	for (size_t i = 0; i < sizeof art / sizeof art[0]; ++i)
		CHECK(WriteFileBytes(mod + L"\\Art\\" + std::wstring(art[i], art[i] + strlen(art[i])), PlainDds(4, 4, 70 + (int)i)));
	// data XML: an overlay (Highlights.xml), a farm_types.xml, a leader scene, GameData outside the image tables
	CHECK(WriteTextFile(mod + L"\\Overlays\\Highlights.xml",
	                    "<?xml version=\"1.0\"?>\n<Highlights>\n\t<Style Name=\"X\" Texture=\"hex_contour9.dds\"/>\n</Highlights>\n"));
	CHECK(WriteTextFile(mod + L"\\Core Changes\\farm_types.xml", "<FarmTypes><FarmType Decal=\"crops_test_01_d.dds\"/></FarmTypes>\n"));
	CHECK(WriteTextFile(mod + L"\\Leaders\\Test_Scene.xml", "<LeaderScene FarClip=\"1\" FallbackImage=\"leaderfb.dds\" >\n</LeaderScene>\n"));
	// GameData: an image table's row and Update (made); the same kind of name in another table (not seen)
	CHECK(WriteTextFile(mod + L"\\Data\\Civs.xml",
	                    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!-- a comment -->\n<GameData>\n\t<Units>\n\t\t<Row><Type>UNIT_X</Type>"
	                    "<Icon>notimage.dds</Icon></Row>\n\t</Units>\n\t<Civilizations>\n\t\t<Row><Type>CIV_X</Type><MapImage>civmap.dds</MapImage>"
	                    "</Row>\n\t\t<Update><Where Type=\"CIV_Y\"/><Set MapImage=\"CivMap2.dds\"/></Update>\n\t</Civilizations>\n</GameData>\n"));
	// interface: a Context outside any UI folder, its paired Lua, a LuaContext FileName, an include, a StyleSheet, a UI Lua
	CHECK(WriteTextFile(mod + L"\\Screens\\Panel.xml",
	                    "\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!-- <GameData> -->\n<Context ID=\"Panel\">\n\t<Image Texture=\"ctx_img.dds\"/>\n"
	                    "\t<LuaContext FileName=\"Assets/Lib/Popup\" ID=\"Pop\"/>\n</Context>\n"));
	CHECK(WriteTextFile(mod + L"\\Screens\\Panel.lua", "include( \"Helper\" )\nControls.A:SetTexture(\"paired.dds\")\n"));
	CHECK(WriteTextFile(mod + L"\\Lib\\Helper.lua", "local t = 'inc.dds'\n"));
	CHECK(WriteTextFile(mod + L"\\Lib\\Popup.lua", "local t = 'popup.dds'\n"));
	CHECK(WriteTextFile(mod + L"\\Scripts\\Events.lua", "local t = 'gameplay.dds'\n"));  // no UI folder, referenced by no interface file
	CHECK(WriteTextFile(mod + L"\\Styles\\Styles.xml", "<StyleSheet>\n\t<Box Texture=\"Assets/UI/Art/style.dds\"/>\n</StyleSheet>\n"));
	CHECK(WriteTextFile(mod + L"\\UI\\Names.lua", "local t = 'ui_lua.dds'\n"));
	// a decal pack image named only by a terrain XML inside a pack (as riverbank_*.dds by MiscData.fpk)
	CHECK(MakeDirs(si.root + L"\\Resource\\Common"));
	CHECK(WriteSynthPack(si.root + L"\\Resource\\DX9\\DecalTextures.fpk", {{"riverbank_t.dds", PlainDds(4, 4, 90)}}));
	const std::string riv = "<?xml version=\"1.0\"?>\n<RiverTypes><River Texture=\"riverbank_t.dds\"/></RiverTypes>\n";
	CHECK(WriteSynthPack(si.root + L"\\Resource\\Common\\MiscData.fpk", {{"rivers.xml", Bytes(riv.begin(), riv.end())}}));
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	// not seen at all: named by data XML only
	const char* const out[] = {"hex_contour9.dds", "crops_test_01_d.dds", "riverbank_t.dds", "gameplay.dds", "notimage.dds", "leaderfb.dds"};
	for (size_t i = 0; i < sizeof out / sizeof out[0]; ++i)
	{
		const bool gone = !FindTodo(e, out[i]) && ReasonOf(e, out[i]) == "(not excluded)";
		CHECK(gone);
		if (!gone) printf("  seen, but named only by data files: %s\n", out[i]);
	}
	// made: named by interface files or an image table of GameData
	const char* const in[] = {"ctx_img.dds", "ui_lua.dds", "paired.dds", "inc.dds", "popup.dds", "style.dds", "civmap.dds", "civmap2.dds"};
	for (size_t i = 0; i < sizeof in / sizeof in[0]; ++i)
	{
		const bool made = FindTodo(e, in[i]) != NULL;
		CHECK(made);
		if (!made) printf("  not a candidate: %s (%s)\n", in[i], ReasonOf(e, in[i]).c_str());
	}
	// the synthetic install's own candidates are unchanged (18) plus the 8 above
	CHECK(e.seen == 26 && e.seen == e.todo.size() + e.excluded.size());
}

size_t CountOf(const std::string& s, const std::string& sub)
{
	size_t n = 0;
	for (size_t p = s.find(sub); p != std::string::npos; p = s.find(sub, p + 1)) ++n;
	return n;
}
std::vector<std::string> Split(const std::string& s, char sep)
{
	std::vector<std::string> v;
	size_t a = 0;
	for (;;)
	{
		const size_t b = s.find(sep, a);
		v.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
		if (b == std::string::npos) return v;
		a = b + 1;
	}
}
// The number after "<key>" in log ("coverage: 18 seen, ...": key "coverage: "), or -1.
long NumberAfter(const std::string& log, const std::string& key, size_t from = 0)
{
	const size_t p = log.find(key, from);
	return p == std::string::npos ? -1 : strtol(log.c_str() + p + key.size(), NULL, 10);
}

Bytes Dx10Dds(int w, int h, uint32_t dxgi);  // defined below

// With --log <f>, <f without extension>.tsv: one line per seen candidate, verdicts and reasons as the log counts them.
void TestReportTsv()
{
	const std::wstring base = g_scratch + L"\\report \u00fc";
	SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a BC7 texture named by an interface Lua: a format exclusion that stays excluded (a DXT1 is made now, Task 15)
	const std::string bcLua = "Controls.X:SetTexture(\"rep_bc7.dds\")\n";
	CHECK(MakeDirs(si.mods + L"\\Rep Mod\\UI") && WriteFileBytes(si.mods + L"\\Rep Mod\\UI\\Rep.lua", Bytes(bcLua.begin(), bcLua.end())) &&
	      WriteFileBytes(si.mods + L"\\Rep Mod\\UI\\rep_bc7.dds", Dx10Dds(4, 4, 98)));
	CHECK(MakeDirs(base + L"\\logs \u00fc"));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes.push_back(150);
	a.sizes.push_back(200);
	a.threads = 1;
	a.out = base + L"\\out";
	a.logFile = base + L"\\logs \u00fc\\uiart-log.txt";
	const std::wstring tsv = base + L"\\logs \u00fc\\uiart-log.tsv";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	Bytes b;
	CHECK(ReadAll(tsv, b) && !Exists(tsv + L".partial"));
	const std::string text(b.begin(), b.end());
	std::vector<std::string> lines = Split(text, '\n');
	CHECK(!lines.empty() && lines.back().empty());
	if (!lines.empty() && lines.back().empty()) lines.pop_back();
	// each size column's heading says how a mipped texture's levels are given (Task 20)
	const std::string kHow = ": method; mipped: per level from level 0, run-length \"method xN\"";
	CHECK(!lines.empty() && lines[0] == "#origin\tname\tformat\tw\th\tmips\ttagged\tverdict\treason\thash\t150" + kHow + "\t200" + kHow);
	const size_t cov = log.find("coverage: ");
	const long seen = NumberAfter(log, "coverage: "), made = NumberAfter(log, " seen, ", cov), excl = NumberAfter(log, " made, ", cov);
	CHECK(seen == 19 && made > 0 && excl > 0 && made + excl == seen);
	CHECK((long)lines.size() == seen + 1);
	std::map<std::string, long> reasons;
	long nMade = 0, nExcl = 0;
	bool shape = true;
	std::map<std::string, std::vector<std::string> > byName;
	for (size_t i = 1; i < lines.size(); ++i)
	{
		const std::vector<std::string> f = Split(lines[i], '\t');
		if (f.size() != 12)
		{
			shape = false;
			continue;
		}
		byName[f[1]] = f;
		if (f[7] == "made" && f[8].empty())
			++nMade;
		else if (f[7] == "excluded" && !f[8].empty())
			++nExcl, ++reasons[f[8]];
		else
			shape = false;
	}
	CHECK(shape && nMade == made && nExcl == excl);
	// each reason's count as the log's coverage block has it
	bool same = true;
	for (std::map<std::string, long>::const_iterator it = reasons.begin(); it != reasons.end(); ++it)
		same = same && NumberAfter(log, "  excluded, " + it->first + ": ", cov) == it->second;
	CHECK(same && !reasons.empty());
	// rows: a made texture, a format exclusion, a name exclusion
	const std::vector<std::string>& pa = byName["plain_a.dds"];
	CHECK(pa.size() == 12 && pa[0] == "Resource/DX9/UITextures.fpk:plain_a.dds" && pa[2] == "A8R8G8B8" && pa[3] == "3" && pa[4] == "2" &&
	      pa[5] == "1" && pa[6] == "0" && pa[7] == "made" && pa[9].size() == 16);
	CHECK(pa.size() == 12 && (pa[10] == "upscale" || pa[10].compare(0, 10, "not made: ") == 0) && !pa[11].empty());
	const std::vector<std::string>& dx = byName["dxt1.dds"];
	// block-compressed art is made now (Task 15): format, size, verdict made, no reason, a 16-hex hash, per-size methods
	CHECK(dx.size() == 12 && dx[2] == "DXT1" && dx[3] == "8" && dx[4] == "8" && dx[7] == "made" && dx[8].empty() && dx[9].size() == 16 &&
	      dx[9].find_first_not_of("0123456789abcdef") == std::string::npos && !dx[10].empty() && !dx[11].empty());
	// negative: a format exclusion keeps the "-" columns
	const std::vector<std::string>& b7 = byName["rep_bc7.dds"];
	CHECK(b7.size() == 12 && b7[7] == "excluded" && b7[8] == "format BC7" && b7[9] == "-" && b7[10] == "-" && b7[11] == "-");
	const std::vector<std::string>& ls = byName["loading_x.dds"];
	CHECK(ls.size() == 12 && ls[2] == "-" && ls[8] == "loading screen");
	const std::vector<std::string>& t16 = byName["tagged16.dds"];
	CHECK(t16.size() == 12 && t16[6] == "1");
	// not in the output, not in files.txt
	Bytes ft;
	CHECK(ReadAll(a.out + L"\\files.txt", ft) && std::string(ft.begin(), ft.end()).find(".tsv") == std::string::npos);
	// a log name without an extension
	a.out = base + L"\\out noext";
	a.logFile = base + L"\\logs \u00fc\\uiart log";
	CHECK(RunGenerator(a, log) == kExitOk && Exists(base + L"\\logs \u00fc\\uiart log.tsv"));
	// negative: without --log there is no report
	CHECK(MakeDirs(base + L"\\logs none"));
	a.out = base + L"\\logs none\\out";
	a.logFile.clear();
	CHECK(RunGenerator(a, log) == kExitOk);
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((base + L"\\logs none\\*.tsv").c_str(), &fd);
	CHECK(h == INVALID_HANDLE_VALUE);
	if (h != INVALID_HANDLE_VALUE) FindClose(h);
	// negative: a failed run leaves no report (an earlier one of that name is removed)
	a.out = base + L"\\out fail";
	a.logFile = base + L"\\logs \u00fc\\uiart-log.txt";
	a.dropCandidateForTest = 1;
	CHECK(Exists(tsv) && RunGenerator(a, log) == kExitBadInput && !Exists(tsv) && !Exists(tsv + L".partial") && Exists(a.logFile));
}

// ---- the constrained upscale (synthetic images) ----
Rgba MakeImg(int w, int h)
{
	Rgba r;
	r.w = w;
	r.h = h;
	r.px.assign((size_t)w * h * 4, 0.0f);
	return r;
}
float* Px(Rgba& r, int x, int y)
{
	return &r.px[((size_t)y * r.w + x) * 4];
}
const float* Px(const Rgba& r, int x, int y)
{
	return &r.px[((size_t)y * r.w + x) * 4];
}
void SetPx(Rgba& r, int x, int y, float R, float G, float B, float A)
{
	float* p = Px(r, x, y);
	p[0] = R;
	p[1] = G;
	p[2] = B;
	p[3] = A;
}
// floor((2j + 1 - K) / (2K)), the source pixel left of output j's centre (independent of upscale.cpp)
int SrcFloor(int j, int K)
{
	const int n = 2 * j + 1 - K, d = 2 * K;
	return n >= 0 ? n / d : -((-n + d - 1) / d);
}
// Largest distance of out's values outside the per-channel range of each output pixel's 2x2 source neighbourhood (0 inside).
double OutsideNeighbourhood(const Rgba& out, const Rgba& src, int K)
{
	double worst = 0;
	for (int y = 0; y < out.h; ++y)
		for (int x = 0; x < out.w; ++x)
		{
			const int fy = SrcFloor(y, K), fx = SrcFloor(x, K);
			for (int c = 0; c < 4; ++c)
			{
				float lo = 1e30f, hi = -1e30f;
				for (int dy = 0; dy < 2; ++dy)
					for (int dx = 0; dx < 2; ++dx)
					{
						const int sy = std::min(std::max(fy + dy, 0), src.h - 1), sx = std::min(std::max(fx + dx, 0), src.w - 1);
						const float v = Px(src, sx, sy)[c];
						lo = std::min(lo, v);
						hi = std::max(hi, v);
					}
				const float v = Px(out, x, y)[c];
				worst = std::max(worst, (double)std::max(lo - v, v - hi));
			}
		}
	return worst;
}
double MaxAbsDiff(const Rgba& a, const Rgba& b)
{
	if (a.w != b.w || a.h != b.h) return 1e30;
	double m = 0;
	for (size_t i = 0; i < a.px.size(); ++i) m = std::max(m, (double)fabsf(a.px[i] - b.px[i]));
	return m;
}
Rgba Crop(const Rgba& s, int x0, int y0, int w, int h)
{
	Rgba r = MakeImg(w, h);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			for (int c = 0; c < 4; ++c) Px(r, x, y)[c] = Px(s, x0 + x, y0 + y)[c];
	return r;
}
Rgba Noise(int w, int h, unsigned seed)
{
	Rgba r = MakeImg(w, h);
	unsigned s = seed;
	for (size_t i = 0; i < r.px.size(); ++i)
	{
		s = s * 1664525u + 1013904223u;
		r.px[i] = (float)((s >> 8) % 25501u) / 100.0f;
	}
	return r;
}

void TestLinearRampExact()
{
	// a horizontal ramp 0..255 over 16 px (opaque): the 2x output is the exact centre-aligned linear ramp away from the edges,
	// where the edge padding (replication) bends it
	Rgba ramp = MakeImg(16, 8);
	for (int y = 0; y < 8; ++y)
		for (int x = 0; x < 16; ++x)
		{
			const float v = 255.0f * x / 15.0f;
			SetPx(ramp, x, y, v, v, v, 255.0f);
		}
	const Rgba out = Dcci2x(ramp);
	CHECK(out.w == 32 && out.h == 16);
	if (out.w != 32 || out.h != 16) return;
	double worst = 0;
	for (int y = 0; y < 16; ++y)
		for (int x = 6; x < 26; ++x)
		{
			const double want = 255.0 * ((x + 0.5) / 2 - 0.5) / 15.0;
			for (int c = 0; c < 3; ++c) worst = std::max(worst, fabs(Px(out, x, y)[c] - want));
			worst = std::max(worst, fabs(Px(out, x, y)[3] - 255.0));
		}
	CHECK(worst <= 1e-3);
	// negative: the same check catches a ramp that is not linear (a bent copy)
	Rgba bent = out;
	Px(bent, 12, 3)[0] += 0.01f;
	double w2 = 0;
	for (int x = 6; x < 26; ++x) w2 = std::max(w2, fabs(Px(bent, x, 3)[0] - 255.0 * ((x + 0.5) / 2 - 0.5) / 15.0));
	CHECK(w2 > 1e-3);
	// and the upscale entry point is the same for K = 2
	CHECK(MaxAbsDiff(UpscaleK(ramp, 2), out) == 0.0);
}

Rgba SoftDisc(int n)
{
	Rgba img = MakeImg(n, n);
	const double c = (n - 1) / 2.0, r0 = n * 0.32;
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x)
		{
			const double d = sqrt((x - c) * (x - c) + (y - c) * (y - c));
			const double a = std::min(std::max((r0 + 1.5 - d) / 3.0, 0.0), 1.0) * 255.0;
			SetPx(img, x, y, (float)(200 - 4 * x), (float)(60 + 5 * y), 40.0f, (float)a);
		}
	return img;
}

void TestConstrainShrinksBack()
{
	Rgba pm = SoftDisc(24);
	Premultiply(pm);
	for (int K = 2; K <= 3; ++K)
	{
		const Rgba est = UpscaleK(pm, K);
		CHECK(est.w == 24 * K && est.h == 24 * K);
		const Rgba out = Constrain(est, pm, K);
		CHECK(out.w == 24 * K && out.h == 24 * K);
		if (out.w != 24 * K || out.h != 24 * K) continue;
		CHECK(MaxAbsDiff(BoxDown(out, K), pm) <= 0.1);
		CHECK(OutsideNeighbourhood(out, pm, K) <= 1e-3);
		// negative: the unconstrained estimate does not shrink back that well, so the check is not vacuous
		CHECK(MaxAbsDiff(BoxDown(est, K), pm) > 0.1);
		// nor does the clamp alone (no rounds, no exact finish)
		CHECK(MaxAbsDiff(BoxDown(Constrain(est, pm, K, 0, false), K), pm) > 0.1);
	}
	// where the rounds converge, the exact finish changes next to nothing
	{
		const Rgba est = UpscaleK(pm, 2);
		CHECK(MaxAbsDiff(Constrain(est, pm, 2), Constrain(est, pm, 2, 80, false)) <= 0.01);
	}
	// hard edges in alpha (a checkerboard of opaque squares and a sawtooth): at K = 3 the rounds alone stall well short, the
	// exact finish shrinks back exactly and stays in range
	Rgba hard = MakeImg(64, 64);
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x)
			SetPx(hard, x, y, (float)(127.5 + 127.5 * sin(x * 0.4) * cos(y * 0.3)), 0, 0,
			      ((x / 8 + y / 8) & 1) ? 255.0f : (float)((x * 13) % 256));
	Premultiply(hard);
	{
		const Rgba est = UpscaleK(hard, 3);
		const Rgba stalled = Constrain(est, hard, 3, 80, false);
		CHECK(MaxAbsDiff(BoxDown(stalled, 3), hard) > 1.0);
		const Rgba out = Constrain(est, hard, 3);
		CHECK(MaxAbsDiff(BoxDown(out, 3), hard) <= 0.01);
		CHECK(OutsideNeighbourhood(out, hard, 3) <= 1e-3);
	}
	// BoxDown and LinUp of a known image
	Rgba a = MakeImg(2, 1);
	SetPx(a, 0, 0, 0, 0, 0, 0);
	SetPx(a, 1, 0, 100, 100, 100, 100);
	const Rgba up = LinUp(a, 2);
	CHECK(up.w == 4 && up.h == 2 && Px(up, 0, 0)[0] == 0.0f && Px(up, 1, 0)[0] == 25.0f && Px(up, 2, 0)[0] == 75.0f &&
	      Px(up, 3, 1)[0] == 100.0f);
	const Rgba dn = BoxDown(up, 2);
	CHECK(dn.w == 2 && dn.h == 1 && Px(dn, 0, 0)[0] == 12.5f && Px(dn, 1, 0)[0] == 87.5f);
	// bad K and a size mismatch are refused
	bool threw = false;
	try
	{
		UpscaleK(pm, 4);
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
	threw = false;
	try
	{
		Constrain(MakeImg(10, 10), pm, 2);
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
}

void TestNoHaloOnHardEdge()
{
	Rgba step = MakeImg(16, 12);
	for (int y = 0; y < 12; ++y)
		for (int x = 0; x < 16; ++x)
		{
			const float v = x < 7 ? 0.0f : 255.0f;
			SetPx(step, x, y, v, v, v, 255.0f);
		}
	// negative: the bare cubic estimate rings on this edge
	float lo = 1e30f, hi = -1e30f;
	const Rgba raw = Dcci2x(step);
	for (size_t i = 0; i < raw.px.size(); ++i)
	{
		lo = std::min(lo, raw.px[i]);
		hi = std::max(hi, raw.px[i]);
	}
	CHECK(lo < 0.0f || hi > 255.0f);
	for (int K = 2; K <= 3; ++K)
	{
		const Rgba out = UpscaleCells(step, std::vector<Cell>(), K);
		CHECK(out.w == 16 * K && out.h == 12 * K);
		if (out.w != 16 * K) continue;
		lo = 1e30f;
		hi = -1e30f;
		for (size_t i = 0; i < out.px.size(); ++i)
		{
			lo = std::min(lo, out.px[i]);
			hi = std::max(hi, out.px[i]);
		}
		CHECK(lo >= 0.0f && hi <= 255.0f);
		CHECK(OutsideNeighbourhood(out, step, K) <= 1e-3);
		// columns entirely in the flat areas stay exactly flat
		CHECK(Px(out, 0, 5)[0] == 0.0f && Px(out, 16 * K - 1, 5)[0] == 255.0f);
	}
}

void TestCellsDoNotBleed()
{
	Rgba img = MakeImg(16, 8);
	for (int y = 0; y < 8; ++y)
		for (int x = 0; x < 16; ++x)
			if (x < 8)
				SetPx(img, x, y, (float)(250 - 15 * x), 0, 0, 255);  // red, darkening towards the blue cell
			else
				SetPx(img, x, y, 0, 0, 255, 255);
	std::vector<Cell> cells;
	cells.push_back(Cell{0, 0, 8, 8});
	cells.push_back(Cell{8, 0, 8, 8});
	for (int K = 2; K <= 3; ++K)
	{
		const Rgba out = UpscaleCells(img, cells, K);
		CHECK(out.w == 16 * K && out.h == 8 * K);
		if (out.w != 16 * K) continue;
		float blueInRed = 0, redInBlue = 0;
		for (int y = 0; y < out.h; ++y)
			for (int x = 0; x < out.w; ++x)
				if (x < 8 * K)
					blueInRed = std::max(blueInRed, Px(out, x, y)[2]);
				else
					redInBlue = std::max(redInBlue, Px(out, x, y)[0]);
		CHECK(blueInRed == 0.0f && redInBlue == 0.0f);
		// the red cell's output is exactly that of the red cell on its own: nothing of the blue cell reaches it
		const Rgba alone = UpscaleCells(Crop(img, 0, 0, 8, 8), std::vector<Cell>(), K);
		CHECK(MaxAbsDiff(Crop(out, 0, 0, 8 * K, 8 * K), alone) == 0.0);
		// and the blue cell's that of the blue cell on its own
		CHECK(MaxAbsDiff(Crop(out, 8 * K, 0, 8 * K, 8 * K), UpscaleCells(Crop(img, 8, 0, 8, 8), std::vector<Cell>(), K)) == 0.0);
		// negative: as one cell, the blue neighbour does reach it (its border pixels may then go below the red cell's own range)
		const Rgba one = UpscaleCells(img, std::vector<Cell>(), K);
		CHECK(MaxAbsDiff(Crop(one, 0, 0, 8 * K, 8 * K), alone) > 0.5);
	}
	// pixels outside every cell are nearest-replicated
	std::vector<Cell> left(1, Cell{0, 0, 8, 8});
	const Rgba part = UpscaleCells(img, left, 2);
	CHECK(Px(part, 20, 3)[2] == 255.0f && Px(part, 20, 3)[0] == 0.0f && Px(part, 17, 15)[3] == 255.0f);
}

void TestTilesMatchWhole()
{
	// UpscaleK works in tiles on large images: the result equals the untiled 2x, and for K = 3 a crop's interior agrees with the
	// same region of the whole image (the dependence on far pixels is nil)
	const Rgba big = Noise(300, 40, 7);
	CHECK(MaxAbsDiff(UpscaleK(big, 2), Dcci2x(big)) == 0.0);
	const Rgba whole3 = UpscaleK(big, 3);
	const Rgba crop = Crop(big, 130, 0, 60, 40);
	const Rgba part3 = UpscaleK(crop, 3);
	double worst = 0;
	for (int y = 0; y < 40 * 3; ++y)
		for (int x = 12 * 3; x < 48 * 3; ++x)
			for (int c = 0; c < 4; ++c) worst = std::max(worst, (double)fabsf(Px(part3, x, y)[c] - Px(whole3, 130 * 3 + x, y)[c]));
	CHECK(worst == 0.0);
	// a crop (untiled) across the first tile seam (x = 128) agrees with the tiled whole there, for both K
	const Rgba seam = Crop(big, 100, 0, 60, 40);
	for (int K = 2; K <= 3; ++K)
	{
		const Rgba whole = UpscaleK(big, K), part = UpscaleK(seam, K);
		double d = 0;
		for (int y = 0; y < 40 * K; ++y)
			for (int x = 12 * K; x < 48 * K; ++x)
				for (int c = 0; c < 4; ++c) d = std::max(d, (double)fabsf(Px(part, x, y)[c] - Px(whole, 100 * K + x, y)[c]));
		CHECK(d == 0.0);
	}
	// negative: near the crop's own edge it does differ (the crop is edge-padded, the whole image is not)
	double edge = 0;
	for (int y = 0; y < 40 * 3; ++y) edge = std::max(edge, (double)fabsf(Px(part3, 0, y)[0] - Px(whole3, 130 * 3, y)[0]));
	CHECK(edge > 0.0);
}

// brute force reference of Unpremultiply's fill
void UnpremultiplyRef(Rgba& img, const std::vector<Cell>& cellsIn)
{
	const Rgba src = img;
	for (int y = 0; y < img.h; ++y)
		for (int x = 0; x < img.w; ++x)
		{
			const float a = Px(src, x, y)[3];
			if (a > 0.5f)
				for (int c = 0; c < 3; ++c) Px(img, x, y)[c] = std::min(std::max(Px(src, x, y)[c] * 255.0f / a, 0.0f), 255.0f);
		}
	std::vector<Cell> cells = cellsIn;
	if (cells.empty()) cells.push_back(Cell{0, 0, img.w, img.h});
	for (size_t k = 0; k < cells.size(); ++k)
	{
		const Cell& cl = cells[k];
		for (int y = cl.y; y < cl.y + cl.h; ++y)
			for (int x = cl.x; x < cl.x + cl.w; ++x)
			{
				if (Px(src, x, y)[3] > 0.5f) continue;
				long long best = -1;
				int bx = 0, by = 0;
				for (int v = cl.y; v < cl.y + cl.h; ++v)
					for (int u = cl.x; u < cl.x + cl.w; ++u)
					{
						if (Px(src, u, v)[3] <= 0.5f) continue;
						const long long d = (long long)(u - x) * (u - x) + (long long)(v - y) * (v - y);
						if (best < 0 || d < best)
						{
							best = d;
							bx = u;
							by = v;
						}
					}
				if (best >= 0)
					for (int c = 0; c < 3; ++c) Px(img, x, y)[c] = Px(img, bx, by)[c];
			}
	}
}

void TestUnpremultiplyFill()
{
	// a transparent pixel next to opaque green gets green, alpha 0; a half-transparent pixel is divided
	Rgba img = MakeImg(3, 1);
	SetPx(img, 0, 0, 0, 255, 0, 255);
	SetPx(img, 1, 0, 0, 0, 0, 0);
	SetPx(img, 2, 0, 0, 64, 32, 128);
	Unpremultiply(img, std::vector<Cell>());
	const float* p = Px(img, 1, 0);
	CHECK(p[0] == 0.0f && p[1] == 255.0f && p[2] == 0.0f && p[3] == 0.0f);
	p = Px(img, 2, 0);
	CHECK(fabsf(p[1] - 127.5f) < 1e-3f && fabsf(p[2] - 63.75f) < 1e-3f && p[3] == 128.0f);
	// it never crosses into another cell: the transparent pixel at x = 4 is next to green (cell 0) but takes red from its own cell
	Rgba two = MakeImg(8, 1);
	SetPx(two, 3, 0, 0, 255, 0, 255);
	SetPx(two, 7, 0, 255, 0, 0, 255);
	std::vector<Cell> cells;
	cells.push_back(Cell{0, 0, 4, 1});
	cells.push_back(Cell{4, 0, 4, 1});
	Unpremultiply(two, cells);
	CHECK(Px(two, 4, 0)[0] == 255.0f && Px(two, 4, 0)[1] == 0.0f && Px(two, 0, 0)[1] == 255.0f);
	// negative: as one cell, the same pixel takes green
	Rgba one = MakeImg(8, 1);
	SetPx(one, 3, 0, 0, 255, 0, 255);
	SetPx(one, 7, 0, 255, 0, 0, 255);
	Unpremultiply(one, std::vector<Cell>());
	CHECK(Px(one, 4, 0)[1] == 255.0f && Px(one, 4, 0)[0] == 0.0f);
	// ties go to the earlier pixel in scan order: above (red) before left (blue) and right (white)
	Rgba tie = MakeImg(3, 3);
	SetPx(tie, 1, 0, 255, 0, 0, 255);
	SetPx(tie, 0, 1, 0, 0, 255, 255);
	SetPx(tie, 2, 1, 255, 255, 255, 255);
	Unpremultiply(tie, std::vector<Cell>());
	CHECK(Px(tie, 1, 1)[0] == 255.0f && Px(tie, 1, 1)[1] == 0.0f && Px(tie, 1, 1)[2] == 0.0f);
	// a cell with no visible pixel is left as it is
	Rgba empty = MakeImg(2, 2);
	SetPx(empty, 1, 1, 7, 8, 9, 0.25f);
	Unpremultiply(empty, std::vector<Cell>());
	CHECK(Px(empty, 1, 1)[0] == 7.0f && Px(empty, 1, 1)[2] == 9.0f && Px(empty, 1, 1)[3] == 0.25f);
	// sparse random images against a brute force search, with overlapping cells and pixels outside every cell
	for (unsigned seed = 1; seed <= 6; ++seed)
	{
		Rgba r = Noise(37, 23, seed);
		unsigned s = seed * 77u;
		for (size_t i = 3; i < r.px.size(); i += 4)
		{
			s = s * 1664525u + 1013904223u;
			r.px[i] = ((s >> 10) % 100u) < 4u ? r.px[i] : ((s >> 10) % 2u ? 0.5f : 0.0f);
		}
		std::vector<Cell> cs;
		if (seed % 2 == 0)
		{
			cs.push_back(Cell{0, 0, 20, 23});
			cs.push_back(Cell{15, 2, 22, 15});
			cs.push_back(Cell{3, 18, 30, 3});
		}
		Rgba a = r, b = r;
		Unpremultiply(a, cs);
		UnpremultiplyRef(b, cs);
		CHECK(MaxAbsDiff(a, b) == 0.0);
	}
}
// FNV-1a 64 over the float bytes of an image
uint64_t FloatHash(const Rgba& r)
{
	uint64_t h = 0xcbf29ce484222325ULL;
	const uint8_t* b = reinterpret_cast<const uint8_t*>(r.px.data());
	for (size_t i = 0; i < r.px.size() * sizeof(float); ++i) h = (h ^ b[i]) * 0x100000001b3ULL;
	return h ^ ((uint64_t)r.w << 32) ^ (uint64_t)r.h;
}
Rgba HardEdges(int n)
{
	Rgba hard = MakeImg(n, n);
	for (int y = 0; y < n; ++y)
		for (int x = 0; x < n; ++x)
			SetPx(hard, x, y, (float)(127.5 + 127.5 * sin(x * 0.4) * cos(y * 0.3)), (float)((x * y) % 256), 0,
			      ((x / 8 + y / 8) & 1) ? 255.0f : (float)((x * 13) % 256));
	return hard;
}

void TestUpscalePeakBytes()
{
	// the computed peak against the heap's measured peak during one UpscaleCells call (whose output image is counted too):
	// an untiled cell at K = 3 and a tiled one at K = 2
	struct Case
	{
		int w, h, K;
	};
	const Case cases[] = {{40, 30, 3}, {300, 40, 2}, {150, 150, 3}};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		const Case& c = cases[i];
		const Rgba img = Noise(c.w, c.h, 3);
		UpscaleCells(img, std::vector<Cell>(), c.K);  // warm: one-time tables
		g_heapNow = g_heapPeak = 0;
		g_heapTrack = true;
		size_t outBytes = 0;
		{
			const Rgba out = UpscaleCells(img, std::vector<Cell>(), c.K);
			outBytes = out.px.size() * sizeof(float);
		}
		g_heapTrack = false;
		const size_t want = UpscalePeakBytes(c.w, c.h, c.K) + outBytes;
		const double ratio = (double)g_heapPeak / (double)want;
		if (ratio < 0.99 || ratio > 1.01)
			printf("peak %dx%d K=%d: measured %zu, computed %zu\n", c.w, c.h, c.K, g_heapPeak, want);
		CHECK(ratio >= 0.99 && ratio <= 1.01);
	}
	// negative: the measure tells a larger cell apart
	CHECK(UpscalePeakBytes(41, 30, 3) > UpscalePeakBytes(40, 30, 3) && UpscalePeakBytes(1024, 1024, 3) > UpscalePeakBytes(1024, 1024, 2));
}

void TestPinnedOutputs()
{
	// the outputs of the upscale, pinned bit for bit: later memory work must not change them (first pinned at a3fefc1bb; re-pinned
	// when colour <= alpha became a bound in Constrain, Task 8 fix round 1)
	struct Case
	{
		const char* name;
		Rgba out;
		uint64_t want;
	};
	std::vector<Cell> two;
	two.push_back(Cell{0, 0, 32, 64});
	two.push_back(Cell{24, 8, 40, 40});
	Rgba discPm = SoftDisc(24);
	Premultiply(discPm);
	const Case cases[] = {
	    {"disc K2", UpscaleCells(SoftDisc(24), std::vector<Cell>(), 2), 0xf39ab5f2a090f8b5ULL},
	    {"disc K3", UpscaleCells(SoftDisc(24), std::vector<Cell>(), 3), 0x1880df912bf4aefeULL},
	    {"hard K3", UpscaleCells(HardEdges(64), std::vector<Cell>(), 3), 0x312296324006faffULL},
	    {"hard cells K2", UpscaleCells(HardEdges(64), two, 2), 0xb0aa9e6f3e8a86d4ULL},
	    {"noise tiled K2", UpscaleCells(Noise(300, 40, 7), std::vector<Cell>(), 2), 0x73c2f91c458eb25aULL},
	    {"noise tiled K3", UpscaleCells(Noise(300, 40, 7), std::vector<Cell>(), 3), 0xad1a150d18184f9dULL},
	    {"disc rounds only K3", Constrain(UpscaleK(discPm, 3), discPm, 3, 80, false), 0xd498ecb2d1f4ac68ULL},
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		const uint64_t got = FloatHash(cases[i].out);
		if (got != cases[i].want) printf("pinned %s: got 0x%016llxULL\n", cases[i].name, (unsigned long long)got);
		CHECK(got == cases[i].want);
	}
}

// ---- each size, the checks and the stores ----
// Smooth synthetic art in whole levels (as a loaded texture is): straight colour, alpha 200..255.
Rgba Smooth(int w, int h, int seed)
{
	Rgba r = MakeImg(w, h);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			SetPx(r, x, y, (float)floor(128.5 + 100 * sin(x * 0.15 + seed)), (float)floor(128.5 + 100 * cos(y * 0.13 + seed)),
			      (float)floor(128.5 + 60 * sin((x + y) * 0.1)), (float)floor(227.5 + 27 * sin(x * 0.07 + y * 0.05 + seed)));
	return r;
}
uint64_t UploadHash(const Rgba& img)
{
	const std::vector<uint8_t> b = UploadBytes(img);
	return UiArtFmt::HashRows(b.data(), (uint32_t)img.w * 4, (uint32_t)img.w, (uint32_t)img.h);
}

void TestAreaDownExact()
{
	// a 4 x 4 checker (the K = 2 image of a 2 x 2 texture) to 3 x 3: texel j covers [4j/3, 4(j+1)/3)
	Rgba ck = MakeImg(4, 4);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x)
		{
			const float v = ((x + y) & 1) ? 255.0f : 0.0f;
			SetPx(ck, x, y, v, v, v, 255.0f);
		}
	const Rgba d = AreaDownCells(ck, std::vector<Cell>(), 2, 3, 3);
	CHECK(d.w == 3 && d.h == 3 && d.px.size() == 36);
	if (d.px.size() != 36) return;
	// exact overlap means, by hand: (0,0) sees white with weights 1/3 + 1/3 of a total 16/9, i.e. 6/16; (2,0) sees 1 + 1/9, i.e.
	// 10/16; every texel with a middle third on either axis sees 8/16
	const int sixteenths[3][3] = {{6, 8, 10}, {8, 8, 8}, {10, 8, 6}};  // [y][x]
	double worst = 0;
	for (int y = 0; y < 3; ++y)
		for (int x = 0; x < 3; ++x)
		{
			const double want = 255.0 * sixteenths[y][x] / 16.0;
			for (int c = 0; c < 3; ++c) worst = std::max(worst, fabs(Px(d, x, y)[c] - want));
			worst = std::max(worst, fabs(Px(d, x, y)[3] - 255.0));
		}
	CHECK(worst < 1e-3);
	// with two 1 px cells, texel (1,0) has its centre at 1x x = 1.0 (the right cell): its footprint is cut to [2, 2.667), so it sees
	// only column 2, white in row 1 with weight 1/3 of 1: 255 / 4; without the cells it is 127.5
	std::vector<Cell> two;
	two.push_back(Cell{0, 0, 1, 2});
	two.push_back(Cell{1, 0, 1, 2});
	const Rgba e = AreaDownCells(ck, two, 2, 3, 3);
	CHECK(fabs(Px(e, 1, 0)[0] - 63.75) < 1e-3 && fabs(Px(e, 0, 0)[0] - 95.625) < 1e-3);
	bool threw = false;
	try
	{
		AreaDownCells(MakeImg(5, 4), std::vector<Cell>(), 2, 3, 3);  // not a whole 2 x
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
	// the output cell edges: the texel whose centre falls on an edge belongs to the right-hand cell
	CHECK(OutEdge(45, 90, 150) == 67 && OutEdge(90, 90, 150) == 135 && OutEdge(0, 90, 150) == 0 && OutEdge(8, 24, 125) == 10);
	CHECK(OutEdge(3, 3, 150) == 5 && OutEdge(3, 10, 125) == 4);
}

void TestFractionalCellsNoBlend()
{
	// two 45 px cells, red and blue, at 1.5x: 135 wide; the cell edge falls at 67.5
	Rgba s = MakeImg(90, 4);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 90; ++x)
			if (x < 45)
				SetPx(s, x, y, 255, 0, 0, 255);
			else
				SetPx(s, x, y, 0, 0, 255, 255);
	std::vector<Cell> cells;
	cells.push_back(Cell{0, 0, 45, 4});
	cells.push_back(Cell{45, 0, 45, 4});
	const Rgba kx = UpscaleCells(s, cells, 2);
	const Rgba o = AreaDownCells(kx, cells, 2, 135, 6);
	CHECK(o.w == 135 && o.h == 6);
	if (o.w != 135 || o.h != 6) return;
	auto red = [&](int x, int y) {
		const float* p = Px(o, x, y);
		return fabs(p[0] - 255) < 1e-3 && fabs(p[1]) < 1e-3 && fabs(p[2]) < 1e-3 && fabs(p[3] - 255) < 1e-3;
	};
	auto blue = [&](int x, int y) {
		const float* p = Px(o, x, y);
		return fabs(p[0]) < 1e-3 && fabs(p[1]) < 1e-3 && fabs(p[2] - 255) < 1e-3 && fabs(p[3] - 255) < 1e-3;
	};
	bool pure = true;
	for (int y = 0; y < 6; ++y)
		for (int x = 0; x < 135; ++x) pure = pure && (red(x, y) || blue(x, y));
	CHECK(pure);
	CHECK(red(66, 0) && blue(67, 0) && blue(67, 5) && blue(68, 0));
	// negative: without cells the edge texel blends
	const Rgba blended = AreaDownCells(kx, std::vector<Cell>(), 2, 135, 6);
	CHECK(Px(blended, 67, 0)[0] > 1 && Px(blended, 67, 0)[2] > 1);
}

void TestGameLargerExactAndDown()
{
	// a 64 px atlas (2 x 1) and a synthetic 128 px "larger" atlas of the same layout
	const Rgba a64 = Smooth(128, 64, 1), a128 = Smooth(256, 128, 2);
	std::vector<Cell> c64, c128, out96;
	c64.push_back(Cell{0, 0, 64, 64});
	c64.push_back(Cell{64, 0, 64, 64});
	c128.push_back(Cell{0, 0, 128, 128});
	c128.push_back(Cell{128, 0, 128, 128});
	out96.push_back(Cell{0, 0, 96, 96});
	out96.push_back(Cell{96, 0, 96, 96});
	Made m;
	CHECK(MakeSize(a64, c64, &a128, &c128, 200, NULL, m) && m.how == "game larger" && m.outW == 256 && m.outH == 128 &&
	      m.bytes == UploadBytes(a128));
	Made m2;
	CHECK(MakeSize(a64, c64, &a128, &c128, 150, NULL, m2) && m2.how == "game larger" && m2.outW == 192 && m2.outH == 96);
	CHECK(OutCells(c64, 150, 128, 64).size() == 2 && OutCells(c64, 150, 128, 64)[1].x == 96 && OutCells(c64, 150, 128, 64)[1].w == 96);
	Rgba pmL = a128;
	Premultiply(pmL);
	Rgba b = BicubicDownCells(pmL, c128, out96, 192, 96);
	CHECK(b.w == 192 && b.h == 96);
	Unpremultiply(b, out96);
	CHECK(m2.bytes == UploadBytes(b));
	// the larger copy is smaller than 2.5x: the upscale
	Made m3;
	CHECK(MakeSize(a64, c64, &a128, &c128, 250, NULL, m3) && m3.how == "upscale" && m3.outW == 320 && m3.outH == 160);
	// the bicubic's ringing is clamped: 0..255 and colour <= alpha, on hard stripes under a hard alpha step
	Rgba hard = MakeImg(64, 64);
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x) SetPx(hard, x, y, (x / 3) & 1 ? 255.0f : 0.0f, 255, 0, x < 30 ? 255.0f : (y < 20 ? 0.0f : 40.0f));
	Premultiply(hard);
	const Rgba hb = BicubicDownCells(hard, std::vector<Cell>(), std::vector<Cell>(), 40, 40);
	bool inRange = true;
	for (size_t i = 0; i < hb.px.size(); i += 4)
		for (int c = 0; c < 4; ++c)
			inRange = inRange && hb.px[i + (size_t)c] >= 0.0f && hb.px[i + (size_t)c] <= 255.0f && (c == 3 || hb.px[i + (size_t)c] <= hb.px[i + 3]);
	CHECK(inRange);
	bool threw = false;
	try
	{
		BicubicDownCells(pmL, c128, std::vector<Cell>(1, Cell{0, 0, 96, 96}), 192, 96);  // cell lists of different lengths
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
}

void TestCheckFallback()
{
	const Rgba g = Smooth(16, 16, 3);
	Made m;
	CHECK(!MakeSize(g, std::vector<Cell>(), NULL, NULL, 150, NULL, m, 0.0) && m.how == "check failed");
	Made ok;
	CHECK(MakeSize(g, std::vector<Cell>(), NULL, NULL, 150, NULL, ok) && ok.how == "upscale" && ok.outW == 24 && ok.outH == 24 &&
	      ok.bytes.size() == 24 * 24 * 4);
	// the shared K x image gives the same bytes; one of another K is refused
	const Rgba kx = UpscaleCells(g, std::vector<Cell>(), 2);
	Made c;
	CHECK(MakeSize(g, std::vector<Cell>(), NULL, NULL, 150, &kx, c) && c.bytes == ok.bytes);
	bool threw = false;
	try
	{
		MakeSize(g, std::vector<Cell>(), NULL, NULL, 300, &kx, c);
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
	// a hard edge inside one cell at 1.5x is made: the check is of the K x synthesis (shrinking the 1.5x image back to 1x could not
	// return an edge that falls inside a texel)
	Rgba edge = MakeImg(9, 6);
	for (int y = 0; y < 6; ++y)
		for (int x = 0; x < 9; ++x) SetPx(edge, x, y, x < 3 ? 255.0f : 0.0f, 0, x < 3 ? 0.0f : 255.0f, 255);
	Made e;
	CHECK(MakeSize(edge, std::vector<Cell>(), NULL, NULL, 150, NULL, e) && e.how == "upscale" && e.outW == 14 && e.outH == 9);
	// whole sizes too
	Made m2, m3;
	CHECK(MakeSize(g, std::vector<Cell>(), NULL, NULL, 200, NULL, m2) && m2.how == "upscale" && m2.outW == 32);
	CHECK(MakeSize(g, std::vector<Cell>(), NULL, NULL, 300, NULL, m3) && m3.how == "upscale" && m3.outW == 48);
}

void TestGameLargerNotChecked()
{
	// the larger art differs from the 1x art by 4 levels (nearest 2x, +4): authored art is used as it is, even with checkTol = 0
	const Rgba s = Smooth(32, 32, 4);
	Rgba L = MakeImg(64, 64);
	for (int y = 0; y < 64; ++y)
		for (int x = 0; x < 64; ++x)
		{
			const float* p = Px(s, x / 2, y / 2);
			SetPx(L, x, y, p[0] + 4, p[1] + 4, p[2] + 4, p[3]);
		}
	const std::vector<Cell> cs(1, Cell{0, 0, 32, 32}), cl(1, Cell{0, 0, 64, 64});
	Made m;
	CHECK(MakeSize(s, cs, &L, &cl, 200, NULL, m, 0.0) && m.how == "game larger" && m.bytes == UploadBytes(L));
	// negative: the same 1x art upscaled is checked and fails at checkTol = 0
	CHECK(!MakeSize(s, cs, NULL, NULL, 200, NULL, m, 0.0) && m.how == "check failed");
}

void TestNoGainFlat()
{
	Rgba f = MakeImg(8, 8);
	for (int y = 0; y < 8; ++y)
		for (int x = 0; x < 8; ++x) SetPx(f, x, y, 40, 90, 200, 255);
	Made m;
	CHECK(!MakeSize(f, std::vector<Cell>(), NULL, NULL, 200, NULL, m) && m.how == "no gain");
	CHECK(!MakeSize(f, std::vector<Cell>(), NULL, NULL, 125, NULL, m) && m.how == "no gain");
	// negative: smooth art gains
	CHECK(MakeSize(Smooth(8, 8, 5), std::vector<Cell>(), NULL, NULL, 200, NULL, m) && m.how == "upscale");
	// NearestBytes: 2 x 1 to 3 x 1 takes source 0, 0 (centre 0.5 * 2 / 3 < 1)... j = 1: 1.5 * 2 / 3 = 1.0 -> 1
	const std::vector<uint8_t> two = {1, 2, 3, 4, 5, 6, 7, 8};
	const std::vector<uint8_t> three = NearestBytes(two, 2, 1, 3, 1);
	CHECK(three == std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8, 5, 6, 7, 8}));
}

// Reads a store: the index and every record's file; false when any of it is malformed.
struct Store
{
	UiArtFmt::IndexHeader h;
	std::vector<UiArtFmt::IndexRecord> recs;
	std::vector<Bytes> payload;  // parallel to recs, the decoded levels (raw RGBA, whatever the file's codec)
	size_t codec0 = 0, codec1 = 0;  // files of each codec
};
// Cabinet.dll as the compositor loads it (Windows 8 and later: always there on the machines the tests run on)
const UiArtCodec::Api* SystemCodec()
{
	static UiArtCodec::Api a;
	static const bool ok = UiArtCodec::LoadSystem(&a);
	return ok ? &a : NULL;
}
bool ReadStore(const std::wstring& out, int pct, Store& s)
{
	const std::wstring dir = out + L"\\ui-art\\" + std::to_wstring(pct);
	Bytes idx;
	if (!ReadAll(dir + L"\\index.bin", idx)) return false;
	const UiArtFmt::IndexRecord* r = NULL;
	const char* why = NULL;
	if (!UiArtFmt::ParseIndex(idx.data(), idx.size(), &s.h, &r, &why) || (int)s.h.pct != pct) return false;
	s.recs.assign(r, r + s.h.count);
	s.payload.clear();
	for (size_t i = 0; i < s.recs.size(); ++i)
	{
		char name[48];
		UiArtFmt::FileName(name, s.recs[i].hash, s.recs[i].w, s.recs[i].h);
		Bytes f;
		if (!ReadAll(dir + L"\\" + std::wstring(name, name + strlen(name)), f)) return false;
		UiArtFmt::FileHeader fh;
		if (!UiArtFmt::ParseFileHeader(f.data(), f.size(), s.recs[i], &fh, &why)) return false;
		// a mipped record's file holds the output's whole chain (ParseFileHeader checks the level count against the record)
		if (!UiArtFmt::IsArtFormat(s.recs[i].format) || fh.levels != (s.recs[i].mips > 1 ? UiArtFmt::ChainLevels(fh.outW, fh.outH) : 1u) ||
		    fh.outW != UiArtFmt::OutSize(s.recs[i].w, pct) || fh.outH != UiArtFmt::OutSize(s.recs[i].h, pct))
			return false;
		Bytes raw((size_t)UiArtFmt::ChainBytes(fh.outW, fh.outH, fh.levels)), scratch(fh.codec == 1 ? raw.size() : 0);
		if (!UiArtCodec::DecodeBody(SystemCodec(), fh, f.data() + sizeof fh, f.size() - sizeof fh, raw.data(), scratch.data(), &why)) return false;
		++(fh.codec == 1 ? s.codec1 : s.codec0);
		s.payload.push_back(raw);
	}
	return true;
}
const Bytes* PayloadOf(const Store& s, uint64_t hash, uint32_t w, uint32_t h)
{
	for (size_t i = 0; i < s.recs.size(); ++i)
		if (s.recs[i].hash == hash && s.recs[i].w == w && s.recs[i].h == h) return &s.payload[i];
	return NULL;
}
size_t ListedFiles(const std::wstring& out)
{
	Bytes ft;
	if (!ReadAll(out + L"\\files.txt", ft)) return 0;
	return (size_t)std::count(ft.begin(), ft.end(), '\n');
}

// ---- codec 1 (Task 22): the filter, the codec round trip, the store writer's choice and its check ----
Bytes Lcg(size_t n, uint32_t seed)
{
	Bytes b(n);
	uint32_t x = seed * 2654435761u + 1;
	for (size_t i = 0; i < n; ++i)
	{
		x = x * 1664525u + 1013904223u;
		b[i] = (uint8_t)(x >> 24);
	}
	return b;
}
// a smooth w x h chain: each level a gentle gradient with an alpha ramp
Bytes SmoothChain(uint32_t w, uint32_t h, uint32_t levels)
{
	Bytes b;
	for (uint32_t l = 0; l < levels; ++l)
	{
		const uint32_t lw = std::max(1u, w >> l), lh = std::max(1u, h >> l);
		for (uint32_t y = 0; y < lh; ++y)
			for (uint32_t x = 0; x < lw; ++x)
			{
				b.push_back((uint8_t)(x * 255 / lw));
				b.push_back((uint8_t)(y * 255 / lh));
				b.push_back((uint8_t)((x + y) * 127 / (lw + lh)));
				b.push_back((uint8_t)(255 - x * 64 / lw));
			}
	}
	return b;
}
bool FilterRoundTrips(const Bytes& raw, uint32_t w, uint32_t h, uint32_t levels)
{
	if ((uint64_t)raw.size() != UiArtFmt::ChainBytes(w, h, levels)) return false;
	Bytes f(raw.size(), 0xcd), back(raw.size(), 0xab);
	UiArtFmt::FilterLevels(raw.data(), f.data(), w, h, levels);
	UiArtFmt::UnfilterLevels(f.data(), back.data(), w, h, levels);
	return back == raw;
}

void TestFilterPure()
{
	using namespace UiArtFmt;
	CHECK(ChainBytes(24, 24, 5) == (576 + 144 + 36 + 9 + 1) * 4 && ChainBytes(5, 3, 1) == 60 && ChainBytes(5, 3, 0) == 0);
	// golden: the byte layout of codec 1's filter, pinned (one 2 x 2 level; a 2 x 1 chain of 2 levels)
	{
		const uint8_t px[16] = {10, 20, 30, 40, 15, 18, 30, 50, 0, 255, 1, 2, 1, 0, 1, 2};
		const uint8_t want[16] = {10, 5, 0, 1, 20, 254, 255, 1, 30, 0, 1, 0, 40, 10, 2, 0};
		uint8_t got[16] = {}, back[16] = {};
		FilterLevels(px, got, 2, 2, 1);
		CHECK(memcmp(got, want, 16) == 0);
		UnfilterLevels(want, back, 2, 2, 1);
		CHECK(memcmp(back, px, 16) == 0);
		const uint8_t cpx[12] = {1, 2, 3, 4, 5, 7, 9, 11, 100, 101, 102, 103};
		const uint8_t cwant[12] = {1, 4, 2, 5, 3, 6, 4, 7, 100, 101, 102, 103};
		uint8_t cgot[12] = {};
		FilterLevels(cpx, cgot, 2, 1, 2);
		CHECK(memcmp(cgot, cwant, 12) == 0);
	}
	// round trips: 1x1, 1xN, Nx1, odd sizes, full chains down to 1x1, random bytes and constant images
	const uint32_t dims[][2] = {{1, 1}, {1, 7}, {7, 1}, {5, 3}, {13, 9}, {64, 3}, {3, 64}, {33, 17}};
	uint32_t seed = 1;
	for (const auto& d : dims)
	{
		const uint32_t chain = ChainLevels(d[0], d[1]);
		for (uint32_t levels : {1u, chain})
		{
			const size_t n = (size_t)ChainBytes(d[0], d[1], levels);
			CHECK(FilterRoundTrips(Lcg(n, seed++), d[0], d[1], levels));
			CHECK(FilterRoundTrips(Bytes(n, 0x7f), d[0], d[1], levels));
			CHECK(FilterRoundTrips(SmoothChain(d[0], d[1], levels), d[0], d[1], levels));
		}
	}
	// a constant image filters to its value in each plane's first column and zeros elsewhere
	{
		Bytes c(4 * 3 * 4);
		for (size_t i = 0; i < c.size(); ++i) c[i] = (uint8_t)(10 + i % 4);
		Bytes f(c.size());
		FilterLevels(c.data(), f.data(), 4, 3, 1);
		bool ok = true;
		for (int p = 0; p < 4; ++p)
			for (int y = 0; y < 3; ++y)
				for (int x = 0; x < 4; ++x) ok = ok && f[(size_t)p * 12 + (size_t)y * 4 + x] == (x ? 0 : 10 + p);
		CHECK(ok);
	}
}

void TestCodec1()
{
	const UiArtCodec::Api* api = SystemCodec();
	CHECK(api != NULL && UiArtCodec::CanEncode(api));
	if (!api) return;
	// a smooth chain: codec 1, more than 3x smaller, and the reader's decode gives exactly the same bytes
	const uint32_t w = 300, h = 200, levels = UiArtFmt::ChainLevels(w, h);
	const Bytes raw = SmoothChain(w, h, levels);
	Bytes stream;
	CHECK(UiArtCodec::Encode(api, raw.data(), raw.size(), w, h, levels, &stream) == UiArtCodec::ENC_CODEC1);
	CHECK(!stream.empty() && stream.size() * 3 < raw.size());
	UiArtFmt::FileHeader f;
	memset(&f, 0, sizeof f);
	f.outW = w; f.outH = h; f.codec = 1; f.levels = (uint16_t)levels; f.storedBytes = (uint32_t)(stream.size() - UiArtFmt::kStreamCheckBytes);
	Bytes back(raw.size()), scratch(raw.size());
	const char* why = NULL;
	CHECK(UiArtCodec::DecodeBody(api, f, stream.data(), stream.size(), back.data(), scratch.data(), &why) && back == raw);
	// the stream's check: pinned (FNV-1a 32), and any one flipped byte of the stream is refused before it is decompressed
	const uint8_t a1[1] = {'a'};
	CHECK(UiArtFmt::StreamCheck(a1, 0) == 0x811c9dc5u && UiArtFmt::StreamCheck(a1, 1) == 0xe40c292cu);
	bool allRefused = true;
	for (size_t i = 0; i < stream.size(); i += 1 + stream.size() / 97)
	{
		Bytes bad = stream;
		bad[i] ^= 0x01;
		allRefused = allRefused && !UiArtCodec::DecodeBody(api, f, bad.data(), bad.size(), back.data(), scratch.data(), &why);
	}
	CHECK(allRefused);
	// the filtered body round-trips through Compress / Decompress byte for byte
	Bytes filtered(raw.size()), packed(raw.size()), unpacked(raw.size());
	UiArtFmt::FilterLevels(raw.data(), filtered.data(), w, h, levels);
	const size_t n = UiArtCodec::Compress(*api, filtered.data(), filtered.size(), packed.data(), packed.size());
	CHECK(n > 0 && UiArtCodec::Decompress(*api, packed.data(), n, unpacked.data(), unpacked.size()) && unpacked == filtered);
	// incompressible random bytes: not smaller, so codec 0
	const Bytes noise = Lcg((size_t)UiArtFmt::ChainBytes(64, 64, 1), 77);
	CHECK(UiArtCodec::Encode(api, noise.data(), noise.size(), 64, 64, 1, &stream) == UiArtCodec::ENC_NOT_SMALLER && stream.empty());
	// no compressor
	UiArtCodec::Api none;
	memset(&none, 0, sizeof none);
	CHECK(UiArtCodec::Encode(&none, raw.data(), raw.size(), w, h, levels, &stream) == UiArtCodec::ENC_NO_CODEC);
	CHECK(UiArtCodec::Encode(NULL, raw.data(), raw.size(), w, h, levels, &stream) == UiArtCodec::ENC_NO_CODEC);
}

// a decompressor that decodes and then damages one byte: every codec-1 check fails
UiArtCodec::CodeFn g_realDecompress;
BOOL WINAPI DamagingDecompress(void* hnd, const void* in, SIZE_T inBytes, void* out, SIZE_T outBytes, SIZE_T* outData)
{
	const BOOL ok = g_realDecompress(hnd, in, inBytes, out, outBytes, outData);
	if (ok && outBytes) static_cast<uint8_t*>(out)[outBytes / 2] ^= 0x20;
	return ok;
}

void TestStoreWriterCodec1()
{
	const UiArtCodec::Api* api = SystemCodec();
	CHECK(api != NULL);
	if (!api) return;
	using namespace UiArtFmt;
	const int pct = 200;
	const std::wstring base = g_scratch + L"\\codec1 ü";
	CHECK(MakeDirs(base));
	// a smooth 1-mip record, a smooth mipped one and a random one (incompressible: codec 0)
	const IndexRecord smooth = V2Rec(1, 60, 40, 27, 1, pct), mipped = V2Rec(2, 60, 40, 76, 6, pct), noisy = V2Rec(3, 32, 32, 27, 1, pct);
	const uint32_t mlv = ChainLevels(mipped.outW, mipped.outH);
	const Bytes rs = SmoothChain(smooth.outW, smooth.outH, 1), rm = SmoothChain(mipped.outW, mipped.outH, mlv),
	            rn = Lcg((size_t)ChainBytes(noisy.outW, noisy.outH, 1), 5);
	{
		OutputWriter w(base + L"\\out", -1);
		StoreWriter sw(w, { pct });  // the default: codec 1, Cabinet.dll from System32
		sw.Add(pct, smooth, rs);
		sw.Add(pct, mipped, rm);
		sw.Add(pct, noisy, rn);
		sw.Finish();
		const StoreWriter::Stats st = sw.StatsOf(pct);
		CHECK(st.codec1 == 2 && st.codec0 == 1 && st.raw == rs.size() + rm.size() + rn.size() && st.stored < st.raw && sw.CheckFailures() == 0);
		w.Commit();
	}
	Store s;
	CHECK(ReadStore(base + L"\\out", pct, s) && s.codec1 == 2 && s.codec0 == 1);
	const Bytes* ps = PayloadOf(s, 1, 60, 40);
	const Bytes* pm = PayloadOf(s, 2, 60, 40);
	const Bytes* pn = PayloadOf(s, 3, 32, 32);
	CHECK(ps && *ps == rs && pm && *pm == rm && pn && *pn == rn);
	Bytes fn;
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\0000000000000003_32x32.uia", fn) && fn.size() == 32 + rn.size() && fn[24] == 0);   // codec 0, raw
	Bytes fs;
	FileHeader fh;
	const char* why = NULL;
	CHECK(ReadAll(base + L"\\out\\ui-art\\200\\0000000000000001_60x40.uia", fs) && ParseFileHeader(fs.data(), fs.size(), smooth, &fh, &why) &&
	      fh.codec == 1 && fh.storedBytes == fs.size() - 32 - UiArtFmt::kStreamCheckBytes && fs.size() * 3 < rs.size());

	// the check before writing: a decoder that damages its output makes every codec-1 file a check failure, written as codec 0
	UiArtCodec::Api bad = *api;
	g_realDecompress = api->decompress;
	bad.decompress = DamagingDecompress;
	{
		OutputWriter w(base + L"\\bad", -1);
		StoreWriter sw(w, { pct }, 1, &bad);
		sw.Add(pct, smooth, rs);
		sw.Add(pct, noisy, rn);
		sw.Finish();
		CHECK(sw.CheckFailures() == 1 && sw.StatsOf(pct).codec1 == 0 && sw.StatsOf(pct).codec0 == 2);
		CHECK(sw.Notes().size() == 1 && sw.Notes()[0].find("store check failed") != std::string::npos);
		w.Commit();
	}
	Store sb;
	CHECK(ReadStore(base + L"\\bad", pct, sb) && sb.codec1 == 0 && sb.codec0 == 2 && PayloadOf(sb, 1, 60, 40) && *PayloadOf(sb, 1, 60, 40) == rs);
	// Cabinet missing: every file codec 0, one note, no check failure
	UiArtCodec::Api none;
	memset(&none, 0, sizeof none);
	{
		OutputWriter w(base + L"\\none", -1);
		StoreWriter sw(w, { pct }, 1, &none);
		sw.Add(pct, smooth, rs);
		sw.Finish();
		CHECK(sw.CheckFailures() == 0 && sw.StatsOf(pct).codec0 == 1 && sw.Notes().size() == 1 &&
		      sw.Notes()[0].find("codec 1 unavailable") != std::string::npos);
		w.Commit();
	}
}

void TestStoresRoundTrip()
{
	const std::wstring base = g_scratch + L"\\stores \u00fc";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a.dds twice: two mods, different art
	const Rgba va = Smooth(16, 16, 5), vb = Smooth(16, 16, 6);
	CHECK(MakeDirs(si.mods + L"\\Mod A\\Art") && WriteFileBytes(si.mods + L"\\Mod A\\Art\\a.dds", WriteUntaggedA8R8G8B8(va)));
	CHECK(MakeDirs(si.mods + L"\\Mod B\\Art") && WriteFileBytes(si.mods + L"\\Mod B\\Art\\a.dds", WriteUntaggedA8R8G8B8(vb)));
	CHECK(NameInLua(si, "a.dds"));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {125, 150, 300};
	a.threads = 2;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("error") == std::string::npos);
	const uint64_t ha = UploadHash(va), hb = UploadHash(vb);
	size_t total = 0;
	for (size_t k = 0; k < a.sizes.size(); ++k)
	{
		Store s;
		const bool read = ReadStore(a.out, a.sizes[k], s);
		CHECK(read && !s.recs.empty());
		total += s.recs.size();
		const Bytes* pa = PayloadOf(s, ha, 16, 16);
		const Bytes* pb = PayloadOf(s, hb, 16, 16);
		CHECK(pa && pb && *pa != *pb);
		CHECK(s.codec1 > 0);  // Task 22: the generator writes codec 1 by default, and the reader decodes it to the same levels
	}
	CHECK(log.find("store check failures: 0\n") != std::string::npos);
	CHECK(ListedFiles(a.out) == total + 3 + 3);  // + the package's three files
	// the 64 px atlas has its 128 px copy: made from it at 125 and 150 (2x and over), by the upscale at 300
	CHECK(log.find("at 125: made, game larger: 1\n") != std::string::npos && log.find("at 150: made, game larger: 1\n") != std::string::npos);
	CHECK(log.find("at 300: made, game larger") == std::string::npos);
	// negative: a store with a bad file fails ReadStore
	Store s125;
	CHECK(ReadStore(a.out, 125, s125) && !s125.recs.empty());
	if (!s125.recs.empty())
	{
		char name[48];
		UiArtFmt::FileName(name, s125.recs[0].hash, s125.recs[0].w, s125.recs[0].h);
		const std::wstring p = a.out + L"\\ui-art\\125\\" + std::wstring(name, name + strlen(name));
		Bytes f;
		CHECK(ReadAll(p, f) && WriteFileBytes(p, Bytes(f.begin(), f.end() - 4)));
		Store bad;
		CHECK(!ReadStore(a.out, 125, bad));
	}
}

void TestDuplicateKeys()
{
	const std::wstring base = g_scratch + L"\\dup";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 1;
	a.out = base + L"\\out plain";
	std::string log0;
	CHECK(RunGenerator(a, log0) == kExitOk);
	// tagged16.dds and tagged8.dds rebuild to the same image: one is a duplicate already
	CHECK(log0.find("excluded, duplicate: 1\n") != std::string::npos);
	// the same pixels from two more origins
	const Rgba d = Smooth(16, 16, 7);
	CHECK(MakeDirs(si.mods + L"\\Mod A\\Art") && WriteFileBytes(si.mods + L"\\Mod A\\Art\\dup.dds", WriteUntaggedA8R8G8B8(d)));
	CHECK(MakeDirs(si.mods + L"\\Mod B\\Art") && WriteFileBytes(si.mods + L"\\Mod B\\Art\\dup.dds", WriteUntaggedA8R8G8B8(d)));
	CHECK(NameInLua(si, "dup.dds"));
	a.out = base + L"\\out dup";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("excluded, duplicate: 2\n") != std::string::npos && log.find("unaccounted") == std::string::npos);
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	size_t n = 0;
	for (size_t i = 0; i < s.recs.size(); ++i) n += s.recs[i].hash == UploadHash(d) && s.recs[i].w == 16 ? 1 : 0;
	CHECK(n == 1);
	Store s0;
	CHECK(ReadStore(base + L"\\out plain", 200, s0) && s.recs.size() == s0.recs.size() + 1);
	CHECK(log.find("different cell metadata") == std::string::npos);
	// the 64 px atlas's pixels under another name (no table row, so no cells): kept first by name order, the atlas dropped, said so
	CHECK(MakeDirs(si.mods + L"\\Mod C\\Art") && WriteFileBytes(si.mods + L"\\Mod C\\Art\\copy64.dds", SynthAtlasDds(64)));
	CHECK(NameInLua(si, "dup.dds copy64.dds"));
	a.out = base + L"\\out meta";
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("excluded, duplicate: 3\n") != std::string::npos);
	const size_t at = log.find("duplicate with different cell metadata");
	CHECK(at != std::string::npos && log.find("copy64.dds", at) != std::string::npos && log.find("synthatlas64.dds", at) != std::string::npos);
}

void TestMemoryBudget()
{
	const std::wstring base = g_scratch + L"\\budget";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {150, 300};
	a.threads = 4;
	a.out = base + L"\\out wide";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("memory budget: ") != std::string::npos);
	a.out = base + L"\\out serial";
	a.memBudgetForTest = 1;
	std::string log1;
	CHECK(RunGenerator(a, log1) == kExitOk);
	CHECK(log1.find("memory budget: 1 bytes") != std::string::npos && log1.find("at most 1 textures at once") != std::string::npos);
	Bytes f1, f2;
	CHECK(ReadAll(base + L"\\out wide\\files.txt", f1) && ReadAll(base + L"\\out serial\\files.txt", f2) && f1 == f2 && !f1.empty());
}

// The log without what may differ between runs: times, the memory budget, the thread count, the textures in flight, peak memory.
std::string StableLog(const std::string& log)
{
	std::istringstream in(log);
	std::string line, out;
	while (std::getline(in, line))
	{
		if (line.compare(0, 14, "memory budget:") == 0 || line.compare(0, 8, "threads:") == 0 || line.compare(0, 12, "stage times:") == 0 ||
		    line.compare(0, 12, "peak memory:") == 0)
			continue;
		for (const char* cut : {" in ", "; total ", ", at most "})
		{
			const size_t at = line.find(cut);
			if (at != std::string::npos && (line.compare(0, 7, "opened ") == 0 || line.compare(0, 7, "loaded ") == 0 ||
			                                 line.compare(0, 5, "made ") == 0 || line.compare(0, 6, "wrote ") == 0))
				line.resize(at);
		}
		out += line + "\n";
	}
	return out;
}

void TestThreadsDeterministic()
{
	const std::wstring base = g_scratch + L"\\threads det";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// more textures than threads, of different costs, with duplicate pixels across mods (the first in name order is kept)
	CHECK(MakeDirs(si.mods + L"\\Mod A\\Art") && MakeDirs(si.mods + L"\\Mod B\\Art"));
	std::string names;
	for (int i = 0; i < 9; ++i)
	{
		const Rgba img = Smooth(8 + 7 * i, 6 + 5 * (8 - i), 20 + i);
		const std::wstring n = L"t" + std::to_wstring(i) + L".dds";
		CHECK(WriteFileBytes(si.mods + L"\\Mod A\\Art\\" + n, WriteUntaggedA8R8G8B8(img)));
		names += " t" + std::to_string(i) + ".dds";
		if (i % 3 == 0) CHECK(WriteFileBytes(si.mods + L"\\Mod B\\Art\\d" + n, WriteUntaggedA8R8G8B8(img)));
		if (i % 3 == 0) names += " dt" + std::to_string(i) + ".dds";
	}
	CHECK(NameInLua(si, names));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {125, 150, 200, 300};
	std::string logs[3];
	Bytes ft[3];
	const int threads[3] = {1, 4, 3};
	for (int k = 0; k < 3; ++k)
	{
		a.threads = threads[k];
		a.out = base + L"\\out " + std::to_wstring(threads[k]);
		CHECK(RunGenerator(a, logs[k]) == kExitOk);
		CHECK(ReadAll(a.out + L"\\files.txt", ft[k]) && !ft[k].empty());
	}
	CHECK(ft[0] == ft[1] && ft[0] == ft[2]);
	CHECK(StableLog(logs[0]) == StableLog(logs[1]) && StableLog(logs[0]) == StableLog(logs[2]));
	CHECK(logs[0].find("excluded, duplicate: 4\n") != std::string::npos);
	// negative: the comparison sees a changed output
	a.threads = 4;
	a.sizes = {125, 150, 200};
	a.out = base + L"\\out other";
	std::string other;
	Bytes fo;
	CHECK(RunGenerator(a, other) == kExitOk && ReadAll(a.out + L"\\files.txt", fo) && fo != ft[0] && StableLog(other) != StableLog(logs[0]));
	// the stage times and the peak memory are logged
	CHECK(logs[0].find("stage times: ") != std::string::npos && logs[0].find("peak memory: ") != std::string::npos);
}

void TestTooLargeForD3D11()
{
	const std::wstring base = g_scratch + L"\\toolarge";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// 5462 px wide: 10924 at 200, 16386 at 300 (over 16384)
	Rgba wide = MakeImg(5462, 2);
	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 5462; ++x) SetPx(wide, x, y, (float)((x % 32) * 8), 128, (float)((x % 16) * 16), 255);
	CHECK(MakeDirs(si.mods + L"\\Wide Mod\\Art") && WriteFileBytes(si.mods + L"\\Wide Mod\\Art\\wide.dds", WriteUntaggedA8R8G8B8(wide)));
	CHECK(NameInLua(si, "wide.dds"));
	const uint64_t hw = UploadHash(wide);
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200, 300};
	a.threads = 2;
	a.out = base + L"\\out both";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	Store s200, s300;
	CHECK(ReadStore(a.out, 200, s200) && PayloadOf(s200, hw, 5462, 2) != NULL);
	CHECK(ReadStore(a.out, 300, s300) && PayloadOf(s300, hw, 5462, 2) == NULL);
	CHECK(log.find("at 300: not made, too large for D3D11: 1") != std::string::npos);
	a.sizes = {300};
	a.out = base + L"\\out 300";
	CHECK(RunGenerator(a, log) == kExitOk && log.find("excluded, too large for D3D11: 1") != std::string::npos);
}


void TestColourWithinAlpha()
{
	// a dark opaque body with a light, semi-transparent, anti-aliased rim over transparency, in several hues
	Rgba img = MakeImg(32, 32);
	const double c = 15.5;
	for (int y = 0; y < 32; ++y)
		for (int x = 0; x < 32; ++x)
		{
			const double d = sqrt((x - c) * (x - c) + (y - c) * (y - c));
			const double body = std::min(std::max(8.0 - d, 0.0), 1.0), rim = std::min(std::max(12.5 - d, 0.0), 1.0);
			const double a = 255.0 * (body + (1 - body) * 0.45 * rim);
			const double hue = atan2(y - c, x - c);
			// body: dark blue-grey; rim: light gold to pale cyan around the circle
			const double rR = 250, rG = 200 + 40 * sin(hue), rB = 90 + 150 * (0.5 + 0.5 * cos(hue));
			const double wB = a > 0 ? 255.0 * body / a : 0;
			SetPx(img, x, y, (float)floor(wB * 30 + (1 - wB) * rR + 0.5), (float)floor(wB * 35 + (1 - wB) * rG + 0.5),
			      (float)floor(wB * 60 + (1 - wB) * rB + 0.5), (float)floor(a + 0.5));
		}
	Rgba pm = img;
	Premultiply(pm);
	for (int K = 2; K <= 3; ++K)
	{
		const Rgba out = UpscaleCells(img, std::vector<Cell>(), K);
		double over = 0;
		for (size_t i = 0; i < out.px.size(); i += 4)
			for (int ch = 0; ch < 3; ++ch) over = std::max(over, (double)out.px[i + (size_t)ch] - out.px[i + 3]);
		CHECK(over <= 1e-4);
		CHECK(MaxAbsDiff(BoxDown(out, K), pm) <= 1e-3);
		// negative: the estimate before Constrain does break colour <= alpha here, so the check is not vacuous
		const Rgba est = UpscaleK(pm, K);
		double estOver = 0;
		for (size_t i = 0; i < est.px.size(); i += 4)
			for (int ch = 0; ch < 3; ++ch) estOver = std::max(estOver, (double)est.px[i + (size_t)ch] - est.px[i + 3]);
		CHECK(estOver > 0.5);
	}
	// and so the 2x and 3x images pass the shrink-back check on their bytes
	Made m;
	CHECK(MakeSize(img, std::vector<Cell>(), NULL, NULL, 200, NULL, m, 1.0) && m.how == "upscale");
	CHECK(MakeSize(img, std::vector<Cell>(), NULL, NULL, 300, NULL, m, 1.0) && m.how == "upscale");
}

void TestThreeCellsAt125()
{
	// three 45 px cells at 125: 135 -> 169 wide. The output cell edges and the area filter's centre mapping agree: texel 112's centre
	// (112.5 * 135 / 169 = 89.87) is in the middle cell, and OutEdge(90) = 113 (pct / 100 would give 112); texel 56 (centre 45.13)
	// starts the middle cell
	const float col[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
	Rgba s = MakeImg(135, 3);
	std::vector<Cell> cells;
	for (int k = 0; k < 3; ++k)
	{
		cells.push_back(Cell{45 * k, 0, 45, 3});
		for (int y = 0; y < 3; ++y)
			for (int x = 45 * k; x < 45 * (k + 1); ++x) SetPx(s, x, y, col[k][0], col[k][1], col[k][2], 255);
	}
	const std::vector<Cell> oc = OutCells(cells, 125, 135, 3);
	CHECK(oc.size() == 3 && oc[0].x == 0 && oc[0].w == 56 && oc[1].x == 56 && oc[1].w == 57 && oc[2].x == 113 && oc[2].w == 56);
	CHECK(OutEdge(90, 135, 125) == 113 && OutEdge(45, 135, 125) == 56 && OutEdge(135, 135, 125) == 169);
	const Rgba kx = UpscaleCells(s, cells, 2);
	const Rgba o = AreaDownCells(kx, cells, 2, 169, 4);
	bool agree = true;
	for (int x = 0; x < 169; ++x)
	{
		const int k = x < oc[1].x ? 0 : (x < oc[2].x ? 1 : 2);
		const float* p = Px(o, x, 1);
		for (int ch = 0; ch < 3; ++ch) agree = agree && fabs(p[ch] - col[k][ch]) < 1e-3;
	}
	CHECK(agree);
	CHECK(fabs(Px(o, 112, 0)[1] - 255) < 1e-3 && fabs(Px(o, 113, 0)[2] - 255) < 1e-3);
}

void TestLargerBesideCandidate()
{
	const std::wstring base = g_scratch + L"\\larger beside";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a mod's own synthatlas64.dds (no 128 px file beside it) shadows the pack's, which has synthatlas128.dds beside it
	const Rgba modArt = Smooth(128, 64, 8);
	CHECK(MakeDirs(si.mods + L"\\Atlas Mod\\Art") && WriteFileBytes(si.mods + L"\\Atlas Mod\\Art\\synthatlas64.dds", WriteUntaggedA8R8G8B8(modArt)));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 2;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("at 200: made, game larger: 1\n") != std::string::npos);
	CHECK(log.find("larger copy synthatlas128.dds of ") != std::string::npos && log.find("not used: none beside it") != std::string::npos);
	Rgba pack64, pack128;
	std::string err;
	CHECK(LoadUiTexture(SynthAtlasDds(64), NULL, pack64, err) && LoadUiTexture(SynthAtlasDds(128), NULL, pack128, err));
	std::vector<Cell> cells;
	cells.push_back(Cell{0, 0, 64, 64});
	cells.push_back(Cell{64, 0, 64, 64});
	Made up;
	CHECK(MakeSize(modArt, cells, NULL, NULL, 200, NULL, up) && up.how == "upscale");
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	const Bytes* pp = PayloadOf(s, UploadHash(pack64), 128, 64);
	const Bytes* pm = PayloadOf(s, UploadHash(modArt), 128, 64);
	CHECK(pp && *pp == UploadBytes(pack128));  // the pack's variant: its own larger copy, "game larger"
	CHECK(pm && *pm == up.bytes);             // the mod's variant: the upscale, not the pack's larger art
}

// Task 28: an icon (a bar on a clear ground) and its "larger copy": the same icon at twice the size, or the icon on an opaque dark round
// backing (other art). Two cells of n px; the disc only in the second cell when discOnlyInCell1.
Rgba IconPair(int n, bool disc, bool discOnlyInCell1)
{
	Rgba r = MakeImg(2 * n, n);
	for (int k = 0; k < 2; ++k)
		for (int y = 0; y < n; ++y)
			for (int x = 0; x < n; ++x)
			{
				// a soft blob (smooth, so the upscale has something to gain over nearest replication), shaded across
				const double u = (x + 0.5) / n - 0.5, v = (y + 0.5) / n - 0.5;
				const double a = 255 * exp(-(u * u / (0.13 * 0.13) + v * v / (0.28 * 0.28)));
				const float R = (float)(180 + 70 * v), G = (float)(150 + 60 * u), B = (float)(40 + 30 * k);
				const bool onDisc = disc && (!discOnlyInCell1 || k == 1) && u * u + v * v < 0.42 * 0.42;
				const auto q = [](double c) { return (float)floor(c + 0.5); };  // whole values, as a file holds them
				if (onDisc)  // the blob over an opaque dark round backing
				{
					const double t = a / 255;
					SetPx(r, k * n + x, y, q(R * t + 10 * (1 - t)), q(G * t + 20 * (1 - t)), q(B * t + 70 * (1 - t)), 255);
				}
				else
					SetPx(r, k * n + x, y, q(R), q(G), q(B), q(a));
			}
	return r;
}

void TestLargerMismatch()
{
	const Rgba big = IconPair(64, false, false), small = IconPair(32, false, false);
	const std::vector<Cell> cs = {Cell{0, 0, 32, 32}, Cell{32, 0, 32, 32}}, cb = {Cell{0, 0, 64, 64}, Cell{64, 0, 64, 64}};
	size_t at = 99;
	const double same = LargerMismatch(small, cs, big, cb, &at);
	printf("  larger copy, same art: %.2f\n", same);
	CHECK(same <= kLargerMismatchMax);
	// the icon on a disc: far off, and the worst cell is named
	const double disc = LargerMismatch(small, cs, IconPair(64, true, false), cb, &at);
	printf("  larger copy on a disc: %.2f\n", disc);
	CHECK(disc > 2 * kLargerMismatchMax);
	const double one = LargerMismatch(small, cs, IconPair(64, true, true), cb, &at);
	CHECK(one > 2 * kLargerMismatchMax && at == 1);
	// the cells must pair up
	bool threw = false;
	try
	{
		LargerMismatch(small, cs, big, std::vector<Cell>(1, cb[0]));
	}
	catch (const std::invalid_argument&)
	{
		threw = true;
	}
	CHECK(threw);
}

// End to end: a mod ships SYNTH_ATLAS at both sizes, its 128 px copy the icons on discs. The 64 px atlas is upscaled, not taken from that
// copy, and the log says why; the pack's own pair (the same art) is still made from its larger copy.
void TestLargerNotTheSameArt()
{
	const std::wstring base = g_scratch + L"\\larger not same";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	const Rgba mod64 = IconPair(64, false, false), mod128 = IconPair(128, true, false);
	CHECK(MakeDirs(si.mods + L"\\Disc Mod\\Art") && WriteFileBytes(si.mods + L"\\Disc Mod\\Art\\synthatlas64.dds", WriteUntaggedA8R8G8B8(mod64)) &&
	      WriteFileBytes(si.mods + L"\\Disc Mod\\Art\\synthatlas128.dds", WriteUntaggedA8R8G8B8(mod128)));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 2;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("larger copy synthatlas128.dds of ") != std::string::npos && log.find("not the same art (") != std::string::npos);
	const std::vector<Cell> cells = {Cell{0, 0, 64, 64}, Cell{64, 0, 64, 64}};
	Made up;
	CHECK(MakeSize(mod64, cells, NULL, NULL, 200, NULL, up) && up.how == "upscale");
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	const Bytes* pm = PayloadOf(s, UploadHash(mod64), 128, 64);
	CHECK(pm && *pm == up.bytes);                 // the upscale of the mod's own 64 px art
	CHECK(pm && *pm != UploadBytes(mod128));      // not the disc art
	// the pack's pair, the same art at two sizes, still comes from its larger copy
	Rgba pack64, pack128;
	std::string err;
	CHECK(LoadUiTexture(SynthAtlasDds(64), NULL, pack64, err) && LoadUiTexture(SynthAtlasDds(128), NULL, pack128, err));
	const Bytes* pp = PayloadOf(s, UploadHash(pack64), 128, 64);
	CHECK(pp && *pp == UploadBytes(pack128));
}

void TestNotLoadable()
{
	const std::wstring base = g_scratch + L"\\not loadable";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a tile-tagged pack texture without its -index.dds (the pack winner: the package cannot copy it), named by a mod's Lua
	CHECK(WriteSynthPack(si.root + L"\\Resource\\DX9\\OtherTextures.fpk",
	                     {{"unlisted.dds", PlainDds(4, 4, 13)}, {"orphantag.dds", MakeDds(4, 4, 32, "BC002", Bytes(64, 77))}}));
	const std::string lua = "local t = 'orphantag.dds'\n";
	// in a UI folder: only interface Lua names textures (Task 20)
	CHECK(MakeDirs(si.mods + L"\\Tag Mod\\UI") && WriteFileBytes(si.mods + L"\\Tag Mod\\UI\\Orphan.lua", Bytes(lua.begin(), lua.end())));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 1;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("unaccounted") == std::string::npos);
	CHECK(log.find("excluded, not loadable (texture: tile-tagged (BC2) but its index texture is missing): 1\n") != std::string::npos);
	// noise art (PlainDds) is made at 200 now that colour <= alpha holds through the upscale
	Store s;
	Rgba pb;
	std::string err;
	CHECK(ReadStore(a.out, 200, s) && LoadUiTexture(PlainDds(4, 4, 2), NULL, pb, err) && PayloadOf(s, UploadHash(pb), 4, 4) != NULL);
	CHECK(log.find("check failed at 200") == std::string::npos);
}
// ---- the package of untagged copies (spec 5.4) ----
const std::wstring kPkgDir = L"\\VP64_HiDPI_Art";
std::string TextOfFile(const std::wstring& p)
{
	Bytes b;
	return ReadAll(p, b) ? std::string(b.begin(), b.end()) : std::string("(unreadable)");
}
GenArgs PkgArgs(const SynthInstall& si, const std::wstring& out)
{
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 1;
	a.out = out;
	return a;
}
// the logical image of name as the game's own file system resolves it today (no package)
bool LogicalOf(const SynthInstall& si, const std::string& name, Rgba& img)
{
	c5r::gamefs::GameFiles fs;
	std::string err;
	std::mutex lock;
	return OpenDiscovery(fs, si.root, std::vector<std::wstring>(), err) && LoadCandidate(fs, lock, name, 0, img, err);
}
// A BC002 atlas of 2 x 2 tiles of 2 px with its 8-bit index: the pack entries of a variant with the given seed.
void AddTaggedPair(std::vector<std::pair<std::string, Bytes> >& pack, const std::string& base, int seed)
{
	Bytes atlas, index;
	for (int i = 0; i < 64; ++i) atlas.push_back((uint8_t)(i * 7 + seed));
	for (int i = 0; i < 4; ++i) index.push_back((uint8_t)(3 - i));
	pack.push_back(std::make_pair(base + ".dds", MakeDds(4, 4, 32, "BC002", atlas)));
	pack.push_back(std::make_pair(base + "-index.dds", MakeDds(2, 2, 8, "", index)));
}
// A DLC package folder naming one pack of Resource/DX9 that holds a variant of tagged16 (seed) and of tagged8 (seed + 11).
bool AddTaggedDlc(const SynthInstall& si, const char* folder, const char* priority, int seed)
{
	std::vector<std::pair<std::string, Bytes> > pack;
	AddTaggedPair(pack, "tagged16", seed);
	AddTaggedPair(pack, "tagged8", seed + 11);
	const std::wstring dlc = si.root + L"\\Assets\\DLC\\" + std::wstring(folder, folder + strlen(folder));
	const std::string pk = std::string(folder) + "Tex.fpk";
	const std::string pkg = std::string("<?xml version=\"1.0\"?>\n<Civ5Package><Priority>") + priority + "</Priority><Paks><File>" + pk +
	                        "</File></Paks></Civ5Package>\n";
	return MakeDirs(dlc) && WriteSynthPack(si.root + L"\\Resource\\DX9\\" + std::wstring(pk.begin(), pk.end()), pack) &&
	       WriteFileBytes(dlc + L"\\" + std::wstring(folder, folder + strlen(folder)) + L".Civ5Pkg", Bytes(pkg.begin(), pkg.end()));
}

void TestPackageText()
{
	const std::wstring base = g_scratch + L"\\package text";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	const GenArgs a = PkgArgs(si, base + L"\\out");
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	const std::string t = TextOfFile(a.out + kPkgDir + L"\\VP64_HiDPI_Art_0.Civ5Pkg");
	CHECK(t.find("<GUID>{3b7e9d21-6a4f-4c88-b1d5-0e92f4a6c713}</GUID>") != std::string::npos);
	CHECK(t.find("<Directory>Art</Directory>") != std::string::npos);
	CHECK(t.find("<Priority>250</Priority>") != std::string::npos);
	CHECK(t.find("<UISkin name=\"Expansion2Primary\" set=\"Expansion2\" platform=\"Common\">") != std::string::npos);
	CHECK(t.find("<Value language=\"en_US\">VP64 sharper interface art</Value>") != std::string::npos);
	CHECK(t.find("<Value language=\"en_US\">Untagged copies of the game's interface atlases, made on this computer by the VP64 installer.</Value>") !=
	      std::string::npos);
	size_t lf = 0, crlf = 0;
	for (size_t i = 0; i < t.size(); ++i)
		if (t[i] == '\n')
		{
			++lf;
			crlf += i > 0 && t[i - 1] == '\r';
		}
	CHECK(lf > 5 && lf == crlf);
	// one package only
	CHECK(!Exists(a.out + kPkgDir + L"\\VP64_HiDPI_Art_1.Civ5Pkg"));
	// the files are listed in files.txt
	const std::string ft = TextOfFile(a.out + L"\\files.txt");
	CHECK(ft.find("VP64_HiDPI_Art/VP64_HiDPI_Art_0.Civ5Pkg\t") != std::string::npos && ft.find("VP64_HiDPI_Art/Art/tagged16.dds\t") != std::string::npos);
}

void TestPackageCopiesResolve()
{
	const std::wstring base = g_scratch + L"\\package resolve";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	const GenArgs a = PkgArgs(si, base + L"\\out");
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("unaccounted") == std::string::npos);
	c5r::gamefs::GameFiles::Options o;
	o.keepShadowed = true;
	o.extraPackageDirs.push_back(a.out + kPkgDir);
	c5r::gamefs::GameFiles fs;
	CHECK(fs.open(si.root, o).ok());
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	const char* names[2] = {"tagged16.dds", "tagged8.dds"};
	for (int k = 0; k < 2; ++k)
	{
		const std::string n = names[k];
		const std::vector<c5r::gamefs::GameFiles::Candidate> cs = fs.candidates(n);
		CHECK(cs.size() == 2 && cs[0].active && !cs[0].fromPak && cs[0].origin.find("VP64_HiDPI_Art") != std::string::npos && cs[1].fromPak);
		Bytes copy;
		Rgba got, want;
		std::string err;
		CHECK(fs.read(n, copy).ok() && Vp64Fonts::BlockTag(copy) == 0 && copy.size() == 128 + 4 * 4 * 4);  // untagged, 1x
		CHECK(LoadUiTexture(copy, NULL, got, err) && LogicalOf(si, n, want) && got.w == want.w && got.h == want.h && got.px == want.px);
		CHECK(want.w == 4 && PayloadOf(s, UploadHash(want), 4, 4) != NULL);  // the stores key on the copy's upload hash
	}
	// the untagged files of the install are not copied
	CHECK(!Exists(a.out + kPkgDir + L"\\Art\\plain_a.dds") && !Exists(a.out + kPkgDir + L"\\Art\\tagged16-index.dds"));
	CHECK(log.find("package: 2 copies") != std::string::npos);
}

void TestPackageLooseWins()
{
	const std::wstring base = g_scratch + L"\\package loose";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a mod's loose tagged16.dds wins over the pack's
	const Rgba modArt = Smooth(4, 4, 21);
	CHECK(MakeDirs(si.mods + L"\\Loose Mod\\Art") && WriteFileBytes(si.mods + L"\\Loose Mod\\Art\\tagged16.dds", WriteUntaggedA8R8G8B8(modArt)));
	const GenArgs a = PkgArgs(si, base + L"\\out");
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("unaccounted") == std::string::npos);
	CHECK(!Exists(a.out + kPkgDir + L"\\Art\\tagged16.dds") && Exists(a.out + kPkgDir + L"\\Art\\tagged8.dds"));
	CHECK(log.find("excluded, loose file wins: 1\n") != std::string::npos);
	CHECK(TextOfFile(a.out + L"\\files.txt").find("Art/tagged16.dds") == std::string::npos);
	// the mod's own file is made (the pack's tagged16 has the same image as its tagged8 in this install; both are checked below)
	Store s;
	CHECK(ReadStore(a.out, 200, s) && PayloadOf(s, UploadHash(modArt), 4, 4) != NULL);
	// the mod's tagged file instead: the pack's copy is dropped the same way, the mod's file is not in the package
	const SynthInstall si2 = MakeSynthInstall(base + L"\\install 2");
	CHECK(si2.ok && MakeDirs(si2.mods + L"\\Loose Mod\\Art"));
	std::vector<std::pair<std::string, Bytes> > two;
	AddTaggedPair(two, "tagged16", 5);
	AddTaggedPair(two, "tagged8", 9);
	for (size_t i = 0; i < two.size(); ++i)
		CHECK(WriteFileBytes(si2.mods + L"\\Loose Mod\\Art\\" + std::wstring(two[i].first.begin(), two[i].first.end()), two[i].second));
	GenArgs b = PkgArgs(si2, base + L"\\out 2");
	CHECK(RunGenerator(b, log) == kExitOk && log.find("unaccounted") == std::string::npos);
	// withdrawn before production: no record for the pack's art (the mod's tagged files are not in the package either)
	Rgba packArt;
	Store s2;
	CHECK(LogicalOf(si2, "tagged16.dds", packArt) && ReadStore(b.out, 200, s2) && PayloadOf(s2, UploadHash(packArt), 4, 4) == NULL);
	CHECK(log.find("excluded, loose file wins: 2\n") != std::string::npos && log.find("excluded, not in the package: 2\n") != std::string::npos);
	// nothing left to copy: no package folder at all, no entry of it in files.txt
	CHECK(!Exists(b.out + kPkgDir) && TextOfFile(b.out + L"\\files.txt").find("VP64_HiDPI_Art") == std::string::npos);
	CHECK(log.find("package: 0 copies") != std::string::npos);
}

void TestPackageShadowedVariant()
{
	const std::wstring base = g_scratch + L"\\package shadowed";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a DLC pack holds other tagged16.dds and tagged8.dds files and wins over the UITextures.fpk ones: the base variants are shadowed
	CHECK(AddTaggedDlc(si, "Shadow", "100", 33));
	const GenArgs a = PkgArgs(si, base + L"\\out");
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk && log.find("unaccounted") == std::string::npos);
	CHECK(log.find("excluded, not in the package: 2\n") != std::string::npos);
	CHECK(log.find("package: 2 copies, 2 tagged candidates not copied") != std::string::npos);
	std::vector<std::pair<std::string, Bytes> > pack;
	AddTaggedPair(pack, "tagged16", 33);
	AddTaggedPair(pack, "tagged8", 44);
	Rgba dlcArt, dlcArt8, baseArt, got;
	std::string err;
	Bytes idx = pack[1].second, idx8 = pack[3].second;
	CHECK(LoadUiTexture(pack[2].second, &idx8, dlcArt8, err));
	const SynthInstall si0 = MakeSynthInstall(base + L"\\install without the DLC");
	CHECK(si0.ok && LoadUiTexture(pack[0].second, &idx, dlcArt, err) && LogicalOf(si0, "tagged16.dds", baseArt));
	CHECK(dlcArt.px != baseArt.px);  // the winner today is the DLC's
	Bytes copy;
	CHECK(ReadAll(a.out + kPkgDir + L"\\Art\\tagged16.dds", copy) && LoadUiTexture(copy, NULL, got, err) && got.px == dlcArt.px);
	CHECK(ReadAll(a.out + kPkgDir + L"\\Art\\tagged8.dds", copy) && LoadUiTexture(copy, NULL, got, err) && got.px == dlcArt8.px);
	// store records for the copied variants only
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	CHECK(PayloadOf(s, UploadHash(dlcArt), 4, 4) != NULL && PayloadOf(s, UploadHash(dlcArt8), 4, 4) != NULL);
	CHECK(PayloadOf(s, UploadHash(baseArt), 4, 4) == NULL);
}

void TestPackageWouldNotWin()
{
	const std::wstring base = g_scratch + L"\\package not win";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// WritePackage copies tagged16 and tagged8; plain_a is claimed as a copy that was never written: the remounted install resolves it to
	// its pack entry, not to a copy
	OutputWriter w(base + L"\\out", -1);
	c5r::gamefs::GameFiles disc;
	std::string err;
	CHECK(OpenDiscovery(disc, si.root, std::vector<std::wstring>(), err));
	Candidate t16, ghost;
	t16.name = "tagged16.dds", t16.candIndex = 0, t16.origin = disc.candidates("tagged16.dds")[0].origin, t16.tagged = true, t16.largerSize = 0;
	ghost.name = "plain_a.dds", ghost.candIndex = 0, ghost.origin = disc.candidates("plain_a.dds")[0].origin, ghost.tagged = false, ghost.largerSize = 0;
	std::vector<Candidate> tagged(1, t16);
	std::vector<Exclusion> out;
	WritePackage(w, disc, tagged, out);
	CHECK(out.empty() && Exists(w.PartialDir() + kPkgDir + L"\\Art\\tagged16.dds"));
	std::vector<Candidate> copied;
	copied.push_back(t16);
	copied.push_back(ghost);
	CheckPackage(w, disc, si.root, std::vector<std::wstring>(), copied, out);
	CHECK(out.size() == 1 && out[0].name == "plain_a.dds" && out[0].reason == "package would not win" && out[0].origin == ghost.origin);
	CHECK(Exists(w.PartialDir() + kPkgDir + L"\\Art\\tagged16.dds"));
}

void TestPackageEdgeCases()
{
	const std::wstring base = g_scratch + L"\\package none";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	OutputWriter w(base + L"\\out", -1);
	c5r::gamefs::GameFiles disc;
	std::string err;
	CHECK(OpenDiscovery(disc, si.root, std::vector<std::wstring>(), err));
	Candidate c;
	c.name = "plain_a.dds", c.candIndex = 0, c.origin = disc.candidates("plain_a.dds")[0].origin, c.tagged = true, c.largerSize = 0;
	Candidate bad = c;
	bad.name = "n\xc3\xa4me.dds";
	std::vector<Candidate> tagged(1, c);
	tagged.push_back(bad);
	std::vector<Exclusion> out;
	WritePackage(w, disc, tagged, out);  // plain_a.dds is a pack entry but not tagged: it loads, so it is copied; the other name is not a usable file name
	CHECK(out.size() == 1 && out[0].name == bad.name && out[0].reason == "not in the package");
	// OutputWriter::Remove: the file, its record and its empty folders
	const size_t before = w.ListedCount();
	w.File("a/b/c.bin", Bytes(3, 1));
	w.File("a/d.bin", Bytes(3, 2));
	CHECK(w.ListedCount() == before + 2);
	w.Remove("a/b/c.bin");
	CHECK(!Exists(w.PartialDir() + L"\\a\\b") && Exists(w.PartialDir() + L"\\a\\d.bin") && w.ListedCount() == before + 1);
	w.Remove("a/b/c.bin");  // already gone: nothing
	w.Remove("a\\d.bin");
	CHECK(!Exists(w.PartialDir() + L"\\a") && w.ListedCount() == before);
	bool threw = false;
	try { w.Remove("../x"); } catch (const OutputError&) { threw = true; }
	CHECK(threw);
}

// ---- block-compressed art (spec 5.8 fix 2): the decoder, the load and its key, the candidates, the generator ----
void Put16(Bytes& o, uint16_t v)
{
	o.push_back((uint8_t)v);
	o.push_back((uint8_t)(v >> 8));
}
// A BC1 colour block: endpoints and 2-bit indices (pixel p = 4 y + x at bits 2p).
void Bc1Block(Bytes& o, uint16_t c0, uint16_t c1, uint32_t idx)
{
	Put16(o, c0);
	Put16(o, c1);
	for (int i = 0; i < 4; ++i) o.push_back((uint8_t)(idx >> (8 * i)));
}
// A BC3 alpha block: endpoints and 3-bit indices (pixel p at bits 3p of 48).
void Bc3AlphaBlock(Bytes& o, uint8_t a0, uint8_t a1, const int idx[16])
{
	o.push_back(a0);
	o.push_back(a1);
	uint64_t bits = 0;
	for (int p = 0; p < 16; ++p) bits |= (uint64_t)(idx[p] & 7) << (3 * p);
	for (int i = 0; i < 6; ++i) o.push_back((uint8_t)(bits >> (8 * i)));
}
// A FourCC DDS (cc "DXT1", "DXT3", "DXT5", ...) carrying blocks; mips: the header's mip count.
Bytes BcDds(int w, int h, const char* cc, const Bytes& blocks, uint32_t mips = 1)
{
	Bytes d = MakeFourCC(w, h, cc);
	d.resize(128);
	d.insert(d.end(), blocks.begin(), blocks.end());
	for (int i = 0; i < 4; ++i) d[28 + (size_t)i] = (uint8_t)(mips >> (8 * i));
	return d;
}
// A DX10 DDS of the given DXGI format with zero data.
Bytes Dx10Dds(int w, int h, uint32_t dxgi)
{
	Bytes d = MakeFourCC(w, h, "DX10");
	Bytes ext;
	const uint32_t f[5] = {dxgi, 3, 0, 1, 0};
	for (int i = 0; i < 5; ++i)
		for (int k = 0; k < 4; ++k) ext.push_back((uint8_t)(f[i] >> (8 * k)));
	d.insert(d.begin() + 128, ext.begin(), ext.end());
	return d;
}
bool PxIs(const std::vector<uint8_t>& o, int w, int x, int y, int r, int g, int b, int a)
{
	const size_t i = ((size_t)y * w + x) * 4;
	return o.size() >= i + 4 && o[i] == r && o[i + 1] == g && o[i + 2] == b && o[i + 3] == a;
}

void TestDecodeBc()
{
	std::vector<uint8_t> o;
	Bytes b;
	// BC1, four colours (c0 > c1): red and blue, row 0 takes indices 0, 1, 2, 3; thirds rounded to nearest
	Bc1Block(b, 0xF800, 0x001F, 0xE4);
	CHECK(DecodeBc(71, b.data(), 4, 4, o) && o.size() == 64);
	CHECK(PxIs(o, 4, 0, 0, 255, 0, 0, 255) && PxIs(o, 4, 1, 0, 0, 0, 255, 255) && PxIs(o, 4, 2, 0, 170, 0, 85, 255) &&
	      PxIs(o, 4, 3, 0, 85, 0, 170, 255) && PxIs(o, 4, 0, 3, 255, 0, 0, 255));
	// 5- and 6-bit expansion (bits replicated): 0x8410 is (132, 130, 132), 0x0841 is (8, 8, 8)
	b.clear();
	Bc1Block(b, 0x8410, 0x0841, 0xE4);
	CHECK(DecodeBc(70, b.data(), 4, 4, o) && PxIs(o, 4, 0, 0, 132, 130, 132, 255) && PxIs(o, 4, 1, 0, 8, 8, 8, 255) &&
	      PxIs(o, 4, 2, 0, 91, 89, 91, 255) && PxIs(o, 4, 3, 0, 49, 49, 49, 255));
	// BC1, three colours and transparent black (c0 < c1): the half way point rounds up
	b.clear();
	Bc1Block(b, 0x001F, 0xF800, 0xE4);
	CHECK(DecodeBc(72, b.data(), 4, 4, o) && PxIs(o, 4, 0, 0, 0, 0, 255, 255) && PxIs(o, 4, 1, 0, 255, 0, 0, 255) &&
	      PxIs(o, 4, 2, 0, 128, 0, 128, 255) && PxIs(o, 4, 3, 0, 0, 0, 0, 0));
	// c0 == c1 is the three-colour mode too
	b.clear();
	Bc1Block(b, 0x07E0, 0x07E0, 0xFF);
	CHECK(DecodeBc(71, b.data(), 4, 4, o) && PxIs(o, 4, 3, 0, 0, 0, 0, 0) && PxIs(o, 4, 0, 1, 0, 255, 0, 255));
	// BC2: explicit 4-bit alpha (pixel i: i * 17); its colours are always four (c0 < c1 here, index 3 is a colour)
	b.clear();
	for (int i = 0; i < 8; ++i) b.push_back((uint8_t)((2 * i) | ((2 * i + 1) << 4)));
	Bc1Block(b, 0x001F, 0xF800, 0xFFFFFFFFu);
	CHECK(DecodeBc(74, b.data(), 4, 4, o) && o.size() == 64);
	bool bc2 = o.size() == 64;
	for (int p = 0; bc2 && p < 16; ++p) bc2 = PxIs(o, 4, p % 4, p / 4, 170, 0, 85, p * 17);
	CHECK(bc2);
	// BC3, eight alpha steps (a0 > a1): pixel p takes index p % 8
	const int idx8[16] = {0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7};
	b.clear();
	Bc3AlphaBlock(b, 200, 10, idx8);
	Bc1Block(b, 0xFFFF, 0xFFFF, 0);
	const int want8[8] = {200, 10, 173, 146, 119, 91, 64, 37};
	bool bc3 = DecodeBc(77, b.data(), 4, 4, o) && o.size() == 64;
	for (int p = 0; bc3 && p < 16; ++p) bc3 = PxIs(o, 4, p % 4, p / 4, 255, 255, 255, want8[p % 8]);
	CHECK(bc3);
	// BC3, six alpha steps (a0 <= a1) with 0 and 255
	b.clear();
	Bc3AlphaBlock(b, 10, 200, idx8);
	Bc1Block(b, 0xFFFF, 0xFFFF, 0);
	const int want6[8] = {10, 200, 48, 86, 124, 162, 0, 255};
	bc3 = DecodeBc(76, b.data(), 4, 4, o) && o.size() == 64;
	for (int p = 0; bc3 && p < 16; ++p) bc3 = PxIs(o, 4, p % 4, p / 4, 255, 255, 255, want6[p % 8]);
	CHECK(bc3);
	// BC3's colour block ignores the three-colour mode (c0 < c1, index 3 is a colour)
	b.clear();
	Bc3AlphaBlock(b, 255, 255, idx8);
	Bc1Block(b, 0x001F, 0xF800, 0xFFFFFFFFu);
	CHECK(DecodeBc(78, b.data(), 4, 4, o) && PxIs(o, 4, 0, 0, 170, 0, 85, 255));
	// negatives: not BC1-BC3, an empty surface
	CHECK(!DecodeBc(98, b.data(), 4, 4, o));
	CHECK(!DecodeBc(27, b.data(), 4, 4, o));
	CHECK(!DecodeBc(76, b.data(), 0, 4, o) && !DecodeBc(76, b.data(), 4, 0, o));
}

void TestDecodeBcPartialBlocks()
{
	// 6 x 6 BC1: 2 x 2 blocks, each one colour; the right and bottom blocks are cut to 2 px
	Bytes b;
	const uint16_t c[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
	for (int k = 0; k < 4; ++k) Bc1Block(b, c[k], 0, 0);
	std::vector<uint8_t> o;
	CHECK(DecodeBc(71, b.data(), 6, 6, o) && o.size() == 6 * 6 * 4);
	const int rgb[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
	bool ok = o.size() == 144;
	for (int y = 0; ok && y < 6; ++y)
		for (int x = 0; ok && x < 6; ++x)
		{
			const int k = (y / 4) * 2 + x / 4;
			ok = PxIs(o, 6, x, y, rgb[k][0], rgb[k][1], rgb[k][2], 255);
		}
	CHECK(ok);
}

void TestLoadBc()
{
	Bytes blk;
	for (int i = 0; i < 64; ++i) blk.push_back((uint8_t)(i * 37 + 11));
	// DXT5 8 x 8: the decoded image, the format and the key over level 0's blocks
	Rgba img;
	std::string err;
	Original o;
	CHECK(LoadUiTexture(BcDds(8, 8, "DXT5", blk), NULL, img, err, &o));
	std::vector<uint8_t> dec;
	CHECK(DecodeBc(76, blk.data(), 8, 8, dec));
	CHECK(img.w == 8 && img.h == 8 && UploadBytes(img) == dec);
	CHECK(o.format == 76 && o.hash == UiArtFmt::HashBlocks(blk.data(), 32, 8, 8, 16));
	// a mipped file: level 0 only (its other levels are not hashed)
	Bytes mipped = blk;
	mipped.resize(64 + 16 + 16 + 16, 0x5A);
	Original om;
	CHECK(LoadUiTexture(BcDds(8, 8, "DXT5", mipped, 4), NULL, img, err, &om) && om.format == 76 && om.hash == o.hash);
	// DXT1 6 x 6 (partial blocks) and DXT3 4 x 4
	Bytes b1(blk.begin(), blk.begin() + 32), b2(blk.begin(), blk.begin() + 16);
	CHECK(LoadUiTexture(BcDds(6, 6, "DXT1", b1), NULL, img, err, &o) && img.w == 6 && img.h == 6 && o.format == 70 &&
	      o.hash == UiArtFmt::HashBlocks(b1.data(), 16, 6, 6, 8));
	CHECK(DecodeBc(70, b1.data(), 6, 6, dec) && UploadBytes(img) == dec);
	CHECK(LoadUiTexture(BcDds(4, 4, "DXT3", b2), NULL, img, err, &o) && o.format == 73 && o.hash == UiArtFmt::HashBlocks(b2.data(), 16, 4, 4, 16));
	CHECK(DecodeBc(73, b2.data(), 4, 4, dec) && UploadBytes(img) == dec);
	// 32-bit art: format 27 and the hash of its upload bytes
	CHECK(LoadUiTexture(PlainDds(5, 3, 4), NULL, img, err, &o) && o.format == 27 && o.hash == UploadHash(img));
	// negatives: a block payload one byte short, a DX10 header, a tagged BC file
	Bytes shortBlk(blk.begin(), blk.end() - 1);
	CHECK(!LoadUiTexture(BcDds(8, 8, "DXT5", shortBlk), NULL, img, err) && err.find("shorter") != std::string::npos);
	CHECK(!LoadUiTexture(Dx10Dds(4, 4, 98), NULL, img, err) && !err.empty());
	Bytes tagged = BcDds(8, 8, "DXT5", blk);
	memcpy(&tagged[0x74], "BC002", 5);
	CHECK(!LoadUiTexture(tagged, NULL, img, err) && !err.empty());
}

void TestEnumerateBc()
{
	const SynthInstall si = MakeSynthInstall(g_scratch + L"\\enum bc\\install");
	CHECK(si.ok);
	const std::wstring art = si.mods + L"\\BC Mod\\Art\\";
	Bytes blk(64, 0x33), mipped(64 + 16 + 16 + 16, 0x33);
	Bytes tagged = BcDds(8, 8, "DXT5", blk);
	memcpy(&tagged[0x74], "BC002", 5);
	CHECK(MakeDirs(si.mods + L"\\BC Mod\\Art") && WriteFileBytes(art + L"bc7.dds", Dx10Dds(4, 4, 98)) &&
	      WriteFileBytes(art + L"bc1dx10.dds", Dx10Dds(4, 4, 71)) && WriteFileBytes(art + L"bc3dx10.dds", Dx10Dds(4, 4, 77)) &&
	      WriteFileBytes(art + L"bc6.dds", Dx10Dds(4, 4, 95)) && WriteFileBytes(art + L"ati1.dds", MakeFourCC(4, 4, "ATI1")) &&
	      WriteFileBytes(art + L"bc5u.dds", MakeFourCC(4, 4, "BC5U")) && WriteFileBytes(art + L"dxt2.dds", MakeFourCC(4, 4, "DXT2")) &&
	      WriteFileBytes(art + L"tagbc.dds", tagged) && WriteFileBytes(art + L"mipbc.dds", BcDds(8, 8, "DXT5", mipped, 4)) &&
	      WriteFileBytes(art + L"onebc.dds", BcDds(1, 1, "DXT1", Bytes(8, 0))) && WriteFileBytes(art + L"okbc.dds", BcDds(8, 8, "DXT3", blk)));
	// the files are interface art only if an interface file names them (Task 14: no folder scan), as real mod art is
	std::string lua;
	const char* const kBcNames[] = {"bc7", "bc1dx10", "bc3dx10", "bc6", "ati1", "bc5u", "dxt2", "tagbc", "mipbc", "onebc", "okbc"};
	for (size_t i = 0; i < sizeof(kBcNames) / sizeof(kBcNames[0]); ++i) lua += std::string("Controls.X:SetTexture(\"") + kBcNames[i] + ".dds\")\n";
	CHECK(MakeDirs(si.mods + L"\\BC Mod\\UI") && WriteFileBytes(si.mods + L"\\BC Mod\\UI\\BcNames.lua", Bytes(lua.begin(), lua.end())));
	Disc d;
	OpenDisc(d, si);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	CHECK(FindTodo(e, "dxt1.dds") && !FindTodo(e, "dxt1.dds")->tagged && FindTodo(e, "okbc.dds"));
	CHECK(ReasonOf(e, "bc7.dds") == "format BC7");
	CHECK(ReasonOf(e, "bc6.dds") == "format BC6H");
	CHECK(ReasonOf(e, "ati1.dds") == "format BC4");
	CHECK(ReasonOf(e, "bc5u.dds") == "format BC5");
	CHECK(ReasonOf(e, "dxt2.dds") == "format DXT2");
	CHECK(ReasonOf(e, "bc1dx10.dds") == "format BC1 (DX10)");
	CHECK(ReasonOf(e, "bc3dx10.dds") == "format BC3 (DX10)");
	CHECK(ReasonOf(e, "tagbc.dds") == "format tagged BC");
	CHECK(FindTodo(e, "mipbc.dds") != NULL);  // a mipped DXT file is made (spec 5.8 fix 3)
	CHECK(ReasonOf(e, "onebc.dds") == "1x1");
	for (size_t i = 0; i < e.excluded.size(); ++i) CHECK(e.excluded[i].reason != "block-compressed" && e.excluded[i].reason != "block-compressed with mips");
}

// Smooth BC3 blocks of a w x h atlas (multiples of 4): endpoints drift across blocks, indices make gradients inside them.
Bytes SmoothBc3(int w, int h, int seed)
{
	Bytes o;
	for (int by = 0; by < h / 4; ++by)
		for (int bx = 0; bx < w / 4; ++bx)
		{
			int ai[16];
			for (int p = 0; p < 16; ++p) ai[p] = ((p % 4) + (p / 4) + bx + seed) % 8;
			Bc3AlphaBlock(o, 255, 190, ai);
			const int r = (bx * 2 + seed) & 31, g = (by * 5 + 20) & 63, b = (31 - bx + by) & 31;
			const uint16_t c0 = (uint16_t)((r << 11) | (g << 5) | b), c1 = (uint16_t)((((r + 4) & 31) << 11) | (((g + 9) & 63) << 5) | ((b + 3) & 31));
			uint32_t ci = 0;
			for (int p = 0; p < 16; ++p) ci |= (uint32_t)(((p % 4) + (p / 4) + by) % 4) << (2 * p);
			Bc1Block(o, c0, c1, ci);
		}
	return o;
}

void TestGeneratorBc()
{
	const std::wstring base = g_scratch + L"\\gen bc";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a DXT5 icon atlas at 32 px (2 x 1) with the game's DXT5 copy at 64 px beside it, and a DXT5 file with a short payload
	const std::wstring dir = si.mods + L"\\BC Mod\\";
	const Bytes l32 = SmoothBc3(64, 32, 1), l64 = SmoothBc3(128, 64, 2);
	const std::string xml =
	    "<GameData><IconTextureAtlases>"
	    "<Row><Atlas>BC_ATLAS</Atlas><IconSize>32</IconSize><Filename>bcicons32.dds</Filename><IconsPerRow>2</IconsPerRow><IconsPerColumn>1</IconsPerColumn></Row>"
	    "<Row><Atlas>BC_ATLAS</Atlas><IconSize>64</IconSize><Filename>bcicons64.dds</Filename><IconsPerRow>2</IconsPerRow><IconsPerColumn>1</IconsPerColumn></Row>"
	    "</IconTextureAtlases></GameData>\n";
	// shortbc.dds is named by an interface Lua so that it is interface art (Task 14: no folder scan)
	const std::string luaS = "Controls.X:SetTexture(\"shortbc.dds\")\n";
	Bytes shortBlk(63, 7);
	CHECK(MakeDirs(dir + L"Art") && MakeDirs(dir + L"UI") &&
	      WriteFileBytes(dir + L"UI\\BcNames.lua", Bytes(luaS.begin(), luaS.end())) && WriteFileBytes(dir + L"Atlases.xml", Bytes(xml.begin(), xml.end())) &&
	      WriteFileBytes(dir + L"Art\\bcicons32.dds", BcDds(64, 32, "DXT5", l32)) &&
	      WriteFileBytes(dir + L"Art\\bcicons64.dds", BcDds(128, 64, "DXT5", l64)) &&
	      WriteFileBytes(dir + L"Art\\shortbc.dds", BcDds(8, 8, "DXT5", shortBlk)));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {150, 200};
	a.threads = 2;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("unaccounted") == std::string::npos && log.find("error") == std::string::npos);
	CHECK(log.find("larger copy bcicons64.dds") == std::string::npos);  // the BC larger copy is used
	CHECK(log.find("not supported") == std::string::npos);
	CHECK(log.find("excluded, not loadable (texture: block data is shorter than its header says): 1\n") != std::string::npos);
	// the expected images: the decoded 1x atlas, from the decoded larger copy
	std::vector<uint8_t> d32, d64;
	CHECK(DecodeBc(76, l32.data(), 64, 32, d32) && DecodeBc(76, l64.data(), 128, 64, d64));
	Rgba s32 = MakeImg(64, 32), s64 = MakeImg(128, 64);
	for (size_t i = 0; i < d32.size(); ++i) s32.px[i] = d32[i];
	for (size_t i = 0; i < d64.size(); ++i) s64.px[i] = d64[i];
	const std::vector<Cell> c32 = {Cell{0, 0, 32, 32}, Cell{32, 0, 32, 32}}, c64 = {Cell{0, 0, 64, 64}, Cell{64, 0, 64, 64}};
	const uint64_t h32 = UiArtFmt::HashBlocks(l32.data(), 16 * 16, 64, 32, 16), h64 = UiArtFmt::HashBlocks(l64.data(), 32 * 16, 128, 64, 16);
	const int pcts[2] = {150, 200};
	for (int k = 0; k < 2; ++k)
	{
		Store s;
		CHECK(ReadStore(a.out, pcts[k], s));
		const UiArtFmt::IndexRecord* r32 = NULL;
		const UiArtFmt::IndexRecord* r64 = NULL;
		for (size_t i = 0; i < s.recs.size(); ++i)
		{
			if (s.recs[i].hash == h32 && s.recs[i].w == 64 && s.recs[i].h == 32) r32 = &s.recs[i];
			if (s.recs[i].hash == h64 && s.recs[i].w == 128 && s.recs[i].h == 64) r64 = &s.recs[i];
		}
		CHECK(r32 && r32->format == 76 && r32->mips == 1);
		CHECK(r64 && r64->format == 76 && r64->mips == 1);
		Made m;
		CHECK(MakeSize(s32, c32, &s64, &c64, pcts[k], NULL, m) && m.how == "game larger");
		const Bytes* p32 = PayloadOf(s, h32, 64, 32);
		CHECK(p32 && *p32 == m.bytes);
		Made m64;
		CHECK(MakeSize(s64, c64, NULL, NULL, pcts[k], NULL, m64) && m64.how == "upscale");
		const Bytes* p64 = PayloadOf(s, h64, 128, 64);
		CHECK(p64 && *p64 == m64.bytes);
	}
}

// ---- mipped art (spec 5.8 fix 3) and the larger copy's remainder rule ----
// A D3D chain of count levels from w x h: Smooth pictures of distinct seeds (each level its own picture, as authored levels are).
std::vector<Rgba> SmoothChain(int w, int h, int count, int seed)
{
	std::vector<Rgba> v;
	for (int l = 0; l < count; ++l) v.push_back(Smooth(std::max(w >> l, 1), std::max(h >> l, 1), seed + 7 * l));
	return v;
}
// A 32-bit DDS carrying levels (largest first, tightly packed), header mip count mips (-1: the number of levels).
Bytes MipDds(const std::vector<Rgba>& levels, int mips = -1)
{
	Bytes d = WriteUntaggedA8R8G8B8(levels[0]);
	for (size_t l = 1; l < levels.size(); ++l)
	{
		const Bytes b = WriteUntaggedA8R8G8B8(levels[l]);
		d.insert(d.end(), b.begin() + 128, b.end());
	}
	const uint32_t m = mips < 0 ? (uint32_t)levels.size() : (uint32_t)mips;
	for (int i = 0; i < 4; ++i) d[28 + (size_t)i] = (uint8_t)(m >> (8 * i));
	return d;
}
// The levels of a chain's bytes (w x h to 1x1), or an empty list when the size is not the chain's.
std::vector<Bytes> SplitLevels(const Bytes& b, int w, int h)
{
	std::vector<Bytes> v;
	size_t at = 0;
	for (uint32_t l = 0; l < UiArtFmt::ChainLevels((uint32_t)w, (uint32_t)h); ++l)
	{
		const size_t n = (size_t)UiArtFmt::LevelBytes((uint32_t)w, (uint32_t)h, l);
		if (at + n > b.size()) return std::vector<Bytes>();
		v.push_back(Bytes(b.begin() + (ptrdiff_t)at, b.begin() + (ptrdiff_t)(at + n)));
		at += n;
	}
	if (at != b.size()) return std::vector<Bytes>();
	return v;
}
// The area level the rules expect: g premultiplied, area-downscaled per cell at K 1 (gCells in g's coordinates) to w x h, unpremultiplied
// with outCells.
Bytes AreaLevel(const Rgba& g, const std::vector<Cell>& gCells, int w, int h, const std::vector<Cell>& outCells)
{
	Rgba pm = g;
	Premultiply(pm);
	Rgba o = AreaDownCells(pm, gCells, 1, w, h);
	Unpremultiply(o, outCells);
	return UploadBytes(o);
}
bool AllOf(const std::vector<std::string>& v, size_t from, const char* what)
{
	for (size_t i = from; i < v.size(); ++i)
		if (v[i] != what) return false;
	return from < v.size();
}

void TestLoadMips()
{
	const std::vector<Rgba> ch = SmoothChain(64, 64, 7, 40);
	Rgba img;
	std::string err;
	Original o;
	std::vector<Rgba> lower;
	CHECK(LoadUiTexture(MipDds(ch), NULL, img, err, &o, &lower) && o.mips == 7 && lower.size() == 6 && o.format == 27);
	bool same = img.w == 64 && UploadBytes(img) == UploadBytes(ch[0]) && lower.size() == 6;
	for (size_t l = 1; same && l < ch.size(); ++l)
		same = lower[l - 1].w == ch[l].w && lower[l - 1].h == ch[l].h && UploadBytes(lower[l - 1]) == UploadBytes(ch[l]);
	CHECK(same && o.hash == UploadHash(ch[0]));
	// a partial chain (3 of 7 levels) and a thin one (16 x 4: 8x2, 4x1, 2x1, 1x1 below it)
	CHECK(LoadUiTexture(MipDds(std::vector<Rgba>(ch.begin(), ch.begin() + 3)), NULL, img, err, &o, &lower) && o.mips == 3 && lower.size() == 2);
	const std::vector<Rgba> thin = SmoothChain(16, 4, 5, 3);
	CHECK(LoadUiTexture(MipDds(thin), NULL, img, err, &o, &lower) && o.mips == 5 && lower.size() == 4 && lower[1].w == 4 && lower[1].h == 1 &&
	      lower[3].w == 1 && lower[3].h == 1 && UploadBytes(lower[2]) == UploadBytes(thin[3]));
	// one level: a header count of 0 or 1
	CHECK(LoadUiTexture(MipDds(std::vector<Rgba>(1, ch[0]), 0), NULL, img, err, &o, &lower) && o.mips == 1 && lower.empty());
	CHECK(LoadUiTexture(MipDds(std::vector<Rgba>(1, ch[0]), 1), NULL, img, err, &o, &lower) && o.mips == 1 && lower.empty());
	// negatives: a mip count that disagrees with the file size (one byte short; level 0 only under a count of 7); more levels than the chain
	Bytes cut = MipDds(ch);
	cut.resize(cut.size() - 1);
	CHECK(!LoadUiTexture(cut, NULL, img, err) && err == "texture: mip data is shorter than its header says");
	CHECK(!LoadUiTexture(MipDds(std::vector<Rgba>(1, ch[0]), 7), NULL, img, err) && err == "texture: mip data is shorter than its header says");
	Bytes extra = MipDds(ch, 8);
	extra.resize(extra.size() + 64, 0);
	CHECK(!LoadUiTexture(extra, NULL, img, err) && err == "texture: more mip levels than the chain has");
	// BC3 with mips: 16 x 16, 5 levels, each decoded
	const Bytes b0 = SmoothBc3(16, 16, 1), b1 = SmoothBc3(8, 8, 2), b2 = SmoothBc3(4, 4, 3), b3 = SmoothBc3(4, 4, 4), b4 = SmoothBc3(4, 4, 5);
	Bytes blocks = b0;
	for (const Bytes* b : {&b1, &b2, &b3, &b4}) blocks.insert(blocks.end(), b->begin(), b->end());
	CHECK(LoadUiTexture(BcDds(16, 16, "DXT5", blocks, 5), NULL, img, err, &o, &lower) && o.mips == 5 && o.format == 76 && lower.size() == 4 &&
	      o.hash == UiArtFmt::HashBlocks(b0.data(), 4 * 16, 16, 16, 16));
	std::vector<uint8_t> dec;
	CHECK(lower.size() == 4 && DecodeBc(76, b1.data(), 8, 8, dec) && lower[0].w == 8 && UploadBytes(lower[0]) == dec);
	CHECK(lower.size() == 4 && DecodeBc(76, b3.data(), 2, 2, dec) && lower[2].w == 2 && UploadBytes(lower[2]) == dec);
	CHECK(lower.size() == 4 && DecodeBc(76, b4.data(), 1, 1, dec) && lower[3].w == 1 && UploadBytes(lower[3]) == dec);
	Bytes bcut = blocks;
	bcut.pop_back();
	CHECK(!LoadUiTexture(BcDds(16, 16, "DXT5", bcut, 5), NULL, img, err) && err == "texture: mip data is shorter than its header says");
	CHECK(!LoadUiTexture(BcDds(16, 16, "DXT5", blocks, 6), NULL, img, err) && err == "texture: more mip levels than the chain has");
}

void TestMipChain()
{
	const std::vector<Rgba> ch = SmoothChain(64, 64, 7, 50);
	Art a;
	a.src = ch[0];
	a.lower.assign(ch.begin() + 1, ch.end());
	const std::vector<Cell> none;
	// at 200: 128 upscaled; 64 is the original's level 0, 32 its level 1, ..., 1 its 1x1, unchanged
	Made m, top;
	CHECK(MakeChain(a, 200, NULL, m) && MakeSize(a.src, none, NULL, NULL, 200, NULL, top));
	std::vector<Bytes> lv = SplitLevels(m.bytes, 128, 128);
	CHECK(m.outW == 128 && m.outH == 128 && lv.size() == 8 && m.levelHow.size() == 8);
	CHECK(lv.size() == 8 && lv[0] == top.bytes && m.how == "upscale" && m.levelHow[0] == "upscale");
	CHECK(lv.size() == 8 && lv[1] == UploadBytes(ch[0]) && lv[2] == UploadBytes(ch[1]) && lv[7] == UploadBytes(ch[6]) && AllOf(m.levelHow, 1, "game"));
	// at 150: 96 upscaled and checked; 48 area-downscaled from the original's level 0 (64), 24 from its level 1 (32), 1 its 1x1
	Made m15, top15;
	CHECK(MakeChain(a, 150, NULL, m15) && MakeSize(a.src, none, NULL, NULL, 150, NULL, top15));
	lv = SplitLevels(m15.bytes, 96, 96);
	CHECK(lv.size() == 7 && m15.levelHow.size() == 7);
	CHECK(lv.size() == 7 && lv[0] == top15.bytes && m15.levelHow[0] == "upscale");
	CHECK(lv.size() == 7 && lv[1] == AreaLevel(ch[0], none, 48, 48, none) && m15.levelHow[1] == "area");
	CHECK(lv.size() == 7 && lv[2] == AreaLevel(ch[1], none, 24, 24, none) && lv[2] != AreaLevel(ch[0], none, 24, 24, none) && m15.levelHow[2] == "area");
	CHECK(lv.size() == 7 && lv[5] == AreaLevel(ch[4], none, 3, 3, none) && lv[6] == UploadBytes(ch[6]) && m15.levelHow[6] == "game");
	// the check applies to the synthesised top: no tolerance fails the size
	Made bad;
	CHECK(!MakeChain(a, 150, NULL, bad, 0.0) && bad.how == "check failed");
	// at 300: 192 (K 3); 96 made as at 150 (K 2, the fractional path), with the check; 48 as at 150; both K x images kept
	KxImages kx;
	Made m30;
	CHECK(MakeChain(a, 300, &kx, m30));
	lv = SplitLevels(m30.bytes, 192, 192);
	CHECK(lv.size() == 8 && lv[1] == top15.bytes && m30.levelHow[1] == "upscale" && lv[2] == AreaLevel(ch[0], none, 48, 48, none) &&
	      m30.levelHow[2] == "area");
	CHECK(kx.byK[2].w == 128 && kx.byK[3].w == 192);
	// the K x images given are used as they are: the same bytes again
	Made m30b;
	CHECK(MakeChain(a, 300, &kx, m30b) && m30b.bytes == m30.bytes && m30b.levelHow == m30.levelHow);
	// a partial chain (64, 32, 16): below its last level, from that level
	Art p = a;
	p.lower.resize(2);
	Made mp;
	CHECK(MakeChain(p, 200, NULL, mp));
	lv = SplitLevels(mp.bytes, 128, 128);
	CHECK(lv.size() == 8 && lv[3] == UploadBytes(ch[2]) && mp.levelHow[3] == "game" && lv[4] == AreaLevel(ch[2], none, 8, 8, none) &&
	      mp.levelHow[4] == "area" && lv[7] == AreaLevel(ch[2], none, 1, 1, none));
	// a one-level original keeps one level: MakeSize's
	Art one;
	one.src = ch[0];
	Made m1;
	CHECK(MakeChain(one, 150, NULL, m1) && m1.bytes == top15.bytes && m1.levelHow.size() == 1 && m1.levelHow[0] == "upscale");

	// a mipped atlas (2 x 1 cells of 64) with the game's larger copy at 128
	Art at;
	const std::vector<Rgba> ach = SmoothChain(128, 64, 8, 60);
	at.src = ach[0];
	at.lower.assign(ach.begin() + 1, ach.end());
	at.cells = {Cell{0, 0, 64, 64}, Cell{64, 0, 64, 64}};
	at.haveLarger = true;
	at.larger = Smooth(256, 128, 61);
	at.largerCells = {Cell{0, 0, 128, 128}, Cell{128, 0, 128, 128}};
	Made ml;
	CHECK(MakeChain(at, 200, NULL, ml));
	lv = SplitLevels(ml.bytes, 256, 128);
	CHECK(lv.size() == 9 && lv[0] == UploadBytes(at.larger) && ml.levelHow[0] == "game larger" && ml.how == "game larger");
	CHECK(lv.size() == 9 && lv[1] == UploadBytes(ach[0]) && AllOf(ml.levelHow, 1, "game"));
	// at 150: the top from the larger copy (bicubic per cell); 96 x 48 from the original's level 0 per cell
	Made ml15, top15l;
	CHECK(MakeChain(at, 150, NULL, ml15) && MakeSize(at.src, at.cells, &at.larger, &at.largerCells, 150, NULL, top15l));
	lv = SplitLevels(ml15.bytes, 192, 96);
	CHECK(lv.size() == 8 && lv[0] == top15l.bytes && ml15.levelHow[0] == "game larger");
	CHECK(lv.size() == 8 && lv[1] == AreaLevel(ach[0], at.cells, 96, 48, CellsTo(at.cells, 128, 64, 96, 48)) && ml15.levelHow[1] == "area");
	// a 4x larger copy with its own levels: at 200 the top is its level 1 (exactly 128 x 64), unchanged
	Art a4;
	const std::vector<Rgba> sch = SmoothChain(64, 32, 7, 70);
	a4.src = sch[0];
	a4.lower.assign(sch.begin() + 1, sch.end());
	a4.cells = {Cell{0, 0, 32, 32}, Cell{32, 0, 32, 32}};
	a4.haveLarger = true;
	const std::vector<Rgba> lch = SmoothChain(256, 128, 2, 80);
	a4.larger = lch[0];
	a4.largerLower.assign(lch.begin() + 1, lch.end());
	a4.largerCells = {Cell{0, 0, 128, 128}, Cell{128, 0, 128, 128}};
	Made m4;
	CHECK(MakeChain(a4, 200, NULL, m4));
	lv = SplitLevels(m4.bytes, 128, 64);
	CHECK(lv.size() == 8 && lv[0] == UploadBytes(lch[1]) && m4.levelHow[0] == "game larger" && lv[1] == UploadBytes(sch[0]) && m4.levelHow[1] == "game");
	// negative: the same without the larger copy's levels is the bicubic of its level 0 (not the same bytes)
	Art a4n = a4;
	a4n.largerLower.clear();
	Made m4n;
	CHECK(MakeChain(a4n, 200, NULL, m4n) && SplitLevels(m4n.bytes, 128, 64).size() == 8 && SplitLevels(m4n.bytes, 128, 64)[0] != UploadBytes(lch[1]) &&
	      m4n.levelHow[0] == "game larger");
}

void TestLargerRemainder()
{
	const std::wstring base = g_scratch + L"\\larger remainder";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// REM: 16 px cells, 2 x 1, at 32 x 17 (one row more than the grid) with its 32 px copy at 64 x 32 (the grid exactly) and the
	// same with a 1-pixel remainder on the larger copy too (64 x 33); WHOLE: 32 x 32 at 16 px, 2 x 1 (a whole cell more): rejected
	const std::wstring dir = si.mods + L"\\Rem Mod\\";
	Rgba r16 = Smooth(32, 17, 90);
	for (int x = 0; x < 32; ++x) SetPx(r16, x, 16, (float)(x * 7), 20, 200, 255);  // the remainder row: opaque, its own colours
	const Rgba r32 = Smooth(64, 32, 91), t16 = Smooth(32, 17, 92), t32 = Smooth(64, 33, 93), w16 = Smooth(32, 32, 94), w32 = Smooth(64, 32, 95);
	// BIGL: the 1x image has a 1-pixel remainder, but its larger copy is a whole larger cell (32 rows) over its grid: rejected
	const Rgba b16 = Smooth(32, 17, 96), b32 = Smooth(64, 64, 97);
	std::string xml = "<GameData><IconTextureAtlases>";
	const char* rows[8][3] = {{"REM", "16", "rem16.dds"}, {"REM", "32", "rem32.dds"}, {"TWO", "16", "two16.dds"},  {"TWO", "32", "two32.dds"},
	                          {"WHOLE", "16", "whole16.dds"}, {"WHOLE", "32", "whole32.dds"}, {"BIGL", "16", "bigl16.dds"}, {"BIGL", "32", "bigl32.dds"}};
	for (int i = 0; i < 8; ++i)
		xml += std::string("<Row><Atlas>") + rows[i][0] + "</Atlas><IconSize>" + rows[i][1] + "</IconSize><Filename>" + rows[i][2] +
		       "</Filename><IconsPerRow>2</IconsPerRow><IconsPerColumn>1</IconsPerColumn></Row>";
	xml += "</IconTextureAtlases></GameData>\n";
	CHECK(MakeDirs(dir + L"Art") && WriteFileBytes(dir + L"Atlases.xml", Bytes(xml.begin(), xml.end())) &&
	      WriteFileBytes(dir + L"Art\\rem16.dds", WriteUntaggedA8R8G8B8(r16)) && WriteFileBytes(dir + L"Art\\rem32.dds", WriteUntaggedA8R8G8B8(r32)) &&
	      WriteFileBytes(dir + L"Art\\two16.dds", WriteUntaggedA8R8G8B8(t16)) && WriteFileBytes(dir + L"Art\\two32.dds", WriteUntaggedA8R8G8B8(t32)) &&
	      WriteFileBytes(dir + L"Art\\whole16.dds", WriteUntaggedA8R8G8B8(w16)) && WriteFileBytes(dir + L"Art\\whole32.dds", WriteUntaggedA8R8G8B8(w32)) &&
	      WriteFileBytes(dir + L"Art\\bigl16.dds", WriteUntaggedA8R8G8B8(b16)) && WriteFileBytes(dir + L"Art\\bigl32.dds", WriteUntaggedA8R8G8B8(b32)));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {200};
	a.threads = 2;
	a.out = base + L"\\out";
	std::string log;
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("larger copy rem32.dds") == std::string::npos && log.find("larger copy two32.dds") == std::string::npos);
	CHECK(log.find("larger copy whole32.dds of ") != std::string::npos && log.find("not used: 64x32 is not 32/16 of 32x32") != std::string::npos);
	const std::vector<Cell> c16 = {Cell{0, 0, 16, 16}, Cell{16, 0, 16, 16}}, c32 = {Cell{0, 0, 32, 32}, Cell{32, 0, 32, 32}};
	Store s;
	CHECK(ReadStore(a.out, 200, s));
	Made mr, mt, mw;
	CHECK(MakeSize(r16, c16, &r32, &c32, 200, NULL, mr, 1.0, true) && mr.how == "game larger" && mr.outW == 64 && mr.outH == 34);
	const Bytes* pr = PayloadOf(s, UploadHash(r16), 32, 17);
	CHECK(pr && *pr == mr.bytes);
	// the remainder rows (32 and 33 of 34) are outside every cell: the nearest source row (16), not the larger copy's bottom
	const Bytes nearB = NearestBytes(UploadBytes(r16), 32, 17, 64, 34);
	CHECK(pr && pr->size() == nearB.size() && std::equal(nearB.begin() + 64 * 32 * 4, nearB.end(), pr->begin() + 64 * 32 * 4));
	Made mrNo;
	CHECK(MakeSize(r16, c16, &r32, &c32, 200, NULL, mrNo) && mrNo.bytes != mr.bytes);  // the whole-image bicubic there differs
	CHECK(MakeSize(t16, c16, &t32, &c32, 200, NULL, mt, 1.0, true) && mt.how == "game larger");
	const Bytes* pt = PayloadOf(s, UploadHash(t16), 32, 17);
	CHECK(pt && *pt == mt.bytes);
	// the whole-cell remainder: the upscale
	CHECK(MakeSize(w16, c16, NULL, NULL, 200, NULL, mw) && mw.how == "upscale");
	const Bytes* pw = PayloadOf(s, UploadHash(w16), 32, 32);
	CHECK(pw && *pw == mw.bytes);
	// the larger copy's side: a whole cell over its grid is rejected too, and the upscale is used
	CHECK(log.find("larger copy bigl32.dds of ") != std::string::npos && log.find("not used: 64x64 is not 32/16 of 32x17") != std::string::npos);
	Made mb;
	CHECK(MakeSize(b16, c16, NULL, NULL, 200, NULL, mb) && mb.how == "upscale");
	const Bytes* pb = PayloadOf(s, UploadHash(b16), 32, 17);
	CHECK(pb && *pb == mb.bytes);
}

// Solid colour (opaque) over a rectangle.
void FillRect(Rgba& r, int x0, int y0, int w, int h, float R, float G, float B)
{
	for (int y = y0; y < y0 + h; ++y)
		for (int x = x0; x < x0 + w; ++x) SetPx(r, x, y, R, G, B, 255);
}
// true when every pixel of the rectangle of b (w wide, R,G,B,A bytes) is that opaque colour
bool RectIs(const Bytes& b, int w, int x0, int y0, int rw, int rh, int R, int G, int B)
{
	for (int y = y0; y < y0 + rh; ++y)
		for (int x = x0; x < x0 + rw; ++x)
			if (!PxIs(b, w, x, y, R, G, B, 255)) return false;
	return true;
}

void TestMipChainRemainder()
{
	// a mipped 2 x 1 atlas of 16 px cells at 36 x 20 (a 4-pixel remainder on both sides, green); cells red and blue
	Art a;
	a.cells = {Cell{0, 0, 16, 16}, Cell{16, 0, 16, 16}};
	a.src = MakeImg(36, 20);
	FillRect(a.src, 0, 0, 36, 20, 0, 255, 0);
	FillRect(a.src, 0, 0, 16, 16, 255, 0, 0);
	FillRect(a.src, 16, 0, 16, 16, 0, 0, 255);
	for (int l = 1; l < 6; ++l)
	{
		Rgba lv = MakeImg(std::max(36 >> l, 1), std::max(20 >> l, 1));
		FillRect(lv, 0, 0, lv.w, lv.h, 9, 9, 9);
		a.lower.push_back(lv);
	}
	// its larger copy at 32 px laid out exactly on its grid (64 x 32: a remainder rule copy), with a 32 x 16 level whose cells are red and blue
	a.haveLarger = true;
	a.largerRemainder = true;
	a.larger = Smooth(64, 32, 4);  // textured, so level 0 (made from it) is not "no gain"
	a.largerCells = {Cell{0, 0, 32, 32}, Cell{32, 0, 32, 32}};
	Rgba l1 = MakeImg(32, 16);
	FillRect(l1, 0, 0, 16, 16, 255, 0, 0);
	FillRect(l1, 16, 0, 16, 16, 0, 0, 255);
	a.largerLower.push_back(l1);
	// at 150 (54 x 30), level 1 is 27 x 15: the smallest game image at least that size is the larger copy's 32 x 16 level (rule 3). Its
	// cells map to the output cells (0..12, 12..24 across, 0..12 down); the remainder band (x >= 24 or y >= 12) is the source's green
	Made m;
	CHECK(MakeChain(a, 150, NULL, m));
	std::vector<Bytes> lv = SplitLevels(m.bytes, 54, 30);
	CHECK(lv.size() == 6 && m.levelHow[1] == "area");
	CHECK(lv.size() == 6 && RectIs(lv[1], 27, 0, 0, 12, 12, 255, 0, 0) && RectIs(lv[1], 27, 12, 0, 12, 12, 0, 0, 255));
	CHECK(lv.size() == 6 && RectIs(lv[1], 27, 24, 0, 3, 15, 0, 255, 0) && RectIs(lv[1], 27, 0, 12, 27, 3, 0, 255, 0));
	// rule 1 in remainder mode: a larger copy at 24 px of 54 x 30 (grid 48 x 24, a 6-pixel remainder, magenta) is exactly level 0 at 150;
	// its cells are taken as they are and the remainder band comes from the source (green), not from the copy (magenta)
	Art b = a;
	b.larger = Smooth(54, 30, 5);
	FillRect(b.larger, 48, 0, 6, 30, 255, 0, 255);
	FillRect(b.larger, 0, 24, 54, 6, 255, 0, 255);
	b.largerCells = {Cell{0, 0, 24, 24}, Cell{24, 0, 24, 24}};
	b.largerLower.clear();
	Made mb;
	CHECK(MakeChain(b, 150, NULL, mb));
	lv = SplitLevels(mb.bytes, 54, 30);
	CHECK(lv.size() == 6 && mb.levelHow[0] == "game larger");
	const Bytes lb = UploadBytes(b.larger);
	bool cellsSame = lv.size() == 6;
	for (int y = 0; cellsSame && y < 24; ++y) cellsSame = memcmp(&lv[0][(size_t)y * 54 * 4], &lb[(size_t)y * 54 * 4], 48 * 4) == 0;
	CHECK(cellsSame);
	CHECK(lv.size() == 6 && RectIs(lv[0], 54, 48, 0, 6, 30, 0, 255, 0) && RectIs(lv[0], 54, 0, 24, 54, 6, 0, 255, 0));
	// negative: the same copy without the remainder flag (an exact layout) is taken whole, band and all
	Art c = b;
	c.largerRemainder = false;
	Made mc;
	CHECK(MakeChain(c, 150, NULL, mc) && SplitLevels(mc.bytes, 54, 30).size() == 6 && SplitLevels(mc.bytes, 54, 30)[0] == lb);
}

void TestGeneratorMips()
{
	const std::wstring base = g_scratch + L"\\gen mips";
	const SynthInstall si = MakeSynthInstall(base + L"\\install");
	CHECK(si.ok);
	// a 32-bit 64 x 64 frame with its full chain, a DXT5 16 x 16 with 5 levels, a 32-bit file whose mip data is cut short
	const std::wstring dir = si.mods + L"\\Mip Mod\\Art\\";
	const std::vector<Rgba> ch = SmoothChain(64, 64, 7, 100);
	Bytes blocks = SmoothBc3(16, 16, 6);
	for (int l = 0; l < 4; ++l)
	{
		const Bytes b = SmoothBc3(l == 0 ? 8 : 4, l == 0 ? 8 : 4, 7 + l);
		blocks.insert(blocks.end(), b.begin(), b.end());
	}
	const Bytes bcFile = BcDds(16, 16, "DXT5", blocks, 5);
	Bytes cut = MipDds(SmoothChain(32, 32, 6, 110));
	cut.resize(cut.size() - 4);
	// named by an interface Lua file, as Task 14 requires (no folder scan)
	const std::string luaM = "Controls.X:SetTexture(\"mipframe.dds\")\nControls.Y:SetTexture(\"mipbc.dds\")\nControls.Z:SetTexture(\"cutmip.dds\")\n";
	CHECK(MakeDirs(dir) && MakeDirs(si.mods + L"\\Mip Mod\\UI") &&
	      WriteFileBytes(si.mods + L"\\Mip Mod\\UI\\MipNames.lua", Bytes(luaM.begin(), luaM.end())) && WriteFileBytes(dir + L"mipframe.dds", MipDds(ch)) &&
	      WriteFileBytes(dir + L"mipbc.dds", bcFile) && WriteFileBytes(dir + L"cutmip.dds", cut));
	GenArgs a;
	a.game = si.root;
	a.mods = si.mods;
	a.sizes = {150, 200};
	std::string logs[2];
	Bytes ft[2];
	const int threads[2] = {1, 3};
	for (int k = 0; k < 2; ++k)
	{
		a.threads = threads[k];
		a.out = base + L"\\out " + std::to_wstring(threads[k]);
		CHECK(RunGenerator(a, logs[k]) == kExitOk);
		CHECK(ReadAll(a.out + L"\\files.txt", ft[k]) && !ft[k].empty());
	}
	CHECK(ft[0] == ft[1] && StableLog(logs[0]) == StableLog(logs[1]));
	const std::string& log = logs[0];
	CHECK(log.find("unaccounted") == std::string::npos && log.find("error") == std::string::npos);
	CHECK(log.find("excluded, not loadable (texture: mip data is shorter than its header says): 1\n") != std::string::npos);
	CHECK(log.find("  at 200: mipped made: 2, levels: area 0, game ") != std::string::npos);
	CHECK(log.find("  at 150: mipped made: 2, levels: area ") != std::string::npos);
	// the expected chains, from the loaded levels
	Art fa, ba;
	std::string err;
	Original fo, bo;
	CHECK(LoadUiTexture(MipDds(ch), NULL, fa.src, err, &fo, &fa.lower) && LoadUiTexture(bcFile, NULL, ba.src, err, &bo, &ba.lower));
	const int pcts[2] = {150, 200};
	for (int k = 0; k < 2; ++k)
	{
		Store s;
		CHECK(ReadStore(base + L"\\out 1", pcts[k], s));
		const UiArtFmt::IndexRecord* rf = NULL;
		const UiArtFmt::IndexRecord* rb = NULL;
		for (size_t i = 0; i < s.recs.size(); ++i)
		{
			if (s.recs[i].hash == fo.hash && s.recs[i].w == 64 && s.recs[i].h == 64) rf = &s.recs[i];
			if (s.recs[i].hash == bo.hash && s.recs[i].w == 16 && s.recs[i].h == 16) rb = &s.recs[i];
		}
		CHECK(rf && rf->format == 27 && rf->mips == 7);
		CHECK(rb && rb->format == 76 && rb->mips == 5);
		Made mf, mb;
		CHECK(MakeChain(fa, pcts[k], NULL, mf) && MakeChain(ba, pcts[k], NULL, mb));
		const Bytes* pf = PayloadOf(s, fo.hash, 64, 64);
		const Bytes* pb = PayloadOf(s, bo.hash, 16, 16);
		CHECK(pf && *pf == mf.bytes && SplitLevels(*pf, mf.outW, mf.outH).size() == UiArtFmt::ChainLevels((uint32_t)mf.outW, (uint32_t)mf.outH));
		CHECK(pb && *pb == mb.bytes && SplitLevels(*pb, mb.outW, mb.outH).size() == UiArtFmt::ChainLevels((uint32_t)mb.outW, (uint32_t)mb.outH));
	}
	// spec 5.8: the report gives a mipped texture's method of each level, run-length from level 0 ("game larger x1, area x6");
	// a one-level texture keeps its one method (Task 20)
	a.threads = 1;
	a.out = base + L"\\out report";
	a.logFile = base + L"\\report-log.txt";
	std::string rlog;
	CHECK(RunGenerator(a, rlog) == kExitOk);
	Bytes tb;
	CHECK(ReadAll(base + L"\\report-log.tsv", tb));
	const std::string text(tb.begin(), tb.end());
	std::map<std::string, std::vector<std::string> > rows;
	size_t from = 0;
	for (size_t nl = text.find('\n'); nl != std::string::npos; from = nl + 1, nl = text.find('\n', from))
	{
		std::vector<std::string> f;
		const std::string line = text.substr(from, nl - from);
		for (size_t p = 0, q;; p = q + 1)
		{
			q = line.find('\t', p);
			f.push_back(line.substr(p, q == std::string::npos ? std::string::npos : q - p));
			if (q == std::string::npos) break;
		}
		if (f.size() > 1) rows[f[1]] = f;
	}
	const char* names[2] = {"mipframe.dds", "mipbc.dds"};
	for (int n = 0; n < 2; ++n)
	{
		const std::vector<std::string>& f = rows[names[n]];
		CHECK(f.size() == 12 && f[7] == "made");
		for (int k = 0; k < 2 && f.size() == 12; ++k)
		{
			Made m;
			CHECK(MakeChain(n == 0 ? fa : ba, pcts[k], NULL, m) && m.levelHow.size() > 1);
			std::string want;  // the expected runs, built here independently of generate.cpp
			for (size_t i = 0; i < m.levelHow.size();)
			{
				size_t j = i;
				while (j < m.levelHow.size() && m.levelHow[j] == m.levelHow[i]) ++j;
				want += (want.empty() ? "" : ", ") + m.levelHow[i] + " x" + std::to_string(j - i);
				i = j;
			}
			CHECK(f[10 + k] == want);
			if (f[10 + k] != want) printf("  %s at %d: \"%s\", expected \"%s\"\n", names[n], pcts[k], f[10 + k].c_str(), want.c_str());
		}
	}
	// at 200 every level below the top is the game's own (spec 5.8 fix 3): the mipped frame ends in a "game" run
	CHECK(rows["mipframe.dds"].size() == 12 && rows["mipframe.dds"][11].find(", game x") != std::string::npos);
	// a one-level texture: one method, no runs
	const std::vector<std::string>& pa = rows["plain_a.dds"];
	CHECK(pa.size() == 12 && pa[7] == "made" && pa[10].find(" x") == std::string::npos && !pa[10].empty());
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
	if (argc != 2)
	{
		printf("usage: test_uiart <scratch folder>\n");
		return 2;
	}
	g_scratch = argv[1];
	RemoveTree(g_scratch);  // an earlier run's files
	if (!MakeDirs(g_scratch)) return 2;
	printf("vp64uiart tests (%d-bit), scratch %s\n", (int)(sizeof(void*) * 8), Utf8(g_scratch).c_str());
	TestCli();
	TestLoadPlain();
	TestLoadTiled();
	TestLoadStrayTag();
	TestHashParity();
	TestOutputWriter();
	TestStoreFormat2();
	TestFilterPure();
	TestCodec1();
	TestStoreWriterCodec1();
	TestGeneratorWritesStores();
	TestGeneratorFailures();
	TestEnumerateSyntheticInstall();
	TestShadowedCandidatesBothGenerated();
	TestModelTextureNotCandidate();
	TestAtlasDbAndFallback();
	TestCoverageFails();
	TestInactiveModSqlAtlas();
	TestSqlInterfaceImages();
	TestSqlInsertSelect();
	TestAtlasDedupKeepsFile();
	TestMapArtExcluded();
	TestInterfaceFilesOnly();
	TestReportTsv();
	TestLinearRampExact();
	TestConstrainShrinksBack();
	TestNoHaloOnHardEdge();
	TestCellsDoNotBleed();
	TestTilesMatchWhole();
	TestUnpremultiplyFill();
	TestPinnedOutputs();
	TestUpscalePeakBytes();
	TestAreaDownExact();
	TestFractionalCellsNoBlend();
	TestGameLargerExactAndDown();
	TestCheckFallback();
	TestGameLargerNotChecked();
	TestNoGainFlat();
	TestStoresRoundTrip();
	TestDuplicateKeys();
	TestMemoryBudget();
	TestThreadsDeterministic();
	TestTooLargeForD3D11();
	TestColourWithinAlpha();
	TestThreeCellsAt125();
	TestLargerBesideCandidate();
	TestLargerMismatch();
	TestLargerNotTheSameArt();
	TestNotLoadable();
	TestPackageText();
	TestPackageCopiesResolve();
	TestPackageLooseWins();
	TestPackageShadowedVariant();
	TestPackageWouldNotWin();
	TestPackageEdgeCases();
	TestDecodeBc();
	TestDecodeBcPartialBlocks();
	TestLoadBc();
	TestEnumerateBc();
	TestGeneratorBc();
	TestLoadMips();
	TestMipChain();
	TestLargerRemainder();
	TestMipChainRemainder();
	TestGeneratorMips();
	printf("%d checks passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
