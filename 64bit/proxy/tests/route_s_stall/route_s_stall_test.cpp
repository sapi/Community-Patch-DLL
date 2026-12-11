// route_s_stall_test.cpp - offline test of route S with the combat hold's stalled-queue bound (ticket 5257, fork #49's
// 88 s hold): proxy/src/proxy_route_s.cpp's core with the three real route S cores (proxy_combat_hold.cpp,
// proxy_sound_exec.cpp, proxy_effect_player.cpp), as proxy/tests/route_s/route_s_test.cpp, whose stand-ins below are
// copied unchanged (from its first "#include" to "Answer", main of 2026-12-05; that file is another ticket's). Built and
// run by proxy/tests/combat_hold_stall/test_combat_hold_stall.py with the proxy's toolchain and once under MSVC
// /fsanitize=address (x86). Hand-written 2026-12-05. SPDX-License-Identifier: GPL-3.0-or-later
//
// Case: fork #49's shape through route S (armed, taken, engaged): five fights taken in one frame, the server plays the
// first three about 1 s each and never starts the 4th. Before 5257 the hold's outer bound dropped the 4th 88 s after its
// take and route S disarmed then; with 5257 the stalled-queue bound drops it 22 s after the 3rd's end, route S's line names
// that bound, and route S disarms as one (the 5th released, the Combat bit back, one report route-s-watchdog), as for the
// outer bound. The glue registers RS::HoldWatchdogBound as the hold's bound sink (proxy_route_s.cpp Init); this test does
// the same after the stand-ins' Fresh. Built with /DVP5257_OLD_API (the failing-first run against the sources before
// 5257) the checks that name 5257's new functions are left out and the plain sink stays.
// Exit code 0 when every check passes, 1 otherwise; "--expect-fail" adds one check that must fail.
#include "proxy_route_s.h"
#include "proxy_combat_hold.h"
#include "proxy_sound_exec.h"
#include "proxy_effect_player.h"
#include "vp_trigger.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace RS = ProxyRouteS;
namespace CH = ProxyCombatHold;
namespace SE = ProxySoundExec;
namespace EP = ProxyEffectPlayer;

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
// 5238: a check that names a function 5238 added (left out of the failing-first build against the old sources)
#ifdef VP5238_OLD_API
#define CHECK_NEW(x) ((void)0)
#else
#define CHECK_NEW(x) CHECK(x)
#endif

// ---- sinks -----------------------------------------------------------------------------------------------------------
std::string g_log;
std::vector<std::string> g_lines;
int g_loud = 0;
int g_reports = 0;          // route S's report sink (the one D118 report)
int g_partReportsDirect = 0;  // a part's report that did NOT go through route S (must stay 0)
std::string g_reportCheck, g_reportLine;
void LogSink(const char* line, bool loud)
{
	g_log += line;
	g_log += "\n";
	g_lines.push_back(line);
	if (loud) ++g_loud;
	if (g_verbose) printf("    log%s: %s\n", loud ? " LOUD" : "", line);
}
void ReportSink(const char* check, const char* line)
{
	++g_reports;
	g_reportCheck = check;
	g_reportLine = line;
}
bool LogHas(const char* s) { return g_log.find(s) != std::string::npos; }
int LinesWith(const char* s)
{
	int n = 0;
	for (size_t i = 0; i < g_lines.size(); ++i) n += g_lines[i].find(s) != std::string::npos ? 1 : 0;
	return n;
}
void HoldReport(const char* check, const char* line) { RS::PartReport(RS::kHold, check, line); }

volatile LONG g_now = 1000;
DWORD Clock() { return (DWORD)g_now; }
// 4740: the sound executor's clock with a GetTickCount tick that comes inside its Step: every read after the first of a
// Step returns g_now + g_seTickInStep (0 = the shared clock).
DWORD g_seTickInStep = 0;
int g_seReads = 0;
DWORD SeClock() { return g_seReads++ == 0 ? (DWORD)g_now : (DWORD)g_now + g_seTickInStep; }

