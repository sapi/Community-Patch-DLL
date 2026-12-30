// uiscale_test.cpp - offline test of proxy/src/proxy_uiscale.cpp (plan-ui-scale-option.md stage 3), driven by
// test_uiscale.py. No game, no EXE; the main section is a named mapping this program makes. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   uiscale_test.exe <scratch dir> [-v] [--expect-fail]
//
// Checks: the size in force from the options (Init) and its log line; Fits at the 768-row bound; Choose's refusals and
// its counting; the seqlock writer (the composite's half left alone, an odd start repaired, the wrap past 0); the
// product: OnUpdate's first line and one write per change, Set's publish and its save into the options file (and a save
// that fails), the section opened by VPSHELL_SECTION, written once, and again under a new name.
#include "proxy_uiscale.h"
#include "vp64_options.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>

static int g_checks, g_passed;
static bool g_verbose, g_expectFail;
static std::string g_lines;

static void Check(const char* name, bool ok, const char* detail = "")
{
	++g_checks;
	if (ok) ++g_passed;
	if (!ok || g_verbose) printf("%s %s%s%s%s\n", ok ? "ok  " : "FAIL", name, detail[0] ? "  [" : "", detail, detail[0] ? "]" : "");
}

static void Line(const char* line)
{
	g_lines += line;
	g_lines += "\n";
}

static Vp64Opt::Options Opts(int scaling, int index, int m125, int m150, int m200, int m250, int m300)
{
	Vp64Opt::Options o;
	o.SetDefaults();
	o.value[Vp64Opt::kUIScaling] = scaling;
	o.value[Vp64Opt::kUIScale] = index;
	o.fromFile[Vp64Opt::kUIScale] = 1;
	o.value[Vp64Opt::kUIScale125] = m125;
	o.value[Vp64Opt::kUIScale150] = m150;
	o.value[Vp64Opt::kUIScale200] = m200;
	o.value[Vp64Opt::kUIScale250] = m250;
	o.value[Vp64Opt::kUIScale300] = m300;
	return o;
}

static std::string ReadText(const std::wstring& path)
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

static void TestCore()
{
	using namespace ProxyUiScale;
	char line[256];
	Core c;

	Vp64Opt::Options d;
	d.SetDefaults();
	Init(c, d, 42, line, sizeof(line));
	Check("defaults: off (UIScale 0), offered 1.5x and 2x (mask 0x6)", c.block.pct == 0 && c.block.index == 0 &&
	      c.block.offeredMask == 0x6 && c.block.version == VPSHELL_UISCALE_VERSION && c.block.proxyPid == 42, line);
	Check("defaults: the line says off", strstr(line, "UIScale: off") == line, line);

	Init(c, Opts(1, 3, 0, 1, 1, 0, 0), 1, line, sizeof(line));
	Check("UIScale 3: 200 %, index 3", c.block.pct == 200 && c.block.index == 3 && c.block.offeredMask == 0x6, line);
	Check("UIScale 3: the line says 2x in force", strstr(line, "UIScale: 2x in force") == line, line);

	Init(c, Opts(1, 4, 0, 1, 1, 0, 0), 1, line, sizeof(line));
	Check("UIScale 4 not offered: off", c.block.pct == 0 && c.block.index == 0 && strstr(line, "not an offered size"), line);

	Init(c, Opts(0, 3, 0, 1, 1, 0, 0), 1, line, sizeof(line));
	Check("UIScaling 0: off, nothing offered", c.block.pct == 0 && c.block.offeredMask == 0, line);

	Init(c, Opts(1, 5, 1, 1, 1, 1, 1), 1, line, sizeof(line));
	Check("every size offered: mask 0x1F, 300 %", c.block.offeredMask == 0x1F && c.block.pct == 300, line);

	Check("Fits: 1.5x not in 1080 rows (768 x 1.5 = 1152)", !Fits(2, 1080));
	Check("Fits: 1.25x in 1080 rows", Fits(1, 1080));
	Check("Fits: 2x in 1536 rows (the bound) and not in 1535", Fits(3, 1536) && !Fits(3, 1535));
	Check("Fits: 2.5x in 2160, 3x not", Fits(4, 2160) && !Fits(5, 2160));
	Check("Fits: an unknown height and off always fit", Fits(5, 0) && Fits(0, 1));

	Init(c, Opts(1, 3, 0, 1, 1, 0, 0), 1, line, sizeof(line));
	Check("Choose: -1 and 6 are no size", Choose(c, -1, 2160) == kBadIndex && Choose(c, 6, 2160) == kBadIndex);
	Check("Choose: 1.25x not offered", Choose(c, 1, 2160) == kNotOffered && c.block.pct == 200 && c.block.changes == 0);
	Check("Choose: 2x too tall for 1440 rows", Choose(c, 3, 1440) == kTooTall && c.block.changes == 0);
	Check("Choose: 1.5x in 1440 rows", Choose(c, 2, 1440) == kOk && c.block.pct == 150 && c.block.index == 2 && c.block.changes == 1);
	Check("Choose: off", Choose(c, 0, 1440) == kOk && c.block.pct == 0 && c.block.index == 0 && c.block.changes == 2);
	Check("ResultText names each result", strcmp(ResultText(kOk), "set") == 0 && strstr(ResultText(kTooTall), "768") &&
	      strstr(ResultText(kNotOffered), "install") && strcmp(ResultText(99), "?") == 0);

	VPShellUiScale dst;
	memset(&dst, 0, sizeof(dst));
	dst.clientW = 3840; dst.clientH = 2160; dst.appliedPct = 140; dst.compositePid = 7; dst.ticks = 9;
	Write(&dst, c.block);
	Check("Write: seqP 2, the proxy half copied", dst.seqP == 2 && dst.version == VPSHELL_UISCALE_VERSION && dst.changes == 2 &&
	      dst.offeredMask == 0x6 && dst.proxyPid == 1);
	Check("Write: the composite's half left alone", dst.clientW == 3840 && dst.clientH == 2160 && dst.appliedPct == 140 &&
	      dst.compositePid == 7 && dst.ticks == 9);
	dst.seqP = 5;
	Write(&dst, c.block);
	Check("Write: an odd start (a torn write) repaired: 5 -> 8", dst.seqP == 8);
	dst.seqP = 0xFFFFFFFEu;
	Write(&dst, c.block);
	Check("Write: past 0 the sequence is 2 (0 reads as never written)", dst.seqP == 2);

	// Task 31: the load screens closed, in the version 2 block (offset 28, the old reserved0)
	Check("version 2: the block carries loadScreenCloses at offset 28", VPSHELL_UISCALE_VERSION == 2 &&
	      offsetof(VPShellUiScale, loadScreenCloses) == 28);
	Init(c, Opts(1, 3, 0, 1, 1, 0, 0), 1, line, sizeof(line));
	Check("Init: no load screen closed", c.block.loadScreenCloses == 0);
	CountLoadScreenClose(c);
	CountLoadScreenClose(c);
	Check("CountLoadScreenClose: counts, the size and changes untouched", c.block.loadScreenCloses == 2 && c.block.pct == 200 &&
	      c.block.changes == 0);
	dst.seqP = 2;
	Write(&dst, c.block);
	Check("Write: the count published", dst.loadScreenCloses == 2 && dst.seqP == 4);
}

