# Upstream #13740: embarked units leave plots visible for good (ticket 5119)

Ticket 5119 (p7, account B, impl-5119), 2026-12-02, on the owner's word ("try to recreate it and if it does
demonstrably fix it merge it into VP64"; the PR's author is not on the D358 trusted list). Branch
`task-5119-upstream13740-embarked-sight`. Evidence `server/evidence/5119/`. Nothing was sent upstream (D344): no comment
on the PR.

## 1. Result

- **The leak is real on VP64 (main's pin `126d6de1a`, beta 6's x64 DLL `c67b360e...`) [L, headless, 2026-12-02].** Both
  paths the PR names leave plots visible to the team for good, with no unit or city near them: (a) an embarked unit
  that loses `PROMOTION_ALLWATER_EMBARKATION` (EmbarkExtraVisibility 2) after being moved with it leaves exactly rings 2
  and 3 of its plot visible, **30 plots** on open sea, on two maps; (b) a land unit teleported to sea by `Unit:SetXY`
  leaves ring 2 of its old land plot visible, **13, 4 and 5 plots** on three sites (fewer than 12 where hills or forest
  block). The same visibility stays at the next three turns' reads.
- **The PR fixes both, demonstrably [L]:** the same games with the PR's DLL (`51702d4a...`, fork branch
  `x64-5119-embarked-sight-refresh` `c42d71f03`) leave **0** plots on every site, and the three controls (sea to sea
  with no range change; land to land; the correct route, `Unit:Embark()` at the old plot before the move) are 0 on both
  arms. A 20-turn huge late game on the fixed DLL (VP55-HUGE_0350-B, 350 -> 370, AI autoplay): exit 0, 0 crashes, the
  same asserts and Lua errors as the pin's run of the same window (section 6.2).
- Normal moves and `jumpToNearestValidPlot` are not affected (they embark or disembark at the old plot first) [C]; the
  game paths that reach the leak are direct `setXY` calls across land and water and the promotions with
  `EmbarkExtraVisibility` (in VP 5.5: Polynesia's embarked sight, war canoes, Britannia's rule, the all-water
  embarkation of Astronomy).
- For the MC: the fork branch is ready for the pins (section 7); the same commit also merges cleanly onto the i0 pin
  `77812123a` (`git merge-tree`, not built).

## 2. The pull request, read line by line [C]

