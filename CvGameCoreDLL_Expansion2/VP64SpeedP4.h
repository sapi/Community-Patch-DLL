// VP64SpeedP4.h: speed package P4 (epic 0562, ticket 5323), the tactical analysis map, for the 64-bit build.
// Included only by CvTacticalAnalysisMap.cpp, inside #if defined(VP64_SPEED_P4), after VP64SpeedVerify.h. With the
// define off nothing of it is seen and the DLL is the one without the package.
//
// TA4 + TA6, CvTacticalAnalysisMap::CalculateMilitaryStrengths: the original walks zone x player x unit and asks every
// unit's filters, strengths and plot distance once per zone. Here the city part stays zone by zone and the unit part
// is unit-major: every unit's own values (filters, domain, embarked, visibility, range bonus, citadel, both max
// strengths) are read once, and the per-pair part (zone type match, distance, the modifiers built from them) is
// applied per unit-zone pair exactly as before. Exact because every zone field the pass writes is an integer `+=`
// (unsigned fields wrap mod 2^32, the counts are ints: the order of the additions cannot change a total) and the
// per-unit values take no zone argument (NULL plots, const functions). TA6: a unit counts for a zone with a city when
// plotDistance(unit, city) <= iMaxDistance or when the unit stands in that zone; plotDistance is never smaller than
// |dyWrap(cityY - unitY)| (its x and z steps sum to minus the raw y step, whose size is at least the wrapped one), so
// only the city zones whose city row lies within iMaxDistance rows (wrapped when the map wraps in y) can pass the
// distance test; every one of those still gets the original plotDistance and test. The unit's own zone (every zone
// with the id of the unit's plot, with or without a city) is visited separately and never twice.
//
// TA5 + TA7, CvTacticalAnalysisMap::CreateDominanceZones: the std::set of non-city plots ordered by plot index becomes
// a byte per plot scanned upward from a cursor (the set's begin() is the lowest index left; plots are only taken out
// after the first loop, so the cursor never has to go back), the flood takes neighbours in the same direction order
// from the same stack: the same zones, ids and plot order. The id lookups inside the first loop read m_IdLookup
// directly (GetZoneByID's RefreshIfOutdated is a no-op there: the map was stamped this turn at the top). TA7: the
// closest-city call is skipped when the distance already sends the plot to the non-city zones; the distance call just
// before it ran the plots map's lazy Update on the same CvDistanceMapByPlots, so that map is never dirty at the
// skipped call, which is then a pure read. EstablishZoneNeighborhood: the zone of every plot is looked up once (a
// sorted copy of m_IdLookup) instead of GetZoneByID four to six times per plot; a pair inside one zone is skipped
// (both AddNeighboringZone calls return at once for their own id); the neighbour lists come out in the same order.
//
// Defines: VP64_SPEED_P4 (the fast paths); VP64_SPEED_P4_VERIFY (the original runs next to every fast pass, every zone
// field, plot zone id, id lookup and neighbour list is compared through VP64SpeedVerify.h, package P4, and the original
// result is played); VP64_SPEED_P4_SPOIL=<n> and VP64_SPEED_P4_SPOIL_EVERY=<n> (negative controls: the n-th, or every
// n-th, stored fast result made wrong: a zone's friendly melee strength +1000, a new zone's plot count +1, a neighbour
// list given the unknown zone 0); VP64_SPEED_P4_STATS (the coverage counters only). Counters and checks exist only in a
// statistics build (STATS, VERIFY, SPOIL or SPOIL_EVERY); VP64_SPEED_P4 alone writes no file and takes no lock.
// VP64_SPEED_P4_TEST_WRAPY (test only, with STATS): TA6's y-wrap row branch on every map (a superset of the rows on a
// map that does not wrap in y; the game must stay the original's), for coverage where no y-wrapping map is at hand.
// Counter rows in VP64SpeedTotals.csv (`checks` = the count): P4_TA4 strength passes, P4_TA4Z zones, P4_TA4U units
// read once, P4_TA4P unit-zone pairs added, P4_TA6D distances computed for row candidates, P4_TA6X city-zone pairs the
// rows never looked at; P4_TA5 zone builds, P4_TA5Z non-city zones flooded, P4_TA7 closest-city calls skipped;
// P4_TA5N neighbourhood passes, P4_TA5S same-zone pairs skipped.
//
// Threads: no static or global is added. Every value lives in locals of one call (rows, id copies, the per-plot zone
// index, the verify copies) or in the map object itself; the counters go through the kit's logger, which takes its own
// SRW lock. No hook is raised inside these passes.
#pragma once
#ifndef VP64_SPEED_P4_H
#define VP64_SPEED_P4_H

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#if defined(VP64_SPEED_P4_STATS) || defined(VP64_SPEED_P4_VERIFY) || defined(VP64_SPEED_P4_SPOIL) || defined(VP64_SPEED_P4_SPOIL_EVERY)
#define VP64_SPEED_P4_STATS_ON 1
#endif

