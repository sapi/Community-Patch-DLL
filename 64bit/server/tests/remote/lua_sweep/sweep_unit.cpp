// sweep_unit.cpp - the unit of server/src/remote/srv_lua_sweep.cpp (ticket 5242). Driven by test_lua_sweep.py.
// One case per run (argv[1]); prints RESULT lines; exit 0 unless a case's own check failed (exit 1) or the case is
// unknown (exit 2). Stand-in for Plot.CalculateYield: a C function (self, y, display) that reads a field of self, counts
// its calls and records their order.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "remote/srv_lua_sweep.h"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace
{
int g_calls = 0;
std::vector<int> g_order;

// (self, y, display): self.base * 100 + y * 2 + (display and 1 or 0); y == 3 raises; y == 5 returns nothing; y == 6
// returns two values (the second a string).
int YieldStandIn(lua_State* L)
{
	++g_calls;
	luaL_checktype(L, 1, LUA_TTABLE);
	const int y = (int)luaL_checknumber(L, 2);
	g_order.push_back(y);
	const int display = lua_toboolean(L, 3);
	if(y == 3)
		return luaL_error(L, "stand-in refuses yield %d", y);
	if(y == 5)
		return 0;
	lua_getfield(L, 1, "base");
	const int base = (int)lua_tonumber(L, -1);
	lua_pop(L, 1);
	lua_pushnumber(L, base * 100 + y * 2 + (display ? 1 : 0));
	if(y == 6)
	{
		lua_pushstring(L, "six");
		return 2;
	}
	return 1;
}

int PCall(lua_State* L, int nargs, int nres) { return lua_pcall(L, nargs, nres, 0); }

// One outcome as text: "ok:<v1>,<v2>" or "err:<message>".
std::string Outcome(lua_State* L, int base, int rc)
{
	if(rc != 0)
		return std::string("err:") + (lua_tostring(L, -1) ? lua_tostring(L, -1) : "?");
	std::string s = "ok:";
	for(int i = base + 1; i <= lua_gettop(L); ++i)
	{
		if(i > base + 1)
			s += ",";
		if(lua_type(L, i) == LUA_TNUMBER)
		{
			char b[32];
			sprintf_s(b, "%g", lua_tonumber(L, i));
			s += b;
		}
		else if(lua_type(L, i) == LUA_TSTRING)
			s += lua_tostring(L, i);
		else
			s += lua_typename(L, lua_type(L, i));
	}
	return s;
}

struct Collect : SrvLuaSweep::Sink
{
	std::vector<std::string> out;
	std::vector<uint32_t> index;
	std::vector<int> tops;
	void Reply(uint32_t i, lua_State* L, int base, int rc)
	{
		index.push_back(i);
		tops.push_back(base);
		out.push_back(Outcome(L, base, rc));
	}
};

// The stack: [1] marker string, [2] the function, [3] self {base = 7}, [4] y (a placeholder), [5] display (true).
lua_State* Setup()
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_pushstring(L, "marker");
	lua_pushcfunction(L, YieldStandIn);
	lua_newtable(L);
	lua_pushnumber(L, 7);
	lua_setfield(L, -2, "base");
	lua_pushnumber(L, 99);
	lua_pushboolean(L, 1);
	g_calls = 0;
	g_order.clear();
	return L;
}

int Fail(const char* what)
{
	printf("FAIL %s\n", what);
	return 1;
}

int CaseCheck()
{
	const double ok[3] = {0, 1, 16};
	const double frac[1] = {1.5};
	const double neg[1] = {-1};
	const double big[1] = {64};
	double many[65];
	for(int i = 0; i < 65; ++i)
		many[i] = i % 64;
	printf("RESULT ok %s\n", SrvLuaSweep::Check(3, 1, 3, ok) ? "refused" : "accepted");
	printf("RESULT k-out %s\n", SrvLuaSweep::Check(3, 3, 3, ok) ? "refused" : "accepted");
	printf("RESULT m-zero %s\n", SrvLuaSweep::Check(3, 1, 0, ok) ? "refused" : "accepted");
	printf("RESULT m-max %s\n", SrvLuaSweep::Check(3, 1, 64, many) ? "refused" : "accepted");
	printf("RESULT m-over %s\n", SrvLuaSweep::Check(3, 1, 65, many) ? "refused" : "accepted");
	printf("RESULT fraction %s\n", SrvLuaSweep::Check(3, 1, 1, frac) ? "refused" : "accepted");
	printf("RESULT negative %s\n", SrvLuaSweep::Check(3, 1, 1, neg) ? "refused" : "accepted");
	printf("RESULT too-big %s\n", SrvLuaSweep::Check(3, 1, 1, big) ? "refused" : "accepted");
	printf("RESULT no-args %s\n", SrvLuaSweep::Check(0, 0, 1, ok) ? "refused" : "accepted");
	return 0;
}

