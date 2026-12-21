// turnstatus_test.cpp - offline unit test of proxy/src/proxy_turnstatus.cpp (ticket 5455, fork #73, K71): the EXE's
// ICvUserInterface1::PublishPlayerTurnStatus made on the EXE's main thread only, in the DLL's order, each call once.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Written 2026-12-10 for this repository. The "EXE" here is a fake method that records its calls and the thread it ran on;
// nothing of the EXE is read or reproduced (D83). The hook's two routes are modelled by Route():
//   - fix:   ProxyTurnStatus::Serve decides; when it answers false the caller makes the call now (the hook's code);
//   - stock: the generated body before ticket 5455: the call is made at once on the calling thread.
// The stock route is the negative control: the check "every EXE call on the main thread" must catch it.
//
//     turnstatus_test.exe [--expect-fail] [-v]
// --expect-fail: one check is made to fail on purpose (the program's own failure path: exit 1, one FAIL line).
// Exit 0 when every check passes. Prints "turnstatus_test: N/M checks passed".
#include "proxy_turnstatus.h"
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace ProxyRtInt
{
std::vector<std::string> g_lines;
CRITICAL_SECTION g_logCs;
void Log(const char* fmt, ...)
{
	char b[1024];
	va_list ap;
	va_start(ap, fmt);
	_vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, ap);
	va_end(ap);
	EnterCriticalSection(&g_logCs);
	g_lines.push_back(b);
	LeaveCriticalSection(&g_logCs);
}
}  // namespace ProxyRtInt

