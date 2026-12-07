// test_fonts.cpp - unit tests of vp64fonts (pack and DDS I/O, image operations, .ggxml, the synthetic install, effects). Synthetic data only: nothing here is derived from
// the game. Built by fonts/CMakeLists.txt (x64 tree); run by ctest and under AddressSanitizer by fonts/test_asan.py.
//
//   test_fonts <scratch folder>
//   test_fonts --make-synth <folder>     writes the default synthetic install into <folder> and exits 0 (used by Python tests)
//
// Files are written only under <scratch folder>. Exit 0 when every check passes, 1 otherwise, 2 on usage.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include "synth_font.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <thread>

using namespace Vp64Fonts;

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

typedef std::vector<uint8_t> Bytes;
void P32(Bytes& b, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i)));
}
void Set32(Bytes& b, size_t p, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b[p + (size_t)i] = (uint8_t)(v >> (8 * i));
}
uint32_t Get32(const Bytes& b, size_t p)
{
	return (uint32_t)b[p] | ((uint32_t)b[p + 1] << 8) | ((uint32_t)b[p + 2] << 16) | ((uint32_t)b[p + 3] << 24);
}

struct Entry
{
	std::string name;
	Bytes data;
};

// A pack in the game's layout (see vp64_fonts.h); header and entry layout written independently of the reader.
Bytes MakePack(const std::vector<Entry>& es)
{
	Bytes b;
	P32(b, 1);
	b.push_back('F'), b.push_back('P'), b.push_back('K'), b.push_back('_');
	b.push_back(0), b.push_back(0);
	P32(b, (uint32_t)es.size());
	size_t indexLen = 0;
	for (size_t i = 0; i < es.size(); ++i) indexLen += 4 + es[i].name.size() + ((4 - (es[i].name.size() & 3)) & 3) + 16;
	size_t off = 14 + indexLen;
	for (size_t i = 0; i < es.size(); ++i)
	{
		P32(b, (uint32_t)es[i].name.size());
		b.insert(b.end(), es[i].name.begin(), es[i].name.end());
		for (size_t k = es[i].name.size(); k & 3; ++k) b.push_back(0);
		P32(b, 7);
		P32(b, 9);
		P32(b, (uint32_t)es[i].data.size());
		P32(b, (uint32_t)off);
		off += es[i].data.size();
	}
	for (size_t i = 0; i < es.size(); ++i) b.insert(b.end(), es[i].data.begin(), es[i].data.end());
	return b;
}

bool WriteFile(const std::wstring& path, const Bytes& b)
{
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) return false;
	const bool ok = b.empty() || fwrite(&b[0], 1, b.size(), f) == b.size();
	return fclose(f) == 0 && ok;
}

// A 128-byte DDS header for an uncompressed single-channel surface; tag is "" or e.g. "BC004".
Bytes DdsHeader(int w, int h, int bits, const char* tag)
{
	Bytes b(128, 0);
	memcpy(&b[0], "DDS ", 4);
	Set32(b, 4, 124);
	Set32(b, 8, 0x1007);
	Set32(b, 12, (uint32_t)h);
	Set32(b, 16, (uint32_t)w);
	Set32(b, 20, 77);  // a pitch the writer must clear
	Set32(b, 28, 0);
	Set32(b, 76, 32);
	Set32(b, 80, 2);
	Set32(b, 88, (uint32_t)bits);
	Set32(b, 108, 0x1000);
	for (size_t i = 0; tag[i]; ++i) b[0x74 + i] = (uint8_t)tag[i];
	return b;
}
Bytes Dds8(int w, int h, const std::vector<uint8_t>& px, const char* tag)
{
	Bytes b = DdsHeader(w, h, 8, tag);
	b.insert(b.end(), px.begin(), px.end());
	return b;
}
Bytes Dds16(int w, int h, const std::vector<uint16_t>& px)
{
	Bytes b = DdsHeader(w, h, 16, "");
	for (size_t i = 0; i < px.size(); ++i) b.push_back((uint8_t)px[i]), b.push_back((uint8_t)(px[i] >> 8));
	return b;
}

void TestFpkReadsSyntheticPack()
{
	std::vector<Entry> es(3);
	es[0].name = "Alpha.dds";  // 9 characters: odd length
	es[0].data = Bytes(5, 0xAB);
	es[1].name = "b";  // 1 character
	es[1].data.push_back(1), es[1].data.push_back(2), es[1].data.push_back(3);
	es[2].name = "SubDir_Name.TXT";  // 15 characters
	es[2].data = Bytes();
	const std::wstring path = g_scratch + L"\\synth.fpk";
	CHECK(WriteFile(path, MakePack(es)));
	Pack p;
	std::string err;
	CHECK(ReadFpk(path, p, err));
	CHECK(p.size() == 3);
	CHECK(p.count("alpha.dds") == 1 && p["alpha.dds"] == es[0].data);
	CHECK(p.count("b") == 1 && p["b"] == es[1].data);
	CHECK(p.count("subdir_name.txt") == 1 && p["subdir_name.txt"].empty());
	CHECK(p.count("Alpha.dds") == 0);
	CHECK(!ReadFpk(g_scratch + L"\\nonexistent.fpk", p, err) && !err.empty());
}

void TestFpkRejectsBadMagic()
{
	std::vector<Entry> es(1);
	es[0].name = "a.dds";
	es[0].data = Bytes(4, 1);
	Bytes b = MakePack(es);
	b[5] = 'X';
	const std::wstring path = g_scratch + L"\\badmagic.fpk";
	CHECK(WriteFile(path, b));
	Pack p;
	std::string err;
	CHECK(!ReadFpk(path, p, err));
	CHECK(err.find("magic") != std::string::npos);
	CHECK(p.empty());
	CHECK(WriteFile(path, Bytes(6, 0)));  // shorter than the header
	err.clear();
	CHECK(!ReadFpk(path, p, err) && err.find("magic") != std::string::npos);
}

void TestFpkRejectsTruncatedIndex()
{
	std::vector<Entry> es(2);
	es[0].name = "first.dds";
	es[0].data = Bytes(8, 2);
	es[1].name = "second.dds";
	es[1].data = Bytes(8, 3);
	const Bytes full = MakePack(es);
	const std::wstring path = g_scratch + L"\\trunc.fpk";
	Pack p;
	std::string err;
	// Cut inside the second entry's name/fields.
	Bytes cut(full.begin(), full.begin() + 14 + 4 + 12 + 16 + 4 + 5);
	CHECK(WriteFile(path, cut));
	CHECK(!ReadFpk(path, p, err));
	CHECK(err.find("truncated") != std::string::npos);
	// A count larger than the entries present.
	Bytes more = full;
	Set32(more, 10, 50);
	CHECK(WriteFile(path, more));
	err.clear();
	CHECK(!ReadFpk(path, p, err) && err.find("truncated") != std::string::npos);
	// Entry data cut off: the index is whole, the data is not.
	Bytes shortData(full.begin(), full.end() - 3);
	CHECK(WriteFile(path, shortData));
	err.clear();
	CHECK(!ReadFpk(path, p, err) && err.find("beyond") != std::string::npos);
}

void TestBlockTag()
{
	CHECK(BlockTag(Dds8(4, 4, std::vector<uint8_t>(16, 0), "BC004")) == 4);
	CHECK(BlockTag(Dds8(4, 4, std::vector<uint8_t>(16, 0), "BC016")) == 16);
	CHECK(BlockTag(Dds8(4, 4, std::vector<uint8_t>(16, 0), "")) == 0);
	CHECK(BlockTag(Dds8(4, 4, std::vector<uint8_t>(16, 0), "BCxx4")) == 0);
	CHECK(BlockTag(Bytes(10, 0)) == 0);
}

void TestLoadTextureUntagged()
{
	Pack pack;
	std::vector<uint8_t> px(6 * 3);
	for (size_t i = 0; i < px.size(); ++i) px[i] = (uint8_t)(i * 13);
	pack["plain.dds"] = Dds8(6, 3, px, "");
	std::vector<uint16_t> p16(4 * 2);
	for (size_t i = 0; i < p16.size(); ++i) p16[i] = (uint16_t)(300 + i);
	pack["wide.dds"] = Dds16(4, 2, p16);
	Image im;
	std::string err;
	CHECK(LoadTexture(pack, "plain.dds", im, err));
	CHECK(im.w == 6 && im.h == 3 && im.px.size() == 18);
	bool same = im.px.size() == px.size();
	for (size_t i = 0; same && i < px.size(); ++i) same = im.px[i] == (float)px[i];
	CHECK(same);
	CHECK(im.at(2, 1) == (float)px[1 * 6 + 2]);
	CHECK(LoadTexture(pack, "wide.dds", im, err));
	CHECK(im.w == 4 && im.h == 2 && im.at(3, 1) == 307.0f);
	CHECK(!LoadTexture(pack, "absent.dds", im, err) && err.find("absent.dds") != std::string::npos);
	Pack bad;
	bad["short.dds"] = Dds8(8, 8, std::vector<uint8_t>(10, 0), "");  // surface larger than the data
	CHECK(!LoadTexture(bad, "short.dds", im, err) && !err.empty());
	bad["junk.dds"] = Bytes(200, 7);
	CHECK(!LoadTexture(bad, "junk.dds", im, err) && err.find("not a DDS") != std::string::npos);
}

// A 16x8 logical image of 4x4 tiles, 4x2 tiles, only two distinct tiles. The atlas holds them (8x4: two tiles per row).
void TestLoadTextureTaggedRebuildsTiles()
{
	const int n = 4;
	uint8_t tileA[16], tileB[16];
	for (int i = 0; i < 16; ++i) tileA[i] = (uint8_t)(10 + i), tileB[i] = (uint8_t)(200 - 3 * i);
	// Atlas 8 wide x 4 tall: tile 0 (A) left, tile 1 (B) right.
	std::vector<uint8_t> atlas(8 * 4);
	for (int y = 0; y < 4; ++y)
		for (int x = 0; x < 4; ++x) atlas[(size_t)(y * 8 + x)] = tileA[y * 4 + x], atlas[(size_t)(y * 8 + 4 + x)] = tileB[y * 4 + x];
	const uint16_t layout[2][4] = {{0, 1, 1, 0}, {1, 1, 0, 0}};
	std::vector<uint16_t> index;
	for (int y = 0; y < 2; ++y)
		for (int x = 0; x < 4; ++x) index.push_back(layout[y][x]);
	Pack pack;
	pack["tex.dds"] = Dds8(8, 4, atlas, "BC004");
	pack["tex-index.dds"] = Dds16(4, 2, index);
	Image im;
	std::string err;
	CHECK(LoadTexture(pack, "tex.dds", im, err));
	CHECK(im.w == 16 && im.h == 8);
	bool ok = im.w == 16 && im.h == 8;
	for (int y = 0; ok && y < 8; ++y)
		for (int x = 0; ok && x < 16; ++x)
		{
			const uint8_t* t = layout[y / n][x / n] ? tileB : tileA;
			ok = im.at(x, y) == (float)t[(y % n) * n + (x % n)];
		}
	CHECK(ok);
	// An index entry past the atlas is an error, not an out-of-range read.
	index[3] = 5;
	pack["tex-index.dds"] = Dds16(4, 2, index);
	CHECK(!LoadTexture(pack, "tex.dds", im, err) && err.find("outside") != std::string::npos);
}

void TestLoadTextureTaggedMissingIndexFails()
{
	Pack pack;
	pack["tex.dds"] = Dds8(8, 4, std::vector<uint8_t>(32, 1), "BC004");
	Image im;
	std::string err;
	CHECK(!LoadTexture(pack, "tex.dds", im, err));
	CHECK(err.find("tex-index.dds") != std::string::npos);
	pack["tex-index.dds"] = Dds8(4, 2, std::vector<uint8_t>(8, 0), "");  // present but 8 bit
	CHECK(!LoadTexture(pack, "tex.dds", im, err) && err.find("16 bit") != std::string::npos);
}

// A tag with a large n and a large index would ask for gigabytes: an error naming the texture, not an exception.
void TestLoadTextureTaggedBoundsOutputSize()
{
	Pack pack;
	pack["huge.dds"] = Dds8(99, 99, std::vector<uint8_t>(99 * 99, 1), "BC099");
	pack["huge-index.dds"] = Dds16(600, 600, std::vector<uint16_t>(600 * 600, 0));  // 59400 x 59400 logical
	Image im;
	std::string err;
	bool threw = false;
	bool ok = true;
	try
	{
		ok = LoadTexture(pack, "huge.dds", im, err);
	}
	catch (...)
	{
		threw = true;
	}
	CHECK(!threw);
	CHECK(!ok);
	CHECK(err.find("huge.dds") != std::string::npos);
}

Image Filled(int w, int h, float base)
{
	Image im(w, h);
	for (size_t i = 0; i < im.px.size(); ++i) im.px[i] = base + (float)(i % 7);
	return im;
}

// Two levels through WriteA8Levels (the two-level writer, only the tests called it, is gone: Task 32).
Bytes WriteA8Two(const Bytes& orig, const Image& l0, const Image& l1)
{
	std::vector<const Image*> lv;
	lv.push_back(&l0), lv.push_back(&l1);
	return WriteA8Levels(orig, lv);
}

void TestWriteA8TwoLevelsHeaderAndLevels()
{
	Bytes orig = DdsHeader(4, 2, 8, "BC004");  // the game's tagged header: the writer must clear the tag
	orig[0x79] = orig[0x7A] = orig[0x7B] = 0x55;  // bytes after the tag text are cleared too
	const Image l0 = Filled(8, 4, 20.0f);
	Image l1(4, 2);
	for (size_t i = 0; i < l1.px.size(); ++i) l1.px[i] = (float)(i * 30);
	const Bytes o = WriteA8Two(orig, l0, l1);
	CHECK(o.size() == 128 + (size_t)(8 * 4) + (size_t)(4 * 2));
	bool hdrOk = o.size() >= 128;
	for (size_t i = 0; hdrOk && i < 128; ++i)
	{
		if (i >= 8 && i < 12) continue;
		if (i >= 12 && i < 24) continue;
		if (i >= 28 && i < 32) continue;
		if (i >= 108 && i < 112) continue;
		if (i >= 0x74 && i < 0x7C) continue;
		hdrOk = o[i] == orig[i];
	}
	CHECK(hdrOk);
	CHECK(Get32(o, 12) == 4 && Get32(o, 16) == 8);
	CHECK(Get32(o, 20) == 0);
	CHECK(Get32(o, 8) == (0x1007u | 0x20000u));
	CHECK(Get32(o, 28) == 2);
	CHECK(Get32(o, 108) == (0x1000u | 0x400008u));
	bool zero = true;
	for (size_t i = 0x74; i < 0x7C; ++i) zero = zero && o[i] == 0;
	CHECK(zero);
	CHECK(BlockTag(o) == 0);
	CHECK(Get32(o, 88) == 8 && Get32(o, 80) == 2);
	bool lv0 = true, lv1 = true;
	for (size_t i = 0; i < 32; ++i) lv0 = lv0 && o[128 + i] == (uint8_t)(20 + i % 7);
	for (size_t i = 0; i < 8; ++i) lv1 = lv1 && o[128 + 32 + i] == (uint8_t)(i * 30);
	CHECK(lv0);
	CHECK(lv1);
	// A header shorter than 128 bytes is padded, not read past its end.
	const Bytes shortHdr(40, 0);
	CHECK(WriteA8Two(shortHdr, l0, l1).size() == 128 + 32 + 8);
}

void TestWriteA8TwoLevelsRoundsHalfToEven()
{
	const Bytes orig = DdsHeader(2, 1, 8, "");
	Image l0(4, 2);
	const float v[8] = {2.5f, 3.5f, -1.0f, 300.0f, 0.5f, 1.5f, 254.6f, 255.0f};
	for (int i = 0; i < 8; ++i) l0.px[(size_t)i] = v[i];
	Image l1(2, 1);
	l1.px[0] = 2.5f;
	l1.px[1] = 3.5f;
	const Bytes o = WriteA8Two(orig, l0, l1);
	CHECK(o.size() == 128 + 8 + 2);
	CHECK(o[128] == 2 && o[129] == 4 && o[130] == 0 && o[131] == 255);
	CHECK(o[132] == 0 && o[133] == 2 && o[134] == 255 && o[135] == 255);
	CHECK(o[136] == 2 && o[137] == 4);
}
void TestWriteA8LevelsThreeLevels()
{
	Bytes orig = DdsHeader(4, 2, 8, "BC004");
	orig[0x79] = orig[0x7A] = orig[0x7B] = 0x55;
	const Image l0 = Filled(16, 8, 10.0f), l1 = Filled(8, 4, 20.5f);
	Image l2(4, 2);
	for (size_t i = 0; i < l2.px.size(); ++i) l2.px[i] = (float)(i * 30);
	std::vector<const Image*> lv;
	lv.push_back(&l0), lv.push_back(&l1), lv.push_back(&l2);
	const Bytes o = WriteA8Levels(orig, lv);
	CHECK(o.size() == 128 + (size_t)(16 * 8) + (size_t)(8 * 4) + (size_t)(4 * 2));
	if (o.size() != 128 + 128 + 32 + 8) return;
	bool hdrOk = true;
	for (size_t i = 0; i < 128; ++i)
	{
		if ((i >= 8 && i < 24) || (i >= 28 && i < 32) || (i >= 108 && i < 112) || (i >= 0x74 && i < 0x7C)) continue;
		hdrOk = hdrOk && o[i] == orig[i];
	}
	CHECK(hdrOk);
	CHECK(Get32(o, 12) == 8 && Get32(o, 16) == 16 && Get32(o, 20) == 0);
	CHECK(Get32(o, 8) == (0x1007u | 0x20000u) && Get32(o, 28) == 3 && Get32(o, 108) == (0x1000u | 0x400008u));
	bool zero = true;
	for (size_t i = 0x74; i < 0x7C; ++i) zero = zero && o[i] == 0;
	CHECK(zero);
	bool lv0 = true, lv1 = true, lv2 = true;
	for (size_t i = 0; i < 128; ++i) lv0 = lv0 && o[128 + i] == (uint8_t)(10 + i % 7);
	for (size_t i = 0; i < 32; ++i) lv1 = lv1 && o[256 + i] == (uint8_t)nearbyintf(20.5f + (float)(i % 7));  // half to even, as the 2-level writer
	for (size_t i = 0; i < 8; ++i) lv2 = lv2 && o[288 + i] == (uint8_t)(i * 30);
	CHECK(lv0 && lv1 && lv2);
	// two levels: the first two levels' bytes of the three-level file under a two-level header (also with a short header)
	std::vector<const Image*> two;
	two.push_back(&l1), two.push_back(&l2);
	const Bytes t2 = WriteA8Levels(orig, two);
	CHECK(t2.size() == 128 + 32 + 8 && Get32(t2, 28) == 2 && Get32(t2, 12) == 4 && Get32(t2, 16) == 8 &&
	      std::equal(t2.begin() + 128, t2.end(), o.begin() + 256));
	const Bytes shortHdr(40, 0);
	CHECK(WriteA8Levels(shortHdr, two).size() == 128 + 32 + 8);
	CHECK(WriteA8Levels(shortHdr, lv).size() == 128 + 128 + 32 + 8);
	CHECK(WriteA8Levels(orig, two) != WriteA8Levels(orig, lv));  // negative
}

