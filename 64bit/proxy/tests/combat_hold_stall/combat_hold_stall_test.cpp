// combat_hold_stall_test.cpp - offline tests of the combat hold's stalled-queue bound (ticket 5257, fork #49's 88 s hold),
// linked with proxy/src/proxy_combat_hold.cpp (built with VP_COMBAT_HOLD_OFFLINE: no proxy runtime). Built and run by
// test_combat_hold_stall.py with the proxy's toolchain (clang-cl -m32, VC9 headers) and once under MSVC
// /fsanitize=address (x86). Hand-written 2026-12-05. SPDX-License-Identifier: GPL-3.0-or-later
//
// A new file beside proxy/tests/combat_hold/combat_hold_test.cpp (ticket 5257's touches): the fake queue B below is that
// file's (combat-choreography.md 3.2-3.5, written from that description; nothing of the EXE is read), reduced.
//
// Cases (research/05-graphics-composition/unit-combat-server.md 16.8 and the 5257 section):
//   - fork #49's shape: five takes in one frame, the first three started and ended one after another by about 3 s, the
//     4th and 5th never started. Before 5257 the 4th waited to its outer bound, (1 + 3) x 22 s = 88 s; now the stalled-queue
//     bound drops it 22 s after the 3rd's end (25 s after the take), LOUD and named, the watchdog sink told (the bound sink
//     with kBoundStalled and 22000 ms; the plain sink with started = false); the clock wrapping in the middle;
//   - honest queues unaffected: the burst of 9 played 4.5 s apart (0 watchdog drops); a 20 s (and a 21.9 s) air fight
//     ahead with the one behind it started after it (no early drop); a started fight whose OwnerEnd is lost with two
//     unstarted holds behind it (only its own bound at 22 s from its start; no stalled-queue drop in that frame);
//   - a hold at queue position 0 keeps its 22 s outer bound, also after a long quiet time (no instant drop on a stale last
//     progress); a burst that never starts at all ends by the outer bounds as before;
//   - a fight the server skipped (a later one started) keeps its outer bound; the queue's head behind it is the one the
//     stalled-queue bound watches;
//   - 5238's gate: a hold released "not taken" never reaches the rule.
// Built with /DVP5257_OLD_API (test_combat_hold_stall.py --old-api, the failing-first run against the sources before
// 5257) the checks that name 5257's new functions are left out: the timing checks stay and fail there.
// Exit code 0 when every check passes, 1 otherwise; "--expect-fail" adds one check that must fail.
#include "proxy_combat_hold.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace CH = ProxyCombatHold;

