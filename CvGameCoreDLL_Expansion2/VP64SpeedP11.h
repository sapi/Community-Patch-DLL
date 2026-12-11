// VP64SpeedP11.h: the city-state bonus passes of CvMinorCivAI::DoSetBonus without their repeats, for the 64-bit
// build. Included by CvMinorCivAI.cpp only inside `#if defined(VP64_SPEED_P11)`; without the define the DLL is the DLL
// without this package.
//
// DoSetBonus adds a city-state's friendship or alliance yields one yield type at a time and runs a full
// CvCity::updateYield() (every workable plot's yield, then UpdateAllNonPlotYields) for every city of the major after
// each yield type: 17 full passes per city per call. Two kinds of repeat are left out, both exact:
//
// - The plot pass runs once per city per call (its first pass, the original updateYield). A plot's yield reads none of
//   the values the loop changes (the cities' CS base rates, their cached yields, special religion yields and happiness
//   delta, other plots' yields), so every later plot pass of the call finds every yield equal and does nothing.
// - A later non-plot pass is left out only when the city is at a fixed point: its previous non-plot pass in this call
//   left the three things such a pass writes (the cached yields, the special religion yields, the happiness delta)
//   unchanged, and the city's own bonus values for this yield type are 0, so its inputs are the same again. One pass
//   is not idempotent (the happiness delta and the special religion yields lag one pass), so a city that keeps moving
//   gets every pass, as before.
//
// Defines: VP64_SPEED_P11 (the passes above); VP64_SPEED_P11_VERIFY (every pass runs as the original; each pass the
// fast path would leave out is checked to change nothing, field by field, through VP64SpeedVerify.h: package P11.plot
// for left-out plot passes, P11.nonplot for left-out non-plot passes; P11.refusal counts the non-plot passes the fast
// path runs after the first, P11.first the first passes); VP64_SPEED_P11_SPOIL=<n> (with VERIFY: the n-th left-out
// pass of each kind is compared against a kept value off by one, which must show as a difference in its own row);
// VP64_SPEED_P11_SPOIL_EVERY=<n> (VERIFY off: every n-th left-out non-plot pass adds 100 to the city's food store and
// 100 to its owner's treasury, stored values that no later yield pass recomputes, so the change reaches the game by
// construction: a game the identity job must see as changed).
//
// Threads: all state is the call's own (a local object); the logger takes its own lock.
#pragma once
#ifndef VP64_SPEED_P11_H
#define VP64_SPEED_P11_H

#if defined(VP64_SPEED_P11)

#include <vector>
#if defined(VP64_SPEED_P11_VERIFY) || defined(VP64_SPEED_P11_SPOIL_EVERY)
#include "VP64SpeedVerify.h"
#endif

namespace VP64P11
{
	// the three things a non-plot pass writes, for one city
	struct NonPlotState
	{
		int aiStatic[NUM_YIELD_TYPES];
		int aiSpecial[NUM_YIELD_TYPES];
		int iHappinessDelta;

		void Take(const CvCity& kCity)
		{
			for (int i = 0; i < NUM_YIELD_TYPES; i++)
			{
				aiStatic[i] = kCity.GetStaticYield((YieldTypes)i);
				aiSpecial[i] = kCity.GetSpecialReligionYieldsTimes100((YieldTypes)i);
			}
			iHappinessDelta = kCity.getHappinessDelta();
		}

		bool operator==(const NonPlotState& o) const
		{
			if (iHappinessDelta != o.iHappinessDelta)
				return false;
			for (int i = 0; i < NUM_YIELD_TYPES; i++)
				if (aiStatic[i] != o.aiStatic[i] || aiSpecial[i] != o.aiSpecial[i])
					return false;
			return true;
		}
	};

#if defined(VP64_SPEED_P11_VERIFY)
	// Read-only access to CvCity's protected great-work yield cache in the verify build only, without touching
	// CvCity.h: an explicit template instantiation may name a member it has no access to (C++03 14.7.2/8), and the
	// friend it defines hands out the member pointer. Absent from every build without VP64_SPEED_P11_VERIFY.
	struct GwCacheTag
	{
		typedef std::vector<int> CvCity::* type;
		friend type VP64P11GwMember(GwCacheTag);
	};
	template <typename Tag, typename Tag::type M>
	struct MemberAccess
	{
		friend typename Tag::type VP64P11GwMember(Tag) { return M; }
	};
	template struct MemberAccess<GwCacheTag, &CvCity::m_GwYieldCache>;

