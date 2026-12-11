// srv_lua_sweep.cpp - the kRt_LuaSweep loop (ticket 5242; srv_lua_sweep.h says why and what).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "srv_lua_sweep.h"

namespace SrvLuaSweep
{
const char* Check(uint32_t nargs, uint32_t k, uint32_t m, const double* values)
{
	if(k >= nargs)
		return "the swept argument is not among the arguments";
	if(m == 0 || m > kMax)
		return "the number of values is not 1..64";
	for(uint32_t i = 0; i < m; ++i)
	{
		const double v = values[i];
		if(!(v >= 0.0 && v < (double)kMax) || v != (double)(int)v)
			return "a value is not an integer 0..63";
	}
	return 0;
}

bool Run(lua_State* L, int fnIdx, int first, int n, int k, const double* values, uint32_t m, PCallFn pcall, Sink& sink)
{
	const int top = lua_gettop(L);
	if(fnIdx <= 0 || first <= 0 || n < 0 || k < 0 || k >= n || fnIdx > top || first + n - 1 > top)
		return false;
	if(!lua_checkstack(L, n + 8))
		return false;
	for(uint32_t i = 0; i < m; ++i)
	{
		lua_pushvalue(L, fnIdx);
		for(int j = 0; j < n; ++j)
		{
			if(j == k)
				lua_pushnumber(L, values[i]);
			else
				lua_pushvalue(L, first + j);
		}
		const int rc = pcall(L, n, LUA_MULTRET);
		sink.Reply(i, L, top, rc);
		lua_settop(L, top);
	}
	return true;
}
}  // namespace SrvLuaSweep
