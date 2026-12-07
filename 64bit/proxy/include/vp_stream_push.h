// vp_stream_push.h - push sessions of stream-out parameters (ticket 5248, fork #59), shared by the x86 proxy, the x64
// server and their tests (ipc/tests/test_large_return.cpp). C++03 language, no standard library (as vp_wire.h).
//
// Before 5248 an out FDataStream& (ICvMap1::Write, ICvGame1::Write, ...) came back as ONE RETURN holding the whole body:
// the proxy's IPC channel assembled a chunked RETURN in one malloc of its total size inside the 32-bit EXE and the
// proxy's RETURN ring copied it once more. Fork #59's map body was 21,360,124 bytes; the EXE (Wine, turn 604) had no free
// block of that size, the channel broke and the game ended during the autosave
// (research/03-dll-engine-boundary/cut-saves.md 1a). Now the proxy registers the engine stream under a token it sends in
// the CALL; when the DLL wrote more than kPushMin bytes, the server sends the body in pieces of at most kPushPiece bytes
// through the served call vpw::kRtE_StreamWrite (each piece fits the channel's 256 KiB data area, so nothing is chunked or
// assembled), the proxy writes each piece into the engine stream as it comes, and the RETURN carries only what was not
// pushed (normally nothing) and the pushed count. The EXE never holds more than one piece.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace vpw
{
namespace StreamPush
{
// A body above this size is pushed; at or below it, it travels in the RETURN as before 5248 (the RETURN ring's keepMax:
// a RETURN ring slot never holds a stream body above 64 KiB).
const uint32_t kPushMin = 64u * 1024u;
// The most one kRtE_StreamWrite carries: with its 8 bytes of arguments (u32 token, u32 length) it fits the channel's
// default data area (vpipc::ChannelConfig::dataBytes, 256 KiB), and it is a multiple of kWritePiece, so the engine stream
// sees the same sequence of WriteIt calls as from one RETURN.
const uint32_t kPushPiece = 248u * 1024u;
// The proxy writes into the engine stream in pieces of this size, as the in-process DLL writes item by item (issue 9036).
const uint32_t kWritePiece = 4096u;

// Calls f(p + off, len) for consecutive pieces of [p, p + n) of at most `piece` bytes (piece > 0). Stops at the first
// false from f. Returns the bytes for which f returned true.
template <class F>
inline uint32_t ForEachPiece(const uint8_t* p, uint32_t n, uint32_t piece, F& f)
{
	uint32_t off = 0;
	while (off < n)
	{
		const uint32_t len = n - off < piece ? n - off : piece;
		if (!f(p + off, len)) break;
		off += len;
	}
	return off;
}

// The proxy's engine streams of the out-stream parameters of calls in flight, by token. Fixed size, no allocation:
// a token whose call failed before its StreamOutRet (the generated caller skips the out-parameters then) is simply
// overwritten kSlots tokens later; a lookup of a stale or unknown token finds nothing. Not thread safe: the caller locks.
template <class T>
class Table
{
public:
	enum { kSlots = 64 };
	Table() : m_last(0)
	{
		for (uint32_t i = 0; i < (uint32_t)kSlots; ++i) Clear(m_slots[i]);
	}
	// A new token for stream s (never 0).
	uint32_t Open(T* s)
	{
		if (++m_last == 0) ++m_last;
		Slot& e = m_slots[m_last % (uint32_t)kSlots];
		e.token = m_last;
		e.s = s;
		e.bytes = 0;
		e.pieces = 0;
		return m_last;
	}
	// The stream of an open token, or NULL.
	T* Find(uint32_t token) const
	{
		const Slot& e = m_slots[token % (uint32_t)kSlots];
		return token && e.token == token ? e.s : NULL;
	}
	// Counts a piece pushed into the token's stream; false for an unknown token.
	bool Add(uint32_t token, uint32_t n)
	{
		Slot& e = m_slots[token % (uint32_t)kSlots];
		if (!token || e.token != token) return false;
		e.bytes += n;
		++e.pieces;
		return true;
	}
	// Closes the newest open token of stream s; *bytes and *pieces get what was pushed into it. False when s has none.
	bool Close(T* s, uint32_t* bytes, uint32_t* pieces)
	{
		Slot* best = NULL;
		for (uint32_t i = 0; i < (uint32_t)kSlots; ++i)
		{
			Slot& e = m_slots[i];
			if (e.token && e.s == s && (!best || Newer(e.token, best->token))) best = &e;
		}
		*bytes = best ? best->bytes : 0;
		*pieces = best ? best->pieces : 0;
		if (!best) return false;
		Clear(*best);
		return true;
	}
	uint32_t OpenCount() const  // tokens still open (diagnostic)
	{
		uint32_t n = 0;
		for (uint32_t i = 0; i < (uint32_t)kSlots; ++i) n += m_slots[i].token ? 1u : 0u;
		return n;
	}

private:
	struct Slot
	{
		uint32_t token;
		T* s;
		uint32_t bytes, pieces;
	};
	static void Clear(Slot& e)
	{
		e.token = 0;
		e.s = NULL;
		e.bytes = 0;
		e.pieces = 0;
	}
	bool Newer(uint32_t a, uint32_t b) const { return (uint32_t)(m_last - a) < (uint32_t)(m_last - b); }
	Slot m_slots[kSlots];
	uint32_t m_last;
};
}  // namespace StreamPush
}  // namespace vpw
