// proxy_turnstatus.cpp - PublishPlayerTurnStatus on the EXE's main thread (ticket 5455). See proxy_turnstatus.h.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Written 2026-12-10 for this repository from the knowledge base's description of the EXE's queue C
// (research/06-tooling-and-workflows/known-crash-causes.md, K71). No EXE code is read or reproduced (D83).
// Toolchain: clang-cl -m32, VC9 headers, C++03.
#include "proxy_turnstatus.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>

namespace ProxyRtInt  // proxy_rt_internal.h (declared here so that the offline unit test needs no generated header)
{
void Log(const char* fmt, ...);
}  // namespace ProxyRtInt

namespace ProxyTurnStatus
{
namespace
{
struct Call
{
	void* ui;
	int status;
	int player;
	bool hasTag;
	char tag[kTagCap];
	uint32_t atMs;
};

class Cs
{
public:
	Cs() { InitializeCriticalSection(&m_cs); }
	~Cs() { DeleteCriticalSection(&m_cs); }
	void Enter() { EnterCriticalSection(&m_cs); }
	void Leave() { LeaveCriticalSection(&m_cs); }
private:
	CRITICAL_SECTION m_cs;
};

struct Hold
{
	explicit Hold(Cs& c) : m_c(c) { m_c.Enter(); }
	~Hold() { m_c.Leave(); }
	Cs& m_c;
private:
	Hold& operator=(const Hold&);
};

Cs g_cs;
PublishFn g_fn = NULL;
Call g_ring[kCap];
int g_head = 0, g_count = 0;     // under g_cs
bool g_flushed = false;          // the frame hook has run at least once (under g_cs)
uint32_t g_lastFlushMs = 0;      // its last run (under g_cs)
Stats g_st;                      // under g_cs
bool g_loggedQueued = false, g_loggedOverflow = false, g_loggedSilent = false;

void Make(const Call& c)
{
	if (g_fn) g_fn(c.ui, c.status, c.player, c.hasTag ? c.tag : NULL);
}

// Pops the oldest queued call into *c (false: none). Counts its wait.
bool Pop(Call* c, uint32_t nowMs)
{
	Hold h(g_cs);
	if (g_count == 0) return false;
	*c = g_ring[g_head];
	g_head = (g_head + 1) % kCap;
	--g_count;
	++g_st.made;
	const uint32_t waited = nowMs - c->atMs;
	if (waited > g_st.maxWaitMs) g_st.maxWaitMs = waited;
	return true;
}

// Makes every queued call, oldest first (main thread). Returns how many.
uint32_t MakeQueued(uint32_t nowMs)
{
	uint32_t n = 0;
	Call c;
	while (Pop(&c, nowMs))
	{
		Make(c);
		++n;
	}
	return n;
}
}  // namespace

void SetPublish(PublishFn fn)
{
	g_fn = fn;
}

bool Serve(bool onMainThread, void* ui, int status, int player, const char* tag, uint32_t nowMs)
{
	if (onMainThread)
	{
		{
			Hold h(g_cs);
			++g_st.served;
			++g_st.direct;
		}
		MakeQueued(nowMs);  // the order the DLL made them in
		return false;
	}
	const char* why = NULL;
	bool first = false;
	DWORD tid = GetCurrentThreadId();
	{
		Hold h(g_cs);
		++g_st.served;
		if (!g_st.firstOffThread) g_st.firstOffThread = tid ? tid : 1;
		if (!g_flushed || nowMs - g_lastFlushMs > (uint32_t)kSilentMs)
		{
			++g_st.silent;
			why = "silent";
			first = !g_loggedSilent;
			g_loggedSilent = true;
		}
		else if (g_count >= kCap)
		{
			++g_st.overflow;
			why = "overflow";
			first = !g_loggedOverflow;
			g_loggedOverflow = true;
		}
		else
		{
			Call& c = g_ring[(g_head + g_count) % kCap];
			c.ui = ui;
			c.status = status;
			c.player = player;
			c.hasTag = tag != NULL;
			c.tag[0] = 0;
			if (tag) strncpy_s(c.tag, sizeof(c.tag), tag, _TRUNCATE);
			c.atMs = nowMs;
			++g_count;
			++g_st.queued;
			if ((uint32_t)g_count > g_st.maxQueued) g_st.maxQueued = (uint32_t)g_count;
			first = !g_loggedQueued;
			g_loggedQueued = true;
		}
	}
	if (!why)
	{
		if (first)
			ProxyRtInt::Log("turn status: PublishPlayerTurnStatus came on thread %lu, not the EXE's main thread: it and every "
			                "later such call are made on the main thread at the UI bridge's next frame (ticket 5455: the "
			                "EXE's queue C takes no lock)", (unsigned long)tid);
		return true;
	}
	if (first)
	{
		if (why[0] == 's')
			ProxyRtInt::Log("turn status: LOUD: PublishPlayerTurnStatus on thread %lu while the UI bridge's frame hook %s: "
			                "made at once, as the stock EXE does (ticket 5455; counted as silent, logged once)",
			                (unsigned long)tid, "has not run for 10 s or never ran");
		else
			ProxyRtInt::Log("turn status: LOUD: PublishPlayerTurnStatus on thread %lu with %d calls queued: made at once, as "
			                "the stock EXE does (ticket 5455; counted as overflow, logged once)", (unsigned long)tid,
			                (int)kCap);
	}
	return false;
}

void Flush(uint32_t nowMs)
{
	{
		Hold h(g_cs);
		g_flushed = true;
		g_lastFlushMs = nowMs;
	}
	if (MakeQueued(nowMs))
	{
		Hold h(g_cs);
		++g_st.flushes;
	}
}

void Clear()
{
	Hold h(g_cs);
	g_st.dropped += (uint32_t)g_count;
	g_head = g_count = 0;
	g_flushed = false;
}

Stats GetStats()
{
	Hold h(g_cs);
	return g_st;
}

void FormatStats(char* out, size_t cap)
{
	const Stats s = GetStats();
	_snprintf_s(out, cap, _TRUNCATE,
	            "turn status (ticket 5455): served %lu (main thread %lu, queued from another thread %lu, made from the queue "
	            "%lu in %lu frames, most queued %lu, longest wait %lu ms); made at once off the main thread: queue full %lu, "
	            "frame hook silent %lu; dropped %lu; first other thread %lu",
	            (unsigned long)s.served, (unsigned long)s.direct, (unsigned long)s.queued, (unsigned long)s.made,
	            (unsigned long)s.flushes, (unsigned long)s.maxQueued, (unsigned long)s.maxWaitMs,
	            (unsigned long)s.overflow, (unsigned long)s.silent, (unsigned long)s.dropped,
	            (unsigned long)s.firstOffThread);
}

void ResetForTest()
{
	Hold h(g_cs);
	g_head = g_count = 0;
	g_flushed = false;
	g_lastFlushMs = 0;
	memset(&g_st, 0, sizeof(g_st));
	g_loggedQueued = g_loggedOverflow = g_loggedSilent = false;
	g_fn = NULL;
}
}  // namespace ProxyTurnStatus
