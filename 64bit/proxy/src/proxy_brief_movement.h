// proxy_brief_movement.h - [Extras] ExperimentBriefMovement (ticket 5213, epic 0455 X9): the proxy caps the DLL's answer
// to the EXE's ICvUnitInfo1::GetMoveRate so that a unit's walk lasts at most kCapSeconds. Own code (GPL-3.0-or-later).
//
// Why here [C, research/05 extras-units.md 4991.1]: the EXE's GameplayUnitMoved (and GameplayUnitRebased) calls
// GetMoveRate(numHexes) on the walking unit's info and times the walk by the answer (a UnitMoveRate, 28 bytes, filled by
// the DLL from the MovementRates table); nothing in the DLL's game state reads it (display only). So a capped answer
// shortens the EXE's own walk (its per-frame positions, its queue hold) with no EXE byte and no DLL change, and the
// server, which draws a walking unit at the EXE's newest position (mode exe), follows it: D242 holds by construction.
//
// The rule (Cap): with the extra in effect and a unit that is not an air unit, an answer whose total time is above the
// cap is scaled by one factor f = cap / total: the total becomes the cap, the two ease times and the two offset times
// (IndividualOffset, RowOffset) are multiplied by f, so the walk keeps its shape at a faster pace; CurveRoll (not a
// time [I]: 0..1.5 in the table, independent of the total) and PathSubdivision are kept. An answer at or under the cap,
// a non-finite or non-positive total, and every air unit's answer (DOMAIN_AIR: the rebase rows; 4987 draws its own
// rebase flight) are returned as the DLL gave them.
#ifndef PROXY_BRIEF_MOVEMENT_H
#define PROXY_BRIEF_MOVEMENT_H

namespace ProxyBriefMovement
{
const float kCapSeconds = 0.5f;
const int kDomainAir = 1;  // DomainTypes DOMAIN_AIR (DOMAIN_SEA 0, DOMAIN_AIR 1, DOMAIN_LAND 2) [C CvEnums.h]

// The seven fields of the DLL's UnitMoveRate in its order (CvGameCoreDLLUtil/include/CvStructs.h; the hook checks the
// size and the offsets against the real struct at compile time).
struct Rate
{
	float total;            // m_fTotalMoveRate (the table's TotalTime)
	float easeIn;           // m_fEaseIn
	float easeOut;          // m_fEaseOut
	float individualOffset; // m_fIndividualOffset
	float rowOffset;        // m_fRowOffset
	float curveRoll;        // m_fCurveRoll (kept)
	int pathSubdivision;    // m_iPathSubdivision (kept)
};

// The rule above, on one answer. Returns true when it changed r (then r.total == cap). cap <= 0 or non-finite: no change.
bool Cap(Rate& r, float cap);

// Set once at the proxy's boot from the options in force (proxy_rt.cpp); until then, and in the off mode, the extra is
// off. on = Extra(ExperimentBriefMovement).on.
void Configure(bool on);
bool On();

// Counters (all calls since the start): calls seen while on, answers capped, air answers left, answers already short.
struct Counters
{
	long calls, capped, air, short_;
};
Counters Read();
// One line: "brief movement: on, calls C, capped K, air A, already short S" (snprintf semantics).
void CountersText(char* out, unsigned cap);
// For the unit test: counts one call by its outcome as the hook does (kind: 0 capped, 1 air, 2 already short).
void Count(int kind);
}  // namespace ProxyBriefMovement

#endif