namespace
{
int g_pass = 0, g_total = 0;
bool g_verbose = false, g_expectFail = false;

bool Check(const char* name, bool ok, const char* detail = "")
{
	++g_total;
	if (ok) ++g_pass;
	if (!ok || g_verbose) printf("%s %s%s%s\n", ok ? "ok  " : "FAIL", name, detail[0] ? "  " : "", detail);
	if (!ok) printf("FAIL line: %s\n", name);
	return ok;
}

// ---- the fake EXE method ------------------------------------------------------------------------------------------
struct Made
{
	void* ui;
	int status, player;
	bool hasTag;
	std::string tag;
	DWORD thread;
};
CRITICAL_SECTION g_madeCs;
std::vector<Made> g_made;
DWORD g_mainTid = 0;

void FakePublish(void* ui, int status, int player, const char* tag)
{
	Made m;
	m.ui = ui;
	m.status = status;
	m.player = player;
	m.hasTag = tag != NULL;
	m.tag = tag ? tag : "";
	m.thread = GetCurrentThreadId();
	EnterCriticalSection(&g_madeCs);
	g_made.push_back(m);
	LeaveCriticalSection(&g_madeCs);
}

enum RouteKind { kFix, kStock };
RouteKind g_route = kFix;

// The hook's code: the proxy's EngHook_ICvUserInterface2_PublishPlayerTurnStatus (fix) or the generated body (stock).
void Route(bool onMain, void* ui, int status, int player, const char* tag, uint32_t nowMs)
{
	if (g_route == kStock)
	{
		FakePublish(ui, status, player, tag);
		return;
	}
	if (!ProxyTurnStatus::Serve(onMain, ui, status, player, tag, nowMs)) FakePublish(ui, status, player, tag);
}

void Reset()
{
	ProxyTurnStatus::ResetForTest();
	ProxyTurnStatus::SetPublish(FakePublish);
	EnterCriticalSection(&g_madeCs);
	g_made.clear();
	LeaveCriticalSection(&g_madeCs);
	ProxyRtInt::g_lines.clear();
}

size_t MadeCount()
{
	EnterCriticalSection(&g_madeCs);
	const size_t n = g_made.size();
	LeaveCriticalSection(&g_madeCs);
	return n;
}

bool AllOnMain()
{
	for (size_t i = 0; i < g_made.size(); ++i)
		if (g_made[i].thread != g_mainTid) return false;
	return true;
}

int LinesWith(const char* s)
{
	int n = 0;
	for (size_t i = 0; i < ProxyRtInt::g_lines.size(); ++i)
		if (ProxyRtInt::g_lines[i].find(s) != std::string::npos) ++n;
	return n;
}

// ---- the "core thread": calls Route off the main thread ------------------------------------------------------------
struct CoreJob
{
	int first, count, status;
	const char* tag;
	uint32_t nowMs;       // 0 = GetTickCount at each call
	volatile LONG done;
};

DWORD WINAPI CoreThread(void* p)
{
	CoreJob* j = static_cast<CoreJob*>(p);
	for (int i = 0; i < j->count; ++i)
		Route(false, (void*)0x1234, j->status, j->first + i, j->tag, j->nowMs ? j->nowMs : GetTickCount());
	InterlockedExchange(&j->done, 1);
	return 0;
}

void RunCore(CoreJob& j)
{
	j.done = 0;
	HANDLE t = CreateThread(NULL, 0, CoreThread, &j, 0, NULL);
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
}

// ---- the cases ------------------------------------------------------------------------------------------------------
void CaseMainPassthrough()
{
	Reset();
	Route(true, (void*)0x10, 0, 3, NULL, 1000);
	Route(true, (void*)0x10, 1, 4, "tag", 1001);
	ProxyTurnStatus::Stats s = ProxyTurnStatus::GetStats();
	Check("main thread: each call made at once, in order, once", g_made.size() == 2 && g_made[0].player == 3 &&
	      g_made[1].player == 4 && g_made[1].tag == "tag" && !g_made[0].hasTag);
	Check("main thread: counted direct, nothing queued", s.direct == 2 && s.queued == 0 && s.served == 2);
	Check("main thread: on the main thread", AllOnMain());
}

void CaseBeforeFirstFrame()
{
	Reset();
	CoreJob j = {0, 2, 0, NULL, 500, 0};
	RunCore(j);
	ProxyTurnStatus::Stats s = ProxyTurnStatus::GetStats();
	Check("off the main thread before any frame hook: made at once (stock), counted silent",
	      g_made.size() == 2 && s.silent == 2 && s.queued == 0);
	Check("silent: one LOUD line, once", LinesWith("LOUD") == 1 && LinesWith("silent") == 1);
}

void CaseQueuedThenFlushed()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	char tag[32];
	strcpy_s(tag, sizeof(tag), "TAG-A");
	CoreJob j = {7, 1, 0, tag, 1005, 0};
	RunCore(j);
	strcpy_s(tag, sizeof(tag), "XXXXX");  // the caller's buffer changes after the call: the queue holds a copy
	CoreJob k = {8, 1, 1, NULL, 1006, 0};
	RunCore(k);
	Check("off the main thread after a frame: queued, nothing made yet", g_made.empty() &&
	      ProxyTurnStatus::GetStats().queued == 2);
	ProxyTurnStatus::Flush(1016);
	Check("the next frame makes both, in order, once", g_made.size() == 2 && g_made[0].player == 7 &&
	      g_made[1].player == 8 && g_made[0].status == 0 && g_made[1].status == 1);
	Check("the tag is the one at the call (copied), a NULL tag stays NULL", g_made.size() == 2 &&
	      g_made[0].hasTag && g_made[0].tag == "TAG-A" && !g_made[1].hasTag);
	Check("made on the main thread with the caller's UI object", AllOnMain() && g_made.size() == 2 &&
	      g_made[0].ui == (void*)0x1234);
	ProxyTurnStatus::Flush(1032);
	ProxyTurnStatus::Stats s = ProxyTurnStatus::GetStats();
	Check("a later frame makes nothing again (no doubling)", g_made.size() == 2 && s.made == 2 && s.flushes == 1);
	Check("the wait is counted (10 ms)", s.maxWaitMs == 11 && s.maxQueued == 2);
	Check("one info line, no LOUD line", LinesWith("next frame") == 1 && LinesWith("LOUD") == 0);
}