Upstream LoneGazebo/Community-Patch-DLL #13740, open and unreviewed on 2026-12-02, opened by Tekamthi. Fetched read-only
(`git fetch <upstream> +refs/pull/13740/head:refs/pr/13740`, 2026-12-02 01:1x EST): head
`da9a5c9520e25283c67900931ad6a61d11b71f25`, one commit on upstream master `2cfdaca04` (#13617), "Refresh unit sight when
embarked sight range changes (#11794)". Its git author and committer are both `Claude <noreply@anthropic.com>` (the
message ends with a Co-Authored-By line for Claude and a Claude session URL); the GitHub PR is Tekamthi's. One file,
`CvGameCoreDLL_Expansion2/CvUnit.cpp`, +19 -4, two hunks:

- **`CvUnit::setXY`, the embark sanity check** (upstream 20404 ff., at the pin 20458 ff.). Before: `if (!needsEmbarkation && isEmbarked
  && !isCargo) setEmbarked(false); if (needsEmbarkation && CanEverEmbark && !isEmbarked && !isCargo) setEmbarked(true);`.
  After: the two conditions joined into `bFlipEmbarked` (the same two tests, so at most one of them is true and the
  result is the same flip); when it flips and the unit has a plot and `canChangeVisibility()`, the unit's sight is taken
  off its CURRENT (old) plot with the current range, the state is flipped with `setEmbarked(!isEmbarked())`, and the sight
  is put back on the old plot with the new range. The rest of `setXY` then removes the sight at the old plot with the new
  range, which now matches what is on the map. Same arguments as every other sight call in the file (`getTeam()`,
  `visibilityRange()`, `getSeeInvisibleType()`, `getFacingDirection(true)`, `this`). A unit with no plot yet (a new unit
  in `init`) or on another map layer (`canChangeVisibility()` false) flips without a sight change, as before.
- **`CvUnit::setPromotionActive`** (upstream 28329 ff., at the pin 28438 ff.), around `ChangeEmbarkExtraVisibility`: when the promotion's
  `GetEmbarkExtraVisibility() != 0` and the unit is embarked, has a plot and `canChangeVisibility()`, the sight is taken
  off before the change and put back after it, at the same plot (the pattern `changeExtraVisibilityRange` already uses
  for `VisibilityChange` promotions, CvUnit.cpp 22942 at the pin). For a unit that is not embarked the extra range does
  not count (`visibilityRange()` adds it only while embarked), so no refresh is needed there.

What the PR does not touch: `CvUnit::setEmbarked` itself (the Lua binding `Unit:SetEmbarked` still flips without a
refresh, a third path of the same class; Lua-only, no DLL caller found), `embark()` and `disembark()` (they already
refresh, CvUnit.cpp 7134-7174 at the pin), and `jumpToNearestValidPlot` / `jumpToNearestValidPlotWithinRange` (both call
`embark(plot())` or `disembark(plot())` at the OLD plot before `setXY`, "so that the vision update works correctly",
CvUnit.cpp 5701-5710 and 5792-5799 at the pin, so they never reach the sanity flip; the PR's text names them, the code
says they are safe [C]). Normal moves embark or disembark at the old plot first too (CvUnit.cpp 5490-5503).

The cherry-pick onto the pin `126d6de1a` applied cleanly; `git range-diff` of the PR commit against the fork commit is
`=` (the same patch).

## 3. Why plots stay visible [C]

- An embarked unit's range is `max(1, EMBARKED_VISIBILITY_RANGE + m_iEmbarkExtraVisibility)` plus the handicap bonus
  (`CvUnit::visibilityRange`, 14699); a land unit's is `max(1, BaseSightRange + extra)`. In VP 5.5:
  `EMBARKED_VISIBILITY_RANGE` 1, Warrior `BaseSightRange` 2, and four promotions with `EmbarkExtraVisibility`:
  `PROMOTION_EMBARKED_SIGHT` 1, `PROMOTION_WAR_CANOES` 1, `PROMOTION_ALLWATER_EMBARKATION` 2 (also `AllowsEmbarkation`,
  `EmbarkedAllWater`; given by `TECH_ASTRONOMY`'s `EmbarkedAllWaterPassage`), `PROMOTION_RULE_BRITANNIA` 2 (the release's
  test database `keep/release-5.5-db/Civ5DebugDatabase.db`, read 2026-12-02 by `server/evidence/5119/dbq.py`).
  HANDICAP_EMPEROR's `AIVisionBonus` is 0 (Immortal 1, Deity 2).
- A unit's sight is put on the map with `changeAdjacentSight(+1, range)` and taken off with `(-1, range)`. If the range
  differs between the two calls, the plots between the two radii get one more +1 than -1, or the other way round.
  `CvPlot::changeVisibilityCount` clamps the count at 0 (`max(0, count + change)`, CvPlot.cpp 11757): a surplus -1 on a
  plot nobody else sees is lost, a surplus +1 stays for the rest of the game (the plot reads visible with no unit near
  it). A surplus -1 on a plot that another unit of the team also sees takes that unit's +1 away instead (the plot goes
  dark while the unit stands there, then the unit's own -1 is lost to the clamp).
- With `CORE_DELAYED_VISIBILITY` = 1 (VP), `CvPlot::getVisibilityCount` (and `Plot:GetVisibilityCount`, `IsVisible`)
  returns `m_aiVisibilityCountThisTurnMax`, the turn's maximum, which `flipVisibility` sets to the count at the team's
  next turn start (CvPlayer.cpp 34487-34492). A leak is therefore read at a later turn, not at once.
- Path (a): `setPromotionActive` changes `m_iEmbarkExtraVisibility` of an embarked unit and does not refresh its sight.
  Losing such a promotion while embarked (or being moved while having it, then losing it) means the sight put on with
  the larger range is taken off with the smaller one: +1 left on the outer rings. Gaining it while embarked leaves
  the smaller range on the map and the next removal takes the larger one off (the clamp and the "dark plot" case above).
- Path (b): `setXY`'s sanity check flips `m_bEmbarked` BEFORE `setXY` removes the old plot's sight, so a direct
  land-to-water `setXY` removes a land unit's range-2 sight with the embarked range 1 (+1 left on ring 2 of the old plot),
  and a water-to-land `setXY` removes range 1 with range 2 (the clamp and the dark-plot case). Direct `setXY` callers
  that can cross land and water without `embark()`/`disembark()` first: Lua `Unit:SetXY`; in the DLL, a list of
  candidates (CvCity.cpp 31248 and 35806, CvPlayer.cpp 13544 and 29925, CvUnit.cpp 8563, 8777, 9064, 9308, 9421, 10296,
  32252 and 32265, CvUnitCombat.cpp 3586) was not checked one by one [I].

## 4. Method (headless, MC-B's GO #26995)

Headless runs on the workstation, one at a time (one headless place), MC-B's GO #26995 (2026-12-02 01:1x): no game
client, the same x64 DLL code the product runs in its server (D164: headless against headless is like with like).
No timing claims (D106).

- **Arms.** R = main's pin: a copy of 0981's `srv-pgo3/bin` (x64 release-pgo `c67b360e...`, pin `126d6de1a`, beta 6's x64
  DLL) at `F:/c5-64bit-work/5119/layout-pin/bin`. F = the same folder with the PR's DLL and PDB swapped in
  (`F:/c5-64bit-work/5119/layout-fix/bin`), built from the fork branch below.
- **Game.** `continents-standard-fixed-seed.json` of civ5-headless (Continents, Standard, Emperor, seeds 1001/2002), new
  game, the release's 5.5 test database, turns 0 -> 4.
- **Probe** `server/evidence/5119/probe_5119.lua` (`--lua-probe`, runs once after set-up, before turn 1), on the active
  or first live major ("me"): picks sea and land sites at least 14 plots from every unit and city of me, 12 plots
  apart, with every plot within 5 unseen by me's team and on the map (sea sites: water within 4; land sites: a free,
  unowned, non-hill, non-mountain plot with land within 2); then one Warrior of me per case, killed at once:
  - **A** (path a): init at sea `Wa1`, `Unit:Embark()` (the refreshing embark), `+PROMOTION_ALLWATER_EMBARKATION`,
    `SetXY` to `Wa2` (sea to sea, no flip), `-PROMOTION_ALLWATER_EMBARKATION`, `Kill`. Expected at the pin: sight put on at
    `Wa2` with range 3, taken off with range 1: rings 2 and 3 of `Wa2` (12 + 18 = 30 plots on open sea) stay visible.
  - **B** (path b): init on land `Lb`, `+PROMOTION_EMBARKATION` (no range change on land), `SetXY` to sea `Wb` (the
    sanity flip), `Kill`. Expected at the pin: ring 2 of `Lb` (up to 12 plots, fewer behind forest or hills) stays.
  - **CA** control for A: init at `Wc1`, `Embark()`, `SetXY` to `Wc2`, `Kill`. **CB** control for B: land `Le1` to land
    `Le2` by `SetXY`. **CJ** the correct route: land `Lj`, `+EMBARKATION`, `Embark()` at `Lj` (what normal moves and
    `jumpToNearestValidPlot` do), `SetXY` to `Wj`. Expected 0 on both arms.
  - The reading: at me's next three `GameEvents.PlayerDoTurn`, per site every plot within 5 that me's team sees, and
    how many have no unit or city of me within 5 ("unexplained" = leaked); `P5119|SUMMARY|read N|...` per read.