static void TestProduct(const std::wstring& scratch)
{
	using namespace ProxyUiScale;
	VPShellUiScale blk;
	memset(&blk, 0, sizeof(blk));
	const std::wstring file = scratch + L"\\VP64Options.ini";
	DeleteFileW(file.c_str());
	Test::Reset();
	Test::UseBlock(&blk);
	Test::UseFile(file.c_str());
	Vp64Opt::Options o = Opts(1, 3, 0, 1, 1, 0, 0);

	g_lines.clear();
	const long w0 = Test::Writes();
	OnUpdate(o, Line);
	Check("OnUpdate: one line", g_lines == "ui scale: UIScale: 2x in force (UIScale = 3 from the file; offered: 1.5x 2x) "
	      "(offered mask 0x6; published for the composite)\n", g_lines.c_str());
	Check("OnUpdate: the block written once, 200 %", Test::Writes() == w0 + 1 && blk.pct == 200 && blk.seqP == 2);
	OnUpdate(o, Line);
	OnUpdate(o, Line);
	Check("OnUpdate: nothing written again while nothing changed, no second line", Test::Writes() == w0 + 1 &&
	      g_lines.find('\n') == g_lines.size() - 1);
	Check("Index 3, mask 0x6", Index() == 3 && OfferedMask() == 0x6);
	blk.clientH = 2160;
	Check("ClientHeight: the composite's 2160", ClientHeight() == 2160);

	bool saved = false;
	char why[256];
	int r = Set(o, 2, &saved, why, sizeof(why));
	Check("Set 1.5x: set, saved, published", r == kOk && saved && why[0] == 0 && blk.pct == 150 && blk.index == 2 &&
	      blk.changes == 1 && Test::Writes() == w0 + 2, why);
	std::string text = ReadText(file);
	Check("Set 1.5x: the file was created with UIScale = 2", text.find("\r\nUIScale = 2\r\n") != std::string::npos);
	r = Set(o, 1, &saved, why, sizeof(why));
	Check("Set 1.25x: refused (not offered), nothing written", r == kNotOffered && !saved && strstr(why, "install") &&
	      blk.pct == 150 && Test::Writes() == w0 + 2, why);
	blk.clientH = 1440;
	r = Set(o, 3, &saved, why, sizeof(why));
	Check("Set 2x in 1440 rows: refused (too tall)", r == kTooTall && strstr(why, "768") && blk.pct == 150, why);
	r = Set(o, 0, &saved, why, sizeof(why));
	text = ReadText(file);
	Check("Set off: set, saved as UIScale = 0", r == kOk && saved && blk.pct == 0 && blk.changes == 2 &&
	      text.find("\r\nUIScale = 0\r\n") != std::string::npos && text.find("\r\nUIScale = 2\r\n") == std::string::npos, why);
	Check("Index 0 after Set off", Index() == 0);
	// the options file's UIScale changed in the running game (ProxyLive::SinkUIScale): applied as Set, nothing saved
	{
		const uint32_t h = blk.clientH, ch = blk.changes;
		const std::string before = ReadText(file);
		Check("Live: the size in force already: said, nothing changes", Live(o, 0, why, sizeof(why)) == kOk && strstr(why, "already") &&
		      blk.changes == ch, why);
		blk.clientH = 1440;
		Check("Live 1.5x: published at once", Live(o, 2, why, sizeof(why)) == kOk && blk.pct == 150 && blk.changes == ch + 1 &&
		      strstr(why, "150 %") && Index() == 2, why);
		Check("Live 2x in 1440 rows: refused, the size kept", Live(o, 3, why, sizeof(why)) == kTooTall && blk.pct == 150 && strstr(why, "768"), why);
		Check("Live 1.25x: refused (not offered)", Live(o, 1, why, sizeof(why)) == kNotOffered && blk.pct == 150 && strstr(why, "install"), why);
		Check("Live: off again, the options file untouched", Live(o, 0, why, sizeof(why)) == kOk && blk.pct == 0 && ReadText(file) == before, why);
		blk.clientH = h;
	}

	const std::wstring bad = scratch + L"\\no such folder\\VP64Options.ini";
	Test::UseFile(bad.c_str());
	r = Set(o, 2, &saved, why, sizeof(why));
	Check("Set with an unwritable file: set now, not saved, says so", r == kOk && !saved && blk.pct == 150 &&
	      strstr(why, "not saved for the next start"), why);

	// The main section by name.
	Test::Reset();
	Test::UseBlock(NULL);
	Test::UseFile(file.c_str());
	SetEnvironmentVariableW(L"VPSHELL_SECTION", NULL);
	const long w1 = Test::Writes();
	OnUpdate(o, NULL);
	Check("no VPSHELL_SECTION: nothing written", Test::Writes() == w1);
	// Task 32: Set with no shared section: saved, but not applied now, and it says so (no claim that the size changed)
	r = Set(o, 2, &saved, why, sizeof(why));
	text = ReadText(file);
	Check("Set with no VPSHELL_SECTION: kOk, saved, not applied now", r == kOk && saved && Test::Writes() == w1 &&
	      strstr(why, "saved for the next start, but not applied now") && text.find("\r\nUIScale = 2\r\n") != std::string::npos, why);
	Test::UseFile(bad.c_str());
	r = Set(o, 3, &saved, why, sizeof(why));
	Check("Set with no VPSHELL_SECTION and an unwritable file: both said", r == kOk && !saved && Test::Writes() == w1 &&
	      strstr(why, "not saved for the next start; not applied now"), why);
	Test::UseFile(file.c_str());
	wchar_t n1[64], n2[64];
	swprintf_s(n1, 64, L"Local\\VP64UiScaleTest1_%lu", GetCurrentProcessId());
	swprintf_s(n2, 64, L"Local\\VP64UiScaleTest2_%lu", GetCurrentProcessId());
	SetEnvironmentVariableW(L"VPSHELL_SECTION", n1);
	OnUpdate(o, NULL);
	Check("VPSHELL_SECTION names no mapping yet: nothing written", Test::Writes() == w1);
	r = Set(o, 3, &saved, why, sizeof(why));
	Check("Set while VPSHELL_SECTION names no mapping: saved, not applied now", r == kOk && saved && Test::Writes() == w1 &&
	      strstr(why, "not applied now"), why);
	// the block published once the section opens carries the last size chosen (3: 2x)
	HANDLE m1 = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, VPSHELL_SECTION_BYTES, n1);
	HANDLE m2 = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, VPSHELL_SECTION_BYTES, n2);
	char* v1 = m1 ? (char*)MapViewOfFile(m1, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
	char* v2 = m2 ? (char*)MapViewOfFile(m2, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
	if (!v1 || !v2)
	{
		Check("the two test sections made", false);
		return;
	}
	const VPShellUiScale* b1 = VPSHELL_UISCALE(v1);
	const VPShellUiScale* b2 = VPSHELL_UISCALE(v2);
	OnUpdate(o, NULL);
	Check("the section opened: the block written at offset 960", Test::Writes() == w1 + 1 && b1->seqP == 2 && b1->pct == 200 &&
	      b1->version == VPSHELL_UISCALE_VERSION && b1->proxyPid == GetCurrentProcessId());
	OnUpdate(o, NULL);
	Check("the section open: not written again", Test::Writes() == w1 + 1 && b1->seqP == 2);
	((VPShellUiScale*)b1)->clientH = 2160;
	Check("ClientHeight from the section", ClientHeight() == 2160);
	SetEnvironmentVariableW(L"VPSHELL_SECTION", n2);
	OnUpdate(o, NULL);
	Check("a new name (the proxy's second boot): the new section written", Test::Writes() == w1 + 2 && b2->seqP == 2 &&
	      b2->pct == 200 && b1->seqP == 2);
	Check("nothing written outside the block", ((const uint32_t*)v2)[VPSHELL_UISCALE_OFFSET / 4 - 1] == 0 &&
	      ((const uint32_t*)v2)[VPSHELL_UISCALE_OFFSET / 4 + 16] == 0);
	const long w2 = Test::Writes();
	Check("LoadScreenClosed: counted and published at once", LoadScreenClosed(o) == 1 && b2->loadScreenCloses == 1 &&
	      Test::Writes() == w2 + 1 && b2->seqP == 4 && b2->pct == 200);
	Check("LoadScreenClosed again: 2", LoadScreenClosed(o) == 2 && b2->loadScreenCloses == 2 && b2->seqP == 6);
	// Task 33: the unload (Shutdown) unmaps and closes the section: once the test lets go of its own references the
	// section is gone (a leaked handle or view would keep it), and a boot, unload, boot cycle leaves no handle behind
	Check("the section mapped before the unload", Test::SectionOpen());
	Shutdown();
	Check("Shutdown: the section no longer mapped", !Test::SectionOpen());
	UnmapViewOfFile(v1);
	UnmapViewOfFile(v2);
	CloseHandle(m1);
	CloseHandle(m2);
	HANDLE gone = OpenFileMappingW(FILE_MAP_READ, FALSE, n2);
	Check("Shutdown: the section gone once the test closed its own handle (no reference left in the proxy)", gone == NULL, "");
	if (gone) CloseHandle(gone);
	Shutdown();   // twice: nothing to do
	Check("Shutdown twice: nothing mapped", !Test::SectionOpen());
	DWORD h0 = 0, h1 = 0;
	GetProcessHandleCount(GetCurrentProcess(), &h0);
	for (int cycle = 0; cycle < 3; ++cycle)
	{
		wchar_t nc[64];
		swprintf_s(nc, 64, L"Local\\VP64UiScaleTestC%d_%lu", cycle, GetCurrentProcessId());
		HANDLE mc = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, VPSHELL_SECTION_BYTES, nc);
		SetEnvironmentVariableW(L"VPSHELL_SECTION", nc);
		Test::Reset();   // a new boot: the proxy's globals as after a load
		const long wc = Test::Writes();
		OnUpdate(o, NULL);
		Check("boot cycle: the new section written", Test::Writes() == wc + 1 && Test::SectionOpen());
		Shutdown();
		if (mc) CloseHandle(mc);
		HANDLE g2 = OpenFileMappingW(FILE_MAP_READ, FALSE, nc);
		Check("boot cycle: the section gone after the unload", g2 == NULL);
		if (g2) CloseHandle(g2);
	}
	GetProcessHandleCount(GetCurrentProcess(), &h1);
	char hc[64];
	_snprintf_s(hc, sizeof(hc), _TRUNCATE, "%lu handles before, %lu after", h0, h1);
	Check("boot, unload, boot: no handle left behind", h1 == h0, hc);
	SetEnvironmentVariableW(L"VPSHELL_SECTION", NULL);
}

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: uiscale_test <scratch dir> [-v] [--expect-fail]\n");
		return 2;
	}
	for (int i = 2; i < argc; ++i)
	{
		if (!strcmp(argv[i], "-v")) g_verbose = true;
		if (!strcmp(argv[i], "--expect-fail")) g_expectFail = true;
	}
	wchar_t scratch[MAX_PATH];
	MultiByteToWideChar(CP_ACP, 0, argv[1], -1, scratch, MAX_PATH);
	CreateDirectoryW(scratch, NULL);
	TestCore();
	TestProduct(scratch);
	if (g_expectFail) Check("the deliberate failure of --expect-fail (FAIL line)", false, "expected");
	printf("uiscale_test: %d/%d checks passed\n", g_passed, g_checks);
	return g_passed == g_checks ? 0 : 1;
}
