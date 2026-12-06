// ui_art_test.cpp - unit test of composite/ui_art_format.h (the UI art store format and texture hash). Written 2026-12-06 for
// this repository (GPL-3.0-or-later). Synthetic data only; started by shell/tests/test_ui_art.py on the tests' hidden desktop.
// Sections: format (sizes, hash and its parity vector, index and file header parsing, lookup, file names).
// Usage: ui_art_test.exe <scratch folder> [--expect-fail]. Prints "ui_art_test: <section>: done" per section and
// "ui_art_test: OK <n> checks" with exit 0, or every failed check and exit 1; exit 2 without the scratch folder.
// --expect-fail adds one check that must fail (the runner's own negative).
#include <stdio.h>
#include <string.h>
#include <vector>
#include "ui_art_format.h"

static int g_checks, g_fails;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// shared with the x64 generator's test: 3x2 pixels, bytes i*37+11 mod 256, row pitch 16
static const uint64_t kParityHash = 0xebbc7cf685f1e2f5ull;

typedef std::vector<uint8_t> Bytes;

static Bytes MakeIndex(uint32_t pct, const std::vector<UiArtFmt::IndexRecord>& recs)
{
	UiArtFmt::IndexHeader h = {};
	memcpy(h.magic, UiArtFmt::kIndexMagic, 8);
	h.version = 1; h.pct = pct; h.count = (uint32_t)recs.size();
	Bytes b(32 + 32 * recs.size());
	memcpy(&b[0], &h, 32);
	if (!recs.empty()) memcpy(&b[32], &recs[0], 32 * recs.size());
	return b;
}

static UiArtFmt::IndexRecord Rec(uint64_t hash, uint32_t w, uint32_t h, uint32_t pct, uint32_t format = 27)
{
	UiArtFmt::IndexRecord r = {};
	r.hash = hash; r.w = w; r.h = h; r.format = format;
	r.outW = UiArtFmt::OutSize(w, (int)pct); r.outH = UiArtFmt::OutSize(h, (int)pct);
	return r;
}

static Bytes MakeFile(const UiArtFmt::IndexRecord& r, uint32_t codec, uint32_t storedBytes, size_t payload)
{
	UiArtFmt::FileHeader f = {};
	memcpy(f.magic, UiArtFmt::kFileMagic, 8);
	f.version = 1; f.outW = r.outW; f.outH = r.outH; f.format = r.format; f.codec = codec; f.storedBytes = storedBytes;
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
	for (int i = 0; i < 5; ++i) CHECK(IsSize(kSizes[i]));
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
	std::vector<IndexRecord> good = { Rec(5, 45, 45, 150), Rec(5, 45, 46, 150), Rec(5, 46, 1, 150), Rec(9, 8, 8, 150, 27), Rec(9, 8, 8, 150, 28) };
	Bytes gi = MakeIndex(150, good);
	IndexHeader hdr = {}; const IndexRecord* recs = nullptr;
	CHECK(ParseIndex(gi.data(), gi.size(), &hdr, &recs, &err) && hdr.count == 5 && hdr.pct == 150 && recs && recs->hash == 5);
	CHECK(ParseIndex(gi.data(), gi.size(), nullptr, nullptr, nullptr));   // outputs optional
	CHECK(MakeIndex(150, {}).size() == 32 && Parse(MakeIndex(150, {}), &err));   // an empty store is fine
	for (int p = 0; p < 5; ++p) CHECK(Parse(MakeIndex((uint32_t)kSizes[p], { Rec(1, 45, 45, (uint32_t)kSizes[p]) }), &err));

	err = nullptr;
	Bytes bad = gi; bad[0] = 'X';
	CHECK(!Parse(bad, &err) && err);
	bad = gi; bad[7] = 'A';   // magic's NUL replaced
	CHECK(!Parse(bad, &err));
	bad = gi; bad[8] = 2;     // version 2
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
		h.version = 1; h.pct = 150; h.count = 0x08000001u;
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
	CHECK(!Find(&good[0], 5, 5, 45, 45, 28));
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
	file = MakeFile(want, 0, (uint32_t)px, px); file[8] = 2;
	CHECK(!ParseFileHeader(file.data(), file.size(), want, &fh, &err));
	file = MakeFile(want, 0, (uint32_t)px, px);
	IndexRecord wrongW = want; wrongW.outW = 69;
	CHECK(!ParseFileHeader(file.data(), file.size(), wrongW, &fh, &err));
	IndexRecord wrongH = want; wrongH.outH = 69;
	CHECK(!ParseFileHeader(file.data(), file.size(), wrongH, &fh, &err));
	IndexRecord wrongF = want; wrongF.format = 28;
	CHECK(!ParseFileHeader(file.data(), file.size(), wrongF, &fh, &err));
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
	printf("ui_art_test: format: done\n");
}

int main(int argc, char** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	if (argc < 2 || !argv[1][0] || argv[1][0] == '-') { printf("usage: ui_art_test.exe <scratch folder> [--expect-fail]\n"); return 2; }
	const bool expectFail = argc > 2 && !strcmp(argv[2], "--expect-fail");
	TestFormat();
	if (expectFail) CHECK(!"--expect-fail: this check must fail");
	if (g_fails) { printf("ui_art_test: %d of %d checks FAILED\n", g_fails, g_checks); return 1; }
	printf("ui_art_test: OK %d checks\n", g_checks);
	return 0;
}