// The 17 yields of a plot: every reply as the single call gives it, in the order of the values, the stack unchanged.
int CaseBasic()
{
	lua_State* L = Setup();
	double v[17];
	for(int i = 0; i < 17; ++i)
		v[i] = i;
	Collect c;
	const int top0 = lua_gettop(L);
	const bool ran = SrvLuaSweep::Run(L, 2, 3, 3, 1, v, 17, PCall, c);
	printf("RESULT ran %d\n", ran ? 1 : 0);
	printf("RESULT calls %d\n", g_calls);
	printf("RESULT replies %u\n", (unsigned)c.out.size());
	printf("RESULT top %d %d\n", top0, lua_gettop(L));
	printf("RESULT marker %s\n", lua_tostring(L, 1) ? lua_tostring(L, 1) : "?");
	printf("RESULT placeholder %g\n", lua_tonumber(L, 4));
	std::string order;
	for(size_t i = 0; i < g_order.size(); ++i)
	{
		char b[16];
		sprintf_s(b, "%s%d", i ? "," : "", g_order[i]);
		order += b;
	}
	printf("RESULT order %s\n", order.c_str());
	bool bases = true, idx = true;
	for(size_t i = 0; i < c.out.size(); ++i)
	{
		printf("RESULT reply %u %s\n", (unsigned)i, c.out[i].c_str());
		bases = bases && c.tops[i] == top0;
		idx = idx && c.index[i] == (uint32_t)i;
	}
	printf("RESULT bases %d\n", bases ? 1 : 0);
	printf("RESULT indexes %d\n", idx ? 1 : 0);
	// The same values one call at a time, as kRt_LuaCall runs them: each must equal the sweep's reply.
	int same = 0;
	for(int i = 0; i < 17; ++i)
	{
		const int base = lua_gettop(L);
		lua_pushvalue(L, 2);
		lua_pushvalue(L, 3);
		lua_pushnumber(L, i);
		lua_pushvalue(L, 5);
		const int rc = PCall(L, 3, LUA_MULTRET);
		same += Outcome(L, base, rc) == c.out[i] ? 1 : 0;
		lua_settop(L, base);
	}
	printf("RESULT same-as-single %d\n", same);
	lua_close(L);
	return 0;
}

// Sweeping the first argument (k = 0) of a function of numbers: math.max(y, 3) for y = 0..5.
int CaseFirst()
{
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	lua_getglobal(L, "math");
	lua_getfield(L, -1, "max");  // [1] math, [2] max
	lua_pushnumber(L, 0);        // [3] the swept one
	lua_pushnumber(L, 3);        // [4]
	const double v[6] = {0, 1, 2, 3, 4, 5};
	Collect c;
	const bool ran = SrvLuaSweep::Run(L, 2, 3, 2, 0, v, 6, PCall, c);
	std::string all;
	for(size_t i = 0; i < c.out.size(); ++i)
		all += (i ? " " : "") + c.out[i];
	printf("RESULT ran %d\n", ran ? 1 : 0);
	printf("RESULT first %s\n", all.c_str());
	printf("RESULT top %d\n", lua_gettop(L));
	lua_close(L);
	return 0;
}

// A refused Run: relative indexes; nothing runs, the stack is as it was.
int CaseRefused()
{
	lua_State* L = Setup();
	const double v[2] = {0, 1};
	Collect c;
	const int top0 = lua_gettop(L);
	const bool ran = SrvLuaSweep::Run(L, -4, 3, 3, 1, v, 2, PCall, c);
	const bool ran2 = SrvLuaSweep::Run(L, 2, -3, 3, 1, v, 2, PCall, c);
	const bool ran3 = SrvLuaSweep::Run(L, 2, 3, 4, 1, v, 2, PCall, c);  // the arguments would pass the top
	printf("RESULT refused %d %d %d\n", ran ? 1 : 0, ran2 ? 1 : 0, ran3 ? 1 : 0);
	printf("RESULT calls %d replies %u top %d %d\n", g_calls, (unsigned)c.out.size(), top0, lua_gettop(L));
	lua_close(L);
	return 0;
}

// Many rounds: the stack never grows (a leak would show as a growing top or a Lua stack overflow).
int CaseRounds()
{
	lua_State* L = Setup();
	double v[64];
	for(int i = 0; i < 64; ++i)
		v[i] = i;
	int bad = 0;
	for(int r = 0; r < 2000; ++r)
	{
		Collect c;
		const int top0 = lua_gettop(L);
		if(!SrvLuaSweep::Run(L, 2, 3, 3, 1, v, 64, PCall, c) || lua_gettop(L) != top0 || c.out.size() != 64)
			++bad;
	}
	printf("RESULT rounds-bad %d calls %d\n", bad, g_calls);
	lua_close(L);
	return 0;
}
}  // namespace

int main(int argc, char** argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	const char* c = argc > 1 ? argv[1] : "";
	if(!strcmp(c, "check"))
		return CaseCheck();
	if(!strcmp(c, "basic"))
		return CaseBasic();
	if(!strcmp(c, "first"))
		return CaseFirst();
	if(!strcmp(c, "refused"))
		return CaseRefused();
	if(!strcmp(c, "rounds"))
		return CaseRounds();
	printf("unknown case '%s'\n", c);
	(void)Fail;
	return 2;
}
