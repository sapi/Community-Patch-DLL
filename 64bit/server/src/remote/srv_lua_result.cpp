// srv_lua_result.cpp - the reply body of a DLL Lua call (ticket 5469; see srv_lua_result.h).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "srv_lua_result.h"
#include "vpipc/stl.h"
#include <stdio.h>
#include <string.h>
#include <memory>
#include <vector>

namespace SrvLuaResult
{
std::string Message(const std::string& callee, const Refusal& r, uint32_t bound)
{
	char sz[320];
	snprintf(sz, sizeof(sz),
	         "vp64: result %d of %s is %s%u bytes, over the 64-bit patch's bound of %u bytes for one Lua result, so it "
	         "cannot reach the interface (server.log has a LOUD line; please report it)",
	         r.index, callee.c_str(), r.overflowed ? "more than " : "", r.bytes, bound);
	return sz;
}

bool Write(lua_State* L, int first, int n, vpipc::Writer& out, Encoder& enc, uint32_t bound, const char* szCallee,
           Refusal* pRefusal)
{
	int nTables = 0;
	for(int i = 0; i < n; ++i)
		nTables += lua_type(L, first + i) == LUA_TTABLE ? 1 : 0;
	if(nTables == 0)
	{
		// Nothing can be refused for its size: the values go straight into the reply.
		out.u32(0);
		out.u32((uint32_t)n);
		for(int i = 0; i < n; ++i)
			enc.Value(L, first + i, out);
		return true;
	}
	// Every table first, each into its own scratch writer, checked before anything of the reply is written.
	std::vector<std::unique_ptr<vpipc::Writer>> tables;
	tables.reserve((size_t)nTables);
	for(int i = 0; i < n; ++i)
	{
		const int idx = first + i;
		if(lua_type(L, idx) != LUA_TTABLE)
			continue;
		std::unique_ptr<vpipc::Writer> tmp(new vpipc::Writer);
		tmp->reset(NULL, 0, true);
		enc.Value(L, idx, *tmp);
		if(tmp->overflowed() || tmp->size() > bound)
		{
			Refusal r;
			r.index = i + 1;
			r.overflowed = tmp->overflowed();
			r.bytes = tmp->size();
			out.u32(1);
			vpipc::write_string(out, Message(enc.Name(szCallee), r, bound));
			if(pRefusal)
				*pRefusal = r;
			return false;
		}
		tables.push_back(std::move(tmp));
	}
	out.u32(0);
	out.u32((uint32_t)n);
	size_t t = 0;
	for(int i = 0; i < n; ++i)
	{
		const int idx = first + i;
		if(lua_type(L, idx) != LUA_TTABLE)
		{
			enc.Value(L, idx, out);
			continue;
		}
		const vpipc::Writer& tmp = *tables[t++];
		uint8_t* d = out.reserve(tmp.size());
		if(d && tmp.size())
			memcpy(d, tmp.data(), tmp.size());
	}
	return true;
}
}