// ---- the fake queue B (combat_hold_test.cpp's, reduced) -------------------------------------------------------------
const DWORD kHalfBytes = 1u << 20;
BYTE* g_page = NULL;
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
	g_page = static_cast<BYTE*>(VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	*IndexWord() = 1;
	InitializeCriticalSection(QCs());
	Flip() = 1;
	BYTE* w = Q() + 0x10;
	BYTE* d = Q();
	*reinterpret_cast<DWORD*>(w + 4) = *reinterpret_cast<DWORD*>(w + 8) = (DWORD)(ULONG_PTR)g_halves[1];
	*reinterpret_cast<DWORD*>(d + 4) = *reinterpret_cast<DWORD*>(d + 8) = (DWORD)(ULONG_PTR)g_halves[0];
}

CH::Target HoldTarget(bool good)
{
	CH::Target t;
	memset(&t, 0, sizeof(t));
	t.build = good ? kVpExeBuild4390913 : kVpExeBuildUnknown;
	t.stamp = good ? 0 : 0x12345678u;
	t.qbIndex = (ULONG_PTR)IndexWord();
	t.qbBuf = (ULONG_PTR)Buffers();
	return t;
}

// A visualised RunCombatSim record posted as the EXE's handler does, then the carried call's take.
void Fight(uint32_t id, DWORD unit)
{
	const DWORD size = CH::kRecSizeRun;
	EnterCriticalSection(QCs());
	BYTE* r = reinterpret_cast<BYTE*>((ULONG_PTR)End(true));
	memset(r, 0, size);
	*reinterpret_cast<DWORD*>(r) = size;
	*reinterpret_cast<DWORD*>(r + 4) = CH::kRecTypeRun;
	const DWORD keys[10] = {100 + unit, 200 + unit, 0, unit, 1, unit + 1, 0xFFFFFFFFu, 0, 0xFFFFFFFFu, 0};
	memcpy(r + CH::kRecOffKeys, keys, sizeof(keys));
	*reinterpret_cast<DWORD*>(r + 0x40) = 0x11;
	*reinterpret_cast<DWORD*>(r + CH::kRecOffId) = id;
	r[CH::kRecOffVisualise] = 1;
	End(true) = End(true) + size;
	LeaveCriticalSection(QCs());
	CH::AfterCombatCall(id);
}

// ---- the trigger section and the server's part of R9 ------------------------------------------------------------------
std::vector<uint8_t> g_sec;
void* Sec() { return &g_sec[0]; }
int64_t g_frame = 100;     // the frame shown
uint32_t g_gen = 0;

void ServerInit(bool ask)
{
	g_gen = VPTRIG_SERVER(Sec())->generation + 1;
	VPTrigInit(Sec(), g_gen, 4242);
	if (ask) VPTrigAskRouteS(Sec());
}
// The server writes an OwnerEnd only when its generation's answer is ARMED (R9); returns whether it wrote.
bool ServerOwnerEnd(uint32_t owner)
{
	if (VPTrigRouteSAnswer(Sec(), NULL, NULL) != VPTRIG_ROUTES_ARMED) return false;
	VPTrigRecord r;
	memset(&r, 0, sizeof(r));
	r.frameId = g_frame + 1;
	r.version = (uint16_t)VPTRIG_VERSION;
	r.kind = VPTRIG_OWNER_END;
	r.reason = VPTRIG_END_NATURAL;
	r.flags = VPTRIG_FLAG_PLAYED;
	r.owner = owner;
	r.fightSeq = owner;
	r.player = 0;
	r.unit = 1;
	r.figure = -1;
	r.instance = 0;
	return VPTrigWrite(Sec(), r);
}

// The server starts a fight: its first record (a sound start; the script name is not known to the mock: counted
// unknown script, the start is taken all the same).
bool ServerStart(uint32_t owner)
{
	if (VPTrigRouteSAnswer(Sec(), NULL, NULL) != VPTRIG_ROUTES_ARMED) return false;
	VPTrigRecord r;
	memset(&r, 0, sizeof(r));
	r.frameId = g_frame + 1;
	r.version = (uint16_t)VPTRIG_VERSION;
	r.kind = VPTRIG_SOUND_START;
	r.owner = owner;
	r.fightSeq = owner;
	r.unit = 1;
	r.figure = 0;
	r.handle = owner;
	r.instance = 1;
	return VPTrigWrite(Sec(), r);
}