// ---- image operations (Task 3) ----
// Reference values: scipy 1.18.1 / numpy 2.5.5 on the synthetic inputs below (computed once offline; script not committed):
//   ndimage.zoom(a, 3, order=3, mode='grid-constant', grid_mode=True) and ndimage.gaussian_filter(b, 1.3, mode='constant', truncate=4.0).
const float kZoomIn[20] = {0, 10, 200, 30, 0, 5, 255, 128, 60, 9, 0, 90, 255, 255, 40, 20, 0, 7, 100, 250};
const double kZoomRef[180] = {7.6919,-0.8691,-22.7525,-38.4983,-23.1766,36.7886,109.5561,151.9307,134.0289,79.2146,24.1635,-2.8391,-7.0689,-2.1919,0.7028,5.5956,0.0000,-13.7722,-17.9203,10.0000,80.9288,159.7892,200.0000,170.0570,98.7636,30.0000,-2.6383,-6.6953,-0.0000,3.0887,-4.6208,2.3818,21.9673,53.7787,96.2507,144.6087,181.2434,185.3363,144.6491,81.2630,25.8392,1.3321,-0.1303,5.8732,6.9902,-17.6877,4.7251,65.2910,139.8973,195.7023,208.0873,185.3280,143.9233,98.7321,58.0544,28.5500,14.5518,11.0848,10.8470,8.1479,-26.3613,5.0000,90.1852,190.7627,255.0000,246.5593,190.6810,128.0000,90.0591,72.0320,60.0000,43.3153,24.4133,9.0000,1.2722,-25.3134,2.1723,78.8792,171.9360,236.7735,241.9705,208.6958,171.2663,154.8907,148.3455,131.2991,90.2955,39.3799,-0.5270,-14.2456,-16.8757,-0.8091,46.5747,109.9143,167.5898,203.2714,221.7896,233.2651,243.5179,241.1656,210.5256,143.6780,63.7560,1.6557,-20.2914,-5.2953,0.0000,16.7167,46.4289,90.0000,146.1638,205.1353,255.0000,284.7393,286.9188,255.0000,188.0272,107.3748,40.0000,5.9298,5.5551,6.8917,6.8204,13.7039,37.9514,85.4428,143.9392,196.6725,229.9218,242.1558,234.8904,210.1648,172.1106,125.3830,75.3882,13.3002,15.5484,10.6836,5.9363,10.9756,32.2770,63.5412,95.2756,120.7051,143.9267,171.7551,205.9441,228.0035,214.3821,151.7539,15.9389,20.0000,16.1745,7.8162,0.0000,-3.0716,-0.6852,7.0000,21.2970,49.4062,100.0000,173.4762,237.1345,250.0000,186.8722,12.4626,16.1866,14.0836,7.0617,-3.0237,-14.0596,-22.9001,-26.1415,-19.7985,2.4414,47.4727,115.0315,176.2233,194.9952,148.7663};
const float kGaussIn[42] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 100, 50, 0, 0, 0, 0,
                            0, 0, 0, 0, 200, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 30};
const double kGaussRef[42] = {8.0839,17.3487,21.8590,16.2239,7.4280,2.3509,0.5756,13.9002,28.0358,34.5608,26.9231,14.6928,6.2905,2.0374,15.7169,28.4338,34.3849,30.2300,21.6562,12.2283,4.6921,16.0560,21.8673,24.0961,24.8067,22.9785,15.4787,6.7329,21.0879,19.4710,15.0424,15.0180,15.9680,12.2403,6.4216,24.7199,19.3273,10.1736,6.7657,7.0554,6.4506,4.5968};

uint32_t g_rng = 12345;
uint32_t Rnd()
{
	g_rng = g_rng * 1664525u + 1013904223u;
	return g_rng >> 8;
}

void TestZoomCubicMatchesReference()
{
	Image a(5, 4);
	for (int i = 0; i < 20; ++i) a.px[(size_t)i] = kZoomIn[i];
	Image z = ZoomCubic(a, 3);
	CHECK(z.w == 15 && z.h == 12);
	double worst = 1e9;
	if (z.w == 15 && z.h == 12)
	{
		worst = 0;
		for (int i = 0; i < 180; ++i) worst = std::max(worst, std::fabs((double)z.px[(size_t)i] - kZoomRef[i]));
	}
	CHECK(worst < 1e-3);
	// Negative: a changed input no longer matches the reference.
	a.at(2, 1) += 50;
	Image z2 = ZoomCubic(a, 3);
	CHECK(z2.w == 15 && std::fabs(z2.at(7, 4) - (float)kZoomRef[4 * 15 + 7]) > 1.0f);
}

void TestZoomCubicConstantStaysConstant()
{
	Image a(24, 22);
	for (size_t i = 0; i < a.px.size(); ++i) a.px[i] = 100.0f;
	Image z = ZoomCubic(a, 4);
	CHECK(z.w == 96 && z.h == 88);
	bool ok = z.w == 96 && z.h == 88;
	for (int y = 32; ok && y < 56; ++y)
		for (int x = 32; x < 64; ++x)
			if (std::fabs(z.at(x, y) - 100.0f) > 0.01f) ok = false;
	CHECK(ok);
	CHECK(z.w == 96 && std::fabs(z.at(0, 0) - 100.0f) > 1.0f);  // zero outside: the corner is not constant
}

void TestGaussianSum()
{
	Image a(41, 41);
	a.at(20, 20) = 1000.0f;
	Gaussian(a, 2.0);
	double s = 0;
	for (size_t i = 0; i < a.px.size(); ++i) s += a.px[i];
	CHECK(std::fabs(s - 1000.0) < 0.5);
	CHECK(a.at(20, 20) > a.at(21, 20) && a.at(21, 20) > a.at(22, 20));
	CHECK(std::fabs(a.at(19, 20) - a.at(21, 20)) < 1e-3f && std::fabs(a.at(20, 18) - a.at(20, 22)) < 1e-3f);
	// Negative: zero outside, so ink at the edge loses energy.
	Image e(9, 9);
	e.at(0, 0) = 1000.0f;
	Gaussian(e, 2.0);
	double se = 0;
	for (size_t i = 0; i < e.px.size(); ++i) se += e.px[i];
	CHECK(se < 400.0);
}

void TestGaussianMatchesReference()
{
	Image b(7, 6);
	for (int i = 0; i < 42; ++i) b.px[(size_t)i] = kGaussIn[i];
	Gaussian(b, 1.3);
	double worst = 0;
	for (int i = 0; i < 42; ++i) worst = std::max(worst, std::fabs((double)b.px[(size_t)i] - kGaussRef[i]));
	CHECK(worst < 1e-3);
	CHECK(b.w == 7 && b.h == 6);
}

void TestDistanceExactAgainstBruteForce()
{
	const int W = 17, H = 13;
	bool allOk = true;
	for (int seed = 0; seed < 20; ++seed)
	{
		g_rng = 1000u + (uint32_t)seed * 7919u;
		std::vector<uint8_t> ink((size_t)W * H);
		uint32_t density = 2 + (uint32_t)seed % 8;  // sparse to dense
		bool any = false;
		for (size_t i = 0; i < ink.size(); ++i)
		{
			ink[i] = (Rnd() % 100) < density ? 1 : 0;
			any = any || ink[i];
		}
		if (!any) ink[(size_t)(seed % (W * H))] = 1;
		std::vector<float> d = DistanceToInk(ink, W, H);
		if (d.size() != ink.size())
		{
			allOk = false;
			continue;
		}
		for (int y = 0; y < H; ++y)
			for (int x = 0; x < W; ++x)
			{
				double best = 1e30;
				for (int yy = 0; yy < H; ++yy)
					for (int xx = 0; xx < W; ++xx)
						if (ink[(size_t)yy * W + xx])
							best = std::min(best, (double)((x - xx) * (x - xx) + (y - yy) * (y - yy)));
				if (std::fabs((double)d[(size_t)y * W + x] - std::sqrt(best)) > 1e-4) allOk = false;
			}
	}
	CHECK(allOk);
	// A single ink pixel: distance 0 there, 1 beside it, sqrt 2 on the diagonal.
	std::vector<uint8_t> one(9, 0);
	one[4] = 1;
	std::vector<float> d1 = DistanceToInk(one, 3, 3);
	CHECK(d1.size() == 9 && d1[4] == 0.0f && d1[1] == 1.0f && std::fabs(d1[0] - 1.41421356f) < 1e-5f);
}

void TestDistanceNoInk()
{
	std::vector<uint8_t> none(20, 0);
	std::vector<float> d = DistanceToInk(none, 5, 4);
	bool big = d.size() == 20;
	for (size_t i = 0; i < d.size(); ++i) big = big && d[i] > 1e6f;
	CHECK(big);
	none[7] = 1;  // negative: with one ink pixel the values are small again
	CHECK(DistanceToInk(none, 5, 4)[0] < 10.0f);
}

void TestBilinearAtCentresAndHalves()
{
	Image a(3, 2);
	const float v[6] = {10, 20, 30, 40, 60, 80};
	for (int i = 0; i < 6; ++i) a.px[(size_t)i] = v[i];
	CHECK(SampleBilinear(a, 1.0, 0.0) == 20.0f);
	CHECK(SampleBilinear(a, 2.0, 1.0) == 80.0f);
	CHECK(std::fabs(SampleBilinear(a, 0.5, 0.0) - 15.0f) < 1e-5f);
	CHECK(std::fabs(SampleBilinear(a, 0.0, 0.5) - 25.0f) < 1e-5f);
	CHECK(std::fabs(SampleBilinear(a, 0.5, 0.5) - 32.5f) < 1e-5f);
	// Zero outside (negative cases).
	CHECK(SampleBilinear(a, -1.5, 0.0) == 0.0f && SampleBilinear(a, 0.0, 3.0) == 0.0f && SampleBilinear(a, 5.0, 5.0) == 0.0f);
	// scipy map_coordinates(order=1, mode='constant'): 0 anywhere outside [0, n-1], no blending in the half-pixel band.
	CHECK(SampleBilinear(a, -0.5, 0.0) == 0.0f && SampleBilinear(a, 2.5, 0.0) == 0.0f && SampleBilinear(a, 0.5, -0.5) == 0.0f);
	CHECK(SampleBilinear(a, 0.5, 1.5) == 0.0f);
	CHECK(SampleBilinear(a, 2.0, 0.5) == 55.0f && std::fabs(SampleBilinear(a, 1.9, 1.0) - 78.0f) < 1e-4f);  // at and just inside n-1
}

void TestGaussianReflectMatchesReference()
{
	// scipy 1.18.1: gaussian_filter(a, 2.0, mode='reflect') of [[10,20,30,40],[50,60,70,80],[90,5,15,25]] (kernel radius 8 > size).
	const double ref[12] = {39.8416, 40.3126, 41.1130, 41.7736, 41.0021, 41.0686, 41.3242, 41.6184, 42.1543, 41.8153, 41.5246, 41.4516};
	const float in[12] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 5, 15, 25};
	Image a(4, 3);
	for (int i = 0; i < 12; ++i) a.px[(size_t)i] = in[i];
	Image z = a;
	Gaussian(a, 2.0, Edge::Reflect);
	double worst = 0;
	for (int i = 0; i < 12; ++i) worst = std::max(worst, std::fabs((double)a.px[(size_t)i] - ref[i]));
	CHECK(worst < 1e-3);
	double sum = 0, sumIn = 0;
	for (int i = 0; i < 12; ++i) sum += a.px[(size_t)i], sumIn += in[i];
	CHECK(std::fabs(sum - sumIn) < 0.01);  // reflect conserves the total
	Gaussian(z, 2.0, Edge::Zero);  // negative: zero mode differs
	CHECK(std::fabs(z.px[0] - a.px[0]) > 5.0f);
}

void TestShiftMatchesScipyEdges()
{
	// scipy 1.18.1: ndimage.shift(a, (dy, dx), order=1, mode='constant') of the 3x4 array [[10,20,30,40],[50,60,70,80],[90,5,15,25]].
	const float in[12] = {10, 20, 30, 40, 50, 60, 70, 80, 90, 5, 15, 25};
	Image a(4, 3);
	for (int i = 0; i < 12; ++i) a.px[(size_t)i] = in[i];
	Image s = ShiftBilinear(a, 0.5, 0.0);  // (dx, dy) = (0.5, 0): left column 0, no blending to zero, last column 35
	const float r1[12] = {0, 15, 25, 35, 0, 55, 65, 75, 0, 47.5f, 10, 20};
	bool ok = true;
	for (int i = 0; i < 12; ++i) ok = ok && std::fabs(s.px[(size_t)i] - r1[i]) < 1e-3f;
	CHECK(ok);
	Image t = ShiftBilinear(a, 0.3, 0.7);
	const float r2[12] = {0, 0, 0, 0, 0, 29, 39, 49, 0, 49.05f, 50.5f, 60.5f};
	ok = true;
	for (int i = 0; i < 12; ++i) ok = ok && std::fabs(t.px[(size_t)i] - r2[i]) < 1e-3f;
	CHECK(ok);
	Image u = ShiftBilinear(a, -0.4, 0.0);  // last column is out of range: 0; first column 14 = 0.4*20+0.6*10 interpolation
	CHECK(std::fabs(u.at(0, 0) - 14.0f) < 1e-3f && u.at(3, 0) == 0.0f && std::fabs(u.at(2, 2) - 19.0f) < 1e-3f);
}

void TestBoxDownAverages()
{
	Image a(4, 4);
	for (int i = 0; i < 16; ++i) a.px[(size_t)i] = (float)i;
	Image d = BoxDown(a, 2);
	CHECK(d.w == 2 && d.h == 2);
	if (d.w == 2 && d.h == 2) CHECK(d.at(0, 0) == 2.5f && d.at(1, 0) == 4.5f && d.at(0, 1) == 10.5f && d.at(1, 1) == 12.5f);
	Image same = BoxDown(a, 1);
	CHECK(same.w == 4 && same.px == a.px);
	Image odd = BoxDown(Image(5, 3), 2);  // trailing partial cells are dropped
	CHECK(odd.w == 2 && odd.h == 1);
}

void TestShiftByWholePixelIsExact()
{
	Image a(4, 3);
	for (int i = 0; i < 12; ++i) a.px[(size_t)i] = (float)(i + 1);
	Image s = ShiftBilinear(a, 1.0, 1.0);
	CHECK(s.w == 4 && s.h == 3);
	bool ok = s.w == 4 && s.h == 3;
	for (int y = 0; ok && y < 3; ++y)
		for (int x = 0; x < 4; ++x)
		{
			float want = (x >= 1 && y >= 1) ? a.at(x - 1, y - 1) : 0.0f;
			if (s.at(x, y) != want) ok = false;
		}
	CHECK(ok);
	Image z = ShiftBilinear(a, 0.0, 0.0);
	CHECK(z.px == a.px);
	Image h = ShiftBilinear(a, 0.5, 0.0);  // half a pixel right: mean of the left neighbour and itself
	CHECK(std::fabs(h.at(2, 0) - 0.5f * (a.at(1, 0) + a.at(2, 0))) < 1e-5f);
	Image n = ShiftBilinear(a, -1.0, 0.0);
	CHECK(n.at(0, 1) == a.at(1, 1) && n.at(3, 1) == 0.0f);
}


// ---- .ggxml, the synthetic install, effects -------------------------------------------------------------------------------

std::wstring g_synthRoot;
SynthInstall g_si;

bool SameGlyph(const Glyph& a, const Glyph& b)
{
	return a.ch == b.ch && a.u == b.u && a.v == b.v && a.width == b.width && a.height == b.height && a.a == b.a && a.b == b.b &&
	       a.c == b.c && a.originx == b.originx && a.originy == b.originy;
}
bool SameFont(const Font& a, const Font& b)
{
	if (a.pt != b.pt || a.texW != b.texW || a.texH != b.texH || a.textures != b.textures || a.glyphs.size() != b.glyphs.size()) return false;
	for (size_t i = 0; i < a.glyphs.size(); ++i)
		if (!SameGlyph(a.glyphs[i], b.glyphs[i])) return false;
	return true;
}
const Glyph* FindGlyph(const Font& f, int ch)
{
	for (size_t i = 0; i < f.glyphs.size(); ++i)
		if (f.glyphs[i].ch == ch) return &f.glyphs[i];
	return NULL;
}
bool WriteText(const std::wstring& path, const std::string& s) { return WriteFile(path, Bytes(s.begin(), s.end())); }
std::string ReadText(const std::wstring& path)
{
	std::string s;
	FILE* f = _wfopen(path.c_str(), L"rb");
	if (!f) return s;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
	fclose(f);
	return s;
}

void TestSynthInstallBuilds()
{
	g_synthRoot = g_scratch + L"\\synth dir \u00e9";  // a space and a non-ASCII character: wide paths end to end
	g_si = MakeSynthInstall(g_synthRoot);
	CHECK(g_si.ok);
	if (!g_si.ok) printf("  synth: %s\n", g_si.err.c_str());
	CHECK(g_si.fonts.size() == 6);
	CHECK(GetFileAttributesW((g_synthRoot + L"\\Resource\\DX9\\UITextures.fpk").c_str()) != INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW((g_synthRoot + L"\\Assets\\UI\\Fonts\\Tw Cent MT\\TwCenMT14.ggxml").c_str()) != INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW((g_synthRoot + L"\\Assets\\UI\\Fonts\\Tw Cent MT\\TwCenMT24.ggxml").c_str()) != INVALID_FILE_ATTRIBUTES);
}

void TestGgxmlParsesSyntheticFont()
{
	const SynthFont* s18 = g_si.Find(18);
	CHECK(s18 != NULL);
	if (!s18) return;
	Font f;
	std::string err;
	CHECK(ParseGgxml(s18->ggxmlPath, f, err));
	CHECK(f.pt == 18.0 && f.texW == 512 && f.texH == 512);
	CHECK(f.textures.size() == 5);
	if (f.textures.size() == 5)
	{
		CHECK(f.textures[0].first == "" && f.textures[0].second == "TwCenMT18.dds");
		CHECK(f.textures[1].first == "TwCenMT18Base" && f.textures[1].second == "TwCenMT18Base.dds");
		CHECK(f.textures[2].first == "TwCenMT18Shadow" && f.textures[2].second == "TwCenMT18Shadow.dds");
		CHECK(f.textures[3].first == "TwCenMT18Stroke" && f.textures[3].second == "TwCenMT18Stroke.dds");
		CHECK(f.textures[4].first == "TwCenMT18 Soft" && f.textures[4].second == "TwCenMT18 Soft.dds");  // the one name with a space
		const Font* o = &g_si.Find(24)->font;
		CHECK(o->textures[4].first == "TwCenMT24Soft" && o->textures[3].first == "TwCenMT24Stroke");
	}
	CHECK(f.glyphs.size() == 63);
	const Glyph* g = FindGlyph(f, '9');
	const Glyph* want = FindGlyph(s18->font, '9');
	CHECK(g && want && SameGlyph(*g, *want));
	if (g)  // every field of one glyph: positive sizes, a/b/c from the cell, origin at the cell's top-left
	{
		CHECK(g->width > 0 && g->height > 0 && g->u > 0 && g->v > 0);
		CHECK(g->a == g->originx && g->b == g->width && g->originy > 0 && g->height > g->originy);
	}
	CHECK(SameFont(f, s18->font));
	for (size_t i = 0; i < g_si.fonts.size(); ++i)
	{
		Font h;
		CHECK(ParseGgxml(g_si.fonts[i].ggxmlPath, h, err) && SameFont(h, g_si.fonts[i].font));
		CHECK(h.pt == (double)g_si.fonts[i].pt);
	}
	const Glyph* sp = FindGlyph(f, ' ');
	CHECK(sp && sp->width == 0 && sp->height == 0 && sp->c > 0);
	CHECK(!ParseGgxml(g_synthRoot + L"\\nonexistent.ggxml", f, err) && !err.empty());
}