- **Smoke (S):** a copy of `VP55-HUGE_0350-B` (`87fbdfec...`), 350 -> 370 on arm F, no probe: 20 AI turns of a huge
  late game with many embarked units; exit code, Lua errors, the server report.

Commands: runbook section 3.11 (the 5119 lines).

## 5. The fork branch and the build

| Branch | Base (pin) | Commit | Author / committer |
|---|---|---|---|
| `x64-5119-embarked-sight-refresh` | `126d6de1a` (`x64-vp55-defer-render-events`) | `c42d71f03d0e4ac2eeb0ba58acc31b81a3315ad0` | the PR commit's own author and author date (`Claude <noreply@anthropic.com>`, 2026-11-30 23:07:54 +0000), message verbatim, no cherry-pick line (D329, D346); committer the fork's public handle |

The commit is `server/evidence/5119/fork-x64-c42d71f03.patch` (`git format-patch`). Its version string in the build below
says "Dirty" only because a local `core.autocrlf false` in the build worktree marked every file as changed while the
build ran (unset afterwards; the tree is clean at `c42d71f03`); the compiled source is the commit's.

| Build | Command | DLL SHA-256 | Size | Notes |
|---|---|---|---|---|
| x64 release-pgo | `tools/x64-dll/build.py --src <fork worktree at c42d71f03> --unlocked --config release-pgo --stubs <copy of 0981's deps-pgo3/stubs> --out F:/c5-64bit-work/5119/dll-pgo --shorten` (the locked profile `vp64-126d6de1a` `a74ed8f7...`), through `quietlock.py run` (`server/evidence/5119/build_fix.sh`) | `51702d4af5f7ba6f147f80802af74cb0fd8e61a1aa7996869fc32d663431e3e3` | 19,155,968 | 2026-12-02 01:20-01:27, link 365 s (peak private 10,903 MB), 0 undefined, narrowing 799 / 0 new, repeatability OK; PGO 2 of 47,436 functions unmatched (0.004 %, the two the commit changes; the retrain rule says RETRAIN only because the profile is the pin's, as for 0996) |

The pin arm's DLL is `c67b360e7c51b99b5aabdfc722657abf5013799f7ddfa46d67cac5bd3e97f45f` (0981's release-pgo of
`126d6de1a`, beta 6's x64 DLL); both layouts carry the same `server.exe` `b8f9e18b...` (`layouts-sha256.txt`).

## 6. Results

### 6.1 The probe, pin against fix [L]

Headless, 2026-12-02 01:28-01:31 EST, workstation (indication only for time, D106), turns 0 -> 4, each run about 6 s
of wall time. Numbers are the "unexplained" visible plots (seen by me's team, no unit or city of me within 5) summed
over the case's sites, at me's turns 1, 2 and 3 (the three reads gave the same numbers in every run). Lines in
`server/evidence/5119/probe-<run>.txt`.

| Run | DLL | Map (seeds) | A (promotion) | B (SetXY land to sea) | CA | CB | CJ | Case errors |
|---|---|---|---|---|---|---|---|---|
| R1 | pin `c67b360e` | Continents Standard 1001/2002, probe v1 | 0 (not a test: `Wa2` was an ice plot, see below) | **13** (r2 11, r3 2) | 0 | 0 | 0 | 0 |
| R2 | pin `c67b360e` | Continents Standard 1001/2002 | **30** (r2 12, r3 18) | **4** (r2 4) | 0 | 0 | 0 | 0 |
| F2 | fix `51702d4a` | Continents Standard 1001/2002 | 0 | 0 | 0 | 0 | 0 | 0 |
| S2-pin | pin `c67b360e` | Continents Standard 1111/2222 | **30** (r2 12, r3 18) | **5** (r2 4, r3 1) | 0 | 0 | 0 | 0 |
| S2-fix | fix `51702d4a` | Continents Standard 1111/2222 | 0 | 0 | 0 | 0 | 0 | 0 |

- Pin and fix runs of one map pick the same sites (the probe runs before any turn, on the same map), so each pair is
  the same stimulus on the same plots.
- A's 30 is the prediction of section 3 exactly: a range-3 sight put on at `Wa2`, a range-1 sight taken off, rings 2
  and 3 of open sea (12 + 18). The STEP lines show the mechanism: after the promotion's loss the unit's
  `VisibilityRange()` is 1 on both arms; only the fix took the range-3 sight off at that moment.
- B's count is ring 2 of the land plot as far as the land sight reached it (R2: 15 plots seen after the unit's
  creation, 7 of them within ring 1); the range-1 removal's "one extra ring" pass also takes higher plots of ring 2 off,
  and the range-2 sight's extra ring 3 puts elevated plots on that the range-1 removal never reaches (R1's and S2's r3).
- **Probe v1 (R1) was wrong for A:** its sea sites allowed ice. `Wa2` (18,5) was ice, which does not need embarkation
  (`CvPlot::needsEmbarkation`), so `SetXY` disembarked the unit there and A measured nothing. v2 (R2 onwards, the
  committed probe) keeps ice out of every sea site and stops the case with an error if the unit is not embarked with
  range 3 at `Wa2` and range 1 after the loss. R1's B result stands.
- First try on other maps: Pangaea Small (5005/6006) has no four land sites 14 plots from player 0's units (the probe
  ends "no land site for Le1"); `continental-drift-standard-fixed-seed.json` does not start on the 5.5 game folder
  (run_server exit 2, its map script is not found). Not results; listed so the next run does not repeat them.

