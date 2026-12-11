// proxy_brief_movement.cpp - [Extras] ExperimentBriefMovement (ticket 5213, epic 0455 X9); the rule and why it sits here:
// proxy_brief_movement.h. Own code (GPL-3.0-or-later). The hand-written hook ProxyHook_ICvUnitInfo1_GetMoveRate (the
// generator, proxy/gen/gen_runtime.py, finds it by name) calls the generated forwarder and applies Cap to the answer.
// Built offline for the unit test with VP_BRIEF_MOVEMENT_OFFLINE (proxy/tests/brief_movement): the rule, the counters
// and the switch, without the hook.
#include "proxy_brief_movement.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <float.h>

namespace ProxyRtInt  // proxy_rt_internal.h (declared here so that the offline unit test needs no generated header)
{
void Log(const char* fmt, ...);
}

namespace ProxyBriefMovement
{
namespace
{
volatile LONG g_on = 0;
volatile LONG g_calls = 0, g_capped = 0, g_air = 0, g_short = 0;

bool Finite(float v) { return _finite((double)v) != 0; }
}  // namespace

bool Cap(Rate& r, float cap)
{
	if (!Finite(cap) || cap <= 0.0f) return false;
	if (!Finite(r.total) || r.total <= cap) return false;   // already short, or nothing to scale (NaN, inf, <= 0)
	const float f = cap / r.total;
	r.total = cap;
	r.easeIn *= f;
	r.easeOut *= f;
	r.individualOffset *= f;
	r.rowOffset *= f;
	return true;
}

void Configure(bool on) { InterlockedExchange(&g_on, on ? 1 : 0); }
bool On() { return g_on != 0; }

void Count(int kind)
{
	InterlockedIncrement(&g_calls);
	if (kind == 0) InterlockedIncrement(&g_capped);
	else if (kind == 1) InterlockedIncrement(&g_air);
	else InterlockedIncrement(&g_short);
}

Counters Read()
{
	Counters c;
	c.calls = g_calls;
	c.capped = g_capped;
	c.air = g_air;
	c.short_ = g_short;
	return c;
}

void CountersText(char* out, unsigned cap)
{
	if (!out || !cap) return;
	const Counters c = Read();
	_snprintf(out, cap, "brief movement: %s, calls %ld, capped %ld, air %ld, already short %ld", On() ? "on" : "off",
	          c.calls, c.capped, c.air, c.short_);
	out[cap - 1] = 0;
}
}  // namespace ProxyBriefMovement

#ifndef VP_BRIEF_MOVEMENT_OFFLINE
#include "proxy_rt_internal.h"
#include "proxy_ifaces.gen.h"
#include <stddef.h>

// The rule's Rate must be the DLL's UnitMoveRate field for field (the copy below relies on it).
typedef char BriefMovementSizeCheck[sizeof(UnitMoveRate) == sizeof(ProxyBriefMovement::Rate) ? 1 : -1];
typedef char BriefMovementOffsetCheck[(offsetof(UnitMoveRate, m_fTotalMoveRate) == offsetof(ProxyBriefMovement::Rate, total) &&
                                       offsetof(UnitMoveRate, m_fEaseIn) == offsetof(ProxyBriefMovement::Rate, easeIn) &&
                                       offsetof(UnitMoveRate, m_fEaseOut) == offsetof(ProxyBriefMovement::Rate, easeOut) &&
                                       offsetof(UnitMoveRate, m_fIndividualOffset) ==
                                           offsetof(ProxyBriefMovement::Rate, individualOffset) &&
                                       offsetof(UnitMoveRate, m_fRowOffset) == offsetof(ProxyBriefMovement::Rate, rowOffset) &&
                                       offsetof(UnitMoveRate, m_fCurveRoll) == offsetof(ProxyBriefMovement::Rate, curveRoll) &&
                                       offsetof(UnitMoveRate, m_iPathSubdivision) ==
                                           offsetof(ProxyBriefMovement::Rate, pathSubdivision))
                                          ? 1
                                          : -1];

namespace
{
volatile LONG g_logged = 0;  // the first 40 calls while on are logged one by one (the go/no-go's record), then every 500th
}

// ICvUnitInfo1::GetMoveRate (slot 6, engine -> DLL; the EXE's GameplayUnitMoved and GameplayUnitRebased call it per walk
// [C tools/ifcat/evidence/5302/call-sites.tsv]). Off: the generated body unchanged. On: the DLL's answer, capped by
// ProxyBriefMovement::Cap unless the unit is an air unit (one more call, GetDomainType, only while on).
UnitMoveRate ProxyHook_ICvUnitInfo1_GetMoveRate(const Proxy_ICvUnitInfo1& self, int numHexes)
{
	UnitMoveRate r = ProxyFwd_ICvUnitInfo1_GetMoveRate(self, numHexes);
	if (!ProxyBriefMovement::On()) return r;
	const int domain = self.GetDomainType();
	ProxyBriefMovement::Rate rate;
	memcpy(&rate, &r, sizeof(rate));
	const float before = rate.total;
	int kind = 2;
	if (domain == ProxyBriefMovement::kDomainAir) kind = 1;
	else if (ProxyBriefMovement::Cap(rate, ProxyBriefMovement::kCapSeconds))
	{
		kind = 0;
		memcpy(&r, &rate, sizeof(r));
	}
	ProxyBriefMovement::Count(kind);
	const LONG n = InterlockedIncrement(&g_logged);
	if (n <= 40 || n % 500 == 0)
		ProxyRtInt::Log("brief movement: GetMoveRate(%d) domain %d: total %.3f s -> %.3f s (%s; call %ld)", numHexes, domain,
		                (double)before, (double)rate.total,
		                kind == 0 ? "capped" : kind == 1 ? "air: the game's rate" : "already short", (long)n);
	return r;
}
#endif  // VP_BRIEF_MOVEMENT_OFFLINE