// The server stops one of a fight's sounds (a SoundStop record, as the emitter sends for a clip's loop).
bool ServerSoundStop(uint32_t owner, uint32_t handle)
{
	if (VPTrigRouteSAnswer(Sec(), NULL, NULL) != VPTRIG_ROUTES_ARMED) return false;
	VPTrigRecord r;
	memset(&r, 0, sizeof(r));
	r.frameId = g_frame + 1;
	r.version = (uint16_t)VPTRIG_VERSION;
	r.kind = VPTRIG_SOUND_STOP;
	r.owner = owner;
	r.fightSeq = owner;
	r.unit = 1;
	r.figure = 0;
	r.handle = handle;
	r.instance = 1;
	return VPTrigWrite(Sec(), r);
}

// ---- the parts' stand-ins -----------------------------------------------------------------------------------------------
int g_soundA = 0;
int MockScript(void*, const char*) { return 1; }
void* MockPlay(void*, int, const float*) { return &g_soundA; }
bool MockLive(void*, void*, int) { return true; }
void MockStop(void*, void*) {}
bool MockPost(void*, EP::PostKind, const void*) { return true; }

int g_refuse = -1;            // the part whose arm refuses
int g_refuse2 = -1;           // a second one
bool g_soundNoAttach = false;   // the sound executor's section cannot be mapped: it never attaches
bool g_soundStalled = false;    // attached, but its frame step stops running (the executor "stops answering")
bool g_wantSound = false, g_wantEffect = false;
volatile LONG* g_field = NULL;  // the app's DisableSystems mask

bool Arm(void*, int part)
{
	if (part == RS::kHold) return CH::Arm(HoldTarget(g_refuse != RS::kHold));
	if (part == g_refuse || part == g_refuse2)
	{
		RS::PartReport(part, part == RS::kSound ? "sound-exec-bind" : "effect-player-bind",
		               "the stand-in's binding refused (as AudioOfExe / PosterOfExe on a build without its rows)");
		return false;
	}
	if (part == RS::kSound) g_wantSound = true;
	if (part == RS::kEffect) g_wantEffect = true;
	return true;
}
bool Answering(void*, int part)
{
	if (part == RS::kHold) return CH::CurrentState() == CH::kActive;
	if (part == RS::kSound) return SE::Attached();
	return EP::Attached();
}
void Disarm(void*, int part)
{
	if (part == RS::kHold) CH::Disarm();
	if (part == RS::kSound) g_wantSound = false;
	if (part == RS::kEffect) g_wantEffect = false;
}
void Release(void*) { CH::ReleaseAll(); }
bool Combat(void*, bool off, char* text, size_t cap) { return RS::CombatBit((ULONG_PTR)g_field, off, text, cap); }
#ifndef VP5238_OLD_API
bool CombatCheck(void*, char* text, size_t cap) { return RS::CombatCheck((ULONG_PTR)g_field, text, cap); }
void TakeGate(void*, bool open) { CH::SetTakeGate(open); }
#endif

// 5238: the stand-in server's units renderer is open (UnitsHost::beginHead passes): only then does it poll the shell's
// answer and decide (SectionSink::pollRouteS: ARMED -> TAKEN_YES; NOT_ARMED or DISARMED -> REFUSED). Off = a load's
// seconds before the units pre-check and the drawing renderer are done (fork #55: 5-6 s after the proxy armed).
bool g_serverReady = true;
void ServerPoll()
{
	VPTrigServer* s = VPTRIG_SERVER(Sec());
	if (!g_serverReady || s->magic != VPTRIG_MAGIC || s->routeSAsk == 0 || s->routeSAsk != s->generation) return;
	const uint32_t st = VPTrigRouteSAnswer(Sec(), NULL, NULL);
	if (s->routeSTaken == VPTRIG_TAKEN_UNDECIDED)
	{
		if (st == VPTRIG_ROUTES_ARMED) s->routeSTaken = VPTRIG_TAKEN_YES;
		else if (st == VPTRIG_ROUTES_NOT_ARMED || st == VPTRIG_ROUTES_DISARMED) s->routeSTaken = VPTRIG_TAKEN_REFUSED;
	}
	else if (s->routeSTaken == VPTRIG_TAKEN_YES && (st == VPTRIG_ROUTES_NOT_ARMED || st == VPTRIG_ROUTES_DISARMED))
		s->routeSTaken = VPTRIG_TAKEN_REFUSED;
}

