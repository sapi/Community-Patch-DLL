# Upstream DLL pull requests taken into VP64 by fork branch: #13757 and #13754 (ticket 5120)

Ticket 5120 (p7, account B, impl-5120), 2026-12-02, D358 (a fix from a trusted collaborator is taken at once; the MC
tells the owner after). Branch `task-5120-johnsterid-four-fixes`. Evidence `server/evidence/5120/`. Nothing was sent
upstream (D344): no comment on any pull request. The two Lua pull requests of the same author (#13755, #13756) went
through the installer's VP Lua fixes: [upstream-lua-fixes.md](upstream-lua-fixes.md) section 13.

## 1. Result

- **#13757 (civilizations that cannot have missionaries or inquisitors) is taken** on fork task branches for both pins,
  the author's commit unchanged [C]. The failing case it describes is real on VP64 [L, headless, 2026-12-02]: on a copy
  of the Release-5.5 test database in which every civilization has `Civilization_UnitClassOverrides` (`UNITCLASS_MISSIONARY`,
  `UnitType` NULL), the x64 pin's DLL (`d351d20b3`, release-pgo `989308ca...`, beta 6h1's) and the i0 pin's 32-bit DLL
  (`fa720bb48`, `8ad03b11...`) both stop the game at the first AI turn (turn 0) with a deliberate stop
  (0xC000001D, `PRECONDITION(eUnitNum > -1)` in `CvGlobals::getUnitInfo`, CvGlobals.cpp 4219), called from
  `CvReligionAI::HaveNearbyConversionTarget` <- `CvReligionAI::DoFaithPurchases` <- `CvReligionAI::DoTurn` <-
  `CvPlayer::doTurnPostDiplomacy` (the x64 server's symbolized trace). With the pull request the x64 DLL plays the same game 0 -> 10 (and the release database's control
  plays too); a 20-turn huge late-game smoke on the fixed DLL passes with 0 crashes (section 4).
- **#13754 (the crash handler's stack list follows the EBP chain) is taken for the i0 pin only** (32-bit). It does not
  apply to x64 and the x64 pin is left as it is [C, section 5]: the pull request rewrites the function the x64 port
  already rewrote, reads x86-only register fields, and its frame-pointer walk has no x64 meaning; on the x64 server's
  main thread the DLL's crash handler does not even write the report (the server catches the stop) [L].

## 2. #13757, read line by line [C]

