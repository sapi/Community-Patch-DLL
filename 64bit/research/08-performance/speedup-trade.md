# Speedups, the trade package (ticket 4808): design note (part one, sections 1-3) and the product code with its results (part two, section 4)

Summary (2026-11-23): fork `perf/speed-trade` `42ca322ec` (from the x64 pin `1b87dd185`) carries TR3 + TR4 + TR7 + TR8
behind `VP64_SPEED_TRADE` (off in every product build). Define off: byte-identical to the pin's DLL except the build ids.
Define on: identical games everywhere tested (M, H, E, D24, a 0-300 game, the 43-civ variant, the stress map, windowed
S4, a client soak), 0 false reuses in verify mode; on oldpc -1.37 s per H turn (-9.87 %; PGO arms -10.32 %), memory
+8 MB after 10 turns (the prototype: +35.5 MB). Grade B timing only (section 4.8).
On VP 5.5 (2026-12-06, ticket 5320, section 5): the same code re-based onto `bc9f5dde3` as fork `perf/speed-trade-55`
`1ae1b885f`, `#line` numbers reset to that base, the two-thread answers re-checked, define off IDENTICAL-EXCEPT-BUILD-ID
(control route, with the pin's marker defines off and on), the fast define-on, verify and spoil builds clean; identity, verify runs and timing still to run.

Written by impl-4809 (round 4, item C, for lead-0504 and the MC), 2026-11-19 (committed 19:31 EST). No product code: this is the
design answer the ticket's acceptance asks for before any code (ticket `tracker/issues/4808-speedups-trade-package.md`).
Inputs: 0437's prototype (a), fork branch `x64-proto-0437` **`5a6c1a25d`** (b3, `VP64_PROTO_TRADEPATH`,
`VP64ProtoTradePath.inl`; read, not merged), its hand-over `perf/evidence/0437/4680/handover-a-trade-path-search-reuse.md`
(below "the hand-over"), 0437's run records `perf/evidence/0437/4673/runs/k-*` (build b3), the review rows TR3, TR4, TR7,
TR8 (`external-port-speedups-review.md`), the Architect's review section 2
(`research/07-architecture-decisions/architect-2026-11-17-speedup-epic-review.md`). Line numbers are the x64 pin batch 5
**`1fd51353e`** unless said otherwise. Marks: `[C]` read in the code or computed from recorded data by this note's script,
`[L]` measured in a run, `[I]` inferred.

## 1. The memory

### 1.1 What the store holds and how the prototype counts it `[C, VP64ProtoTradePath.inl at 5a6c1a25d]`

One entry per (player, origin city plot, path type water or land) in a `std::unordered_map`. An entry holds the search's
fingerprint (two 64-bit values), the touched list (`std::vector<std::pair<int, unsigned long long>>`: plot index and its
64-bit property hash, 16 B per plot), in verify mode a diagnostics vector (4 x 32-bit group hashes per touched plot), and
the result exactly as `GetMultiplePaths` returned it (`std::map<int, SPath>`: per destination city a map node and an
`SPath` of 120 B on x64 with its own `vPlots` heap buffer of 10 B per path node; `SPath` carries `sConfig`, an 80-B copy
of `SPathFinderUserData` with an empty vector). The prototype's own count (`VP64PTEntryBytes`):
`sizeof(VP64PTEntry) + 32` per entry (88 + 32 B), `16 x touched.capacity()`, `4 x diag.capacity()` and per path
`48 + sizeof(SPath) + 10 x vPlots.capacity()`. It writes the store's entries and bytes after every rebuild
(`ProtoTradePath.csv`).

### 1.2 The +35.5 MB on H broken down by part `[C: computed from 0437's recorded b3 runs; the runs are L]`

0437 recorded a reuse run and a verify run of b3 on each window (`perf/evidence/0437/4673/runs/k-h-reuse`, `k-h-verify`,
`k-m-reuse`, `k-m-verify`; both IDENTICAL to the references, so the same game and the same searches). A verify run stores
every search again with `diag` = 4 x touched, so at the same row of the two CSVs the difference of `store_bytes` is
16 B x the touched plots of every stored entry. `perf/evidence/0504/4808/store_parts.py` (from `git show` of the CSVs,
no new run) gives:

| | H 300-307 (Huge 128 x 80 = 10,240 plots, 12 majors) | M 150-162 (Standard 80 x 52 = 4,160 plots, 8 majors) |
|---|---|---|
| first rebuild of each player (every search new): entries, counted bytes | 308 entries of 11 players, 23.13 MiB | 98 entries of 8 players, 0.50 MiB |
| of it: **touched lists with hashes** | **14.73 MiB (63.7 %)**, 965,666 plots, 3,135 per entry (31 % of the map) | 0.32 MiB (64.0 %), 213 per entry |
| of it: **stored paths** | **8.36 MiB (36.1 %)**, 28,458 B per entry | 0.17 MiB (33.8 %), 1,801 B per entry |
| of it: **entries and keys** | 0.035 MiB (0.15 %) | 0.011 MiB (2.3 %) |
| window end: entries, counted bytes | 312, **30.02 MiB** (turn 307; 28.97 at turn 305) | 104, 0.80 MiB |
| of it: touched lists (verify minus reuse) | 1,373,900 plots, **20.96 MiB (70 %)**, 4,404 per entry | 35,965 plots, 0.55 MiB (69 %) |
| of it: stored paths and entries (the rest) | **9.06 MiB (30 %)** | 0.25 MiB |

The measured **+35.5 MB peak private** on H (laptop pair `c8ac`, the hand-over's section 1) is the counted 29-30 MiB plus
`[I]` the allocator's per-block overhead of many small blocks (one map node and one `vPlots` buffer per stored path, one
hash node and two vectors per entry: roughly 16-32 B each on the Windows heap) and the per-rebuild memo arrays (4 + 8 + 4
B per plot, 160 KB on H). Not measured separately.

### 1.3 Growth over turns and on the 43-civ variant

**Over turns** `[C from the same CSVs]`: H, store at each turn's end, 300: 308 entries / 25.97 MiB; 301: 308 / 26.38; 302:
310 / 28.89; 303: 312 / 28.97; 304: 312 / 28.90; 305: 312 / 28.97; 306: 312 / 30.02; 307: 312 / 30.02, so **+4.05 MiB in
7 turns (about 0.58 MiB per turn)** with 4 more entries. M 150 -> 162: 0.54 -> 0.80 MiB (about 0.02 MiB per turn). Two
drivers `[I]`: entries grow with the cities of the players that rebuild (2 per city: water and land), and an entry grows
as its searches touch more plots (more revealed plots, longer trade range, more routes) and reach more cities. Both
saturate: the touched list cannot exceed the map's plots and a search's closed set the plots in range. **Bound of the
prototype's form on H** `[I]`: 312 entries x 10,240 plots x 16 B = 48.8 MiB of touched lists alone at full reveal, plus
paths; so the store would keep growing past turn 307 towards roughly 50-70 MiB on this map in a long game. The prototype
also never removes an entry (razed or captured cities stay; the hand-over's section 5).

**The 43-civ variant** `[I, not measured]`: entries scale with the cities of the majors that rebuild; with 43 majors
instead of 12 (11 rebuilding in H) and similar cities per major, about 3.5-4 times H's entries, on a map at least as large,
so **the prototype's form would hold about 100-120 MiB** at a comparable stage (and its bound above scales the same
way). The design below brings that to about 12-30 MiB. The acceptance's run on the 43-civ variant measures it (the
statistics define of section 1.5 writes the parts per entry).

### 1.4 The design that cuts it (a reasoned case to keep it is not made: 64-70 % of the store is a per-plot hash that the decision does not need, and the rest is a copy of data in a wasteful form)

**(a) The touched set as a bitset, with one 64-bit hash per block of touched plots instead of one per plot.** The
reuse decision needs the touched set and whether every touched plot's property hash is unchanged; it does not need each
plot's own stored hash (only the prototype's diagnostics, which classify the first mismatching plot, do). Store per entry:
a bitset over the map's plots (`numPlots / 8` B: 1,280 B on H, 520 B on M) and, walking the set bits in plot-index order,
one combined 64-bit hash (`VP64PTMix` over the plots' memoised property hashes) per block of 64 touched plots
(`ceil(touched / 64) x 8` B). Validation walks the bits in the same order, mixes the memoised hashes and compares each
block's hash: a mismatch stops at its block, as the prototype stops at its plot. Exactness is the prototype's: a block
hash equal by chance is the same 2^-64-per-comparison collision as a per-plot hash `[I]`. H: 4,404 touched per entry ->
1,280 + 69 x 8 = 1,832 B per entry instead of 70,464 B, **20.96 MiB -> 0.55 MiB**; bounded by `numPlots / 8 + numPlots / 8`
per entry whatever the reveal (2.5 KB on H). The order of the touched plots is no longer the search's order: the
combined hashes are over index order, which both the store and the validation use. Verify builds keep the prototype's
per-plot lists beside it for the mismatch classification (statistics only).

**(b) The stored paths as the search's tree, without the per-path copies.** The one reader of the result inside the
lookup's scope is `UpdateTradePathCache` (`CvTradeClasses.cpp`:509-539), which reads per destination `it->first`, and
through `AddTradePathToCache` (:169-221) and `STradePathInfo` (`CvTradeClasses.h`:126) only `vPlots[i].x`, `.y`,
`vPlots.size()`, `iTotalCost`, `iNormalizedDistanceRaw` and `iTotalTurns` `[C]`. `GetMultiplePaths` (`CvAStar.cpp`:3408-3475)
builds each path by walking the closed node's parent chain, so all paths of one search are branches of one tree `[C]`.
Store per entry: the tree's nodes that lie on any returned path (each node's x, y, turns, moves, stop flag and its parent's
index: 12-16 B, contiguous), and per destination its plot index, its node, cost, normalised distance and turns (16-20 B).
A reuse rebuilds `map<int, SPath>` exactly as the search does (the same walk, the same 10,000-node failsafe, reversed), with
`sConfig` and `iTurnSliceGenerated` set from the finder's current data and the current turn slice, i.e. what a fresh search
would set (the prototype returned the stored, older values; no reader reads them `[C]`). Per destination this replaces a
map node (about 160-176 B with the heap header), an `SPath` (120 B) and a `vPlots` buffer (10 B x length + header) by about
20 B plus the nodes it does not share with the destinations nearer the origin. H's 9.06 MiB of paths fall to **about 2.3-6.3
MiB** `[I]`: 30 % less with no shared nodes at all (path length 20), about 75 % less if a node is shared by three
destinations on average; the statistics define measures it (1.5). The verify comparison (`VP64PTSamePaths`: the destination
keys, cost, distance, turns and every node of every path) runs on the rebuilt map against the fresh one, so the tree form is
checked by the same verify mode.

**(c) The store's lifetime.** Emptied at every game init, every load and at the DLL's game uninit (the hand-over's
section 5). At the end of each player's rebuild scope, entries of that player whose origin plot was not visited in the
scope (the city was razed, captured or lost) are erased, so the store holds at most 2 entries per live city of the
players that rebuild.

**(d) A cap.** A compile-time cap on the store's counted bytes (`VP64_SPEED_TRADE_CAP_MB`, MB2's pattern in 4809; default
32): over it, a search's result is not stored (the stored entry of that key, if any, is erased) and the search is played as
stock. Exact by construction (a missing entry only loses a reuse); counted.

**Expected on H 305** `[I]`: touched 0.55 MiB + paths 2.3-6.3 MiB + entries 0.04 MiB, **about 3-7 MiB counted instead of
29-30**, with about 3 heap blocks per entry instead of one per stored path, so the peak private difference should fall from
+35.5 MB to roughly +4 to +9 MB; the bound at full reveal on H about 1 MiB of touched data plus the paths. 43-civ: about
12-30 MiB.

### 1.5 What the statistics define records (so the parts are measured, not inferred, on the product form)

Behind `VP64_SPEED_TRADE_STATS` (the product form `VP64_SPEED_TRADE` alone writes nothing; 4809's `VP64_SPEED_P3_STATS`
pattern): per rebuild scope the prototype's counters, and the store's entries, bitset bytes, block-hash bytes, tree node
bytes, destination bytes, and the allocations held; a run of M, H, the 43-civ variant and the stress map then gives the
table of 1.2 for the product form directly.

## 2. The lookup: under the game-core lock, on the core thread only

### 2.1 What the prototype does `[C, 5a6c1a25d; the hand-over's section 5]`