namespace
{
int g_pass = 0, g_fail = 0;
bool g_verbose = false;
void Check(bool ok, const char* name, int line)
{
	if (ok)
		++g_pass;
	else
	{
		++g_fail;
		printf("FAIL line %d: %s\n", line, name);
	}
}
#define CHECK(x) Check((x), #x, __LINE__)
#ifdef VP5257_OLD_API
#define CHECK_NEW(x) ((void)0)
#else
#define CHECK_NEW(x) CHECK(x)
#endif

// ---- sinks -----------------------------------------------------------------------------------------------------------
std::string g_log;
int g_loud = 0;
int g_reports = 0;
void LogSink(const char* line, bool loud)
{
	g_log += line;
	g_log += "\n";
	if (loud) ++g_loud;
	if (g_verbose) printf("    log%s: %s\n", loud ? " LOUD" : "", line);
}
void ReportSink(const char*, const char*) { ++g_reports; }
bool LogHas(const char* s) { return g_log.find(s) != std::string::npos; }

int g_wdCalls = 0;
uint32_t g_wdId = 0;
DWORD g_wdAfter = 0;
bool g_wdStarted = false;
void WdSink(uint32_t id, DWORD after, bool started)
{
	++g_wdCalls;
	g_wdId = id;
	g_wdAfter = after;
	g_wdStarted = started;
}
#ifndef VP5257_OLD_API
int g_wdbCalls = 0;
uint32_t g_wdbId = 0;
DWORD g_wdbAfter = 0, g_wdbStall = 0;
int g_wdbBound = -1;
void WdBoundSink(uint32_t id, DWORD after, int bound, DWORD stalledMs)
{
	++g_wdbCalls;
	g_wdbId = id;
	g_wdbAfter = after;
	g_wdbBound = bound;
	g_wdbStall = stalledMs;
}
#endif

volatile LONG g_now = 1000;
DWORD Clock() { return (DWORD)g_now; }

// ---- the fake queue B (combat_hold_test.cpp's, reduced) -------------------------------------------------------------
const DWORD kHalfBytes = 1u << 20;
BYTE* g_page = NULL;   // the index at +0, the control blocks at +0x100
BYTE* g_halves[2] = {NULL, NULL};
LONG* IndexWord() { return reinterpret_cast<LONG*>(g_page); }
BYTE* Buffers() { return g_page + 0x100; }
BYTE* Q() { return Buffers() + CH::kQbStride * 1; }
CRITICAL_SECTION* QCs() { return reinterpret_cast<CRITICAL_SECTION*>(Q() + CH::kQbOffCs); }
LONG& Flip() { return *reinterpret_cast<LONG*>(Q() + CH::kQbOffFlip); }
BYTE* Half(bool write) { return Q() + (((write ? Flip() : Flip() - 1) & 1) * 0x10); }
DWORD& Begin(bool write) { return *reinterpret_cast<DWORD*>(Half(write) + CH::kHalfOffBegin); }
DWORD& End(bool write) { return *reinterpret_cast<DWORD*>(Half(write) + CH::kHalfOffEnd); }

void SetUpQueue()
{
	if (!g_halves[0])
	{
		g_halves[0] = static_cast<BYTE*>(VirtualAlloc(NULL, kHalfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		g_halves[1] = static_cast<BYTE*>(VirtualAlloc(NULL, kHalfBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	}
	// a new page each time: a critical section is never re-initialised in place
	g_page = static_cast<BYTE*>(VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	*IndexWord() = 1;
	InitializeCriticalSection(QCs());
	Flip() = 1;   // the write half at +0x10, the dispatch half at +0
	BYTE* w = Q() + 0x10;
	BYTE* d = Q();
	*reinterpret_cast<DWORD*>(w + 4) = *reinterpret_cast<DWORD*>(w + 8) = (DWORD)(ULONG_PTR)g_halves[1];
	*reinterpret_cast<DWORD*>(d + 4) = *reinterpret_cast<DWORD*>(d + 8) = (DWORD)(ULONG_PTR)g_halves[0];
}

CH::Target GoodTarget()
{
	CH::Target t;
	memset(&t, 0, sizeof(t));
	t.build = kVpExeBuild4390913;
	t.qbIndex = (ULONG_PTR)IndexWord();
	t.qbBuf = (ULONG_PTR)Buffers();
	return t;
}

// Appends a record to the write half under the queue's critical section (as the EXE's posters).
void Post(DWORD type, uint32_t id, DWORD unit)
{
	const DWORD size = CH::kRecSizeRun;
	EnterCriticalSection(QCs());
	BYTE* r = reinterpret_cast<BYTE*>((ULONG_PTR)End(true));
	memset(r, 0, size);
	*reinterpret_cast<DWORD*>(r) = size;
	*reinterpret_cast<DWORD*>(r + 4) = type;
	const DWORD keys[10] = {100 + unit, 200 + unit, 0, unit, 1, unit + 1, 0xFFFFFFFFu, 0, 0xFFFFFFFFu, 0};
	memcpy(r + CH::kRecOffKeys, keys, sizeof(keys));
	*reinterpret_cast<DWORD*>(r + 0x40) = 0x11;
	*reinterpret_cast<DWORD*>(r + CH::kRecOffId) = id;
	r[CH::kRecOffVisualise] = 1;
	End(true) = End(true) + size;
	LeaveCriticalSection(QCs());
}

// The fake pump (main thread): the collection keeps records whose counter is not 0, then the move.
void Pump()
{
	BYTE* d = reinterpret_cast<BYTE*>((ULONG_PTR)Begin(false));
	BYTE* end = reinterpret_cast<BYTE*>((ULONG_PTR)End(false));
	BYTE* out = d;
	for (BYTE* r = d; r < end;)
	{
		const DWORD size = *reinterpret_cast<DWORD*>(r);
		if (*reinterpret_cast<volatile LONG*>(r + CH::kRecOffHold) != 0)
		{
			if (out != r) memmove(out, r, size);
			out += size;
		}
		r += size;
	}
	End(false) = (DWORD)(ULONG_PTR)out;
	EnterCriticalSection(QCs());
	const DWORD n = End(true) - Begin(true);
	memcpy(out, reinterpret_cast<BYTE*>((ULONG_PTR)Begin(true)), n);
	End(false) = (DWORD)(ULONG_PTR)(out + n);
	End(true) = Begin(true);
	LeaveCriticalSection(QCs());
}

// The counter of id's RunCombatSim record in either half, -999 when none.
LONG CounterOf(uint32_t id)
{
	for (int h = 0; h < 2; ++h)
	{
		BYTE* lo = reinterpret_cast<BYTE*>((ULONG_PTR)Begin(h == 1));
		BYTE* hi = reinterpret_cast<BYTE*>((ULONG_PTR)End(h == 1));
		for (BYTE* r = lo; r + 8 <= hi;)
		{
			const DWORD size = *reinterpret_cast<DWORD*>(r);
			if (size < CH::kRecMin || size > (DWORD)(hi - r)) break;
			if (*reinterpret_cast<DWORD*>(r + 4) == CH::kRecTypeRun && *reinterpret_cast<uint32_t*>(r + CH::kRecOffId) == id)
				return *reinterpret_cast<volatile LONG*>(r + CH::kRecOffHold);
			r += size;
		}
	}
	return -999;
}

void Fresh(LONG now = 1000)
{
	CH::Test::Reset();
	CH::SetSinks(LogSink, ReportSink);
	CH::Test::SetClock(Clock);
	CH::SetWatchdogSink(WdSink);
#ifndef VP5257_OLD_API
	CH::SetWatchdogBoundSink(WdBoundSink);
	g_wdbCalls = 0;
	g_wdbId = 0;
	g_wdbAfter = g_wdbStall = 0;
	g_wdbBound = -1;
#endif
	g_wdCalls = 0;
	g_wdId = 0;
	g_wdAfter = 0;
	g_wdStarted = false;
	g_log.clear();
	g_loud = 0;
	g_reports = 0;
	g_now = now;
	SetUpQueue();
	CHECK(CH::Arm(GoodTarget()));
}

// A visualised fight posted as the EXE's handler does (0x59, then 0x5A with the next id) and the take.
void Fight(uint32_t id, DWORD unit)
{
	Post(CH::kRecTypeRun, id, unit);
	Post(0x5A, id + 1, unit);
	CH::AfterCombatCall(id);
}

// Frames of 100 ms until `ms` has passed.
void Run(DWORD ms)
{
	for (DWORD t = 0; t < ms; t += 100)
	{
		InterlockedExchangeAdd(&g_now, 100);
		CH::OnFrame();
	}
}
// Frames of 100 ms until the watchdog has dropped `drops` holds or `limit` ms have passed; the time it took.
DWORD RunUntilWatchdog(long drops, DWORD limit)
{
	const DWORD t0 = (DWORD)g_now;
	while (CH::Test::DropsWatchdog() < drops && (DWORD)g_now - t0 < limit)
	{
		InterlockedExchangeAdd(&g_now, 100);
		CH::OnFrame();
	}
	return (DWORD)g_now - t0;
}
// The server plays fight id: its start now, its OwnerEnd playMs later (frames of 100 ms), the drop in the next frame.
void Play(uint32_t id, DWORD playMs)
{
	CH::FightStarted(id);
	Run(playMs);
	CH::OwnerEnd(id, true);
	CH::OnFrame();
}

const DWORD kBound = CH::kLimitAirMs + CH::kGraceMs;   // 22 s

// ---- the cases -------------------------------------------------------------------------------------------------------
// Fork #49 (0.1b6h2, an AI turn): five visualised combats in 4 ms (146633, 146647, 146666, 146681, 146717: queue positions
// 0-4); the server played the first three one after another; 146681 never reached its fight clock. Before 5257 the hold
// dropped it after 88,000 ms by the outer bound ((1 + 3) x 22 s); with 5257, 22 s after 146666's end.
void ForkShape(LONG start)
{
	Fresh(start);
	const uint32_t ids[5] = {146633, 146647, 146666, 146681, 146717};
	for (int k = 0; k < 5; ++k) Fight(ids[k], 10 + k);
	Pump();
	CHECK(CH::Test::Held() == 5 && LogHas("queue position 3 (bound 88000 ms until the server starts it)"));
	const DWORD t0 = (DWORD)g_now;
	for (int k = 0; k < 3; ++k) Play(ids[k], 1000);   // about 1 s each: the third's end at t0 + 3 s
	CHECK(CH::Test::DropsEnd() == 3 && CH::Test::Held() == 2 && (DWORD)g_now - t0 == 3000);
	const DWORD waited = RunUntilWatchdog(1, 120000);
	const DWORD afterTake = (DWORD)g_now - t0;
	if (g_verbose) printf("    fork shape: 146681 dropped %lu ms after the 3rd end, %lu ms after its take\n",
	                      (unsigned long)waited, (unsigned long)afterTake);
	// main: 88,000 ms after the take (85 s after the end); 5257: 22 s after the end, 25 s after the take
	CHECK(waited == kBound && afterTake == 3000 + kBound);
	CHECK(CounterOf(146681) == 0 && CounterOf(146717) == 1 && CH::Test::DropsWatchdog() == 1);
	CHECK(CH::Test::DropsOuter() == 0 && g_loud == 1);
	CHECK_NEW(g_wdCalls == 0);   // the bound sink is set: the plain one is not called
	CHECK(LogHas("LOUD: combat hold: drop id 146681 by the stalled-queue bound (never started by the server; no hold "
	             "started or ended for 22000 ms) after 25000 ms (queue position 3)"));
	CHECK_NEW(CH::Test::DropsStalled() == 1);
#ifndef VP5257_OLD_API
	CHECK(g_wdbCalls == 1 && g_wdbId == 146681 && g_wdbAfter == 25000 && g_wdbBound == CH::kBoundStalled &&
	      g_wdbStall == 22000);
#endif
	// the hold alone (no route S to release the rest): the 5th is the head now, 22 s after the 4th's drop (47 s after its
	// take), well before its own outer bound (110 s)
	const DWORD waited2 = RunUntilWatchdog(2, 120000);
	CHECK(waited2 == kBound && CounterOf(146717) == 0 && CH::Test::Held() == 0 && CH::Test::DropsOuter() == 0);
	CHECK(LogHas("drop id 146717 by the stalled-queue bound (never started by the server; no hold started or ended for "
	             "22000 ms) after 47000 ms (queue position 4)"));
	CHECK_NEW(CH::Test::DropsStalled() == 2);
	char line[800];
	CH::CountersLine(line, sizeof(line));
	CHECK_NEW(strstr(line, "outer-bound drops 0, stalled-queue drops 2, not held before route S") != NULL);
	CHECK(strstr(line, "drops 5 (OwnerEnd 3, watchdog 2,") != NULL);
	CHECK(g_reports == 0 && CH::CurrentState() == CH::kActive);
}

void CaseForkShape()
{
	ForkShape(1000);
	ForkShape((LONG)0xFFFFE000u);   // the clock wraps 8 s after the takes (GetTickCount after 49.7 days)
}

// Only the plain sink (a caller that never set the bound sink): told as a fight never started.
void CasePlainSinkOnly()
{
	Fresh();
#ifndef VP5257_OLD_API
	CH::SetWatchdogBoundSink(NULL);
#endif
	Fight(901, 1);
	Fight(903, 2);
	Fight(905, 3);
	Pump();
	Play(901, 2000);
	const DWORD waited = RunUntilWatchdog(1, 60000);
	CHECK(waited == kBound && g_wdCalls == 1 && g_wdId == 903 && !g_wdStarted && g_wdAfter == 2000 + kBound);
}

// The burst of 9 (combat_hold_test.cpp CaseBurst's first part): played 4.5 s apart, nothing dropped by any bound.
void CaseHonestBurst()
{
	Fresh();
	for (uint32_t k = 0; k < 9; ++k) Fight(1001 + 2 * k, 60 + k);
	Pump();
	for (uint32_t k = 0; k < 9; ++k) Play(1001 + 2 * k, 4500);
	CHECK(CH::Test::DropsEnd() == 9 && CH::Test::DropsWatchdog() == 0 && CH::Test::Held() == 0 && g_loud == 0);
	CHECK_NEW(CH::Test::DropsStalled() == 0);
	// with a gap of 20 s between two fights of the queue (the server's own pause): still no drop
	Fresh();
	for (uint32_t k = 0; k < 3; ++k) Fight(1101 + 2 * k, 70 + k);
	Pump();
	Play(1101, 4500);
	Run(20000);   // nothing starts or ends for 20 s (under the 22 s)
	Play(1103, 4500);
	Play(1105, 4500);
	CHECK(CH::Test::DropsEnd() == 3 && CH::Test::DropsWatchdog() == 0 && g_wdCalls == 0);
}

// A 20 s air fight ahead: the one behind waits all of it and starts after its end; no early drop. Also at 21.9 s, just
// under the air fight's own bound.
void CaseAirFightAhead()
{
	const DWORD plays[2] = {20000, 21900};
	for (int p = 0; p < 2; ++p)
	{
		Fresh();
		Fight(1201, 80);
		Fight(1203, 81);
		Pump();
		Play(1201, plays[p]);
		Run(500);
		Play(1203, 4000);
		CHECK(CH::Test::DropsEnd() == 2 && CH::Test::DropsWatchdog() == 0 && CH::Test::Held() == 0 && g_wdCalls == 0);
		CHECK_NEW(CH::Test::DropsStalled() == 0);
	}
	// the one behind never starts after the air fight's end: 22 s after that end (the queue stalled), not at the take's
	// 44 s outer bound
	Fresh();
	Fight(1301, 82);
	Fight(1303, 83);
	Pump();
	Play(1301, 20000);
	const DWORD waited = RunUntilWatchdog(1, 60000);
	// 1303's outer bound is 44 s from the take; its stalled-queue bound 20 + 22 = 42 s: the stalled one, 2 s earlier
	CHECK(waited == kBound && CH::Test::DropsWatchdog() == 1 && CH::Test::Held() == 0);
	CHECK(LogHas("drop id 1303 by the stalled-queue bound (never started by the server; no hold started or ended for "
	             "22000 ms) after 42000 ms (queue position 1)"));
}

// A started fight whose OwnerEnd is lost, two unstarted holds behind it: only its own bound fires (22 s after its start);
// nothing behind it is dropped by the stalled-queue bound while it plays or in the frame its bound fires.
void CaseStartedLostAhead()
{
	Fresh();
	Fight(1401, 90);
	Fight(1403, 91);
	Fight(1405, 92);
	Pump();
	const DWORD t0 = (DWORD)g_now;
	Run(10000);
	CH::FightStarted(1401);   // started 10 s after the take; its OwnerEnd never comes
	const DWORD waited = RunUntilWatchdog(1, 60000);
	CHECK(waited == kBound && (DWORD)g_now - t0 == 10000 + kBound);
	CHECK(CH::Test::DropsWatchdog() == 1 && CH::Test::DropsOuter() == 0 && CH::Test::Held() == 2);
	CHECK(LogHas("drop id 1401 by the watchdog (started by the server, no OwnerEnd within the fight's bound) after 32000 ms"));
	CHECK(!LogHas("stalled-queue bound"));
	CHECK_NEW(CH::Test::DropsStalled() == 0);
#ifndef VP5257_OLD_API
	CHECK(g_wdbCalls == 1 && g_wdbBound == CH::kBoundStarted && g_wdbStall == 0);
#endif
	// the hold alone goes on: 1403's outer bound (44 s from the take) comes before its stalled-queue bound (32 + 22 s)
	RunUntilWatchdog(2, 60000);
	CHECK((DWORD)g_now - t0 == 2 * kBound && CH::Test::DropsOuter() == 1);
	CHECK(LogHas("drop id 1403 by the outer bound (never started by the server) after 44000 ms (queue position 1)"));
}

// Queue position 0 keeps its 22 s outer bound, also after a long quiet time since the last progress (no instant drop);
// a burst that never starts at all ends by the outer bounds as before 5257.
void CasePositionZeroAndQuiet()
{
	Fresh();
	Fight(1501, 1);
	Pump();
	Play(1501, 3000);
	Run(600000);   // ten quiet minutes
	Fight(1503, 2);
	Pump();
	const DWORD waited = RunUntilWatchdog(1, 60000);
	CHECK(waited == kBound && CH::Test::DropsOuter() == 1);
	CHECK(LogHas("drop id 1503 by the outer bound (never started by the server) after 22000 ms (queue position 0)"));
	CHECK_NEW(CH::Test::DropsStalled() == 0);
#ifndef VP5257_OLD_API
	CHECK(g_wdbCalls == 1 && g_wdbBound == CH::kBoundOuter && g_wdbStall == 0);
#endif
	// three takes, none ever started: 22 s, then 44 s (the 2nd's outer bound equals its stalled-queue bound after the
	// 1st's drop: the outer one is named), then 66 s
	Fresh();
	Fight(1601, 1);
	Fight(1603, 2);
	Fight(1605, 3);
	Pump();
	const DWORD t0 = (DWORD)g_now;
	RunUntilWatchdog(1, 60000);
	CHECK((DWORD)g_now - t0 == kBound);
	RunUntilWatchdog(2, 60000);
	CHECK((DWORD)g_now - t0 == 2 * kBound);
	RunUntilWatchdog(3, 60000);
	CHECK((DWORD)g_now - t0 == 3 * kBound && CH::Test::DropsOuter() == 3);
	CHECK_NEW(CH::Test::DropsStalled() == 0);
}

// A fight the server skipped (a later one started) keeps its outer bound, also once the queue is quiet: the server passed
// it (combat_hold_test.cpp CaseBurst's second part and route_s_test.cpp CaseBurstMiddleNeverStarted keep 110 s). The
// queue's head behind it (taken after the last started fight, never started) is the one the stalled-queue bound watches.
void CaseSkippedKeepsOuter()
{
	Fresh();
	for (uint32_t k = 0; k < 9; ++k) Fight(2001 + 2 * k, 70 + k);
	Pump();
	const DWORD t0 = (DWORD)g_now;
	for (uint32_t k = 0; k < 9; ++k)
		if (k != 4) Play(2001 + 2 * k, 4500);
	CHECK(CH::Test::DropsEnd() == 8 && CH::Test::Held() == 1);
	RunUntilWatchdog(1, 200000);
	CHECK((DWORD)g_now - t0 == 5 * kBound && CH::Test::DropsOuter() == 1);
	CHECK(LogHas("drop id 2009 by the outer bound (never started by the server) after 110000 ms (queue position 4)"));
	CHECK_NEW(CH::Test::DropsStalled() == 0);
	// four takes: the 1st played, the 2nd skipped, the 3rd played, the 4th never started
	Fresh();
	for (uint32_t k = 0; k < 4; ++k) Fight(2101 + 2 * k, 80 + k);
	Pump();
	const DWORD t1 = (DWORD)g_now;
	Play(2101, 2000);
	Play(2105, 2000);   // the 3rd: passes the 2nd
	const DWORD tEnd = (DWORD)g_now;
	CHECK(tEnd - t1 == 4000);
	RunUntilWatchdog(1, 120000);
	// the 4th (2107): 22 s after the 3rd's end (26 s after its take; its outer bound would be 88 s)
	CHECK((DWORD)g_now - tEnd == kBound && CounterOf(2107) == 0 && CounterOf(2103) == 1);
	CHECK(LogHas("drop id 2107 by the stalled-queue bound (never started by the server; no hold started or ended for "
	             "22000 ms) after 26000 ms (queue position 3)"));
	// the skipped 2nd (2103): its outer bound, 44 s after its take
	RunUntilWatchdog(2, 120000);
	CHECK((DWORD)g_now - t1 == 2 * kBound && CounterOf(2103) == 0 && CH::Test::DropsOuter() == 1);
	CHECK_NEW(CH::Test::DropsStalled() == 1);
}

// 5238's gate: a hold released "not taken" (the gate closed) is never a drop by any bound; one taken under the next
// opening is the head and its stalled-queue bound runs from the later of its take and the last progress.
void CaseGateUnchanged()
{
	Fresh();
	Fight(2201, 1);
	Fight(2203, 2);
	Pump();
	Play(2201, 2000);
	CH::SetTakeGate(false);   // a new generation, not taken yet: 2203 released, not by a bound
	CH::OnFrame();
	CHECK(CounterOf(2203) == 0 && CH::Test::ReleasedNotTaken() == 1 && CH::Test::DropsWatchdog() == 0 && g_wdCalls == 0);
	Run(30000);
	CHECK(CH::Test::DropsWatchdog() == 0 && g_wdCalls == 0);
#ifndef VP5257_OLD_API
	CHECK(g_wdbCalls == 0);
#endif
	CH::SetTakeGate(true);
	Fight(2205, 3);
	Fight(2207, 4);
	Pump();
	const DWORD t0 = (DWORD)g_now;
	Play(2205, 2000);
	RunUntilWatchdog(1, 60000);
	CHECK((DWORD)g_now - t0 == 2000 + kBound && CounterOf(2207) == 0);
	CHECK(LogHas("drop id 2207 by the stalled-queue bound (never started by the server; no hold started or ended for "
	             "22000 ms) after 24000 ms (queue position 1)"));
}
}  // namespace

int main(int argc, char** argv)
{
	bool expectFail = false;
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "-v") == 0) g_verbose = true;
		if (strcmp(argv[i], "--expect-fail") == 0) expectFail = true;
	}
	setvbuf(stdout, NULL, _IONBF, 0);
	CaseForkShape();
	CasePlainSinkOnly();
	CaseHonestBurst();
	CaseAirFightAhead();
	CaseStartedLostAhead();
	CasePositionZeroAndQuiet();
	CaseSkippedKeepsOuter();
	CaseGateUnchanged();
	if (expectFail) CHECK(!"the runner's negative test: this check must fail");
	printf("combat_hold_stall_test: %d/%d checks passed\n", g_pass, g_pass + g_fail);
	return g_fail ? 1 : 0;
}
