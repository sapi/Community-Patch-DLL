// srv_lua_result.h - the reply body of a DLL Lua call: status 0, the count, the results (ticket 5469;
// research/03-dll-engine-boundary/upstream-lua-fixes.md section 22; the wire: proxy/include/vp_wire.h kRt_LuaCall).
//
// Why: a result table is encoded into a scratch writer first so that its size can be checked before it is written into
// the RETURN. Until ticket 5469 every top-level table, results included, was bounded by vpw::kLuaMaxBytes (4 MiB) and a
// larger one crossed as kLUnsupported, which the proxy decodes as nil: Player:GetTradeRoutesAvailable() with about 4,790
// rows or more reached VP's TradeRouteOverview.lua as nil (ticket 5462).
//
// What this file does: the reply of one call, used by kRt_LuaCall and by the sweep's per-value reply
// (srv_remote_lua.cpp). The value codec stays in srv_remote_lua.cpp and is passed in as an Encoder.
//
// This file depends on Lua, vpipc's marshal and vp_wire.h only (no server header), so server/tests/remote/lua_result/
// links it alone.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
extern "C" {
#include <lua.h>
}
#include "vp_wire.h"
#include "vpipc/marshal.h"
#include <stdint.h>
#include <string>

namespace SrvLuaResult
{
// Ticket 5469: the bound of one result value (a table) of a call, in encoded bytes; arguments and every other value the
// server encodes keep vpw::kLuaMaxBytes (4 MiB). The bound is the server's alone: the proxy's decoder has no size check
// and a RETURN of any size crosses in CHUNK messages (ipc/PROTOCOL.md 3.4), so the wire and kWireProtocol do not change.
// Why 32 MiB and not more: the 32-bit proxy assembles a chunked RETURN in one allocation of its full size that it keeps
// for its channel until a larger one comes (ipc/src/channel.cpp, asm_), and SendLuaCall copies the reply once more, so a
// result costs the EXE about twice its encoded size beside the decoded table (stock holds only the table). 32 MiB holds
// about 38,000 trade-route rows (875 B a row), 6.6 times the 5,794 measured in 22.2.
const uint32_t kMaxResultBytes = 32u * 1024u * 1024u;
inline uint32_t ResultBound() { return kMaxResultBytes; }

// The server's value codec, as the reply needs it.
struct Encoder
{
	virtual ~Encoder() {}
	virtual void Value(lua_State* L, int idx, vpipc::Writer& w) = 0;		// one value at depth 0 (EncodeValue)
	virtual void Unsupported(vpipc::Writer& w, const char* szKind) = 0;	// kLUnsupported, counted (WriteUnsupported)
	// The callee's name for the refusal's message, asked only on a refusal (the server looks it up then): szCallee when
	// given, else "a DLL Lua function".
	virtual std::string Name(const char* szCallee) { return szCallee ? szCallee : "a DLL Lua function"; }
};

// A result that was refused: its 1-based position among the results and its encoded size (at least `bound` + 1 when
// the scratch writer overflowed: then `overflowed` is set).
struct Refusal
{
	int index;
	uint32_t bytes;
	bool overflowed;
};

// Writes the reply body of the n results L[first .. first + n - 1] into `out`: u32 0, u32 n, then each value. Every
// table result is encoded into its own scratch writer first and checked against `bound` before anything is written.
// Returns true when the reply was written as results. When a table is over the bound nothing of the results is written:
// the reply is a Lua error instead (u32 1, the message of Message()), which the proxy raises in the calling script, so
// the script never gets a nil in place of the value (D118: no silent degraded path); `*pRefusal` (when not NULL)
// describes it and the function returns false: the caller writes the LOUD line. The Lua stack is left as it was.
bool Write(lua_State* L, int first, int n, vpipc::Writer& out, Encoder& enc, uint32_t bound, const char* szCallee,
           Refusal* pRefusal);

// The Lua error of a refusal: names the function, the result's position, its size and the bound, in bytes.
std::string Message(const std::string& callee, const Refusal& r, uint32_t bound);
}
