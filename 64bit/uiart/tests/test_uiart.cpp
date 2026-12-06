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
#include "c5r/gamefs/gamefiles.h"
#include "../../deps/sqlite/sqlite3.h"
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
	const char* want[] = {"modtex.dds",   "plain_a.dds",  "plain_b.dds", "shared_fe.dds", "synthatlas128.dds",
	                      "synthatlas64.dds", "synthicons.dds", "tagged16.dds", "tagged8.dds", "xp2tex.dds"};
	const std::vector<std::string> names = TodoNames(e);
	CHECK(names == std::vector<std::string>(want, want + sizeof want / sizeof want[0]));
	CHECK(ReasonOf(e, "fe_only.dds") == "front end only");
	CHECK(ReasonOf(e, "loading_x.dds") == "loading screen");
	CHECK(ReasonOf(e, "dom_test.dds") == "loading screen");
	CHECK(ReasonOf(e, "synthfont14.dds") == "font");
	CHECK(ReasonOf(e, "dxt1.dds") == "block-compressed");
	CHECK(ReasonOf(e, "a8.dds") == "8-bit");
	CHECK(ReasonOf(e, "onepx.dds") == "1x1");
	CHECK(ReasonOf(e, "r5g6b5.dds") == "format R5G6B5");
	CHECK(e.excluded.size() == 8);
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

void TestInactiveModDdsFound()
{
	SynthInstall si = MakeSynthInstall(g_scratch + L"\\inactive\\install");
	CHECK(si.ok);
	CHECK(MakeDirs(si.mods + L"\\Inactive Mod\\Art\\Deep") && WriteFileBytes(si.mods + L"\\Inactive Mod\\Art\\Deep\\Orphan.dds", PlainDds(4, 2, 41)));
	Disc d;
	OpenDisc(d, si);
	CHECK(d.ok && d.roots.size() == 2);
	AtlasTables t;
	ReadAtlasXml(d.fs, d.roots, t);
	const Enumeration e = Enumerate(d.fs, d.roots, t);
	const Candidate* o = FindTodo(e, "orphan.dds");
	CHECK(o && o->origin.find("Inactive Mod/Art/Deep/Orphan.dds") != std::string::npos && o->cells.empty());
	// without the mods folder it is not a candidate at all
	Disc bare;
	std::string err;
	CHECK(OpenDiscovery(bare.fs, si.root, std::vector<std::wstring>(), err));
	const Enumeration e2 = Enumerate(bare.fs, std::vector<std::wstring>(), t);
	CHECK(!FindTodo(e2, "orphan.dds") && !FindTodo(e2, "modtex.dds") && ReasonOf(e2, "synthfont14.dds") == "(not excluded)");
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
	CHECK(log.find("candidates: 19 seen, 11 to make, 8 excluded") != std::string::npos);
	a.db = base + L"\\no such.db";
	a.out = base + L"\\out xml";
	CHECK(RunGenerator(a, log) == kExitOk);
	CHECK(log.find("atlas tables: from XML (no database)") != std::string::npos);
	CHECK(log.find("candidates: 18 seen, 10 to make, 8 excluded") != std::string::npos);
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
	TestEnumerateSyntheticInstall();
	TestShadowedCandidatesBothGenerated();
	TestInactiveModDdsFound();
	TestAtlasDbAndFallback();
	TestCoverageFails();
	printf("%d checks passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
