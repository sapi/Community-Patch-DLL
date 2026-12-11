// proxy_luamultret.h - a call through the engine's CallFunction that keeps every result (kRtE_LuaCall with
// nret = LUA_MULTRET, which is what the server's engine-function stub always asks for). Hand-written.
//
// The engine's ICvEngineScriptSystem1::CallFunction(L, nArgs, nRet) looks for an error handler in the thread's
// globals (the function quicktraceback, else debug.traceback), puts it below the callee, calls lua_pcall and then
// takes the handler off the stack at the index -1 - nRet. For a fixed nRet that index is the handler's. For
// LUA_MULTRET (-1) it is index 0, and lua_remove(L, 0) takes the value on TOP off instead: the last result is lost
// and the handler stays below the others as if it were the first result.
// A function that returns one table (a map script's GetMapInitData, GetGameInitialItemsOverrides) then comes back
// as the handler function alone, and the DLL, finding no table, uses its defaults (the world size's own grid).
// With no handler to find the engine removes nothing and every result arrives. A handler is found in a normal game:
// seen with EnableLuaDebugLibrary = 1 and with 0 (research/03-dll-engine-boundary/proxy-design.md, 11.5).
//
// So LUA_MULTRET is never given to the engine. The callee is called by Pack below, which puts its results into one
// table; the engine is asked for one result; the table is unpacked onto the stack. The engine's own call is kept:
// its Lua lock, its error handler and its "Runtime Error" line in Lua.log are as before.
// Test: proxy/tests/luamultret (the engine's handling of the handler is stood in for there).
//
// Ticket 5369 (fork #69): the error's text. The engine's CallFunction writes a failed call's error (the handler's
// result: the message and its stack traceback) into Lua.log and takes it off the stack, so kRtE_LuaCall had only
// "CallFunction failed" for the server's log and the VP64 report (a map script that stopped with a Lua error showed no
// file, line or stack there). HookErrorText, before the engine's call, makes the thread's global quicktraceback (the
// first place the engine looks) a closure that calls the handler the engine would have found (quicktraceback, else
// debug.traceback, else none: the message as it is), keeps its result in a box and returns it unchanged, so Lua.log
// gets the same text as before; UnhookErrorText, after it, puts the global back as it was (raw) and gives the kept
// text ("" when the call did not fail). debug.traceback is called with level 2, which skips the closure's own frame:
// the text is the one the engine's own handler makes (a quicktraceback of another kind is called as the engine calls it,
// and its traceback, if it makes one, starts one frame higher). Nested calls each keep their own box: an inner hook
// that finds an outer one calls the outer one's handler, not the outer hook.
#ifndef PROXY_LUAMULTRET_H
#define PROXY_LUAMULTRET_H