uint32_t g_pubGen = 0, g_pubState = 0, g_pubParts = 0;
// One EXE frame: the bridge's chain (the hold's drop, the sound executor, the effect player, route S) and the glue's
// section steps (proxy_route_s.cpp FrameHook).
void Frame()
{
	++g_frame;
	CH::OnFrame();
	SE::Audio a = {NULL, MockScript, MockPlay, MockLive, MockStop};
	if (g_wantSound && !SE::Attached() && !g_soundNoAttach) SE::Attach(Sec(), 77, a);
	if (!g_wantSound && SE::Attached()) SE::Detach();
	g_seReads = 0;
	if (SE::Attached() && !g_soundStalled) SE::Step(g_frame);
	EP::Poster p = {NULL, MockPost};
	if (g_wantEffect && !EP::Attached()) EP::Attach(Sec(), p);
	if (!g_wantEffect && EP::Attached()) EP::Detach();
	if (EP::Attached()) EP::Step(g_frame);
	const VPTrigServer* s = VPTRIG_SERVER(Sec());
	if (s->magic == VPTRIG_MAGIC && s->routeSAsk != 0 && s->routeSAsk == s->generation)
	{
		RS::Ask(s->generation);
		RS::ServerDecision(s->routeSTaken);
		RS::Step();
		const uint32_t st = RS::AnswerState();
		if (st != 0 && (s->generation != g_pubGen || st != g_pubState || RS::AnswerParts() != g_pubParts))
		{
			VPTrigPublishRouteS(Sec(), s->generation, st, RS::AnswerParts(), RS::SteamBuild());
			g_pubGen = s->generation;
			g_pubState = st;
			g_pubParts = RS::AnswerParts();
		}
	}
	else
	{
#ifndef VP5238_OLD_API
		RS::ServerDecision(VPTRIG_TAKEN_UNDECIDED);   // 5238: the glue's FrameHook, no question for the live generation
#endif
		RS::Step();
	}
	if (RS::CurrentState() == RS::kArmed) RS::CombatKeepOff((ULONG_PTR)g_field);
	ServerPoll();   // the server's frame (its own thread in the product): it sees this frame's answer
	InterlockedExchangeAdd(&g_now, 33);
}
void Frames(int n)
{
	for (int i = 0; i < n; ++i) Frame();
}

// config.ini masks: the product's keys off (0368's list: Combat, Particle, Projectile on = bits 0x3800 set), and the same
// with the player's Combat key off
const DWORD kIniOn = 0xFFEC3F67u;
const DWORD kIniOff = kIniOn & ~0x800u;

void Fresh(DWORD ini = kIniOn, DWORD field = kIniOn, bool supported = true)
{
	CH::Test::Reset();
	SE::Test::Reset();
	EP::Test::Reset();
	RS::Test::Reset();
	g_log.clear();
	g_lines.clear();
	g_loud = 0;
	g_reports = 0;
	g_partReportsDirect = 0;
	g_reportCheck.clear();
	g_reportLine.clear();
	g_now = 1000;
	g_frame = 100;
	g_refuse = g_refuse2 = -1;
	g_soundNoAttach = g_soundStalled = false;
	g_wantSound = g_wantEffect = false;
	g_pubGen = g_pubState = g_pubParts = 0;
	g_serverReady = true;
	SetUpQueue();
	CH::SetSinks(LogSink, HoldReport);
	CH::Test::SetClock(Clock);
	CH::SetWatchdogSink(RS::HoldWatchdog);
	g_seTickInStep = 0;
	g_seReads = 0;
	SE::SetSinks(LogSink, CH::OwnerEnd, SeClock);
	SE::SetFightStartSink(CH::FightStarted);   // 4783: the server's start of each fight (glue: ProxySoundExec::Init)
	EP::SetSinks(LogSink, Clock);
	RS::SetSinks(LogSink, ReportSink, Clock);
#ifdef VP5238_OLD_API
	RS::Parts parts = {NULL, Arm, Answering, Disarm, Release, Combat};
#else
	RS::Parts parts = {NULL, Arm, Answering, Disarm, Release, Combat, CombatCheck, TakeGate};
#endif
	RS::Configure(parts, supported ? 4390913u : 0u, supported ? "Steam build 4390913 (test)" : "an unknown build (test)",
	              supported);
	RS::SetIniMask(1, ini);
	*g_field = (LONG)field;
	g_sec.assign(VPTRIG_SECTION_BYTES, 0);
	g_gen = 0;
}