### 6.2 Smoke on the fixed DLL [L]

`run_5119.sh smoke`, a copy of `VP55-HUGE_0350-B` (`87fbdfec...`, Huge 128 x 80, turn 350, many embarked units), quick
combat and quick movement, `Game.SetAIAutoPlay(20, 0)`, 350 -> 370, `--dll-logs`, 2026-12-02 01:31-01:36 EST; the pin arm
run the same way afterwards for like with like:

| Arm | DLL | Result | Turn loop | Updates | CvAssert.log | Lua errors |
|---|---|---|---|---|---|---|
| S-fix | `51702d4a` | exit 0, reached 370, no crash dump | 133.6 s | 590 | 2 (diplomacy response for LEADER_WASHINGTON, CvGame.cpp 6065 / 6159) | 2, the same as S-pin |
| S-pin | `c67b360e` | exit 0, reached 370, no crash dump | 136.1 s | 590 | 2 (the same two) | 2 |

**0 crashes on the fixed DLL in 20 AI turns of a huge late game.** The two Lua errors are in both arms and not the
DLL change's: VP's `GamecoreInit.lua:30` ("attempt to index local 'core'", also in 0996's runs of 2026-11-30) and the
server's own final-summary chunk (`summary:19`, `io.open` returned nil, so `final-summary.txt` is missing in both
arms). The second is new to the knowledge base: both runs left 506 files in `Logs` (the DLL's logs under `--dll-logs`),
0996's one-turn run of the same save 445 and wrote its summary. Cause confirmed by ticket 5126 (2026-12-02, [C] and [L];
replaces "the 512-stream limit is the likely cause [I]"): the server keeps every DLL log open and the shared UCRT's
512-stream limit was reached, so `io.open` failed with "Too many open files" and about 328 more DLL logs were not
written; fixed in the server (limit 8192), [server-host.md](server-host.md) section 20. It affects only the headless
run's summary file and the extra logs, not the game. The times are workstation indications (D106).