#include <string>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace ProxyLuaMultret
{
// A C function for the engine to call in the callee's place. Stack on entry: the callee, then its arguments.
// Returns one table: [1..n] the callee's results (a nil result is a hole), field "n" their count.
// An error of the callee, or one raised here, goes to the engine's lua_pcall like any error of the callee.
inline int Pack(lua_State* L)
{
	lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
	const int n = lua_gettop(L);
	luaL_checkstack(L, 3, "too many results to pack");
	lua_createtable(L, n, 1);
	lua_insert(L, 1);
	for (int i = n; i >= 1; --i) lua_rawseti(L, 1, i);
	lua_pushliteral(L, "n");
	lua_pushinteger(L, n);
	lua_rawset(L, 1);
	return 1;
}

// The stack holds the callee at the absolute index iCallee and its arguments above it: puts Pack below the callee.
// The engine is then called with one argument more (the callee) and for one result.
inline void Wrap(lua_State* L, int iCallee)
{
	lua_pushcfunction(L, Pack);
	lua_insert(L, iCallee);
}

// After the engine's call for one result succeeded: the table Pack made, at the absolute index iTable (the top),
// is replaced by the values it holds, in order. False, with the stack as it was, when the value there is not such a
// table or the stack cannot hold the values.
inline bool Unpack(lua_State* L, int iTable)
{
	if (lua_type(L, iTable) != LUA_TTABLE || !lua_checkstack(L, 2)) return false;
	lua_pushliteral(L, "n");
	lua_rawget(L, iTable);
	const bool counted = lua_type(L, -1) == LUA_TNUMBER;
	const int n = (int)lua_tointeger(L, -1);
	lua_pop(L, 1);
	if (!counted || n < 0 || !lua_checkstack(L, n + 1)) return false;
	for (int i = 1; i <= n; ++i) lua_rawgeti(L, iTable, i);
	lua_remove(L, iTable);
	return true;
}

// Ticket 5369: the handler the engine calls in place of its own. Upvalues: 1 the box (a table: [1] the kept text,
// [2] the global quicktraceback's raw value before the hook, [3] true when one was there), 2 the engine's handler (nil
// when none), 3 true when that handler is debug.traceback. Stack on entry: the error value.
inline int KeepErrorText(lua_State* L)
{
	lua_settop(L, 1);
	if (lua_isfunction(L, lua_upvalueindex(2)))
	{
		lua_pushvalue(L, lua_upvalueindex(2));
		lua_pushvalue(L, 1);
		int nargs = 1;
		if (lua_toboolean(L, lua_upvalueindex(3)))
		{
			lua_pushinteger(L, 2);   // debug.traceback from the error's frame, not this closure's
			nargs = 2;
		}
		lua_call(L, nargs, 1);
	}
	else
		lua_pushvalue(L, 1);
	if (lua_isstring(L, -1))
	{
		lua_pushvalue(L, -1);
		lua_rawseti(L, lua_upvalueindex(1), 1);
	}
	return 1;
}

// Before the engine's CallFunction on L: returns a registry reference to this call's box (LUA_NOREF when the stack could
// not take it: nothing changed). The stack is as it was.
inline int HookErrorText(lua_State* L)
{
	if (!lua_checkstack(L, 6)) return LUA_NOREF;
	lua_createtable(L, 3, 0);                                   // the box
	lua_pushliteral(L, "quicktraceback");
	lua_rawget(L, LUA_GLOBALSINDEX);                            // the raw value to put back
	lua_pushboolean(L, !lua_isnil(L, -1));
	lua_rawseti(L, -3, 3);
	lua_rawseti(L, -2, 2);
	// the handler the engine would find: the global quicktraceback (through any __index), else debug.traceback
	bool isTraceback = false;
	lua_getfield(L, LUA_GLOBALSINDEX, "quicktraceback");
	lua_getfield(L, LUA_GLOBALSINDEX, "debug");
	if (lua_type(L, -1) == LUA_TTABLE)
		lua_getfield(L, -1, "traceback");
	else
		lua_pushnil(L);
	lua_remove(L, -2);                                          // box, quicktraceback, debug.traceback
	if (lua_isfunction(L, -2))
	{
		isTraceback = lua_rawequal(L, -1, -2) != 0;
		lua_pop(L, 1);
	}
	else
	{
		lua_remove(L, -2);
		isTraceback = lua_isfunction(L, -1) != 0;
		if (!isTraceback)
		{
			lua_pop(L, 1);
			lua_pushnil(L);
		}
	}
	if (lua_tocfunction(L, -1) == KeepErrorText)                // a hook of an outer call: its handler, not the hook
	{
		lua_getupvalue(L, -1, 2);
		lua_getupvalue(L, -2, 3);
		isTraceback = lua_toboolean(L, -1) != 0;
		lua_pop(L, 1);
		lua_remove(L, -2);
	}
	lua_pushvalue(L, -2);                                       // box, handler, box
	lua_insert(L, -2);                                          // box, box, handler
	lua_pushboolean(L, isTraceback);
	lua_pushcclosure(L, KeepErrorText, 3);                      // box, closure
	lua_pushliteral(L, "quicktraceback");
	lua_insert(L, -2);
	lua_rawset(L, LUA_GLOBALSINDEX);                            // box
	return luaL_ref(L, LUA_REGISTRYINDEX);
}

// After the engine's call: the global quicktraceback as it was before HookErrorText (raw), and the kept text ("" when
// the handler was not called: the call succeeded). The stack is as it was.
inline void UnhookErrorText(lua_State* L, int box, std::string& text)
{
	text.clear();
	if (box == LUA_NOREF || box == LUA_REFNIL || !lua_checkstack(L, 4)) return;
	lua_rawgeti(L, LUA_REGISTRYINDEX, box);
	if (lua_type(L, -1) == LUA_TTABLE)
	{
		lua_rawgeti(L, -1, 1);
		if (lua_isstring(L, -1))
		{
			size_t n = 0;
			const char* s = lua_tolstring(L, -1, &n);
			text.assign(s, n);
		}
		lua_pop(L, 1);
		lua_pushliteral(L, "quicktraceback");
		lua_rawgeti(L, -2, 3);
		if (lua_toboolean(L, -1))
		{
			lua_pop(L, 1);
			lua_rawgeti(L, -2, 2);
		}
		else
		{
			lua_pop(L, 1);
			lua_pushnil(L);
		}
		lua_rawset(L, LUA_GLOBALSINDEX);
	}
	lua_pop(L, 1);
	luaL_unref(L, LUA_REGISTRYINDEX, box);
}
}  // namespace ProxyLuaMultret

#endif
