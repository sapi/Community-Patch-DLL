# The policy choice's unit sanity values once per decision (ticket 0964, `VP64_SPEED_POLICY`)

Ticket 0964 (0911's draft D1, `turn-time-now.md` 5.2; epic 0562's line, D327), impl-0964 on account A, from
2026-11-30 03:22 EST. Pin x64 `79e4e8100` (deps/dll.lock, branch x64-vp55-defer-render-events). Marks: `[C]` read in
code at 79e4e8100 or checked on files, `[L]` seen in a run, `[I]` inferred.

## 1. The cost and the code `[C]`

`CvPolicyAI::ChooseNextPolicy` (`CvPolicyAI.cpp`:123) weighs every adoptable policy (`WeighPolicy`) and every
branch it could open (`WeighBranch`, which weighs every policy of the branch plus its free and finishing policies).
Each `WeighPolicy` calls `WeightPolicyAttributes` (:1026), whose unit loop (:3751-3827) runs, for every unit class
the player has a unit for (`GetSpecificUnitType` not `NO_UNIT`, entry found), the capital's
`CvUnitProductionAI::CheckUnitBuildSanity(eUnit, false, 10, true, true)` (:3798). The answer is read only when the
policy weighed makes the class faith-purchasable (:3800) or is the unit's own policy (:3812). The arguments and the
capital are the same for every policy of the decision, so the answer is too: 0911 measured the path
`WeightPolicyAttributes` > `CheckUnitBuildSanity` > `CvPlayer::GetBestSettlePlot` at 4.5 % of the huge window G
(6.4 % with the rest of the policy AI), the external review's row PO2 6,439 -> 366 calls per decision.

Callers of the weighing at the pin: `ChooseNextPolicy` (from `CvPlayerPolicies::DoPolicyAI`, which adopts the
returned policy or branch after the call returns), `DoChooseIdeology` (`WeighBranch` of the three ideologies, then
`SetPolicyBranchUnlocked` and the Lua hook `PlayerAdoptPolicyBranch` in the same function) and Lua `Game.ScorePolicy` /
`ScorePolicyBranch` (`CvLuaGame.cpp`:3340, 3349).

## 2. `CheckUnitBuildSanity` has side effects: why the package is not lazier `[C]`

The ticket asked for the value to be computed only when a reader needs it, if the call has no side effect on the path
taken. It has three, all lazy updates of caches that other AI code reads later in the turn:

1. **The player's found values.** The settler path (`UNITAI_SETTLE`, `CvUnitProductionAI.cpp`:1077-1138) calls
   `GetSettlePlotQualityMeasure(GetBestSettlePlot(NULL))` (:1101); `GetSettlePlotQualityMeasure` calls
   `getPlotFoundValue`, whose lazy `updatePlotFoundValues()` (`CvPlayer.cpp`:51755) recomputes every plot's found
   value once per player and turn and first calls `CvSiteEvaluatorForSettler::ComputeFlavorMultipliers(this)`: shared
   evaluator state that other code reads (the comment at `CvPlayer.cpp`:48360-48366 names exploration scoring).
2. **The tactical analysis map.** The worker and work boat paths call `GetTacticalAnalysisMap()->GetZoneByCity`
   (:1187, :1277), and `GetBestSettlePlot` calls `GetZoneByPlot`; both start with `RefreshIfOutdated()`
   (`CvTacticalAnalysisMap.cpp`:1218); `doTurnPostDiplomacy` invalidates the map every turn (`CvPlayer.cpp`:10392).
3. The work boat path runs a step-finder search (`GetPlotsInReach`, :1197); no lasting effect found `[I]`.

The policy choice runs from `AI_ChoosePolicy`, which three places in `CvPlayer.cpp` call (:10527, :11567, :49566),
so whether these caches are already fresh when the policy AI asks depends on the moment. If the policy AI is the
first asker of a turn, skipping the call moves the update to a later asker, which computes from a later game state:
a different game is possible. So the package keeps the original call at the original moment (section 3); the extra
saving that full laziness would add is at most the first policy's share, about 1/17 of the calls (366 of 6,439).

## 3. The package (fork branch `perf/speed-policy`, define `VP64_SPEED_POLICY`) `[C]`

