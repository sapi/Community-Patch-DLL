// test_uiart.cpp - unit tests of vp64uiart (arguments, texture loading, the output contract, the hash shared with the compositor).
// Synthetic data only: nothing here is derived from the game. Built by uiart/CMakeLists.txt (x64 tree); run by ctest and under
// AddressSanitizer by uiart/test_asan.py.
//
//   test_uiart <scratch folder>      files are written only under it. Exit 0 when every check passes, 1 otherwise, 2 on usage.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "synth_install.h"
#include "../../shell/composite/ui_art_format.h"
#include "vp64_fonts.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <sstream>

using namespace Vp64UiArt;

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
	CHECK(!LoadUiTexture(MakeDxt5(8, 8), NULL, img, err) && err.find("DXT5") != std::string::npos);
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

void TestHashParity()
{
	const uint64_t kParityHash = 0xebbc7cf685f1e2f5ull;
	uint8_t vec[32];
	for (int i = 0; i < 32; ++i) vec[i] = (uint8_t)(i * 37 + 11);
	CHECK(UiArtFmt::HashRows(vec, 16, 3, 2) == kParityHash);
	vec[5] ^= 1;
	CHECK(UiArtFmt::HashRows(vec, 16, 3, 2) != kParityHash);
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
	CHECK(sorted && listed.size() == 2 && listed.count("ui-art/150/index.bin") == 1 && listed.count("ui-art/200/index.bin") == 1);
	const int pcts[2] = {150, 200};
	for (int k = 0; k < 2; ++k)
	{
		Bytes idx;
		CHECK(ReadAll(out + L"\\ui-art\\" + std::to_wstring(pcts[k]) + L"\\index.bin", idx));
		UiArtFmt::IndexHeader h;
		const UiArtFmt::IndexRecord* recs = NULL;
		const char* why = NULL;
		CHECK(UiArtFmt::ParseIndex(idx.data(), idx.size(), &h, &recs, &why) && h.count == 0 && (int)h.pct == pcts[k]);
		const std::string key = "ui-art/" + std::to_string(pcts[k]) + "/index.bin";
		CHECK(listed[key] == Vp64Fonts::Sha256Hex(idx.data(), idx.size()));
	}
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
	TestHashParity();
	TestOutputWriter();
	TestGeneratorWritesStores();
	TestGeneratorFailures();
	printf("%d checks passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