uint32_t Answer(uint32_t* parts = NULL, uint32_t* build = NULL) { return VPTrigRouteSAnswer(Sec(), parts, build); }

#ifdef VP5257_OLD_API
#define CHECK_5257(x) ((void)0)
#else
#define CHECK_5257(x) CHECK(x)
#endif

// ---- the case --------------------------------------------------------------------------------------------------------
void Fresh5257()
{
	Fresh();
#ifndef VP5257_OLD_API
	CH::SetWatchdogBoundSink(RS::HoldWatchdogBound);   // as the glue (proxy_route_s.cpp Init)
#endif
}

void CaseForkShapeThroughRouteS()
{
	Fresh5257();
	ServerInit(true);
	Frames(3);   // 5238: armed (2), taken by the server at that frame's end, engaged (3)
	CHECK(RS::CurrentState() == RS::kArmed && ((DWORD)*g_field & 0x800u) == 0);
	const uint32_t ids[5] = {146633, 146647, 146666, 146681, 146717};
	for (int k = 0; k < 5; ++k) Fight(ids[k], 10 + k);   // five takes in one frame: queue positions 0-4
	CHECK(CH::Test::Takes() == 5 && CH::Test::Held() == 5);
	const DWORD t0 = (DWORD)g_now;
	for (int k = 0; k < 3; ++k)
	{
		CHECK(ServerStart(ids[k]));
		Frames(30);   // about 1 s
		CHECK(ServerOwnerEnd(ids[k]));
		Frames(2);
	}
	CHECK(CH::Test::DropsEnd() == 3 && CH::Test::Held() == 2 && RS::CurrentState() == RS::kArmed);
	const DWORD tEnd = (DWORD)g_now;
	while (RS::CurrentState() == RS::kArmed && (DWORD)g_now - t0 < 120000) Frame();
	const DWORD waited = (DWORD)g_now - tEnd, afterTake = (DWORD)g_now - t0;
	if (g_verbose)
		printf("    route S disarmed %lu ms after the 3rd end, %lu ms after the takes\n", (unsigned long)waited,
		       (unsigned long)afterTake);
	// before 5257: 88 s after the takes; 5257: 22 s after the 3rd hold's drop (the frame after its OwnerEnd)
	CHECK(RS::CurrentState() == RS::kDisarmed && waited >= 21900 && waited < 22200 && afterTake < 26000);
	CHECK(CH::Test::DropsWatchdog() == 1 && CH::Test::DropsOuter() == 0 && RS::Test::Watchdogs() == 1);
	CHECK_5257(CH::Test::DropsStalled() == 1);
	CHECK(LogHas("LOUD: combat hold: drop id 146681 by the stalled-queue bound (never started by the server; no hold "
	             "started or ended for 22"));
	CHECK(LogHas("fight event id 146681 after 2") &&
	      LogHas("(never started, the stalled-queue bound: no hold started or ended for 22"));
	CHECK(LinesWith("LOUD: route S: DISARMED as one") == 1 && g_reports == 1 && g_reportCheck == "route-s-watchdog");
	CHECK(*g_field == (LONG)kIniOn);   // the Combat bit back as found
	Frames(2);
	CHECK(CH::Test::Held() == 0 && CH::Test::Released() == 1 && CH::Test::DropsWatchdog() == 1);   // 146717 released
	Frames(800);
	CHECK(RS::Test::Watchdogs() == 1 && g_reports == 1 && RS::CurrentState() == RS::kDisarmed);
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
	g_field = static_cast<volatile LONG*>(VirtualAlloc(NULL, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	CaseForkShapeThroughRouteS();
	if (expectFail) CHECK(!"the runner's negative test: this check must fail");
	printf("route_s_stall_test: %d/%d checks passed\n", g_pass, g_pass + g_fail);
	return g_fail ? 1 : 0;
}