	inline const std::vector<int>& GwYieldCache(const CvCity& kCity)
	{
		return kCity.*VP64P11GwMember(GwCacheTag());
	}

	// what a plot pass writes, for one city: every workable plot's yields (all types) and the city's terrain base
	// rates; and the great-work yield cache, the one fill-once cache a non-plot pass fills
	struct PlotState
	{
		std::vector<int> aiPlotYields;   // per workable plot the city owns: its plot index, then NUM_YIELD_TYPES yields
		int aiTerrain[NUM_YIELD_TYPES];
		std::vector<int> aiGwCache;

		void Take(const CvCity& kCity)
		{
			aiPlotYields.clear();
			for (int iI = 0; iI < kCity.GetNumWorkablePlots(); iI++)
			{
				CvPlot* pPlot = kCity.GetCityCitizens()->GetCityPlotFromIndex(iI);
				if (!pPlot || !pPlot->isEffectiveOwner(&kCity))
					continue;
				aiPlotYields.push_back(pPlot->GetPlotIndex());
				for (int i = 0; i < NUM_YIELD_TYPES; i++)
					aiPlotYields.push_back(pPlot->getYield((YieldTypes)i));
			}
			for (int i = 0; i < NUM_YIELD_TYPES; i++)
				aiTerrain[i] = kCity.GetBaseYieldRateFromTerrain((YieldTypes)i);
			aiGwCache = GwYieldCache(kCity);
		}
	};

	// one check per compared field kind: the first differing field (or none) of the left-out pass
	inline void CheckVec(const char* szPkg, const char* szSite, const int* pFast, size_t nFast, const int* pOrig,
	                     size_t nOrig, int iCity, int iPass)
	{
		if (nFast != nOrig)
		{
			VP64_SPEED_CHECK_K(szPkg, szSite, (long long)nFast, (long long)nOrig, iCity, iPass, -1, 0);
			return;
		}
		for (size_t i = 0; i < nFast; i++)
		{
			if (pFast[i] != pOrig[i])
			{
				VP64_SPEED_CHECK_K(szPkg, szSite, pFast[i], pOrig[i], iCity, iPass, (long long)i, 0);
				return;
			}
		}
		VP64_SPEED_CHECK_K(szPkg, szSite, 0, 0, iCity, iPass, 0, 0);
	}

	inline void CheckPlots(const PlotState& kFast, const PlotState& kOrig, int iCity, int iPass)
	{
		CheckVec("P11.plot", "plot yields", kFast.aiPlotYields.empty() ? NULL : &kFast.aiPlotYields[0],
		         kFast.aiPlotYields.size(), kOrig.aiPlotYields.empty() ? NULL : &kOrig.aiPlotYields[0],
		         kOrig.aiPlotYields.size(), iCity, iPass);
		CheckVec("P11.plot", "terrain base", kFast.aiTerrain, NUM_YIELD_TYPES, kOrig.aiTerrain, NUM_YIELD_TYPES, iCity,
		         iPass);
	}

	inline void CheckNonPlot(const NonPlotState& kFast, const NonPlotState& kOrig, const PlotState& kGwFast,
	                         const PlotState& kGwOrig, int iCity, int iPass)
	{
		CheckVec("P11.nonplot", "cached yields", kFast.aiStatic, NUM_YIELD_TYPES, kOrig.aiStatic, NUM_YIELD_TYPES,
		         iCity, iPass);
		CheckVec("P11.nonplot", "special religion yields", kFast.aiSpecial, NUM_YIELD_TYPES, kOrig.aiSpecial,
		         NUM_YIELD_TYPES, iCity, iPass);
		CheckVec("P11.nonplot", "happiness delta", &kFast.iHappinessDelta, 1, &kOrig.iHappinessDelta, 1, iCity, iPass);
		CheckVec("P11.nonplot", "great work cache", kGwFast.aiGwCache.empty() ? NULL : &kGwFast.aiGwCache[0],
		         kGwFast.aiGwCache.size(), kGwOrig.aiGwCache.empty() ? NULL : &kGwOrig.aiGwCache[0],
		         kGwOrig.aiGwCache.size(), iCity, iPass);
	}
#endif

