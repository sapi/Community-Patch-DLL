// brief_movement_test.cpp - unit test of [Extras] ExperimentBriefMovement's rule (ticket 5213): ProxyBriefMovement::Cap,
// the switch and the counters of proxy/src/proxy_brief_movement.cpp, built with VP_BRIEF_MOVEMENT_OFFLINE (no hook, no
// generated header). Own code (GPL-3.0-or-later). Run by test_brief_movement.py; prints
// "brief_movement_test: P/N checks passed" and exits 0 only when all pass. --expect-fail adds one check that must fail
// (the program's own failure path).
#include "proxy_brief_movement.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <float.h>

namespace ProxyRtInt
{
void Log(const char*, ...) {}
}

namespace
{
int g_pass = 0, g_total = 0;
bool g_verbose = false;

void Check(bool ok, const char* what)
{
	++g_total;
	if (ok) ++g_pass;
	if (!ok) printf("FAIL line: %s\n", what);
	else if (g_verbose) printf("ok   %s\n", what);
}

bool Near(float a, float b) { return fabs((double)a - (double)b) <= 1e-5 * (1.0 + fabs((double)b)); }

ProxyBriefMovement::Rate R(float total, float in, float out, float ind, float row, float roll, int sub)
{
	ProxyBriefMovement::Rate r = {total, in, out, ind, row, roll, sub};
	return r;
}

void TestCap()
{
	using ProxyBriefMovement::Cap;
	using ProxyBriefMovement::Rate;
	const float cap = ProxyBriefMovement::kCapSeconds;
	Check(cap == 0.5f, "the cap is 0.5 s");

	// A plateau walk: 3.0 s total, eases 1.0 / 0.7, offsets 0.6 / 0.15, roll 1.5, subdivision 1: f = 1/6
	Rate r = R(3.0f, 1.0f, 0.7f, 0.6f, 0.15f, 1.5f, 1);
	Check(Cap(r, cap), "3.0 s: capped");
	Check(Near(r.total, 0.5f), "3.0 s: total 0.5");
	Check(Near(r.easeIn, 1.0f / 6) && Near(r.easeOut, 0.7f / 6), "3.0 s: the eases scaled by 1/6");
	Check(Near(r.individualOffset, 0.1f) && Near(r.rowOffset, 0.025f), "3.0 s: the offsets scaled by 1/6");
	Check(r.curveRoll == 1.5f && r.pathSubdivision == 1, "3.0 s: CurveRoll and PathSubdivision kept");
	Check(r.easeIn + r.easeOut <= r.total + 1e-6f, "3.0 s: the eases still fit in the total");

	// Just above the cap, at the cap, under it
	r = R(0.5001f, 0.2f, 0.2f, 0.0f, 0.0f, 0.0f, 0);
	Check(Cap(r, cap) && Near(r.total, 0.5f) && r.easeIn < 0.2f, "0.5001 s: capped");
	r = R(0.5f, 0.2f, 0.2f, 0.1f, 0.0f, 0.3f, 1);
	const Rate atCap = r;
	Check(!Cap(r, cap) && memcmp(&r, &atCap, sizeof(r)) == 0, "0.5 s: unchanged, byte for byte");
	r = R(0.25f, 0.1f, 0.1f, 0.0f, 0.0f, 0.0f, 1);
	const Rate under = r;
	Check(!Cap(r, cap) && memcmp(&r, &under, sizeof(r)) == 0, "0.25 s: unchanged");

	// The DLL's default rate (UnitMoveRate's constructor: total 1.0, everything else 0, subdivision 1)
	r = R(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1);
	Check(Cap(r, cap) && Near(r.total, 0.5f) && r.easeIn == 0.0f && r.pathSubdivision == 1, "default rate 1.0: capped");

	// Values that must pass through: zero, negative, NaN, infinity totals
	volatile float zero = 0.0f;   // volatile: MSVC refuses a constant division by zero
	const float nan = zero / zero;
	const float inf = 1.0f / zero;
	const float totals[] = {0.0f, -1.0f, nan, inf, -inf};
	for (int i = 0; i < 5; ++i)
	{
		r = R(totals[i], 0.3f, 0.3f, 0.1f, 0.1f, 0.2f, 2);
		Rate before = r;
		Check(!Cap(r, cap) && memcmp(&r, &before, sizeof(r)) == 0, "a zero, negative, NaN or infinite total passes unchanged");
	}

	// A bad cap changes nothing
	const float caps[] = {0.0f, -0.5f, nan, inf};
	for (int i = 0; i < 4; ++i)
	{
		r = R(3.0f, 1.0f, 0.7f, 0.6f, 0.15f, 1.5f, 1);
		Rate before = r;
		Check(!Cap(r, caps[i]) && memcmp(&r, &before, sizeof(r)) == 0, "a zero, negative, NaN or infinite cap changes nothing");
	}

	// Another cap value: the rule is the factor, not the constant
	r = R(2.0f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 1);
	Check(Cap(r, 1.0f) && Near(r.total, 1.0f) && Near(r.easeIn, 0.25f) && Near(r.easeOut, 0.25f), "cap 1.0 on 2.0 s: f = 0.5");

	// Every total of the table's range (0.5 .. 3.0 by 0.05) ends at most at the cap, with the eases' share kept
	bool all = true;
	for (int k = 0; k <= 50; ++k)
	{
		const float t = 0.5f + 0.05f * (float)k;
		r = R(t, 0.4f * t, 0.3f * t, 0.1f, 0.05f, 0.5f, 1);
		Cap(r, cap);
		if (r.total > cap + 1e-6f || !Near(r.easeIn / r.total, 0.4f) || !Near(r.easeOut / r.total, 0.3f) || r.curveRoll != 0.5f)
			all = false;
	}
	Check(all, "0.5 .. 3.0 s: every total at most 0.5, the eases' share of the total kept, the roll kept");
}

void TestSwitchAndCounters()
{
	using namespace ProxyBriefMovement;
	Check(!On(), "off until Configure (the boot)");
	Configure(true);
	Check(On(), "Configure(true): on");
	Configure(false);
	Check(!On(), "Configure(false): off");
	Configure(true);
	const Counters c0 = Read();
	Check(c0.calls == 0 && c0.capped == 0 && c0.air == 0 && c0.short_ == 0, "counters start at 0");
	Count(0);
	Count(0);
	Count(1);
	Count(2);
	const Counters c1 = Read();
	Check(c1.calls == 4 && c1.capped == 2 && c1.air == 1 && c1.short_ == 1, "counters: 4 calls, 2 capped, 1 air, 1 short");
	char line[160];
	CountersText(line, sizeof(line));
	Check(strcmp(line, "brief movement: on, calls 4, capped 2, air 1, already short 1") == 0, "the counters line");
	char tiny[8];
	CountersText(tiny, sizeof(tiny));
	Check(strlen(tiny) == 7 && strncmp(tiny, "brief m", 7) == 0, "the counters line cut to the buffer, NUL-terminated");
	CountersText(NULL, 10);
	CountersText(line, 0);
	Check(true, "NULL buffer and zero size accepted");
	Configure(false);
	CountersText(line, sizeof(line));
	Check(strncmp(line, "brief movement: off,", 20) == 0, "the counters line says off");
}
}  // namespace

int main(int argc, char** argv)
{
	bool expectFail = false;
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "--expect-fail") == 0) expectFail = true;
		if (strcmp(argv[i], "-v") == 0) g_verbose = true;
	}
	TestCap();
	TestSwitchAndCounters();
	if (expectFail) Check(false, "the injected failure (--expect-fail)");
	printf("brief_movement_test: %d/%d checks passed\n", g_pass, g_total);
	return g_pass == g_total ? 0 : 1;
}