Upstream LoneGazebo/Community-Patch-DLL #13757 (JohnsterID, opened 2026-12-02 02:10 UTC, open when taken). Fetched
read-only (`git fetch <upstream> +refs/pull/13757/head:refs/pr/13757`, 2026-12-02 02:4x EST): head
`0d67060af22b085abc1323ba6bee22fa6bd63952`, one commit (author JohnsterID, 2026-12-01 11:25:40 +1100, "Handle
civilizations that cannot have missionaries or inquisitors") on upstream master `273373027`; two files, +14 -4.

- A `Civilization_UnitClassOverrides` row with `UnitType` NULL takes a unit class away from a civilization;
  `CvPlayer::GetSpecificUnitType` then returns `NO_UNIT` (-1) for it, and `GC.getUnitInfo(NO_UNIT)` fails its
  `PRECONDITION(eUnitNum > -1)`, which ends a release game (it returns NULL only after the check).
- `CvCity::processBuilding` (free units of a building): `if (eFreeUnit == NO_UNIT) continue;` before the
  `SpawnFreeUnit` loop (Borobudur's free missionaries for such a civilization). The free special units above it are not
  touched.
- `CvReligionAI::DoReligionDefenseInCities`: no inquisitor unit -> `return false` before anything else.
- `CvReligionAI::DoFaithPurchases`: the missionary quota is 0 also when `GetSpecificUnitType(missionary class) ==
  NO_UNIT` (as for India's `NoTrain` trait), so the AI does not save faith for missionaries it cannot buy. The
  `UnitClassTypes` overload `GetSpecificUnitType(UnitClassTypes) const` exists at both pins [C].
- `ScoreCityForMissionary`, `ScoreCityForInquisitorDefensive`, `CanHaveInquisitors`: `getUnitInfo` only when the unit
  is not `NO_UNIT`, else NULL, which each function already handles (a strength of 1, or `return false`).
- `HaveNearbyConversionTarget`: no missionary -> `return false` before `GC.getUnitInfo(eMissionary)->GetMoves()`.
  This is the call that stops the game in section 1.
- Behaviour with VP's own data: none (no VP civilization has such a row; the release database has 0 override rows for
  the missionary class) [C, `server/evidence/5120/mkdb.py` on `keep/release-5.5-db`]. Game results with VP's data are
  unchanged by construction [I: every changed branch is taken only for `NO_UNIT`].

## 3. The fork branches [C]

Made in the ticket's own `--shared` clone of the owner's fork clone (`server/evidence/5120/fork_setup.sh`: origin
fetched after D356, the clone's local `master` and `x64` reset to origin there; nothing pushed to either), by
`server/evidence/5120/fork_branch.sh`: cherry-pick without `-x`, the author and author date kept, message verbatim,
committer the fork's public handle (D329); `git range-diff` of each against the pull request's commit is `=`.

| Branch | Base (pin) | Commit | What |
|---|---|---|---|
| `x64-5120-no-missionary-units` | x64 `d351d20b3` (`deps/dll.lock`, 0996's) | `f791d2c7f6ef8ea856eb573c1de5778197eed0bb` | #13757 |
| `i0-5120-no-missionary-units` | i0 `fa720bb48` (`deps/i0.lock`) | `4f14282a5390f8000d59195727e76fe35ce670fb` | #13757 |
| `i0-5120-crash-stack-ebp` | i0 `fa720bb48` | `37f0e25aff91fd189a72e79a47a87341a38eb3cd` | #13754 (32-bit only) |

All three pushed to the fork 2026-12-02 05:11 (`server/evidence/5120/fork_push.sh`; `git ls-remote`: the three at the
commits above, `master` and `x64` unchanged at `3cecd3cd3`). Patches: `server/evidence/5120/fork-x64-f791d2c7f.patch`,
`fork-i0-37f0e25af.patch`.
Lock values if `x64-5120-no-missionary-units` becomes the x64 pin on its own: commit
`f791d2c7f6ef8ea856eb573c1de5778197eed0bb`, describe `Release-5.5-46-gf791d2c7f6`, fingerprint **v1
ae32e9c10fbc43defa974c6b452312a1ffa15fa50b87355d5bdf7ad9e44ec3eb 493 files** (`tools/x64-dll/src_fingerprint.py --git
<clone> --commit f791d2c7f`); i0: `4f14282a5`, `Release-5.5-33-g4f14282a53`. Beta 7's pins (5083) also carry 5119's
#13740, so there the commit is picked on top of the other.
The #13757 commit applies cleanly onto 5119's branch `x64-5119-embarked-sight-refresh` `c42d71f03` too (`git
merge-tree --write-tree` rc 0; #13740 changes only `CvUnit.cpp`) [C]. Trap: `git config core.autocrlf false` set in a clone after its worktrees were checked out marks
every file changed (the build's version string then says "Dirty", as in 5119); `fork_branch.sh` no longer sets it.

## 4. The fixed DLL's runs [L]

Headless on the workstation, one run at a time, MC-B's GO #27131 (2026-12-02); D164 (headless against headless is
like with like); no timing claims (D106: the times below are wall-clock indications only).

- **Database copy** `F:/c5-64bit-work/5120/db-nomiss/Civ5DebugDatabase.db` (`1bc35a52...`), made by
  `server/evidence/5120/mkdb.py` from the Release-5.5 test database `keep/release-5.5-db` (`d27ffe6b...`, unchanged):
  45 rows `(civilization, UNITCLASS_MISSIONARY, NULL)`, one per row of `Civilizations` (the release had 0 override rows
  for the class). Test copy only; nothing of it ships.
- **Game:** `continents-standard-fixed-seed.json` of civ5-headless (Continents, Standard, fixed seeds), new game, turns
  0 -> 10, `server/evidence/5120/run_5120.sh`.

| Run | DLL | Database | Result |
|---|---|---|---|
| x64-pin-nomiss | x64 pin `989308ca...` (`d351d20b3` release-pgo, 0996's layout, server `b8f9e18b...`) | the copy | **stopped at turn 0**, first update: 0xC000001D at `CvPreconditionFailedFormat`, from `getUnitInfo` <- `HaveNearbyConversionTarget` (CvReligionClasses.cpp 12315) <- `DoFaithPurchases` (7455) <- `DoTurn` (6156) <- `doTurnPostDiplomacy`; `CvAssert.log` "Precondition failed in CvGlobals.cpp:4219 Expression: eUnitNum > -1"; run_server exit 2 (02:55) |
| x86-pin-nomiss | i0 pin `8ad03b11...` (`fa720bb48` release, 0996's) in c5h | the copy | **stopped at turn 0**: c5h exit 1 (host 0xC000001D), `crashlogs/crashes.log` "Deliberate stop: a failed ASSERT/PRECONDITION ended the game", DLL `Release-5.5-32-gfa720bb489 Clean` (02:56) |
| x64-fix-nomiss | **#13757 `cfff2ab2...`** (section 3 build) | the copy | **passed, turns 0 -> 10**, 261 updates, Lua errors 0, no `crashlogs/` (04:01) |
| x64-pin-release-db (control) | x64 pin `989308ca...` | the release's (unchanged) | passed, turns 0 -> 10, Lua errors 0 (04:45): the stop comes from the NULL rows |
| smoke-fix | **#13757 `cfff2ab2...`** | the release's (the save's own data) | a copy of `VP55-HUGE_0350-B` (`87fbdfec...`, Huge, turn 350), AI autoplay **350 -> 370 passed**, 590 updates, Lua errors 0, no crash dump; `CvAssert.log` the two diplomacy-response asserts for LEADER_WASHINGTON (CvGame.cpp 6065 / 6159) that 5119's pin and fix arms of the same window also had (04:29-04:33) |

The x64 fix build: `bash server/evidence/5120/build_5120.sh x64` = `tools/x64-dll/build.py --src <worktree at
f791d2c7f> --unlocked --config release-pgo --stubs <copy of 0981's deps-pgo3/stubs> --out F:/c5-64bit-work/5120/dll-pgo
--shorten` through `quietlock.py run` (the pin's locked profile `vp64-126d6de1a` `a74ed8f7...`), 2026-12-02 03:50-03:58:
lld-link rc 0 in 459.5 s (the link place after 255 s behind 5087's relink), 0 undefined symbols, narrowing 799 sites / 0
new, repeatability OK, PGO 15 of 47,436 functions unmatched (0.032 %; the retrain rule asks for a retrain only because
the profile is the pin's, as for 0996 and 5119); DLL `cfff2ab20172a8517923b4bcab3e3cbacabf01cbce8dd023e3709b07614c3182`,
19,175,936 B, version string "0.1b5h3-5-gf791d2c7f6 Clean" (the clone's newest tag is the fork's `0.1b5h3`; the lock's
describe uses `Release-*`). The fix layout is 0996's `layout-pgo/bin` with this DLL and PDB swapped in
(`F:/c5-64bit-work/5120/layouts-sha256.txt`).

## 5. #13754 and x64 [C unless marked]

Upstream #13754 (JohnsterID, head `c09e26dbaa4cb054e294f669452a64c7ddc0e9df`, one commit dated 2026-10-05, on upstream
master `a1a4522ef`), `CvGlobals.cpp` +207 -57: the crash handler's stack list (`AppendStackScan`, called by
`CustomFilter` for `crashes.log`) becomes (a) "caller of invalid eip": `[esp]` first when `eip` is in no module;
(b) the EBP chain, followed while each saved return address is a verified call site; (c) a scan below the first chain
link (at most 8 lines) and past the chain, a value equal to one of the last 8 listed counted, not listed; the call-site
test now needs an E8 target inside the same module and an exact ModRM/SIB length for FF /2; each line says how it was
found and its offset from esp. Still no allocation (address-space exhaustion is the case it is written for). Read line
by line; on 32-bit it is self-contained (static helpers in `CvGlobals.cpp`, no other file).

- **i0 pin:** `CvGlobals.cpp` at `fa720bb48` is byte-identical to the pull request's parent (`a1a4522ef`), so the commit
  applies cleanly (branch `i0-5120-crash-stack-ebp`).
- **x64 pin: not taken, x64 left as it is.**
  1. The x64 pin `d351d20b3` has the x64 port's own `AppendStackScan` (stack slots as `ULONG_PTR`, `pCtx->Rsp` on
     x64, `pCtx->Esp` on x86, RVAs 32-bit; `x64-dll-port.md` 8 "the 8-byte stack scan found real return addresses",
     `upstream-drafts-3505.md`). `git merge-tree` of the pull request's commit onto `d351d20b3` conflicts in that
     function.
  2. Taken as written, it would not compile for x64: it reads `CONTEXT::Esp`, `Ebp` and `Eip` and holds addresses in
     `DWORD`; the x64 `CONTEXT` has `Rsp`, `Rbp` and `Rip` only.
  3. The method itself is 32-bit: x64 code (MSVC and clang-cl) keeps no frame-pointer chain; stack unwinding there
     goes through the image's unwind tables (`.pdata`, `RtlVirtualUnwind`), so an "RBP chain" would stop at once or
     follow stale values [I: the x64 ABI; not measured].
  4. On the x64 server's main path the DLL's `crashes.log` is not written at all [L, 2026-12-02, this ticket's pin run
     `F:/c5-64bit-work/5120/runs/x64-pin-nomiss`]: the stop in `Update` is caught by the server, which writes the
     symbolized trace into `server.log` ("EXCEPTION 0xC000001D in Update (core thread) ... FAILED: exception in
     Update") and ends the run; the run's `crashlogs/` holds only `CvAssert.log` (the failed check's text, see
     `error-report-exe-crash.md` 9.1, which describes the 2026-11-16 state where `CustomFilter` wrote `crashes.log`).
  So the x64 build keeps today's behaviour by not carrying the commit. **For the pins (5083 and later):** a carry that
  merges the i0 branch into an x64 pin must leave `37f0e25af` out (it conflicts in `AppendStackScan` by design); the
  x64 port's version stays. An x64 equivalent (the real unwinder over `.pdata`, still allocation-free) would be its own
  ticket if wanted.
- **The 32-bit forced stop, old list against new:** section 5.1.

### 5.1 One forced stop, the pin's stack list against #13754's [L, 2026-12-02]

The same stop (section 4: the no-missionary database copy, Continents Standard fixed seed, c5h, popups off by the host's
`nopopups.please` marker) on the i0 pin's release DLL `8ad03b11...` and on `i0-5120-crash-stack-ebp`'s release DLL
`e6536b6ba97d572e6258bb8b1a203e6df753cea091855dd8a96f7dd15986091f` (13,479,936 B; `build_5120.sh x86`, inside the link
place, link 351 s, 04:32-04:40). Both `crashes.log` "Deliberate stop", the same crash site (DLL file offset 0x516274).
The DLL lines symbolized offline with each build's PDB (`llvm-symbolizer`, ImageBase 0x10000000;
`server/evidence/5120/crashes-symbolized.txt`; the logs `crashes-x86-*.log`, the host's install path removed):

| Pin `8ad03b11` (24 lines, the old scan) | #13754 `e6536b6b` (12 lines) |
|---|---|
| MSVCP90.dll+0x5e43 | MSVCP90.dll+0x5e43 (scan, esp+0x1c) |
| **HaveNearbyConversionTarget** | **HaveNearbyConversionTarget** (ebp, esp+0x60) |
| **CvReligionAI::DoTurn** | **CvPlayer::doTurnPostDiplomacy** (ebp) |
| CvUnit::UpdateAreaEffect (stale) | **CvPlayer::setTurnActive** (ebp) |
| CvDiplomacyAI::GetSurfaceApproach (stale) | **CvGame::update** (ebp) |
| **CvPlayer::doTurnPostDiplomacy** | **CvDllGame::Update** (ebp) |
| then 18 lines of MSVCR90, the host and ntdll, no `CvGame::update`, no `CvDllGame::Update` | then the host's frames, KERNEL32 and ntdll's thread start (ebp, to esp+0x1220) |

So the new list reaches the outer frames the old one lost at its 24-line limit (`CvGame::update`, `CvDllGame::Update`,
the host's), as the pull request says; it drops the two stale candidates. It also misses `DoFaithPurchases` and
`DoTurn`: those release frames keep no frame pointer, so the chain steps over them, and the scan below the first link
found only the runtime line there (the pull request's own caveat: "it stops where Release code uses EBP as a general
register"). Neither list names `DoFaithPurchases` (inlined or frame-less) [I].

## 6. Not verified

- #13757 on 32-bit with the fix (`i0-5120-no-missionary-units` was not built; the pin's 32-bit stop is shown, the fix
  is the same commit as on x64) and on a game client (headless only, D164); the inquisitor class NULL and Borobudur's
  free missionaries (the other two paths the pull request names) were not provoked: the missionary rows stop the game
  on turn 0 already, and the fixed DLL played 10 turns with them, but no civilization founded a religion or built
  Borobudur in those turns [I].
- `run_d10.py` and the PGO identity sets were not run on the fix (the change can alter game results only where a unit
  class is NULL, which VP's data never has [I, section 2]).
- #13754 on the workstation's real game (only the headless host's crashes.log was compared); its cost (the pull
  request's 0.3-1.3 ms) was not measured (D106).
- The x64 equivalent of #13754 (a `.pdata` unwinder) was not designed or built.

Sources: the pull requests' heads above (read-only refs in `C:/c5-64bit-work/5120/fork`); the pins' sources; the runs
under `F:/c5-64bit-work/5120/runs/` (not committed); `server/evidence/5120/`.

## 7. Eight DLL fixes by JohnsterID, 2026-12-02: merged #13719, #13722, #13725, #13731, #13732, #13733; PR heads #13746, #13747 (ticket 5124)

Ticket 5124 (p7, account B, impl-5124), 2026-12-02, D358. Branch `task-5124-upstream-johnsterid-merged`, evidence
`server/evidence/5124/`. Upstream merged these on 2026-12-02 03:22-03:47 EST as squash commits on master (no pull
request heads needed). The same batch's two Lua fixes (#13723, #13706) went through the installer:
[upstream-lua-fixes.md](upstream-lua-fixes.md) section 14. Left out: **#13705** (AI-only majors' espionage instances,
`81d794cb0`) because upstream reverted it 25 minutes later (#13758, `efee820d3`, azum4roll); **#13726** (`721ec3fba`)
because it only moves notification texts between the Community Patch and Vox Populi databases, with no behaviour
change for a VP player, and it is mod data that reaches players with VP's release, not DLL code. #13750 is already in
VP64 (5113). Nothing was sent upstream.

Added the same day (MC #27398, acceptance 5; impl-5124b 12:4x): **#13746** and **#13747**, two pull requests of the
same author not yet merged upstream, taken as their pull request heads have them (one commit each; fetched read only as
`refs/pull/1374x/head`). The row text in 7.1 and the heads in 7.2 and 7.5 are current; the first six-commit heads
(`fb4440eb6` / `8c008acd0`) are kept as one-line traces.

### 7.1 The six, read line by line [C: `git show` in `C:/c5-64bit-work/5124/fork`, upstream master `8cbddf877`]

| PR | Upstream commit | File(s) | What changes | Behaviour for a VP player |
|---|---|---|---|---|
| #13731 | `c1dcb6ba7` | `Lua/CvLuaPlot.cpp` +2 -2 | `Plot:CalculateNatureYield(eYield, ePlayer)` read the player from argument 2 (the yield), now from 3 | none in shipped Lua (no caller); a mod's call gets the player it passes. Shown in 7.3 |
| #13725 | `5475edfaf` | `CvPreGame.cpp` +3 -1 | `setNumMinorCivs` keeps `min(n, MAX_MINOR_CIVS)` | a setup that asks for more city-states than slots (41 standard, 20 in 43-civ) shows and keeps the slot count; the game placed that many already |
| #13732 | `883644a4e` | `Lua/CvLuaCity.cpp` +2 -1 | `City:CanBuyPlot` returns false when `GetNextBuyablePlot` gives no plot, instead of `pPlot->getX()` through NULL | none in shipped Lua (no caller); a crash of a mod's call removed. Shown in 7.3 |
| #13733 | `a9343f76b` | `CvAdvisorCounsel.cpp` +3 -3 | the three city-state dispute levels pass `eStatement = NO_DIPLO_STATEMENT_TYPE` to `DoMinorCivCompetitionStatement` (was uninitialised; the function returns at once unless it is NO_DIPLO_STATEMENT_TYPE) | the foreign advisor's "competing with us for the alliance of" counsel shows in every build, not by stack luck |
| #13722 | `b765f9d20` | `CvAdvisorCounsel.cpp/.h` +35 -166 | the counsel list (50 fixed slots, entries past 50 dropped with an assert each) becomes a growing vector: `AddCounselEntry` (push_back) replaces `SetCounselEntry(index, ...)`, `Reset` clears, sorts over begin/end | all counsel shown late in big games; UI only, built for the active player on request, not saved |
| #13719 | `00833805b` | `CvBuildingClasses.cpp` +1 | `PRECONDITION(m_iBuildingClassType != NO_BUILDINGCLASS, "Mod error: Building %s has BuildingClass %s, ...")` where the building row is read | the same stop for a broken mod's building, now naming building and class; nothing for VP's own data |
| #13746 | PR head `4120e9fff` (author date 2026-11-30) | `Lua/CvLuaGame.cpp` +1 -1 | `Game.IsWorldWonderClass(eClass)` reads the class from Lua index 1 again (index 2 since upstream #10100; a dot call has nothing there, so every call answered for class 0) | world wonder tooltips list the yields other buildings add to world wonders (`InfoTooltipInclude.lua` 1552, the only shipped caller, a dot call); a colon call now reads the Game table and answers false. Shown in 7.3a |
| #13747 | PR head `c5997bc52` (author date 2026-12-01) | `CvPlayer.cpp/.h` +28 -53 | new `CvPlayer::IsGoodyTechAllowed(eTech)` (the `GoodyHutCanResearch` event, `MOD_EVENTS_GOODY_TECH` path or the script-system TestAll); `canReceiveGoody` accepts the tech goody when any candidate tech is allowed (it called the event for the first candidate only and then used the database result, not the event's answer), `receiveGoody` uses the same function | none for VP (its goody huts have no tech reward [C: `(2) Vox Populi/.../PreDifficultyChanges.sql` deletes `HandicapInfo_Goodies`, `DifficultyChanges.sql` adds no `GOODY_TECH`; Community Patch alone does give it]) and none without `GoodyHutCanResearch` listeners (VP registers none; `EVENTS_GOODY_TECH` 0, only a commented example in `NewCustomModOptions.xml`); with a mod whose listener refuses every tech, another goody instead of the precondition stop in `receiveGoody` [C, not run] |

Checks against our own code [C]:
- `Game.GetAdvisorCounsel` (`CvLuaGame::lGetAdvisorCounsel`, fix branch line 2219) iterates `m_aCounsel.size()` and
  stops at the first `NO_ADVISOR_TYPE`: it works with the vector (no empty slots left to stop at).
- `setNumMinorCivs` is called by the EXE through `ICvPreGame1` (the PreGame Lua table is the EXE's,
  [player-limits.md](player-limits.md)); on the product route `numMinorCivs` is a `mirror:pregame` getter in
  `proxy/model/policy-table.tsv` but has no local hook (`proxy/src/proxy_hooks_local.cpp` mirrors slotStatus,
  civilization, playerColor and isNetworkMultiplayerGame only), so the EXE reads the server's clamped value. The EXE's
  launch fill fills minor slots from 22 for `numMinorCivs` slots ([player-limits.md](player-limits.md), 0x50B090): with
  the clamp it fills no more slots than the DLL can place [I].
- The headless server's Lua has no `PreGame.SetNumMinorCivs` (the binding is the EXE's): #13725 is checked live only.
- No x64 port change touches these eight functions; each commit applies to both pins unchanged (7.2).
- #13746 and the proxy [C, 2026-12-02]: `proxy/model/lua.json` records `Game.IsWorldWonderClass` with its argument at
  `pos` 2 (extracted from the pin's source), but no runtime code reads the model's argument positions (only
  `proxy/gen/classify.py` and `extract_lua.py` use the file) and the function is not in the proxy's pure-binding
  lists, so the product route forwards the call as the DLL answers it. The model regenerates to `pos` 1 when a
  build's pin carries #13746 (`proxy/build_proxy.py` step 1, model files committed with that pin change).

### 7.2 The fork branches [C]

In the ticket's own `--shared` clone (`server/evidence/5124/fork_setup.sh`: origin fetched, local `master` and `x64`
reset to origin there = `3cecd3cd3`, upstream master fetched read only), `server/evidence/5124/fork_branch.sh`: the six
picked without `-x` in upstream's order, author and author date kept, message verbatim, committer the fork's public
handle (D329); `git range-diff` against upstream's commits `=` for all six on both branches.

| Branch | Base (pin) | Head | Describe |
|---|---|---|---|
| `x64-5124-johnsterid-merged` | x64 `d351d20b3` (`deps/dll.lock`) | `79d1593d75e59fc4c0d9a0608db004db2bf8a4eb` | `0.1b5h3-12-g79d1593d75` |
| `i0-5124-johnsterid-merged` | i0 `fa720bb48` (`deps/i0.lock`) | `b60a44aa0742b6216ad3abfe5eee1c784f6468dd` | `Release-5.5-40-gb60a44aa07` |

(Corrected 2026-12-02 12:4x by impl-5124b; was: the six-commit heads `fb4440eb6` `0.1b5h3-10-gfb4440eb63` and
`8c008acd0` `Release-5.5-38-g8c008acd02`, before #13746 and #13747.)

Commits on x64: `46182facc` #13731, `5b350abd5` #13725, `d4ab95489` #13732, `31c594f13` #13733, `17ec4f116` #13722,
`fb4440eb6` #13719, `27706f289` #13746, `79d1593d7` #13747; on i0: `c1ae0ec18`, `bcaee5313`, `cea5eebbd`, `dfad2a1fd`,
`6b454a08a`, `8c008acd0`, `52187d303`, `b60a44aa0`. #13746 and #13747 were picked the same way (in that order, onto the
existing worktrees, committer set with `git -c user.name/user.email`), `range-diff` against `refs/pull/13746/head` and
`refs/pull/13747/head` `=` on both branches. For beta 7's
pins (5083): `git merge-tree --write-tree` of the x64 branch with `x64-5119-embarked-sight-refresh` and with
`x64-5120-no-missionary-units`, and of the i0 branch with `i0-5120-no-missionary-units` and `i0-5120-crash-stack-ebp`:
all clean (no shared file; checked again with the eight). PUSH: 7.5.

### 7.3 The x64 fix DLL and its headless runs [L, 2026-12-02, workstation]

Build (`bash server/evidence/5124/build_5124.sh x64`, 05:27-05:38; started before MC-B's GO, which every link needs:
D121, MC-B #27328): `tools/x64-dll/build.py --src <x64-wt at fb4440eb6> --unlocked --config release-pgo --stubs <copy of
0981's deps-pgo3/stubs> --out F:/c5-64bit-work/5124/dll-pgo --shorten` through `quietlock.py run`, the pin's profile
`vp64-126d6de1a`: lld-link rc 0 in 403.6 s, 0 undefined symbols, narrowing 799 / 0 new, repeatability OK, PGO 17 of
47,436 functions unmatched (0.036 %; the retrain warning only because the profile is the pin's, as for 5119 and 5120);
DLL **`b0c03d612803ecb5afe188f899bde85fb45030b9ca6414227253c0dc3850a738`**. The format-string `PRECONDITION` of
#13719 compiles on x64 as it is. Arms: `F:/c5-64bit-work/5124/layout-pin/bin` (0996's `layout-pgo/bin`, DLL
`989308ca...` = `d351d20b3`, server `b8f9e18b...`) and `layout-fix/bin` (the same with this DLL and PDB).

Probe runs on MC-B's GO #27328, one at a time, headless (D164: like with like), on a copy of `VP55-HUGE_0350-B`
(`F:/c5-64bit-work/5124/saves/5124-HUGE_0350-B.Civ5Save`, `87fbdfec...`, Huge, turn 350, active player 0):
`sh server/evidence/5124/run_5124.sh probe <layout bin> <run dir> <save>` (`run_server.py --load ... --lua-probe
server/evidence/5124/probe_5124.lua`, one turn). Results (lines `P5124|` of each run's `Logs/Lua.log`):

| Read | Pin `989308ca` | Fix `b0c03d61` |
|---|---|---|
| Advisor counsel, five reads (#13722, #13733) | 25 entries (economic 10, military 10, foreign 4, science 1), city-state rival 0, each read | the same: 25, 10/10/4/1, rival 0 |
| `CalculateNatureYield` summed over the map, (player, yield) (0,food) / (0,prod) / (1,food) / (1,prod) (#13731) | 13,026 / 2,343 / 13,026 / 2,343: the player is the yield's number | 13,026 / **2,455** / **11,414** / 2,343: each player's own resource visibility |
| `City:CanBuyPlot(false/true)` over the majors' cities (#13732) | **stopped** at the first city with no plot left (Thebes, player 0): `EXCEPTION 0xC0000005 ... read of 0x2` in `CvLuaCity::lCanBuyPlot` -> `CvPlot::getY` (symbolized with the pin's PDB, `llvm-symbolizer --relative-address`), run_server exit 2 | 93 cities, **23 with no plot left, each returned** (false), 68 true answers |

So #13731 and #13732 change what their bindings give, as the pull requests say, and the pin's #13732 crash is real on
VP64's x64 DLL. The counsel list of this save has 25 entries (under the old 50), and no rival of player 0 has a
city-state dispute with it here, so #13722 and #13733 show no difference on this save (looked at live: 7.4).

Found on the way (not one of the six) [L]: on the fix, `City:CanBuyPlot` for a **city-state's** city (the probe's second
pass; Trowulan, player 22, next plot unowned) stops the game with a failed `PRECONDITION(ePlayer >= 0 && ePlayer <
MAX_MAJOR_CIVS)` in `CvDiplomacyAI::GetBorderPromiseState` (CvDiplomacyAI.cpp 6305, `CvAssert.log`; exception
0xC000001D at `CvPreconditionFailedFormat`). #13732 does not touch that path and the shipped Lua calls `CanBuyPlot` only
for the active player's city, so it is a mod-only stop; the pin has the same code [C: none of the six touches
`CvCity.cpp` or `CvDiplomacyAI.cpp`], not run there because the pin stops earlier. Not followed up (an upstream report
would be the owner's call, D344).

20-turn smoke: 7.4.

### 7.3a The eight-commit DLL and its headless runs [L, 2026-12-02 12:42-13:0x, workstation, impl-5124b]

The DLL above (`b0c03d61`, six commits) is superseded by this one for every later run. Build on MC-B's GO #27467
(D121): `bash server/evidence/5124/build_5124.sh x64` of `x64-5124-johnsterid-merged` at `79d1593d7`, same profile
and stubs: compile 178/178 in 54.7 s, lld-link rc 0 in **329.0 s** (peak private 10.9 GB), 0 undefined symbols,
repeatability OK, narrowing 799 / 0 new (9 gone), PGO 20 of 47,436 functions unmatched (0.042 %; retrain warning as
before); DLL **`a9eb1a9647ae961c9a35e1b0c528f9715fb9405731d6588364e043c9501fbe28`** (19,207,680 B), copied into
`F:/c5-64bit-work/5124/layout-fix/bin` (server `b8f9e18b...` in both arms, pin DLL `989308ca...` unchanged).

Probe again on the same GO, same save copy (`87fbdfec...`), the probe with its new WONDER part
(`server/evidence/5124/probe-fix-b.txt`, `probe-pin-b.txt`):

| Read | Pin `989308ca` | Fix `a9eb1a96` |
|---|---|---|
| Counsel, five reads | 25 (10/10/4/1), rival 0 | the same |
| `CalculateNatureYield` (0,food)/(0,prod)/(1,food)/(1,prod) | 13,026 / 2,343 / 13,026 / 2,343 | 13,026 / 2,455 / 11,414 / 2,343 (as 7.3) |
| `Game.IsWorldWonderClass(row.ID)` over the 226 building classes, against the data (`MaxGlobalInstances ~= -1`: 76 classes) (#13746) | **0 true**; agrees with the data for 150 (every non-wonder class only) | **76 true, agrees for all 226** |
| `Game:IsWorldWonderClass(1)` (colon form) | false | false (reads the Game table, as the PR says) |
| `City:CanBuyPlot` over the majors' cities | stopped in `lCanBuyPlot` (the same 0xC0000005, read of 0x2) | 93 cities, 23 with no plot left, all returned, 68 true |

The fix arm again stops afterwards at the probe's city-state pass (Trowulan, the `GetBorderPromiseState`
PRECONDITION of 7.3: mod-only, not one of the eight), so both arms end `run_server` exit 2 by the probe's design; the
lines above come before it. #13747 is not probed: VP's goody huts have no tech reward and nothing in VP registers
`GoodyHutCanResearch`, so no headless run of a VP save can reach the changed branch without a test mod [C: 7.1].

### 7.4 The 20-turn smoke and the live look

- **Smoke [L, 2026-12-02 05:46-05:51]:** `sh server/evidence/5124/run_5124.sh smoke F:/c5-64bit-work/5124/layout-fix/bin
  <run> <the save copy> 370`: **passed, 350 -> 370**, 0 crashes, `run_server` exit 0, 284.9 s of autoplay (a wall-clock
  indication only, D106); `CvAssert.log` the two diplomacy-response asserts for LEADER_WASHINGTON (CvGame.cpp 6065 /
  6159) that 5119's and 5120's arms of the same window also had. The run's one Lua error is the server's own final
  summary write (`=summary:19`, `io.open` of the run folder's summary file returned nil; the turn-0 summary was
  written), not game Lua [L: `server.log` 289.364]; 5120's smoke had none (it ran without `--dll-logs`). Cause found by
  ticket 5126 (2026-12-02): `--dll-logs` filled the C runtime's 512 streams, fixed in the server
  ([server-host.md](server-host.md) section 20; replaces "cause not followed").
- **Smoke of the eight-commit DLL `a9eb1a96` [L, 2026-12-02 12:50-12:53, GO #27467]:** the same command, run
  `F:/c5-64bit-work/5124/runs/smoke-fix-b`: **passed, 350 -> 370**, 0 crashes, `run_server` exit 0, autoplay 136.4 s
  (a wall-clock indication only, D106: the 05:46 run shared the machine with other work), peak working set 245 MB; the
  same two LEADER_WASHINGTON asserts and the same final-summary Lua error, nothing else
  (`server/evidence/5124/smoke-fix-b.txt`). This is the smoke of record; the 05:46 run is of the six-commit DLL.
- **Live look** (advisor counsel screen, the setup's city-state count): section 7.6.

### 7.5 Push and lock values [C]

Both branches pushed to the fork again 2026-12-02 12:39 with #13746 and #13747 (a fast-forward of the 05:52 push;
`git ls-remote`: `x64-5124-johnsterid-merged` `79d1593d7...`, `i0-5124-johnsterid-merged` `b60a44aa0...`, `master`
and `x64` unchanged at `3cecd3cd3`). Patch of the eight x64 commits: `server/evidence/5124/fork-x64-79d1593d7.patch`
(`fork_push.sh` writes it). Lock values if `x64-5124-johnsterid-merged` became the x64 pin on its own: commit
`79d1593d75e59fc4c0d9a0608db004db2bf8a4eb`, fingerprint **v1
b78a9bb133168dfe646e06cbf1760fb69e814b9102bde5c356b76474bcee6ca3 493 files**
(`tools/x64-dll/src_fingerprint.py --git <clone> --commit 79d1593d7`); i0 `b60a44aa0`, `Release-5.5-40-gb60a44aa07`.
(Corrected 2026-12-02 by impl-5124b; was: `fb4440eb6`, fingerprint `v1 7febceb7...`, i0 `8c008acd0`, the six only.)
Beta 7's pins (5083) carry 5119's and 5120's branches too: the eight merge with both cleanly (7.2). Credits for the
notices: each pull request and its author (JohnsterID), D346; #13746 and #13747 were open pull requests when taken,
so the notices name them as such until upstream merges them.

### 7.6 The live look [L, 2026-12-02 14:03-14:44, c5h-55-c (VP 5.5 mods form, EXE build 26577625), impl-5124b, GO #27494/#27587]

Setup: `server/evidence/5124/drv_5124.sh c5h-55-c` `snap` (ModdedSaves and Saves single/auto with prev, 38 files),
`install` (the TEST installer `e116ad5c...` of 14.2: 0.1b6h1's std take + this branch's Lua rows, exit 0), `dllswap`
(the installed `VP64/CvGameCore_Expansion2_x64.dll` `250d5509...` -> the eight-commit fix `a9eb1a96...`, `manifest.json`'s
`x64_dll.sha256` set to it), then one new Tiny game (Continents, quick, Prince), hidden, one D155 watcher per launch.

- **First start with `cp,vp` (L1): the WorkerPlanner box.** The EXE raised `Texture Load Error` / `Unable to load texture
  [DC45_WorkerPlanner.dds]` at the load (14:14:14), the known box of an EUI instance started without the (3a) mod
  ([terrain-bake-slow-first-use.md](../05-graphics-composition/terrain-bake-slow-first-use.md) 7.8; runbook trap; ticket
  5109). OK pressed under MC-B's coordinator override (#27616), the game stopped at turn 0 by the launcher's stop. So
  **`drv_5124.sh new` takes `cp,vp,eui` on a mods55 instance**; a no-EUI look (needed for #13723's production list)
  needs an instance without `UI_bc1` or the box pressed under an override at each start.
- **Second start with `cp,vp,eui` (L2), turn 0, `look L2`** (`look.lua` in InGame, `diplo.lua` in DiploCorner, through
  `tools/harness/lua.py`): capital Paris founded; `Game.GetAdvisorCounsel()` 5 entries (one each for economic,
  military, foreign, two science), rival 0 (turn 0: no city-state dispute yet, so #13733's text cannot show here);
  `PreGame.SetNumMinorCivs(60)` **read back 41 = `MAX_MINOR_CIVS`** (#13725's clamp, through the EXE's PreGame binding
  into the server's DLL), the old value 8 back; `Game.IsWorldWonderClass` **76 of 76 world wonder classes true, agrees
  with the data for all 226 classes** (#13746 live through the proxy's forwarded Game table); `Lua.log` 0 error lines.
- DiploCorner's state: `Exe.CanScheduleResync()` answered `false, not_ui_thread` and the Force Resync button is hidden
  (single player). The harness's Lua channel does not run on the EXE's UI thread, so this read cannot show the UI-thread
  answer of 14.3 (`not_implemented`); the button's state is as 14.3 says [L for hidden; I for the reason on the UI
  thread].
- The Advisor Counsel picture (`counsel L2`, DIAGNOSTIC, Visual Checks `vc-20261202-142933-workstation-6785`, kept in
  the work folder, outside git) shows the map at turn 0 with **no interface drawn at all**: the screen did not show in
  the capture. Not followed (the counsel list is read above); the picture is no evidence about #13722's screen.
- End: both games stopped by the launcher's stop at turn 0; `dllback` (DLL `250d5509` and manifest `0f248a4d` back by
  hash); `remove` (remover exit 0; the differences against the before-list only logs, caches and VP64 run outputs);
  `saves-back --remove-new` (38 files equal by hash, no new file); `provision.py verify c5h-55-c --quick` ok; released
  14:44 (#27653). A stale `cache/stats.db-journal` of 2026-12-01 05:36 on the copy (the remover's warning) is older
  than this run and was left as it was.

## 8. Ticket 5132: net messages the DLL trusts, guarded on both pins

Ticket 5132 (p7, account B, impl-5132), 2026-12-02, MC-B GO #27697 / #27740, scope widened by the MC (#27721, acceptance
item 8). Branch `task-5132-net-message-guards`; evidence `server/evidence/5132/`. Not an upstream pull request and not a
patch fault: found by epic 5300's live run (5303's `net_orders.lua` sent every `Network.Send*` with test arguments on
c5h-55-c; lead-5300 #27509, #27521, #27584). Nothing was sent upstream (D344).

### 8.1 The class [C, source of both pins and of upstream master]

A net message reaches `CvDllNetMessageHandler::Response*` on every machine of the game; the handlers check only that
the player index is in range and the game is initialized, then trust the rest. The stock UI never sends these without
their state, but a multiplayer peer that is out of step (a desync) or a modded UI can, and each one then stops the
receiver's game:

| Message (`Network.Send*`) | Missing state | Where it stops (x64 pin `d351d20b3`) |
|---|---|---|
| `ArchaeologyChoice(player, choice)`, any choice | no finished dig | `CvPlayerCulture::DoArchaeologyChoice` calls `CultureHelpers::GetArtifact(pPlot)` with the NULL plot of `GetNextDigCompleteArchaeologist` BEFORE its switch; `GetArtifact` reads `pPlot->GetArchaeologicalRecord()` (CvCultureClasses.cpp 2853, 6201): access violation (5303 saw a read at 0x1bc, with choice 1 at 12:49 and 0 at 13:02) |
| `StageCoup(player, spy)` | no spy with that index | `CvPlayerEspionage::CanStageCoup`'s `PRECONDITION(uiSpyIndex < m_aSpyList.size())` (CvEspionageClasses.cpp 3604): a deliberate trap (`BUILTIN_TRAP` in `CvPreconditionFailedFormat`), checked before VP's `MOD_BALANCE_NO_COUPS` |
| `MoveSpy(player, spy, ...)` | no spy with that index | the same precondition in `ExtractSpyFromCity` (target city -1; 2873) or `MoveSpyTo` (2788) |
| `ChangeIdeology()` | no ideology, no preferred ideology, or the preferred one already adopted | `CvPlayerPolicies::DoSwitchIdeologies`' `PRECONDITION(eOld != eNew && eNew != NO && eOld != NO)` (CvPolicyClasses.cpp 5630; i0 5627), reached after the handler already set the anarchy turns |
| `LeagueVoteEnact`, `LeagueVoteRepeal`, `LeagueVoteAbstain`, `LeagueProposeEnact`, `LeagueProposeRepeal`, `LeagueEditName` | no league with that id (e.g. league 0 before the World Congress) | `CvGameLeagues::GetLeague(eLeague)` returns NULL and the handler dereferences it (the first five check only `eLeague != NO_LEAGUE`; `EditName` checks nothing) |

`ASSERT` is not fatal (a dialog or log line under `CVASSERT_ENABLE`), `PRECONDITION` is (CvGameCoreDLLPCH.h 83,
CvGameCoreUtils.cpp 467-484). The i0 pin `fa720bb48` has the same two handler and culture files byte for byte and the
same espionage and policy code (the files differ only in x64 save casts and a `VP64_SPEED_DANGER` scope) [C].
Upstream master `8cbddf877` (2026-12-02 16:56 +0800, fetched read-only) has all of it unguarded [C]; an upstream note
is the owner's call (D344).

### 8.2 The guards [C]

One commit on each fork task branch (local until the READY push): `x64-5132-net-message-guards` `83a7804be` on the x64
pin, `i0-5132-net-message-guards` `c59d7c541` on the i0 pin; the same diff (+76 -8 in `CvDllNetMessageHandler.cpp` and
`CvCultureClasses.cpp`; the handler file was copied, as the pins' copies are identical). Each guard returns without
effect and writes one `CustomMods.log` line (the first 20 refusals of the handlers together, and separately the first
20 of the archaeology choice, per process; the line names the message, the player and the index or league):

- `DoArchaeologyChoice` returns when `GetNextDigCompleteArchaeologist` gives no plot (inside the function, so the AI's
  call from `CvPlot` after a dig is covered too; that call always has its plot).
- `ResponseStageCoup` and `ResponseMoveSpy` refuse an index outside `0 .. GetNumSpies() - 1`.
- `ResponseChangeIdeology` refuses before the anarchy turns when the current ideology (`GetLateGamePolicyTree`) or the
  preferred one is `NO_POLICY_BRANCH_TYPE` or they are equal (exactly the precondition's terms).
- The six league handlers take the league through `GetNetMessageLeague` and return on NULL.

A message with its state takes the same path as before. No options key (D255: a robustness fix).

### 8.3 No offline failing-first case exists [C]

Neither headless host has a Lua `Network` table (server.exe's `srv_lua.cpp` and civ5-headless's host Lua register no
such table), their net loopbacks (`server/src/srv_ifaces.cpp` `NetQueue`, civ5-headless `HHEngineUtility::DeliverNetMessages`)
carry only the messages the DLL itself sends, and the DLL never sends any of these (no `gDLL->Send*` call for them in the
source). Only the EXE's `Network.Send*` reaches the handlers, so the failing-first cases ran live (MC-B's GO #27697,
#27864), and the headless part is an identity smoke of the AI paths.

### 8.4 Results

Headless identity smoke [L, 2026-12-02 16:07-16:19, workstation]: a copy of `VP55-HUGE_0350-B` (5120's copy, SHA-256
`87fbdfec...`) played 350 -> 370 by `run_server.py --load` in one layout (0996's `layout-pgo/bin`, server.exe `b8f9e18b...`)
with the pin's release-pgo DLL `989308ca...` and with the fix's `7691b870...` (release-pgo of `83a7804be` with the pin's
locked profile): both exit 0, 590 updates, `final-summary.txt` byte-identical (`b78005e8...`), no `CustomMods.log` in
either run (no refusal: the AI's own archaeology, espionage, league and ideology paths are untouched).
`server/evidence/5132/smoke_5132.sh`, outputs `smoke-pin.txt`, `smoke-fix.txt`, `smoke-final-summary-T370.txt`.

Live, pin [L, 2026-12-02, c5h-55-c (VP 5.5 mods form, EXE 26577625), the 0.1b6h1 installer laid, its x64 DLL `250d5509...`
(fork `d351d20b3`), a new Tiny Continents game, 1 AI, no city states, turn 0; the state read first through the Lua channel:
0 archaeologists, 0 spies, 0 leagues, ideology -1; one message per launch through `lua.py` in the InGame state;
`server/evidence/5132/drv_5132.sh`, `arm_5132.sh`]:

| Message sent | Result on the pin |
|---|---|
| `Network.SendArchaeologyChoice(0, 0)` (do nothing) | stopped at once: `crashes.log` "Access violation: read of 0x00000000000001bc (NULL or near-NULL object)" in the x64 DLL, the D119 report written (17:13) |
| `Network.SendStageCoup(0, 99)` | stopped at once: deliberate stop, `dll-fatal.txt` check `uiSpyIndex < m_aSpyList.size() (CvEspionageClasses.cpp:3604)` (17:23) |
| `Network.SendChangeIdeology()` | stopped at once: `dll-fatal` check `eOldBranchType != eNewBranchType && eNewBranchType != NO_POLICY_BRANCH_TYPE && eOldBranchType != NO_POLICY_BRANCH_TYPE at CvPolicyClasses.cpp:5630`, the patch's popup shown (17:34) |
| `Network.SendMoveSpy(0, 99, -1, -1, false)` (extract) | stopped at once: `dll-fatal` check `uiSpyIndex < m_aSpyList.size() at CvEspionageClasses.cpp:2873` (`ExtractSpyFromCity`), popup (17:48) |
| `Network.SendLeagueVoteEnact(0, 0, 0, 1, 0)` (league 0, none founded) | stopped at once: `crashes.log` "Access violation: read of 0x0000000000000088" in the x64 DLL (the NULL league), the server's death reported as `PeerDied`, popup (18:00) |

The other five league messages were not sent on the pin (each stop costs a launch, 7-10 min on the loaded workstation);
their stop is the same NULL `GetLeague` dereference by the source [C]. In the first two stops `vp64helper.exe` could not
be started (`CreateProcessW error 1114` in `server.log`; lead-5300 saw the same on the cloaked harness launch), so no
popup there; the report folder was written each time.

Live, fix [L, 2026-12-02 18:05-18:24, the same instance and game set-up]: the fix's DLL `7691b870...` put in place of the
installed one and the manifest's `x64_dll.sha256` set to it (both kept by SHA-256 and put back by hash after; the proxy
accepted the swapped DLL). At turn 0 (same state as above) all eleven messages in one chunk, in this order:
ArchaeologyChoice 0 and 1, StageCoup 99, MoveSpy 99, ChangeIdeology, LeagueVoteEnact, LeagueVoteRepeal,
LeagueVoteAbstain, LeagueProposeEnact, LeagueProposeRepeal, LeagueEditName (league 0). The proxy's call counts show all
eleven `Response*` calls delivered to the server's DLL; the game went on (a 60 s watch), turn 0 ended and turn 1 came
back (`turns.py end` / `wait`, rc 0), then an in-game exit. The server's `Logs/custommods.log` (lower case in the run
folder) holds exactly eleven refusal lines, one per message (`server/evidence/5132/live-fix-custommods-refusals.txt`);
the pin runs hold none. Both archaeology lines name choice 0, although the second chunk call passed 1 [L]: unexplained
(the EXE's binding or the proxy's marshalling of the enum) [I]. The arms' own log: `live-arms-c5h-55-c.txt`.

A first try on c5h-55-mpk2 (VP 5.5 modpack form on F:) failed for a reason outside the ticket: two launches stalled
before any window or log at 25 s of CPU right after the NVIDIA D3D start (`no main window after 120 s`), with F:
saturated (the installer took 11 min there, 2 min on C:) [L]; the same launch on c5h-55-c (C:) took 19-23 s.

Builds [L, 2026-12-02]: x64 release-pgo of `83a7804be` with the pin's locked profile `vp64-126d6de1a` (one LTO link,
774 s, `7691b870...`; the build warns that the profile was trained on `126d6de1a`, as every pin build does); 32-bit release
of `c59d7c541` (`563628ae...`; the i0 pin's own build is `8ad03b11...`). `server/evidence/5132/build_5132.sh`. A first
x64 link of the three-message commit `c9d8daf27` (`d2430348...`) was superseded by the widened scope and left unused on F:.

### 8.5 For the known-crash list and the pins

- Player path: multiplayer only (a peer out of step, or a modded UI); single player sends none of these without its
  state. Stock 32-bit VP has the same code, so the 64-bit patch neither adds nor removes the fault [C].
- Into beta 7's pins via 5083: the two fork branches above, one commit each, no game-result change (the smoke above).
- Upstream (D344, the owner's call): upstream master `8cbddf877` has the same unguarded handlers [C]; nothing was sent.

### 8.6 Not verified

- The 32-bit DLL with the guards was built but not run: no headless host can send these messages and the live arms
  used the x64 server; the i0 branch carries the same diff on byte-identical files [C].
- Five league messages (VoteRepeal, VoteAbstain, ProposeEnact, ProposeRepeal, EditName) stopped on the pin by source
  reading only; all eleven were refused live on the fix.
- A message WITH its state (a finished dig, a spy, a league, an ideology switch) after the guards: the guards' conditions
  are exactly the callees' checks [C], and the 20-turn AI smoke is identical, but no human path with state was played.
- Why the second archaeology refusal logs choice 0 (section 8.4).
- `run_d10.py` and the PGO identity sets were not run on the fix.

Sources: the pins' and upstream master's sources (read-only in `C:/c5-64bit-work/5132/fork`); the run folders under
`C:/c5-64bit-work/5132/runs/` (headless) and `C:/c5-64bit-work/5132/run/inst-c5h-55-c/` (live; not committed: they hold
user paths); `server/evidence/5132/`.

## 9. #13761: the tactical AI keeps better plans when every score is negative (ticket 5145)

Ticket 5145 (p6, account B, impl-5145), 2026-12-02, D358 (trusted author). Branch `task-5145-tactical-negative-floor`;
evidence `server/evidence/5145/`. Upstream pull request #13761 (CIVITAS-John), OPEN when taken, fetched read only into the
ticket's own `--shared` clone as `refs/pr/13761` (`server/evidence/5145/fork_setup.sh`, 2026-12-02 19:0x EST): head
`bc7817fc7120b58bddd19225b0b1b6dd8439a497`, one commit ("Keep better tactical plans when scores are negative", author date
2026-12-02 17:41:39 -0600) on upstream master `8cbddf877`, one file, +1 -1. Nothing was sent upstream (D344).

### 9.1 The line, read [C: `git show refs/pr/13761`; both pins' `CvTacticalAI.cpp`]

`TacticalAIHelpers::FindBestUnitAssignments` (line 12590 on both pins) searches tactical positions. The i0 pin
`fa720bb48`'s `CvTacticalAI.cpp` is the pull request's pre-image blob `c5f8f5b23` exactly; the x64 pin `d351d20b3`'s
differs from it in one line only, an x64 port line in `makeNextAssignments` (9460, `max<size_t>`), so the pick applies
to both unchanged. A completed position whose finish moves are acceptable but which neither kills nor
improves the arrangement (`isKillOrImprovedPosition` false) is rejected for lack of progress, and
`CvTacticalPosition::addFinishMovesIfAcceptable` raises `iBestNoProgressScore` (start `INT_MIN`) to its `getScoreTotal()`
(an `int`). The best completed position is then used only if it reaches a floor set by that rejected score; else the
search returns no assignments and its units stay free for other tasks. The floor came in with upstream #13578 (the same
author, squash `70057b94e`, 2026-11-21, "Stop rewarding the tactical AI for ending a unit's turn in place"), which both
pins carry.

| | Condition for using the best plan |
|---|---|
| Pins | `iBestNoProgressScore == INT_MIN \|\| score >= 0.8 * iBestNoProgressScore` |
| #13761 | `iBestNoProgressScore == INT_MIN \|\| score >= (iBestNoProgressScore < 0 ? iBestNoProgressScore : 0.8 * iBestNoProgressScore)` |

For a positive rejected score N the floor stays 0.8 N; for N = 0 both are 0. For a negative N, 0.8 N lies above N
(N = -100: floor -80), so the pins threw away a plan scoring between N and 0.8 N, one at least as good as the plan
rejected for no progress, and the units got no tactical orders from that search. With #13761 the floor is N itself: such
a plan is used. Only AI tactical choices change; nothing in the save format, the interface or the EXE's calls. The
conditional's type is `double` (an `int` and a `double` operand), so the comparison is the same `int >= double` as
before, in both the 32-bit and the x64 build [C].

### 9.2 The fork branches [C]

`server/evidence/5145/fork_branch.sh` (in `C:/c5-64bit-work/5145/fork`): the commit picked without `-x`, author, author
date and message kept, committer the fork's public handle (D329); `git range-diff bc7817fc7~1..bc7817fc7 <pin>..<branch>`
`=` on both.

| Branch | Base (pin) | Head | Describe |
|---|---|---|---|
| `x64-5145-tactical-negative-floor` | x64 `d351d20b3` (`deps/dll.lock`) | `e6eba19de7f4b085421f1f5cace719aa9b6cd8b7` | `0.1b5h3-5-ge6eba19de7` |
| `i0-5145-tactical-negative-floor` | i0 `fa720bb48` (`deps/i0.lock`) | `088dd38bb5425d4328a62ff1208ab883c2ca552f` | `Release-5.5-33-g088dd38bb5` |

For beta 7's pins (5083): `git merge-tree --write-tree` of the x64 branch with `x64-5119-embarked-sight-refresh`,
`x64-5120-no-missionary-units`, `x64-5124-johnsterid-merged` and `x64-5132-net-message-guards`, and of the i0 branch with
`i0-5120-no-missionary-units`, `i0-5120-crash-stack-ebp`, `i0-5124-johnsterid-merged` and `i0-5132-net-message-guards`:
all clean; none of the eight changes `CvTacticalAI.cpp`. PUSH: 9.4.

### 9.3 Builds and the 20-turn smoke [L, 2026-12-02, workstation]

All on MC-B's GO #28122 (D121), one step at a time (`server/evidence/5145/build_5145.sh`, `smoke_5145.sh`):

- **x64**, 19:14-19:21: release-pgo of `e6eba19de` with the pin's locked profile `vp64-126d6de1a` (the 5124 recipe:
  `tools/x64-dll/build.py --src <x64-wt> --unlocked --config release-pgo --stubs <0981's deps-pgo3/stubs> --shorten`
  through `quietlock.py run`): compile 178/178 in 42.3 s, lld-link rc 0 in **306.5 s** (peak private 10.9 GB), 0
  undefined symbols, repeatability OK, narrowing 799 / 0 new, PGO 9 of 47,436 functions unmatched (0.019 %; the
  retrain warning only because the profile is the pin's); DLL
  **`30c9661fd443f35f8e6274c238fac1b1854c4edffdc19a1f10553e321740703e`** (19,138,048 B), out
  `F:/c5-64bit-work/5145/dll-pgo`, arm `F:/c5-64bit-work/5145/layout-fix/bin` (0996's `layout-pgo/bin`, server.exe
  `b8f9e18b...`, with this DLL and PDB).
- **x86 (i0)**, 19:22-19:26: release of `088dd38bb` inside the link place (0902's `build_x86.sh` through
  `server/evidence/5145/x86_rel_linkplace.py`): compile 45.9 s, LTO link 217.2 s; DLL
  **`44bc9bde116804cd793fc0abf8f6596a8230595653f185c273bd4f9240e290fb`** (13,477,376 B), copied to
  `F:/c5-64bit-work/5145/x86-fix`. Not run (9.5).
- **20-turn smoke**, 19:27-19:29: a copy of `VP55-HUGE_0350-B` (5132's copy, `87fbdfec...`) played 350 -> 370 by
  `run_server.py --load` in the fix arm: **passed**, `run_server` exit 0, 0 crashes, 590 updates, autoplay 137.2 s (a
  wall-clock indication only, D106); `CvAssert.log` only the two LEADER_WASHINGTON diplomacy-response asserts (CvGame.cpp
  6065 / 6159) that 5124's and 5132's runs of the same window had (`server/evidence/5145/smoke-fix.txt`). Pin arm: 5132's
  `smoke-pin` of the same save copy in the same layout (DLL `989308ca...` = `d351d20b3`), whose summary 5132's own
  AI-identical fix arm reproduced byte for byte (8.4), so no second pin game was run.
- **Result: no game-result difference in this window.** The fix's `final-summary.txt` is byte-identical to the pin's
  (`b78005e8...`, the file is `server/evidence/5132/smoke-final-summary-T370.txt`), and so is
  `render-events-per-turn.tsv` (`76f4b406...`); `custommods.log` differs only in the build stamp and version lines. So on
  this late-game save no tactical search in these 20 turns changed an outcome through the new floor [L]. Whether the
  changed branch was reached at all is not measured (9.5). The ticket expected a difference; its absence here does not
  show the line is inert elsewhere (other saves, war-heavy windows, other eras).

### 9.4 Push, lock values, credits [C]

Both branches pushed to the fork 2026-12-02 19:27 (`server/evidence/5145/fork_push.sh`; `git ls-remote`:
`x64-5145-tactical-negative-floor` `e6eba19de...`, `i0-5145-tactical-negative-floor` `088dd38bb...`, `master` and `x64`
unchanged at `dacbb5167`). The pull request head was checked again just before the push (`git ls-remote` of
`refs/pull/13761/head`: still `bc7817fc7`). Patch of the x64 commit: `server/evidence/5145/fork-x64-e6eba19de.patch`.
Lock values if `x64-5145-tactical-negative-floor` became the x64 pin on its own: commit
`e6eba19de7f4b085421f1f5cace719aa9b6cd8b7`, fingerprint **v1
9e57530f6fe02b0e8f0502aee0273e8d012dec626d4e3e48f88ecd1ec0293d90 493 files**
(`tools/x64-dll/src_fingerprint.py --git <clone> --commit e6eba19de`); i0 `088dd38bb`, `Release-5.5-33-g088dd38bb5`.
Beta 7's pins (5083) merge it with the other beta-7 branches cleanly (9.2). Credits for the notices: upstream pull
request #13761 and its author (CIVITAS-John), D346, named as an open pull request until upstream merges it. If upstream
changes the head before the cut, the new head is picked the same way and this section says so (ticket acceptance).
Game results: identical to the pin on the one save window run (9.3); the change is AI-only, so a later save-identity or
benchmark comparison against a pin without it may still differ, and should name whether both sides carry #13761.

### 9.5 Not verified

- No failing-first case: the change has no fault to reproduce, only a choice the AI makes. How often a search meets a
  negative floor with its best plan between N and 0.8 N is not counted (no log line names it; a count would need an
  instrumented build, one more LTO link). On the one 20-turn window run it changed no outcome (9.3).
- The 32-bit DLL built but not run in this ticket (the i0 branch carries the same line, and its file is upstream's
  pre-image, 9.1).
- No live game; the AI's play quality is the author's claim, not measured here.

Sources: the pins' and upstream's sources (read only in `C:/c5-64bit-work/5145/fork`); the run folder
`C:/c5-64bit-work/5145/runs/` and 5132's pin run `C:/c5-64bit-work/5132/runs/smoke-pin/` (not committed: they hold user
paths); `server/evidence/5145/`.

## 10. Four DLL fixes of Lua event arguments by JohnsterID: #13763, #13764, #13765, #13766 (ticket 5154)

Ticket 5154 (p7, account B, impl-5154), 2026-12-02/03, D358 (trusted author). Branch
`task-5154-johnsterid-lua-event-args`; evidence `server/evidence/5154/`. Four upstream pull requests, OPEN when taken,
opened 2026-12-02 23:35 EST, each one commit on Release-5.5 `b0bce8c2f` (author JohnsterID, author dates 2026-11-30
07:01:07/08 +1100), DLL only; fetched read only into the ticket's own `--shared` clone `C:/c5-64bit-work/5154/fork` as
`refs/pr/<n>` (`fork_setup.sh`, 2026-12-02 23:5x; upstream master then `8cbddf877`). Nothing was sent upstream (D344).
The pull request texts were read as data only.

**Result.** All four are taken on fork task branches for both pins (`x64-5154-lua-event-args`,
`i0-5154-lua-event-args`), authors kept; three picks equal their pull requests, #13766 differs in one context line only
(10.2). Both pins link (x64 DLL `ec101ba1...`, x86 `83fb2abf...`). Failing first on the x64 pin, fixed [L, headless]:
EventUnitCreated hands Lua the cut address of the new unit (-1882457280), and `GetUnitByID` of it returns the player's
first unit, an unrelated one (#13764); PlayerAnarchyBegins sends 1/0, so `if bBegins` says "begins" when anarchy ends
(#13766). VP's own Lua listens to none of the six events: the 20-turn smoke is byte-identical to the pin's (10.4).

### 10.1 The four, read line by line [C: `git show refs/pr/<n>` (`show_prs.sh`); the pins' sources]

How the DLL sends these events [C, both pins' `CustomMods.cpp`]: `GAMEEVENTINVOKE_HOOK` / `_VALUE` are
`CustomMods::eventHook` / `eventAccumulator(const char* szName, const char* p, ...)`. The second string of each
`GAMEEVENT_*` define is a format; `parseVariableArgs` walks it and, per letter, reads one variadic argument: `b` reads
`va_arg(vl, int)` and pushes a Lua boolean (`!!value`), `i` reads `va_arg(vl, int)` and pushes an integer, any other
letter reads a `char*` and stops. The format, not the call, decides how many arguments are read.

| PR (head) | File, line(s) on the pins | Pins | With the PR |
|---|---|---|---|
| #13763 (`ba540ed8d`) | `CustomMods.h` 1453 | `GAMEEVENT_CityFlipRecipientChance` is `"CityFlipChance", "iii"`: `CvPlayer::GetMostUnhappyCityRecipient` (`CvPlayer.cpp` 22110) raises **CityFlipChance** with three arguments (city id, player, recipient) for each possible recipient and adds the listeners' sum to that recipient's score; `CityFlipRecipientChance` is never raised | the event is raised under its own name; `CityFlipChance` (22035, two arguments) only for the choice of the revolting city |
| #13764 (`0cd54a3ff`) | `CvCity.cpp` 7146, 7176 (pre-image lines) and `CvPlayer.cpp` 8417, 8546 (`DoEventChoice`: units an event choice makes), `CvPlayer.cpp` 21782 (`DoCityRevolt`) | `EventUnitCreated` (`"iii"`) gets `pUnit` and `CityFlipped` (`"iii"`) gets `pMostUnhappyCity`, each a pointer, read back with `va_arg(vl, int)` | the unit's `GetID()` and the city's `GetID()` |
| #13765 (`b626fb296`) | `CustomMods.h` 1298 | `EspionageNotificationData` format `"iiiiiiiibiibi"` (13 letters); `CvEspionageClasses.cpp` 4530 (under `MOD_EVENTS_ESPIONAGE`) sends 7 values (city X, Y, attacking player, defending player, spy result, stolen tech, amount stolen), so arguments 8-13 are read past the call's arguments | format `"iiiiiii"`: 7 arguments; 8-13 are nil to a listener |
| #13766 (`e272c8b08`) | `CustomMods.h` 1454 | `PlayerAnarchyBegins` format `"iii"`: `CvPlayer::SetAnarchyNumTurns` (24878/24880 on the fix) sends `true`/`false`, which arrive as the numbers 1 and 0, both true in Lua | format `"ibi"`: a Lua boolean |

**#13764 on x64 [C].** Under the Microsoft x64 calling convention every variadic argument takes an 8-byte slot, and
`va_arg(vl, int)` reads the low four bytes of it. A pointer passed for an `i` letter therefore reaches Lua as the low 32
bits of the object's address, signed: on x64 the high half is cut off; on the 32-bit DLL it is the whole address. Neither
is an id: `Players[owner]:GetUnitByID(v)` / `GetCityByID(v)` with it finds nothing (or, by chance, another object), and
the value differs from machine to machine (multiplayer). The read is defined on both builds (no crash): the slot is
there. With the pull request both builds send the id (an `int`), and the hook reads exactly what was sent.

**#13765 [C].** Reading 6 slots past the 7 sent arguments reads the caller's stack beyond its outgoing arguments, on
both builds (no fault: it is mapped stack; the values are whatever lies there). `b` letters among them turn that into a
boolean. With the pull request a listener gets the 7 values and nil.

**VP's own Lua [C, the fork tree of both pins: `(1) Community Patch`, `(2) Vox Populi`, `(3a) VP - EUI Compatibility
Files`, `UI_bc1`].** No file registers a listener on any of the six events (`EventUnitCreated`, `CityFlipped`,
`CityFlipChance`, `CityFlipRecipientChance`, `EspionageNotificationData`, `PlayerAnarchyBegins`); the only near names are
`Events.SerialEventUnitCreated` listeners (an engine event, not these). So with VP alone nothing a player sees changes;
the fixes matter to mods that listen. `NewEventTables.xml` line 128 still documents EventUnitCreated's third argument as
`CvUnit* pUnit` (not changed by the pull request; a comment only).

All four change only what a Lua listener receives; nothing in the save format, the game's rules without listeners, or the
EXE's calls. `CvGameCoreDLL_Expansion2/CustomMods.h` is the same blob on both pins and upstream's pre-image
(`9d697e61e`); `CvCity.cpp` and `CvPlayer.cpp` differ from the pre-image on both pins elsewhere, and the picks apply
without a conflict (git's three-way merge).

### 10.2 The fork branches [C]

`server/evidence/5154/fork_branch.sh` (in `C:/c5-64bit-work/5154/fork`): the four commits picked in pull request order
without `-x`, author, author date and message kept, committer the fork's public handle (D329).

| Branch | Base (pin) | Head | Describe |
|---|---|---|---|
| `x64-5154-lua-event-args` | x64 `d351d20b3` (`deps/dll.lock`) | `05ccc3707dfe9599936e050bb8b0e177b1aa0088` | `0.1b5h3-8-g05ccc3707d` |
| `i0-5154-lua-event-args` | i0 `fa720bb48` (`deps/i0.lock`) | `64945a3104eb117818b89801e3b8570c79b5cfd2` | `Release-5.5-36-g64945a3104` |

`git range-diff <head>~1..<head> <branch commit>~1..<branch commit>`, one by one: `=` for #13763, #13764, #13765 on both
branches; **`!` for #13766, in one context line only**: #13763 changes line 1453 and #13766 line 1454 of `CustomMods.h`,
and git stops a cherry-pick on adjacent changed lines as a conflict, in either order. Resolved by keeping both
(`resolve_13766.py`, which refuses any other conflict shape); #13766's own `-` and `+` lines are the pull request's, only
the context line above them reads `"CityFlipRecipientChance"` (#13763's change). Upstream meets the same when it merges
both. The branch differs from its pin in the four pull requests' lines and nothing else (`git diff --stat d351d20b3
x64-5154-lua-event-args`: `CustomMods.h` 3 lines, `CvCity.cpp` 2, `CvPlayer.cpp` 3; 8 insertions, 8 deletions).

For beta 7's pins (5083): `git merge-tree --write-tree` of the x64 branch with `x64-5120-no-missionary-units`,
`x64-5124-johnsterid-merged`, `x64-5132-net-message-guards`, `x64-5145-tactical-negative-floor` (at the pin as merge
base) and with `x64-5119-embarked-sight-refresh` (cut from the older pin `126d6de1a`; at their own merge base,
`merge_5119.sh`), and of the i0 branch with `i0-5120-no-missionary-units`, `i0-5120-crash-stack-ebp`,
`i0-5124-johnsterid-merged`, `i0-5132-net-message-guards`, `i0-5145-tactical-negative-floor`: all clean. PUSH: 10.5.

### 10.3 Builds [L, 2026-12-03, workstation]

Both on MC-B's GO #28386 (D121, the link place one at a time; after impl-5153's link), `server/evidence/5154/build_5154.sh`:

- **x64**, 00:11-00:18: release-pgo of `05ccc3707` with the pin's locked profile `vp64-126d6de1a` (`tools/x64-dll/build.py
  --src <x64-wt> --unlocked --config release-pgo --stubs <0981's deps-pgo3/stubs> --shorten` through `quietlock.py run`):
  compile 178/178 in 45.4 s, lld-link rc 0 in **330.6 s** (peak private 10.9 GB), 0 undefined symbols, repeatability
  OK, narrowing 799 / 0 new, PGO 8 of 47,436 functions unmatched (0.017 %; the retrain warning only because the profile
  is the pin's); DLL **`ec101ba119425dbe9603765ec37bf84f292b9c7616bb9ca2835f2c10c5f1e238`** (19,140,608 B), out
  `F:/c5-64bit-work/5154/dll-pgo`, arm `F:/c5-64bit-work/5154/layout-fix/bin` (0996's `layout-pgo/bin`, server.exe
  `b8f9e18b...`, with this DLL and PDB; the pin arm is 0996's `layout-pgo/bin` itself, DLL `989308ca...` = `d351d20b3`).
- **x86 (i0)**, 00:19-00:23: release of `64945a310` inside the link place (0902's `build_x86.sh` through
  `server/evidence/5154/x86_rel_linkplace.py`): compile 57.6 s, LTO link 227.7 s; DLL
  **`83fb2abf1d2b58e258a7be027295536205f2c7d341923a7876e7696a76370f4b`** (13,477,376 B), copied to
  `F:/c5-64bit-work/5154/x86-fix`. Built, not run (10.6).

### 10.4 The probe and the 20-turn smoke [L, 2026-12-03, workstation, headless]

`server/evidence/5154/probe_5154.lua` (through `run_server.py --lua-probe`, `run_5154.sh probe <pin|fix> <layout bin>`)
on a copy of `VP55-HUGE_0350-B` (5132's copy, `87fbdfec...`), played 350 -> 370: it registers one logging-only listener
on each of the six events (returning nothing, so an accumulator's sum is unchanged: the server adds numeric results
only, `srv_lua.cpp` `LuaDispatch`), then makes two stimuli on the copy: `SetAnarchyNumTurns(2)` then `(0)` on one major
civ (#13766), and `DoEventChoice` of the first `EventChoice_FreeUnitClasses` row (VP: `PLAYER_EVENT_DEATH_MERCHANT_CHOICE_2`,
one caravan per city) for the major civ with the fewest cities, with the player's unit ids read before and after
(#13764). The other events are caught when the AI meets them in the 20 turns.

**Probe, pin against fix** (pin: 0996's `layout-pgo/bin`, DLL `989308ca...` = `d351d20b3`; fix: `layout-fix/bin`, DLL
`ec101ba1...`; both server.exe `b8f9e18b...`; save copy `87fbdfec...`; GO #28386; 00:23-00:29; the lines are
`server/evidence/5154/probe-lines.txt`):

| Event | Pin (failing first) | Fix |
|---|---|---|
| PlayerAnarchyBegins after `SetAnarchyNumTurns(2)` then `(0)` on player 3 (#13766) | `3, 1, 2` then `3, 0, 0`: the second argument a **number** both times, so `if bBegins then` takes the "begins" branch **at the end of anarchy too** (`begins,begins`, WRONG) | `3, true, 2` then `3, false, 0`: a boolean; `begins,ends` (CORRECT) |
| EventUnitCreated from `DoEventChoice(PLAYER_EVENT_DEATH_MERCHANT_CHOICE_2)` (id 58) for player 3 (9 cities; the choice made one caravan, unit id **524851**) (#13764) | third argument **-1882457280** (`0x8fcbfb40`, divisible by 16 as a heap address is): not the new unit's id; and `Players[3]:GetUnitByID(-1882457280)` returns **another unit, a UNIT_GREAT_WAR_INFANTRY at 98,43**, so a listener would act on the wrong unit | third argument **524851** (`0x00080233`); `GetUnitByID` returns the new UNIT_CARAVAN at 107,37 (CORRECT) |

So the x64 pin hands a listener the low 32 bits of the `CvUnit` address [L: the value is not an id and is 16-aligned;
[C] for "low 32 bits": `va_arg(vl, int)` of a pointer slot, 10.1]. Why the lookup found another unit [C,
`CvLuaPlayer::lGetUnitByID`, `CvLuaPlayer.cpp` 11295 on the x64 pin]: `getUnit(id)` looks the exact id up (no unit has
it), and the binding then treats any id below 1000 as a sequential index ("sometimes Lua unit IDs are actually sequential
indices"): an id of 0 or less returns `firstUnit`, the player's first unit. Whenever bit 31 of the address is set, as
here, the cut value is negative, so a listener that looks the unit up gets the player's first unit instead of nil; a
cut value from 1 to 999 would give the n-th unit, and one of 1000 or more gives nil. `lGetCityByID` (11187) has the same fallback
[C], so a `CityFlipped` listener on the x64 pin that looks the city up with a negative cut value gets the owner's first
city (usually its capital), not the revolting one [I: no `CityFlipped` was raised in these runs]. Both runs: `run_server` exit 0, 0 crashes, `CvAssert.log`
only the two LEADER_WASHINGTON diplomacy-response asserts (CvGame.cpp 6065 / 6159) that 5124's, 5132's and 5145's runs of
this window had. The natural events: no `CityFlipped` and no `EspionageNotificationData` in either run's 20 turns;
`CityFlipChance` from turn 367 on in both (the cap of 25 logged lines was reached by two-argument calls); the
three-argument recipient calls are counted in the second pair below.

**Second pair** (00:31-00:37, the same arms and save, `RUNTAG=b`; the probe then counts calls per event and number of
arguments and logs the totals at the first `PlayerDoTurn` of each game turn): the two stimuli gave the same lines as the
first pair, and at turn 370 both arms had `PlayerAnarchyBegins/3=2 EventUnitCreated/3=1 CityFlipChance/2=36`, nothing
else. So in these 20 turns no recipient call was made (on the pin it would have shown as `CityFlipChance/3`; on the fix as
`CityFlipRecipientChance/3`), and no `CityFlipped` or `EspionageNotificationData`: #13763 and #13765 stay [C] (10.1)
on this window. The listeners themselves changed nothing they could: the counts are equal in both arms.

**20-turn smoke**, 00:32-00:37, the fix arm without the probe (`run_5154.sh smoke fix`, 5132's smoke flags exactly):
**passed**, `run_server` exit 0, 0 crashes, 590 updates, turn loop 134.7 s (a wall-clock indication only, D106);
`CvAssert.log` only the two known asserts. Pin arm: 5132's `smoke-pin` of the same save copy in the same layout (DLL
`989308ca...`), as 5145 used it, so no second pin game. **The fix's `final-summary.txt` is byte-identical to the pin's**
(`b78005e8...`; the file is `server/evidence/5132/smoke-final-summary-T370.txt`), and so is
`render-events-per-turn.tsv` (`76f4b406...`): as expected, since nothing listens to these events in this run [L].
Extracts: `server/evidence/5154/probe-lines.txt`, `smoke-fix.txt` (`collect.sh`).

### 10.5 Push, lock values, credits [C]

Both branches pushed to the fork 2026-12-03 00:38 (`server/evidence/5154/fork_push.sh`; `git ls-remote`:
`x64-5154-lua-event-args` `05ccc3707...`, `i0-5154-lua-event-args` `64945a310...`, `master` and `x64` unchanged at
`dacbb5167`). The pull request heads were checked again just before the push (`git ls-remote` of
`refs/pull/1376{3,4,5,6}/head`: unchanged). Patch of the x64 branch's four commits:
`server/evidence/5154/fork-x64-05ccc3707.patch`. Lock values if `x64-5154-lua-event-args` became the x64 pin on its own:
commit `05ccc3707dfe9599936e050bb8b0e177b1aa0088`, fingerprint **v1
54bf41fd8dfee6b160239fe378cad4afd1c395930beb0616652f7468e488144c 493 files** (`tools/x64-dll/src_fingerprint.py --git
<clone> --commit 05ccc3707`); i0 `64945a310`, `Release-5.5-36-g64945a3104`. Beta 7's pins (5083) merge it with the other
beta-7 branches cleanly (10.2). Credits for the notices: upstream pull requests #13763, #13764, #13765 and #13766 and
their author (JohnsterID), D346, named as open pull requests until upstream merges them. If upstream changes a head
before the cut, the new head is picked the same way and this section says so. Game results: identical to the pin on the
one window run (10.4); the change alters only what a Lua listener receives, so a game with a mod that listens to one of
the six events can differ, by design.

### 10.6 Not verified

- `CityFlipRecipientChance` / the pin's three-argument `CityFlipChance` (#13763), `CityFlipped` (#13764's city half) and
  `EspionageNotificationData` (#13765) were not raised in the 20-turn window (10.4, second pair); they rest on the
  reading [C] of 10.1. No Lua binding reaches `DoCityRevolt` or `GetMostUnhappyCityRecipient` to force them.
- The 32-bit DLL built but not run in this ticket (the i0 branch carries the same lines; on 32 bits #13764's value is the
  whole address, not a cut one, and still no id).
- No live game (EXE + server): the product passes the DLL's GameEvents arguments to the EXE's Lua through the proxy's
  Lua bridge as the same typed values (`SrvArgs`/remote args), so the effect a mod sees there is expected to be the same
  [I].
- That the pin's 6 extra `EspionageNotificationData` slots never fault is [C] by reading (stack memory of the caller),
  not exercised.

Sources: the pins' and upstream's sources (read only in `C:/c5-64bit-work/5154/fork`); the run folders
`C:/c5-64bit-work/5154/runs/` (not committed: they hold user paths) and 5132's pin run
`C:/c5-64bit-work/5132/runs/smoke-pin/`; `server/evidence/5154/`.