#if defined(VP64_SPEED_P4_SPOIL)
#define VP64P4_SPOIL_NOW() VP64_SPEED_SPOIL_NOW("P4", VP64_SPEED_P4_SPOIL)
#elif defined(VP64_SPEED_P4_SPOIL_EVERY)
#define VP64P4_SPOIL_NOW() VP64_SPEED_SPOIL_EVERY("P4", VP64_SPEED_P4_SPOIL_EVERY)
#else
#define VP64P4_SPOIL_NOW() false
#endif

struct VP64P4
{
	// ---------------------------------------------------------------------------------------------------------------
	// counters (statistics builds only)
	static void Count(const char* szCounter, long long n)
	{
#if defined(VP64_SPEED_P4_STATS_ON)
		const int iTurn = ::vp64speed::Turn();
		::vp64speed::Guard g;
		::vp64speed::Log& kLog = ::vp64speed::Log::Get();
		kLog.Turn(iTurn);
		kLog.Package(szCounter).iChecks += n;
#else
		(void)szCounter;
		(void)n;
#endif
	}

	// ---------------------------------------------------------------------------------------------------------------
	// zone id -> zone index, as GetZoneByID resolves it (m_IdLookup), from a sorted copy
	typedef std::pair<int, int> IdIndex;
	struct ById
	{
		bool operator()(const IdIndex& a, const IdIndex& b) const { return a.first < b.first; }
	};

	static void SortedIds(const std::map<int, int>& kLookup, std::vector<IdIndex>& vIds)
	{
		vIds.assign(kLookup.begin(), kLookup.end());   // std::map iterates in key order
	}

	static int IndexOf(const std::vector<IdIndex>& vIds, int iID)
	{
		std::vector<IdIndex>::const_iterator it = std::lower_bound(vIds.begin(), vIds.end(), IdIndex(iID, 0), ById());
		return (it != vIds.end() && it->first == iID) ? it->second : -1;
	}

	// ---------------------------------------------------------------------------------------------------------------
	// TA4 + TA6
	struct SUnitData
	{
		CvUnit* pUnit;
		CvPlot* pPlot;
		DomainTypes eDomain;
		bool bCanAttackRanged;
		bool bEnemy;
		bool bFriendly;
		bool bKnown;           // the values below are read
		bool bEmbarked;
		bool bVisible;
		bool bRangeBonus;
		bool bIsInCitadel;
		int iUnitStrength;
		int iRangedStrength;
	};

	// the original's per-pair body (CalculateMilitaryStrengths, from the zone type test on), for one unit and one zone
	// that passed the distance or same-zone test; true when it added
	static bool AddPair(SUnitData& u, CvTacticalDominanceZone* pZone, int iPlotDistance, const std::vector<bool>& visible,
	                    int iCenterRadius, int iUnitStrengthMultiplier)
	{
		CvUnit* pLoopUnit = u.pUnit;
		CvPlot* pPlot = u.pPlot;
		bool bZoneTypeMatch =
					(u.eDomain == DOMAIN_AIR) ||
					(u.eDomain == DOMAIN_LAND && !pZone->IsWater()) ||
					(u.eDomain == DOMAIN_SEA && pZone->IsWater());

		if (!bZoneTypeMatch && !u.bCanAttackRanged)
			return false;

		if (!u.bKnown)
		{
			u.bKnown = true;
			u.iUnitStrength = pLoopUnit->GetMaxAttackStrength(NULL,NULL,NULL,true,true) * iUnitStrengthMultiplier;
			u.iRangedStrength = pLoopUnit->GetMaxRangedCombatStrength(NULL, /*pCity*/ NULL, true, NULL, NULL, true, true) * iUnitStrengthMultiplier;
			u.bEmbarked = pLoopUnit->isEmbarked();
			u.bVisible = visible[pPlot->GetPlotIndex()];
			u.bRangeBonus = (max(pLoopUnit->baseMoves(false), pLoopUnit->GetRange()) > 2);
			u.bIsInCitadel = TacticalAIHelpers::IsPlayerCitadel(pLoopUnit->plot(), pLoopUnit->getOwner());
		}

		int iUnitStrength = u.iUnitStrength;
		int iRangedStrength = u.iRangedStrength;

		bool bReducedStrength = u.bEmbarked || !u.bVisible || !bZoneTypeMatch;
		bool bDistanceBonus = (iPlotDistance <= iCenterRadius);

		int iModifier = 0;
		if (bReducedStrength)
			iModifier -= 50;
		if (u.bRangeBonus)
			iModifier += 50;
		if (bDistanceBonus)
			iModifier += 50;
		if (u.bIsInCitadel)
			iModifier += 100;

		iUnitStrength += (iUnitStrength*iModifier)/100;
		iRangedStrength += (iRangedStrength*iModifier)/100;

		if (u.bEnemy)
		{
			if (u.eDomain == DOMAIN_SEA)
			{
				pZone->AddEnemyNavalStrength(iUnitStrength);
				pZone->AddEnemyNavalRangedStrength(iRangedStrength);
				pZone->AddEnemyNavalUnitCount(1);
			}
			else if (u.eDomain == DOMAIN_LAND)
			{
				pZone->AddEnemyMeleeStrength(iUnitStrength);
				pZone->AddEnemyRangedStrength(iRangedStrength);
				pZone->AddEnemyUnitCount(1);
			}
			else if (u.eDomain == DOMAIN_AIR)
			{
				if ( pPlot->isWater() )
					pZone->AddEnemyNavalRangedStrength(iRangedStrength);
				else
					pZone->AddEnemyRangedStrength(iRangedStrength);
			}
		}
		else if (u.bFriendly)
		{
			if (u.eDomain == DOMAIN_SEA)
			{
				pZone->AddFriendlyNavalStrength(iUnitStrength);
				pZone->AddFriendlyNavalRangedStrength(iRangedStrength);
				pZone->AddFriendlyNavalUnitCount(1);
			}
			else if (u.eDomain == DOMAIN_LAND)
			{
				pZone->AddFriendlyMeleeStrength(iUnitStrength);
				pZone->AddFriendlyRangedStrength(iRangedStrength);
				pZone->AddFriendlyUnitCount(1);
			}
			else if (u.eDomain == DOMAIN_AIR)
			{
				if ( pPlot->isWater() )
					pZone->AddFriendlyNavalRangedStrength(iRangedStrength);
				else
					pZone->AddFriendlyRangedStrength(iRangedStrength);
			}
		}
		else
		{
			pZone->AddNeutralStrength(iUnitStrength);
			pZone->AddNeutralUnitCount(1);
		}
		return true;
	}