### 6.3 Not verified

- A game client: the product's fog drawn from these counts was not looked at (MC-B: headless against headless is like
  with like, D164). The server's fog reads the same DLL counts [I].
- The "dark plot" direction (a range taken off larger than it was put on, over a plot another unit of the team sees:
  gaining the promotion while embarked, or a water-to-land `SetXY`) was not measured; the fix covers it by the same
  refresh [C, section 2].
- The DLL's own direct `setXY` callers listed in section 3 were not checked one by one; the PR's refresh covers every
  caller, so the fix does not depend on that list [C].
- Maritime Weather+ (the mod of the PR author's test) was not run; VP 5.5's own `PROMOTION_ALLWATER_EMBARKATION` was
  the stimulus.
- x86: the i0 pin was not built with the commit; `run_d10.py` and the PGO identity sets were not run (the change alters
  visibility counts in games where the paths occur, so game results may differ from the pin's where they do [I]).

## 7. For the MC: the pins

- Fork branch `x64-5119-embarked-sight-refresh` = `126d6de1a` + `c42d71f03d0e4ac2eeb0ba58acc31b81a3315ad0` (a
  fast-forward of `x64-vp55-defer-render-events`), pushed to the fork by 5119 at 01:35 (`git ls-remote`: the branch at
  `c42d71f03`, `x64-vp55-defer-render-events` still `126d6de1a`; never master or x64). Lock values if it becomes the
  pin: `deps/dll.lock` commit `c42d71f03d0e4ac2eeb0ba58acc31b81a3315ad0`, describe `Release-5.5-45-gc42d71f03d`,
  fingerprint **v1 5b89f464af24efed8612cc7b733fcea5eb8e99f27e8630cce1422625deec293e 493 files**
  (`tools/x64-dll/src_fingerprint.py --git <clone> --commit c42d71f03`). If 0996's `d351d20b3` is pinned first, the
  commit is a cherry-pick on top of it (0996 changes only CvDiplomacyAI.cpp and Lua/CvLuaPlayer.cpp, so the patch
  applies unchanged [C, `git diff --stat 126d6de1a d351d20b3`]).
- The same commit merges cleanly onto the i0 pin `77812123a` (`git merge-tree --write-tree`, tree `00d954243...`); not
  committed or built there.
- The PGO profile of `126d6de1a` leaves 2 of 47,436 functions unmatched on this commit; the retrain rule asks for a
  retrain at the next pin change as for 0996 (`speedup-p1-pgo.md` 11).
- Notices line (D346): "Refresh unit sight when the embarked sight range changes, from upstream pull request #13740 by
  Tekamthi (commit authored as Claude)."
- Authorship: the PR's commit is authored `Claude <noreply@anthropic.com>`, not Tekamthi (question #26994). The MC's
  ruling #26999 (2026-12-02 01:2x): keep the commit exactly as upstream has it (author, author date, message, no
  cherry-pick line), committer the fork handle (D329), Tekamthi named as the PR's author here and in the notices line;
  do not re-author it. The fork commit is so.

## 8. Follow-up: upstream #13801 replaces #13740's setXY hunk (ticket 5286, 2026-12-06)

- 2026-12-06: upstream #13801 (CIVITAS-John, head `c218885d2`) keeps #13740's `setPromotionActive` hunk and replaces its
  `setXY` hunk: the embark flip now happens AFTER the old plot's sight is taken off with the range it was put on with, so
  no sight is re-applied at the old plot at all. The case it fixes is new to this file [L, headless, pin `bc9f5dde3`]:
  with #13740 a direct water-to-land `SetXY` puts the land range-2 sight on the old water plot for a moment; the counts
  come back, but the plots it reached stay REVEALED (5 plots of ring 2 of the old plot, 3 from the destination, on
  Continents Standard 1001/2002). On the take (`take/upstream-13798-13801-x64` `5d0bcbbce`) 0, and this file's probe still
  reads 0 leaked plots in every case (A, B, controls). Details: [upstream-dll-takes.md](upstream-dll-takes.md) 13.1 and
  13.4. Section 2's description of the setXY hunk describes the pins up to the next pin batch.
- 2026-12-07 (impl-5286a): the same on 5277's pin `b2690b0e1` with release-pgo DLLs [L, headless, workstation, 08:12]:
  pin (`B040F6B4`) A, B, CA, CB, CJ 0 at every read and #13801's case D = 5 (the same five plots); the take
  (`take/upstream-13798-13801-x64-b2690b0e1` `d039a0025`, DLL `ebfc6a81`) A, B, CA, CB, CJ 0 and D = 0, control CD equal (2) on both: #13740's leak stays
  fixed and #13801's reveal is gone on the take for the next pin batch. Details:
  [upstream-dll-takes.md](upstream-dll-takes.md) 13.7.