	// the passes of one DoSetBonus call; cities are met in the same order in every yield type's loop
	class Passes
	{
	public:
		explicit Passes(int iNumCities) : m_iPos(0), m_iPass(0) { m_aCities.reserve(iNumCities); }

		// before each yield type's city loop
		void BeginYield() { m_iPos = 0; ++m_iPass; }

		// in place of pLoopCity->updateYield(); bRateChanged: this city's own bonus values for this yield are not 0
		void Pass(CvCity& kCity, bool bRateChanged)
		{
			City* pState = Slot(kCity);
			if (!pState->bSeen)
			{
				// first pass of the city in this call: the original, plots included
				pState->bSeen = true;
				pState->bClean = false;
#if defined(VP64_SPEED_P11_VERIFY)
				::vp64speed::Spoil("P11.first", ::vp64speed::Turn(), 0, false);
#endif
				kCity.updateYield();
				return;
			}

			const bool bSkipNonPlot = pState->bClean && !bRateChanged;
#if defined(VP64_SPEED_P11_VERIFY)
			// the original pass, with the left-out parts checked to change nothing
			PlotState kPlotFast;
			kPlotFast.Take(kCity);
			NonPlotState kNonFast;
			kNonFast.Take(kCity);
			// every left-out pass is one store in its row (the counters); with SPOIL the n-th one's kept value is off
#  if defined(VP64_SPEED_P11_SPOIL)
			const long long iSpoilAt = (long long)(VP64_SPEED_P11_SPOIL);
#  else
			const long long iSpoilAt = 0;
#  endif
			if (::vp64speed::Spoil("P11.plot", ::vp64speed::Turn(), iSpoilAt, false) && !kPlotFast.aiPlotYields.empty())
				kPlotFast.aiPlotYields[kPlotFast.aiPlotYields.size() - 1] += 1;
			if (bSkipNonPlot && ::vp64speed::Spoil("P11.nonplot", ::vp64speed::Turn(), iSpoilAt, false))
				kNonFast.aiStatic[YIELD_FOOD] += 1;
			if (!bSkipNonPlot)
				::vp64speed::Spoil("P11.refusal", ::vp64speed::Turn(), 0, false);
			kCity.updateYield();
			PlotState kPlotOrig;
			kPlotOrig.Take(kCity);
			NonPlotState kNonOrig;
			kNonOrig.Take(kCity);
			CheckPlots(kPlotFast, kPlotOrig, kCity.GetID(), m_iPass);
			if (bSkipNonPlot)
				CheckNonPlot(kNonFast, kNonOrig, kPlotFast, kPlotOrig, kCity.GetID(), m_iPass);
			else
				pState->bClean = (kNonFast == kNonOrig);
#else
			if (bSkipNonPlot)
			{
#  if defined(VP64_SPEED_P11_SPOIL_EVERY)
				// stored values no later pass recomputes: the city's food store and its owner's treasury
				if (VP64_SPEED_SPOIL_EVERY("P11.nonplot", VP64_SPEED_P11_SPOIL_EVERY))
				{
					kCity.changeFood(100);
					GET_PLAYER(kCity.getOwner()).GetTreasury()->ChangeGold(100);
				}
#  endif
				return;
			}
			NonPlotState kBefore;
			kBefore.Take(kCity);
			kCity.UpdateAllNonPlotYields(false);
			NonPlotState kAfter;
			kAfter.Take(kCity);
			pState->bClean = (kBefore == kAfter);
#endif
		}

	private:
		struct City
		{
			int iID;
			bool bSeen;
			bool bClean;
		};

		City* Slot(const CvCity& kCity)
		{
			const int iID = kCity.GetID();
			if (m_iPos < (int)m_aCities.size() && m_aCities[m_iPos].iID == iID)
				return &m_aCities[m_iPos++];
			// not the order of the first loop (no city is founded or lost inside the call; kept for safety): find it
			for (size_t i = 0; i < m_aCities.size(); i++)
				if (m_aCities[i].iID == iID)
					return &m_aCities[i];
			City c = { iID, false, false };
			m_aCities.push_back(c);
			m_iPos = (int)m_aCities.size();
			return &m_aCities.back();
		}

		std::vector<City> m_aCities;
		int m_iPos;
		int m_iPass;

		Passes(const Passes&);
		Passes& operator=(const Passes&);
	};
}

#endif // VP64_SPEED_P11

#endif // VP64_SPEED_P11_H