void TestGgxmlEntitiesAndAttributeOrder()
{
	const std::string xml =
	    "\xEF\xBB\xBF<?xml version='1.0' encoding='utf-8'?>\n"
	    "<!-- a comment with <tags> and \"quotes\" & stuff -->\n"
	    "<font><toolonly><metainfo ttf='C:\\x &amp; y.ttf' pt='13.5'/></toolonly>\n"
	    "<unknown a='1'><nested/></unknown>\n"
	    "<textures height='64' width=\"128\" extra='x'>\n"
	    "  <texture src='a&amp;b&lt;&gt;&quot;&apos;&#65;&#x42;.dds' name=\"n&amp;m\"/>\n"
	    "  <texture name='' src=\"plain.dds\"></texture>\n"
	    "</textures>\n"
	    "<!-- another --><glyphs>\n"
	    "  <glyph originy='-3' originx=\"-2\" c='1' b='2' a='3' height='4' width='5' v='6' u='7' ch='65'/>\n"
	    "  <glyph ch = '66' u='1' v='2' width='3' height='4'/>\n"
	    "</glyphs></font>\n";
	const std::wstring path = g_scratch + L"\\ent.ggxml";
	CHECK(WriteText(path, xml));
	Font f;
	std::string err;
	CHECK(ParseGgxml(path, f, err));
	CHECK(f.pt == 13.5 && f.texW == 128 && f.texH == 64);
	CHECK(f.textures.size() == 2);
	if (f.textures.size() == 2)
	{
		CHECK(f.textures[0].first == "n&m");
		CHECK(f.textures[0].second == "a&b<>\"'AB.dds");
		CHECK(f.textures[1].first == "" && f.textures[1].second == "plain.dds");
	}
	CHECK(f.glyphs.size() == 2);
	if (f.glyphs.size() == 2)
	{
		const Glyph& g = f.glyphs[0];
		CHECK(g.ch == 65 && g.u == 7 && g.v == 6 && g.width == 5 && g.height == 4 && g.a == 3 && g.b == 2 && g.c == 1 &&
		      g.originx == -2 && g.originy == -3);
		CHECK(f.glyphs[1].ch == 66 && f.glyphs[1].a == 0 && f.glyphs[1].originy == 0);  // optional fields default to 0
	}
	// A numeric entity beyond Unicode, an unknown entity and a bad number are rejected.
	const char* bad[] = {"<font><textures width='1' height='1'><texture name='&#x110000;' src='a'/></textures></font>",
	                     "<font><textures width='1' height='1'><texture name='&nbsp;' src='a'/></textures></font>",
	                     "<font><textures width='1' height='1'><texture name='&amp' src='a'/></textures></font>",
	                     "<font><textures width='1x' height='1'></textures></font>",
	                     "<font><textures width='99999999999' height='1'></textures></font>",
	                     "<font><textures width='1' height='1'><texture name=n src='a'/></textures></font>",
	                     "<font><textures width='1' height='1'><texture name='n'/></textures></font>",
	                     "<font><textures width='1' height='1'></textures><glyphs><glyph ch='1' u='1' v='1' width='1'/></glyphs></font>",
	                     "<font><textures width='1' height='1'></textures><glyphs><glyph ch='x' u='1' v='1' width='1' height='1'/></glyphs></font>",
	                     "<font><textures width='1' height='1'></font></textures>",
	                     "<font><toolonly><metainfo pt='big'/></toolonly><textures width='1' height='1'/></font>"};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
	{
		CHECK(WriteText(path, bad[i]));
		err.clear();
		CHECK(!ParseGgxml(path, f, err) && !err.empty());
	}
	// The same document with the defect removed is accepted: the checks above are about the defect, not the frame.
	CHECK(WriteText(path, "<font><textures width='1' height='1'><texture name='n' src='a'/></textures>"
	                      "<glyphs><glyph ch='1' u='1' v='1' width='1' height='1'/></glyphs></font>"));
	CHECK(ParseGgxml(path, f, err) && f.textures.size() == 1 && f.glyphs.size() == 1);
	// No glyph records, or <glyph> outside <glyphs>, is an error and not an empty font.
	CHECK(WriteText(path, "<font><textures width='1' height='1'><texture name='n' src='a'/></textures></font>"));
	err.clear();
	CHECK(!ParseGgxml(path, f, err) && err.find("glyph") != std::string::npos);
	CHECK(WriteText(path, "<font><textures width='1' height='1'/><glyphs></glyphs></font>"));
	CHECK(!ParseGgxml(path, f, err));
	CHECK(WriteText(path, "<font><textures width='1' height='1'/><glyph ch='1' u='1' v='1' width='1' height='1'/></font>"));
	err.clear();
	CHECK(!ParseGgxml(path, f, err) && !err.empty());
}

void TestGgxmlRealSkeleton()
{
	const std::string xml =
	    "<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n<glyphgen>\n"
	    "<textures width=\"512\" height=\"512\">\n"
	    "<texture name=\"\" src=\"X.dds\" allowcolor=\"1\" alloweffects=\"1\" inuse=\"1\" />\n"
	    "<texture name=\"X Soft\" src=\"X Soft.dds\" allowcolor=\"1\" alloweffects=\"1\" inuse=\"1\" />\n</textures>\n"
	    "<styles count=\"1\"><style name=\"s\"><layers count=\"2\"><layer tex=\"\" /><layer tex=\"X Soft\" /></layers></style></styles>\n"
	    "<glyphs fudgeadv=\"0\" ascadj=\"-1\" spacing=\"0\" count=\"2\" height=\"30\" ascent=\"22\" descent=\"6\">\n"
	    "<glyph ch=\"103\" u=\"10\" v=\"20\" width=\"14\" height=\"20\" a=\"-2\" b=\"11\" c=\"-1\" originx=\"-3\" originy=\"-4\" />\n"
	    "<glyph ch=\"65\" u=\"1\" v=\"2\" width=\"3\" height=\"4\" a=\"0\" b=\"0\" c=\"0\" originx=\"0\" originy=\"0\" />\n</glyphs>\n"
	    "<imports count=\"0\" />\n<toolonly><metainfo pt=\"18\" width=\"512\" height=\"512\" alphabias=\"0\" maxsize=\"512\" bestfit=\"0\" pow2=\"1\" "
	    "freetype=\"1\" fontsrc=\"f\" /><glyphsets><set name=\"a\" /><set name=\"b\" start=\"1\" count=\"2\" /></glyphsets></toolonly>\n</glyphgen>\n";
	const std::wstring path = g_scratch + L"\\real.ggxml";
	CHECK(WriteText(path, xml));
	Font f;
	std::string err;
	CHECK(ParseGgxml(path, f, err));
	CHECK(f.pt == 18.0 && f.texW == 512 && f.textures.size() == 2 && f.textures[1].first == "X Soft" && f.glyphs.size() == 2);
	if (f.glyphs.size() == 2)
		CHECK(f.glyphs[0].a == -2 && f.glyphs[0].c == -1 && f.glyphs[0].originx == -3 && f.glyphs[0].originy == -4);
	// The layer elements are not mistaken for textures, glyphs or anything else.
	CHECK(f.textures.size() == 2);
	// A float where an integer belongs is refused.
	std::string bad = xml;
	bad.replace(bad.find("a=\"-2\""), 6, "a=\"-2.5\"");
	CHECK(WriteText(path, bad));
	CHECK(!ParseGgxml(path, f, err));
}

void TestGgxmlMissingTexturesSizeFails()
{
	const std::wstring path = g_scratch + L"\\notex.ggxml";
	Font f;
	std::string err;
	CHECK(WriteText(path, "<font><textures height='64'><texture name='a' src='a.dds'/></textures></font>"));
	CHECK(!ParseGgxml(path, f, err) && err.find("width") != std::string::npos);
	CHECK(WriteText(path, "<font><textures width='64'><texture name='a' src='a.dds'/></textures></font>"));
	CHECK(!ParseGgxml(path, f, err) && err.find("height") != std::string::npos);
	CHECK(WriteText(path, "<font><textures><texture name='a' src='a.dds'/></textures></font>"));
	CHECK(!ParseGgxml(path, f, err));
	CHECK(WriteText(path, "<font><glyphs><glyph ch='1' u='0' v='0' width='1' height='1'/></glyphs></font>"));  // no <textures> at all
	err.clear();
	CHECK(!ParseGgxml(path, f, err) && err.find("textures") != std::string::npos);
	CHECK(WriteText(path, "<font><textures width='0' height='64'/></font>"));
	CHECK(!ParseGgxml(path, f, err));
	CHECK(WriteText(path, ""));
	CHECK(!ParseGgxml(path, f, err));
}

void TestGgxmlTruncatedFails()
{
	const SynthFont* s = g_si.Find(16);
	CHECK(s != NULL);
	if (!s) return;
	const std::string full = ReadText(s->ggxmlPath);
	CHECK(full.size() > 1000);
	const std::wstring path = g_scratch + L"\\trunc.ggxml";
	Font f;
	std::string err;
	CHECK(WriteText(path, full) && ParseGgxml(path, f, err));
	size_t failed = 0, tried = 0;
	// Every cut in a spread of positions (inside names, values, comments, between elements) fails.
	for (size_t k = 1; k < 120; ++k)
	{
		const size_t cut = full.size() * k / 120;
		if (cut >= full.rfind("</glyphgen>") + 11) continue;
		++tried;
		CHECK(WriteText(path, full.substr(0, cut)));
		if (!ParseGgxml(path, f, err)) ++failed;
	}
	CHECK(tried > 100 && failed == tried);
	// Cuts at hand-picked hard places.
	const size_t g0 = full.find("<glyph ");
	const size_t cuts[] = {full.find("<textures") + 5, full.find("width=") + 7, full.find("<!--") + 6, g0 + 3, g0 + 20, full.find("</glyphs>") + 4};
	for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); ++i)
	{
		CHECK(WriteText(path, full.substr(0, cuts[i])));
		err.clear();
		CHECK(!ParseGgxml(path, f, err) && !err.empty());
	}
	CHECK(WriteText(path, "<font><textures width='4' height='4'>"));
	err.clear();
	CHECK(!ParseGgxml(path, f, err) && err.find("truncated") != std::string::npos);
}

void TestSynthInstallRoundTrips()
{
	Pack pack;
	std::string err;
	CHECK(ReadFpk(g_si.fpkPath, pack, err));
	CHECK(pack.size() == 60);  // 6 fonts x 5 layers x (texture + index)
	for (size_t i = 0; i < g_si.fonts.size(); ++i)
	{
		const SynthFont& sf = g_si.fonts[i];
		Font f;
		CHECK(ParseGgxml(sf.ggxmlPath, f, err));
		CHECK(f.textures.size() == 5);
		for (size_t t = 0; t < f.textures.size(); ++t)
		{
			std::string key = f.textures[t].second;
			for (size_t k = 0; k < key.size(); ++k) key[k] = (char)tolower((unsigned char)key[k]);
			CHECK(pack.count(key) == 1 && BlockTag(pack[key]) == 4);
			Image im;
			CHECK(LoadTexture(pack, key, im, err));
			const Image& want = sf.bySrc.at(f.textures[t].second);
			CHECK(im.w == f.texW && im.h == f.texH && im.px == want.px);
		}
		CHECK(sf.bySrc.at(f.textures[0].second).px == sf.base.px);  // plain equals Base
	}
	// Structure of the glyph set and of the layers.
	for (size_t i = 0; i < g_si.fonts.size(); ++i)
	{
		const SynthFont& sf = g_si.fonts[i];
		const Font& f = sf.font;
		bool inside = true, overlap = false, inked = true;
		for (size_t a = 0; a < f.glyphs.size(); ++a)
		{
			const Glyph& g = f.glyphs[a];
			if (g.u < 0 || g.v < 0 || g.u + g.width > f.texW || g.v + g.height > f.texH) inside = false;
			if (g.width > 0)
			{
				double sum = 0;
				for (int y = 0; y < g.height; ++y)
					for (int x = 0; x < g.width; ++x) sum += sf.base.at(g.u + x, g.v + y);
				if (sum == 0) inked = false;
			}
			for (size_t b = a + 1; b < f.glyphs.size(); ++b)
			{
				const Glyph& h = f.glyphs[b];
				if (g.width && h.width && g.u < h.u + h.width && h.u < g.u + g.width && g.v < h.v + h.height && h.v < g.v + g.height) overlap = true;
			}
		}
		CHECK(inside && !overlap && inked);
		// Flat-topped glyphs share one top at every size (their origins agree); '9' hangs below the baseline.
		const char* flat = "12457EFHILTZ";
		bool flatOk = true;
		for (const char* c = flat; *c; ++c) flatOk = flatOk && FindGlyph(f, *c)->originy == FindGlyph(f, 'E')->originy;
		CHECK(flatOk);
		const Glyph* g9 = FindGlyph(f, '9');
		CHECK(g9 && g9->height > g9->originy);
		const Glyph* gg = FindGlyph(f, 'g');
		const Glyph* gx = FindGlyph(f, 'x');
		CHECK(gg && gx && gg->height - gg->originy > gx->height - gx->originy);
		CHECK(FindGlyph(f, 'Q') && FindGlyph(f, 'Q')->height > FindGlyph(f, 'O')->height);
		// The layers are made from Base by the effect formulas.
		bool shadowOk = true;
		for (size_t k = 0; k < sf.base.px.size(); ++k) shadowOk = shadowOk && sf.shadow.px[k] >= sf.base.px[k] && sf.soft.px[k] >= sf.base.px[k];
		CHECK(shadowOk);
		double sb = 0, ss = 0, sw = 0, so = 0;
		for (size_t k = 0; k < sf.base.px.size(); ++k) sb += sf.base.px[k], ss += sf.stroke.px[k], sw += sf.shadow.px[k], so += sf.soft.px[k];
		CHECK(ss > sb && sw > sb && so > sb);
	}
	// The font sizes scale the one description: the 24 pt cell is 2x the 12 pt-equivalent, so widths grow with pt.
	const Glyph* o14 = FindGlyph(g_si.Find(14)->font, 'O');
	const Glyph* o24 = FindGlyph(g_si.Find(24)->font, 'O');
	CHECK(o14 && o24 && o24->width > o14->width && std::abs((double)o24->width / o14->width - 24.0 / 14.0) < 0.2);
	// The render hook reproduces Base exactly, and differs when scaled or shifted.
	const SynthFont& s24 = *g_si.Find(24);
	CHECK(RenderSynthGlyphs(s24.font, 1.0, 1.0, NULL, false).px == s24.base.px);
	CHECK(RenderSynthGlyphs(s24.font, 0.98, 1.02, NULL, false).px != s24.base.px);
	std::map<int, std::pair<double, double> > sh;
	sh['E'] = std::make_pair(0.5, 0.0);
	const Image moved = RenderSynthGlyphs(s24.font, 1.0, 1.0, &sh, false);
	CHECK(moved.px != s24.base.px);
}

void TestSynthOptions()
{
	const std::wstring root = g_scratch + L"\\synth opts \u00e9";
	SynthOptions o;
	o.drop9 = true;
	SynthInstall d = MakeSynthInstall(root + L"1", o);
	CHECK(d.ok);
	if (d.ok)
	{
		const Glyph* a = FindGlyph(g_si.Find(24)->font, '9');
		const Glyph* b = FindGlyph(d.Find(24)->font, '9');
		CHECK(a && b && b->height == a->height + 1 && b->originy == a->originy);
		const Image& x = g_si.Find(24)->base;
		const Image& y = d.Find(24)->base;
		// Row r of the plain '9' sits one row lower (r + 1) in the dropped one (same u, v: the glyph before '9' did not change).
		bool shifted = a && b && a->u == b->u && a->v == b->v;
		for (int r = 0; shifted && r < a->height; ++r)
			for (int c = 0; c < a->width; ++c)
				if (y.at(b->u + c, b->v + r + 1) != x.at(a->u + c, a->v + r)) shifted = false;
		CHECK(shifted);
	}
	SynthOptions t;
	t.breakTexSize = true;
	SynthInstall bt = MakeSynthInstall(root + L"2", t);
	Font f;
	std::string err;
	CHECK(bt.ok && ParseGgxml(bt.Find(24)->ggxmlPath, f, err) && f.texW == 256 && f.texH == 256);
	CHECK(bt.ok && ParseGgxml(bt.Find(14)->ggxmlPath, f, err) && f.texW == 512);
	SynthOptions go;
	go.glyphOutside = true;
	SynthInstall gi = MakeSynthInstall(root + L"3", go);
	CHECK(gi.ok && ParseGgxml(gi.Find(24)->ggxmlPath, f, err));
	const Glyph* ga = FindGlyph(f, 'A');
	CHECK(ga && ga->u + ga->width > f.texW);
	SynthOptions mf;
	mf.missingFont = 20;
	SynthInstall mi = MakeSynthInstall(root + L"4", mf);
	CHECK(mi.ok);
	CHECK(GetFileAttributesW(mi.Find(20)->ggxmlPath.c_str()) == INVALID_FILE_ATTRIBUTES);
	CHECK(GetFileAttributesW(mi.Find(22)->ggxmlPath.c_str()) != INVALID_FILE_ATTRIBUTES);
	CHECK(!MakeSynthInstall(L"Z:\\no such drive\\x", SynthOptions()).ok);
	SynthOptions ni;
	ni.nudgeI = 0.45;
	SynthInstall nu = MakeSynthInstall(root + L"5", ni);
	CHECK(nu.ok);
	if (nu.ok)
	{
		// only the 16 pt 'i' moves, right by about the nudge; its cell and every other font stay as they were
		const Glyph* a = FindGlyph(g_si.Find(16)->font, 'i');
		const Glyph* b = FindGlyph(nu.Find(16)->font, 'i');
		double x = 0, y = 0;
		CHECK(a && b && a->u == b->u && a->width == b->width && InkOffset(*a, g_si.Find(16)->base, 1, x) &&
		      InkOffset(*b, nu.Find(16)->base, 1, y) && std::fabs(y - x - 0.45) < 0.1);
		CHECK(nu.Find(14)->base.px == g_si.Find(14)->base.px && nu.Find(16)->base.px != g_si.Find(16)->base.px);
	}
}

void TestOverFormula()
{
	Image top(3, 1), under(3, 1);
	top.px[0] = 0, top.px[1] = 100, top.px[2] = 255;
	under.px[0] = 200, under.px[1] = 200, under.px[2] = 200;
	const Image o = Over(top, under);
	CHECK(o.w == 3 && o.h == 1);
	if (o.px.size() == 3)
	{
		CHECK(o.px[0] == 200.0f);
		CHECK(std::fabs(o.px[1] - (100.0f + 200.0f * (1.0f - 100.0f / 255.0f))) < 1e-4f);  // 221.5686
		CHECK(std::fabs(o.px[1] - 221.5686f) < 1e-3f);
		CHECK(o.px[2] == 255.0f);
	}
	CHECK(Over(Image(2, 2), Image(3, 2)).px.empty());  // mismatched sizes
}

void TestShadowExactOnSynthetic()
{
	Image dot(6, 5);
	dot.at(2, 2) = 200;
	const Image s = Shadow(dot, 1.0, 0.5);
	CHECK(s.at(2, 2) == 200.0f && s.at(3, 3) == 100.0f && s.at(3, 2) == 0.0f && s.at(1, 1) == 0.0f);
	// A synthetic glyph layer against the formula written out with an integer shift.
	const SynthFont& f = *g_si.Find(20);
	const Image sh = Shadow(f.base, 1.0, f.fx.shadowOp);
	double worst = 0;
	for (int y = 0; y < f.base.h; ++y)
		for (int x = 0; x < f.base.w; ++x)
		{
			const double b = f.base.at(x, y);
			const double under = (x > 0 && y > 0 ? f.base.at(x - 1, y - 1) : 0.0) * f.fx.shadowOp;
			const double want = b + under * (1.0 - b / 255.0);
			worst = std::max(worst, std::fabs(want - sh.at(x, y)));
		}
	CHECK(worst < 1e-3);
	// ... and the stored layer is that, rounded.
	bool same = true;
	for (size_t i = 0; i < sh.px.size(); ++i)
		if (std::fabs(sh.px[i] - f.shadow.px[i]) > 0.5001f) same = false;
	CHECK(same);
	CHECK(sh.px != f.base.px);
}

