// proxy_uiscale_lua.cpp - the VP64UIScale Lua table (plan-ui-scale-option.md section 5, stage 4). Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Set into every Lua state the proxy's RegisterScriptLibraries hook sees (proxy_lua.cpp, after the Exe table): the
// engine copies the DLL's globals from the registration state into each UI context when the context is made
// (research/03-dll-engine-boundary/proxy-design.md 24.2), so the in-game control's context sees it. Without VP64 (the
// stock DLL, or mode=off) there is no proxy and no table: the control hides itself.
//   VP64UIScale.GetChoices()  -> { {index=, percent=, fits=}, ... } for each offered size, smallest first (index 0, off,
//                                is not listed: it is always a choice); fits is false when the game window's client height
//                                (the composite's last report) is below 768 x the size
//   VP64UIScale.Get()         -> the size index in force (0 = off)
//   VP64UIScale.Set(index)    -> true [, note] or false, reason: proxy_uiscale.h Set (refuses a size not offered or
//                                not fitting; publishes it for the composite; saves UIScale = index for the next start;
//                                note says why it was not saved, or that it was not applied now (no shared section,
//                                Task 32), when it was not)
//   VP64UIScale.LoadScreenClosed() -> the count (Task 31): UIScaleWatch.lua calls it on Events.LoadScreenClose; the count
//                                is published for the composite, which holds a new game's layout at the full size until
//                                then (the load screen laid itself out at the full size)
// One proxy log line per Set. Toolchain: clang-cl -m32, VC9 headers, C++03.
#include "proxy_uiscale.h"
#include <stdio.h>
extern "C" {
#include "lua.h"
#include "lauxlib.h"
}

namespace ProxyUiScale
{
namespace
{
const Vp64Opt::Options* g_opts;
LineFn g_log;

int LuaGetChoices(lua_State* L)
{
	const uint32_t mask = OfferedMask(), h = ClientHeight();
	lua_newtable(L);
	int n = 0;
	for (int i = 1; i <= Vp64Opt::kUIScaleSizes; ++i)
	{
		if (!(mask & (1u << (i - 1)))) continue;
		lua_createtable(L, 0, 3);
		lua_pushinteger(L, i);
		lua_setfield(L, -2, "index");
		lua_pushinteger(L, Vp64Opt::UIScalePercent(i));
		lua_setfield(L, -2, "percent");
		lua_pushboolean(L, Fits(i, h) ? 1 : 0);
		lua_setfield(L, -2, "fits");
		lua_rawseti(L, -2, ++n);
	}
	return 1;
}

int LuaGet(lua_State* L)
{
	lua_pushinteger(L, Index());
	return 1;
}

int LuaSet(lua_State* L)
{
	if (!lua_isnumber(L, 1))
	{
		lua_pushboolean(L, 0);
		lua_pushstring(L, "the size index must be a number");
		return 2;
	}
	const lua_Number v = lua_tonumber(L, 1);
	const int index = (v >= 0 && v <= Vp64Opt::kUIScaleSizes && v == (lua_Number)(int)v) ? (int)v : -1;
	bool saved = false;
	char why[256] = "";
	const int r = g_opts ? Set(*g_opts, index, &saved, why, sizeof(why)) : kBadIndex;
	if (g_log)
	{
		char line[400];
		if (r == kOk)
			_snprintf_s(line, sizeof(line), _TRUNCATE, "ui scale: the game set UIScale %d (%d %%); %s", index,
			            Vp64Opt::UIScalePercent(index), why[0] ? why : "saved in the options file");
		else
			_snprintf_s(line, sizeof(line), _TRUNCATE, "ui scale: the game's UIScale %g refused: %s", (double)v, why);
		g_log(line);
	}
	if (r != kOk)
	{
		lua_pushboolean(L, 0);
		lua_pushstring(L, why);
		return 2;
	}
	lua_pushboolean(L, 1);
	if (!why[0]) return 1;   // changed now and saved
	lua_pushstring(L, why);
	return 2;
}
int LuaLoadScreenClosed(lua_State* L)
{
	const unsigned long n = g_opts ? LoadScreenClosed(*g_opts) : 0;
	if (g_log)
	{
		char line[200];
		_snprintf_s(line, sizeof(line), _TRUNCATE, "ui scale: the game closed a load screen (%lu since the start): the composite may "
		            "write the interface size now", n);
		g_log(line);
	}
	lua_pushinteger(L, (lua_Integer)n);
	return 1;
}
}  // namespace

void RegisterLua(lua_State* L, const Vp64Opt::Options& o, LineFn log)
{
	if (!L) return;
	g_opts = &o;
	g_log = log;
	static const luaL_Reg kFuncs[] = {
		{"GetChoices", LuaGetChoices},
		{"Get", LuaGet},
		{"Set", LuaSet},
		{"LoadScreenClosed", LuaLoadScreenClosed},
		{NULL, NULL},
	};
	lua_newtable(L);
	for (const luaL_Reg* f = kFuncs; f->name; ++f)
	{
		lua_pushcfunction(L, f->func);
		lua_setfield(L, -2, f->name);
	}
	lua_setfield(L, LUA_GLOBALSINDEX, "VP64UIScale");
	OnUpdate(o, log);   // the size in force known (and logged) before the first Update
}
}  // namespace ProxyUiScale
