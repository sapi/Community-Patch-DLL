// result_unit.cpp - the unit of server/src/remote/srv_lua_result.cpp (ticket 5469). Driven by test_lua_result.py.
// One case per run (argv[1]); prints RESULT lines; exit 0 unless a case's own check failed (exit 1) or the case is
// unknown (exit 2).
// The encoder here models the server's EncodeValue (srv_remote_lua.cpp) for the values a DLL list result holds: nil,
// booleans, numbers, strings, tables, and instance tables ({__instance = light userdata, __vptype = name} ->
// kLInstance). The rows are shaped as CvLuaPlayer::lGetTradeRoutesAvailable's (research/03-dll-engine-boundary/
// upstream-lua-fixes.md 22.1): 25 fields, 21 numbers, two city names of 8 characters, two City instances; about 875 B.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "remote/srv_lua_result.h"
extern "C" {
#include <lauxlib.h>
#include <lualib.h>
}
#include <stdio.h>
#include <string.h>
#include <string>

namespace
{
int g_fail = 0;
int g_checks = 0;

void Check(bool ok, const char* what)
{
	++g_checks;
	if(!ok)
	{
		++g_fail;
		printf("FAIL %s\n", what);
	}
}

struct TestEnc : SrvLuaResult::Encoder
{
	int unsupported = 0;
	std::string lastKind;
	void Value(lua_State* L, int idx, vpipc::Writer& w) { Enc(L, idx, w, 0); }
	void Unsupported(vpipc::Writer& w, const char* szKind)
	{
		++unsupported;
		lastKind = szKind;
		w.u32(vpw::kLUnsupported);
		w.str(szKind);
	}
	void Enc(lua_State* L, int idx, vpipc::Writer& w, int depth)
	{
		if(idx < 0)
			idx = lua_gettop(L) + idx + 1;
		switch(lua_type(L, idx))
		{
		case LUA_TNONE:
		case LUA_TNIL: w.u32(vpw::kLNil); return;
		case LUA_TBOOLEAN: w.u32(lua_toboolean(L, idx) ? vpw::kLTrue : vpw::kLFalse); return;
		case LUA_TNUMBER:
			w.u32(vpw::kLNumber);
			w.f64((double)lua_tonumber(L, idx));
			return;
		case LUA_TSTRING:
		{
			size_t n = 0;
			const char* s = lua_tolstring(L, idx, &n);
			w.u32(vpw::kLString);
			w.str(s, (uint32_t)n);
			return;
		}
		case LUA_TTABLE:
		{
			lua_pushstring(L, "__instance");
			lua_rawget(L, idx);
			if(lua_islightuserdata(L, -1))
			{
				const void* p = lua_touserdata(L, -1);
				lua_pop(L, 1);
				lua_getfield(L, idx, "__vptype");
				const char* name = lua_tostring(L, -1);
				w.u32(vpw::kLInstance);
				w.str(name ? name : "");
				w.u64((uint64_t)(uintptr_t)p);
				lua_pop(L, 1);
				return;
			}
			lua_pop(L, 1);
			if(depth >= (int)vpw::kLuaMaxDepth)
			{
				Unsupported(w, "table nested too deep");
				return;
			}
			uint32_t n = 0;
			lua_pushnil(L);
			while(lua_next(L, idx))
			{
				++n;
				lua_pop(L, 1);
			}
			w.u32(vpw::kLTable);
			w.u32(n);
			lua_pushnil(L);
			while(lua_next(L, idx))
			{
				const int top = lua_gettop(L);
				Enc(L, top - 1, w, depth + 1);
				Enc(L, top, w, depth + 1);
				lua_pop(L, 1);
			}
			return;
		}
		default: Unsupported(w, "value of another type"); return;
		}
	}
};

// Pushes one decoded value (the proxy's Dec for these tags). False on a malformed value.
bool Dec(lua_State* L, vpipc::Reader& r, int depth)
{
	const uint32_t tag = r.u32();
	if(!r.ok() || depth > 40)
		return false;
	lua_checkstack(L, 8);
	switch(tag)
	{
	case vpw::kLNil: lua_pushnil(L); return true;
	case vpw::kLFalse: lua_pushboolean(L, 0); return true;
	case vpw::kLTrue: lua_pushboolean(L, 1); return true;
	case vpw::kLNumber: lua_pushnumber(L, (lua_Number)r.f64()); return r.ok();
	case vpw::kLString:
	{
		uint32_t len = 0;
		const char* s = r.cstr(&len);
		if(!s)
			return false;
		lua_pushlstring(L, s, len);
		return r.ok();
	}
	case vpw::kLTable:
	{
		const uint32_t n = r.u32();
		if(!r.ok())
			return false;
		lua_createtable(L, 0, n < 256 ? (int)n : 256);
		for(uint32_t i = 0; i < n; ++i)
		{
			if(!Dec(L, r, depth + 1) || !Dec(L, r, depth + 1))
				return false;
			lua_rawset(L, -3);
		}
		return r.ok();
	}
	case vpw::kLInstance:
	{
		uint32_t len = 0;
		const char* s = r.cstr(&len);
		const uint64_t p = r.u64();
		if(!r.ok() || !s)
			return false;
		lua_createtable(L, 0, 2);
		lua_pushlightuserdata(L, (void*)(uintptr_t)p);
		lua_setfield(L, -2, "__instance");
		lua_pushlstring(L, s, len);
		lua_setfield(L, -2, "__vptype");
		return true;
	}
	case vpw::kLUnsupported:
	{
		const char* s = r.cstr();
		(void)s;
		lua_pushnil(L);	// as the proxy: nil on arrival
		return r.ok();
	}
	default: return false;
	}
}

// Deep equality of two values (tables by content).
bool Same(lua_State* L, int a, int b, int depth)
{
	if(a < 0)
		a = lua_gettop(L) + a + 1;
	if(b < 0)
		b = lua_gettop(L) + b + 1;
	if(lua_type(L, a) != lua_type(L, b))
		return false;
	if(lua_type(L, a) != LUA_TTABLE)
		return lua_rawequal(L, a, b) != 0;
	if(depth > 40)
		return false;
	lua_checkstack(L, 8);
	uint32_t na = 0, nb = 0;
	lua_pushnil(L);
	while(lua_next(L, b))
	{
		++nb;
		lua_pop(L, 1);
	}
	lua_pushnil(L);
	while(lua_next(L, a))
	{
		++na;
		lua_pushvalue(L, -2);
		lua_rawget(L, b);
		const bool same = Same(L, -2, -1, depth + 1);
		lua_pop(L, 2);
		if(!same)
		{
			lua_pop(L, 1);
			return false;
		}
	}
	return na == nb;
}

void PushCity(lua_State* L, int id)
{
	lua_createtable(L, 0, 2);
	lua_pushlightuserdata(L, (void*)(uintptr_t)(0x7FF600000000ull + (uint64_t)id * 0x1000u));
	lua_setfield(L, -2, "__instance");
	lua_pushstring(L, "City");
	lua_setfield(L, -2, "__vptype");
}

// A table of `rows` rows shaped as Player:GetTradeRoutesAvailable()'s.
void PushRoutes(lua_State* L, int rows)
{
	static const char* const kNum[] = {"FromID", "ToID", "FromPlayer", "ToPlayer", "Domain", "TradeConnectionType",
	                                   "TurnsLeft", "FromGPT", "ToGPT", "FromScience", "ToScience", "FromReligion",
	                                   "ToReligion", "FromPressure", "ToPressure", "FromFood", "ToFood",
	                                   "FromProduction", "ToProduction", "FromCulture", "ToCulture"};
	lua_createtable(L, rows, 0);
	for(int i = 0; i < rows; ++i)
	{
		lua_createtable(L, 0, 25);
		for(int k = 0; k < 21; ++k)
		{
			lua_pushnumber(L, (lua_Number)(i * 31 + k));
			lua_setfield(L, -2, kNum[k]);
		}
		char from[16], to[16];
		sprintf_s(from, "From%04d", i % 10000);
		sprintf_s(to, "To%06d", (i * 7) % 1000000);
		lua_pushstring(L, from);
		lua_setfield(L, -2, "FromCityName");
		lua_pushstring(L, to);
		lua_setfield(L, -2, "ToCityName");
		PushCity(L, i % 90);
		lua_setfield(L, -2, "FromCity");
		PushCity(L, (i * 7) % 400);
		lua_setfield(L, -2, "ToCity");
		lua_rawseti(L, -2, i + 1);
	}
}

struct Reply
{
	uint32_t status = 0xFFFFFFFFu;
	uint32_t n = 0;
	std::string msg;
	bool ok = false;
};

// Reads the reply body; for status 0 decodes the n values onto L (in order).
Reply ReadReply(lua_State* L, const vpipc::Writer& w)
{
	Reply rp;
	vpipc::Reader r(w.data(), w.size());
	rp.status = r.u32();
	if(rp.status == 0)
	{
		rp.n = r.u32();
		bool ok = r.ok();
		for(uint32_t i = 0; ok && i < rp.n; ++i)
			ok = Dec(L, r, 0);
		rp.ok = ok && r.ok() && r.remaining() == 0;
	}
	else if(rp.status == 1)
	{
		uint32_t len = 0;
		const char* s = r.cstr(&len);
		if(s)
			rp.msg.assign(s, len);
		rp.ok = s && r.ok() && r.remaining() == 0;
	}
	return rp;
}

// The routes case: a table of `rows` rows as the only result must arrive whole.
int CaseRoutes(lua_State* L, int rows)
{
	PushRoutes(L, rows);
	const int top = lua_gettop(L);
	TestEnc enc;
	vpipc::Writer w;
	w.reset(NULL, 0, true);
	SrvLuaResult::Refusal ref = {0, 0, false};
	const bool written = SrvLuaResult::Write(L, top, 1, w, enc, SrvLuaResult::ResultBound(),
	                                         "Player.GetTradeRoutesAvailable", &ref);
	Check(lua_gettop(L) == top, "the stack is as it was");
	printf("RESULT rows=%d bytes=%u bound=%u perrow=%.2f written=%d unsupported=%d\n", rows, w.size(),
	       SrvLuaResult::ResultBound(), (double)(w.size() - 8u) / rows, written ? 1 : 0, enc.unsupported);
	Check(written, "Write returned true (results)");
	Check(enc.unsupported == 0, "no value was refused");
	const Reply rp = ReadReply(L, w);
	Check(rp.ok && rp.status == 0 && rp.n == 1, "status 0, one result, the body read to its end");
	if(rp.ok && rp.status == 0 && rp.n == 1)
	{
		Check(lua_istable(L, -1), "the result arrived as a table (not nil)");
		Check(lua_istable(L, -1) && (int)lua_objlen(L, -1) == rows, "every row arrived");
		Check(Same(L, top, -1, 0), "the decoded table equals the original, field by field");
		lua_pop(L, 1);
	}
	lua_settop(L, top - 1);
	return 0;
}

// A result table over the bound: never a nil; the reply is a Lua error that names the function and the size.
int CaseOver(lua_State* L, uint32_t bound, const char* szCallee, const char* szWant)
{
	const int rows = (int)(bound / 800u) + 64;	// each row is over 860 B, so this is over the bound
	lua_pushnumber(L, 42);
	PushRoutes(L, rows);
	lua_pushstring(L, "after");
	const int top = lua_gettop(L);
	TestEnc enc;
	vpipc::Writer w;
	w.reset(NULL, 0, true);
	SrvLuaResult::Refusal ref = {0, 0, false};
	const bool written = SrvLuaResult::Write(L, top - 2, 3, w, enc, bound, szCallee, &ref);
	Check(lua_gettop(L) == top, "the stack is as it was");
	const Reply rp = ReadReply(L, w);
	printf("RESULT over rows=%d bound=%u written=%d status=%u refused_index=%d refused_bytes=%u msg=\"%s\"\n", rows,
	       bound, written ? 1 : 0, rp.status, ref.index, ref.bytes, rp.msg.c_str());
	Check(!written, "Write returned false (refused)");
	Check(rp.ok && rp.status == 1, "the reply is a Lua error (status 1), never a nil result");
	Check(ref.index == 2 && ref.bytes > bound && !ref.overflowed, "the refusal names the second result and its size");
	Check(rp.msg.find(szWant) != std::string::npos, "the message names the function");
	char sz[32];
	sprintf_s(sz, "%u", ref.bytes);
	Check(rp.msg.find(sz) != std::string::npos, "the message gives the result's size in bytes");
	sprintf_s(sz, "%u", bound);
	Check(rp.msg.find(sz) != std::string::npos, "the message gives the bound in bytes");
	lua_settop(L, top);
	return 0;
}

// Several results of every kind, under a small bound: all arrive, in order.
int CaseMixed(lua_State* L)
{
	const int base = lua_gettop(L);
	lua_pushnil(L);
	lua_pushboolean(L, 1);
	lua_pushnumber(L, 3.5);
	lua_pushstring(L, "text");
	PushRoutes(L, 3);
	PushCity(L, 7);
	lua_pushboolean(L, 0);
	const int n = lua_gettop(L) - base;
	TestEnc enc;
	vpipc::Writer w;
	w.reset(NULL, 0, true);
	SrvLuaResult::Refusal ref = {0, 0, false};
	const bool written = SrvLuaResult::Write(L, base + 1, n, w, enc, 64u * 1024u, "Game.Mixed", &ref);
	Check(written, "Write returned true");
	const int top = lua_gettop(L);
	Check(top == base + n, "the stack is as it was");
	const Reply rp = ReadReply(L, w);
	Check(rp.ok && rp.status == 0 && rp.n == (uint32_t)n, "status 0 and every result");
	bool same = rp.ok && rp.n == (uint32_t)n;
	for(int i = 0; same && i < n; ++i)
		same = Same(L, base + 1 + i, top + 1 + i, 0);
	Check(same, "each result equals the original");
	printf("RESULT mixed n=%d written=%d same=%d\n", n, written ? 1 : 0, same ? 1 : 0);
	lua_settop(L, base);
	return 0;
}

// No result: status 0, count 0.
int CaseNone(lua_State* L)
{
	const int top = lua_gettop(L);
	TestEnc enc;
	vpipc::Writer w;
	w.reset(NULL, 0, true);
	const bool written = SrvLuaResult::Write(L, top + 1, 0, w, enc, SrvLuaResult::ResultBound(), "Game.None", NULL);
	const Reply rp = ReadReply(L, w);
	Check(written && rp.ok && rp.status == 0 && rp.n == 0 && w.size() == 8, "status 0, no result, 8 bytes");
	printf("RESULT none bytes=%u\n", w.size());
	return 0;
}

// A table exactly at the bound crosses; one byte over is refused (the bound is inclusive).
int CaseEdge(lua_State* L)
{
	PushRoutes(L, 40);
	const int top = lua_gettop(L);
	TestEnc enc;
	vpipc::Writer probe;
	probe.reset(NULL, 0, true);
	enc.Value(L, top, probe);
	const uint32_t size = probe.size();
	vpipc::Writer a, b;
	a.reset(NULL, 0, true);
	b.reset(NULL, 0, true);
	SrvLuaResult::Refusal ra = {0, 0, false}, rb = {0, 0, false};
	const bool wa = SrvLuaResult::Write(L, top, 1, a, enc, size, NULL, &ra);
	const bool wb = SrvLuaResult::Write(L, top, 1, b, enc, size - 1, NULL, &rb);
	const Reply pa = ReadReply(L, a);
	if(pa.ok && pa.status == 0)
		lua_pop(L, (int)pa.n);
	const Reply pb = ReadReply(L, b);
	printf("RESULT edge size=%u at=%d over=%d msg=\"%s\"\n", size, wa ? 1 : 0, wb ? 1 : 0, pb.msg.c_str());
	Check(wa && pa.ok && pa.status == 0, "a table of exactly the bound crosses");
	Check(!wb && pb.ok && pb.status == 1 && rb.bytes == size, "one byte over the bound is refused");
	Check(pb.msg.find("a DLL Lua function") != std::string::npos, "with no name, the message says a DLL Lua function");
	lua_settop(L, top - 1);
	return 0;
}
}