void TestSoftFormula()
{
	Image dot(15, 15);
	dot.at(7, 7) = 255;
	const Image s = Soft(dot, 1.5, 2.0);
	Image g = dot;
	Gaussian(g, 1.5, Edge::Zero);
	CHECK(std::fabs(s.at(7, 7) - 255.0f) < 1e-3f);  // base 255 covers everything below it
	const float g2 = std::min(255.0f, g.at(9, 7) * 2.0f);
	CHECK(std::fabs(s.at(9, 7) - g2) < 1e-3f && s.at(9, 7) > 1.0f);
	CHECK(s.at(0, 0) >= 0.0f && s.at(0, 0) < 1.0f);
}

double InkRadius(const Image& im)
{
	double area = 0;
	for (size_t i = 0; i < im.px.size(); ++i) area += im.px[i] / 255.0;
	return std::sqrt(area / 3.14159265358979);
}

void TestStrokeGrowsByR()
{
	Image dot(61, 61);
	dot.at(30, 30) = 255;
	const double r0 = InkRadius(Stroke(dot, 0.0));  // the dot's own ink
	CHECK(r0 > 0.2 && r0 < 0.7);
	const double rs[] = {1.0, 1.5, 2.0, 3.0, 5.0, 8.0};
	for (size_t i = 0; i < sizeof(rs) / sizeof(rs[0]); ++i)
	{
		const Image st = Stroke(dot, rs[i]);
		const double got = InkRadius(st);
		CHECK(std::fabs(got - (rs[i] + r0)) < 0.25);
		CHECK(std::fabs(got - rs[i]) < 0.75);
		CHECK(st.at(30, 30) == 255.0f && st.at(0, 0) == 0.0f);
	}
	CHECK(Stroke(Image(5, 5), 2.0).px == Image(5, 5).px);  // no ink: nothing
	// Cropping to the ink box gives the whole-image result.
	Image blobs(40, 30);
	for (int y = 8; y < 14; ++y)
		for (int x = 5; x < 10; ++x) blobs.at(x, y) = (float)(60 + 25 * ((x * 7 + y * 3) % 8));
	blobs.at(30, 22) = 255;
	const double r = 2.3;
	const Image z = ZoomCubic(blobs, 8);
	std::vector<uint8_t> ink(z.px.size());
	for (size_t i = 0; i < ink.size(); ++i) ink[i] = z.px[i] >= 127.5f ? 1 : 0;
	const std::vector<float> d = DistanceToInk(ink, z.w, z.h);
	Image mask(z.w, z.h);
	for (size_t i = 0; i < d.size(); ++i) mask.px[i] = (double)d[i] <= r * 8 ? 255.0f : 0.0f;
	CHECK(BoxDown(mask, 8).px == Stroke(blobs, r).px);
	// A glyph layer grows: ink inside Base stays covered.
	const SynthFont& f = *g_si.Find(14);
	bool covers = true;
	for (size_t i = 0; i < f.base.px.size(); ++i)
		if (f.base.px[i] >= 250.0f && f.stroke.px[i] < 250.0f) covers = false;
	CHECK(covers);
}

// StrokeTiled gives Stroke's pixels for any thread count, also with ink at the image's edges and over many tiles.
void TestStrokeTiledMatchesStroke()
{
	Image cov = g_si.Find(14)->base;  // 512 x 512, several tiles
	for (int y = 0; y < 5; ++y)
		for (int x = 0; x < 7; ++x) cov.at(x, y) = cov.at(cov.w - 1 - x, cov.h - 1 - y) = 255.0f;  // ink in two corners
	for (int y = 200; y < 330; ++y) cov.at(cov.w - 1, y) = 200.0f;                               // and along the right edge
	const double rs[] = {1.3, 9.6};
	for (int k = 0; k < 2; ++k)
	{
		const Image whole = Stroke(cov, rs[k]);
		const Image t1 = StrokeTiled(cov, rs[k], 1);
		CHECK(t1.w == cov.w && t1.h == cov.h);
		CHECK(t1.px == whole.px);
		CHECK(StrokeTiled(cov, rs[k], 5).px == whole.px);
		CHECK(StrokeTiled(cov, rs[k], 0).px == whole.px);
	}
	CHECK(StrokeTiled(cov, 1.3, 2).px != StrokeTiled(cov, 2.0, 2).px);  // negative: r matters
	const Image blank(300, 200);
	const Image sb = StrokeTiled(blank, 4.0, 3);
	CHECK(sb.w == 300 && sb.h == 200 && sb.px == blank.px);
	CHECK(StrokeTiled(Image(), 4.0, 3).px.empty());
}

// ---- Task 4: outlines rebuilt from the 24 pt bitmaps ----

// Where the ink of a cell (2x, margin M = 4 1x px) is: first/last edge along one axis from the row/column sums of coverage.
// Returns centroid and extent in 1x box coordinates (the cell's top left corner is -4, -4).
void CellExtent(const Image& cell, bool xAxis, double& lo, double& hi)
{
	const int n = xAxis ? cell.w : cell.h, m = xAxis ? cell.h : cell.w;
	std::vector<double> prof((size_t)n, 0.0);
	for (int i = 0; i < n; ++i)
		for (int j = 0; j < m; ++j) prof[(size_t)i] += (xAxis ? cell.at(i, j) : cell.at(j, i)) / 255.0;
	double sum = 0, mom = 0, peak = 0;
	for (int i = 0; i < n; ++i) sum += prof[(size_t)i], mom += prof[(size_t)i] * (i + 0.5), peak = std::max(peak, prof[(size_t)i]);
	// every column of the bar has the same height, so the extent in 2x px is sum / peak
	const double w = sum / peak, c = mom / sum;
	lo = -4.0 + (c - w / 2.0) / 2.0;
	hi = -4.0 + (c + w / 2.0) / 2.0;
}

void CheckBarAt(double pt)
{
	// A source 24 pt font with one filled bar in an 18 x 26 cell: ink columns 3..14, rows 4..19; baseline row 22 of the cell.
	Font src;
	src.pt = 24, src.texW = 64, src.texH = 64;
	Glyph sg;
	sg.ch = 'A', sg.u = 10, sg.v = 10, sg.width = 18, sg.height = 26, sg.originx = 0, sg.originy = 22;
	src.glyphs.push_back(sg);
	Image base(64, 64);
	for (int y = 4; y < 20; ++y)
		for (int x = 3; x < 15; ++x) base.at(10 + x, 10 + y) = 255.0f;
	const double r = 24.0 / pt;
	Font tgt;
	tgt.pt = pt;
	Glyph tg;
	tg.ch = 'A', tg.width = (int)std::ceil(18 / r), tg.height = (int)std::ceil(26 / r), tg.originx = 0, tg.originy = (int)std::ceil(22 / r);
	tgt.glyphs.push_back(tg);
	const Outline o(src, base, tgt, false);
	const Image c = o.Cell(tg, 1.0, 1.0, 0.0, 0.0);
	CHECK(c.w == 2 * (tg.width + 8) && c.h == 2 * (tg.height + 8));
	double xl, xr, yt, yb;
	CellExtent(c, true, xl, xr);
	CellExtent(c, false, yt, yb);
	// source box -> target box: x about the box centres, y about the baselines
	const double wantL = (3 - 9) / r + tg.width / 2.0, wantR = (15 - 9) / r + tg.width / 2.0;
	const double wantT = (4 - 22) / r + tg.originy, wantB = (20 - 22) / r + tg.originy;
	CHECK(std::fabs(xl - wantL) < 0.25 && std::fabs(xr - wantR) < 0.25);
	CHECK(std::fabs(yt - wantT) < 0.25 && std::fabs(yb - wantB) < 0.25);
	// negative: a shift of a whole pixel really moves the edges (the check can tell)
	CellExtent(o.Cell(tg, 1.0, 1.0, 1.0, 0.0), true, xl, xr);
	CHECK(std::fabs(xl - wantL) > 0.75);
}

void TestOutlineRectangleEdgesLand()
{
	CheckBarAt(14.0);
	CheckBarAt(20.0);
}

void TestOutlineSelfAt24IsCloseToSource()
{
	const SynthFont& f = *g_si.Find(24);
	const Outline o(f.font, f.base, f.font, false);
	double worst = 0, sum = 0;
	int n = 0;
	for (size_t i = 0; i < f.font.glyphs.size(); ++i)
	{
		const Glyph& g = f.font.glyphs[i];
		if (g.width == 0) continue;
		const Image c = BoxDown(o.Cell(g, 1.0, 1.0, 0.0, 0.0), 2);
		CHECK(c.w == g.width + 8 && c.h == g.height + 8);
		double se = 0;
		for (int y = 0; y < c.h; ++y)
			for (int x = 0; x < c.w; ++x)
			{
				const int X = g.u + x - 4, Y = g.v + y - 4;
				const double want = (X >= 0 && Y >= 0 && X < f.base.w && Y < f.base.h) ? f.base.at(X, Y) : 0.0;
				se += (c.at(x, y) - want) * (c.at(x, y) - want);
			}
		const double rmse = std::sqrt(se / (c.w * c.h));
		worst = std::max(worst, rmse), sum += rmse, ++n;
	}
	printf("  outline self at 24: %d glyphs, mean rmse %.2f, worst %.2f\n", n, sum / n, worst);
	// the mean is the brief's bound (rmse < 8); the curved glyphs ('s', '9': thin hooks) are the worst, a little over 10
	CHECK(n > 50 && sum / n < 8.0 && worst < 12.0);
	// negative: a different glyph's outline is far from this glyph's bitmap (the rmse measure can fail)
	const Glyph* ga = NULL;
	const Glyph* gb = NULL;
	for (size_t i = 0; i < f.font.glyphs.size(); ++i)
	{
		if (f.font.glyphs[i].ch == 'H') ga = &f.font.glyphs[i];
		if (f.font.glyphs[i].ch == 'O') gb = &f.font.glyphs[i];
	}
	CHECK(ga && gb);
	Glyph swapped = *gb;
	swapped.ch = 'H';  // the cell of O but the outline of H
	const Image c = BoxDown(o.Cell(swapped, 1.0, 1.0, 0.0, 0.0), 2);
	double se = 0;
	for (int y = 0; y < c.h; ++y)
		for (int x = 0; x < c.w; ++x)
		{
			const double want = f.base.at(gb->u + x - 4, gb->v + y - 4);
			se += (c.at(x, y) - want) * (c.at(x, y) - want);
		}
	CHECK(std::sqrt(se / (c.w * c.h)) > 20.0);
}

// Ink rows of glyph g from Sample on a fine grid: bottom/top as target pen y (down from the baseline).
bool InkRows(const Outline& o, const Glyph& g, double sx, double sy, double dx, double dy, double K, double& top, double& bottom)
{
	std::vector<double> xs, ys;
	for (double x = -4; x < g.width + 4; x += 0.125) xs.push_back(x);
	const double step = 1.0 / 64.0;
	for (double y = -4; y < g.height + 4; y += step) ys.push_back(y);
	std::vector<float> out(xs.size() * ys.size());
	o.Sample(g, &xs[0], (int)xs.size(), &ys[0], (int)ys.size(), sx, sy, dx, dy, K, &out[0]);
	bool any = false;
	for (size_t j = 0; j < ys.size(); ++j)
	{
		bool row = false;
		for (size_t i = 0; i < xs.size(); ++i)
			if (out[j * xs.size() + i] >= 128.0f) row = true;
		if (!row) continue;
		if (!any) top = ys[j] - g.originy;
		bottom = ys[j] + step - g.originy;
		any = true;
	}
	return any;
}

SynthInstall g_si9;
bool MakeInstall9()
{
	if (!g_si9.ok)
	{
		SynthOptions o;
		o.drop9 = true;
		g_si9 = MakeSynthInstall(g_scratch + L"\\synth band \u00e9", o);
	}
	return g_si9.ok;
}

void TestBandPutsHangingNineOnBaseline()
{
	CHECK(MakeInstall9());
	const SynthFont& s24 = *g_si9.Find(24);
	const SynthFont& t = *g_si9.Find(20);
	const Glyph* n9 = FindGlyph(t.font, '9');
	const Glyph* nH = FindGlyph(t.font, 'H');
	CHECK(n9 && nH);
	const Outline plain(s24.font, s24.base, t.font, false), banded(s24.font, s24.base, t.font, true);
	double top, bot9, botH, topH, topB, bot9b, botHb, topHb;
	CHECK(InkRows(plain, *n9, 1, 1, 0, 0, 2.0, top, bot9));
	CHECK(InkRows(plain, *nH, 1, 1, 0, 0, 2.0, topH, botH));
	CHECK(bot9 - botH >= 0.9);  // without the band the hanging 9 sits at least a pixel below the flat glyphs
	CHECK(InkRows(banded, *nH, 1, 1, 0, 0, 2.0, topHb, botHb));
	CHECK(InkRows(banded, *n9, 1, 1, 0, 0, 2.0, topB, bot9b));
	const double ht = botHb - topHb;
	CHECK(ht > 8.0);
	printf("  band: 9 bottom %.3f (no band) -> %.3f, H bottom %.3f, band height %.3f\n", bot9, bot9b, botHb, ht);
	CHECK(bot9b <= 0.02 * ht + 0.02);  // within 2 % of the band's height (+ the grid's step)
	CHECK(bot9b >= -0.1);
	CHECK(std::fabs(bot9b - botHb) <= 0.02 * ht + 0.05);
	// the shift of the glyph is ignored: every band glyph shares the baseline
	double t2, b2;
	CHECK(InkRows(banded, *n9, 1, 1, 0.5, 0.7, 2.0, t2, b2));
	CHECK(std::fabs(b2 - bot9b) < 0.02 && std::fabs(t2 - topB) < 0.02);
	CHECK(InkRows(plain, *n9, 1, 1, 0.5, 0.7, 2.0, t2, b2));  // negative: without band the shift moves it
	CHECK(std::fabs(b2 - bot9) > 0.5);
}

void TestBandLeavesLowercaseAndQ()
{
	CHECK(MakeInstall9());
	const SynthFont& s24 = *g_si9.Find(24);
	const SynthFont& t = *g_si9.Find(14);
	const Outline plain(s24.font, s24.base, t.font, false), banded(s24.font, s24.base, t.font, true);
	const int chs[] = {'g', 'Q', 'a', 'y'};
	for (int i = 0; i < 4; ++i)
	{
		const Glyph* g = FindGlyph(t.font, chs[i]);
		CHECK(g != NULL);
		const Image a = plain.Cell(*g, 0.97, 1.03, 0.3, -0.4), b = banded.Cell(*g, 0.97, 1.03, 0.3, -0.4);
		CHECK(a.w == b.w && a.px == b.px);
	}
	// negative: a band glyph does differ
	const Glyph* g9 = FindGlyph(t.font, '9');
	CHECK(plain.Cell(*g9, 1, 1, 0, 0).px != banded.Cell(*g9, 1, 1, 0, 0).px);
}

void TestBandHeightOnWholePixel()
{
	CHECK(MakeInstall9());
	const SynthFont& s24 = *g_si9.Find(24);
	const double Ks[] = {1.0, 2.0, 3.0, 1.5};
	const int pts[] = {14, 18, 20};
	for (int p = 0; p < 3; ++p)
	{
		const SynthFont& t = *g_si9.Find(pts[p]);
		const Outline banded(s24.font, s24.base, t.font, true);
		CHECK(banded.FlatHeight() > 10.0);
		const Glyph* H = FindGlyph(t.font, 'H');
		for (int i = 0; i < 4; ++i)
		{
			double top, bot;
			CHECK(InkRows(banded, *H, 1, 1, 0, 0, Ks[i], top, bot));
			const double h = (bot - top) * Ks[i];
			// the band is a whole number of texture pixels (the grid resolves 1/64 px; the ink edge is sampled at +- 1/64)
			CHECK(std::fabs(h - std::floor(h + 0.5)) < 0.05 * Ks[i] + 0.03);
			// and it follows the scale: sy 1.1 gives a taller band in whole pixels, too
			double t2, b2;
			CHECK(InkRows(banded, *H, 1, 1.1, 0, 0, Ks[i], t2, b2));
			const double h2 = (b2 - t2) * Ks[i];
			CHECK(std::fabs(h2 - std::floor(h2 + 0.5)) < 0.05 * Ks[i] + 0.03);
			CHECK(h2 >= h - 0.05);
		}
	}
}

// Cell at K: K = 2 is the default; K = 4 is Sample at 4 x 4 points per 1x px with the band snapped at 4, box-averaged by 4.
void TestOutlineCellAtK()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t = *g_si.Find(16);
	const Outline o(s24.font, s24.base, t.font, true);
	const char chs[] = "H9aQ";
	for (int c = 0; chs[c]; ++c)
	{
		const Glyph& g = *FindGlyph(t.font, chs[c]);
		const Image c2 = o.Cell(g, 1.02, 0.98, 0.25, -0.125);
		CHECK(o.Cell(g, 1.02, 0.98, 0.25, -0.125, 2).px == c2.px);
		const Image c4 = o.Cell(g, 1.02, 0.98, 0.25, -0.125, 4);
		CHECK(c4.w == 4 * (g.width + 8) && c4.h == 4 * (g.height + 8));
		std::vector<double> xs((size_t)c4.w * 4), ys((size_t)c4.h * 4);
		for (size_t i = 0; i < xs.size(); ++i) xs[i] = ((double)i + 0.5) / 16.0 - 4.0;
		for (size_t j = 0; j < ys.size(); ++j) ys[j] = ((double)j + 0.5) / 16.0 - 4.0;
		Image big(c4.w * 4, c4.h * 4);
		o.Sample(g, &xs[0], big.w, &ys[0], big.h, 1.02, 0.98, 0.25, -0.125, 4.0, &big.px[0]);
		CHECK(BoxDown(big, 4).px == c4.px);
		// shrunk to 2x it is close to the 2x cell
		const Image d = BoxDown(c4, 2);
		double s = 0;
		for (size_t i = 0; i < d.px.size() && i < c2.px.size(); ++i) s += ((double)d.px[i] - c2.px[i]) * ((double)d.px[i] - c2.px[i]);
		const double r = std::sqrt(s / (double)c2.px.size());
		printf("  Cell '%c' at 4x shrunk to 2x vs the 2x cell: rmse %.2f\n", chs[c], r);
		CHECK(d.w == c2.w && d.h == c2.h && r < 12.0);
	}
}

void TestOutlineConcurrentCellsMatch()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t = *g_si.Find(16);
	const Outline o(s24.font, s24.base, t.font, true);
	std::vector<Image> serial;
	for (size_t i = 0; i < t.font.glyphs.size(); ++i) serial.push_back(o.Cell(t.font.glyphs[i], 1.02, 0.98, 0.25, -0.125));
	std::vector<Image> par(serial.size());
	std::vector<std::thread> th;
	for (int k = 0; k < 4; ++k)
		th.push_back(std::thread([&, k]() {
			for (size_t i = (size_t)k; i < par.size(); i += 4) par[i] = o.Cell(t.font.glyphs[i], 1.02, 0.98, 0.25, -0.125);
		}));
	for (size_t k = 0; k < th.size(); ++k) th[k].join();
	bool same = true;
	for (size_t i = 0; i < serial.size(); ++i)
		if (serial[i].px != par[i].px) same = false;
	CHECK(same);
}

void TestFitEffectsRecoversSyntheticParameters()
{
	for (int pt = 14; pt <= 24; pt += 2)
	{
		const SynthFont& f = *g_si.Find(pt);
		const DWORD t0 = GetTickCount();
		const Effects e = FitEffects(f.base, f.stroke, f.shadow, f.soft);
		printf("  FitEffects %d pt: %lu ms\n", pt, (unsigned long)(GetTickCount() - t0));
		CHECK(std::fabs(e.shadowOp - f.fx.shadowOp) < 1e-6);
		CHECK(std::fabs(e.softSigma - f.fx.softSigma) < 1e-6);
		CHECK(std::fabs(e.softGain - f.fx.softGain) < 1e-6);
		CHECK(std::fabs(e.strokeR - f.fx.strokeR) < 1e-6);
	}
}