The lookup sits at the top of `CvPathFinder::GetMultiplePaths` **before** `gDLL->GetGameCoreLock()`, and checks only a
global scope flag and the player. The scope is opened by `VP64ProtoTradeBegin` only on the core thread
(`gDLL->IsGameCoreThread()`), but a ui-thread `GetMultiplePaths` for the same player while the core scope is open would
read and write the core's store, memo and touched list. The touch hook in the four callbacks records whenever the global
`recording` flag is set, whatever thread runs the search. The memo of plot hashes lives for the whole rebuild loop.

### 2.2 The design

1. **Lookup and store inside the locked region.** In `GetMultiplePaths` the lookup moves after the lock is taken and
   `Configure(data)` succeeds; the store runs before the lock is released. No other thread can run a search or change
   game state between the lookup and the store unless the core thread releases the lock inside the search, and the
   search raises nothing: no Lua hook in `CvAStar.cpp` at all and none in `CvPlot::isValidMovePlot` (:14915) or
   `isCoastalCityOrPassableImprovement` (:4919), the predicates the four callbacks call `[C, batch 5]`.
2. **Core thread only.** The scope (player, team, open flag) is opened only by the core thread's `UpdateTradePathCache`
   and records that thread's id; the lookup and the store act only when the scope is open and `GetCurrentThreadId()` is
   the scope's thread; the touch hook records only then. A ui-thread `UpdateTradePathCache` (its own cache
   `m_lastTradePathUpdateUi`, `CvTradeClasses.cpp`:108-136) and every ui-thread search run the stock path and never read
   or write the package's state.
3. **The memo across a hook raise.** The rebuild's other work (the scoring, `GetTradeRouteRange`) runs between two
   searches and was not read for raises; the DLL releases the game-core lock by one level around every Lua hook raise
   (`CvLuaSupport.cpp`, the Architect's review section 2), and a ui-thread DLL call can then change game state. So the
   memo is valid only while no raise happened: a global raise counter, incremented (interlocked) where the DLL releases
   the lock around a raise (inside `#if defined(VP64_SPEED_TRADE)`), is read when a memo generation starts and at every
   lookup; if it moved, a new memo generation starts (every plot hash recomputed on demand). The store itself compares
   values, so a change made during a raise is seen by the fresh hashes.
4. **No run-time switches.** The prototype's environment reads (`VP64_PROTO_TRADEPATH_MODE`, `_FP`, `VP64_PROTO_DIR`)
   become compile-time defines: `VP64_SPEED_TRADE` (reuse), `VP64_SPEED_TRADE_VERIFY` (search always, play the fresh
   result, count false reuses), `_STATS`, `_SPOIL` / `_SPOIL_EVERY` (the negative controls), and the kit's logger.

### 2.3 Every static or global and its two-thread answer

| State | Kind | Read / written by | Two-thread answer |
|---|---|---|---|
| the store (entries: bitset, block hashes, tree, destinations) | global | the core thread, inside `GetMultiplePaths` under the lock, in an open scope of its own thread; cleared at init, load, uninit (core thread) | never reachable from a ui-thread call (thread check); live across raises only as values compared at the next lookup, so a change made during a raise makes it miss |
| the memo (stamps, hashes, generation, the raise count it started at) | global | the core thread in its scope | regenerated when the raise count moved (2.2 item 3); the ui thread never reads it |
| the touch recorder (plot list, stamps, flag, recording thread id) | global | set and cleared inside one `GetMultiplePaths` call under the lock; the four callbacks record only on the recording thread | the search raises nothing (2.2 item 1); a ui-thread search does not record (thread check) |
| the scope (player, team, open flag, thread id) | global | opened and closed by the core thread's `UpdateTradePathCache` | the thread id makes it invisible to the ui thread |
| the raise counter | global, interlocked | incremented by any thread at a raise; read by the core thread | a bump can only make the memo regenerate (exact either way) |
| the statistics (counters, per-part bytes) and the kit's logger | global (statistics builds only) | the core thread; the logger takes its own SRW lock | not in the product form |
| TR7, TR8 (later in the ticket) | none planned | | exact removals of work on the core thread; any static they add gets a row here |

The prototype's other statics (`s_iNarrow`, `g_vp64pt.mode`, the CSV handle) go with the run-time switches.

## 3. What this note does not settle

- The parts of 1.2 are the prototype's own byte count; the heap overhead (+35.5 MB measured against about 29-30 MiB
  counted) is inferred, not measured per part.
- The tree form's saving depends on how many path nodes destinations share: estimated 30-75 % of the paths part, measured
  by the statistics define on the product form.
- The 43-civ and long-game figures are estimates from H's counts; the acceptance's 43-civ run and the stress map's 50 turns
  measure them.
- The validation's cost with the block hashes (a full block is hashed before a mismatch is seen, at most 63 plots more
  than the prototype hashes per failing entry; each plot's hash is memoised per rebuild either way) is not timed.
- TR4 (a narrower search-relevant signature) goes on top with the verify mode deciding, as the ticket says; TR7 and TR8 are
  not designed here.
- Re-reading the hand-over's section 4 against pin batch 5 (its line numbers are batch 2's `04b1211b8`) is the first step of
  the code, not of this note; the reads above (`CvTradeClasses.cpp`:169-221, 509-539, `CvAStar.cpp`:3408-3475, the
  callbacks at :3672-3900) are batch 5's.

## 4. Part two: the product code (impl-4808, account B, from 2026-11-22)

Written by impl-4808 from 2026-11-22 21:00 EST. Fork clone `C:/c5-64bit-work/4808/fork`, branch **`perf/speed-trade`** cut
from the x64 pin **`1b87dd185`** (`deps/dll.lock`, branch x64-0.1b: batch 5 + the danger package + hidden embarks, the
`#line` lines removed). Line numbers in this section are the pin's. Marks as above.

### 4.1 Re-read of the hand-over's section 4 at the pin `[C]`

The four callbacks (`CvAStar.cpp`:3721-3930), `TradePathInitialize` (:3672), `GetMultiplePaths` (:3408-3484) and
`UpdateTradePathCache` (`CvTradeClasses.cpp`:363-552) read what the hand-over's tables 4.1 and 4.2 list; nothing new is
read. Since batch 2 the pin's `UpdateTradePathCache` gained the political danger table and `AddTradePathToCache` the
scoring (`:169-240`): both read the search's result only (`vPlots[i].x/.y`, size, cost, distance, turns), never the
finder. `GetTradeRouteRange` (`:5310-5381`) raises no hook. The reuse argument of the hand-over's section 3 holds at
the pin.

### 4.2 What the code does (fork `perf/speed-trade`; files `VP64SpeedTrade.h`, `VP64SpeedTrade.inl`, 7 edited files)

