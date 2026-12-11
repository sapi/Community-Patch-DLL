// srv_lua_sweep.h - one DLL Lua function called once per value of one argument, for kRt_LuaSweep (ticket 5242, fork #18;
// research/08-performance/yield-icons-scroll.md section 8; the wire: proxy/include/vp_wire.h kRt_LuaSweep).
//
// Why: with the yield icons on, the interface Lua asks Plot.CalculateYield(y, true) for the 17 yields of every plot that
// scrolls into view, and each call was a crossing to the server. The proxy now asks the server once for all the values
// the script itself has passed before ([Performance] PlotYieldsOneCrossing); the server runs the same DLL function once
// per value, in a row, with nothing else in between, and returns each reply as kRt_LuaCall would have returned it.
//
// What this file does: the loop only. The function and its arguments are already on the Lua stack (decoded by
// srv_remote_lua.cpp as for kRt_LuaCall); for each value the function and its arguments are pushed again with the
// swept argument replaced by the value, called through the caller's protected call, and the caller's sink sees the
// result (status and results, or the error message) before the stack is reset. A Lua error in one call is that value's
// reply; the other values still run.
//
// This file depends on Lua only (no server header), so server/tests/remote/lua_sweep/ links it alone.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
extern "C" {
#include <lua.h>
}
#include <stdint.h>

namespace SrvLuaSweep
{
const uint32_t kMax = 64;  // vpw::kLuaSweepMax: the most values one request runs; each value is an integer 0..kMax-1

// The request's shape, checked before anything runs: nargs arguments, the swept argument k (0-based) among them,
// 1..kMax values, each an integer 0..kMax-1. NULL when it is fine, else the reason (a static string).
const char* Check(uint32_t nargs, uint32_t k, uint32_t m, const double* values);

// A protected call as lua_pcall (the server passes LuaPCall: lua_pcall with a stack trace).
typedef int (*PCallFn)(lua_State* L, int nargs, int nresults);

// What the caller does with each call's outcome. rc 0: the results are L[base + 1 .. lua_gettop(L)]; rc != 0: the
// error message is on the top. The stack is reset to base after Reply returns.
struct Sink
{
	virtual void Reply(uint32_t i, lua_State* L, int base, int rc) = 0;

protected:
	~Sink() {}
};

// Runs the function at fnIdx m times, with the n arguments at first .. first + n - 1 (absolute indexes) and argument
// k replaced by values[i] (a number). Returns false (nothing run, the stack as it was) when the Lua stack cannot grow
// for one call or the indexes are not absolute; else true after m Reply calls, the stack as it was.
bool Run(lua_State* L, int fnIdx, int first, int n, int k, const double* values, uint32_t m, PCallFn pcall, Sink& sink);
}  // namespace SrvLuaSweep