void TestFitEffectsNegative()
{
	const SynthFont& f = *g_si.Find(16);
	const Image off = Soft(f.base, 2.17, 1.25);  // between two refine steps
	const Effects e = FitEffects(f.base, f.stroke, f.shadow, off);
	CHECK(std::fabs(e.softSigma - f.fx.softSigma) > 0.2);  // not forced onto the true sigma (1.85) of this font's own soft layer
	CHECK(std::fabs(e.softSigma - 2.17) < 0.1);            // lands at the refine grid point nearest the truth
	CHECK(std::fabs(e.shadowOp - f.fx.shadowOp) < 1e-6 && std::fabs(e.strokeR - f.fx.strokeR) < 1e-6);
}


// ---- Task 5: the fit search ----

bool SameBits(double a, double b)
{
	return memcmp(&a, &b, sizeof a) == 0;
}
bool SameFit(const FitResult& a, const FitResult& b)
{
	if (!SameBits(a.sx, b.sx) || !SameBits(a.sy, b.sy) || !SameBits(a.medianRmse, b.medianRmse) || !SameBits(a.p90Rmse, b.p90Rmse)) return false;
	if (a.shift.size() != b.shift.size()) return false;
	for (std::map<int, std::pair<double, double> >::const_iterator i = a.shift.begin(), j = b.shift.begin(); i != a.shift.end(); ++i, ++j)
		if (i->first != j->first || !SameBits(i->second.first, j->second.first) || !SameBits(i->second.second, j->second.second)) return false;
	return true;
}
// The "game" 1x Base of the font of `pt`: its glyphs drawn from the same shapes at sx, sy with known x shifts. No y shifts since
// Task 29: the fit keeps every glyph on the font's one baseline (dy 0) and does not follow them (TestFitSharesOneBaseline).
std::map<int, std::pair<double, double> > KnownShifts(const Font& f)
{
	const double v[] = {-0.5, -0.25, 0.0, 0.25, 0.5, 0.1875, -0.0625};
	std::map<int, std::pair<double, double> > m;
	size_t n = 0;
	for (size_t i = 0; i < f.glyphs.size(); ++i)
		if (f.glyphs[i].width != 0) m[f.glyphs[i].ch] = std::make_pair(v[(n * 3) % 7], 0.0), ++n;
	return m;
}
double RmseVs(const Image& r2x, const Image& base1x)
{
	const Image d = BoxDown(r2x, 2);
	double s = 0;
	for (size_t i = 0; i < d.px.size(); ++i) s += ((double)d.px[i] - base1x.px[i]) * ((double)d.px[i] - base1x.px[i]);
	return std::sqrt(s / (double)d.px.size());
}

struct FitCase
{
	std::shared_ptr<const SourceMasks> masks;
	Image game;
	std::map<int, std::pair<double, double> > truth;
};
FitCase MakeFitCase(const SynthFont& s24, const SynthFont& t)
{
	FitCase c;
	c.masks = std::make_shared<const SourceMasks>(s24.font, s24.base);
	c.truth = KnownShifts(t.font);
	c.game = RenderSynthGlyphs(t.font, 0.98, 1.02, &c.truth, false);
	return c;
}

void TestFitRecoversKnownScaleAndShift()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t = *g_si.Find(16);
	const FitCase c = MakeFitCase(s24, t);
	const Outline o(c.masks, t.font, false);
	const DWORD t0 = GetTickCount();
	const FitResult r = FitFont(o, t.font, c.game, 1);
	printf("  FitFont 16 pt, 1 thread: %lu ms\n", (unsigned long)(GetTickCount() - t0));
	CHECK(r.sx == 0.98 && r.sy == 1.02);
	// The rebuilt x is placed by box centre (the game rounds side bearings per size), so each glyph has a constant x offset of its
	// own: the fit of the same font drawn without injected shifts gives it. What the injected shift adds must be recovered on top.
	const Image plain = RenderSynthGlyphs(t.font, 0.98, 1.02, NULL, false);
	const FitResult r0 = FitFont(o, t.font, plain, 4);
	CHECK(std::fabs(r0.sx - 0.98) < 0.021 && std::fabs(r0.sy - 1.02) < 0.021);  // alone it may settle 0.01 off: only the shifts are used
	int n = 0, ok = 0, okNeg = 0;
	for (std::map<int, std::pair<double, double> >::const_iterator i = c.truth.begin(); i != c.truth.end(); ++i)
	{
		std::map<int, std::pair<double, double> >::const_iterator f = r.shift.find(i->first), f0 = r0.shift.find(i->first);
		if (f == r.shift.end() || f0 == r0.shift.end()) continue;
		++n;
		const double ex = f->second.first - f0->second.first - i->second.first;
		if (std::fabs(ex) <= 0.0625 && f->second.second == 0.0 && f0->second.second == 0.0) ++ok;  // never a y shift
		// negative: without subtracting the injected shift the glyph would not count as recovered (shifts of 0.25 or more)
		const double nx = f->second.first - f0->second.first, ny = f->second.second - f0->second.second;
		if (std::fabs(i->second.first) >= 0.25 && std::fabs(nx) <= 0.0625 && std::fabs(ny) <= 0.0625) ++okNeg;
	}
	CHECK(n == (int)c.truth.size());
	printf("  injected shifts recovered within 0.0625: %d of %d\n", ok, n);
	CHECK(ok >= n * 9 / 10);
	CHECK(okNeg == 0);
	CHECK(r.medianRmse < 15.0 && r.p90Rmse >= r.medianRmse);
	// the rendered result matches the game's layer well
	CHECK(RmseVs(RenderBase2x(o, t.font, r), c.game) < 15.0);
}

void TestFitWrongParamsScoreWorse()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t = *g_si.Find(16);
	const FitCase c = MakeFitCase(s24, t);
	const Outline o(c.masks, t.font, false);
	const FitResult r = FitFont(o, t.font, c.game, 2);
	FitResult bad = r;
	bad.sx = 0.90;
	const double good = RmseVs(RenderBase2x(o, t.font, r), c.game), worse = RmseVs(RenderBase2x(o, t.font, bad), c.game);
	CHECK(worse > good * 1.2);
	// negative for the known-answer check: a game font drawn at another scale is not reported as 0.98 x 1.02
	const Image other = RenderSynthGlyphs(t.font, 1.06, 0.94, &c.truth, false);
	const FitResult r2 = FitFont(o, t.font, other, 2);
	CHECK(r2.sx != 0.98 && std::fabs(r2.sx - 1.06) < 0.021 && std::fabs(r2.sy - 0.94) < 0.021);
}

// Bottom and top of the ink of a 2x cell (Outline::Cell, K = 2, margin 4) as 1x px below the baseline: the bottom row is the last
// texture row with a pixel >= 128 (texture rows from the baseline, may be negative), bot/top the 50 % crossings of the row maxima.
bool CellRows(const Image& c, const Glyph& g, int& bottomRow, double& bot, double& top)
{
	std::vector<double> r((size_t)c.h, 0.0);
	for (int y = 0; y < c.h; ++y)
		for (int x = 0; x < c.w; ++x) r[(size_t)y] = std::max(r[(size_t)y], (double)c.at(x, y));
	int t = -1, b = -1;
	for (int y = 0; y < c.h; ++y)
		if (r[(size_t)y] >= 128.0)
		{
			if (t < 0) t = y;
			b = y;
		}
	if (t < 0) return false;
	const int base = 2 * (4 + g.originy);  // the texture row just below the baseline
	bottomRow = b - base;
	const double nb = b + 1 < c.h ? r[(size_t)b + 1] : 0.0, pt = t > 0 ? r[(size_t)t - 1] : 0.0;
	bot = (b + 0.5 + (r[(size_t)b] - 127.5) / std::max(r[(size_t)b] - nb, 1e-6) - base) / 2.0;
	top = (t + 0.5 - (r[(size_t)t] - 127.5) / std::max(r[(size_t)t] - pt, 1e-6) - base) / 2.0;
	return true;
}

// Task 29: the game's 1x bitmaps put each glyph on whole pixels by hinting, and its boxes differ in height; the 2x glyphs must still
// share one baseline and one scale. A "game" 16 pt font whose glyphs are drawn up to a pixel up or down in their boxes, and whose
// boxes of 'a' 'n' 'w' are a row taller, still gives every flat-bottomed glyph the same bottom row, and 'a' and 'w' the same x-height.
void TestFitSharesOneBaseline()
{
	const SynthFont& s24 = *g_si.Find(24);
	Font t = g_si.Find(16)->font;
	for (size_t i = 0; i < t.glyphs.size(); ++i)
	{
		Glyph& g = t.glyphs[i];
		if (g.ch == 'a' || g.ch == 'n') g.v -= 1, g.height += 1, g.originy += 1;  // a row more on top (the gutters are 6 px)
		if (g.ch == 'w') g.height += 1;                                          // a row more below
	}
	std::map<int, std::pair<double, double> > jitter;
	jitter['a'] = std::make_pair(0.0, 1.0), jitter['w'] = std::make_pair(0.0, -1.0), jitter['i'] = std::make_pair(0.0, 0.5);
	jitter['n'] = std::make_pair(0.0, -0.5), jitter['h'] = std::make_pair(0.0, 0.25), jitter['I'] = std::make_pair(0.0, 0.75);
	const Image game = RenderSynthGlyphs(t, 1.0, 1.0, &jitter, false);
	const std::shared_ptr<const SourceMasks> masks = std::make_shared<const SourceMasks>(s24.font, s24.base);
	const Outline o(masks, t, true);
	const FitResult fit = FitFont(o, t, game, 0);
	const char flat[] = "ahilmnruzHI";
	int lo = 1000, hi = -1000;
	double blo = 1e9, bhi = -1e9, topA = 0, topW = 0;
	for (const char* p = flat; *p; ++p)
	{
		const Glyph* g = FindGlyph(t, *p);
		CHECK(g != NULL);
		if (!g) continue;
		const std::pair<double, double> s = fit.shift.find(g->ch)->second;
		int row;
		double bot, top;
		CHECK(CellRows(o.Cell(*g, fit.sx, fit.sy, s.first, s.second, 2), *g, row, bot, top));
		lo = std::min(lo, row), hi = std::max(hi, row), blo = std::min(blo, bot), bhi = std::max(bhi, bot);
		if (*p == 'a') topA = top;
	}
	{
		const Glyph* g = FindGlyph(t, 'w');
		const std::pair<double, double> s = fit.shift.find('w')->second;
		int row;
		double bot;
		CHECK(CellRows(o.Cell(*g, fit.sx, fit.sy, s.first, s.second, 2), *g, row, bot, topW));
	}
	printf("  one baseline: bottom rows %d..%d, bottoms %+.3f..%+.3f px; x-height a %.3f w %.3f px\n", lo, hi, blo, bhi, -topA, -topW);
	CHECK(lo == hi);                       // every flat-bottomed glyph ends on the same texture row
	CHECK(bhi - blo < 0.1);                // and at the same place within it
	CHECK(std::fabs(blo) < 0.1);           // on the baseline
	CHECK(std::fabs(topA - topW) <= 0.5);  // one scale: 'a' and 'w' within 1 texture px of each other in height
	// negative: the synthetic game font's own 1x bitmaps differ by the jitter (the measure can tell)
	double ga = 0, gw = 0;
	for (int k = 0; k < 2; ++k)
	{
		const Glyph* g = FindGlyph(t, k ? 'w' : 'a');
		int first = -1;
		for (int y = 0; y < g->height && first < 0; ++y)
			for (int x = 0; x < g->width; ++x)
				if (game.at(g->u + x, g->v + y) >= 128.0f) first = y;
		(k ? gw : ga) = first - g->originy;
	}
	CHECK(std::fabs(ga - gw) >= 1.5);
}

// An exception on a worker thread comes back to the caller (it used to end the program), after every other thread finished.
void TestParallelRunCarriesWorkerException()
{
	for (int threads = 1; threads <= 4; threads += 3)
	{
		std::vector<int> ran(40, 0);
		bool caught = false;
		try
		{
			ParallelRun(40, threads, [&](int i) {
				if (i == 7) throw std::bad_alloc();
				ran[(size_t)i] = 1;
			});
		}
		catch (const std::bad_alloc&)
		{
			caught = true;
		}
		CHECK(caught);
		CHECK(threads == 1 || (ran[0] == 1 && ran[38] == 1));  // the other threads ran to the end (index 7 is on thread 3 of 4)
	}
	// no exception: every index ran exactly once
	std::vector<int> cnt(33, 0);
	ParallelRun(33, 4, [&](int i) { cnt[(size_t)i]++; });
	bool once = true;
	for (size_t i = 0; i < cnt.size(); ++i) once = once && cnt[i] == 1;
	CHECK(once);
}
void TestFitThreadsOneEqualsMany()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t = *g_si.Find(14);
	const FitCase c = MakeFitCase(s24, t);
	const Outline o(c.masks, t.font, true);
	const DWORD t1 = GetTickCount();
	const FitResult r1 = FitFont(o, t.font, c.game, 1);
	printf("  FitFont 14 pt, 1 thread: %lu ms\n", (unsigned long)(GetTickCount() - t1));
	const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
	const DWORD t0 = GetTickCount();
	const FitResult rN = FitFont(o, t.font, c.game, (int)hw);
	printf("  FitFont 14 pt, %u threads: %lu ms\n", hw, (unsigned long)(GetTickCount() - t0));
	CHECK(SameFit(r1, rN));
	CHECK(SameFit(r1, FitFont(o, t.font, c.game, 3)));
	CHECK(SameFit(r1, FitFont(o, t.font, c.game, 0)));
	// negative: the comparison can tell results apart
	FitResult d = r1;
	d.shift.begin()->second.first += 0.0625;
	CHECK(!SameFit(r1, d));
}

void TestRenderBasePlacesCells(int K)
{
	// the bar source of CheckBarAt, two target glyphs whose margins overlap
	Font src;
	src.pt = 24, src.texW = 64, src.texH = 64;
	Glyph sg;
	sg.ch = 'A', sg.u = 10, sg.v = 10, sg.width = 18, sg.height = 26, sg.originx = 0, sg.originy = 22;
	src.glyphs.push_back(sg);
	Image base(64, 64);
	for (int y = 4; y < 20; ++y)
		for (int x = 3; x < 15; ++x) base.at(10 + x, 10 + y) = 255.0f;
	Font tgt;
	tgt.pt = 24, tgt.texW = 64, tgt.texH = 64;
	Glyph a = sg, b = sg;
	a.u = 12, a.v = 10, a.width = 10, a.height = 14;
	b.u = 20, b.v = 12, b.width = 10, b.height = 14;
	b.ch = 'B';
	Glyph none = a;
	none.ch = 'C', none.width = 0, none.u = 40, none.v = 40;
	tgt.glyphs.push_back(a), tgt.glyphs.push_back(b), tgt.glyphs.push_back(none);
	Font srcAB = src;
	Glyph sb = sg;
	sb.ch = 'B';
	srcAB.glyphs.push_back(sb);
	const Outline o(srcAB, base, tgt, false);
	FitResult fit;
	fit.sx = 1.0, fit.sy = 1.0;
	fit.shift[a.ch] = std::make_pair(0.25, -0.5);
	fit.shift[b.ch] = std::make_pair(-0.25, 0.0);
	const Image r = RenderBase(o, tgt, fit, K);
	if (K == 2) CHECK(RenderBase2x(o, tgt, fit).px == r.px);
	CHECK(r.w == 64 * K && r.h == 64 * K);
	const Image ca = o.Cell(a, 1.0, 1.0, 0.25, -0.5, K), cb = o.Cell(b, 1.0, 1.0, -0.25, 0.0, K);
	// where only one cell reaches, the pixel is its value; where both do, the larger; elsewhere 0
	bool exact = true, anyBoth = false, anyInk = false;
	for (int y = 0; y < r.h; ++y)
		for (int x = 0; x < r.w; ++x)
		{
			float va = 0, vb = 0;
			const int ax = x - K * (a.u - 4), ay = y - K * (a.v - 4), bx = x - K * (b.u - 4), by = y - K * (b.v - 4);
			const bool inA = ax >= 0 && ay >= 0 && ax < ca.w && ay < ca.h, inB = bx >= 0 && by >= 0 && bx < cb.w && by < cb.h;
			if (inA) va = ca.at(ax, ay);
			if (inB) vb = cb.at(bx, by);
			if (inA && inB) anyBoth = true;
			if (va > 0 && vb > 0) anyInk = true;
			if (r.at(x, y) != std::max(va, vb)) exact = false;
		}
	CHECK(exact);
	CHECK(anyBoth && anyInk);  // the test really covers an overlap with ink in both
	// negative: not the sum, not a different shift
	FitResult other = fit;
	other.shift[a.ch] = std::make_pair(0.0, 0.0);
	CHECK(RenderBase(o, tgt, other, K).px != r.px);
}

// Task 28: where a glyph's ink sits across its advance. A column of ink in a 3 px rectangle that starts 1 px after the pen, in a
// 4 px advance: centroid 1 + 1.5, advance centre 2.
void TestInkOffsetMeasures()
{
	Glyph g;
	g.ch = 'i', g.u = 5, g.v = 3, g.width = 3, g.height = 4, g.a = 1, g.b = 3, g.c = 0, g.originx = 1;
	Image one(16, 16);
	for (int y = 0; y < 4; ++y) one.at(6, 3 + y) = 255.0f;  // column 1 of the rectangle
	double off = 99;
	CHECK(InkOffset(g, one, 1, off) && std::fabs(off - 0.5) < 1e-9);
	// at K = 2 the same place: texture columns 2 and 3 of the rectangle
	Image two(32, 32);
	for (int y = 0; y < 8; ++y) two.at(12, 6 + y) = 255.0f, two.at(13, 6 + y) = 255.0f;
	CHECK(InkOffset(g, two, 2, off) && std::fabs(off - 0.5) < 1e-9);
	// ink outside the rectangle does not count (the game cuts it off); the bearings and the pen offset do
	one.at(4, 3) = 255.0f, one.at(8, 4) = 255.0f;
	CHECK(InkOffset(g, one, 1, off) && std::fabs(off - 0.5) < 1e-9);
	Glyph h = g;
	h.a = 0, h.originx = 0, h.c = 1;
	CHECK(InkOffset(h, one, 1, off) && std::fabs(off + 0.5) < 1e-9);
	// coverage-weighted: a fainter column beside pulls the centroid towards it
	one.at(7, 3) = 85.0f;
	CHECK(InkOffset(g, one, 1, off) && off > 0.5 && off < 0.75);
	const Image none(16, 16);
	CHECK(!InkOffset(g, none, 1, off));
	// Task 29, the body: an 'i' whose stem (rows 3..5 of a 6 row rectangle, on the baseline) is in column 2 and whose dot (row 0) is in
	// column 0. With body 3 (the x-height box) only the stem counts; with body 0, or a glyph within the box, all of it.
	Glyph d = g;
	d.height = 6, d.originy = 6;
	Image dot(16, 16);
	for (int y = 3; y < 6; ++y) dot.at(d.u + 2, d.v + y) = 255.0f;
	dot.at(d.u, d.v) = 255.0f;
	CHECK(InkOffset(d, dot, 1, off, 3) && std::fabs(off - 1.5) < 1e-9);  // stem: column 2 + 0.5 + originx 1 - advance centre 2
	CHECK(InkOffset(d, dot, 1, off) && std::fabs(off - 1.0) < 1e-9);     // all: (3 * 2.5 + 0.5) / 4 + 1 - 2
	CHECK(InkOffset(d, dot, 1, off, 6) && std::fabs(off - 1.0) < 1e-9);  // within the box: all
	Glyph q = d;
	q.height = 3;  // wholly above the baseline (a quote): all of its 3 rows, which hold only the dot
	CHECK(InkOffset(q, dot, 1, off, 3) && std::fabs(off + 0.5) < 1e-9);
	Font xf;
	Glyph xg;
	xg.ch = 'x', xg.width = 3, xg.originy = 7;
	xf.glyphs.push_back(xg);
	CHECK(XHeightRows(xf) == 7 && XHeightRows(Font()) == 0);
}