- `VP64SpeedPolicy.h` (new; included at the end of `CvPolicyAI.h`): with the define, a `DecisionScope` (one policy
  decision of one player on this thread, `thread_local`, nesting) and `UnitSanity(pPlayer, eUnit)`; two macros,
  `VP64_POLICY_DECISION_SCOPE(pPlayer)` and `VP64_POLICY_UNIT_SANITY(pPlayer, eUnit)`. **Without the define the
  macros expand to nothing and to the original expression**, so the edited lines of `CvPolicyAI.cpp` (the opening
  brace of `ChooseNextPolicy` and the call at :3798, each kept on its own line) compile to the pin's code and no line
  number of the file moves: no `#line` is needed and the narrowing gate keys stay (release-builds.md 5.3).
- `VP64SpeedPolicy.inl` (new; included at the end of `CvPolicyAI.cpp` inside `#if defined(VP64_SPEED_POLICY)`): the
  first ask of a unit in a decision runs the original call and keeps the answer per `UnitTypes`; every later ask of
  the same unit in the decision returns it. The first policy weighed asks every unit in the original order, so every
  lazy update of section 2 runs at the same point as at the pin. An ask without a decision of the same player on this
  thread (Lua `ScorePolicy`, `DoChooseIdeology`, the interface thread) runs the original call.
- Only `ChooseNextPolicy` opens a decision. `DoChooseIdeology` is left as it is: its weighing is followed in the same
  function by the branch unlock and a Lua hook, so a scope there would have to end mid-function; it runs once per
  player and game.
- Nothing in `ChooseNextPolicy` changes game state between two asks: it weighs, sorts (`StableSortItems`), logs and
  draws from a seeded choice; the caller adopts after it returns. Lua hooks that `CanAdoptPolicy` /
  `CanUnlockPolicyBranch` may raise are tests [I: a mod's hook that changes state there would void a kept answer;
  the verify mode below would show it].
- `VP64_SPEED_POLICY_VERIFY`: every later ask calls the original again, compares (`VP64SpeedVerify.h`, package
  `POLICY`, site `CvPolicyAI::WeightPolicyAttributes`, keys player and unit) and plays the fresh answer, so a verify
  game is the pin's call for call; stores (first asks) are counted too, so the totals give the calls saved.
  `VP64_SPEED_POLICY_SPOIL=<n>` / `_SPOIL_EVERY=<n>`: the n-th / every n-th kept answer stored 1000 too high (the
  readers cap at 150 and 225, so a spoil reaches the weights).
- `VP64SpeedVerify.h`: the package's four define lines in `WriteInfo`, inside `#if` blocks.

## 4. The checks and how they run