	// CalculateMilitaryStrengths' result into vZones (the map's zones, or in a verify build a copy of them)
	static void Strengths(CvTacticalAnalysisMap& kMap, std::vector<CvTacticalDominanceZone>& vZones)
	{
		CvPlayer& thisPlayer = GET_PLAYER(kMap.m_ePlayer);
		TeamTypes eTeam = thisPlayer.getTeam();

		int iMaxDistance = (GC.getGame().getCurrentEra() + /*8*/ GD_INT_GET(AI_TACTICAL_RECRUIT_RANGE)) / 2;
		int iCenterRadius = 3;
		int iUnitStrengthMultiplier = 1;

		// the original's visibility table
		int iGridSize = GC.getMap().numPlots();
		std::vector<bool> visible(iGridSize, false);
		for (int i = 0; i < iGridSize; i++)
		{
			CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(i);
			if (pPlot->isVisible(eTeam))
			{
				visible[i] = true;
				if (pPlot->getTeam() != eTeam)
				{
					CvPlot** aNeighbors = GC.getMap().getNeighborsUnchecked(pPlot);
					for (int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
					{
						if (aNeighbors[iI])
							visible[aNeighbors[iI]->GetPlotIndex()] = true;
					}
				}
			}
		}

		// the cities' own strength, zone by zone as the original; each zone's city and city plot kept
		const int nZones = (int)vZones.size();
		std::vector<CvPlot*> vCityPlot(nZones, (CvPlot*)NULL);
		int nCityZones = 0;
		for (int iZ = 0; iZ < nZones; iZ++)
		{
			CvTacticalDominanceZone* pZone = &vZones[iZ];
			CvCity* pZoneCity = pZone->GetZoneCity();
			if (pZoneCity)
			{
				vCityPlot[iZ] = pZoneCity->plot();
				nCityZones++;

				int iCityHitPoints = pZoneCity->GetMaxHitPoints() - pZoneCity->getDamage();
				int iStrength = (pZoneCity->getStrengthValue() * iCityHitPoints) / pZoneCity->GetMaxHitPoints();

				if(pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY)
					pZone->AddFriendlyRangedStrength(iStrength);
				else if(pZone->GetTerritoryType() == TACTICAL_TERRITORY_ENEMY)
					pZone->AddEnemyRangedStrength(iStrength);
				else
					pZone->AddNeutralStrength(iStrength);
			}
		}

		// TA6: the city zones by the row of their city
		const CvMap& kGrid = GC.getMap();
		const int iH = kGrid.getGridHeight();
#if defined(VP64_SPEED_P4_TEST_WRAPY)
		// test only (ticket 5323 phase 2): the y-wrap row branch on any map. On a map that does not wrap in y it scans
		// a superset of the rows (a wrapped row difference is never larger than the raw one, which bounds plotDistance
		// from below), and every candidate still gets the original plotDistance and test: the result stays the same.
		const bool bWrapY = true;
#else
		const bool bWrapY = kGrid.isWrapY();
#endif
		std::vector<int> vRowStart(iH + 1, 0);
		for (int iZ = 0; iZ < nZones; iZ++)
			if (vCityPlot[iZ])
				vRowStart[vCityPlot[iZ]->getY() + 1]++;
		for (int iY = 0; iY < iH; iY++)
			vRowStart[iY + 1] += vRowStart[iY];
		std::vector<int> vRowZones(nCityZones > 0 ? nCityZones : 1, 0);
		{
			std::vector<int> vFill(vRowStart.begin(), vRowStart.end() - 1);
			for (int iZ = 0; iZ < nZones; iZ++)
				if (vCityPlot[iZ])
					vRowZones[vFill[vCityPlot[iZ]->getY()]++] = iZ;
		}

		// every zone with a given id (the unit's own zone may be any of them)
		std::vector<IdIndex> vIds(nZones);
		for (int iZ = 0; iZ < nZones; iZ++)
			vIds[iZ] = IdIndex(vZones[iZ].GetZoneID(), iZ);
		std::stable_sort(vIds.begin(), vIds.end(), ById());

		long long nUnits = 0, nPairs = 0, nDist = 0;

		// check all units in the world
		// ignore the barbarians here! do not base tactical decisions on transients
		for(int iPlayerLoop = 0; iPlayerLoop < MAX_CIV_PLAYERS; iPlayerLoop++)
		{
			CvPlayer& kPlayer = GET_PLAYER((PlayerTypes) iPlayerLoop);
			bool bEnemy = GET_TEAM(eTeam).isAtWar(kPlayer.getTeam());
			bool bFriendly =
				(eTeam == kPlayer.getTeam()) || //on the same team
				(thisPlayer.isMinorCiv() && thisPlayer.GetMinorCivAI()->IsAllies(kPlayer.GetID())) || //for minors also count their ally as friendly
				(thisPlayer.isMajorCiv() && thisPlayer.GetPlayersAtWarWith()==kPlayer.GetPlayersAtWarWith()); //for majors if we fight exactly the same enemies

			int iLoop;
			for(CvUnit* pLoopUnit = kPlayer.firstUnit(&iLoop); pLoopUnit != NULL; pLoopUnit = kPlayer.nextUnit(&iLoop))
			{
				if(pLoopUnit->isDelayedDeath())
					continue;

				if (!pLoopUnit->IsCombatUnit() && !pLoopUnit->IsCanAttackRanged())
					continue;

				CvPlot* pPlot = pLoopUnit->plot();
				if(!pPlot)
					continue;

				nUnits++;
				SUnitData u;
				u.pUnit = pLoopUnit;
				u.pPlot = pPlot;
				u.eDomain = pLoopUnit->getDomainType();
				u.bCanAttackRanged = pLoopUnit->IsCanAttackRanged();
				u.bEnemy = bEnemy;
				u.bFriendly = bFriendly;
				u.bKnown = false;
				u.bEmbarked = u.bVisible = u.bRangeBonus = u.bIsInCitadel = false;
				u.iUnitStrength = u.iRangedStrength = 0;

				const int iUnitZoneID = kMap.GetDominanceZoneID(pLoopUnit->plot()->GetPlotIndex());
				const int iUnitY = pPlot->getY();

				// the city zones within iMaxDistance rows: the original distance test
				int iRowLo = 0, iRowHi = -1;
				if (iMaxDistance >= 0)
				{
					if (bWrapY || iMaxDistance >= iH)
					{
						iRowLo = 0;
						iRowHi = iH - 1;
					}
					else
					{
						iRowLo = std::max(0, iUnitY - iMaxDistance);
						iRowHi = std::min(iH - 1, iUnitY + iMaxDistance);
					}
				}
				for (int iY = iRowLo; iY <= iRowHi; iY++)
				{
					if (bWrapY)
					{
						int iDY = wrapCoordDifference(iY - iUnitY, iH, true);
						if (iDY > iMaxDistance || -iDY > iMaxDistance)
							continue;
					}
					for (int iR = vRowStart[iY]; iR < vRowStart[iY + 1]; iR++)
					{
						const int iZ = vRowZones[iR];
						CvTacticalDominanceZone* pZone = &vZones[iZ];
						if (pZone->GetZoneID() == iUnitZoneID)
							continue; //the unit's own zone: below
						nDist++;
						int iPlotDistance = plotDistance(*pPlot, *vCityPlot[iZ]);
						if (iPlotDistance > iMaxDistance)
							continue; //unit is too far away and outside the zone
						if (AddPair(u, pZone, iPlotDistance, visible, iCenterRadius, iUnitStrengthMultiplier))
							nPairs++;
					}
				}

				// the zone(s) the unit stands in: always counted, distance to the city or zero without one
				std::vector<IdIndex>::const_iterator it = std::lower_bound(vIds.begin(), vIds.end(), IdIndex(iUnitZoneID, 0), ById());
				for (; it != vIds.end() && it->first == iUnitZoneID; ++it)
				{
					const int iZ = it->second;
					int iPlotDistance = vCityPlot[iZ] ? plotDistance(*pPlot, *vCityPlot[iZ]) : 0;
					if (AddPair(u, &vZones[iZ], iPlotDistance, visible, iCenterRadius, iUnitStrengthMultiplier))
						nPairs++;
				}
			}
		}

		for (int iZ = 0; iZ < nZones; iZ++)
		{
			if (VP64P4_SPOIL_NOW())
				vZones[iZ].AddFriendlyMeleeStrength(1000);
		}

#if defined(VP64_SPEED_P4_STATS_ON)
		Count("P4_TA4", 1);
		Count("P4_TA4Z", nZones);
		Count("P4_TA4U", nUnits);
		Count("P4_TA4P", nPairs);
		Count("P4_TA6D", nDist);
		Count("P4_TA6X", nUnits * (long long)nCityZones - nDist);
#else
		(void)nUnits;
		(void)nPairs;
		(void)nDist;
#endif
	}

	// ---------------------------------------------------------------------------------------------------------------
	// TA5 + TA7: CreateDominanceZones' result into the map's members
	static void CreateZones(CvTacticalAnalysisMap& kMap)
	{
		int iMaxZoneRadius = kMap.GetMaxZoneRadius();

		//important, set this first so that lookups don't get us into an infinite loop
		kMap.m_iLastUpdate = GC.getGame().getGameTurn();
		const int nPlots = GC.getMap().numPlots();
		kMap.m_vPlotZoneID = std::vector<int>( nPlots, 0 );
		kMap.m_vDominanceZones.clear();
		kMap.m_IdLookup.clear();

		//first create the unknown zone
		kMap.m_vDominanceZones.push_back( CvTacticalDominanceZone() );
		kMap.m_vDominanceZones[0].SetZoneID(0);
		kMap.m_IdLookup[0] = 0;

		//not all plots belong to a city: one byte per plot instead of the set ordered by plot index
		std::vector<char> vNonCity(nPlots, 0);
		long long nSkipped = 0, nFlooded = 0;

		TeamTypes eOurTeam = GET_PLAYER(kMap.m_ePlayer).getTeam();
		CvTacticalDominanceZone* pCurrentZone = NULL;

		for (int iI = 0; iI < nPlots; iI++)
		{
			CvPlot* pPlot = GC.getMap().plotByIndexUnchecked(iI);

			//some plot will be part of the "unknown zone"
			if (!pPlot->isRevealed(eOurTeam))
			{
				kMap.m_vPlotZoneID[iI] = 0;
				continue;
			}

			//is this plot close to a city?
			int iCityDistance = GC.getGame().GetClosestCityDistanceInPlots(pPlot);
			if (iCityDistance > iMaxZoneRadius)
			{
				//TA7: the distance decides; the call above already refreshed the plots map
				nSkipped++;
				vNonCity[iI] = 1;
				continue;
			}
			CvCity* pZoneCity = GC.getGame().GetClosestCityByPlots(pPlot);
			if (!pZoneCity)
			{
				vNonCity[iI] = 1;
				continue;
			}

			int iZoneID = pZoneCity->GetID();
			if (pPlot->isWater())
				iZoneID *= -1;

			//chances are it's the same zone as before
			if (!pCurrentZone || pCurrentZone->GetZoneID() != iZoneID)
			{
				pCurrentZone = ZoneByID(kMap, iZoneID);

				//still not found? then make a new one
				if (!pCurrentZone)
				{
					CvTacticalDominanceZone newZone;
					newZone.SetZoneID(iZoneID);
					newZone.SetZoneCity(pZoneCity);

					//this is actually tricky with lakes and islands ...
					newZone.SetAreaID(pPlot->getArea());

					if (pZoneCity->getTeam() == eOurTeam)
						newZone.SetTerritoryType(TACTICAL_TERRITORY_FRIENDLY);
					else if (GET_TEAM(eOurTeam).isAtWar(pZoneCity->getTeam()))
						newZone.SetTerritoryType(TACTICAL_TERRITORY_ENEMY);
					else
						newZone.SetTerritoryType(TACTICAL_TERRITORY_NEUTRAL);

					//make sure we can find it later
					kMap.m_IdLookup[iZoneID] = (int)kMap.m_vDominanceZones.size();
					kMap.m_vDominanceZones.push_back(newZone);

					pCurrentZone = &kMap.m_vDominanceZones.back();
				}
			}

			//the main thing ...
			kMap.m_vPlotZoneID[iI] = iZoneID;
			pCurrentZone->Extend(pPlot);
		}

		//now assign unique ids to all the little scraps of non-city zones; the lowest plot index left starts a zone
		int iNonCityBaseId = 100000; //should be safe
		int iCursor = 0;
		std::vector<CvPlot*> stack;
		while (true)
		{
			while (iCursor < nPlots && !vNonCity[iCursor])
				iCursor++;
			if (iCursor >= nPlots)
				break;

			stack.clear();
			stack.push_back(GC.getMap().plotByIndexUnchecked(iCursor));
			vNonCity[iCursor] = 0;
			nFlooded++;

			int newId = iNonCityBaseId++;
			if (stack.back()->isWater())
				newId *= -1;

			CvTacticalDominanceZone newZone;
			newZone.SetZoneID(newId);
			newZone.SetZoneCity(NULL);
			newZone.SetAreaID(stack.back()->getArea());
			newZone.SetTerritoryType(TACTICAL_TERRITORY_NEUTRAL);

			while (!stack.empty())
			{
				CvPlot* current = stack.back(); stack.pop_back();
				if (current == NULL)
					continue;
				newZone.Extend(current);
				kMap.m_vPlotZoneID[current->GetPlotIndex()] = newId;

				CvPlot** neighbors = GC.getMap().getNeighborsUnchecked(current);
				for (int i = 0; i < NUM_DIRECTION_TYPES; i++)
				{
					CvPlot* neighbor = neighbors[i];
					if (!neighbor)
						continue;

					//must be same area but do not create extra zones for small lakes or islands
					if (neighbor->getArea() == current->getArea() || neighbor->area()->getNumTiles()<4 || current->area()->getNumTiles()<4)
					{
						const int iN = neighbor->GetPlotIndex();
						if (vNonCity[iN])
						{
							stack.push_back(neighbor);
							vNonCity[iN] = 0;
						}
					}
				}
			}

			//make sure we can find it later
			kMap.m_IdLookup[newZone.GetZoneID()] = (int)kMap.m_vDominanceZones.size();
			kMap.m_vDominanceZones.push_back(newZone);
		}

		for (size_t iZ = 0; iZ < kMap.m_vDominanceZones.size(); iZ++)
		{
			if (VP64P4_SPOIL_NOW())
				kMap.m_vDominanceZones[iZ].m_iPlotCount += 1;
		}

#if defined(VP64_SPEED_P4_STATS_ON)
		Count("P4_TA5", 1);
		Count("P4_TA5Z", nFlooded);
		Count("P4_TA7", nSkipped);
#else
		(void)nSkipped;
		(void)nFlooded;
#endif
	}

	// GetZoneByID while the map is being built (RefreshIfOutdated is a no-op then: stamped this turn, sized)
	static CvTacticalDominanceZone* ZoneByID(CvTacticalAnalysisMap& kMap, int iID)
	{
		std::map<int, int>::iterator it = kMap.m_IdLookup.find(iID);
		if (it == kMap.m_IdLookup.end())
			return NULL;
		const int iIndex = it->second;
		if (iIndex < 0 || iIndex >= (int)kMap.m_vDominanceZones.size())
			return NULL;
		return &kMap.m_vDominanceZones[iIndex];
	}

	// ---------------------------------------------------------------------------------------------------------------
	// TA5, EstablishZoneNeighborhood
	static void Neighborhood(CvTacticalAnalysisMap& kMap)
	{
		int iW = GC.getMap().getGridWidth();
		int iH = GC.getMap().getGridHeight();
		std::vector<CvTacticalDominanceZone>& vZones = kMap.m_vDominanceZones;

		for(size_t iI = 0; iI < vZones.size(); iI++)
		{
			vZones[iI].ClearNeighboringZones();
		}

		// each plot's zone, looked up once (as GetZoneByID would: through m_IdLookup)
		std::vector<IdIndex> vIds;
		SortedIds(kMap.m_IdLookup, vIds);
		const int nPlots = (int)kMap.m_vPlotZoneID.size();
		std::vector<CvTacticalDominanceZone*> vPlotZone(nPlots, (CvTacticalDominanceZone*)NULL);
		{
			int iLastID = 0;
			CvTacticalDominanceZone* pLast = NULL;
			bool bLast = false;
			for (int iP = 0; iP < nPlots; iP++)
			{
				const int iID = kMap.m_vPlotZoneID[iP];
				if (!bLast || iID != iLastID)
				{
					const int iIndex = IndexOf(vIds, iID);
					pLast = (iIndex < 0 || iIndex >= (int)vZones.size()) ? NULL : &vZones[iIndex];
					iLastID = iID;
					bLast = true;
				}
				vPlotZone[iP] = pLast;
			}
		}

		long long nSame = 0;
		for (int i=0; i<iW; i++)
		{
			for (int j=0; j<iH; j++)
			{
				CvPlot* pA = GC.getMap().plot(i,j);
				CvPlot* pB = GC.getMap().plot(i,j+1); //next row
				CvPlot* pC = GC.getMap().plot(i+1,j); //next col

				const int pa = pA ? pA->GetPlotIndex() : -1;
				const int pb = pB ? pB->GetPlotIndex() : -1;
				const int pc = pC ? pC->GetPlotIndex() : -1;
				int iA = pA ? kMap.m_vPlotZoneID[pa] : 0;
				int iB = pB ? kMap.m_vPlotZoneID[pb] : 0;
				int iC = pC ? kMap.m_vPlotZoneID[pc] : 0;

				//ID 0 is the "unknown zone"
				if (iA!=0 && iB!=0)
				{
					if (iA == iB)
						nSame++; //both calls would return at once
					else if (vPlotZone[pa]->GetTerritoryType()!=TACTICAL_TERRITORY_NONE ||
						vPlotZone[pb]->GetTerritoryType()!=TACTICAL_TERRITORY_NONE)
					{
						vPlotZone[pa]->AddNeighboringZone(iB);
						vPlotZone[pb]->AddNeighboringZone(iA);
					}
				}
				if (iA!=0 && iC!=0)
				{
					if (iA == iC)
						nSame++;
					else if (vPlotZone[pa]->GetTerritoryType()!=TACTICAL_TERRITORY_NONE ||
						vPlotZone[pc]->GetTerritoryType()!=TACTICAL_TERRITORY_NONE)
					{
						vPlotZone[pa]->AddNeighboringZone(iC);
						vPlotZone[pc]->AddNeighboringZone(iA);
					}
				}
			}
		}

		for (size_t iZ = 0; iZ < vZones.size(); iZ++)
		{
			if (VP64P4_SPOIL_NOW())
				vZones[iZ].m_vNeighboringZones.push_back(0);
		}

#if defined(VP64_SPEED_P4_STATS_ON)
		Count("P4_TA5N", 1);
		Count("P4_TA5S", nSame);
#else
		(void)nSame;
#endif
	}

#if defined(VP64_SPEED_P4_VERIFY)
	// ---------------------------------------------------------------------------------------------------------------
	// verify: the first field in which two zones differ (0: none), with both values
	static int ZoneDiff(const CvTacticalDominanceZone& f, const CvTacticalDominanceZone& o, long long& iF, long long& iO)
	{
#define VP64P4_FIELD(n, m) if ((long long)f.m != (long long)o.m) { iF = (long long)f.m; iO = (long long)o.m; return n; }
		VP64P4_FIELD(1, m_iZoneID)
		VP64P4_FIELD(2, m_eTerritoryType)
		VP64P4_FIELD(3, m_eOverallDominanceFlag)
		VP64P4_FIELD(4, m_ePosture)
		VP64P4_FIELD(5, m_eOwner)
		VP64P4_FIELD(6, m_iCityID)
		VP64P4_FIELD(7, m_iAreaID)
		VP64P4_FIELD(8, m_iFriendlyMeleeStrength)
		VP64P4_FIELD(9, m_iEnemyMeleeStrength)
		VP64P4_FIELD(10, m_iFriendlyRangedStrength)
		VP64P4_FIELD(11, m_iEnemyRangedStrength)
		VP64P4_FIELD(12, m_iFriendlyNavalStrength)
		VP64P4_FIELD(13, m_iEnemyNavalStrength)
		VP64P4_FIELD(14, m_iFriendlyNavalRangedStrength)
		VP64P4_FIELD(15, m_iEnemyNavalRangedStrength)
		VP64P4_FIELD(16, m_iFriendlyUnitCount)
		VP64P4_FIELD(17, m_iEnemyUnitCount)
		VP64P4_FIELD(18, m_iNeutralUnitCount)
		VP64P4_FIELD(19, m_iNeutralUnitStrength)
		VP64P4_FIELD(20, m_iEnemyNavalUnitCount)
		VP64P4_FIELD(21, m_iFriendlyNavalUnitCount)
		VP64P4_FIELD(22, m_iZoneValue)
		VP64P4_FIELD(23, m_iAvgX)
		VP64P4_FIELD(24, m_iAvgY)
		VP64P4_FIELD(25, m_iPlotCount)
		VP64P4_FIELD(26, m_vNeighboringZones.size())
#undef VP64P4_FIELD
		for (size_t i = 0; i < f.m_vNeighboringZones.size(); i++)
		{
			if (f.m_vNeighboringZones[i] != o.m_vNeighboringZones[i])
			{
				iF = f.m_vNeighboringZones[i];
				iO = o.m_vNeighboringZones[i];
				return 100 + (int)i;
			}
		}
		iF = iO = 0;
		return 0;
	}

	// every zone of the fast result against the original's, one check per zone (k1 zone index, k2 field, k3 zone id)
	static void CheckZoneVector(const char* szSite, const std::vector<CvTacticalDominanceZone>& vFast,
	                            const std::vector<CvTacticalDominanceZone>& vOrig)
	{
		VP64_SPEED_CHECK_K("P4", szSite, vFast.size(), vOrig.size(), -1, 0, 0, 0);
		const size_t n = std::min(vFast.size(), vOrig.size());
		for (size_t iZ = 0; iZ < n; iZ++)
		{
			long long iF = 0, iO = 0;
			const int iField = ZoneDiff(vFast[iZ], vOrig[iZ], iF, iO);
			if (iField == 0)
				VP64_SPEED_CHECK_K("P4", szSite, vOrig[iZ].m_iZoneID, vOrig[iZ].m_iZoneID, iZ, 0, vOrig[iZ].m_iZoneID, 0);
			else
				VP64_SPEED_CHECK_K("P4", szSite, iF, iO, iZ, iField, vOrig[iZ].m_iZoneID, 0);
		}
	}

	static void CheckStrengths(CvTacticalAnalysisMap& kMap, const std::vector<CvTacticalDominanceZone>& vFast)
	{
		CheckZoneVector("TA4", vFast, kMap.m_vDominanceZones);
	}

	// TA5: the fast build of the zones, taken out of the map before the original builds them again
	struct SZoneMap
	{
		int iLastUpdate;
		std::vector<int> vPlotZoneID;
		std::map<int, int> kIdLookup;
		std::vector<CvTacticalDominanceZone> vZones;
	};

	static void TakeZones(CvTacticalAnalysisMap& kMap, SZoneMap& kFast)
	{
		kFast.iLastUpdate = kMap.m_iLastUpdate;
		kFast.vPlotZoneID.swap(kMap.m_vPlotZoneID);
		kFast.kIdLookup.swap(kMap.m_IdLookup);
		kFast.vZones.swap(kMap.m_vDominanceZones);
	}

	static void CheckZones(CvTacticalAnalysisMap& kMap, const SZoneMap& kFast)
	{
		VP64_SPEED_CHECK_K("P4", "TA5.turn", kFast.iLastUpdate, kMap.m_iLastUpdate, 0, 0, 0, 0);

		// the plot zone ids: one check (k1 first differing plot, k2 number of differing plots)
		const std::vector<int>& vF = kFast.vPlotZoneID;
		const std::vector<int>& vO = kMap.m_vPlotZoneID;
		if (vF.size() != vO.size())
			VP64_SPEED_CHECK_K("P4", "TA5.plots", vF.size(), vO.size(), -1, 0, 0, 0);
		else
		{
			long long iFirst = -1, nDiff = 0;
			for (size_t i = 0; i < vF.size(); i++)
			{
				if (vF[i] != vO[i])
				{
					if (iFirst < 0)
						iFirst = (long long)i;
					nDiff++;
				}
			}
			if (iFirst < 0)
				VP64_SPEED_CHECK_K("P4", "TA5.plots", 0, 0, -1, 0, vF.size(), 0);
			else
				VP64_SPEED_CHECK_K("P4", "TA5.plots", vF[(size_t)iFirst], vO[(size_t)iFirst], iFirst, nDiff, vF.size(), 0);
		}

		// the id lookup: one check (k1 position of the first difference)
		{
			long long iF = (long long)kFast.kIdLookup.size(), iO = (long long)kMap.m_IdLookup.size(), iAt = -1;
			if (iF == iO)
			{
				std::map<int, int>::const_iterator a = kFast.kIdLookup.begin(), b = kMap.m_IdLookup.begin();
				for (long long iPos = 0; a != kFast.kIdLookup.end(); ++a, ++b, ++iPos)
				{
					if (a->first != b->first || a->second != b->second)
					{
						iF = (long long)a->first * 1000000 + a->second;
						iO = (long long)b->first * 1000000 + b->second;
						iAt = iPos;
						break;
					}
				}
				if (iAt < 0)
					iF = iO = 0;
			}
			VP64_SPEED_CHECK_K("P4", "TA5.ids", iF, iO, iAt, 0, 0, 0);
		}

		CheckZoneVector("TA5.zones", kFast.vZones, kMap.m_vDominanceZones);
	}

	// TA5, the neighbour lists of the fast pass, kept before the original builds them again
	static void TakeNeighbors(CvTacticalAnalysisMap& kMap, std::vector< std::vector<int> >& vFast)
	{
		vFast.resize(kMap.m_vDominanceZones.size());
		for (size_t iZ = 0; iZ < kMap.m_vDominanceZones.size(); iZ++)
			vFast[iZ] = kMap.m_vDominanceZones[iZ].m_vNeighboringZones;
	}

	static void CheckNeighbors(CvTacticalAnalysisMap& kMap, const std::vector< std::vector<int> >& vFast)
	{
		const std::vector<CvTacticalDominanceZone>& vZones = kMap.m_vDominanceZones;
		VP64_SPEED_CHECK_K("P4", "TA5.nb", vFast.size(), vZones.size(), -1, 0, 0, 0);
		const size_t n = std::min(vFast.size(), vZones.size());
		for (size_t iZ = 0; iZ < n; iZ++)
		{
			const std::vector<int>& vF = vFast[iZ];
			const std::vector<int>& vO = vZones[iZ].m_vNeighboringZones;
			long long iF = (long long)vF.size(), iO = (long long)vO.size(), iAt = -1;
			if (iF == iO)
			{
				for (size_t i = 0; i < vF.size(); i++)
				{
					if (vF[i] != vO[i])
					{
						iF = vF[i];
						iO = vO[i];
						iAt = (long long)i;
						break;
					}
				}
				if (iAt < 0)
					iF = iO = (long long)vF.size();
			}
			VP64_SPEED_CHECK_K("P4", "TA5.nb", iF, iO, iZ, iAt, vZones[iZ].m_iZoneID, 0);
		}
	}
#endif
};

#endif // VP64_SPEED_P4_H
