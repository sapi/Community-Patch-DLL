// uiscale_lua_test.cpp - offline test of the VP64UIScale Lua table (proxy/src/proxy_uiscale_lua.cpp, plan-ui-scale-
// option.md stage 4) against stock Lua 5.1.4 built from source, driven by test_uiscale.py. No game, no EXE; the block is
// a local stand-in for the main section's and the options file is in the scratch folder. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   uiscale_lua_test.exe <scratch dir> [-v] [--expect-fail]
//
// Checks: no table before RegisterLua; the table's three functions; the boot line logged once; GetChoices lists only
// the offered sizes, smallest first, with fits following the composite's client height; Get; Set publishes, saves and
// logs, refuses a size not offered, too tall, not a number or not whole, and says when the save failed.
#include "proxy_uiscale.h"
#include "vp64_options.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
extern "C" {
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
}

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

// Runs chunk (which returns one string) and returns that string, or "ERROR: <message>".
static std::string Run(lua_State* L, const char* chunk)
{
	const int top = lua_gettop(L);
	std::string out;
	if (luaL_loadstring(L, chunk) != 0 || lua_pcall(L, 0, 1, 0) != 0)
		out = std::string("ERROR: ") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
	else
		out = lua_tostring(L, -1) ? lua_tostring(L, -1) : "(not a string)";
	lua_settop(L, top);
	return out;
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

// The choices as text: "index:percent:fits ..." .
static const char* kChoices =
	"local t = VP64UIScale.GetChoices() local s = {} "
	"for i, c in ipairs(t) do s[#s + 1] = c.index .. ':' .. c.percent .. ':' .. tostring(c.fits) end "
	"return #t .. ' ' .. table.concat(s, ' ')";

int main(int argc, char** argv)
{
	if (argc < 2)
	{
		printf("usage: uiscale_lua_test <scratch dir> [-v] [--expect-fail]\n");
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
	const std::wstring file = std::wstring(scratch) + L"\\VP64Options.ini";
	DeleteFileW(file.c_str());

	VPShellUiScale blk;
	memset(&blk, 0, sizeof(blk));
	ProxyUiScale::Test::Reset();
	ProxyUiScale::Test::UseBlock(&blk);
	ProxyUiScale::Test::UseFile(file.c_str());

	Vp64Opt::Options o;   // static lifetime in the product (ProxyOptions()); main's frame outlives every call here
	o.SetDefaults();
	o.value[Vp64Opt::kUIScale] = 3;
	o.fromFile[Vp64Opt::kUIScale] = 1;   // offered: 1.5x and 2x (the defaults)

	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	Check("no VP64UIScale before RegisterLua", Run(L, "return tostring(VP64UIScale)") == "nil");
	ProxyUiScale::RegisterLua(L, o, Line);
	std::string r = Run(L, "return type(VP64UIScale) .. ' ' .. type(VP64UIScale.GetChoices) .. ' ' .. "
	                       "type(VP64UIScale.Get) .. ' ' .. type(VP64UIScale.Set) .. ' ' .. type(VP64UIScale.LoadScreenClosed)");
	Check("RegisterLua: the table and its four functions", r == "table function function function function", r.c_str());
	Check("RegisterLua: the boot line logged, the block published (200 %)", g_lines.find("ui scale: UIScale: 2x in force") == 0 &&
	      blk.pct == 200 && blk.seqP == 2, g_lines.c_str());
	ProxyUiScale::RegisterLua(L, o, Line);   // a second state (the front end, then a game): no second boot line
	Check("RegisterLua again: no second boot line", g_lines.find('\n') == g_lines.size() - 1, g_lines.c_str());

	Check("Get: 3", Run(L, "return tostring(VP64UIScale.Get())") == "3");
	r = Run(L, kChoices);
	Check("GetChoices, height unknown: 1.5x and 2x, both fit", r == "2 2:150:true 3:200:true", r.c_str());
	blk.clientH = 1440;
	r = Run(L, kChoices);
	Check("GetChoices, 1440 rows: 2x does not fit", r == "2 2:150:true 3:200:false", r.c_str());
	blk.clientH = 2160;
	r = Run(L, kChoices);
	Check("GetChoices, 2160 rows: both fit", r == "2 2:150:true 3:200:true", r.c_str());

	g_lines.clear();
	r = Run(L, "local ok, why = VP64UIScale.Set(2) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(2): true, no note", r == "true nil", r.c_str());
	Check("Set(2): published 150 %, saved, logged", blk.pct == 150 && blk.index == 2 && blk.changes == 1 &&
	      ReadText(file).find("\r\nUIScale = 2\r\n") != std::string::npos &&
	      g_lines == "ui scale: the game set UIScale 2 (150 %); saved in the options file\n", g_lines.c_str());
	Check("Get after Set(2): 2", Run(L, "return tostring(VP64UIScale.Get())") == "2");

	r = Run(L, "local ok, why = VP64UIScale.Set(1) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(1), not offered: false and the reason", r.find("false ") == 0 && r.find("install") != std::string::npos &&
	      blk.pct == 150, r.c_str());
	blk.clientH = 1440;
	r = Run(L, "local ok, why = VP64UIScale.Set(3) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(3) in 1440 rows: false, too tall", r.find("false ") == 0 && r.find("768") != std::string::npos && blk.pct == 150,
	      r.c_str());
	r = Run(L, "local ok, why = VP64UIScale.Set('big') return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set('big'): false, not a number", r == "false the size index must be a number", r.c_str());
	r = Run(L, "local ok, why = VP64UIScale.Set(2.5) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(2.5): false, no such size", r == "false no such size", r.c_str());
	r = Run(L, "local ok, why = VP64UIScale.Set(9) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(9): false, no such size", r == "false no such size", r.c_str());
	Check("refusals logged", g_lines.find("ui scale: the game's UIScale 1 refused: ") != std::string::npos &&
	      g_lines.find("ui scale: the game's UIScale 2.5 refused: no such size") != std::string::npos, g_lines.c_str());

	r = Run(L, "local ok, why = VP64UIScale.Set(0) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(0): off, saved", r == "true nil" && blk.pct == 0 && ReadText(file).find("\r\nUIScale = 0\r\n") != std::string::npos,
	      r.c_str());

	const std::wstring bad = std::wstring(scratch) + L"\\no such folder\\VP64Options.ini";
	ProxyUiScale::Test::UseFile(bad.c_str());
	r = Run(L, "local ok, why = VP64UIScale.Set(2) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(2) with an unwritable file: true and a note", r.find("true ") == 0 &&
	      r.find("not saved for the next start") != std::string::npos && blk.pct == 150, r.c_str());

	// Task 31: the load screen closed (UIScaleWatch.lua on Events.LoadScreenClose)
	g_lines.clear();
	const uint32_t seq = blk.seqP;
	r = Run(L, "return tostring(VP64UIScale.LoadScreenClosed())");
	Check("LoadScreenClosed(): 1, published, logged", r == "1" && blk.loadScreenCloses == 1 && blk.seqP == seq + 2 &&
	      g_lines == "ui scale: the game closed a load screen (1 since the start): the composite may write the interface size now\n",
	      g_lines.c_str());
	r = Run(L, "return tostring(VP64UIScale.LoadScreenClosed())");
	Check("LoadScreenClosed() again: 2, the size untouched", r == "2" && blk.loadScreenCloses == 2 && blk.pct == 150, r.c_str());

	// Task 32: no shared section open (VPSHELL_SECTION unset): saved, but not applied now; true and a note that says so
	ProxyUiScale::Test::UseFile(file.c_str());
	ProxyUiScale::Test::UseBlock(NULL);
	SetEnvironmentVariableW(L"VPSHELL_SECTION", NULL);
	g_lines.clear();
	r = Run(L, "local ok, why = VP64UIScale.Set(3) return tostring(ok) .. ' ' .. tostring(why)");
	Check("Set(3) with no shared section: true and a note (saved, not applied now)", r.find("true saved for the next start, but "
	      "not applied now") == 0 && ReadText(file).find("\r\nUIScale = 3\r\n") != std::string::npos && blk.pct == 150, r.c_str());
	Check("Set(3) with no shared section: logged with the note", g_lines.find("ui scale: the game set UIScale 3 (200 %); saved for "
	      "the next start, but not applied now") == 0, g_lines.c_str());

	lua_close(L);
	if (g_expectFail) Check("the deliberate failure of --expect-fail (FAIL line)", false, "expected");
	printf("uiscale_lua_test: %d/%d checks passed\n", g_passed, g_checks);
	return g_passed == g_checks ? 0 : 1;
}