| Check | What | Where | Tool |
|---|---|---|---|
| define off | the branch built without `VP64_SPEED_POLICY` (with the pin's four marker defines, release, `--shorten`, the pin build's epoch 1795982718 = its `__DATE__ __TIME__` "Nov 29 2026 20:05:18") against the pin's release DLL `2f55b11b` | workstation | `perf/evidence/0964/defoff.sh` (`build_as_pin.py --describe pin`, `dllcmp.py --allow-build-id`) |
| identity G / L / S | one round of the arms pin (the pin's release DLL), on (release define-on), verify (fast), spoil (fast, verify + `SPOIL=50`), spoilevery (fast, `SPOIL_EVERY=1`); statscmp of each against pin over every table of stats.db; G 350-355, L 200-210, S new Standard Continents seeds 1001/2002 0-50 | oldpc | `job0964.py --mode check` (`perf/tbjobs/series.py`, `--compare`) |
| verify / negative controls | verify: checks > 0, 0 differences, game = pin; spoil: differences > 0, game = pin; spoilevery: game differs from pin | oldpc | the same job; `VP64SpeedTotals.csv` per run in `results/check-<game>/check-<game>/speed/<run>/` |
| D24 | the three-part save test of the release define-on DLL against the 32-bit pin 92d10a26 (tiny, standard, huge) | workstation (no testbed form of run_d10.py) | `perf/evidence/0964/d24.sh` (`tools/d10/run_d10.py`) |
| timing | pin against on, release both, interleaved, quiet, grade A; G (players choose policies in it, 0911) and L | oldpc | `job0964.py --mode time` |

## 5. Results

### 5.1 Builds and the define-off check `[L, 2026-11-30, workstation]`

Fork branch `perf/speed-policy` = `79e4e8100` + `bd553a7af` (author and committer the public handle, D329; 5 files,
+154 / -2). Builds (`perf/evidence/0964/scripts/kb.sh`: `perf/speedkit/kitbuild.py` with the pin's four marker defines
`VP64_HIDDEN_EMBARK VP64_SPEED_DANGER VP64_SPEED_DANGER_DG7 VP64_DEFER_AI_DIPLOMACY` in CL, render events on from the
header, 0939's release stubs; records in `perf/evidence/0964/builds/*/kitbuild.json`):

| Build | Config | Defines added | DLL SHA-256 | Bytes | Time |
|---|---|---|---|---|---|
| on | fast | `VP64_SPEED_POLICY` | `0d7fb11c...` | 16,296,448 | 139 s |
| verify | fast | + `_VERIFY` | `57f96f59...` | 16,301,056 | 152 s |
| spoilevery | fast | + `_SPOIL_EVERY=1` | `54d383e5...` | 16,299,520 | 139 s |
| spoil | fast | + `_VERIFY`, `_SPOIL=50` | `a315fa6b...` | 16,301,056 | 146 s |
| onrel | release | `VP64_SPEED_POLICY` | **`def7b6ac...`** | 16,680,960 (pin 16,679,936, +1,024) | 462 s (link place after 150 s) |

**Define off: `IDENTICAL-EXCEPT-BUILD-ID`** (`perf/evidence/0964/defoff.sh`, 03:55-04:06 EST; evidence
`perf/evidence/0964/defoff/dllcmp.txt`): the branch's plain copy built by `build_as_pin.py --describe pin`, release,
`--shorten`, `SOURCE_DATE_EPOCH=1795982718` (the pin DLL's own `__DATE__ __TIME__` "Nov 29 2026 20:05:18", read with
`scripts/dll_epoch.py`), the four marker defines in CL: DLL `c9f30e22...`, 16,679,936 B, against the pin's release DLL
`2f55b11b...` (0939's build_all, 16,679,936 B): only the PE time stamp, the two debug-directory time stamps and the PDB
GUID differ (the build identity, `speedup-test-kit.md` 2); every byte of code, data, imports, exports and relocations
is equal. Narrowing gate of that build: 799 sites, 0 new, 9 gone (the pin's numbers): the macros keep every line of
`CvPolicyAI.cpp` where it was, so no `#line` is needed. No control rebuild of the pin was made (the comparison passed;
0939's build of the pin is the reference, `speedup-p1-pgo.md` 15).

### 5.2 Identity, verify and the negative controls on G and L `[L, 2026-11-30, oldpc]`

Job `20261130-035601-6f7c` (`job0964.py --mode check`, functional, not quiet; ran 04:01-04:08 EST; evidence
`perf/evidence/0964/oldpc-6f7c/results/check-{G,L}/`: `cmp-*-pin/compare.txt`, `check-<game>/speed/<run>/VP64Speed*.csv`,
series.json). One round of the five arms, statscmp of every table of stats.db against the pin's run:

| Window | Rows | on (release) | verify | spoil (verify + SPOIL=50) | spoilevery (SPOIL_EVERY=1) |
|---|---|---|---|---|---|
| G 350-355 | 56,752 in 15 tables | **IDENTICAL** | IDENTICAL | IDENTICAL | IDENTICAL (the negative did not bite) |
| L 200-210 | 64,684 in 16 tables | **IDENTICAL** | IDENTICAL | IDENTICAL | IDENTICAL (the negative did not bite) |

The row counts equal 0939's identity of the pin (`speedup-p1-pgo.md` 15) on both windows.

Verify totals (`VP64SpeedTotals.csv`; stores = original calls made = first asks, checks = asks answered from the kept
value, each checked against a fresh original call):

| Window | stores | checks | differences | original calls -> package calls |
|---|---|---|---|---|
| G verify | 238 | 11,662 | **0** | 11,900 -> 238 (-98.0 %) |
| L verify | 715 | 476 | **0** | 1,191 -> 715 (-40.0 %) |
| G spoil | 238 | 11,662 | 53 (all from the one spoilt value, store 50: kept 998, original -2, player 2, unit 11; first at turn 352) | |
| L spoil | 715 | 476 | 0 (store 50 was not asked again in its decision) | |

Reading `[I]`: about 119 units are asked per decision (238 = 2 decisions on G, 715 = 6 on L), so G's decisions weigh
about 50 policies each (the profile's case; the external review counted 6,439 calls per decision) and L's mostly one or two
(late tenet or finisher choices, where the package saves little). G's verify game equals the pin, as it must (a
verify build makes the pin's calls call for call).

The spoilevery negative control did not change G or L: every kept answer of those decisions read 1,000 too high, yet
the games stayed the pin's. The readers add at most 225 faith or 150 general/admiral points, and only for policies
that make a class faith-purchasable or own a unit; in these late windows that did not move a choice out of the
seeded top band (`ChooseAbovePercentThreshold`). So on G and L the identity comparison cannot show a wrong kept
value; the verify runs (0 differences, and the one spoilt value caught on G) are the evidence there. The S window
(new game, early policy choices) is the negative test's place (5.3).

Tool trap `[L]`: `perf/tbjobs/series.py --game spec:...` (a new game) fails at the end of its first run with
`AttributeError: 'Popen' object has no attribute 'jobcap'`: its `SpecRun` starts the host with a plain
`subprocess.Popen` while `hostruns.Run.finish` reads `p.jobcap` (ticket 0488). `job0964.py`'s series child sets
`p.jobcap = None` after `SpecRun.__init__`; series.py itself is not in this ticket's touches.

### 5.3 S: identity and the negative test that bites `[L, 2026-11-30, oldpc]`

Job `20261130-042117-229d` (`job0964.py --mode check --games S`, functional, MC-B's grant; evidence
`perf/evidence/0964/oldpc-229d/results/check-S/`): the new Standard Continents game (seeds 1001/2002, Emperor) 0 -> 50.

| Arm | Compare with pin | Verify totals |
|---|---|---|
| on (release) | **IDENTICAL**, 20,249 rows in 16 tables (= 0939's S) | |
| verify | IDENTICAL | 2,618 stores, 21,063 checks, **0 differences** (original calls 23,681 -> 2,618, -88.9 %) |
| spoil (SPOIL=50) | IDENTICAL | 20 differences (the one spoilt value, first at turn 14): caught |
| spoilevery (SPOIL_EVERY=1) | **DIFFERENT** (20,146 rows; BuildingYields first differs at turn 20, BuildingsOverview at 25) | 2,737 stores |

So the identity comparison does see wrong kept answers where policies are chosen early and often; G and L (5.2)
are windows where the readers did not decide a choice.

## 6. Commands (for the runbook; runbook.md is not in this ticket's touches: for the MC to add)

```
### I want a DLL speed package at the 5.5 pin built, define-off checked and identity-checked on oldpc (0964, 2026-11-30, [L])
bash perf/evidence/0964/scripts/setup_fork.sh      # own --shared fork clone C:/c5-64bit-work/<t>/fork, fetch the pin branch
bash perf/evidence/0964/scripts/fork_branch.sh     # worktree of the package branch at the pin; commit with fork_commit.sh MSG (handle identity, D329)
bash perf/evidence/0964/scripts/prep_inputs.sh     # own copies of 0939's stubs, pin DLL, server bin, G/L saves (hashes printed)
bash perf/evidence/0964/scripts/kb.sh <name> [--config release] VP64_SPEED_<P> [...]   # kitbuild + the pin's 4 marker defines; fast ~2.5 min, release ~8 min
bash perf/evidence/0964/defoff.sh                  # define-off vs the pin's release DLL: IDENTICAL-EXCEPT-BUILD-ID; ~11 min (one LTO link)
bash perf/evidence/0964/d24.sh                     # run_d10.py tiny+standard; needs C5_RELEASE=Release-5.5 (else 5.4.8's db: "no such table UnitPromotions_TerrainHeal")
python -I -X utf8 perf/evidence/0964/inputs0964.py write && git commit ...
python -I -X utf8 perf/evidence/0964/submit0964.py --host oldpc --name "<t> check" -- --mode check [--games G,L,S]   # ~7 min G+L, ~2 min S
python -I -X utf8 perf/evidence/0964/submit0964.py --host oldpc --name "<t> time" --quiet --expect-min 45 -- --mode time --runs 12
```
TRAPS [L, 2026-11-30]: oldpc jobs need MC-B's grant first (START-REQUEST on desk 0136 or the ticket `--to MC-B`; 'oldpc
free' on 0136 at the end). `series.py --game spec:` needs `p.jobcap` set (5.2). A worktree-isolated agent cannot run
`git -C <fork>` from the shell: put fork git commands in a script file. `inputs.json` must not carry a user path:
copy inputs (the spec file) into the ticket folder first.

### 5.4 D24 `[L, 2026-11-30 04:11-04:30 EST, workstation, headless]`

`perf/evidence/0964/d24.sh` (`C5_RELEASE=Release-5.5 tools/d10/run_d10.py --games tiny,standard --allow-subset`, the
form of 0926's run on 5.5) with the release define-on DLL `def7b6ac` in a copy of the pin's server bin against the
32-bit pin `92d10a26`: **PASS**, parts 1-3 for tiny (32,901 rows) and standard (364,463 rows; both the row counts of
0926's PASS), huge not run (no 5.5 huge input in run_d10, as 0926 and 0939), wall 1,125 s. Report
`perf/evidence/0964/d24-report.txt`. A first take without `C5_RELEASE` failed at the start of every host run (5.4.8's
database: "no such table: UnitPromotions_TerrainHeal"), not a finding about the package.

### 5.5 Grade A timing on oldpc `[L, 2026-11-30 04:25-04:50 EST]`

Job `20261130-042357-01b6` (`job0964.py --mode time --runs 12`, quiet on MC-B's grant: alone, undisturbed,
foreign cores 0.067; evidence `perf/evidence/0964/oldpc-01b6/`: `analyze-{G,L}.txt`, `results/time-*/series.json`,
`turnbench.json`, `cmp-on-pin/`, the sampled reports). Arms pin = the pin's plain release DLL `2f55b11b`, on = the
release define-on DLL `def7b6ac`, the same server.exe `8740c8bf`, AI logging off, 12 interleaved runs each, order
rotated per round, the load's turn not timed. Statistics `perf/tbjobs/analyze.py --ref pin`. Grade A
(PERFORMANCE.md: 12 interleaved runs per arm for differences under 1 %).

| Window | pin s/turn (CV) | on s/turn (CV) | on - pin | 95 % CI | detectable | game |
|---|---|---|---|---|---|---|
| G 350-355 (huge, 8 majors) | 4.769 (0.54 %) | 4.634 (0.96 %) | **-0.135 s, -2.83 %** | [-0.166, -0.103] s | 0.041 s | IDENTICAL (56,752 rows) |
| L 200-210 (Large, 21 majors) | 2.695 (0.17 %) | 2.687 (0.20 %) | **-0.008 s, -0.29 %** | [-0.012, -0.004] s | 0.006 s | IDENTICAL (64,684 rows) |

**Why the numbers moved.** The saving sits on the turns where a player chooses a policy: per-turn means on G, pin
against on, 350: 4.999 / 5.001, 351: 4.798 / 4.826, **352: 5.279 / 4.930**, 353: 4.220 / 4.205, **354: 4.547 / 4.206**
s, so two decision turns lose about 0.34 s each and the others do not move (G's verify run stored 238 answers = two
decisions of about 119 units [I]). The sampled runs (one per arm, turns 351-354, CPU mode, attribution only; physical
frames of the release DLL, `scripts/share.py` over `folded.txt`): stacks through `CheckUnitBuildSanity` **4.92 % of the
cycles at the pin, 0.37 % with the package** (`GetBestSettlePlot` 4.51 -> 1.25 %, the rest from its other callers;
`CvPolicyAI` 6.34 -> 1.87 %); total sampled cycles 75.6 -> 72.2 G (-4.6 %; across every thread, one run each, not a
time). That matches 0911's 4.5 % (release-pgo) and the 98 % cut in calls of 5.2. L gains little because its decisions
weigh only one or two policies (715 stores against 476 reuses, 5.2). The size of the saving over a whole game depends
on how often policies are chosen (bursty; not measured over a long game).

The release-pgo DLL was not measured: a product build of the package would retrain or reuse the profile at the pin
move (the changed functions would be unmatched in the pin's profile; `speedup-p1-pgo.md` 11's retrain rule).

## 7. Not verified

- The package in a release-pgo build (the product's configuration) and its timing there; the identity of that build.
- Its effect over a whole game (how often decisions with many policies weighed come; 0911's open point).
- D24 on a huge 5.5 game (run_d10 has no 5.5 huge input; tiny and standard passed).
- The 43-civ build (not built; the change is per player and has no player-count limit [I]).
- Whether a mod's Lua hook raised inside `ChooseNextPolicy` (`CanAdoptPolicy`, `CanUnlockPolicyBranch`) changes game
  state between two asks (VP's own hooks were in every window above and the verify runs found 0 differences).
- The interface thread asking `ScorePolicy` during an AI decision runs the original call (thread_local scope) [C, not
  run live].

## 8. PO1: the policy choice's CountAll answers kept in the same decision (ticket 5328, `VP64_SPEED_PO1`)

Epic 0562's PO1 row (`speedup-second-tier-plan.md` 3.8, `perf/evidence/0562/census-b.md` 4), built on this package's
decision scope. Evidence and commands: `perf/evidence/0562/5328/` (`share-exactness.md`, `statics.txt`,
`STATE-5328.md`). Fork branch `perf/speed-po1` from bc9f5dde3 (x64-0960-on-0.1b7, which carries `VP64_SPEED_POLICY`).

### 8.1 The cost `[L, lead-0562's confirmation profile of bc9f5dde3, oldpc job 000f, 2026-12-05]`

`CvPolicyAI::WeightPolicyAttributes` asks `CvPlayer::CountAllImprovement`, `CountAllResource`, `CountAllPlotType`,
`CountAllFeature` and `CountAllTerrain` for every info type of each kind, for every policy it weighs; each walks every
city and every plot of the city (`CvPlayer.cpp`:51608-51714, `CvCity.cpp`:35155-35320) `[C]`. The answers take no
policy argument. Inclusive share of the window's sampled cycles: G (huge, turns 351-354, release-pgo) **1.58 %**
(`CountAllFeature` 1.26, `CountAllResource` 0.20, `CountAllImprovement` 0.10, `CountAllTerrain` 0.03), all under
`ChooseNextPolicy`; L (Large, 201-209) 0.03 %. `CountAllFeature` is the heavy one because `CvPlot::HasFeature`
(`CvPlot.cpp`:15282) looks up `"FEATURE_LAKE"` and `"FEATURE_RIVER"` by string for every plot it tests `[C]`.

Removable share (2026-12-07, impl-5328) `[I]`: 1 - decisions / weighings. Section 5.2's verify totals give G 2
decisions and 100 weighings in 350-355 (98 % removable), L about 6 decisions and 10 weighings (about 40 %): **G about
1.55 % of an average turn over 351-354** (concentrated on the two decision turns, 352 and 354), L about 0.01 %. Above
the 0.3 % floor on G only.

### 8.2 Exactness `[C, fork at bc9f5dde3; share-exactness.md section 2 has every line]`

Exact inside one `ChooseNextPolicy` call: the counts read the player's city list, each city's plot set and blockade
list, and the plots' feature, improvement, plot type, resource, terrain, owner, working city and yield flag; nothing
in a decision writes any of them. Between two weighings a decision runs only getters, `CanAdoptPolicy`,
`CanUnlockPolicyBranch`, `IsBranchEffectiveInGame`, the log, and (first weighing only, with section 3's package) the
sanity checks' lazy found-value and tactical-zone updates, which write their own caches only. The choice is adopted by
the caller after the return. Open point as section 7: the three Lua test hooks raised inside a decision
(`PlayerCanAdoptPolicy`, `PlayerCanAdoptTenet`, `PlayerCanAdoptPolicyBranch`) have no listener in CP/VP (0 matches over
the fork's `.lua` files); a mod listener that changed the map there would leave a stale count, which `_VERIFY` shows.

### 8.3 The package `[C, fork perf/speed-po1 6a384437d]`

- `VP64_SPEED_PO1` (needs `VP64_SPEED_POLICY`; `#error` otherwise): the decision's `DecisionScope` gets
  `m_aiCounts[5]` (per kind, per info, -1 until asked); `VP64Policy::CountAll(pPlayer, kind, info)` returns the kept
  count after the first ask in the decision, which runs the original. A call without a decision of the same player on
  its thread (the interface's Lua `ScorePolicy`, `DoChooseIdeology`'s `WeighBranch`) runs the original.
- `CvPolicyAI.cpp`: the five call lines in `#if` / `#else` + `#line` blocks (linecheck55 OK); `VP64SpeedPolicy.h`
  (declarations, inside `#if` blocks with `#line`), `VP64SpeedPolicy.inl` (implementation at its end),
  `VP64SpeedVerify.h` (the info lines). `CvPlayer.cpp` untouched. No static or global added (`statics.txt`).
- `_VERIFY`: every reuse is counted again, compared (package `PO1`, keys player, kind, info) and the fresh count is
  played; stores = original counts made, checks = reuses. `_SPOIL=<n>` (with `_VERIFY`): at the n-th reuse (row
  `PO1.reuse`) the kept count turns 1000 too high for the rest of its decision. It spoils a reuse, not a store,
  because a decision that weighs one policy never asks a stored count again (section 5.2's L spoil found 0 differences
  for that reason). `_SPOIL_EVERY=<n>` (no `_VERIFY`): every n-th kept count stored 1000 too high.

### 8.4 Checks

**Fast builds** `[L, workstation, 2026-12-07 23:51 to 2026-12-08 00:01 EST]`: GAP on the MC's GO 0136 #35770; five
fast builds of 6a384437d (base, on, verify, spoil, spoilevery, each with the pin's 7 marker defines) rc 0, the same
86 warning sites as base (`perf/evidence/0562/5328/builds.txt`).

**Define-off** `[L, workstation, 2026-12-08 03:53-04:07 EST, LTO turn on the MC's word #35956]`
(`perf/evidence/0562/5328/lto_5328.sh`, `defineoff_control.py --markers-on`; record `defineoff-markers-on.txt`/`.json`):
fork 6a384437d with no PO1 define against bc9f5dde3 built the same way (release, the pin's 7 marker defines on, the
r0960 worktree's tools, epoch 1795654662): **IDENTICAL-EXCEPT-BUILD-ID** (FDDBAE72 vs 6D9D76EF, both 16,677,376 B;
only the PE and debug time stamps and the PDB GUID differ). The same turn built the PGO on:instr arm (6282A271).

**Identity, verify, controls** `[L, laptop, job 20261208-001821-e4d3, 00:18-00:45 EST, grant 0136 #35801]`
(`job5328.py`, one run per arm, statscmp of every table; `perf/evidence/0562/5328/check-e4d3/`): **job5328: PASS**.

| Window | on vs base | verify: stores / checks / differences | spoil (50th reuse) | spoilevery |
|---|---|---|---|---|
| G 350-355 | IDENTICAL (56,752 rows) | 286 / 14,014 / **0** | caught (53 differences) | DIFFERENT |
| L 200-210 | IDENTICAL (64,693 rows) | 858 / 572 / **0** | caught (1) | IDENTICAL (did not bite) |
| S 0-50 | IDENTICAL (20,249 rows) | 3,146 / 25,311 / **0** | caught (20) | DIFFERENT |
| V300 0-300 | (verify only) IDENTICAL, 1,012,228 rows | 23,023 / 326,183 / **0** | - | - |

The counters confirm 8.1's arithmetic `[L]`: a decision asks 143 distinct (kind, info) counts; G holds 2 decisions
(286 stores) and 98 further weighings of 143 counts (14,014 reuses): 98.0 % of G's count calls are answered from the
scope; L holds 6 decisions and 4 further weighings (40 %). L's spoilevery game stays the base's because its decisions
weigh one or two policies; the rule that lets it pass only when G and S changed was accepted by lead-0562 (#35796).

**D24 and memory** `[L, laptop, job 20261208-004615-dfd9, 00:46-01:15 EST, grant #35801]` (`tjob5328.py --mode
d24mem`, base and on fast builds; `perf/evidence/0562/5328/d24mem-dfd9/`): D24 **PASS** (run_d10 exit 0, tiny and
standard parts 1-3, against the 32-bit pin 24BD72DF); memory after 10 turns (L 201-212, 3 interleaved runs per arm):
base 240.8 MB, on 241.6 MB, **+0.30 %** (bound +3 %), on vs base IDENTICAL (78,158 rows). The kept counts are about
143 ints per decision, freed at its end.

### 8.5 Timing: D178 pair and grade A on PGO arms `[L, oldpc, 2026-12-08, quiet, grant 0136 #35992]`

Arms: **pin** = bc9f5dde3 with the 7 marker defines, release-pgo with its own profile, ADOPTED from impl-5327's kept
arm (DLL 59D4D815, PDB 49B834D1, profile b020416d; lead-0562 #35796 under #34411's conditions: same commit and defines,
build tool and stubs trees equal by SHA-256, toolchain equal); **on** = fork 6a384437d + `VP64_SPEED_PO1`, its own
pgo-instr build (6282A271), its own training (laptop job 20261208-042603-047c, G/L/S as 5327's) and profile
(617b9b28), release-pgo DLL 1A338397 (PDB 466B7C22). Same server.exe ee255619. Records:
`perf/evidence/0562/5328/pgo-records/`, `pair-results/`, `grade-results/`.

- D178 pair (job 20261208-070557-7b4e, 3 runs per arm): G -1.07 % (significant), L +0.11 % (not), IDENTICAL.
- **Grade A** (job 20261208-071309-4151, 12 interleaved runs per arm, PERFORMANCE.md):

| Window | pin s/turn (CV) | on s/turn (CV) | on - pin | 95 % CI | detectable | game |
|---|---|---|---|---|---|---|
| G 351-356 (huge) | 3.808 (0.39 %) | 3.762 (0.44 %) | **-0.046 s, -1.21 %** | [-0.0596, -0.0329] s | 0.018 s | IDENTICAL (68,036 rows) |
| L 201-211 (Large) | 2.111 (0.83 %) | 2.108 (0.62 %) | -0.003 s, -0.14 % (not significant) | [-0.0161, +0.0102] s | 0.018 s | IDENTICAL (71,437 rows) |

**Why the numbers moved.** Per-turn means on G, pin against on: 351 4.032 / 4.057, **352 4.092 / 3.928**, 353 3.500 /
3.471, **354 3.946 / 3.906**, 355 3.470 / 3.447: the saving sits on 352 and 354, the two policy-decision turns (section
5.5). The sampled runs (one per arm, attribution only, `grade-results/delta-po1.txt`): stacks through
`CvCity::CountFeature`/`CountResource`/... under `CvPolicyAI::WeightPolicyAttributes` **1.41 % of G's cycles at the
pin, 0.00 % with the package**; `WeightPolicyAttributes` inclusive 1.77 -> 0.23 %. L's windows weigh one or two
policies per decision (8.4's counters: 4 reused weighings in 10 turns), so L does not move, as 8.1 predicted. The
measured -1.21 % sits below 8.1's 1.55 % estimate for 351-354 because the timed window adds turn 355 (no decision) and
PGO gives the original counts a cheaper loop than the 000f profile's arm.

### 8.6 Not verified (PO1)

- A whole game: how often decisions weigh many policies (G's do, about 50 weighings each; L's do not).
- A mod with a Lua listener on `PlayerCanAdoptPolicy` / `PlayerCanAdoptTenet` / `PlayerCanAdoptPolicyBranch` that
  changes the map (none in CP/VP; `_VERIFY` would show it).
- The 43-civ build (not built; the change is per player with no player-count limit `[I]`).
- The interface thread's `ScorePolicy` during an AI decision runs the original (thread_local scope) `[C, not run live]`.