// One glyph per character in a 4 px advance (rectangle = advance), its ink one column at col; offset col + 0.5 - 2.
Glyph ColumnGlyph(int ch, int u, Image& img, int col)
{
	Glyph g;
	g.ch = ch, g.u = u, g.v = 2, g.width = 4, g.height = 5, g.a = 0, g.b = 4, g.c = 0, g.originx = 0, g.originy = 5;
	for (int y = 0; y < g.height; ++y) img.at(u + col, g.v + y) = 255.0f;
	return g;
}

void TestDesignOffsetsAverageSizes()
{
	Font f12, f16, f24;
	f12.pt = 12, f16.pt = 16, f24.pt = 24;
	Image b12(64, 16), b16(64, 16), b24(64, 16);
	f12.glyphs.push_back(ColumnGlyph('i', 2, b12, 0));   // replaced by the repeat below
	f12.glyphs.push_back(ColumnGlyph('i', 10, b12, 2));  // +0.5
	f16.glyphs.push_back(ColumnGlyph('i', 2, b16, 1));   // -0.5
	f16.glyphs.push_back(ColumnGlyph('o', 10, b16, 3));  // +1.5, in this font only
	f24.glyphs.push_back(ColumnGlyph('i', 2, b24, 2));   // +0.5
	Glyph blank = ColumnGlyph('x', 20, b24, 0);
	b24.at(20, 2 + 0) = 0, b24.at(20, 3) = 0, b24.at(20, 4) = 0, b24.at(20, 5) = 0, b24.at(20, 6) = 0;
	f24.glyphs.push_back(blank);  // no ink: no entry
	Glyph space;
	space.ch = ' ', space.b = 5;
	f24.glyphs.push_back(space);  // no width: no entry
	const std::vector<const Font*> fonts = {&f12, &f16, &f24};
	const std::vector<const Image*> bases = {&b12, &b16, &b24};
	const std::map<int, double> d = DesignOffsets(fonts, bases);
	CHECK(d.size() == 2 && d.count('i') && d.count('o'));
	if (d.count('i')) CHECK(std::fabs(d.at('i') - (0.5 / 12 - 0.5 / 16 + 0.5 / 24) / 3) < 1e-12);
	if (d.count('o')) CHECK(std::fabs(d.at('o') - 1.5 / 16) < 1e-12);
}

// The bar source of CheckBarAt (a bar centred in its 18 px box) and a target glyph whose 14 px rectangle holds the 12 px bar with
// 1 px to spare on each side, in a 16 px advance (bearings 1 and 1): the ink sits at the advance centre plus the x shift.
struct BarPlacement
{
	Font src, tgt;
	Image base;
	Glyph a, b;
};
BarPlacement MakeBarPlacement()
{
	BarPlacement s;
	s.src.pt = 24, s.src.texW = 64, s.src.texH = 64;
	Glyph sg;
	sg.ch = 'A', sg.u = 10, sg.v = 10, sg.width = 18, sg.height = 26, sg.originx = 0, sg.originy = 22;
	s.src.glyphs.push_back(sg);
	sg.ch = 'B';
	s.src.glyphs.push_back(sg);
	s.base = Image(64, 64);
	for (int y = 4; y < 20; ++y)
		for (int x = 3; x < 15; ++x) s.base.at(10 + x, 10 + y) = 255.0f;
	s.tgt.pt = 24, s.tgt.texW = 64, s.tgt.texH = 64;
	s.a = sg;
	s.a.ch = 'A', s.a.u = 12, s.a.v = 10, s.a.width = 14, s.a.height = 26, s.a.a = 1, s.a.b = 14, s.a.c = 1, s.a.originx = 1;
	s.b = s.a;
	s.b.ch = 'B', s.b.u = 40;
	s.tgt.glyphs.push_back(s.a), s.tgt.glyphs.push_back(s.b);
	return s;
}

void TestPlaceByDesign()
{
	const BarPlacement s = MakeBarPlacement();
	const Outline o(s.src, s.base, s.tgt, false);
	FitResult fit;
	fit.sx = 1.0, fit.sy = 1.0;
	fit.shift['A'] = std::make_pair(0.4, 0.0);   // the fit followed a 1x bitmap rounded 0.4 px right
	fit.shift['B'] = std::make_pair(0.4, 0.25);  // no design entry: untouched
	const auto offOf = [&](const FitResult& f, const Glyph& g) {
		double off = 99;
		CHECK(InkOffset(g, RenderBase(o, s.tgt, f, 2), 2, off));
		return off;
	};
	const double before = offOf(fit, s.a);
	CHECK(std::fabs(before - 0.4) < 0.05);  // the test can tell: the glyph starts off centre
	// centred by design: the 2x ink comes to the advance centre
	std::map<int, double> design;
	design['A'] = 0.0;
	FitResult f0 = fit;
	const Placement p0 = PlaceByDesign(o, s.tgt, design, f0);
	printf("  centred: offset %.3f -> %.3f, moved %d, largest %.3f\n", before, offOf(f0, s.a), p0.moved, p0.largest);
	CHECK(std::fabs(offOf(f0, s.a)) < 0.05);
	CHECK(p0.moved == 1 && p0.clamped == 0 && std::fabs(p0.largest - 0.4) < 0.05);
	CHECK(f0.shift['B'] == fit.shift['B'] && f0.shift['A'].second == fit.shift['A'].second);
	// another design bearing is kept
	design['A'] = 0.5 / 24;
	FitResult f1 = fit;
	PlaceByDesign(o, s.tgt, design, f1);
	CHECK(std::fabs(offOf(f1, s.a) - 0.5) < 0.05);
	// Task 29: the game draws past the rectangle, so the rectangle does not bound the move; the advance does. A design place past the
	// advance stops at its edge: the ink is not pushed into the neighbour's advance. The bar (12 px, at offset 0 1 px inside the
	// rectangle, 2 px inside the advance) passes the rectangle's side (offset 1) and stops at the advance's (offset 2).
	design['A'] = 3.0 / 24;
	FitResult f2 = fit;
	const Placement p2 = PlaceByDesign(o, s.tgt, design, f2);
	const double held = f2.shift['A'].first;  // the bar's offset (it is centred at shift 0); InkOffset sees only the rectangle
	printf("  held: offset %.3f\n", held);
	CHECK(p2.clamped == 1 && held >= 1.8 && held < 2.2);
	// what lies outside the advance on the right is at most 1 % of the glyph's ink (none before the move)
	const auto inkIn = [&](const Image& r, int x0, int x1) {
		double t = 0;
		for (int y = 2 * (s.a.v - 4); y < 2 * (s.a.v + s.a.height + 4); ++y)
			for (int x = x0; x < x1; ++x) t += r.at(x, y);
		return t;
	};
	const Image r0 = RenderBase(o, s.tgt, fit, 2), r2 = RenderBase(o, s.tgt, f2, 2);
	const int L = 2 * (s.a.u - 4), R = 2 * (s.a.u + s.a.width + 4);
	const int P = 2 * (s.a.u - s.a.originx), E = P + 2 * (s.a.a + s.a.b + s.a.c);  // the advance in texture px
	const int B = 2 * (s.a.u + s.a.width);                                          // the rectangle's right side
	CHECK(inkIn(r0, E, R) == 0 && inkIn(r0, L, P) == 0 && inkIn(r0, B, R) == 0);
	CHECK(inkIn(r2, E, R) <= 0.0101 * inkIn(r2, L, R) && inkIn(r2, E, R) > 0);
	CHECK(inkIn(r2, B, R) > 0.05 * inkIn(r2, L, R));  // negative: past the rectangle, which no longer bounds it
	// a glyph without an advance is bounded by its rectangle, as before
	{
		BarPlacement z = MakeBarPlacement();
		z.tgt.glyphs[0].a = z.tgt.glyphs[0].b = z.tgt.glyphs[0].c = 0;
		const Outline oz(z.src, z.base, z.tgt, false);
		FitResult fz = fit;
		std::map<int, double> dz;
		dz['A'] = 10.0 / 24;  // the bar's centre 10 px right of the pen (the centre of a zero advance): 1.6 px right of where it is
		const Placement pz = PlaceByDesign(oz, z.tgt, dz, fz);
		// the bar ends 14.4 px right of the pen (originx 1 + 1 + 12 + 0.4): it may move until it meets the rectangle's right side (0.6 px)
		CHECK(pz.clamped == 1 && fz.shift['A'].first > 0.95 && fz.shift['A'].first < 1.25);
	}
	// the same with more threads
	FitResult f3 = fit;
	const Placement p3 = PlaceByDesign(o, s.tgt, design, f3, 4);
	CHECK(SameFit(f2, f3) && p3.moved == p2.moved && p3.largest == p2.largest);
}

void TestOutlinesShareOneSource()
{
	const SynthFont& s24 = *g_si.Find(24);
	const SynthFont& t14 = *g_si.Find(14);
	const SynthFont& t20 = *g_si.Find(20);
	const std::shared_ptr<const SourceMasks> sm = std::make_shared<const SourceMasks>(s24.font, s24.base);
	const Outline a(sm, t14.font, true), b(sm, t20.font, true);
	CHECK(&a.Source() == &b.Source() && &a.Source() == sm.get());
	const Outline own14(s24.font, s24.base, t14.font, true), own20(s24.font, s24.base, t20.font, true);
	CHECK(&own14.Source() != &own20.Source());  // negative: the self-building constructor does not share
	bool same = true;
	for (size_t i = 0; i < t14.font.glyphs.size(); i += 3)
		if (a.Cell(t14.font.glyphs[i], 0.98, 1.02, 0.25, -0.125).px != own14.Cell(t14.font.glyphs[i], 0.98, 1.02, 0.25, -0.125).px) same = false;
	for (size_t i = 0; i < t20.font.glyphs.size(); i += 3)
		if (b.Cell(t20.font.glyphs[i], 0.98, 1.02, 0.25, -0.125).px != own20.Cell(t20.font.glyphs[i], 0.98, 1.02, 0.25, -0.125).px) same = false;
	CHECK(same);
	CHECK(a.FlatHeight() == own14.FlatHeight() && a.FlatHeight() > 10.0);
}

// ---- Task 7: SHA-256, the command line, the generator ----