| Define | What |
|---|---|
| `VP64_SPEED_TRADE` | TR3 with part one's design: per (player, path type, origin plot) one entry: the search fingerprint (the prototype's `VP64PTCfg` without the destination list), the touched set as a bitset over the map's plots with one 64-bit hash per 64 touched plots in plot-index order, the result as the search tree (`SPathNode` + parent index per node on a returned path) and per destination its plot, node, cost, distance and turns. A reuse rebuilds `map<int,SPath>` with the walk and the reverse of `GetMultiplePaths`, `iTurnSliceGenerated` = now and `sConfig` = the finder's configuration, as a fresh search sets them. Plot signature: the prototype's level 2 plus the river edges (NE/W/NW flags, the six crossing bits, `isRiver`), closing the hand-over's 4.3 item 1. |
| `VP64_SPEED_TRADE_TR4` | per path type signatures of what the callbacks **derive**: water (revealed; unowned ice; deep, shallow, water; the coastal predicate; owned + at war + coastal predicate together; city; passable improvement on a land non-city plot) and land (revealed; city, else water, else camp, else `isValidMovePlot`, each only while the earlier pass; an owned city at war; route class none/other/road/railroad; woodland; the terrain and feature penalty as the callback decides it; flatlands; the plot-team test only with the woodland trait without the alternate trait on forest and jungle; the river edges; the extra-yield discount `min(20, ...)` as `TradePathLandCost` computes it, which replaces the owner bit, the improvement type, the city's passing-route yields and the era); the era leaves the fingerprint. |
| `VP64_SPEED_TRADE_TR7` | `UpdateFurthestPossibleTradeRoute` walks only the destinations of the origin city's row of this thread's cache (`GetAllPotentialTradeRoutesFromCity`), calling the same `CanCreateTradeRoute` and `GetValidTradeRoutePathLength`; every other city's length is -1 or 0 there. The longest length does not depend on the order, and every valid length is at most `iMaxRange` x base, so the stock loop's break never skipped a longer one. Stock loop when `MOD_EVENTS_TRADE_ROUTES` is on (a `PlayerCanCreateTradeRoute` listener would miss raises; the option is 0 in VP, `NewCustomModOptions.xml`:1101) or AI logging is on (log order). |
| `VP64_SPEED_TRADE_TR8` | `GetTradeRouteTurnMod` walks `GetAllBuildingsHere()` of each city (every building with `GetNumBuilding` > 0 is in it, once: `SetNumRealBuildingTimed`, `SetNumFreeBuilding`, `Read`), keeps a building only when it is the city's building of its class and skips zero modifiers. |
| `_VERIFY` | TR3/TR4: search always, play the fresh result, compare the rebuilt kept result field by field (`VP64_SPEED_CHECK_K("TRADE", ...)`), count re-run searches whose result equals the kept one; TR7, TR8: both answers computed, the stock one returned (`TRADE_TR7`, `TRADE_TR8`). |
| `_SPOIL=n`, `_SPOIL_EVERY=n` | the n-th kept result's first destination distance +1 (verify must catch it); every n-th kept result's distances x4+1 (the identity job must see DIFFERENT). |
| `_STATS` | one row per rebuild scope in `%VP64_SPEED_DIR%/VP64SpeedTrade.csv`: the counters, the store's entries and bytes by part (bitset, block hashes, tree nodes, destinations, entries), tree nodes against the fresh result's path nodes, TR7 fast/fallback and TR8 calls. |
| `_CAP_MB` | cap on the store's counted bytes, default 32: over it the result is not kept (exact: a reuse is lost). |

Hook points: `GetMultiplePaths` after `Configure` (lookup) and before the final release (store); a touch in each of the
four callbacks; `VP64Trade::Begin`/`End` around the origin-city loop; `VP64Trade::GameReset` in `CvMap::uninit`;
`VP64Trade::LockYield` before each of the five `LuaSupport::Call*` releases (`Lua/CvLuaSupport.cpp`:490-570) and the two
tactical-AI hand-overs (`CvTacticalAI.cpp`:12426, 12865), the seven places where the DLL lets go of a lock it holds (every
other `ReleaseGameCoreLock` is the `!bHadLock` pattern, `[C]` grep at the pin). The header is included from
`CvGameCoreDLLPCH.h` only under the package defines; `VP64SpeedVerify.h` names the defines in `VP64SpeedInfo.txt`. Every
block is followed by `#line N` (`perf/evidence/0504/4807/linecheck.py --define VP64_SPEED_TRADE,VP64_SPEED_TRADE_TR7,VP64_SPEED_TRADE_TR8`:
OK, 7 files, 27 blocks). No marker header: `tools/x64-dll/build.py` adds no define for it.

### 4.3 Statics added, with the two-thread answer (completes 2.3)

| State | Two-thread answer |
|---|---|
| `g_s` (store, memo arrays and generation, touch recorder, tree scratch, scope with thread id and depth) | used only inside an open scope by the thread that opened it (`IsGameCoreThread` at `Begin`, `GetCurrentThreadId` at every lookup, store and touch); lookup and store under the lock; freed in `CvMap::uninit` (no turn runs) |
| `g_iLockYield` (LONG, `InterlockedIncrement`) | bumped by any thread before it lets go of a held lock; read by the scope thread at every lookup; a bump only restarts the memo |
| `g_stats`, `g_pCsv` | counters of the scope thread (TR7/TR8 counters: any thread, statistics only, never read for a decision); the CSV only in `_STATS` builds |
| `vp64speed::Log` (`VP64SpeedVerify.h`) | verify and spoil builds only; its own SRW lock |
| TR7, TR8 | no state: each call computes from the game state |

### 4.4 Results (workstation, shared machine, headless: functional, no timing claims)

Layout: `server/build_server.py --src <keep>/src-x64-1b87dd185 --deps <keep>/deps-x64-release --config release --no-proxy
--out F:/c5-64bit-work/4808/server-build` (169 s; bin with the pin's DLL `b84aa3e9...`, server `43c1cc20...`): the
reference arm of every identity run below. Builds: `perf/evidence/0504/4808/kb.sh <name> <defines>` (kitbuild `fast`
with the pin's three marker defines added, since `build_as_pin.py` switches markers off; about 5 min).

**v1: TR3 + TR7 + TR8 in verify mode, statistics on** `[L, 2026-11-22 21:20-21:30 EST]`: fork `1b1871dfe`, DLL
`7876AC60...9B6B` (fast). `idjob.py --windows M,H --layout-bin <server-build>/bin`: **M 150..160 IDENTICAL (15 tables,
32,815 rows), H 300..305 IDENTICAL (14 tables, 125,209 rows)**; CvAssert.log the same lines as the reference.
Verify totals: **TRADE M 3,976 checks / 0 differences, H 10,712 / 0**; TRADE_TR7 M 5,476 / 0, H 16,956 / 0; TRADE_TR8
M 18 / 0, H 21 / 0 (`perf/evidence/0504/4808/id-v1/`).

| | M 150-161 | H 300-306 |
|---|---|---|
| searches | 5,490 | 16,882 |
| would be reused (TR3 signature) | 3,987 (72.6 %) | 10,886 (64.5 %) |
| false reuses | **0** | **0** |
| re-run searches whose result equals the kept one (TR4's room) | 1,080 | 4,515 |
| misses: no entry / fingerprint / touched plot | 106 / 77 / 1,320 | 312 / 100 / 5,584 |
| memo restarted after a lock yield | 0 | 2 |
| store at the end: entries, counted MiB | 106, 0.20 | **310, 4.07** (bitsets 0.46, block hashes 0.15, tree nodes 3.06, destinations 0.36, entries 0.04) |
| tree nodes / path nodes the same results hold as SPath copies | 6,646 nodes for 1,163 destinations | 200,597 nodes for 18,886 destinations |

The store on H holds **4.07 MiB against the prototype's 28.97-30.02 MiB** at the same window (part one's estimate: 3-7
MiB) `[L]`. The would-reuse share is the prototype's b3 share (H 64.7 %, M 75.7 % there; the pin and the window's
turns differ). The tree form: 200,597 nodes for 18,886 kept destinations, about 10.6 nodes per destination.

**v2: TR4 on top (TR3 + TR4 + TR7 + TR8), verify mode, statistics on** `[L, 2026-11-22 21:41-21:49 EST]`: fork
`42ca322ec` (v1 + the statistics rows reset after writing, so TR7/TR8 counts made between scopes are kept), DLL
`B88DE477...5339` (fast). `idjob.py --windows M,H,E` (references of v1 reused for M and H): **M IDENTICAL (32,815 rows),
H IDENTICAL (125,209 rows), E 0..50 IDENTICAL (15 tables, 20,619 rows)**. Verify: **TRADE M 4,777 / 0, H 13,774 / 0,
E 493 / 0**; TRADE_TR7 M 5,476 / 0, H 16,956 / 0, E 590 / 0; TRADE_TR8 M 18 / 0, H 21 / 0 (`perf/evidence/0504/4808/id-v2/`).
So verify decides for TR4: **no false reuse** while it takes the would-reuse share from 72.6 % to **87.4 % on M** and from
64.5 % to **82.6 % on H**:

| | M: TR3 | M: TR3 + TR4 | H: TR3 | H: TR3 + TR4 |
|---|---|---|---|---|
| would be reused | 3,987 (72.6 %) | **4,799 (87.4 %)** | 10,886 (64.5 %) | **13,948 (82.6 %)** |
| touched-plot misses | 1,320 | 514 | 5,584 | 2,535 |
| of the re-run searches, result equal to the kept one | 1,080 | 268 | 4,515 | 1,453 |
| false reuses | 0 | 0 | 0 | 0 |

The store is the same in both (the same results are kept; the signature changes only the decision). TR7 ran its fast
path on every call (E 590, M 5,476, H 17,126 calls; 0 fallbacks: VP has `EVENTS_TRADE_ROUTES` 0 and AI logging is off).
TR8 is called rarely (M 18, H 21 calls in the windows): its saving is small by count `[L]`.

**on1: the product form TR3 + TR4 + TR7 + TR8 (no verify, no statistics)** `[L, 2026-11-22 21:54-22:42 EST]`: fork
`42ca322ec`, DLL `0746373D...98FA` (fast, 246 s). `idjob.py --windows M,H,E,D24` (M, H, E references reused from v2):
**M IDENTICAL (32,815 rows), H IDENTICAL (125,209 rows), E IDENTICAL (20,619 rows), D24 three-part save test PASS** (tiny,
standard, huge: every part pass; 32-bit side `i0ship-f33fc46a`, deps/i0.lock's build) (`perf/evidence/0504/4808/id-on1/`).
So the reuse mode plays the pin's game on every window and keeps the save identity. (Wall times of the window runs,
an indication only: shared workstation, a fast build against the release pin, n = 1: H 154 s against 200 s, M 23.7
against 28.8 s, E 27.4 against 36.6 s.)

**Negative controls** `[L, 2026-11-22 22:50-23:02 EST]`:
- verify run's control, `VP64_SPEED_TRADE_SPOIL=300` (TRADE + TR4 + VERIFY + STATS; DLL `51AAC844...`): the 300th kept
  result gets its first destination's distance +1. **Caught on both windows**: M `TRADE` 4,777 checks, **1 spoil, 1
  difference** (turn 150, player 3, land search from plot 3805, 7 destinations), H 13,774 checks, **1 spoil, 1
  difference** (turn 300, player 3, plot 6603, 47 destinations); both games IDENTICAL to the pin (the verify build plays
  the fresh result) (`perf/evidence/0504/4808/id-spoil/`).
- identity job's control, `VP64_SPEED_TRADE_SPOIL_EVERY=10` (TRADE + TR4, no verify; DLL `68C990F6...`): every 10th kept
  result has every distance x4+1 (67 spoils on M). **idjob: DIFFERENT** on M: `MapUnitsState` first differs at turn
  151 (unit ids 3923 / 3924), 10 tables differ (`perf/evidence/0504/4808/id-spoilevery/`). So the identity job sees a
  reuse that plays wrong results.

**Release build of the product form** `[L, 2026-11-22 23:41-23:55 EST]`: `kb.sh b6-onrel --config release VP64_SPEED_TRADE
VP64_SPEED_TRADE_TR4 VP64_SPEED_TRADE_TR7 VP64_SPEED_TRADE_TR8` (whole-program link, the link place, MC #10871): DLL
**`55ACD8E9...E1B1`**, 23,750,656 B (the pin's 23,725,056 B: +25,600 B), 879 s, link repeatability check OK. The arm `on` of
the oldpc pairs.

**The fixed-seed Standard game 0-300, verify and `on`** `[L, 2026-11-22 23:01-2026-11-23 00:11 EST, headless]`:
`perf/evidence/0504/4808/arms.py` (idjob's play, trim and statscmp) plays `server/specs/continents-standard-fixed-seed.json`
(idjob's E game) to turn 301 with three DLLs in copies of the pin layout: ref = the pin `b84aa3e9`, verify = v2's
`B88DE477` (TRADE + TR4 + TR7 + TR8, verify, statistics; `VP64_SPEED_DIR` set), on = on1's `0746373D` (the product form,
fast); AI logging off. **verify 0..300: IDENTICAL (15 tables, 971,505 rows); on 0..300: IDENTICAL (15 tables, 971,505
rows).** Verify totals over the game: **TRADE 85,068 checks / 0 differences**, TRADE_TR7 100,224 / 0, TRADE_TR8 414 / 0.
Statistics (turns 23-301): 99,310 searches, would-reuse 85,106 (85.7 %), touched-plot misses 13,788, fingerprint
misses 300, no entry 116, entries erased for lost cities 24, no cap hit, no store refused; the store's peak 0.37 MiB
(92 entries at turn 300, Standard map). (The ref arm ran 23:01-23:13, the verify arm 23:27-23:40 and the on arm
23:56-00:11; between them the runs paused for 0630's barrier.) Evidence `perf/evidence/0504/4808/g300/`.

**Define off: byte-identical to the pin's DLL except the build identity** `[L, 2026-11-23 00:13-00:26 EST]`:
`perf/evidence/0504/4808/defoff.sh` (MC #10948). `perf/speedkit/defineoff.py` does not fit this pin as it stands (it
compares with `deps/dll.lock` `release`, still batch 5's `1fd51353` layout, and switches marker defines off, while the 0.1b
pin's DLL has the three marker defines on), so the script does its steps by hand: a plain copy of `perf/speed-trade`
`42ca322ec`, `build_as_pin.py --describe pin` (version string "Release-5.4.8-80-g1b87dd185 Copy"), release, `CL` = exactly
the pin's marker defines `VP64_HIDDEN_EMBARK VP64_SPEED_DANGER VP64_SPEED_DANGER_DG7`, the keep folder's stubs, and the
pin build's `SOURCE_DATE_EPOCH` = 1795214922 (the DLL's own `__DATE__ __TIME__`, "Nov 20 2026" "22:48:42", read from
`b84aa3e9`). Result DLL `1D88FF10...0C1F`, 23,725,056 B; `dllcmp.py --allow-build-id` against `b84aa3e9`:
**IDENTICAL-EXCEPT-BUILD-ID** (the PE TimeDateStamp, the two debug-directory stamps and the PDB GUID differ; the checksum
and every other byte equal) (`perf/evidence/0504/4808/defoff/`). So the `#line` after each of the 27 blocks keeps every
`__LINE__`, and with the define off the package adds nothing to the product DLL.

### 4.5 Timing and memory on oldpc (D178 development pair, plain release arms)

`[L, 2026-11-22 23:58-2026-11-23 00:20 EST, oldpc, quiet job 20261122-235726-c21d: alone, undisturbed, foreign cores
0.035; GPU NVIDIA GeForce RTX 2080, driver 32.0.16.1088 (2026-07-21)]`: `perf/speedkit/pair.py --a pin=<b84aa3e9> --b
on=<55ACD8E9> --scenario H --runs 3 --turns 15 --layout-bin <server-build>/bin` (MC #10948), H timed 301-315, both arms
in the pin layout (server `43c1cc20`), AI logging off, 0438's statistics-on database; `perf/tbjobs/analyze.py --ref pin`.

| Arm | DLL | s/turn mean (sd, cv) | 95 % CI | memory after 10 turns (MB) | peak private (MB) | growth MB/turn |
|---|---|---|---|---|---|---|
| pin | `b84aa3e9` | 13.909 (0.029, 0.21 %) | [13.836, 13.982] | 331.3 / 331.7 / 332.7, mean 331.9 | 357.5 / 358.3 / 359.1 | 1.25 / 1.87 / 2.17 |
| on (TRADE + TR4 + TR7 + TR8) | `55ACD8E9` | **12.536** (0.015, 0.12 %) | [12.498, 12.575] | 338.2 / 340.0 / 341.6, mean **339.9** | 364.2 / 365.2 / 366.4 | 1.52 / 1.83 / 1.44 |

**on - pin: -1.373 s per H turn (-9.87 %), 95 % CI [-1.434, -1.312], significant** (detectable about 0.054 s). The
statistics of the two arms' first runs: **IDENTICAL** (14 tables, 362,705 rows, 300-316). Memory: **+8.0 MB after 10
turns** (D151's metric) and +7.0 MB peak private, against the prototype's +35.5 MB peak on H (laptop, 0437); part one's
estimate was +4 to +9 MB. This is a D178 development pair (n = 3 per arm), grade B by `docs/briefs/PERFORMANCE.md`: a
default-on claim needs grade A (6 or more interleaved runs per arm). Why the numbers moved `[I, from 4.4]`: on H 82.6 %
of the trade-path searches are answered from the store (each a validation over about 3,900 touched plots, memoised per
rebuild, plus the rebuild of the result from the tree), and the store keeps about 4 MiB; the prototype (TR3 alone, 64.7
% reused, laptop) gave -0.79 s (-4.4 %). TR7's and TR8's shares are not separated (one arm carries all four). Evidence
`perf/evidence/0504/4808/oldpc-c21d/`.

**PGO arms, each with its own trained profile** `[L, builds 2026-11-23 00:27-01:22 EST on the workstation; pair 01:23-01:43
EST, oldpc, quiet job 20261123-012245-e6b7: alone, undisturbed, foreign cores 0.028; same GPU and driver as above]`:
`perf/evidence/0504/4808/pgo.sh` (4807's method, one heavy job at a time, MC #10881): per arm a `pgo-instr` build, the
training `tools/x64-dll/pgo/train.py --sets H,M,S` in a copy of the pin layout, then `release --profile <its own
profile>`; pin = `1b87dd185` + the marker defines (profile `10613E88...`, DLL **`004B94A6`**), on = `42ca322ec` + markers +
TRADE TR4 TR7 TR8 (DLL **`EFA4A7A0`**); lock records `perf/evidence/0504/4808/pgo/` (profiles not committed). Pair as above,
H 301-315, 3 per arm:

| Arm | s/turn mean (sd, cv) | 95 % CI | memory after 10 turns (MB) | peak private (MB) |
|---|---|---|---|---|
| pin, PGO | 12.162 (0.016, 0.13 %) | [12.122, 12.203] | 334.1 / 335.6 / 334.5, mean 334.7 | 359.7 / 360.6 / 357.0 |
| on, PGO | **10.907** (0.006, 0.05 %) | [10.893, 10.921] | 339.5 / 340.2 / 337.4, mean **339.0** | 368.3 / 365.4 / 365.8 |

**on - pin: -1.255 s per H turn (-10.32 %), 95 % CI [-1.299, -1.212], significant**; statistics **IDENTICAL** (14
tables, 362,705 rows); memory +4.3 MB after 10 turns. So the package keeps its share under PGO (plain -9.87 %, PGO
-10.32 %); PGO itself takes about 1.7 s off the pin's H turn here (13.909 -> 12.162: across two jobs, not one set, so
not a claim) (`perf/evidence/0504/4808/oldpc-e6b7/`). Grade B (n = 3), as above.

### 4.6 The 43-civ variant and the D157 stress map (headless, workstation, functional)

Fast 43-civ builds (`kb43.sh`: `build_as_pin.py --config fast --major-civs 43`, the pin's markers): pin43 `65FA9C6A`,
on43 `6F9BBDBC` (TRADE TR4 TR7 TR8), verify43 `C3F99BBD` (+ `_VERIFY`, `_STATS`), each in a copy of the pin layout
(one `server.exe` serves both player counts).

**The 30-major Large fixed-seed game 0 -> 101** (`server/tests/specs/continents-large-30majors-fixed-seed.json`, 4807's
g43) `[L, 2026-11-23 01:34-01:46 EST]`: **on 0..100 IDENTICAL, verify 0..100 IDENTICAL (15 tables, 179,253 rows)**;
verify TRADE 14,191 checks / 0 differences, TRADE_TR7 17,848 / 0, TRADE_TR8 54 / 0; would-reuse 80.1 %; store 0.34 MiB
(170 entries) at turn 100 (`perf/evidence/0504/4808/g43/`).

**The D157 stress map, 50 turns** `[L, 2026-11-23 01:46-02:07 EST]`: 9073's `TS1.20-T200` (42 AI majors, 20 city states,
Tectonic, Marathon) -> 251, compared 200..250, 9071's database made statistics-on (`perf/evidence/0438/dbinfo.py
--make-stats-on`, content `02b5faa4...` before the switch), the VP neutral toolkit game folder, 9074's no-victory probe,
the three 43-civ DLLs: **on IDENTICAL, verify IDENTICAL (15 tables, 174,844 rows)**; verify TRADE 18,779 checks / 0
differences, TRADE_TR7 21,454 / 0, TRADE_TR8 7 / 0; would-reuse 87.7 %; the store 0.96 MiB (272 entries; bitsets 0.65 MiB
of it: the map has 20,160 plots) at turn 250. **No crash in any arm**; CvAssert.log the same two asserts in every arm
(`CvGame.cpp:5992` "Failed to generate diplo response query", `:6086`, stock behaviour, 4807's 8.7) (`perf/evidence/0504/4808/stress/`).
Memory on the 43-civ variant: part one's estimate for the prototype's form was 100-120 MiB; the product form holds
0.34 MiB (Large, 30 majors, turn 100) and 0.96 MiB (stress map, 42 majors, turn 250) `[L]`.

### 4.7 The client: windowed S4 pair and the soak (the two-thread items of the Architect's review section 2)

**Windowed S4 pair, M 150 -> 160: IDENTICAL** `[L, 2026-11-23 02:10-02:26 EST, workstation, test instance c5h-a
(EXE build 4390913, claimed by 4808, MC #11090 / MC-B #11093), no-focus launch through perf/profilekit/acceptance.py,
dialog watcher: no box]`: `perf/evidence/0504/4808/winpair.sh` (4807's winpair/winarm, unchanged method): per arm
`provision.py set-proxy c5h-a --bin <arm bin> --proxy <the 0.1b pin's proxy>`, `TS0438-M-T150` loaded, 10 AI turns,
`SQLITE_LOGGING` on for the run (backed up and restored by SHA-256, restore rc 0 per arm), `set-proxy --original` after each
arm (rc 0; the final extra call refuses, "not proxied", as in 4807). The proxy was built for this pin:
`proxy/build_proxy.py --src <keep>/src-x64-1b87dd185 --out F:/c5-64bit-work/4808/proxy` (65 s, purity test passed before
for these inputs) `452A1FE3...EEF1`. Binaries read back from `acceptance-run.json`: EXE `04cfdc71`, proxy `452a1fe3`,
server `43c1cc20`, DLL pin `b84aa3e9` / on `55acd8e9` (release). `statscmp.py`: **15 tables, 32,293 rows, IDENTICAL** (the
row count of 4807's and 4804's windowed pairs). `provision.py verify c5h-a --quick` rc 0 after (`perf/evidence/0504/4808/win/`).
So in the client, with the EXE's ui thread calling the DLL during the AI turns, the package plays the pin's game.

**Client soak with the verify build: PASS, 25 AI turns, 0 differences, no crash, no box** `[L, 2026-11-23 02:27-02:42 EST,
c5h-a, the same claim]`: `perf/evidence/0504/4808/soakrun.sh` (4807's `soak/soakrun.sh` and `soak.py` unchanged in
method: the verify layout set into the instance with the pin's proxy, a renamed copy of `TS0438-M-T150`, 25 human turns
ended by `turns.end_turn`, and during the AI turns cycles of open a screen, hover 8 points of it, close it: city screen,
military overview, trade route overview, economic overview). Binaries read back: EXE `04cfdc71`, proxy `452a1fe3`, DLL
**`b88de477`** (TRADE + TR4 + TR7 + TR8 + VERIFY + STATS), server `43c1cc20`. 49 screens opened during AI turns (trade
10, city 14, military 12, economic 13), 25 of them still not the human's turn when closed; 392 hovers; AI turn walls
21.9-43.2 s (mean 28.3). `VP64SpeedTotals.csv` (to turn 174): **TRADE 11,588 checks / 0 differences**, TRADE_TR7 13,488 / 0,
TRADE_TR8 43 / 0, no `VP64SpeedDiffs.csv`; statistics: 12,892 searches, would-reuse 90.0 %, memo restarted after a lock
yield 0 times (no raise inside a rebuild scope even in the client). The game ended by the harness's stop at turn 175 (EXE
exit 15: "not a crash code"), no minidump; dialog marker empty. One `CvAssert.log` line: `CvPlayer.cpp:34145`, end-turn
blocker 10 (`ENDTURN_BLOCKING_CITY_RANGE_ATTACK`) still set when the harness forced the human's end turn `[I: made by the
forced end turn with a city able to fire; the verify build plays the stock results, so the package cannot change it]`
(`perf/evidence/0504/4808/soak/`). After the run: `set-proxy --original` rc 0, `provision.py verify c5h-a --quick` ok;
c5h-a released 02:45.

### 4.8 Acceptance status (2026-11-23 02:45)

| Item | State |
|---|---|
| design note part one accepted by the lead and the MC | yes (lead MC #7185, MC #10871) |
| reuse with verify, negative control caught | yes: 0 false reuses on M, H, E, 0-300, 43-civ game, stress map, client soak; SPOIL caught on M and H; SPOIL_EVERY DIFFERENT |
| gaps closed: river edges hashed, store emptied at init/load | yes (`RiverBits`; `GameReset` in `CvMap::uninit`) |
| TR4 with verify deciding; TR7, TR8 each with its counter | yes |
| define off byte-identical except build ids | yes, IDENTICAL-EXCEPT-BUILD-ID against `b84aa3e9` |
| define on IDENTICAL M 150-160, H 300-305, E 0-50; D24 | yes: fast build `0746373D` M, H, E, D24 PASS; the release build `55ACD8E9` M, H, E IDENTICAL too (`[L, 2026-11-23 02:47-02:52 EST]`, `perf/evidence/0504/4808/id-onrel/`) |
| verify 0 false reuses on M, H, a fixed-seed game 0-300 | yes |
| coverage per item | yes: the statistics rows (searches, reuses, misses by kind; TR7 fast/fallback; TR8 calls) |
| 43-civ once, D157 stress map 50 turns | yes, IDENTICAL, no crash |
| memory after 10 turns per arm (D151) | +8.0 MB (plain), +4.3 MB (PGO) on H, oldpc |
| oldpc D178 pairs, plain and PGO arms | -9.87 % and -10.32 % per H turn, significant, grade B (n = 3) |
| windowed S4 vs S4 M 151-160 | IDENTICAL |
| client soak with the HI sweeper's screens | PASS (4807's soak method on the sweeper's action layer, as 4807 did) |
| not done | grade A timing (6 or more runs per arm; needed before default-on, PERFORMANCE.md); D24 on the release build (done on the fast build); the 43-civ and stress-map runs and the 0-300 game used fast builds; M timing pair (H only); TR7's and TR8's separate shares of the saving |

## 5. Re-base on VP 5.5, ticket 5320

Written by impl-5320 (epic 0562, account B), 2026-12-06 from 01:32 EST. Phase 1 only (code and offline builds; no game,
no timing). Fork clone `C:/c5-64bit-work/5320/fork`; evidence and every command in `perf/evidence/0562/5320/`
(`rebase.txt`, `statics.txt`, the scripts). Line numbers in this section are `bc9f5dde3`'s. **`bc9f5dde3` is now main's
x64 pin** (merged with ticket 0960 at main `add1b58a4`, 2026-12-06 07:4x; `deps/dll.lock`); every "pin" in this section
means that commit.

### 5.1 What moved, and how each conflict was resolved `[C]`

- **Base.** Fork branch `perf/speed-trade-55` **`1ae1b885f`**, one commit on **`bc9f5dde3`** (`x64-0960-on-0.1b7`, VP 5.5,
  the coming x64 pin of ticket 0960), from 4808's `1b1871dfe` + `42ca322ec` on `1b87dd185` (cherry-picked, then squashed
  into one commit for the MC's pin batch). Every line is an addition (numstat: the plan's 4.1 table exactly).
- **Same code.** `VP64SpeedTrade.h` and `.inl` are 4808's blobs; in each of the 7 edited files the added lines, with
  the `#line` numbers masked, hash the same as 4808's. Only the hunks' places and the `#line` numbers moved.
- **Conflicts (2).** `CvGameCoreDLLPCH.h`: `bc9f5dde3` puts the `VP64_DEFER_AI_DIPLOMACY` include where 4808's went;
  both kept, the trade include after it. `VP64SpeedVerify.h`: the pin's policy and missionary lines (with the pin's own
  `#line 211`) where 4808's `VP64SpeedInfo.txt` lines went; both kept, the trade lines after the missionary lines,
  then `#line 235` and the pin's `#line 211`. These are the kit's per-package lines in `Log::WriteInfo`
  (`perf/speedkit/README.md`, pattern item 2), not a kit change; no other line of the shared header is touched.
- **`#line` numbers.** 19 of the 24 came over with 1b87dd185's numbers that are wrong on the new base (off by -66 to
  +376 lines; the 2 in `UpdateTradePathCache` and the 1 at the top of `CvAStar.cpp` still fit, the 2 in the
  conflicts were set by hand). They now name
  `bc9f5dde3`'s *logical* line: the base already has `#line` lines of the pinned packages (`CvAStar.cpp` 2271, 2278,
  3615, 3633, 3639 for SMALLHEAP; `CvMap.cpp` 863, 868; `VP64SpeedVerify.h` 235), so the physical count of 4807's
  `linecheck.py` would set `CvAStar.cpp`'s numbers 8 to 28 too high and `CvMap.cpp`'s 6 too high. Set and checked by
  `perf/evidence/0562/5320/linecheck55.py` (4807's check following the base's own `#line` lines): OK, 7 files, 27
  blocks. **A later package re-based onto a pin that carries `#line` lines should use it.** The define-off byte check
  is the proof (5.3).
- **Hook points.** `GetMultiplePaths`: the lookup still sits after `Configure` under the lock and the store after the
  destination loop before the final release; 5181's two `SMALLHEAP` blocks are inside that loop (`reserve`, then
  `std::move(path)` into `result`) and the store reads `result`, which holds the same paths either way. 5.5's other
  path-finder changes (an indexed open-list heap with sift up/down instead of `make_heap`, the `LandUnitSimple`
  split, `GetPlotsInReachSimple`) touch none of the four trade callbacks (unchanged since 1b87dd185) and add no
  raise; the reuse argument needs only that the same search code produced the kept result, which holds. TR7's inputs
  (`GetAllPotentialTradeRoutesFromCity`, `CanCreateTradeRoute`, `GetValidTradeRoutePathLength`) changed only by
  `size() == 0` -> `empty()` style edits; `EVENTS_TRADE_ROUTES` is still 0 (`NewCustomModOptions.xml`:1109). TR8's
  invariant holds: `m_buildingsThatExistAtLeastOnce` is still kept by `SetNumRealBuildingTimed` (CvBuildingClasses.cpp
  5987-6000), `SetNumFreeBuilding` (6236-6250) and `Read` (5468-5470).

### 5.2 Statics and their two-thread answers at `bc9f5dde3` `[C]`

The set is 4.3's (`g_s`, `g_iLockYield`, `g_stats`, `g_pCsv`, `g_bCsvTried`; `vp64speed::Log` in verify and spoil
builds; nothing for TR7, TR8) and the answers of 4.3 hold. What was re-read for them:

| Question | At `bc9f5dde3` |
|---|---|
| where the DLL lets go of a lock it holds | still the seven hooked places: the five `LuaSupport::Call*` and the two tactical-AI `Sleep(1)` hand-overs (12540, 12988). Every other `ReleaseGameCoreLock` releases its own take (`!bHadLock` sites, `CvDllGame`/`CvDllPlayer`, and new in 5.5 `CvPlayerTrade::UpdateTradeStats` 4691-4731, ui thread, `TryGameCoreLock`). |
| 5.5's deferred hooks (`DeferHook` in `CallHook`, scopes in `CvPlayer::acquireCity` and `CvCity::kill`) | a deferred hook returns before the release, so no other thread runs there; `Flush` raises each one through `CallHook` at depth 0, through the hooked release, which bumps the counter. Exact either way. |
| the two `Sleep(1)` blocks | text unchanged; their functions gained the no-progress floor and the root slot table (`FindBestUnitAssignments`) and the support-checkpoint test (`AddSupportMoves`), none of which opens a trade scope or touches a trade static |
| the scope | `Begin`/`End` still wrap `UpdateTradePathCache`'s origin-city loop (unchanged function); `Begin` opens a scope only on `IsGameCoreThread()`; lookup, store and touch check the scope's thread id; the ui thread keeps its own `m_lastTradePathUpdateUi` |

The full list with one answer per static: `perf/evidence/0562/5320/statics.txt`.

### 5.3 Builds and the define-off check

Workstation, 2026-12-06 (held 01:57-02:31 by MC-B's disk hold, #32195/#32206; MC-B's YES #32242). Every run through
main's `quietlock.py run` (below-normal priority) with `C5_JOB_OWNER=impl-5320`; the tools are those of a read-only
detached worktree of `origin/task-0960-pins-on-release-line` (`C:/c5-64bit-work/5320/r0960`, HEAD `0a1cffe5f`), whose
`deps/dll.lock` names `bc9f5dde3`. Records: `perf/evidence/0562/5320/rebase.txt`, `defineoff.txt`, `defineoff.json`.

- **Define-off byte check `[L]`, 02:33-03:11: `IDENTICAL-EXCEPT-BUILD-ID`.** Route: **control**. That lock names the
  commit, but its `release` line still names the previous pin's layout (`x64-a2627c8a-p957531e`, not on disk), so
  `defineoff.py` stops at its input check. `perf/evidence/0562/5320/defineoff_control.py` runs `defineoff.py`'s own
  steps and environment (epoch of tools `957531e59`, offline, `VP64_MARKER_DEFINES=0`, no `CL`), builds `bc9f5dde3`
  itself the same way and compares with `dllcmp.compare`: branch `2958EA5D...`, pin `C0A2CC53...`, both 16,625,152 B;
  only the PE and debug time stamps and the PDB GUID differ (the checksum is equal). Release links 307 s and 348 s, peak
  9.6 GB private; one LTO START/END pair on 0136 (#32283/#32295), after waiting 19 min for 5264's link to end. The next
  package whose base lock lacks its release layout can use the driver (`--repo <worktree with the lock>`).
- **Fast builds `[L]`, 03:13-03:22: all three compile and link clean.** `b-on` (`TRADE`, `_TR4`, `_TR7`, `_TR8`)
  `AEF84B66...`, `b-verify` (+ `_VERIFY`) `FB69D29E...`, `b-spoil` (+ `_VERIFY`, `_SPOIL=1000`) `96AB7AB7...`, 143-166 s
  each; 0 errors, and the same 86 warning lines (220 occurrences / 84 sites of `-Wdeprecated-declarations`) as the
  define-off build of the branch (`warncmp.py`): no new warning.
- **With the pin's marker defines `[L]`, 03:28-03:43: `IDENTICAL-EXCEPT-BUILD-ID` too.** The kit's `build_as_pin.py`
  sets `VP64_MARKER_DEFINES=0`, so the runs above have every package define off, while the shipped `bc9f5dde3` DLL has
  seven on (`HIDDEN_EMBARK`, `SPEED_DANGER` + `_DG7`, `DEFER_AI_DIPLOMACY`, `SPEED_SMALLHEAP`, `SPEED_POLICY`,
  `SPEED_MISSIONARY`; the r0960 `build.py` marker table). The same check with those in `CL` for both builds (`--markers`,
  as 4808's `defoff.sh` did for the 0.1b pin's three): branch `976B8141...`, pin `6D9D76EF...`, both 16,677,376 B, only
  the build identity differs; LTO START/END #32316/#32318. The fast builds were repeated with the markers on as well
  (`MARKERS=1 fastbuilds_5320.sh`, 03:43-03:50): `b-on-m` `A570652D...`, `b-verify-m` `F6E9E5F7...`, `b-spoil-m`
  `4CC18F4E...`, clean, the same 86 warning lines as the markers-on base. **Use these for phase 2's identity and verify
  runs**: a candidate without the markers is not the shipped configuration plus the package.

Folder `C:/c5-64bit-work/5320`: 4.7 GB at the end of phase 1 (fork clone, the r0960 worktree, both define-off trees and
the six fast build trees, source copies deleted), kept until the lead merges (E13).

### 5.4 Not verified yet

Everything after the builds: identity (G/L/S and the fixed-seed game), D24, verify and the negative controls, the 0-300
verify game, the 43-civ variant, the windowed S4 pair and the client soak, memory after 10 turns, timing. The define-off
check by the control route compares against a pin DLL built by the same tools in the same hour, not against a laid-out
release file of the pin, and in the plain `release` configuration, not the shipped `release-pgo`. Whether 5.5's changes to the A* open list change *how often* a reuse hits (a
statistics question, not one of exactness) is unmeasured.

### 5.5 Phase 2: headless identity and verify on the laptop (prepared 2026-12-06; results below when run)

Prepared by impl-5320 from 2026-12-06 03:58 EST on lead-0562's order (phase 1 accepted, MC-B #32338); runs only on MC-B's
grant. Job `perf/evidence/0562/5320/job5320.py` (the check mode of 0964's `job0964.py`), submitted by `submit5320.py`
with the inputs of `inputs.json` (`inputs5320.py`, every source on C: in `C:/c5-64bit-work/5320/in` and the build
folders, staged by `stage_5320.sh`; nothing on F:). Functional jobs (not quiet, never timed), one run per arm, AI
logging off, the statistics database compared table by table (`statscmp`, round 1).

| Game | Window | Arms | Pass |
|---|---|---|---|
| G | VP55-HUGE_0350-B 350 -> 355 | pin, on, verify, spoil, spoilevery | on, verify, spoil IDENTICAL to pin; verify: TRADE checks > 0, 0 differences (TRADE, TR7, TR8 rows); spoil: spoils >= 1 and differences >= 1 (caught); spoilevery DIFFERENT (the negative bites) |
| L | HI-0771-LC21B55-T200 200 -> 210 | the same | the same |
| S | Standard fixed seed 0 -> 50 | the same | the same |
| V300 | Standard fixed seed 0 -> 300 | pin, verify | verify IDENTICAL, 0 differences |
| C43 | Large 30 majors fixed seed 0 -> 100 | pin43, on43, verify43 (fast 43-civ builds) | on43, verify43 IDENTICAL, 0 differences |
| D24 | tiny, standard (`run_d10.py --allow-subset`) | the define-on DLL (fast `b-on-m`; a release one needs an LTO link) in a copy of the pin's bin, against the 32-bit pin 536ab00f1 | PASS; workstation only (needs c5h and the 32-bit pin), when MC-B opens it |

Arms: pin = bc9f5dde3's shipped release-pgo DLL `34333393...` with its `server.exe` `ee255619...`; on / verify / spoil /
spoilevery = the fast builds with the pin's seven marker defines (`b-<arm>-m`; `_SPOIL=1000`, `_SPOIL_EVERY=1`, every kept result wrong, as 0964); the
43-civ arms are fast builds of `kb43_5320.sh`. Every arm uses the pin's `server.exe` and libraries. MC-B's GO #32373
(04:19); D24 waits (the workstation is closed to headless games, MC #32341).

Runs `[L]` (laptop; fetched to `C:/c5-64bit-work/5320/tb-<job>`):
- **J0 smoke** `20261206-042035-ae7c`, 04:24-04:28: every game to start + 2 ran (G 88 s, L 49 s, S 30 s, V300 12 s, C43
  26 s); on IDENTICAL to pin in G, L, S and C43; verify and spoil IDENTICAL, the verify catching the spoiled kept result
  (G: TRADE 1,616 checks, 1 difference = the 1 spoil, TR7 2,494 / 0, TR8 5 / 0; L: 1,396 / 1). Two faults of mine, fixed
  before J1: the series child joined the out folder twice, so `judge()` found no totals; and `_SPOIL_EVERY=100` gave
  4 wrong kept results a turn, too few to reach a decision in two turns, so the negative arm is now `_SPOIL_EVERY=1`.
- **J1 G, L, S** `20261206-043201-b82a`, 04:33-04:42 (`perf/evidence/0562/5320/j1-judge.txt`):

  | Game | on vs pin | verify (IDENTICAL to pin) | spoil (verify on) | spoilevery |
  |---|---|---|---|---|
  | G 350-355 | IDENTICAL, 15 tables, 56,752 rows | TRADE 5,262 checks / 0 differences, TR7 7,316 / 0, TR8 12 / 0 | IDENTICAL, caught (1 spoil, 1 difference; 7,254 stores) | DIFFERENT |
  | L 200-210 | IDENTICAL, 16 tables, 64,693 rows | TRADE 8,112 / 0, TR7 9,590 / 0, TR8 36 / 0 | IDENTICAL, caught (1, 1; 9,530 stores) | DIFFERENT |
  | S 0-50 | IDENTICAL, 16 tables, 20,249 rows | TRADE 248 / 0, TR7 304 / 0 | not armed: 290 stores, fewer than its n = 1,000, so no spoil happened | DIFFERENT |

  The job's exit 1 comes from the S spoil row only (the rule wants a spoil). The verify catching a spoil is shown on G
  and L, as the phase asks.
- **J2 V300, C43** `20261206-043334-b7ae`, 04:34-04:55, exit 0, `job5320: PASS` (`j2-judge.txt`): the Standard fixed-seed
  game 0 -> 300, verify IDENTICAL to pin (16 tables, 1,012,228 rows), TRADE 88,371 checks / 0 differences, TR7 104,978 / 0,
  TR8 381 / 0 (865 s for both arms); the 30-major Large game 0 -> 100 with the 43-civ builds, on43 and verify43 IDENTICAL to
  pin43 (16 tables, 172,259 rows), TRADE 11,113 / 0, TR7 14,590 / 0, TR8 41 / 0 (385 s for three arms).

So on VP 5.5 (bc9f5dde3, shipped release-pgo pin against fast define-on builds with the pin's markers) the package plays
the pin's games in every window, the verify mode finds 0 false reuses over 113,106 checked searches (TRADE rows of G, L, S, V300, C43), the spoiled
kept result is caught, and every-result spoiling changes the game. Not yet: D24 (workstation), memory after 10 turns and
timing (oldpc), the windowed S4 pair and the client soak, a release define-on build in an identity window.

### 5.6 Phase 3: the client on the laptop, S4 pair and soak (prepared 2026-12-06; results below when run)

Prepared by impl-5320 (second run) from 2026-12-06 05:03 EST on lead-0562's order; runs only on MC-B's grant. The
workstation is closed to game instances (MC #32341) and a client needs a game, so both items run as headed testbed jobs
on the LAPTOP's VP 5.5 copy `tb1-55` (MC-B #32403); no focus guard there (D63). Driver
`perf/evidence/0562/5320/client5320.py`, submitted by `subcl5320.py submit` (ship folders staged by `subcl5320.py stage`,
hashes in `inputs-client.json`). Every game goes through `tools/testbed/jobs/product_path.py` unchanged (the D33 product
path: proxy, `server.exe`, composite; its prep, the harness launch with the dialog watcher (D155), the stop, the restore by
SHA-256 and `provision.py verify`). What moved from 4.7's workstation form: the instance (a test machine's copy instead of
`c5h-a`), the launch (product_path instead of `perf/profilekit/acceptance.py`), the window (L = HI-0771-LC21B55-T200 200 ->
210 on VP 5.5 instead of M 150-160 on 5.4.8) and, in the soak, the turn loop (4807's soak cycles run inside
product_path's game in place of `headed_probe.play_turns`; the cycles, screens, hovers and closes are 4807's code).

Inputs (every arm the same `server.exe` `ee255619`, x64 libraries, proxy and composite):

| Part | File | SHA-256 |
|---|---|---|
| pin DLL | bc9f5dde3 shipped release-pgo (0960's build) | `34333393...` |
| on DLL | fast, the pin's 7 markers + TRADE TR4 TR7 TR8 (`b-on-m`, phase 2's) | `A570652D...` |
| verify DLL | on + `_VERIFY` (`b-verify-m`) | `F6E9E5F7...` |
| proxy | bc9f5dde3's, built with that `server.exe` by 0960 (`srv-pgo/proxy`) | `0b3af025...` |
| composite | beta 7's shipped `shell_composite.dll` (take 5083's ship) | `911d82b6...` |
| save | HI-0771-LC21B55-T200 (Large, 21 majors) | `3a660ea8...` |

Jobs and pass lines (each `out/client5320.json`, the last log line `client5320: PASS`):

| Job | Command after `subcl5320.py submit --grant <G> --name <n> --expect-min <m> --` | Pass |
|---|---|---|
| J3-0 | read-only `perf/evidence/5226/cfgpeek.py --instance tb1-55` (the runbook's tb.py line) | `[DisableSystems]` all 0 and verify ok (the 5226 trap) |
| J3-1 smoke | `--mode pair --turns 2` | both arms played, stats.db found in each, on vs pin IDENTICAL |
| J3-2 S4 pair | `--mode pair` (10 AI turns per arm, `SQLITE_LOGGING` on for the arm, put back by SHA-256) | on vs pin `statscmp` IDENTICAL, same LOUD count in both arms; if DIFFERENT, a pin2 arm runs and pin2 vs pin says client noise or change |
| J3-3 soak | `--mode soak` (25 AI turns, verify layout, screen cycles during the AI turns) | 25 turns, no box, TRADE checks > 0, 0 differences in TRADE, TRADE_TR7, TRADE_TR8, no `VP64SpeedDiffs.csv` rows |

Results `[L]` (impl-5320, third run, 2026-12-06, laptop, copy tb1-55, EXE 4390913):

- **J3-0** (job `20261206-054416-9be9`, 05:44-05:45): exit 0. `[DisableSystems]` has 24 keys, all `= 0`; config.ini
  SHA-256 `d27224db...`; `provision.py verify` ok (rc 0).
- **Host facts of tb1-55** (read-only `perf/evidence/0562/5320/peek5320.py`, job `20261206-054758-62df`, exit 0): exactly
  one `NewCustomModOptions.xml` carries `SQLITE_LOGGING` (`MODS/(1) Community Patch/Database Changes/`, value `0`); no
  `stats.db` anywhere in the copy's user folder before the client jobs (the proxy's server writes its own under the
  server run's `host/cache/stats.db`, research/03 evidence 0313, which product_path's restore moves into
  `OUT/vp64-runs`); 26 autosave files.
- **Trap: a copy that is "not a clean start".** J3-1's first submit (`20261206-055110-36ab`) ended exit 1 with no game
  started: product_path's prep refused (its exit 2) because `<user>/VP64/reports/20261204-233312/` (6 files of an
  earlier failed start: server-start, composite-refused) was left on tb1-55. The remedy is product_path's own
  `--phase clean --instance <copy>` as a granted job (`20261206-055445-4b0e`, exit 0: it moves the folder into the
  job's `out/cleaned/`, refuses saves, verify rc 0). A client job on a test machine's copy should expect this after any
  earlier failed product start on that copy.
- **Trap: `lto_open.py`'s rule A pattern.** Its first form matched `RULE A START 5234` but not `RULE A START: 5234`
  (with a colon, as 5234 v4 posted it, #32485), so it read 0136 as clear while a rule A ran. Fixed 2026-12-06 05:53
  (`RULE A (START|END):?\s*(\d{4})`); no build had started on the wrong reading.
- **J3-1 retry** (job `20261206-055616-4f90`, 05:56-06:02): exit 1, pin arm only. The game ran: 2 AI turns, LOUD 22
  (server.log 20 "a Unit instance ... is no longer live" (issue 0314), shell_composite.log 2 lockstep `held_skip`),
  autosaves equal. **Item (b) answered `[L]`:** with `SQLITE_LOGGING = 1` the game writes `stats.db` into the copy's
  `<user>/cache/`, not into the server's run folder, and leaves a `stats.db-journal` there (zeroed header, held by no
  process: journal_mode PERSIST after a commit). **Driver bug (client5320.py, fixed 06:1x):** product_path's restore runs
  `provision.py verify` while the driver still holds `NewCustomModOptions.xml` at `SQLITE_LOGGING = 1`, so verify's
  only error was that file's hash and product_path exited 7 (its pre-restore code was 5, the LOUD lines). product_path
  has no pre-restore hook or extra-file option, so the fix is the rule MC-B granted (#32542).
- **Pass line of J3-1 and J3-2, written before the rerun (2026-12-06 06:1x, lead-0562 #32544, MC-B #32542):** an arm
  counts as played and restored when product_path exits 0 or 5, or when it exits **7 accepted by rule**: its restore
  record shows set_ini rc 0, vpproxy.ini back to the recorded hash, set-proxy --original rc 0, frontend restore rc 0 and
  backup restore ok; its verify's error list is exactly the one line `user: hash Documents\My Games\Sid Meier's
  Civilization 5\MODS\(1) Community Patch\Database Changes\NewCustomModOptions.xml`; and the driver's own
  `provision.py verify` after putting the file back gives rc 0. Then the arm's code is product_path's pre-restore one (5
  with LOUD lines). The job's log prints "ACCEPTED BY RULE (MC-B #32542)" and the final line prints each arm's code with
  product_path's raw exit beside it; `client5320.json` holds `pp_exit_raw` and `accepted_by_rule`. Any other 7 fails.
  The arm's own stale `stats.db-journal` (zeroed header, no holder) is copied into the arm's `out/` and removed after the
  arm, and an orphan one (no `stats.db` beside it) before an arm. The pair passes only when on vs pin `statscmp` is
  IDENTICAL and the LOUD lines are the same per log file in count and in kinds (first lines with numbers, addresses and
  times taken out) in both arms. Offline check of the rule on this job's record: `check_client_fix.py` PASS (7 -> 5 with
  verify rc 0; 7 stays with verify rc 1, with a second verify error, with a failed restore step).
- **J3-1 PASS** (job `20261206-060800-3b05`, 06:08-06:19, driver @0fd4f9b6b): exit 0, `client5320: PASS`. pin and on, 2 AI
  turns each (T200 -> 202), 325 s per arm. `statscmp` on vs pin: 14 tables, 14,823 rows, IDENTICAL. LOUD 22 in each
  arm, the same per log and kind (server.log 20 issue-0314 "Unit instance no longer live", shell_composite.log 2
  lockstep `held_skip` fog-no-pair fog-install). Arm code (product_path raw exit): pin 5 (7), on 5 (7), both 7s
  accepted by the rule above with the driver's own verify rc 0. SQLITE_LOGGING put back by SHA-256, autosaves equal (4
  new ones removed per arm), the orphan journal of the retry and each arm's own journal backed up into `out/` and removed.
- **J3-2 PASS, the S4 windowed pair** (job `20261206-062035-ce58`, 06:21-06:45): exit 0, `client5320: PASS`. L 200 ->
  210 windowed, 10 AI turns per arm (pin 698 s, on 722 s, whole arm with load and restore). `statscmp` on vs pin: 16
  tables, 66,832 rows, IDENTICAL, so no pin2 arm. LOUD 22 = 22, same per log and kind (server.log 20 issue-0314,
  shell_composite.log 2 `held_skip`). Arm code (raw): pin 5 (7), on 5 (7), both by the rule above with own verify rc 0.
  Autosaves equal (20 new ones removed per arm). This is the two-thread item of the Architect's review section 2 for
  the client on VP 5.5: the package's trade-route results in the windowed product equal the pin's.
- **J3-3 soak** (job `20261206-064618-47fe`, submitted 06:46 by the third run: `subcl5320.py submit --host laptop --grant
  32448 --name "5320 soak" --expect-min 50 -- --mode soak`, driver with `VP64_SPEED_DIR = OUT/speed` @1774ff965; the
  verify layout `F6E9E5F7...`, L save from T200, 25 AI turns with 4807's screen cycles). The soak does not touch
  `SQLITE_LOGGING`, so the exit-7 rule of J3-1/J3-2 does not apply: product_path must end 0 or 5. Pass (MC-B #32448,
  table above): job exit 0, last line `client5320: PASS`, 25 turns played, no box (dialogwatch marker never exit 8),
  TRADE checks > 0, differences 0 in TRADE, TRADE_TR7, TRADE_TR8, no `VP64SpeedDiffs.csv` rows, autosaves equal. Item
  (d), the last host item untested before: where the verify DLL's `VP64SpeedTotals.csv` lands inside product_path (under
  `out/speed` when the environment reaches the server, else in a server run folder moved to `out/vp64-runs`).
  **Result: J3-3 PASS** `[L, 2026-12-06 06:47-07:13 EST, laptop, tb1-55, EXE 4390913]`: job exit 0, last line
  `client5320: PASS`, 1,555 s. product_path exit 5 (LOUD 22: server.log 20 issue-0314 "Unit instance no longer live",
  shell_composite.log 2, the same kinds as J3-1/J3-2; restore all steps ok: set_ini rc 0, vpproxy.ini back to its
  recorded hash, set-proxy --original rc 0, frontend restore rc 0, backup restore ok). 25 AI turns (T200 -> 225), 103
  soak cycles during the AI turns: city 14, military 25, trade route 20, economic 23 screens opened. No box (the job's
  per-step `dialogwatch.py marker` never exit 8). Verify counts: TRADE 21,558 checks 0 differences, TRADE_TR7 25,534
  / 0, TRADE_TR8 158 / 0; no `VP64SpeedDiffs.csv`. Autosaves: 26 before, 50 new ones removed, equal. **Item (d)
  answered `[L]`:** `VP64_SPEED_DIR` set in the driver's environment reaches the server through product_path's launch:
  the only `VP64SpeedTotals.csv` is `out/speed/VP64SpeedTotals.csv`, none in the run folders. Judged offline by
  `perf/evidence/0562/5320/judge_soak.py <fetch>` (PASS); fetch in `C:/c5-64bit-work/5320/tb-20261206-064618-47fe`. With
  J3-1 and J3-2 this closes phase 3: both two-thread items of the Architect's review section 2 hold on VP 5.5 in the
  windowed product.

### 5.7 Phase 4: PGO arms, training, the oldpc pair and the grade A series (prepared 2026-12-06; results below when run)

The arms of the timing (ticket acceptance: PGO arms, each with its own trained profile), as 4808 did in 4.5 but with the
training moved off the workstation: **pin** = bc9f5dde3 + the 7 marker defines, **on** = `perf/speed-trade-55`
`1ae1b885f` + markers + TRADE TR4 TR7 TR8. Both are retrained by the same job, so the harness of the training is the same
for both arms (the shipped pin's profile `9766958f...` was trained by `train.py` through `server/run_server.py` on the
workstation; reusing it for one arm only would compare two training harnesses).

1. **Instrumented builds** (workstation, two LTO links, LTO START/END on 0136 by the script, main's quietlock run):
   `python -I -X utf8 perf/evidence/0562/5320/pgo5320.py build pin instr`, then `... build on instr` (`--config
   pgo-instr` through r0960's `build_as_pin.py`, stubs of phase 1, out `C:/c5-64bit-work/5320/pgo/instr-<arm>`; obj trees
   deleted after each, about 9 min each).
2. **Training** (a functional testbed job, headless, never timed): `pgo5320.py inputs train`, commit, `pgo5320.py submit
   train --host <H> --grant <G> --name "5320 PGO train" --expect-min 30 -- --mode train` (`tjob5320.py`: per arm the sets
   of `tools/x64-dll/pgo/runs.py` for Release-5.5, G 350 -> 355, L 200 -> 210, S 0 -> 50, one run each with
   `LLVM_PROFILE_FILE`; pass per run: series exit 0 and exactly one non-empty raw profile, train.py's rule). Fetch
   `out/raw/*` to `C:/c5-64bit-work/5320/tb-<job>`, then `pgo5320.py merge pin|on --job-dir <that folder>` (llvm-profdata on
   the workstation: the test machines have no LLVM).
3. **Release-pgo builds** (two LTO links): `pgo5320.py build pin rel`, `... build on rel` (`--config release-pgo --profile
   <its own profile> --profile-unlocked`).
4. **D178 development pair on oldpc** (quiet): `pgo5320.py inputs time`, commit, `pgo5320.py submit time --host oldpc
   --quiet --grant <G> --name "5320 PGO pair" --expect-min 10 -- --mode pair` (G timed 351-355, L timed 201-210, 3 runs per
   arm, interleaved; memory per turn and `memAfter10MB` through `perf/speedkit/tbpair.py`'s install; round 1's statistics
   on vs pin by statscmp, which is also the release-pgo on build's identity in G and L). Pass: `tjob5320 pair: PASS`.
5. **Grade A series on oldpc** (quiet): `... --name "5320 PGO grade A" --expect-min 35 -- --mode grade` (12 runs per arm in
   G and L, then sampled runs G-pin-1, G-on-1, L-pin-1, L-on-1 by job0964's profile_run). Statistics: `python -I
   perf/tbjobs/analyze.py <fetch>/out/grade-G --ref pin` (and L); the function that moved: `python -I
   tools/x64-dll/pgo/profile_delta.py <fetch>/out/profile/G-pin-1/report.txt <fetch>/out/profile/G-on-1/report.txt`.

Expected `[I]`: oldpc ran 0964's G and L series of 12 runs per arm in 10.5 and 12 min (4.77 and 2.70 s per turn,
`perf/evidence/0964/oldpc-01b6/`); this package's share on 5.5 is not known (4808 had -9.9 % of an H turn on 5.4.8; G's
profile on the pin shows `TradePathWaterValid` 2.5 % and `TradePathLandValid` 2.1 % self, `GetMultiplePaths` 3.0 %).

Results `[L]` (2026-12-06, workstation builds; testbed jobs on the laptop):

- **P4-1** `[C]`: pin pgo-instr rc 0, DLL `87F41FEC...`, 376 s (05:28-05:34, second run); on pgo-instr rc 0, DLL
  `DBE0E9B5...`, 455 s (vcvars 30, pch 10, compile 48, link 361), 06:26-06:34, repeatability check OK (188 link inputs,
  none time-stamped), 39,022,080 bytes. Both under r0960's `build_as_pin.py --config pgo-instr`, main's quietlock run.
- **P4-2** training `[L]`: job `20261206-063800-4353` (laptop, functional slot, headless, beside J3-2), 06:38-06:44,
  exit 0, `tjob5320 train: PASS`. Six runs (pin and on, each G 350 -> 355, L 200 -> 210, S 0 -> 50), each series exit 0
  with exactly one raw profile written at the server's exit (11.55-11.60 MB each; item (a) of the grant answered).
  Merged on the workstation (`pgo5320.py merge <arm> --job-dir C:/c5-64bit-work/5320/tb-20261206-063800-4353`):
  pin `vp64-5320-pin.profdata` 11,246,032 B `6ad1a277...`, 47,450 functions; on `vp64-5320-on.profdata` 11,256,584 B
  `79da004e...`, 47,478 functions (the 28 more are the package's own functions). Both under
  `C:/c5-64bit-work/5320/pgo/profile-<arm>/`.
- **P4-3** release-pgo `[C]` (2026-12-06, workstation, step (c) of MC-B's order #32851/#32856, each link alone with
  LTO START/END on 0136, main's quietlock run below normal, r0960's `build_as_pin.py --config release-pgo --profile
  <own profile> --profile-unlocked`, started by `p43_5320.py --mode afterslot --after 32851`): pin rel rc 0, 338 s
  (10:58-11:03, #33043/#33046), DLL `425B4C07104CC9EDDBFA316B23C9D399B3BE88C902F9B720EB54827ACC386D26`, profile
  `6ad1a277...`; on rel rc 0, 331 s (11:04-11:09, #33047/#33048), DLL
  `31DD3227CA999799012307C677A5FC930DEA52DFB0009A49C831A6FD101ED2A2`, profile `79da004e...`. Records:
  `C:/c5-64bit-work/5320/pgo/rel-<arm>/pgo5320.json`; the timing inputs `perf/evidence/0562/5320/inputs-time.json`
  (`pgo5320.py inputs time`, 16 files, both DLL hashes checked against the build records). The on rel DLL's identity
  against pin is P4-4's round-1 statscmp.
- **P4-4** D178 development pair `[L]` (2026-12-06, oldpc, quiet place, job `20261206-111245-0c90` under MC-B's grant
  #33055, 11:14-11:19, exit 0, `tjob5320 pair: PASS`, quiet judge alone=True undisturbed=True foreign_cores 0.06;
  fetch `C:/c5-64bit-work/5320/tb-20261206-111245-0c90`). Identity of the release-pgo on build against pin, round 1
  statscmp: **G 351-356 IDENTICAL (15 tables, 68,036 rows), L 201-211 IDENTICAL (16 tables, 71,437 rows)**. Seconds per
  turn, 3 runs per arm, interleaved (computed from the ledger's `secPerTurn`):

  | game | pin runs | pin mean | on runs | on mean | on vs pin |
  |---|---|---|---|---|---|
  | G (huge, T351-355) | 3.8084, 3.7526, 3.7578 | 3.7729 | 3.3856, 3.4062, 3.4212 | 3.4043 | -9.77 % |
  | L (huge, T201-210) | 2.0845, 2.0814, 2.1069 | 2.0909 | 2.0289, 2.0179, 2.0334 | 2.0267 | -3.07 % |

  In both games every on run is faster than every pin run (G: on max 3.4212 < pin min 3.7526; L: 2.0334 < 2.0814). A
  pair of 3 runs is a development signal (D178), not a grade: the grade is P4-5. Memory: `memAfter10MB` is empty for
  these series (G times 5 turns and L 10, the field needs more than 10); peak private bytes, mean of 3: G pin 276.6 MB,
  on 279.2 MB (+2.6 MB; every on run above every pin run, on min 278.8 > pin max 277.1, so a real small cost of the
  package's store on G); L pin 245.6 MB, on 244.7 MB (-0.9 MB, inside L's run-to-run spread of 3-5 MB).
- **P4-5 grade A** `[L]` (2026-12-06, oldpc, quiet place, job `20261206-112036-5035` under grant #33055, 11:21-11:43,
  exit 0, `tjob5320 grade: PASS`; fetch `C:/c5-64bit-work/5320/tb-20261206-112036-5035`; the statistics files are kept
  in `perf/evidence/0562/5320/p45/`). In PERFORMANCE.md section 6 form:

  ```
  Metric / tool:        seconds per AI turn (mean of the server's per-turn times, boot and load apart),
                        perf/tbjobs/series.py through tjob5320.py --mode grade; statistics perf/tbjobs/analyze.py --ref pin
  Builds:               pin = release-pgo bc9f5dde3 + the 7 marker defines, own profile 6ad1a277, DLL 425b4c07;
                        on  = release-pgo fork perf/speed-trade-55 1ae1b885f + markers + TRADE TR4 TR7 TR8, own profile
                        79da004e, DLL 31dd3227; both with server ee255619 (the pin's), r0960 build_as_pin.py (P4-3)
  Game / config:        G = huge VP55-HUGE_0350-B, timed 351-355; L = huge HI-0771-LC21B55-T200, timed 201-210;
                        Release-5.5 databases; AI logging off; statistics logging on in both arms (each run writes
                        the stats.db that statscmp compares)
  Series:               12 interleaved runs per arm per game (pin/on order rotated per round), one process at a time,
                        oldpc quiet place (tb.py --quiet), G 11:21-11:31, L 11:31-11:41
  Result G:             pin 3.803 s/turn (sd 0.028, 3.764-3.836, 95% CI [3.785, 3.821]); on 3.381 (sd 0.030,
                        3.355-3.448, CI [3.361, 3.400]); on - pin = -0.4221 s/turn = -11.10 %, 95% CI [-0.4468, -0.3975],
                        detectable ~0.0331
  Result L:             pin 2.099 (sd 0.018, 2.080-2.130, CI [2.087, 2.110]); on 2.035 (sd 0.013, 2.016-2.058,
                        CI [2.026, 2.043]); on - pin = -0.0641 s/turn = -3.05 %, 95% CI [-0.0772, -0.0510], detectable ~0.0176
  Machine load:         machine CPU mean 15.9 %, max 36.6 % (8 logical cores; the job about 1 core); alone=True, no other
                        job, foreign CPU mean 0.077 cores (limit 0.10); undisturbed=False: 4 of 43 30-s windows above
                        the 0.15-core bound (max 0.444 cores 11:33:19-11:33:49: RuntimeBroker, explorer, MsMpEng,
                        svchost, SearchApp; the logged-on desktop session, D74). Without the runs that overlap those
                        windows: G -0.4190 (-11.03 %, pin n=10, on n=12), L -0.0581 (-2.78 %, pin n=9, on n=10)
                        (p45/grade-runs-vs-quiet-windows.txt); the overlapping L pin runs were the slowest pin runs.
  Profile before/after: one sampled run per arm and game (job0964's profile_run, first round), tools/x64-dll/pgo/
                        profile_delta.py: G total sampled cycles 61.35 -> 53.08 G (-13.5 %); inclusive
                        CvGameTrade::HavePotentialTradePath 15.48 -> 7.08 G (-8.40 G = -13.7 % of pin's total),
                        CvPathFinder::GetMultiplePaths 15.29 -> 7.81 G, CvAStar::FindPathWithCurrentConfiguration 28.65
                        -> 20.75 G, CvPlayerTrade::UpdateTradeConnectionValues 2.61 G -> not seen. L total 72.03 ->
                        70.46 G (-2.2 %); HavePotentialTradePath 8.11 -> 4.51 G, GetMultiplePaths 6.14 -> 3.66 G
                        (p45/profdelta-G.txt, profdelta-L.txt).
  Why it moved:         the package answers the AI's repeated potential-trade-route searches (HavePotentialTradePath
                        -> GetMultiplePaths -> the A* trade-path valid and cost functions) from its per-turn store
                        (TR3) instead of searching again (sections 1 and 4); G is a late huge game with many cities and
                        routes, so the searches are a larger share there (pin: HavePotentialTradePath 25 % of the turn)
                        than in L (11 %). The two arms are PGO builds with their own profiles, so inlining differs:
                        frames that fall to 0 or rise from 0 (PathCost, UpdateTradePathCache, ...) are inlining moves;
                        the inclusive figures of the callers above are the comparable ones.
  Correctness:          round-1 statscmp on vs pin IDENTICAL in both series (G 15 tables 68,036 rows; L 16 tables
                        71,437 rows), as in P4-4 and J3-0..J3-3 (5.6). D24 (tools/d10/run_d10.py, tiny and standard)
                        of the release-pgo on build: PASS on the laptop, 2026-12-06 12:38 (5.8; corrected 2026-12-06,
                        was "not yet run, needs a testbed driver").
  ```

  Against the expectation (4808: -9.9 % of an H turn on 5.4.8): G -11.1 % on 5.5, grade A. Memory: peak working set G
  211 -> 213 MB, L 185 -> 187 MB (analyze.py means). `memAfter10MB` is empty by `perf/speedkit/tbpair.py`'s design (the
  10th timed turn, with the last turn dropped as teardown; G times 5 turns, L 10). Nearest `[L]`, private MB, mean of 12
  runs per arm (series.json memPerTurnMB): L after T209 pin 236.3 (sd 4.6), on 241.1 (sd 2.6), +4.8 MB (+2.0 %); G after
  T354 pin 268.4 (sd 1.1), on 270.8 (sd 4.5), +2.4 MB; growth per turn L 1.13 -> 1.31 MB, G 2.69 -> 2.82 MB. The true
  memAfter10MB (L series to turn 212) is in 5.8: +1.08 %, within the +3 % bound.

### 5.8 D24 and the memory after 10 turns on the laptop (sixth run, 2026-12-06): D24 PASS, memory +1.08 % (bound +3 %)

MC #33090 (relayed by MC-B #33092, #33095, #33099) moved D24 off the workstation, which stays closed to games: it runs
headless and functional on the laptop as a testbed job, on the **release-pgo ON build** (`31DD3227`, profile `79da004e`)
in the pin's server layout (server `ee255619`, the pin's x64 libraries) against the 32-bit pin i0-vp55 `536ab00f1`
(`24BD72DF`). In the same job, an L memory series gives the D151 figure the grade A runs could not (5.7, last paragraph).

**The driver** (no run_d10 testbed driver existed: runbook "run_d10 does not run on oldpc"; quiet-testbed.md 14.3):
`perf/evidence/0562/5320/tjob5320.py --mode d24|mem|d24mem` `[C, the file]`. It runs `tools/d10/run_d10.py --games
tiny,standard --allow-subset --jobs 4` (defaults for D18 and the order exception: the form of `d24_5320.sh` and of 0960's
and 0964's 5.5 runs) unchanged, in a child process, made to run on a test machine from outside:

- `C5_RELEASE` names a copy of `tools/release/releases/Release-5.5.json` written to `out/d24-desc/` with `game_dir`,
  `test_db`, `loc_db` and the huge save's path set to the job's bin. The shipped database (`d27ffe6b`), localization
  (`1f40f274`) and huge save (`87fbdfec`) are checked against the descriptor's SHA-256 first; the shipped game folder
  `game55` (7,091 files, digest `07f76e5a`) is byte for byte the descriptor's `game_dir` on the workstation (same digest,
  `[L]` 2026-12-06 12:0x). run_d10 reads its database, localization and toolkit game folder from that file, and so does
  every `server/run_server.py` it starts (the environment is inherited).
- `run_d10.C5H` = `%TESTBED_C5H%` (run_d10 takes `~/Documents/civ5-headless`), and the tiny and standard specs =
  `server/specs/continents-{tiny,standard}-fixed-seed.json`, which are c5h's `examples/specs` files byte for byte
  (`11feeac2`, `ecfc156c`, checked by the job).
- `C5H_CONFIG` = a toml with `workspace`, `exe`, `game_dir`, `db`, `loc_db` (longgames.py's form; without `game_dir`
  and `loc_db` c5h finds the host's own install, quiet-testbed.md 14.3-14.4).
- run_d10's out folder is `%TESTBED_WORK%/d24` (saves and stats.db stay on the host); `out/d24/` gets `report.txt`,
  `report.json`, `run_d10.log` and the part comparison texts.
- D18 on the host: run_d10's auto mode reads the fork clone, which the host does not have; on the workstation the 5.5
  runs got "None (git merge-base: 128)" for both arms as well (0960's `d24-v1` report), so the form is the same.

Pass line of the D24 step: `d24: run_d10 exit 0, report PASS, tiny pass/pass/pass; standard pass/pass/pass (parts
writer/behaviour/cross-load) -> PASS`. Memory step (`mem`): L = HI-0771-LC21B55-T200, start 201, to-turn 212 (so the 10th
timed turn, 210, is below tbpair's dropped last turn), 3 interleaved runs per arm, arms pin `425B4C07` and on `31DD3227`
(the grade A arms), statscmp on vs pin; pass = series exit 0, IDENTICAL, every run has a `memAfter10MB`; the line gives
the per-run values, the means and on - pin. Job pass = `tjob5320 d24mem: PASS` and exit 0; any other exit is a fail.

Inputs: `inputs-d24.json` (17 files: `inputs-time.json`'s plus `x86/CvGameCore_Expansion2.dll`, and the game folder),
written by `pgo5320.py inputs d24`. Checks before the request `[L, 2026-12-06 12:00]`: `tjob5320.py --mode d24mem
--dry-run` exit 0 (the child imports run_d10 with the job's descriptor); `test_tjob5320_d24.py` OK (judgements on made-up
reports, the descriptor parsed by the repository's loader); `stagecheck_d24.py` OK (the 17 sources staged as `tb.py
submit --file` does: tjob5320's input check and the descriptor's hash checks find nothing, the child's dry run with a
real c5h folder exit 0). Expected: D24 about 17 min on the workstation at `--jobs 4` (0960: 995 s), so about 25-40 min
on the laptop; memory about 10 min.

Submit (after MC-B's grant): `python -I -X utf8 perf/evidence/0562/5320/pgo5320.py submit d24 --host laptop --grant
<entry> --name "5320 D24 + memory" --expect-min 50 -- --mode d24mem`; wait `tools/testbed/tb.py --host laptop wait
<job>`; fetch `... fetch <job> --out C:/c5-64bit-work/5320/tb-<job>` (out/ holds only reports and series files).

**Trap: on the laptop run_d10 needs `--jobs 1`** `[L, 2026-12-06 12:08, job 20261206-120451-81e9]`. run_d10 checks the
launch gate before every host start (`Hosts._go` -> `perf/quietlock/gate.py require`, the 8 GB free-commit floor of a
heavy start, bug 0089). The laptop has about 9.3 GB of free commit idle (quiet-testbed.md, places table); at `--jobs 4`
with 3-4 hosts up, 8 starts in the first 35 s were refused ("free commit 7.8-7.9 GB is below the floor of 8 GB"), so the
test cannot pass there at that width. The hosts that did start ended exit 0. The gate was not overridden and its floor
not lowered (MC-B #33129); the rerun is `--mode d24 --jobs 1` (one host at a time). series.py's runs (the memory step)
do not pass through this gate.

**Results.** Job 1, laptop `20261206-120451-81e9` (`--mode d24mem`, grant MC-B #33107, 12:07-12:17), exit 1 `[L]`:

- **Memory after 10 turns: PASS, within the bound.** The bound (MC #33134, MC-B #33136): VP64_SPEED_TRADE may be on by
  default if it adds at most +3 % private memory after 10 turns (memAfter10MB, L series to turn 212, on vs pin); above
  that it goes back to the MC with the numbers. Measured (L = HI-0771-LC21B55-T200, timed 201-211, the 10th timed turn
  210; 3 interleaved runs per arm; release-pgo arms pin `425B4C07` and on `31DD3227`, server `ee255619`; AI logging off;
  laptop, functional slot, not quiet; `memstat.py`, files in `perf/evidence/0562/5320/p58/`):

  ```
  pin  238.7, 240.0, 242.0 MB   mean 240.23  sd 1.66
  on   243.8, 243.1, 241.6 MB   mean 242.83  sd 1.12
  on - pin  +2.60 MB = +1.08 % of pin; Welch 95 % CI [-1.09, +6.29] MB = [-0.45, +2.62] % (df 3.5)
  ```

  The whole CI is under +3 %. Identity in the same series: statscmp on vs pin IDENTICAL (16 tables, 78,158 rows). It
  agrees with the grade A runs' nearest figure (L after T209: +4.8 MB = +2.0 %, 12 runs per arm on oldpc, 5.7): the
  package keeps its per-turn trade-path store (TR3) and the TR7/TR8 caches, so a small rise is expected; growth per turn
  was 1.13 -> 1.31 MB in the grade A runs. Wall: about 34 s per run (load about 5 s, about 2.5 s a turn).
- **D24: refused by the launch gate, no comparison failed** (MC-B #33129's wording). At `--jobs 4`, 9 host starts were
  refused below the 8 GB free-commit floor (the trap above); every one of the report's 14 failures is such a refused
  host or a run that lacked the refused host's save; no gating comparison was DIFFERENT. What did run: part 2 behaviour
  identity (x86 pin direct vs x64 on direct) IDENTICAL in tiny (16 tables, 32,901 rows) and standard (16 tables, 364,228
  rows); standard part 1 x86-T50, x86-T200 and x64-T200 identical under exceptions; part 3 gate "x64 continues x86-T50 vs
  x86 continues x86-T50" identical (344,548 rows). The non-gating "continuation vs direct play" comparisons are DIFFERENT
  with their controls, as in 0960's passing pin run (`d24-v1`). Report `p58/81e9-d24-report.txt`.

Job 2, laptop `20261206-121913-2914` (`--mode d24 --jobs 1`, grant MC-B #33129, 12:20:45-12:38:34, wall 1,070 s),
exit 0, no gate refusal `[L]`: **D24 PASS** (`p58/2914-d24-report.txt`). Builds: x86 `24bd72df` (version string
"Release-5.5-56-g536ab00f14 Clean"), x64 on `31dd3227` ("0.1b5h3-41-g1ae1b885ff+speed Copy") with the pin's server
`ee255619`; D18 auto = None for both (no fork clone on the host; the same mode as 0960's workstation runs); AI logging off.

| game | part 1 writer | part 2 behaviour | part 3 cross-load |
|---|---|---|---|
| tiny (0 -> 100, early 25) | pass: 4 of 4 resave pairs identical under exceptions (dll-version-string only) | pass: x86 direct = x64 direct, 16 tables, 32,901 rows | pass: gates identical (28,177 and 28,179 rows), 4 of 4 round trips identical |
| standard (0 -> 200, early 50) | pass: 4 of 4, the same exception only | pass: 16 tables, 364,228 rows | pass: gates identical (344,548 and 343,781 rows), 4 of 4 round trips identical |

All 46 host runs reached their target turn. The A/A controls (one DLL, continuation vs direct play, and the two early
saves) are DIFFERENT in the same tables as in 0960's passing pin run, so the comparisons they condition are not gating
there either. Huge is not run on 5.5 (run_d10 needs the fork's mods archive for it; as 0926, 0960, 0964).

With D24 and the memory bound met, the two measured conditions of MC #33090 for default-on are in; the third (the
MERGE-REQUEST with the grade A table, the profile delta and identity) is lead-0562's.

**The MARKER_DEFINES line for default-on** (lead-0562, MC #33197: the MC's pin batch adds it to `tools/x64-dll/build.py`
`MARKER_DEFINES`; read-only check, `perf/evidence/0562/5320/markercheck_5320.sh`, 2026-12-06 12:2x `[C]`):

```
('VP64SpeedTrade.h', ('VP64_SPEED_TRADE', 'VP64_SPEED_TRADE_TR4', 'VP64_SPEED_TRADE_TR7', 'VP64_SPEED_TRADE_TR8')),
```

- `CvGameCoreDLL_Expansion2/VP64SpeedTrade.h` (and `.inl`) exist at `perf/speed-trade-55` `1ae1b885f`; the PCH includes
  the header (`CvGameCoreDLLPCH.h:261`).
- TR4, TR7 and TR8 are **separate** defines, tested on their own (7, 10 and 10 sites); `VP64_SPEED_TRADE` does not imply
  them, so the line must name all four. Nothing in the tree `#define`s any `VP64_SPEED_TRADE*` name except the include
  guard `VP64_SPEED_TRADE_H` and the constant `VP64_SPEED_TRADE_CAP_MB` (`.inl:40`).
- `_VERIFY`, `_SPOIL`, `_SPOIL_EVERY` and `_STATS` are only tested (`VP64SpeedTrade.h:26` and the call sites), never
  defined by the source: the line above implies none of them.
- The timed release-pgo on arm (`31DD3227`, 5.7 P4-3) was built with exactly the pin's 7 markers plus these four
  (`pgo/rel-on/pgo5320.json` `CL`, copied into `inputs-time.json` `builds.on`; `VP64_MARKER_DEFINES=0` so CL was the
  whole set). The same holds for every 5320 identity, soak, D24 and memory arm named "on".