int main(int argc, char** argv)
{
	if(argc < 2)
		return 2;
	const std::string c = argv[1];
	lua_State* L = luaL_newstate();
	luaL_openlibs(L);
	if(c == "rows5794")
		CaseRoutes(L, 5794);	// 22.2's 90-city count: about 5.07 MB, over the old 4 MiB
	else if(c == "rows4252")
		CaseRoutes(L, 4252);	// 22.2's 70-city count: under 4 MiB, crossed before the fix too
	else if(c == "over")
		CaseOver(L, SrvLuaResult::ResultBound(), "Player.GetTradeRoutesAvailable", "Player.GetTradeRoutesAvailable");
	else if(c == "oversmall")
		CaseOver(L, 256u * 1024u, "Player.GetTradeRoutesToYou", "Player.GetTradeRoutesToYou");
	else if(c == "mixed")
		CaseMixed(L);
	else if(c == "none")
		CaseNone(L);
	else if(c == "edge")
		CaseEdge(L);
	else if(c == "bound")
	{
		// The result bound is above the argument bound and holds the 5,794 rows with room (6x).
		printf("RESULT bound=%u args=%u\n", SrvLuaResult::ResultBound(), vpw::kLuaMaxBytes);
		Check(SrvLuaResult::ResultBound() > vpw::kLuaMaxBytes, "the result bound is above kLuaMaxBytes");
		Check(SrvLuaResult::ResultBound() >= 6u * 5100000u, "the result bound holds six times 5,794 rows");
		Check(vpw::kLuaMaxBytes == 4u * 1024u * 1024u, "the argument bound is unchanged (4 MiB)");
	}
	else
	{
		lua_close(L);
		printf("unknown case %s\n", c.c_str());
		return 2;
	}
	lua_close(L);
	printf("RESULT case=%s checks=%d failed=%d\n", c.c_str(), g_checks, g_fail);
	return g_fail ? 1 : 0;
}