void CaseOrderLong()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, 128, 0, NULL, 1001, 0};
	RunCore(j);
	ProxyTurnStatus::Flush(1017);
	bool ok = g_made.size() == 128;
	for (size_t i = 0; ok && i < g_made.size(); ++i) ok = g_made[i].player == (int)i;
	Check("128 calls (64 players, start and end): made in the DLL's order", ok);
}

void CaseMainAfterQueued()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, 3, 0, NULL, 1001, 0};
	RunCore(j);
	Route(true, (void*)0x1234, 1, 99, NULL, 1002);
	Check("a main-thread call after queued ones: the queued first, then it", g_made.size() == 4 &&
	      g_made[0].player == 0 && g_made[1].player == 1 && g_made[2].player == 2 && g_made[3].player == 99);
	ProxyTurnStatus::Flush(1010);
	Check("... and nothing again at the next frame", g_made.size() == 4 && AllOnMain());
}

void CaseOverflow()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, ProxyTurnStatus::kCap + 2, 0, NULL, 1001, 0};
	RunCore(j);
	ProxyTurnStatus::Stats s = ProxyTurnStatus::GetStats();
	Check("a full queue: the calls beyond kCap are made at once (stock), counted overflow",
	      s.queued == (uint32_t)ProxyTurnStatus::kCap && s.overflow == 2 && g_made.size() == 2 &&
	      g_made[0].player == ProxyTurnStatus::kCap);
	Check("overflow: one LOUD line, once", LinesWith("LOUD") == 1 && LinesWith("overflow") == 1);
	ProxyTurnStatus::Flush(1002);
	bool ok = g_made.size() == (size_t)ProxyTurnStatus::kCap + 2;
	for (int i = 0; ok && i < ProxyTurnStatus::kCap; ++i) ok = g_made[2 + i].player == i;
	Check("overflow: the queued ones made at the next frame, in order", ok);
}

void CaseSilent()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, 1, 0, NULL, 1000 + ProxyTurnStatus::kSilentMs, 0};
	RunCore(j);
	Check("kSilentMs after the last frame: still queued", g_made.empty() && ProxyTurnStatus::GetStats().queued == 1);
	CoreJob k = {1, 1, 0, NULL, 1001 + ProxyTurnStatus::kSilentMs, 0};
	RunCore(k);
	Check("more than kSilentMs: made at once (stock), counted silent", g_made.size() == 1 && g_made[0].player == 1 &&
	      ProxyTurnStatus::GetStats().silent == 1);
	CoreJob w = {2, 1, 0, NULL, 0xFFFFFFF0u, 0};   // GetTickCount wraps: 0xFFFFFFF0 - 1000 is far beyond kSilentMs
	RunCore(w);
	Check("silent across a tick wrap is still silent", g_made.size() == 2 && ProxyTurnStatus::GetStats().silent == 2);
}

void CaseClear()
{
	Reset();
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, 5, 0, NULL, 1001, 0};
	RunCore(j);
	ProxyTurnStatus::Clear();
	ProxyTurnStatus::Flush(1010);
	ProxyTurnStatus::Stats s = ProxyTurnStatus::GetStats();
	Check("Clear (the interface goes away): the queued calls are dropped, never made", g_made.empty() && s.dropped == 5);
	CoreJob k = {9, 1, 0, NULL, 1011, 0};
	ProxyTurnStatus::Clear();   // no frame since: the next call off the main thread is made at once
	RunCore(k);
	Check("after Clear, before a frame: made at once (stock)", g_made.size() == 1 && g_made[0].player == 9);
	char line[400];
	ProxyTurnStatus::FormatStats(line, sizeof(line));
	Check("the counters line names the ticket and the counts", strstr(line, "turn status (ticket 5455): served 6") != NULL &&
	      strstr(line, "dropped 5") != NULL, line);
}

