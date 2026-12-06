// ui_art_test.cpp - unit test of composite/ui_art_format.h (the UI art store format and texture hash) and composite/ui_art.cpp
// (the compositor's art switch, on WARP D3D11 devices). Written 2026-12-06 for this repository (GPL-3.0-or-later). Synthetic data
// only; started by shell/tests/test_ui_art.py on the tests' hidden desktop.
// Sections: format (sizes, hash and its parity vector, index and file header parsing, lookup, file names); then the art switch,
// each on a synthetic store under <scratch>\<section>\<a non-ASCII folder, kStoreLeaf>: pick, record, notrecorded, reused, viewonly, held, bindargs, written,
// rebind, shadow, otherdevice, damaged, thread, late, early (recognition at first bind: textures made before the switch loaded),
// earlycap (the bind queue's cap).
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
#include <thread>
#include <vector>
#include "ui_art_format.h"
#include "ui_art.h"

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
	file = MakeFile(want, 1, (uint32_t)px, px);   // codec 1 is not yet supported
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
	td = Desc4(); td.MipLevels = 2;
	keep.push_back(Create(g_dev, td, 1));
	CHECK(UiArt_Counts().recorded == 0);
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
	CHECK(UiArt_Counts().recorded == 0 && UiArt_Counts().notInStore == 1 && g_logText.empty());
	keep.push_back(Create(1));   // the control: the same pixels, qualifying
	CHECK(UiArt_Counts().recorded == 1 && UiArt_Counts().notInStore == 1);
	for (ID3D11Texture2D* t : keep) Rel(t);
	keep.clear();

	CHECK(Begin(root, true) == 2);   // listMisses
	keep.push_back(Create(2));
	char want[96];
	snprintf(want, sizeof want, "ui art: miss %016llx %ux%u\n", (unsigned long long)PixHash(2), 4u, 4u);
	CHECK(g_logText == want && UiArt_Counts().notInStore == 1);
	g_logText.clear();
	td = Desc4(); td.MipLevels = 2;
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
	HANDLE h = CreateThread(nullptr, 0, SwitchOffThread, nullptr, 0, nullptr);
	CHECK(h != nullptr);
	if (h)
	{
		CHECK(WaitForSingleObject(h, 10000) == WAIT_OBJECT_0);   // no deadlock
		CloseHandle(h);
	}
	CHECK(UiArt_CurrentPct() == 0);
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

static void TestMippedRecordNotLoaded()
{
	// this task loads 1-level art only: a record that says its original is mipped is refused on load (not a crash, not a half texture)
	const std::wstring root = MakeRoot(L"mipped");
	const std::wstring dir = root + L"\\150";
	CreateDirectoryW(dir.c_str(), nullptr);
	const UiArtFmt::IndexRecord r = Rec(PixHash(7), 4, 4, 150, 27, 3);   // 4 x 4 -> 6 x 6, a 3 level chain
	CHECK(WriteAll(dir + L"\\index.bin", MakeIndex(150, { r })));
	size_t chain = 0;
	for (uint32_t l = 0; l < UiArtFmt::ChainLevels(r.outW, r.outH); ++l) chain += (size_t)UiArtFmt::LevelBytes(r.outW, r.outH, l);
	Bytes f = MakeFile(r, 0, (uint32_t)chain, chain);
	char name[48];
	UiArtFmt::FileName(name, r.hash, r.w, r.h);
	CHECK(WriteAll(dir + L"\\" + std::wstring(name, name + strlen(name)), f));
	CHECK(Begin(root) == 1);
	ID3D11Texture2D* t = Create(7);
	ID3D11ShaderResourceView* v = View(t);
	UiArt_Tick(g_dev, g_ctx, 150);
	CHECK(UiArt_Counts().failed == 1 && LogHas("mipped original") && SubWidth(v) == 0);
	Rel(v); Rel(t);
	printf("ui_art_test: mipped: done\n");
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
	// negative: a 2-mip texture (seed 1's level 0) is refused by its description (1 mip, for now)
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
	Note(v6m);
	Check();
	CHECK(UiArt_Counts().checkedAtBind == c.checkedAtBind && UiArt_Counts().refusedAtBind == c.refusedAtBind + 2 && UiArt_QueueCountForTest() == 0);

	// textures the hooks saw created are marked (or recorded): their binds queue nothing
	ID3D11Texture2D* h1 = Create(2);   // in no store
	D3D11_TEXTURE2D_DESC hd = Desc4(); hd.MipLevels = 2;
	ID3D11Texture2D* h2 = Create(g_dev, hd, 1);   // not qualifying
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
	Rel(v6m); Rel(t6m); Rel(v6); Rel(t6); Rel(v5b); Rel(v5); Rel(t5); Rel(v4); Rel(t4);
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
	TestMippedRecordNotLoaded();
	TestSecondThread();
	TestLateCreation();
	TestEarly();
	TestEarlyCap();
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
	TestArtSwitch(argv[1]);
	if (expectFail) CHECK(!"--expect-fail: this check must fail");
	if (g_fails) { printf("ui_art_test: %d of %d checks FAILED\n", g_fails, g_checks); return 1; }
	printf("ui_art_test: OK %d checks\n", g_checks);
	return 0;
}