std::string HexOf(const Bytes& b) { return Sha256Hex(b.empty() ? NULL : &b[0], b.size()); }
Bytes Pattern(size_t n)
{
	Bytes b(n);
	for (size_t i = 0; i < n; ++i) b[i] = (uint8_t)((i * 7 + 3) & 255);
	return b;
}
void TestSha256KnownAnswers()
{
	CHECK(HexOf(Pattern(0)) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	CHECK(HexOf(Pattern(1)) == "084fed08b978af4d7d196a7446a86b58009e636b611db16211b65a9aadff29c5");
	// the padding boundaries: 55 (one block), 56 (the length spills into a second), 63, 64, 65, 119, 120, 128, 1000
	CHECK(HexOf(Pattern(55)) == "e7313d333c272e639f790978283f9eb392e843d0f29b7016828bb1daa4aac70b");
	CHECK(HexOf(Pattern(56)) == "4324d65f3c103567f5589c710bc08f8523f929a9272e3af36fc968e52abc6c27");
	CHECK(HexOf(Pattern(63)) == "81c80242132f230c3bd41b3e63bbcff16107339549214a99614ff26664625055");
	CHECK(HexOf(Pattern(64)) == "39e3d7b6b5d075d37d053ad89b24b41bef4f3c29760c84447cab3f3be1882241");
	CHECK(HexOf(Pattern(65)) == "aacca6ff74fdbb296d165a45cecfa04e5127bc008770fbbdd48006f2d2fae95e");
	CHECK(HexOf(Pattern(119)) == "9ce7368e4daf32341631b492e80359dc9f594b48453cd0dd5bf0b19279cc177e");
	CHECK(HexOf(Pattern(120)) == "7836b787757e95e58b3ca5aec90b1b004e8deba1e50e9675af9cabf1a13a04b5");
	CHECK(HexOf(Pattern(128)) == "d2742f1f4ac6bb7ca2b239ee18402ba8b3f9f8e652d2a72973c2b9ba11c08cf6");
	CHECK(HexOf(Pattern(1000)) == "1e9bc38cbf860b9ec31918b065f9b52476c549a782e0e7990bed8ce3868d2371");
	const std::string abc = "abc";
	CHECK(Sha256Hex((const uint8_t*)abc.data(), abc.size()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	const std::string two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
	CHECK(Sha256Hex((const uint8_t*)two.data(), two.size()) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	const Bytes million(1000000, 'a');
	CHECK(HexOf(million) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
	Bytes q = Pattern(64);
	q[10] ^= 1;  // negative: one flipped bit changes the digest
	CHECK(HexOf(q) != HexOf(Pattern(64)));
}

bool Parse(std::initializer_list<const wchar_t*> args, GenArgs& a)
{
	std::vector<wchar_t*> v;
	static wchar_t prog[] = L"vp64fonts.exe";
	v.push_back(prog);
	std::vector<std::wstring> keep(args.begin(), args.end());
	for (size_t i = 0; i < keep.size(); ++i) v.push_back(&keep[i][0]);
	std::string err;
	return ParseCommandLine((int)v.size(), v.data(), a, err);
}
void TestCliUsage()
{
	GenArgs a;
	CHECK(Parse({L"--game", L"G d", L"--out", L"O \u00e9"}, a) && a.game == L"G d" && a.out == L"O \u00e9" && a.threads == 0);
	CHECK(Parse({L"--out", L"O", L"--game", L"G", L"--threads", L"3"}, a) && a.threads == 3 && a.failAfterWrites == -1);
	// each of these is a usage error
	CHECK(!Parse({}, a));
	CHECK(!Parse({L"--game", L"G"}, a));
	CHECK(!Parse({L"--out", L"O"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--threads"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--threads", L"x"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--threads", L"-1"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--threads", L"3x"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--threads", L"1", L"--threads", L"2"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"extra"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--bogus", L"1"}, a));
	CHECK(!Parse({L"--game", L"G", L"--game", L"H", L"--out", L"O"}, a));
	CHECK(!Parse({L"--game", L"", L"--out", L"O"}, a));
	CHECK(!Parse({L"--help"}, a));
	// --log: one file name, once, not empty
	CHECK(Parse({L"--game", L"G", L"--out", L"O", L"--log", L"L \u00e9.txt"}, a) && a.logFile == L"L \u00e9.txt");
	CHECK(Parse({L"--game", L"G", L"--out", L"O"}, a) && a.logFile.empty());
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--log"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--log", L""}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--log", L"a", L"--log", L"b"}, a));
	// --scale: 2 (the default) or 4, once
	CHECK(Parse({L"--game", L"G", L"--out", L"O"}, a) && a.scale == 2);
	CHECK(Parse({L"--game", L"G", L"--out", L"O", L"--scale", L"2"}, a) && a.scale == 2);
	CHECK(Parse({L"--scale", L"4", L"--game", L"G", L"--out", L"O", L"--threads", L"1"}, a) && a.scale == 4 && a.threads == 1);
	const wchar_t* badScale[] = {L"0", L"1", L"3", L"8", L"02", L"4 ", L" 4", L"-2", L"x", L"", L"2.0", L"44"};
	for (size_t i = 0; i < sizeof badScale / sizeof badScale[0]; ++i) CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--scale", badScale[i]}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--scale"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--scale", L"2", L"--scale", L"4"}, a));
	CHECK(!Parse({L"--game", L"G", L"--out", L"O", L"--scale", L"4", L"--scale", L"4"}, a));
	// RunGenerator itself: empty folders or a negative thread count are exit 2 and write nothing
	std::string log;
	GenArgs b;
	b.out = g_scratch + L"\\usage out";
	CHECK(RunGenerator(b, log) == 2);
	b.game = g_synthRoot;
	b.threads = -1;
	CHECK(RunGenerator(b, log) == 2);
	CHECK(GetFileAttributesW(b.out.c_str()) == INVALID_FILE_ATTRIBUTES);
	// and so is a scale other than 2 or 4
	const int badScales[] = {0, 1, 3, 8, -2};
	b.threads = 0;
	for (int i = 0; i < 5; ++i)
	{
		b.scale = badScales[i];
		CHECK(RunGenerator(b, log) == 2);
	}
	CHECK(GetFileAttributesW(b.out.c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((b.out + L".partial").c_str()) == INVALID_FILE_ATTRIBUTES);
}


// Deletes a file or folder tree (test scratch only).
void RemoveAll(const std::wstring& path)
{
	const DWORD at = GetFileAttributesW(path.c_str());
	if (at == INVALID_FILE_ATTRIBUTES) return;
	SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
	if (!(at & FILE_ATTRIBUTE_DIRECTORY))
	{
		DeleteFileW(path.c_str());
		return;
	}
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring n = fd.cFileName;
			if (n != L"." && n != L"..") RemoveAll(path + L"\\" + n);
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(path.c_str());
}
// A run of this program must not see what an earlier one left: every output and install the generator tests make is named "gen ...".
void CleanGeneratorScratch()
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((g_scratch + L"\\gen *").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	std::vector<std::wstring> names;
	do
		names.push_back(fd.cFileName);
	while (FindNextFileW(h, &fd));
	FindClose(h);
	for (size_t i = 0; i < names.size(); ++i) RemoveAll(g_scratch + L"\\" + names[i]);
}

bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
// every file under dir (recursive), relative paths with backslashes, sorted
void ListTree(const std::wstring& dir, const std::wstring& rel, std::vector<std::wstring>& out)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do
	{
		const std::wstring n = fd.cFileName;
		if (n == L"." || n == L"..") continue;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			ListTree(dir + L"\\" + n, rel + n + L"\\", out);
		else
			out.push_back(rel + n);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(out.begin(), out.end());
}
struct Gen
{
	int rc;
	std::string log;
};
Gen RunGen(const std::wstring& game, const std::wstring& out, int threads, int failAfter = -1, int scale = 2)
{
	GenArgs a;
	a.game = game, a.out = out, a.threads = threads, a.failAfterWrites = failAfter, a.scale = scale;
	Gen g;
	const DWORD t0 = GetTickCount();
	g.rc = RunGenerator(a, g.log);
	printf("  RunGenerator(threads %d, scale %d) exit %d in %lu ms\n", threads, scale, g.rc, (unsigned long)(GetTickCount() - t0));
	return g;
}
// A failed run leaves neither the output folder nor its .partial.
void CheckNothingWritten(const std::wstring& out) { CHECK(!Exists(out) && !Exists(out + L".partial")); }
bool Contains(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }
SynthInstall FreshInstall(const wchar_t* tag, const SynthOptions& o = SynthOptions())
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\gen " + tag + L" \u00e9", o);
	CHECK(si.ok);
	return si;
}
// Replaces entries of the install's pack (lower-case names) and writes it back.
bool ReplaceInPack(const SynthInstall& si, const std::map<std::string, Bytes>& repl)
{
	Pack p;
	std::string err;
	if (!ReadFpk(si.fpkPath, p, err)) return false;
	std::vector<std::pair<std::string, Bytes> > es;
	for (Pack::const_iterator i = p.begin(); i != p.end(); ++i)
	{
		std::map<std::string, Bytes>::const_iterator r = repl.find(i->first);
		es.push_back(std::make_pair(i->first, r == repl.end() ? i->second : r->second));
	}
	return WriteSynthPack(si.fpkPath, es);
}
Bytes FlatDds(int w, int h, uint8_t v) { return Dds8(w, h, std::vector<uint8_t>((size_t)w * (size_t)h, v), ""); }

const char* kCivPkg =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Civ5Package>\n\t<GUID>{5f0c2a8e-3d1b-4e7a-9c64-2b8d0e1f7a35}</GUID>\n\t<Version>1</Version>\n"
    "\t<Priority>%PRIO%</Priority>\n\t<PTags>\n\t\t<Tag>Version</Tag>\n\t</PTags>\n\t<Name>\n\t\t<Value language=\"en_US\">VP64 sharper interface text</Value>\n"
    "\t</Name>\n\t<Description>\n\t\t<Value language=\"en_US\">Tw Cen MT font textures at 2x, generated on this computer from the game's own glyphs by the "
    "VP64 installer.</Value>\n\t</Description>\n\t<UISkin name=\"%SKIN%\" set=\"%SET%\" platform=\"Common\">\n\t\t<Skin>\n\t\t\t<Directory>Fonts</Directory>\n"
    "\t\t</Skin>\n\t</UISkin>\n</Civ5Package>\n";
std::string PkgText(const char* prio, const char* skin, const char* set)
{
	std::string t = kCivPkg;
	const char* from[] = {"%PRIO%", "%SKIN%", "%SET%"};
	const char* to[] = {prio, skin, set};
	for (int i = 0; i < 3; ++i)
		for (size_t p; (p = t.find(from[i])) != std::string::npos;) t.replace(p, strlen(from[i]), to[i]);
	std::string crlf;  // the spike's Python wrote the files with Windows line endings
	for (size_t i = 0; i < t.size(); ++i)
	{
		if (t[i] == '\n') crlf += '\r';
		crlf += t[i];
	}
	return crlf;
}

std::wstring g_genOut;  // the output of the first full run, used by the later tests
std::wstring g_genOut1;

void TestGeneratorWritesPackage()
{
	CleanGeneratorScratch();
	g_genOut = g_scratch + L"\\gen out \u00e9\u00fc";
	const Gen g = RunGen(g_synthRoot, g_genOut, 0);
	if (g.rc != 0) printf("%s\n", g.log.c_str());
	CHECK(g.rc == 0);
	CHECK(!Exists(g_genOut + L".partial"));
	std::vector<std::wstring> files;
	ListTree(g_genOut, L"", files);
	CHECK(files.size() == 34);
	std::vector<std::wstring> want;
	want.push_back(L"files.txt");
	for (int i = 0; i < 3; ++i) want.push_back(L"VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_" + std::to_wstring(i) + L".Civ5Pkg");
	std::vector<std::string> srcs;
	for (size_t i = 0; i < g_si.fonts.size(); ++i)
		for (std::map<std::string, Image>::const_iterator k = g_si.fonts[i].bySrc.begin(); k != g_si.fonts[i].bySrc.end(); ++k)
			srcs.push_back(k->first);
	CHECK(srcs.size() == 30);
	for (size_t i = 0; i < srcs.size(); ++i) want.push_back(L"VP64_HiDPI_Fonts\\Fonts\\" + std::wstring(srcs[i].begin(), srcs[i].end()));
	std::sort(want.begin(), want.end());
	CHECK(files == want);

	// the three Civ5Pkg files: the exact text
	CHECK(ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_0.Civ5Pkg") == PkgText("050", "BaseGame", "BaseGame"));
	CHECK(ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_1.Civ5Pkg") == PkgText("150", "Expansion1Primary", "Expansion1"));
	CHECK(ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_2.Civ5Pkg") == PkgText("250", "Expansion2Primary", "Expansion2"));
	CHECK(PkgText("050", "BaseGame", "BaseGame") != PkgText("150", "BaseGame", "BaseGame"));  // negative: the check can tell texts apart

	// files.txt: relative path, tab, SHA-256 of the file; sorted; does not list itself; every file is listed
	const std::string ft = ReadText(g_genOut + L"\\files.txt");
	std::vector<std::string> lines;
	for (size_t p = 0; p < ft.size();)
	{
		const size_t e = ft.find('\n', p);
		if (e == std::string::npos) break;
		lines.push_back(ft.substr(p, e - p)), p = e + 1;
	}
	CHECK(lines.size() == 33 && !ft.empty() && ft[ft.size() - 1] == '\n' && ft.find('\r') == std::string::npos);
	bool sorted = true, hashesOk = true, prefix = true, selfListed = false;
	std::vector<std::wstring> listed;
	for (size_t i = 0; i < lines.size(); ++i)
	{
		const size_t t = lines[i].find('\t');
		if (t == std::string::npos || lines[i].size() != t + 1 + 64)
		{
			hashesOk = false;
			continue;
		}
		const std::string rel = lines[i].substr(0, t);
		if (i && !(lines[i - 1].substr(0, lines[i - 1].find('\t')) < rel)) sorted = false;
		if (rel.compare(0, 17, "VP64_HiDPI_Fonts\\") != 0) prefix = false;
		if (rel == "files.txt") selfListed = true;
		const std::wstring wrel(rel.begin(), rel.end());
		listed.push_back(wrel);
		const std::string data = ReadText(g_genOut + L"\\" + wrel);
		if (Sha256Hex((const uint8_t*)data.data(), data.size()) != lines[i].substr(t + 1)) hashesOk = false;
	}
	CHECK(sorted && hashesOk && prefix && !selfListed);
	std::sort(listed.begin(), listed.end());
	std::vector<std::wstring> others(want.begin(), want.end());
	others.erase(std::find(others.begin(), others.end(), std::wstring(L"files.txt")));
	CHECK(listed == others);

	// one texture: the game file's header with 2x size, two levels, level 1 = the game's 1x texture
	const SynthFont& f16 = *g_si.Find(16);
	const std::string src = "TwCenMT16Stroke.dds";
	CHECK(f16.bySrc.count(src) == 1);
	const std::string dds = ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\Fonts\\" + std::wstring(src.begin(), src.end()));
	CHECK(dds.size() == 128 + 1024 * 1024 + 512 * 512);
	if (dds.size() == 128 + 1024 * 1024 + 512 * 512)
	{
		const Bytes b(dds.begin(), dds.end());
		CHECK(b[0] == 'D' && Get32(b, 12) == 1024 && Get32(b, 16) == 1024 && Get32(b, 20) == 0 && Get32(b, 28) == 2);
		CHECK((Get32(b, 8) & 0x20000) && (Get32(b, 108) & 0x400008) == 0x400008);
		bool tagZero = true;
		for (size_t i = 0x74; i < 0x7C; ++i) tagZero = tagZero && b[i] == 0;
		CHECK(tagZero);
		const Image& one = f16.bySrc.find(src)->second;
		bool level1 = true;
		for (size_t i = 0; i < one.px.size(); ++i)
			if ((float)b[128 + 1024 * 1024 + i] != one.px[i]) level1 = false;
		CHECK(level1);
		// level 0 is a plausible 2x of the layer: shrunk back it is close to the game's (a stroke made from the fitted 2x base)
		Image l0(1024, 1024);
		for (size_t i = 0; i < l0.px.size(); ++i) l0.px[i] = (float)b[128 + i];
		const double r = RmseVs(l0, one);
		printf("  2x stroke shrunk back vs the 1x stroke: rmse %.2f\n", r);
		CHECK(r < 30.0);
		CHECK(l0.px != std::vector<float>(l0.px.size(), 0.0f));
	}
	// the plain layer's 2x is the Base's 2x (same pixels, own header and level 1)
	const std::string pl = ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16.dds");
	const std::string bs = ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Base.dds");
	CHECK(pl.size() == bs.size() && pl.size() > 128 && pl.compare(128, 1024 * 1024, bs, 128, 1024 * 1024) == 0);

	// the log: per font the fit and the effect parameters, then the total
	CHECK(Contains(g.log, "TwCenMT14") && Contains(g.log, "TwCenMT24") && Contains(g.log, "median") && Contains(g.log, "p90") &&
	      Contains(g.log, "shadowOp") && Contains(g.log, "softSigma") && Contains(g.log, "softGain") && Contains(g.log, "strokeR") &&
	      Contains(g.log, "total"));
	// a second run into the same folder is refused and leaves it as it was
	const std::string before = ReadText(g_genOut + L"\\files.txt");
	const Gen again = RunGen(g_synthRoot, g_genOut, 0);
	CHECK(again.rc == 5 && ReadText(g_genOut + L"\\files.txt") == before && !Exists(g_genOut + L".partial"));
}

// Task 28, end to end: the 16 pt font's 'i' is drawn a fraction of a pixel right in its 1x cell (nudgeI; the game rounds every glyph to
// whole pixels, which can put a narrow glyph off its design place). The 2x 'i' comes out at the place the six
// fonts agree on, not at the 16 pt bitmap's rounded place, and the log says how many glyphs moved.
void TestGeneratorPlacesGlyphsByDesign()
{
	SynthOptions o;
	o.nudgeI = 0.45;
	const SynthInstall si = MakeSynthInstall(g_scratch + L"\\synth nudge", o);
	CHECK(si.ok);
	if (!si.ok) return;
	const std::wstring out = g_scratch + L"\\gen nudge";
	const Gen g = RunGen(si.root, out, 0);
	CHECK(g.rc == 0);
	CHECK(Contains(g.log, "placed by design"));
	std::vector<const Font*> fonts;
	std::vector<const Image*> bases;
	for (size_t i = 0; i < si.fonts.size(); ++i) fonts.push_back(&si.fonts[i].font), bases.push_back(&si.fonts[i].base);
	const std::map<int, double> design = DesignOffsets(fonts, bases);
	const SynthFont& f16 = *si.Find(16);
	const std::string dds = ReadText(out + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Base.dds");
	CHECK(dds.size() == 128 + 1024 * 1024 + 512 * 512 && design.count('i') && design.count('n'));
	if (dds.size() != 128 + 1024 * 1024 + 512 * 512 || !design.count('i') || !design.count('n')) return;
	Image l0(1024, 1024);
	for (size_t i = 0; i < l0.px.size(); ++i) l0.px[i] = (float)(uint8_t)dds[128 + i];
	for (const int ch : {'i', 'n'})
	{
		const Glyph* gl = FindGlyph(f16.font, ch);
		double one = 99, two = 99;
		const int body = XHeightRows(f16.font);
		CHECK(gl && InkOffset(*gl, f16.base, 1, one, body) && InkOffset(*gl, l0, 2, two, body));
		const double want = design.at(ch) * 16;
		printf("  16 pt '%c': 1x offset %+.3f, design %+.3f, 2x offset %+.3f\n", ch, one, want, two);
		CHECK(std::fabs(two - want) < 0.08);
		if (ch == 'i') CHECK(one - want > 0.3);  // the input really is off: the 1x place is not the answer
	}
}

void TestGeneratorThreadsOneEqualsMany()
{
	// one thread, in another folder with a space and non-ASCII letters; every file is identical to the all-threads run
	g_genOut1 = g_scratch + L"\\gen out one \u00e4\u00f6";
	const Gen g = RunGen(g_synthRoot, g_genOut1, 1, -1, 2);  // scale 2 given explicitly (the all-threads run uses the default)
	CHECK(g.rc == 0);
	std::vector<std::wstring> a, b;
	ListTree(g_genOut, L"", a);
	ListTree(g_genOut1, L"", b);
	CHECK(a.size() == 34 && a == b);
	bool same = true;
	for (size_t i = 0; i < a.size(); ++i)
		if (ReadText(g_genOut + L"\\" + a[i]) != ReadText(g_genOut1 + L"\\" + a[i])) same = false;
	CHECK(same);
	// negative: the comparison sees a difference
	CHECK(ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Base.dds") != ReadText(g_genOut + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Stroke.dds"));
}

// The --scale 2 output of the synthetic install, pinned: files.txt as the generator wrote it before --scale existed (the SHA-256 of
// every other file, so this pins all 34 files). Captured from the release build and checked equal under the ASan (/Od) build.
// It changes only when the 2x output is meant to change; then capture it again from a run of the program on --make-synth.
// Captured again for Task 28 (glyphs placed by design across their advance, PlaceByDesign): every texture changed.
// Captured again for Task 29 (no per-glyph y shift, one baseline per font; placement by the body's centroid): every texture changed;
// and again in its fix round (moves bounded by the advance, not the rectangle).
const char* kRefFilesTxt =
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT14.dds	0d88cedeee3bd4723bf6d41598f508c72253ffa342666667f5edd7eb15b53013\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT14Base.dds	0d88cedeee3bd4723bf6d41598f508c72253ffa342666667f5edd7eb15b53013\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT14Shadow.dds	27fa2d4d28a799738d684f8e35e44e99c160526c5c3a4c793fa323f3fd0be957\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT14Soft.dds	a0c59d163c18dc051cbe9d4fbbef01a67e03dd25e35a98392e3e384e3f204e50\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT14Stroke.dds	cf6ddc0293fd988e2a2a846f25d013b31cbe0bba1aec230144496e87c5b3492c\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT16.dds	49b9922a3b8543203d34cfe654081f8b697f205bd62f0eaf3c8ba91e04d0ce0d\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Base.dds	49b9922a3b8543203d34cfe654081f8b697f205bd62f0eaf3c8ba91e04d0ce0d\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Shadow.dds	d18a278e0443d34f852482f17854b5975af5e13727e8449b138fab3f611d6836\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Soft.dds	1416c2f35c6f8dfbec28031f673ad0f6de63e78842fbdaccb5c848c695276bc4\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Stroke.dds	5720b9cb99bcdae079a65d2aeb9a8b6636d6ec677799bfc652ac4ba1efdfeefc\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT18 Soft.dds	390f993bd399b9d296705407b59a798c887a347c66bea1b216f06a551cc4ccf2\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT18.dds	fc5e693740f4aadc1b18c2ae24ad922ee26169639184a1ee7a69cf20ba3dec0e\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT18Base.dds	fc5e693740f4aadc1b18c2ae24ad922ee26169639184a1ee7a69cf20ba3dec0e\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT18Shadow.dds	99453af47a7b8b4acac14b06a66be2ecfc66fbe062d4a636b0ea75aac8bea018\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT18Stroke.dds	1d0f7ca5b13634fee6f6f004d93115bbbec60efbb74de701e5de1f53cf03c2ad\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT20.dds	78ec09378b4ed9b8e1409f40f4046d40a86c59297d607e5143873ffa9234cefa\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT20Base.dds	78ec09378b4ed9b8e1409f40f4046d40a86c59297d607e5143873ffa9234cefa\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT20Shadow.dds	093c8403192498323d7559d4343abfdb51c769c65dafad4e169483d9de53c0ed\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT20Soft.dds	26055e9b168796bf0026745bcfa06ca57ced7246cb004a07104beda6d8c6c96a\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT20Stroke.dds	fa8192377ddf857041e4c4561593752e81605a3b1073fafa8e3b7391dc91cd68\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT22.dds	d4a2328e0e8f0f49b17c13b7fb4dbfa383c5abfddd846f63857d5fdbfda05a80\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT22Base.dds	d4a2328e0e8f0f49b17c13b7fb4dbfa383c5abfddd846f63857d5fdbfda05a80\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT22Shadow.dds	2b90803acfa9351718de1074d3245116248d6834f408038944dc695274c63348\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT22Soft.dds	21d271ce83e897ee841dae4e6405f79f8b5771caabad7597004722913fa17259\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT22Stroke.dds	15528d169a3d6e34a4521f900badfc25620a43ea8e68f7f4c09f5e29070585bc\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT24.dds	1094098aed5510af89b4895165b32e50b862d582a5a3fa50fc57ee6be50c49b5\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT24Base.dds	1094098aed5510af89b4895165b32e50b862d582a5a3fa50fc57ee6be50c49b5\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT24Shadow.dds	09d1a53fa828c65a025b514ed9bc119edf7fe990d0014c5b2e5eb73311d580c8\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT24Soft.dds	d00a2ff0236a90080454eb0907c352e8acbbe1c31cba9a701af699cb00dfc9c9\n"
    "VP64_HiDPI_Fonts\\Fonts\\TwCenMT24Stroke.dds	2d01c75129e79e79842acdbbf6ae1200a02b1425e4cfb40ce45d594430b6ba0a\n"
    "VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_0.Civ5Pkg	565de210d7d0b606e6da0079c89ce4a7b13e39470a02ff14c23761d27838b651\n"
    "VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_1.Civ5Pkg	93c7ef2cfb0bce25d1dea7858753a10e0c3dc97da6f4db38c3f4d358043f8947\n"
    "VP64_HiDPI_Fonts\\VP64_HiDPI_Fonts_2.Civ5Pkg	f544e96408e5cc9a993f63d166cf3656f47a2d2283797266e887eec4ce4e3909\n";
void TestGeneratorScale2MatchesReference()
{
	const std::string ft = ReadText(g_genOut + L"\\files.txt");
	const std::string want = kRefFilesTxt;
	CHECK(ft == want);
	if (ft == want) return;
	for (size_t p = 0; p < want.size();)  // name the lines that differ
	{
		const size_t e = want.find('\n', p);
		const std::string line = want.substr(p, e - p + 1);
		if (ft.find(line) == std::string::npos) printf("  differs from the reference: %s", line.c_str());
		p = e + 1;
	}
}

// --scale 4: the same files; each texture's levels are 4x, then exactly the --scale 2 file's two levels; the header is the 2x file's
// with the size doubled and three levels. The 4x run uses all threads; its thread independence follows from the parts: the fit (shared
// with 2x, checked 1 thread vs many by TestGeneratorThreadsOneEqualsMany through level 1), RenderBase, Shadow and Soft (one thread)
// and StrokeTiled (TestStrokeTiledMatchesStroke) - a second full single-threaded run at 4x would double the suite's time.
std::wstring g_genOut4;
void TestGeneratorScale4()
{
	g_genOut4 = g_scratch + L"\\gen out four \u00e9";
	const Gen g = RunGen(g_synthRoot, g_genOut4, 0, -1, 4);
	if (g.rc != 0) printf("%s\n", g.log.c_str());
	CHECK(g.rc == 0);
	CHECK(!Exists(g_genOut4 + L".partial"));
	CHECK(Contains(g.log, "4x") && Contains(g.log, "TwCenMT24") && Contains(g.log, "total"));
	std::vector<std::wstring> a, b;
	ListTree(g_genOut, L"", a);
	ListTree(g_genOut4, L"", b);
	CHECK(a.size() == 34 && a == b);
	if (a != b) return;
	// files.txt lists every other file with its hash
	const std::string ft = ReadText(g_genOut4 + L"\\files.txt");
	size_t lines = 0;
	bool hashes = true;
	for (size_t p = 0; p < ft.size();)
	{
		const size_t e = ft.find('\n', p), t = ft.find('\t', p);
		if (e == std::string::npos || t == std::string::npos || t > e) break;
		const std::string rel = ft.substr(p, t - p);
		const std::string data = ReadText(g_genOut4 + L"\\" + std::wstring(rel.begin(), rel.end()));
		if (Sha256Hex((const uint8_t*)data.data(), data.size()) != ft.substr(t + 1, e - t - 1)) hashes = false;
		++lines, p = e + 1;
	}
	CHECK(lines == 33 && hashes);
	size_t dds = 0;
	bool sizes = true, headers = true, level1 = true, level2 = true, nonzero = true;
	for (size_t i = 0; i < a.size(); ++i)
	{
		const std::string two = ReadText(g_genOut + L"\\" + a[i]), four = ReadText(g_genOut4 + L"\\" + a[i]);
		if (a[i].size() < 4 || a[i].substr(a[i].size() - 4) != L".dds")
		{
			if (a[i] != L"files.txt") CHECK(two == four);  // the Civ5Pkg files
			continue;
		}
		++dds;
		const Bytes h2(two.begin(), two.begin() + std::min<size_t>(two.size(), 128));
		if (h2.size() < 128) { sizes = false; continue; }
		const size_t W = Get32(h2, 16), H = Get32(h2, 12), n2 = W * H, n1 = n2 / 4, n4 = n2 * 4;
		if (two.size() != 128 + n2 + n1 || four.size() != 128 + n4 + n2 + n1) { sizes = false; continue; }
		const Bytes h4(four.begin(), four.begin() + 128);
		for (size_t k = 0; k < 128; ++k)
			if (!((k >= 12 && k < 20) || (k >= 28 && k < 32)) && h4[k] != h2[k]) headers = false;
		if (Get32(h4, 12) != 2 * H || Get32(h4, 16) != 2 * W || Get32(h4, 28) != 3 || Get32(h2, 28) != 2) headers = false;
		if (four.compare(128 + n4, n2, two, 128, n2) != 0) level1 = false;
		if (four.compare(128 + n4 + n2, n1, two, 128 + n2, n1) != 0) level2 = false;
		if (four.find_first_not_of('\0', 128) >= 128 + n4) nonzero = false;
	}
	CHECK(dds == 30 && sizes && headers && level1 && level2 && nonzero);
	// level 0 is a plausible 4x: shrunk to 2x it is close to level 1, for the Base and every effect layer of one font
	const wchar_t* srcs[] = {L"TwCenMT16Base.dds", L"TwCenMT16Stroke.dds", L"TwCenMT16Shadow.dds", L"TwCenMT16Soft.dds"};
	for (int s = 0; s < 4; ++s)
	{
		const std::string four = ReadText(g_genOut4 + L"\\VP64_HiDPI_Fonts\\Fonts\\" + srcs[s]);
		if (four.size() != 128 + 2048 * 2048 + 1024 * 1024 + 512 * 512)
		{
			CHECK(false);
			continue;
		}
		Image l0(2048, 2048), l1(1024, 1024);
		for (size_t k = 0; k < l0.px.size(); ++k) l0.px[k] = (float)(uint8_t)four[128 + k];
		for (size_t k = 0; k < l1.px.size(); ++k) l1.px[k] = (float)(uint8_t)four[128 + 2048 * 2048 + k];
		const double r = RmseVs(l0, l1);
		printf("  4x level of %ls shrunk to 2x vs its 2x level: rmse %.2f\n", srcs[s], r);
		CHECK(r < 12.0);
	}
	// the plain layer's 4x is the Base's 4x
	const std::string pl = ReadText(g_genOut4 + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16.dds");
	const std::string bs = ReadText(g_genOut4 + L"\\VP64_HiDPI_Fonts\\Fonts\\TwCenMT16Base.dds");
	CHECK(pl.size() == bs.size() && pl.size() > 128 && pl.compare(128, 2048 * 2048, bs, 128, 2048 * 2048) == 0);
}

// A 4x run fails where a 2x run fails, with the same exit code, and leaves nothing.
void TestGeneratorScale4FailsAlike()
{
	SynthInstall si = FreshInstall(L"badfit4");
	std::map<std::string, Bytes> r;
	r["twcenmt14base.dds"] = FlatDds(512, 512, 255);
	CHECK(ReplaceInPack(si, r));
	const std::wstring out = g_scratch + L"\\gen four fail out";
	const Gen g = RunGen(si.root, out, 0, -1, 4);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT14") && Contains(g.log, "median"));
	CheckNothingWritten(out);
	SynthOptions o;
	o.missingFont = 18;
	SynthInstall s2 = FreshInstall(L"nofont4", o);
	const Gen g2 = RunGen(s2.root, out, 0, -1, 4);
	CHECK(g2.rc == 3 && Contains(g2.log, "TwCenMT18"));
	CheckNothingWritten(out);
	const Gen g3 = RunGen(g_synthRoot, g_genOut4, 0, -1, 4);  // an existing output
	CHECK(g3.rc == 5 && !Exists(g_genOut4 + L".partial"));
	const int fails[] = {0, 4};
	for (int k = 0; k < 2; ++k)
	{
		const std::wstring so = g_scratch + L"\\gen four seam " + std::to_wstring(fails[k]);
		const Gen s = RunGen(g_synthRoot, so, 0, fails[k], 4);
		CHECK(s.rc == 5 && Contains(s.log, "error:"));
		CheckNothingWritten(so);
	}
}

void TestGeneratorRefusesMissingPack()
{
	SynthInstall si = FreshInstall(L"nopack");
	DeleteFileW(si.fpkPath.c_str());
	const std::wstring out = g_scratch + L"\\gen nopack out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 3 && Contains(g.log, "error:") && Contains(g.log, "UITextures.fpk"));
	CheckNothingWritten(out);
	// a game folder that does not exist
	const Gen h = RunGen(g_scratch + L"\\no such game", out, 1);
	CHECK(h.rc == 3);
	CheckNothingWritten(out);
}
void TestGeneratorRefusesMissingFont()
{
	SynthOptions o;
	o.missingFont = 20;
	SynthInstall si = FreshInstall(L"nofont", o);
	const std::wstring out = g_scratch + L"\\gen nofont out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 3 && Contains(g.log, "TwCenMT20"));
	CheckNothingWritten(out);
	// a texture the .ggxml names that the pack does not hold
	SynthInstall s2 = FreshInstall(L"notex");
	Pack p;
	std::string err;
	CHECK(ReadFpk(s2.fpkPath, p, err));
	std::vector<std::pair<std::string, Bytes> > es;
	for (Pack::const_iterator i = p.begin(); i != p.end(); ++i)
		if (i->first != "twcenmt18shadow.dds") es.push_back(*i);
	CHECK(WriteSynthPack(s2.fpkPath, es));
	const Gen g2 = RunGen(s2.root, out, 1);
	CHECK(g2.rc == 3 && Contains(g2.log, "TwCenMT18Shadow"));
	CheckNothingWritten(out);
}
// --log: the whole log goes to the file, on failure too, outside <out>; a log that cannot be written does not change the exit code.
void TestGeneratorWritesLogFile()
{
	SynthOptions o;
	o.missingFont = 20;
	SynthInstall si = FreshInstall(L"logfail", o);
	const std::wstring out = g_scratch + L"\\gen logfail out";
	const std::wstring lf = g_scratch + L"\\gen logfail log \u00e9.txt";
	DeleteFileW(lf.c_str());
	GenArgs a;
	a.game = si.root, a.out = out, a.threads = 1, a.logFile = lf;
	std::string log;
	CHECK(RunGenerator(a, log) == 3);
	const std::string t = ReadText(lf);
	CHECK(t == log && Contains(t, "error:") && Contains(t, "TwCenMT20"));
	CheckNothingWritten(out);
	// an unwritable log place changes nothing else
	a.logFile = g_scratch + L"\\no such folder\\log.txt";
	CHECK(RunGenerator(a, log) == 3 && Contains(log, "TwCenMT20"));
	// a run that works writes its stages
	SynthInstall s2 = FreshInstall(L"logok");
	const std::wstring out2 = g_scratch + L"\\gen logok out";
	a.game = s2.root, a.out = out2, a.logFile = g_scratch + L"\\gen logok log.txt";
	CHECK(RunGenerator(a, log) == 0);
	CHECK(ReadText(a.logFile) == log && Contains(log, "wrote "));
}
void TestGeneratorRefusesUnreadableInputs()
{
	SynthInstall si = FreshInstall(L"badpack");
	const std::wstring out = g_scratch + L"\\gen badpack out";
	CHECK(WriteText(si.fpkPath, "this is not a pack"));
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 4 && Contains(g.log, "UITextures.fpk"));
	CheckNothingWritten(out);
	SynthInstall s2 = FreshInstall(L"badxml");
	const std::string x = ReadText(s2.fonts[2].ggxmlPath);  // TwCenMT18
	CHECK(WriteText(s2.fonts[2].ggxmlPath, x.substr(0, x.size() / 2)));
	const Gen g2 = RunGen(s2.root, out, 1);
	CHECK(g2.rc == 4 && Contains(g2.log, "TwCenMT18"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesFontWhoseTextureSizeDiffers()
{
	SynthOptions o;
	o.breakTexSize = true;
	SynthInstall si = FreshInstall(L"texsize", o);
	const std::wstring out = g_scratch + L"\\gen texsize out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT24"));
	CheckNothingWritten(out);
	// one layer of one font with another size than its siblings (the effect fit would compare images of unequal size)
	SynthInstall s2 = FreshInstall(L"layersize");
	std::map<std::string, Bytes> r;
	r["twcenmt16stroke.dds"] = FlatDds(256, 256, 0);
	CHECK(ReplaceInPack(s2, r));
	const Gen g2 = RunGen(s2.root, out, 1);
	CHECK(g2.rc == 4 && Contains(g2.log, "TwCenMT16"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesGlyphOutsideTexture()
{
	SynthOptions o;
	o.glyphOutside = true;
	SynthInstall si = FreshInstall(L"outside", o);
	const std::wstring out = g_scratch + L"\\gen outside out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT24") && Contains(g.log, "outside"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesBadFit()
{
	// the 14 pt Base replaced by a flat field: its glyphs are not the 24 pt glyphs' shape at all
	SynthInstall si = FreshInstall(L"badfit");
	std::map<std::string, Bytes> r;
	r["twcenmt14base.dds"] = FlatDds(512, 512, 255);
	CHECK(ReplaceInPack(si, r));
	const std::wstring out = g_scratch + L"\\gen badfit out";
	const Gen g = RunGen(si.root, out, 0);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT14") && Contains(g.log, "median"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesBlankBase()
{
	SynthInstall si = FreshInstall(L"blank");
	std::map<std::string, Bytes> r;
	r["twcenmt16base.dds"] = FlatDds(512, 512, 0);
	CHECK(ReplaceInPack(si, r));
	const std::wstring out = g_scratch + L"\\gen blank out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT16") && Contains(g.log, "blank"));
	CheckNothingWritten(out);
	// the 24 pt source blank
	SynthInstall s2 = FreshInstall(L"blank24");
	std::map<std::string, Bytes> r2;
	r2["twcenmt24base.dds"] = FlatDds(512, 512, 0);
	CHECK(ReplaceInPack(s2, r2));
	const Gen g2 = RunGen(s2.root, out, 1);
	CHECK(g2.rc == 4 && Contains(g2.log, "TwCenMT24"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesFontWithNoScorableGlyph()
{
	SynthInstall si = FreshInstall(L"noscore");
	std::string x = ReadText(si.fonts[1].ggxmlPath);  // TwCenMT16: every glyph 2 px wide
	size_t n = 0;
	for (size_t p = x.find("<glyph "); p != std::string::npos; p = x.find("<glyph ", p + 1))
	{
		const size_t w = x.find(" width=\"", p), e = x.find('"', w + 8);
		if (w == std::string::npos || e == std::string::npos) break;
		x.replace(w + 8, e - (w + 8), "2"), ++n;
	}
	CHECK(n > 50 && WriteText(si.fonts[1].ggxmlPath, x));
	const std::wstring out = g_scratch + L"\\gen noscore out";
	const Gen g = RunGen(si.root, out, 1);
	CHECK(g.rc == 4 && Contains(g.log, "TwCenMT16") && Contains(g.log, "no glyph"));
	CheckNothingWritten(out);
}
void TestGeneratorRefusesExistingOut()
{
	const std::wstring out = g_scratch + L"\\gen existing out";
	CHECK(MakeDirs(out));
	CHECK(WriteText(out + L"\\keep.txt", "mine"));
	const Gen g = RunGen(g_synthRoot, out, 1);
	CHECK(g.rc == 5 && ReadText(out + L"\\keep.txt") == "mine" && !Exists(out + L".partial"));
	std::vector<std::wstring> f;
	ListTree(out, L"", f);
	CHECK(f.size() == 1);
	// an existing out that is a file
	const std::wstring of = g_scratch + L"\\gen existing file";
	CHECK(WriteText(of, "x"));
	CHECK(RunGen(g_synthRoot, of, 1).rc == 5 && ReadText(of) == "x");
	// a leftover .partial of an earlier run is not touched either
	const std::wstring out2 = g_scratch + L"\\gen leftover out";
	CHECK(MakeDirs(out2 + L".partial") && WriteText(out2 + L".partial\\old.txt", "old"));
	const Gen g2 = RunGen(g_synthRoot, out2, 1);
	CHECK(g2.rc == 5 && !Exists(out2) && ReadText(out2 + L".partial\\old.txt") == "old");
}
void TestGeneratorLeavesNothingOnOutputError()
{
	// (a) the parent of --out is a regular file: nothing can be created
	const std::wstring parent = g_scratch + L"\\gen parent is file";
	CHECK(WriteText(parent, "x"));
	const std::wstring out = parent + L"\\sub";
	const Gen g = RunGen(g_synthRoot, out, 1);
	CHECK(g.rc == 5 && ReadText(parent) == "x" && !Exists(out) && !Exists(out + L".partial"));
	// the parent does not exist
	const std::wstring out2 = g_scratch + L"\\gen no parent\\sub";
	CHECK(RunGen(g_synthRoot, out2, 1).rc == 5 && !Exists(out2) && !Exists(out2 + L".partial") && !Exists(g_scratch + L"\\gen no parent"));
	// (b) the test seam: the Nth write fails after the earlier ones succeeded; the .partial folder is removed again
	const int fails[] = {0, 3};
	for (int k = 0; k < 2; ++k)
	{
		const std::wstring o = g_scratch + L"\\gen seam out " + std::to_wstring(fails[k]);
		const Gen s = RunGen(g_synthRoot, o, 0, fails[k]);
		CHECK(s.rc == 5 && Contains(s.log, "error:"));
		CheckNothingWritten(o);
	}
}

// The final rename of <out>.partial: an antivirus scan of a file just written holds it for a moment, and Windows refuses
// to rename a folder while a file in it is open without FILE_SHARE_DELETE. RenameWithRetry tries again, logging each try.
void TestRenameRetriesWhileAFileIsHeld()
{
	const std::wstring root = g_scratch + L"\\rename";
	CHECK(MakeDirs(root + L"\\held"));
	const std::wstring inner = root + L"\\held\\a.dds";
	CHECK(WriteFile(inner, Bytes(64, 7)));
	std::string log;
	DWORD err = 0;
	// free: one try, nothing logged
	CHECK(RenameWithRetry(root + L"\\held", root + L"\\free", log, err, 5, 10));
	CHECK(Exists(root + L"\\free\\a.dds") && log.empty());
	CHECK(MoveFileExW((root + L"\\free").c_str(), (root + L"\\held").c_str(), 0) != 0);
	// held for about 300 ms (as a scan does), then let go: the rename lands after a few retries, each logged. With the
	// defaults: VP64's one rename retry (common/include/vp64_rename_retry.h), as the generator's final rename and the
	// installer use it
	HANDLE h = CreateFileW(inner.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	CHECK(h != INVALID_HANDLE_VALUE);
	CHECK(!MoveFileExW((root + L"\\held").c_str(), (root + L"\\out").c_str(), 0));   // the hold really blocks it
	std::thread release([h] { Sleep(300); CloseHandle(h); });
	log.clear();
	const bool ok = RenameWithRetry(root + L"\\held", root + L"\\out", log, err);
	release.join();
	CHECK(ok);
	CHECK(Exists(root + L"\\out\\a.dds") && !Exists(root + L"\\held"));
	const std::string first = "retry 1 of " + std::to_string(VP64_RENAME_RETRIES) + " in " + std::to_string(VP64_RENAME_WAIT_MS) + " ms";
	CHECK(Contains(log, first.c_str()) && Contains(log, "cannot rename yet"));
	// held for longer than all the tries: false, the folder where it was, the last error given, every try logged
	h = CreateFileW((root + L"\\out\\a.dds").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	CHECK(h != INVALID_HANDLE_VALUE);
	log.clear();
	err = 0;
	CHECK(!RenameWithRetry(root + L"\\out", root + L"\\never", log, err, 3, 10));
	CloseHandle(h);
	CHECK(err != 0 && Exists(root + L"\\out\\a.dds") && !Exists(root + L"\\never"));
	CHECK(Contains(log, "retry 3 of 3") && !Contains(log, "retry 4"));
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
	if (argc == 3 && wcscmp(argv[1], L"--make-synth") == 0)
	{
		const SynthInstall si = MakeSynthInstall(argv[2]);
		if (!si.ok) printf("make-synth failed: %s\n", si.err.c_str());
		return si.ok ? 0 : 1;
	}
	if (argc != 2)
	{
		printf("usage: test_fonts <scratch folder> | test_fonts --make-synth <folder>\n");
		return 2;
	}
	g_scratch = argv[1];
	if (!MakeDirs(g_scratch)) return 2;
	printf("vp64fonts tests (%d-bit)\n", (int)(sizeof(void*) * 8));
	TestFpkReadsSyntheticPack();
	TestFpkRejectsBadMagic();
	TestFpkRejectsTruncatedIndex();
	TestBlockTag();
	TestLoadTextureUntagged();
	TestLoadTextureTaggedRebuildsTiles();
	TestLoadTextureTaggedMissingIndexFails();
	TestLoadTextureTaggedBoundsOutputSize();
	TestWriteA8TwoLevelsHeaderAndLevels();
	TestWriteA8TwoLevelsRoundsHalfToEven();
	TestWriteA8LevelsThreeLevels();
	TestZoomCubicMatchesReference();
	TestZoomCubicConstantStaysConstant();
	TestGaussianSum();
	TestGaussianMatchesReference();
	TestDistanceExactAgainstBruteForce();
	TestDistanceNoInk();
	TestBilinearAtCentresAndHalves();
	TestBoxDownAverages();
	TestShiftByWholePixelIsExact();
	TestGaussianReflectMatchesReference();
	TestShiftMatchesScipyEdges();
	TestSynthInstallBuilds();
	TestGgxmlParsesSyntheticFont();
	TestGgxmlEntitiesAndAttributeOrder();
	TestGgxmlRealSkeleton();
	TestGgxmlMissingTexturesSizeFails();
	TestGgxmlTruncatedFails();
	TestSynthInstallRoundTrips();
	TestSynthOptions();
	TestOverFormula();
	TestShadowExactOnSynthetic();
	TestSoftFormula();
	TestStrokeGrowsByR();
	TestStrokeTiledMatchesStroke();
	TestOutlineRectangleEdgesLand();
	TestOutlineSelfAt24IsCloseToSource();
	TestBandPutsHangingNineOnBaseline();
	TestBandLeavesLowercaseAndQ();
	TestBandHeightOnWholePixel();
	TestOutlineCellAtK();
	TestOutlineConcurrentCellsMatch();
	TestFitEffectsRecoversSyntheticParameters();
	TestFitEffectsNegative();
	TestOutlinesShareOneSource();
	TestRenderBasePlacesCells(2);
	TestRenderBasePlacesCells(4);
	TestInkOffsetMeasures();
	TestDesignOffsetsAverageSizes();
	TestPlaceByDesign();
	TestFitRecoversKnownScaleAndShift();
	TestFitWrongParamsScoreWorse();
	TestFitSharesOneBaseline();
	TestFitThreadsOneEqualsMany();
	TestParallelRunCarriesWorkerException();
	TestSha256KnownAnswers();
	TestCliUsage();
	TestGeneratorWritesPackage();
	TestGeneratorScale2MatchesReference();
	TestGeneratorPlacesGlyphsByDesign();
	TestGeneratorThreadsOneEqualsMany();
	TestGeneratorScale4();
	TestGeneratorScale4FailsAlike();
	TestGeneratorRefusesMissingPack();
	TestGeneratorRefusesMissingFont();
	TestGeneratorWritesLogFile();
	TestGeneratorRefusesUnreadableInputs();
	TestGeneratorRefusesFontWhoseTextureSizeDiffers();
	TestGeneratorRefusesGlyphOutsideTexture();
	TestGeneratorRefusesBadFit();
	TestGeneratorRefusesBlankBase();
	TestGeneratorRefusesFontWithNoScorableGlyph();
	TestGeneratorRefusesExistingOut();
	TestGeneratorLeavesNothingOnOutputError();
	TestRenameRetriesWhileAFileIsHeld();
	printf("%d checks passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