// Threads: one core thread issues N calls while the main thread runs frames (Flush) and its own calls.
struct StressCore
{
	int n;
	volatile LONG done;
};
DWORD WINAPI StressThread(void* p)
{
	StressCore* s = static_cast<StressCore*>(p);
	for (int i = 0; i < s->n; ++i)
	{
		Route(false, (void*)0x1234, i & 1, i, (i % 3) ? "t" : NULL, GetTickCount());
		if ((i & 127) == 127)   // a turn change's burst (64 players, start and end), then the main thread's frames
			for (;;)
			{
				const ProxyTurnStatus::Stats st = ProxyTurnStatus::GetStats();
				if (st.made >= st.queued) break;
				Sleep(0);
			}
	}
	InterlockedExchange(&s->done, 1);
	return 0;
}

void CaseStress()
{
	Reset();
	ProxyTurnStatus::Flush(GetTickCount());
	StressCore s = {20000, 0};
	HANDLE t = CreateThread(NULL, 0, StressThread, &s, 0, NULL);
	int mainCalls = 0;
	for (int it = 0; !s.done; ++it)
	{
		ProxyTurnStatus::Flush(GetTickCount());
		if ((it % 7) == 0)
		{
			Route(true, (void*)0x1234, 2, 1000000 + mainCalls, NULL, GetTickCount());
			++mainCalls;
		}
	}
	WaitForSingleObject(t, INFINITE);
	CloseHandle(t);
	ProxyTurnStatus::Flush(GetTickCount());
	ProxyTurnStatus::Stats st = ProxyTurnStatus::GetStats();
	std::vector<int> seen(20000, 0);
	int lastCore = -1, lastMain = 999999;
	bool order = true, range = true;
	for (size_t i = 0; i < g_made.size(); ++i)
	{
		const int p = g_made[i].player;
		if (p >= 1000000)
		{
			order = order && p == lastMain + 1;
			lastMain = p;
		}
		else if (p >= 0 && p < 20000)
		{
			++seen[p];
			order = order && p == lastCore + 1;
			lastCore = p;
		}
		else
			range = false;
	}
	bool once = range;
	for (int i = 0; once && i < 20000; ++i) once = seen[i] == 1;
	char d[200];
	_snprintf_s(d, sizeof(d), _TRUNCATE, "made %u, main calls %d, queued %lu, silent %lu, overflow %lu, max queued %lu",
	            (unsigned)g_made.size(), mainCalls, (unsigned long)st.queued, (unsigned long)st.silent,
	            (unsigned long)st.overflow, (unsigned long)st.maxQueued);
	Check("threads: 20,000 core calls and the main thread's own: each made once (none lost, none doubled)",
	      once && g_made.size() == (size_t)(20000 + mainCalls), d);
	Check("threads: the core calls in their order, the main calls in theirs", order, d);
	Check("threads: every EXE call on the main thread", AllOnMain() && st.silent == 0, d);
}

// The negative control: today's generated body makes the call on the calling thread.
void CaseStockNegative()
{
	Reset();
	g_route = kStock;
	ProxyTurnStatus::Flush(1000);
	CoreJob j = {0, 4, 0, NULL, 1001, 0};
	RunCore(j);
	g_route = kFix;
	Check("negative control (the route before 5455): the check 'every EXE call on the main thread' catches it",
	      g_made.size() == 4 && !AllOnMain());
}
}  // namespace

int main(int argc, char** argv)
{
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "-v")) g_verbose = true;
		if (!strcmp(argv[i], "--expect-fail")) g_expectFail = true;
	}
	InitializeCriticalSection(&ProxyRtInt::g_logCs);
	InitializeCriticalSection(&g_madeCs);
	g_mainTid = GetCurrentThreadId();
	CaseMainPassthrough();
	CaseBeforeFirstFrame();
	CaseQueuedThenFlushed();
	CaseOrderLong();
	CaseMainAfterQueued();
	CaseOverflow();
	CaseSilent();
	CaseClear();
	CaseStress();
	CaseStockNegative();
	if (g_expectFail) Check("--expect-fail: this check fails on purpose", false);
	printf("turnstatus_test: %d/%d checks passed\n", g_pass, g_total);
	return g_pass == g_total ? 0 : 1;
}
