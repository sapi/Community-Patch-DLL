# Upstream DLL pull requests taken into VP64 by fork branch: #13757 and #13754 (ticket 5120)

> **Upstream's name (D378, 2026-12-04; note by ticket 5218).** LoneGazebo/Community-Patch-DLL and
> VoxPopuliTeam/Vox-Populi are one repository: on 2026-12-04 upstream moved to the organization VoxPopuliTeam and was
> renamed. Issue and pull request numbers are kept, so `#13757` here is `VoxPopuliTeam/Vox-Populi#13757`. Every old web
> and git address redirects [L, 2026-12-04 16:06 EST, `server/evidence/5218/urlcheck.txt`: each of 12 old addresses
> (repository, labels, issues, release pages Release-1.2/5.4.8/5.5, tree Release-5.4.8, issues and pulls 13406, 13522,
> 13690, 13695, 13700) answers 200 at its new address; the MC's check of 15:5x found the Release-5.5 page 301 and an
> equal `ls-remote` of Release-5.5]. Research, decision and day logs, tracker logs and evidence keep the old name as
> written; current code, tools, tests and the installer's release table use the new one. What was renamed and what was
> kept on purpose: `server/evidence/5218/README.md`.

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

## 11. #13778: a culture bomb with no receiving city (ticket 5214)

Ticket 5214 (p8, account B), 2026-12-04, D358 (trusted author). Branch `task-5214-culture-bomb-no-city`; evidence
`server/evidence/5214/` (scripts and logs). Upstream pull request #13778 (CIVITAS-John), OPEN when taken, opened
2026-12-04 13:27 EST, fetched read only into the ticket's own `--shared` clone `C:/c5-64bit-work/5214/fork` as
`up/pr13778` (`fetch.sh`, 2026-12-04 14:0x EST): head `6e6002e42eb837a564d3d893870f73566e0c7e71`, one commit ("Skip
culture bombs when there is no city to receive the tiles", author John Chen, author date 2026-12-04 12:26:49 -0600),
`CvUnit.cpp` +3 only. Nothing was sent upstream (D344).

### 11.1 The fault, read [C: the beta 7 x64 pin's `CvUnit.cpp` and `CvCity.cpp`, `readfn.sh`]

`CvUnit::PerformCultureBomb(iRadius)` picks the city that receives the bombed plots: the plot's owning city when the unit
stands on its own territory, else the nearest of the player's cities, else the capital. With none of these (a player with
no city) `pBestCity` stays NULL. The `doInstantYield` call is guarded, but the plot loop then runs
`pLoopPlot->setOwner(getOwner(), pBestCity->GetID())` unguarded (x64 pin line 12811): a NULL dereference, the DLL stops
the game, at the first plot that changes owner. The `ChangeNumTimesCultureBombed` line after the loop is guarded. The
fix returns right after the capital fallback when `pBestCity` is NULL, so a bomb with no receiver does nothing.
Callers [C]: `CvUnit::DoCultureBomb` (the unit's culture bomb mission; it applies the cooldown before the call, so with the
fix the cooldown is still spent), the improvement-build path (`CvUnit.cpp` ~13502, an improvement with
`CultureBombRadius`, e.g. a citadel built by a Great General), and city founding (`CvCity.cpp` 634, after the new city
owns its plot, so it always finds a city). Which game situation reaches the first two with no city (a player whose last
city was just lost while a unit acts, or a mod) is [I]; not reproduced in this ticket.

### 11.2 The fork branches [C, `pick.sh`, log `pick.log`]

Picked in memory (`git merge-tree` with the commit's parent as base, `git commit-tree`; 5097's method): author, date and
message kept, committer the handle (`C:/c5-64bit-work/keep/fork-author.txt`), no cherry-pick line; every pick's
`patch-id --stable` equals upstream's (`00426ae5353c`), +3 in `CvUnit.cpp`, no conflict on any base:

| fork branch | commit | base |
|---|---|---|
| `x64-5214-culture-bomb-no-city` | `35ed84e905ec43aec2e0ae193f512032cb36c9cf` | beta 7's `x64-vp55-0.1b7` `9455eae6c` (5083's clone) |
| `i0-5214-culture-bomb-no-city` | `74b8a6bf1ac0e094bdf27539b263ffb32f58fc93` | beta 7's `i0-vp55-0.1b7` `ded1ba2c5` (5083's clone) |
| `x64-5214-culture-bomb-no-city-0960` | `496cba85a03f134c0dc9c1a08dd1cbd1f52fe323` | 0960's `x64-0960-pin-move` `1e0c8d013` |
| `i0-5214-culture-bomb-no-city-0960` | `577716785dd45884755fea7b94d9170a31bacdf3` | 0960's `i0-0960-pin-move` `bcbb674b1` |

Each branch is its base plus the one commit, so the take (5083) and 0960 take it by fast-forward. Beta 7's pin
branches and 0960's heads were local only (not on the fork's remote at 2026-12-04 14:0x): the pushes carry their commits
to the fork as ancestors of the new branches. All four pushed 2026-12-04 14:1x EST (`push.sh`, `push.log`; `git
ls-remote` shows the four heads above); no existing branch was changed.

### 11.3 Compile checks without LTO [L, 2026-12-04, workstation, through `quietlock.py run`, `compile.sh`]

- x64 beta 7 pick, `build.py --unlocked --config fast --shorten --stubs keep/pins-5.5-a98c277ed/deps-x64-release/stubs`:
  exit 0, 0 errors, 0 unresolved; narrowing gate 799 unique sites, baseline 808, 0 new; compile 90 s, link 3.4 s; DLL
  16,299,008 B, SHA-256 `3bb46e70ffe757d6eb151a456d8d09cd33780946c6fea038494ea911aff32f3d` (14:08-14:11).
- i0 beta 7 pick, `server/evidence/0902/build_x86.sh <tree> debug`: exit 0; cpps 174 s, link 4.6 s; DLL 22,149,120 B,
  SHA-256 `5857cb6b54693d53f7460c278e38a76a1fe0e968125c995cca761dfdf5022f19`.

The release (LTO, PGO) DLLs are the take's and 0960's builds (D121).

### 11.4 The 0960 pair's compile checks [L, 2026-12-04 14:1x, workstation, same commands]

- x64 `-0960` (fast, `--shorten`): exit 0, 0 errors, 0 unresolved; narrowing 799 sites, 0 new; compile 81 s; DLL
  16,290,816 B, SHA-256 `7d213b72c2d70832c63bf38cb15d52a6d44bd6d705a0f2245a20b0cd4b0a3544`.
- i0 `-0960` (debug): exit 0; cpps 78 s, link 3.7 s; DLL 22,155,264 B, SHA-256
  `7c4b1700e999986da6aa25cb0ff7ca82c9a2f85fe04d3e980b9a3eeecde732d2`.

The filtered lines of all four build logs: `server/evidence/5214/compile-summary.txt`. 0960 held its last link (its PGO
profile is bound to the head) until these commits were known, 2026-12-04 14:1x.

### 11.5 Credits and upstream tracking

For the patch notes (the take's `PATCH-NOTES.md` "Thanks" line, D346): CIVITAS-John (#13761, #13778), where the line now
reads "CIVITAS-John (#13761)". Text for the fixes list: "A culture bomb by a player with no city no longer stops the game
(upstream #13778, CIVITAS-John)." Named as an open pull request until upstream merges it; if it merges in another form,
master's form replaces this pick at the next pin change (ticket acceptance).

### 11.6 Not verified

- No failing-first case: the no-city culture bomb was not reproduced headless or live; the fault and the fix rest on
  the reading of 11.1 [C].
- Neither DLL was run; only compiled and linked (11.3, 11.4). The 3 lines are upstream's exactly (patch ids, 11.2).

## 12. #13779: a nuclear blast over an empty area leaves fallout again (ticket 5217)

Ticket 5217 (p6, account B), 2026-12-04, D358 (trusted author). Branch `task-5217-nuke-fallout-empty-area`; evidence
`server/evidence/5217/` (scripts and logs). Upstream pull request #13779 (CIVITAS-John), OPEN when taken, opened
2026-12-04 13:50 EST, fetched read only into the ticket's own `--shared` clone `C:/c5-64bit-work/5217/fork` of 0960's
fork copy as `up/pr13779` (`fetch.sh`, `fetch.log`, 2026-12-04 14:3x EST): head `9621893dfc3858f20eb09cf8171296ba5228c1c1`,
one commit ("Restore fallout when nuclear blasts hit empty areas", author John Chen, author date 2026-12-04 12:49:54
-0600), `CvUnitCombat.cpp` +4 -6 only. For 0960's pins only, not beta 7 (cut 2026-12-04; not a crash fix). Nothing was
sent upstream (D344).

### 12.1 The regression, read [C: 0960's x64 pin head `496cba85a`, `readfn.sh`, `readfn.log`]

`CvUnitCombat::ApplyNuclearExplosionDamage(array, count, attacker, plot, level)` does three things in order: damages
the units in the array, then runs the terrain pass over every plot within `NUKE_BLAST_RADIUS` (2) of the target (the
target plot always, other plots with `NUKE_FALLOUT_PROB` 50 %: land plots without a city get the `NUKE_FEATURE`
fallout feature and their improvement pillaged; with `GLOBAL_NUKES_MELT_ICE`, ice is removed), then damages the cities
in the array. The terrain pass does not read the array.

- Stock and VP before 5.5: the plot form `ApplyNuclearExplosionDamage(plot, level)` filled a fixed
  `kDamageMembers[MAX_NUKE_DAMAGE_MEMBERS]` (64) and always called the array form; `ResolveNuclearCombat` (a unit's
  nuke) always called it with the combat info's members. Fallout fell whether or not anything stood in the blast.
- Upstream #13640 (JohnsterID, "Damage every unit and city in a nuclear blast, not only the first 32", commit
  `871c6f979`, 2026-11-24, in tag `Release-5.5`) sized the members by `CountNuclearExplosionVictims` (units plus
  cities in the blast radius) in a `std::vector`, and, to avoid `&v[0]` on an empty vector, returned early in the plot
  form (`if (vDamageMembers.empty()) return 0;`) and added `!vDamageMembers.empty() &&` before the call in
  `ResolveNuclearCombat`. With no unit and no city within 2 plots the array form is never called, so the terrain pass
  never runs: no fallout, no pillage, no ice melt. Every VP 5.5 build carries it, so beta 7's pins and 0960's heads do
  [C: tag containment, `readfn.log`].
- #13779 passes NULL and 0 instead of returning: `pkDamageMembers = v.empty() ? NULL : &v[0]`, generation only when
  non-NULL, and the array form always called; in `ResolveNuclearCombat` the `!empty() &&` guard is replaced by the
  same NULL. With 0 members both member loops of the array form do nothing, the terrain pass runs, and it returns 0, so
  the achievement branch (`> 0`) behaves as before.

Callers [C]: `ResolveNuclearCombat` (an atomic bomb or nuclear missile strike), `CvPlot::NukeExplosion` (`CvPlot.cpp`
836, Lua `Plot:NukeExplosion`), and the nuclear plant meltdown (`CvCity.cpp` 32155, at the city's own plot, so the
city is always a victim and the meltdown was never affected). Affected in play: a nuke, or a Lua nuke, aimed where no
unit and no city stands within 2 plots.

### 12.2 The fork branches [C, `pick.sh`, `pick.log`, `mergecheck.sh`, `mergecheck.log`]

Picked in memory (5214's method, 11.2): author, date and message kept, committer the handle, no cherry-pick line; each
pick's `patch-id --stable` equals upstream's (`e2c0ccc4bb02`), +4 -6 in `CvUnitCombat.cpp`, no conflict. 0960's
`CvUnitCombat.cpp` differs from #13779's parent only in `AttackAir` (the submarine strike hunk, 16+ 1-), far from the
picked lines.

| fork branch | commit | base |
|---|---|---|
| `x64-5217-nuke-fallout-empty-area` | `e52cc6540e69730972e738fde4252a1913360424` | 0960's `x64-0960-pin-move` `496cba85a` (carries 5214's 0960 pick) |
| `i0-5217-nuke-fallout-empty-area` | `91b71e458089f9d661794cc2ccdca86a6bed9e70` | 0960's `i0-0960-pin-move` `577716785` (carries 5214's 0960 pick) |

Each branch is its base plus the one commit, so 0960 takes it by fast-forward. Merge-tree against the fork's other
pick branches of the same flavour (0918, 5119, 5120, 5132, 5145, 5154): clean for all; `i0-growth-fixes` conflicts
with 0960's head already without the pick and touches no file of it (`mergecheck.log`). Pushed: 12.3.

### 12.3 Push and hand-over [C, `push.sh`, `push.log`]

Both pushed 2026-12-04 14:4x EST by URL under new names (`git ls-remote` shows the two heads of 12.2); no existing
branch was changed. The hashes went to impl-0960 at 14:4x, before its link 2/3 (the PGO profile is bound to the x64
head, so a pick has to land before the instrumented link, not only before 3/3); impl-0960 held that link for them.

### 12.4 Compile checks without LTO [L, 2026-12-04, workstation, through `quietlock.py run`, `compile.sh`, `compile_both.sh`]

Started only while no 5083 or 5097 heavy job was listed (the ticket's brief); logs filtered into `compile-summary.txt`.

- x64 `e52cc6540`, `build.py --unlocked --config fast --shorten --stubs keep/pins-5.5-a98c277ed/deps-x64-release/stubs`
  (11.3's command): exit 0, 0 errors, 0 unresolved; narrowing gate 799 unique sites, baseline 808, 0 new; compile 135 s,
  link 1.7 s; DLL 16,290,816 B, SHA-256 `4879159e84bbb329a56680e4b78d05e69686615bb83b35c9aade2c6c7b1728cb` (14:45-14:49).
- i0 `91b71e458`: the debug check was not run (a 5097 heavy game instance stayed listed from 14:47 past 14:57). In its
  place, 0960's own i0 release build of the same commit (impl-0960's report, 2026-12-04 14:43-14:51 EST):
  `build_vp_clang.py --config release` (clang-cl, LTO) rc 0, 0 warnings, compile 85 s, link 365 s; DLL 13,481,984 B,
  SHA-256 `020f32cc8ab67b47af389efea5d4e8d45f263aa8a0bb42b54d1271890886ed9b`, version "Release-5.5-42-g91b71e4580 Clean".
  The picked lines have no debug-only code, so the release compile covers them [I for the debug configuration].

The release (LTO, PGO) DLLs are 0960's builds (D121).

### 12.5 The headless check: a source-level argument instead

The acceptance asks for a headless nuke on an empty area, or a source-level argument. The argument (12.1) is used: the
fallout code is untouched by #13640 and #13779, and the only change is whether the array form is reached when the
victim count is 0, which the reading shows directly on both pins (same file content apart from `AttackAir`). A headless
check would need a game with a nuke-capable unit or Lua `Plot:NukeExplosion` on a test copy (no copy started in this
ticket); the cheapest form [I, not run]: on a headless save, `Map.GetPlot(x, y):NukeExplosion(1)` (binding
`CvLuaPlot::lNukeExplosion` -> `CvPlot::nukeExplosion(int, CvUnit*)` -> the plot form, `readlua.log`) at a land plot
with no unit or city within 2 plots and no nuke-immune feature, then `GetFeatureType()` of the target plot is the
fallout feature on the pick and unchanged on the pin (the target plot does not roll `NUKE_FALLOUT_PROB`: it always
takes fallout when the pass runs).

### 12.6 Credits and upstream tracking

For the patch notes of the release that carries 0960 (the "Thanks" line, D346): CIVITAS-John (#13761, #13778, #13779).
Text for the fixes list: "A nuclear strike on an area with no units or cities leaves fallout again (upstream #13779,
CIVITAS-John)." Named as an open pull request until upstream merges it; if it merges in another form, master's form
replaces this pick at the next pin change (ticket acceptance).

### 12.7 Not verified

- No failing-first case and no run of the fixed DLL: neither a nuke nor `Plot:NukeExplosion` was run on the pin or the
  pick (12.5); the regression and the fix rest on the reading of 12.1 [C].
- Beta 7 carries the regression (it is VP 5.5) and does not get this pick (the ticket's scope).
- The i0 debug configuration of the pick was not built (12.4); i0 rests on 0960's release build of the same commit.

## 13. Four fixes by CIVITAS-John: #13798, #13799, #13800, #13801, and #13804 (ticket 5286)

Ticket 5286 (p6, account B, impl-5286), 2026-12-06, D358 (trusted author; flagged by the fork watcher 21:48). Branch
`task-5286-upstream-13798-13801`; evidence `server/evidence/5286/` (scripts and their `.log` files). For the next pin
batch after 5277, not a hotfix. Nothing was sent upstream (D344). All four were OPEN upstream (VoxPopuliTeam/Vox-Populi)
when taken, each one commit on upstream master `525c91ea3`, author John Chen, fetched read only
into the ticket's own `--shared` clone `C:/c5-64bit-work/5286/fork` as `up/pr<n>` (`fetch.sh`, 2026-12-06 22:0x EST):

| PR | head | author date | files | what it fixes |
|---|---|---|---|---|
| #13798 | `d661b536aaf41857f09137d9a29e0d308212437f` | 2026-12-06 03:10:11 -0600 | CvPolicyAI.cpp, CvPolicyClasses.cpp/.h, CvWorldBuilderMapLoader.cpp, Lua/CvLuaPlayer.cpp (+35 -26) | every first ideology adoption gets the `PolicyGEorGM` trait reward and the `PlayerAdoptPolicyBranch` Lua hook |
| #13799 | `e3337180a553c880eb715b266ee34d232316301f` | 2026-12-06 12:11:30 -0600 | CvGlobals.cpp (+5 -3) | the crash handler's stack scan reads no SIB byte outside the checked candidate (follow-up to #13754) |
| #13800 | `23a32866180f2aa563b073973742fe91290effda` | 2026-12-06 12:11:30 -0600 | CvDllDatabaseUtility.cpp (+32 -3) | a foreign key `REFERENCES Parent` without a column no longer crashes the DLL-side check of #13791 |
| #13801 | `c218885d2d3b815b777538922b72247ebda9a7ab` | 2026-12-06 12:11:31 -0600 | CvUnit.cpp/.h (+16 -23) | setXY removes the old plot's sight before the embark flip (follow-up to #13740) |

### 13.1 The four, read line by line [C: `git show up/pr<n>` (`show.log`); both pins' sources (`readfn.sh`)]

- **#13798.** On both pins only `CvPolicyAI::DoChooseIdeology`'s own scoring pick (x64 pin `CvPolicyAI.cpp` 601-621) runs
  `doPolicyGEorGM` and `PlayerAdoptPolicyBranch` after `SetPolicyBranchUnlocked`; its two other exits (a vassal takes its
  master's ideology, 326; a team follows its leader, 384), the human choice (`CvDllNetMessageHandler.cpp` 998) and the
  forced vassal ideology of `CvPlayer::ChooseIdeology` (`CvPlayer.cpp` 11525 at x64) unlock the branch without either. The PR moves both into
  `CvPlayerPolicies::SetPolicyBranchUnlocked` behind a new last parameter `bApplyAdoptionEffects = true`, applied after
  the function's bookkeeping when the call actually unlocks an ideology (`IsPurchaseByLevel`), is not a revolution and
  `GetTurnIdeologyAdopted() == -1` (read before the same function sets the turn, x64 5360-5369). The WorldBuilder preset
  and Lua `Player:SetPolicyBranchUnlocked` pass `false` (behaviour kept); `LogBranchChoice` moves before the unlock in
  all three AI exits (log only). The pins' other callers [C]: `CvPlayer::doAdoptPolicy` (x64 24800) unlocks the branch of
  a policy already adoptable, so an ideology branch is unlocked already and nothing fires twice; `DoUnlockPolicyBranch`
  (CvPolicyClasses.cpp 5125) never reaches an ideology (`CanUnlockPolicyBranch` refuses `IsPurchaseByLevel`, 5181);
  `SwitchIdeology` (5597-5598) passes `bRevolution` true and keeps its own hook (5612). Game results change where an AI
  vassal, an AI team follower or a human takes a first ideology and has a `PolicyGEorGM` trait, or a Lua listener of
  `PlayerAdoptPolicyBranch` acts [I: by the reading].
- **#13799.** i0 only. The i0 pin carries #13754's `ModRmOperandLength` (CvGlobals.cpp 2882): for a two-byte `FF /2`
  candidate ending at the return address, a ModRM with `rm == 4` makes it read the SIB byte at the return address itself,
  one byte past the bytes `IsPrecededByCall` checked. The PR passes the bytes left and rejects such a candidate. The x64
  pin has no #13754 (5120, section 5): its `IsPrecededByCall` (x64 `CvGlobals.cpp` 2893) reads only `addr[-7]` to
  `addr[-1]`, so the fault does not exist there, and the PR conflicts with it (`inspect.log`).
- **#13800.** Not taken on either pin: it fixes the DLL-side `ValidateFKConstraints` that upstream #13791 (merged
  upstream as `116f36e50`, after Release-5.5) added to `CvDllDatabaseUtility.cpp`; neither pin carries #13791
  (`mapParentCopies` 0 hits on both) and both still call the database library's own `DB.ValidateFKConstraints()`
  (`CvDllDatabaseUtility.cpp` 550). The PR conflicts on both pins for that reason. The x64 rewrite of that library already
  resolves an implicit parent key (`tools/x64-dll/cvgamedatabase/src/Connection.cpp` 656-665: `bParentColumnGiven`, else
  `PrimaryKeyColumn`) [C]; the 32-bit pin uses the closed library, not read here. When a later pin takes #13791, #13800
  goes with it. (2026-12-08, ticket 5370: #13800 was merged upstream on 2026-12-07 as `fe63214d3`, and #13817 builds on
  it; section 16.)
- **#13801.** Applies to both pins, which carry #13740's setXY hunk (5119; `bFlipEmbarked` 2 hits each). With #13740 the
  flip is done at the top of `setXY` with the sight re-applied at the OLD plot in the NEW range; a water-to-land move
  thus puts a land unit's range-2 sight on the old water plot for a moment, which leaves no visibility count behind but
  REVEALS the plots it reaches. The PR computes `bFlipEmbarked` and `bDestinationEmbarked` up front, flips after the old
  plot's `changeAdjacentSight(..., false, ...)` (x64 branch 20653-20671), and gives `CheckWithdrawal` /
  `GetWithdrawChance` an attacker-moves argument so the civilian withdrawal check in between still compares the
  attacker's speed in its arrival state (default -1 = the old behaviour for every other caller: `CvUnitCombat.cpp` 3553,
  Lua `GetWithdrawChance`). #13740's `setPromotionActive` hunk stays. VP64 code between the old and the new flip site on
  the x64 pin [C]: `setEmbarked` calls `VP64Danger::UnitEvent(this)` (`VP64_SPEED_DANGER`), which bumps the danger epoch
  of `plot()`, still the old plot at the new site (m_iX changes after it), as before; `VP64Danger::UnitMove(old, new)`
  follows; nothing reads danger in between. No `#line` directive in any touched file on the pin or in 5277's two
  packages.
- **#13804** (added to the ticket 2026-12-06 22:3x; author schnetziomi5, not on the trusted list, the owner's yes;
  head `02551f4aba52a9de382d75873a19140ad26cf51c`, one commit "Initialise the holy city coordinates of pantheons",
  author Daniel, 2026-12-07 02:12:47 +0100, `CvReligionClasses.cpp` +2: `m_iHolyCityX(-1)`,
  `m_iHolyCityY(-1)` in the initialiser list of `CvReligion(ReligionTypes, PlayerTypes, CvCity*, bool)`, which
  `FoundPantheon` calls with a NULL city, so a pantheon kept uninitialised coordinates that are saved). **Already on both
  pins, nothing to take** [C, `inspect13804.sh`, `inspect13804.log`]: the project's own commit `4df58e43b` ("Initialise
  a pantheon's holy-city coordinates", 2026-11-17) added the same two lines in the same place on the pin line; the PR
  merges onto either pin to a tree equal to the pin's own (x64 tree `9b04689c0`, i0 `89638df2e`), so a pick would be an
  empty commit. Upstream master still lacks them. When upstream merges #13804, the next pin change takes it without a
  conflict. Re-checked on the x64 pin `b2690b0e1` and every pending take branch by ticket 5345 (section 15, 2026-12-07):
  still already in.

### 13.2 The fork branches [C, `pick.sh`, `pick.log`]

Picked in memory (5214's method, 11.2): author, author date and message kept, committer the handle
(`C:/c5-64bit-work/keep/fork-author.txt`), no cherry-pick line; every pick's `patch-id --stable` equals upstream's
(#13798 `d5a352275ed6`, #13799 `507211ceda09`, #13801 `2669d931a5d4`); no conflict. Upstream order kept.

| fork branch | head | base | picks |
|---|---|---|---|
| `take/upstream-13798-13801-x64` | `5d0bcbbce454e915c65e7ed205ac7eac86404b86` (Release-5.5-83-g5d0bcbbce4) | the x64 pin `bc9f5dde3` | #13798 `6167dcd9d`, #13801 `5d0bcbbce` |
| `take/upstream-13798-13801-i0` | `dbd86bffeab628b8ea1c7e7c67a68f5c610cefb4` (Release-5.5-59-gdbd86bffea) | the i0 pin `536ab00f1` | #13798 `a2475b665`, #13799 `83e7c785e`, #13801 `dbd86bffe` |

Each branch is its pin plus the picks, so the next pin batch takes it by fast-forward or a pick of the range. The x64
branch merges cleanly (`git merge-tree`) with 5277's two packages `perf/speed-trade-55` `1ae1b885f` and `perf/speed-p4-55`
`ab766767e`. Each PR alone onto each pin and onto each package (`inspect.log`): #13798 and #13801 clean everywhere,
#13799 clean on i0 only, #13800 conflicts everywhere (13.1). Onto 5277's new x64 pin `b2690b0e1`
(`x64-0562-on-0.1b7`, a descendant of `bc9f5dde3`; 2026-12-06 23:3x) both x64 picks apply cleanly in order
(`onto5277.sh`, `onto5277.log`), so the next pin batch can pick the two commits onto it (done 2026-12-07: 13.5 is the
current x64 take).

Both pushed to the fork by URL as new names, 2026-12-06 22:3x EST (`push.sh`, `push.log`: `git ls-remote` shows the two
heads above; no existing branch changed). Every fork commit reads author John Chen, committer the fork handle
identity of `C:/c5-64bit-work/keep/fork-author.txt` (MC #34326, D329; `idcheck.log`).

### 13.3 Compile checks without LTO [L, 2026-12-06 22:31-22:34 EST, workstation, plain GAP #34327-#34354, `compile.sh`]

- x64 `5d0bcbbce`, `build.py --unlocked --config fast --shorten --stubs <copy of 0960's r2 deps-pgo/stubs>`: exit 0, compile
  and link 138 s; narrowing gate 799 unique sites, baseline 808, 0 new; DLL 16,287,232 B, SHA-256
  `9ab6ea2980a1a20217cb3434e7c077cc42c30286713feb6ede41e858a7bf7556`.
- i0 `dbd86bffe`, `server/evidence/0902/build_x86.sh <tree> debug`: exit 0, cpps 28 s, link 1.4 s; DLL 22,162,432 B, SHA-256
  `bd9e4eb607a1bdb7071fa239193034e967541340b129679c0abe632d5ea14145`.

Lines: `compile-summary.txt`, `gap1.log`.

### 13.4 The embarked-sight probes [L, headless, workstation]

Two probes through `probe.sh` (run_server.py `--lua-probe`, Continents Standard fixed seed 1001/2002, Release-5.5 test
database, turns 0 -> 4, about 8 s each; pin and take arms pick the same sites because the probe runs before turn 1):
5119's `probe_5119.lua` (A, B: #13740's leak cases; CA, CB, CJ: controls; leaked plots at three later reads), and
`probe_5286.lua` for #13801: a Warrior with `PROMOTION_EMBARKATION` made at a far sea plot, `Unit:Embark()` there, `SetXY`
sea -> sea to `Wd` beside a flat unseen land plot `Ld` (embarked, range 1), then **D**: `SetXY` to `Ld` (the water-to-land
flip), or **CD**: `SetXY` to another sea plot `Wd2` (no flip). Counted at once: flat plots (no hills, no mountain) within 5
of the land plot, 3 or more from it, that the team has revealed, after minus before the last move. CD is not a zero
control: its last move ends at `Wd2`, whose own ring 1 reaches plots 3 from the land plot; it is read as "equal on both
arms".

| Run | DLL | 5119: A, B, CA, CB, CJ (each read) | #13801: D | CD | Case errors |
|---|---|---|---|---|---|
| pin, 2026-12-06 22:34 | 0960's release-pgo `34333393...` (pin `bc9f5dde3`) | 0, 0, 0, 0, 0 (reads 1-3) | **5** (`7,3 8,3 9,3 7,4 6,5`: all 3 from `Ld` 9,6 and 2 from `Wd` 8,5) | 2 | 0 |
| take, 2026-12-06 22:46 | the x64 take's fast DLL `9ab6ea29...` (13.3) in a copy of the same layout | 0, 0, 0, 0, 0 (reads 1-3) | **0** | 2 (the same three plots as the pin's) | 0 |

The fast configuration is the functional one (D107; same source, no LTO or PGO); the same server.exe `ee255619` in both.
**#13740's leak stays fixed with #13801** (A and B 0 on the take as on the pin), and #13801's case reproduces on the pin
and is gone on the take: on the pin the land range-2 sight #13740 puts on the old water plot for a moment reveals five
plots of ring 2 of `Wd` that the unit cannot see from `Ld`; on the take none. Files: `probe5119-pin.txt`,
`probe5286-pin.txt`, `probe5119-takefast.txt`, `probe5286-takefast.txt`, `gap2.log`.

### 13.5 The x64 take on 5277's pin `b2690b0e1` [C, `repick.sh`, `repick.log`, `push2.sh`, `push2.log`; 2026-12-07 07:2x EST, impl-5286a]

Ticket 5277 (merged on main 2026-12-07, `01740d305`) moved the x64 pin from `bc9f5dde3` to `b2690b0e1` (bc9f5dde3 +
`perf/speed-trade-55` + `perf/speed-p4-55`, profile `vp64-b2690b0e1`); the i0 pin stayed `536ab00f1`, so
`take/upstream-13798-13801-i0` (`dbd86bffe`) is the i0 take as pushed. The five PR heads, fetched again read only at
07:2x, were unchanged (13 table). The same two upstream commits were picked onto `b2690b0e1` by 13.2's method (author,
author date, message kept; committer the handle; no cherry-pick line; patch ids equal upstream's, #13798 `d5a352275ed6`,
#13801 `2669d931a5d4`); no conflict, and the changed lines equal the first x64 take's line for line:

| fork branch | head | base | picks |
|---|---|---|---|
| `take/upstream-13798-13801-x64-b2690b0e1` | `d039a002524cfb919e8b5b662a8b0accdb869dfc` (Release-5.5-85-gd039a00252) | the x64 pin `b2690b0e1` | #13798 `71d344e7b`, #13801 `d039a0025` |

Pushed by URL as a new name (no existing branch changed). **This branch, not `take/upstream-13798-13801-x64`
(`5d0bcbbce`, on the old pin), is the x64 take for the next pin batch**; the old one stays as the record of 13.2-13.4.

### 13.6 Release builds (LTO) [L, 2026-12-07 08:02-08:11 EST, workstation, desk 0136 LTO #34839-#34851, `build.sh`, `lto.sh`]

| arm | source | command | time | DLL |
|---|---|---|---|---|
| x64 | `d039a0025` (13.5) | `tools/x64-dll/build.py --unlocked --config release-pgo --shorten`, deps/dll.lock's profile `vp64-b2690b0e1` (sha256 `163e9654...`), 5277's stubs `C:/c5-64bit-work/keep/pins-5.5/deps-x64-release/stubs`, 12 marker defines as 5277's | 5 min 23 s, exit 0 | 19,413,504 B, SHA-256 `ebfc6a8190dce66f635b55f042bb89052b4cde04ead00527ffad84ccbf81d6df` |
| x86 | `dbd86bffe` (13.2) | `server/evidence/0902/build_x86.sh <tree> release` in the link place (`x86_rel_linkplace.py`) | 3 min 50 s (link 186 s), exit 0 | 13,485,568 B, SHA-256 `a361482747dbec632e85b46ac2bb4f3d27358bce44469c37a325528d176a808e` |

- PGO: 5 of 47492 profile functions unmatched (hash mismatch 2, missing 3; 0.011 %, threshold 1 %); [I] these are functions the two
  PRs change (the diagnostics do not name them). build.py prints its standing "retrain before each release" warning because the source is not the profile's
  pin; for the pin batch that takes this branch the profile is retrained anyway (D338).
- Narrowing gate (release): 797 unique sites, baseline 808, 0 new.
- Layouts on C: (copies of 0960's `F:/c5-64bit-work/0960/r2/srv-pgo/bin`, server.exe `ee255619`, the one 5277's D24 ran
  with): `C:/c5-64bit-work/5286/layout-pin/bin` with 5277's pin release-pgo DLL `B040F6B4` (`F:/c5-64bit-work/5277/pgo/rel`),
  `layout-take/bin` with `ebfc6a81`. `layouts-sha256.txt`, `x86-sha256.txt`, `build-x64.log`, `build-x86.log` in
  `C:/c5-64bit-work/5286`.

### 13.7 The embarked-sight probes on the new pin [L, 2026-12-07 08:12 EST, headless, workstation, plain GAP #34852, `gap3.sh`]

13.4's two probes again, because the pin moved, now with release-pgo DLLs in both arms (same server.exe `ee255619`, same
spec, seeds and turns):

| Run | DLL | 5119: A, B, CA, CB, CJ (each read) | #13801: D | CD | Case errors |
|---|---|---|---|---|---|
| pin `b2690b0e1` | 5277's release-pgo `B040F6B4...` | 0, 0, 0, 0, 0 (reads 1-3) | **5** (`7,3 8,3 9,3 7,4 6,5`, as on `bc9f5dde3`) | 2 | 0 |
| take `d039a0025` | release-pgo `ebfc6a81...` (13.6) | 0, 0, 0, 0, 0 (reads 1-3) | **0** | 2 (the same three plots) | 0 |

13.4's result holds on the new pin: #13740's leak stays fixed with #13801, and #13801's reveal case is gone on the take.
Files: `probe5119-pin-b2690.txt`, `probe5286-pin-b2690.txt`, `probe5119-take-b2690.txt`, `probe5286-take-b2690.txt`
(copied into `server/evidence/5286/`), `gap3-first.log`.

### 13.8 Game identity (D24) of the take [L, 2026-12-07 08:13-08:22 EST, workstation, plain GAP #34852, `d24.sh`, `gap3.sh`]

`run_d10.py --games tiny,standard --allow-subset --jobs 4`, x86 = the i0 take's release DLL `a3614827` (13.6), x64 =
`layout-take/bin` (release-pgo `ebfc6a81`, server.exe `ee255619`), `C5_RELEASE=Release-5.5`: **PASS**, tiny pass / pass /
pass (193 s), standard pass / pass / pass (454 s), wall 455 s (`d24-report.txt`). The first attempt (08:12:57) ran without
`C5_RELEASE` and failed in 15 s with every game stopped in the cache phase on the 5.4.8 database (`gap3-first.log`; runbook
trap line added; not a DLL fault).

Against the pins' own D24 games (`d24.sh cmp`, `tools/d10/statscmp.py` per game and arm, `d24-cmp.log`): the reference is
0960's run of 2026-12-05 (`F:/c5-64bit-work/0960/r2/d24-v1`: x64 release-pgo `34333393` of `bc9f5dde3`, x86 `24bd72df` of
`536ab00f1`); 5277's own D24 of `b2690b0e1` ran on the laptop and its statistics are not on the workstation, and 5277
showed `b2690b0e1` IDENTICAL to `bc9f5dde3` in its identity games (its ticket log, 2026-12-06 18:17).

| game | arm | rows compared | result |
|---|---|---|---|
| tiny (0 -> 100) | x64 direct | 32901 in 16 tables | IDENTICAL |
| tiny | x86 direct | 32901 | IDENTICAL |
| standard (0 -> 200) | x64 direct | 364228 | IDENTICAL |
| standard | x86 direct | 364228 | IDENTICAL |

So no unexpected difference: in these four games neither #13798 (a first ideology through an AI vassal or team-follower
exit, or a human choice, by a player with a `PolicyGEorGM` trait; or a Lua listener of `PlayerAdoptPolicyBranch` that
changes state) nor #13801 (a water-land `setXY` whose sight or civilian withdrawal outcome differs) changed any logged game
result [L]; whether those paths were reached at all is not logged [I: tiny and standard AI games of 100 and 200 turns
rarely reach ideologies by vassalage; normal embark moves go through the same `setXY`, so #13801's reordering is reached
but leaves the same counts, as 13.4 and 13.7 show for visibility]. #13799 (i0 only) changes only the crash handler's scan.

### 13.9 Credits, state and what is not verified

- Credits line for the notes: CIVITAS-John (#13798, #13799, #13801). #13804 (schnetziomi5) is on both pins already as the
  project's `4df58e43b`; #13800 waits for a pin that takes #13791 (with #13817, section 16).
- For the next pin batch (after 5277; not a hotfix): x64 `take/upstream-13798-13801-x64-b2690b0e1` `d039a0025`, i0
  `take/upstream-13798-13801-i0` `dbd86bffe`. The batch retrains the PGO profile (D338) and runs its own rule A.
- Not verified: a live game with the take (only headless); a case that reaches #13798's new trait reward and hook in a game
  (no probe was written: the change was checked by reading, 13.1, and by D24's identity); #13799 on a real 32-bit crash
  (no crash was provoked); the 32-bit closed database library's handling of an implicit parent key (13.1, #13800); the
  huge game of D24 (subset run, as 0960's and 5277's).

## 14. JohnsterID's #13807 and #13808 and msw1age's speed-ups #13518 and #13519 (ticket 5294)

Ticket 5294 (p6, account A, impl-5294a), 2026-12-07, D358/D359 (trusted authors; flagged by the fork watcher 05:44).
Branch `task-5294-upstream-13807-13518`; evidence `server/evidence/5294/` (scripts and their `.log` files). For the next
pin batch, not a hotfix. Nothing was sent upstream (D344). All four were OPEN upstream (VoxPopuliTeam/Vox-Populi) when
taken, fetched read only into the ticket's own `--shared` clone `C:/c5-64bit-work/5294/fork` as `up/pr<n>` (`fetch.sh`,
`fetch.log`, 2026-12-07 07:2x EST; upstream master then `525c91ea3`). None was on either pin by patch id (`fetch.log`).
(Section 13, ticket 5286, takes CIVITAS-John's #13798-#13801 onto the same pin line on its own branches; the two
tickets change no file in common.)

| PR | head | commits (author, author date) | base | files | what it changes |
|---|---|---|---|---|---|
| #13807 | `b03b5f7fb8f1d67d759365be3b565d740fc700cd` | `7ae043d61` "Rebuild the tactical zones only on the game core thread", `7fe6b9a0b` "Give the UI its own longest trade routes", `b03b5f7fb` "Store the unit upkeep only on the game core thread" (JohnsterID, 2026-12-07 11:02, 11:17, 14:20 +1100) | master `525c91ea3` | CvTacticalAnalysisMap.cpp, CvTradeClasses.cpp/.h, CvTreasury.cpp (+19 -7) | three values UI calls wrote and the AI then used are written only on the game core thread |
| #13808 | `34fa1c3a30801e864ba4fd0d46dd2fb4a0f30098` | one: "Pick the same artifact on every machine" (JohnsterID, 2026-12-07 13:26 +1100) | master `525c91ea3` | CvCity.cpp, CvCultureClasses.cpp/.h (+14 -6) | a dig's artifact is picked from the map seed, the plot and an extra seed instead of SQLite `Random()` |
| #13518 | `f5f6c24f82e1f3b92100fb64373822c8d78f4397` | one: "Memoize the build route callbacks per route search" (msw1age, 2026-10-30 13:57 -0400) | master `ac3b46ec2` | CvAStar.cpp/.h, CvCityConnections.cpp (+166 -18) | a per-search memo of `BuildRouteCost` and of `BuildRouteValid`'s plot terms |
| #13519 | `ed15865723b38c1ef7ef464085b36c1b7070e4bf` | one: "Build the tactical dominance zones and their strengths with less work" (msw1age, 2026-10-30 14:23 -0400) | master `ac3b46ec2` | CvTacticalAnalysisMap.cpp (+218 -55) | `CalculateMilitaryStrengths`, `CreateDominanceZones`, `EstablishZoneNeighborhood` with less work, same results |

JohnsterID re-tested #13518 and #13519 on master `525c91ea3` (huge map, 21 AI, 41 city-states) as equivalent and #13519
as "measurably faster" (the fork watcher's report, D358): their numbers and the authors' are theirs, not measured here,
and no speed-up is claimed by this ticket (acceptance (4); `docs/briefs/PERFORMANCE.md`).

### 14.1 The four, read line by line [C: `git show up/pr<n>`; both pins' sources, 2026-12-07]

- **#13807, commit 1 (zones).** `CvTacticalAnalysisMap::RefreshIfOutdated` returns early also when
  `!gDLL->IsGameCoreThread()`: off the core thread the last zones are read and nothing is rebuilt. Path from the UI on
  the pins [C]: `City:GetPressurePerTurn` (the religion tooltip) -> `CvCityReligions::GetPressurePerTurn` ->
  `CvGameReligions::IsCityConnectedToCity` (`CvReligionClasses.cpp` 4699, 550) -> `CvGameTrade::HavePotentialTradePath`
  (`CvTradeClasses.cpp` 258) -> `UpdateTradePathCache` -> `AddTradePathToCache` -> `IsInEnemyDominatedZone` (199) ->
  `GetZoneByPlot` -> `RefreshIfOutdated`. The UI has its own trade-path cache (`m_lastTradePathUpdateUi`, kept by 5320's
  trade package too, `../08-performance/speedup-trade.md`), but not its own zones: a UI read after an `Invalidate()`
  rebuilt the player's zones from the state of that moment, and the AI then used them.
- **#13807, commit 2 (longest route).** `CvGameTrade::Get/SetLongestPotentialTradeRoute` use `m_aiLongestPotentialTradeRoute`
  on the core thread and a new `m_aiLongestPotentialTradeRouteUi` elsewhere. The setter `insert`s, so the first value
  written for a city and domain is kept for the session (not saved); before, the UI's `UpdateTradePathCache` ->
  `UpdateFurthestPossibleTradeRoute` (`CvTradeClasses.cpp` 558-559, and 5311 in 5320's TR7 fast path, which calls the same
  setter) could write it first, and `GetTradeConnectionDistanceValueModifierTimes100` (3453: a route's distance penalty)
  read it on the core thread. On x64 the setter is reached from TR7's fast path and the original alike, so the package
  needs no change.
- **#13807, commit 3 (unit upkeep): not taken.** It stores `m_iExpensePerTurnUnitMaintenance` in
  `CalculateTotalCosts` only on the core thread. Both pins already carry the project's own fix of the same dependence,
  `5b2131eff` (bug 0116, 2026-11-13): `GetExpensePerTurnUnitMaintenance` computes `CalculateUnitCost()` on each read and
  the saved member is set once per turn in `DoGold`, so `CalculateTotalCosts` stores nothing. The commit conflicts on
  both pins for that reason (`pick-dry.log`); nothing of it is missing. When upstream merges #13807 a later pin change
  keeps the project's form (it is a superset: no reader depends on a stored value at all).
- **#13808.** `CultureHelpers::GetArtifact(CvPlot*, int iExtraSeed = 0)`: the query lists every candidate `order by gw.ID`
  (was `order by Random() limit 1`) and picks `vCandidates[seed % size]` with `CvSeeder::fromRaw(mapRandomSeed()).mix(
  plot->GetPseudoRandomSeed()).mix(iExtraSeed)`; `CvCity::processBuilding` passes the free-artifact number `iI`, so a
  building with several free artifacts can still get different ones. Callers on the pins [C]: the dig
  (`CvPlayerCulture::DoArchaeologyChoice`, `CvCultureClasses.cpp` 2866), a building with free artifacts (`CvCity.cpp`
  13904), the dig-site placement (`CvGame.cpp` 13429: only for plots whose record is a writing, which returns `m_eWork`
  before the query, so it never reaches the random pick) and Lua `Game.GetArtifactName` (`CvLuaGame.cpp` 3571, the dig
  window). SQLite seeds `random()` from the operating system, so on the pins each call can give another artifact, the
  window can name another one than the player gets, and two machines differ. This was found before in the civ5-headless
  project (`../sources/civ5-headless/history/host-ledger.md`: "no run reproduced past the first dig", fixed there in
  `6d42ad0c5`, never on the VP64 pins). With #13808 a dig's artifact changes from a random one to a fixed one: the only
  game-result difference the take may show, and only in a game that completes a dig or builds a building with free
  artifacts (`GetNumFreeArtifacts() > 0`).
- **#13518, against its text.** (a) `CvRouteSearchMemo` keeps per plot index: the cost, the plot terms of the validity
  (0 invalid, 1 valid, 2 valid exactly if the parent is safe) and `IsPlotSafeForRoute(plot, true)`, each with the stamp
  of the search that computed it; 18 bytes per plot as the text says (three `unsigned int` stamps, an `int`, two bytes).
  (b) `CvRouteSearchMemoScope` in `FindPathWithCurrentConfiguration` gives a `PT_BUILD_ROUTE` or `PT_BUILD_ROUTE_MIXED`
  search a new stamp at its start; at its end the stamp goes back to 0, or, if another search was open (a nested route
  search), to a NEW stamp, so the resumed outer search recomputes instead of reading the inner one's entries (the inner
  search's user data differ). (c) `InvalidateRouteSearchMemo` in `CvCityConnections::Update` gives an open search a new
  stamp; `Update` is reachable from inside a `PT_BUILD_ROUTE_MIXED` search through `CityConnectionGetExtraChildren` ->
  `GetDirectConnectionsFromCity` (lazy when dirty; `CvAStar.cpp` 2237 on the x64 pin). (d) Every memo write is kept only
  if the stamp did not change while the value was computed ("keep the value only if the memo was not invalidated while
  computing it"). (e) `BuildRouteValid`'s split keeps the original order: `parent == NULL || ePlayer == NO_PLAYER` first
  (not memoized), then the plot's own tests in the original order, and the parent's `IsPlotSafeForRoute` only when the
  plot term is 2, which is exactly where the original read it (`!bIsManual && !safe(new plot)`). (f) Stamp wrap at 2^32
  clears all stamps. Order-dependent behaviour: none found. The callbacks are still called once per edge in the same
  order and the A* tie order is untouched; only the work inside a call is skipped when an entry with the current stamp
  exists. Inputs of `BuildRouteCost` within one search [C, x64 pin 2821-2911]: the plot's city, route, build progress,
  pillage state, `IsRoutePlanned` (the builder AI's plans, changed between searches in `UpdateRoutePlots`, not inside
  one), `GetSameRouteBenefitFromTrait`, `IsPlotSafeForRoute`, `IsAdjacentOwnedByTeamOtherThan` and the village bonus;
  none is written by a route search or its callbacks except through `CvCityConnections::Update`, which (c) covers.
  Threads [C]: `gRouteSearchMemo` is one static. Every route search runs on the core thread: `CvBuilderTaskingAI`'s
  route planning (`Update` from `CvHomelandAI`, `CvBuilderTaskingAI.cpp` 871-1114), `IsTestCityStrategy_PocketCity`
  (`CvCityStrategyAI.cpp` 2752) and the route-to mission (`CvUnit.cpp` 31040); no Lua binding starts one. A UI call can
  reach `CvCityConnections::Update` (Lua `Player:IsPlotConnectedToPlot` runs a city-connection search on the same step
  finder) and so write the stamp, which can only make the core search recompute; it never writes an entry. The step
  finder itself (`GC.GetStepFinder()`, one object for both threads, `CvGlobals.cpp` 3697) has the same exposure on the
  pins already, and its searches take the game-core lock for that reason ("make sure we don't call this from dll and lua
  at the same time", `CvPathFinder::GetPlotsInReach`, `CvAStar.cpp` 3506), so #13518 adds none. No Lua hook is raised inside a route search's callbacks [I: none of the functions
  above raises one; not traced]. The `#if`-free code compiles the same on x86 and x64 (no pointer-size arithmetic beyond
  `size_t` indices).
- **#13519.** Read against its text [C]: (1) `CalculateMilitaryStrengths` walks the units once and visits only candidate
  zones (zone cities within `iMaxDistance`, by map row when the map does not wrap in y and either does not wrap in x or
  `floor(W/2) > iMaxDistance`, else all zone cities; plus every zone carrying the unit's plot's zone ID, found in a sorted
  (ID, index) list); each (unit, zone) pair is visited once (a per-zone last-visitor serial) and runs the original's
  zone-type test, distance test, modifiers and `Add*` calls; `GetMaxAttackStrength`, `GetMaxRangedCombatStrength`,
  `isEmbarked`, the range bonus and the citadel test are taken once per unit at its first accepted zone. Every field
  written is an `int` sum (`AddEnemy*`, `AddFriendly*`, `AddNeutral*`, the unit counts: x64 pin and i0 branch, read
  through the function's end), so the unit-major order gives the same bits. (2) `CreateDominanceZones`' ordered
  `std::set<CvPlot*, PrSortByPlotIndex>` becomes a flag per plot index with a count and a moving lowest index: the flood
  takes plots in the same order. (3) `EstablishZoneNeighborhood` resolves each plot's zone once. **On the x64 pin all
  three functions are bypassed:** 5323's P4 package (`VP64_SPEED_P4`, on in every x64 product build since 5277 by the
  marker define) calls `VP64P4::Strengths`/`CreateZones`/`Neighborhood` at the top of each and returns, so #13519's code
  runs on x64 only in a `VP64_SPEED_P4_VERIFY` build (as P4's reference) and in a marker-off build. On the i0 line (no P4)
  #13519 is live.

### 14.2 The EXE/server split: which of #13807's reads VP64 issues, and whether VP64 had the dependence [C unless marked]

In VP64 the UI's Lua runs in the EXE and its DLL calls cross the proxy on the `ui` channel; the server serves them on that
channel's own service thread and answers `IsGameCoreThread` true only inside the dispatch of `ICvGame1::Update`
(`proxy-design.md` 11.2, `server-host.md` 12, `ipc/PROTOCOL.md` 2.2). So every UI call is a non-core call to the DLL,
as on the stock EXE, and #13807's guards act in VP64 exactly as upstream intends.

| Value (#13807) | Does VP64's EXE/proxy issue the UI read? | Same order dependence in VP64 before the take? |
|---|---|---|
| Stored vassal unit upkeep (commit 3) | Yes: `Player.CalculateGoldRate` 1,113, `CalculateGoldRateTimes100` 331, `CalculateUnitCost` 2 calls on the `ui` channel in 2800's live run H-off [L, 2026-11-11, VP 5.4.8, `server/evidence/2800/live/H-off/proxy-lua-calls.tsv`] | **No**: both pins carry the 0116 fix (14.1); a UI read computes and stores nothing |
| Tactical zones rebuilt by a UI trade-path check (commit 1) | The chain is reachable from `City.GetPressurePerTurn` [C, 14.1]; no captured VP64 run lists that function [I: the banner's religion tooltip is upstream's description] | **Yes** [C]: the pins rebuild on any thread; the server's `ui` service thread is not the core role |
| A city's longest potential trade route (commit 2) | Yes: `Player.GetTradeConnectionDistanceValueModifierTimes100` 10 calls (reads it) and `GetTradeRoutes` 11 on the `ui` channel in the same run [L]; the UI's trade-path cache refresh writes it [C] | **Yes** [C]: one shared map before the take; whichever thread wrote first kept its value |

Headless games (D24, smokes) make no UI calls. The x64 server answers false also outside `Update` (a load, a new game);
the 32-bit headless host answers true always (`upstream-13522-address-space.md` 6.11.4). A zone rebuild or a longest-route
write outside `Update` would therefore go to the core caches on x86 and not on x64 with the take; 14.7's D24 part 2 (x86
direct = x64 direct) is the check that no such call changes a headless game.

### 14.3 The fork branches [C, `pick.sh`, `pick.log`, `pick-dry.log`, `fix_lines.py`, `fix_lines.log`, `linecheck.sh`, `linecheck.log`]

Picked in memory (5214's method, 11.2; `pick.sh` takes each PR's commits oldest first): author, author date and message
kept, committer the handle (`C:/c5-64bit-work/keep/fork-author.txt`, D329), no cherry-pick line, PR order #13807, #13808,
#13518, #13519; #13807's `b03b5f7fb` skipped on both lines (14.1). Patch ids equal upstream's for `7ae043d61`
(`987e19f5a699`), `7fe6b9a0b` (`44396da0fe44`), #13808 (`016b2b9c5a1b`) and #13519 (`79c897924520`); **#13518's differs**
(`a023cd94dc63` against `038b9bb7e320`) in one context line only (`git range-diff`): the pins carry the A10 generation
wrap (`a10-pathfinder-generation-wrap.md`) on the line after #13518's scope line in `FindPathWithCurrentConfiguration`.
No conflict on either line apart from the skipped commit (acceptance (2)). For the MC's pin batch: each branch merges
cleanly (`git merge-tree`, 2026-12-07 09:3x) with 5286's branch of the same line (`take/upstream-13798-13801-x64-b2690b0e1`,
`take/upstream-13798-13801-i0`, section 13).

| fork branch | head | base | commits |
|---|---|---|---|
| `take/upstream-13807-13808-13518-13519-x64` | `fa2c42aa109c42d104a553152904b3fecd207df9` (Release-5.5-89-gfa2c42aa10) | x64 pin `b2690b0e1` (5277) | `29096635a` (#13807 zones), `18267cba6` (#13807 longest route), `5b028a532` (#13808), `77260d69b` (#13518), `bd21d15cd` (#13519), `fa2c42aa1` (#line renumbering) |
| `take/upstream-13807-13808-13518-13519-i0` | `cb0831d9f63903335f6de0d44ecc9ecf081afc67` (Release-5.5-61-gcb0831d9f6) | i0 pin `536ab00f1` | `a09e92097`, `f38de4f1d`, `7a95796c5`, `b0c852f0a`, `cb0831d9f` (same order) |

**The `#line` commit (x64 only).** The x64 pin's speed packages (SMALLHEAP, TRADE, P4) put `#line N` after their blocks,
naming line N of the file without them (0960's rule, runbook). #13807, #13518 and #13519 add lines above such blocks in
`CvAStar.cpp` (12 directives), `CvTacticalAnalysisMap.cpp` (5) and `CvTradeClasses.cpp` (6). `fix_lines.py` maps each
pin value through the picks' own diff of the no-package tree (`76ffde2e3`, the last x64 commit before the `#line`
packages, plus the same picks in memory) and writes the new number; one commit, author and committer the handle, numbers
only (23 lines). `server/evidence/0960/linecheck.py` against that tree: **31 directives, 0 BAD** on the five touched
files (before the fix 21 BAD; on the pin itself 0 BAD in these files; the one BAD in `VP64SpeedVerify.h` is the kit's
own nested `#line` and the same on the pin). Without the fix only `__LINE__` (assert and log lines) would be wrong; no
game result depends on it.

### 14.4 #13518 and epic 0562's P5/P6, and the other open 0562 branches [C, `p5p6.sh`, `p5p6.log`, 2026-12-07]

Neither P5 (`perf/speed-p5-55` `d627ef1f6`, ticket 5322) nor P6 (`perf/speed-p6` `8c7dbbf06`, ticket 5325) is on a pin;
this take is on the pin line first, so they rebase over it. Each package's own commits replayed in memory onto the pin
and onto the take: P5 and P5+P6 apply cleanly onto the pin `b2690b0e1`; onto the take P5's first commit `419e47026`
conflicts in **one hunk only**, the `#line 4518` at the end of `CvAStar.cpp` (the take renumbered it to `#line 4663`;
P5 adds its PF9/PF14 block after it and ends it with its own `#line 4518`). Resolution for lead-0562: keep P5's block and
write `#line 4663` in both places (then the 0960 line check). P3 (`perf/speed-p3-55`) and P7 (`perf/speed-p7-55`) replay
cleanly onto the take. Behaviour: P5's PF9 (`VP64P5BuildRouteCost`) keeps `BuildRouteCost` per plot per finder
generation, the same memo #13518 makes; with both, PF9 caches an already memoized value (exact, redundant). PF9 is also
safe in #13518's invalidation case: `CvCityConnections::Update` runs `GetPlotsInReach` on the same step finder
(`CvCityConnections.cpp` UpdateRouteInfo), which bumps the generation id PF9 keys on. P5's PF12 (repeated extra children
in route and city-connection searches) skips some callback calls #13518 would answer from its memo; both exact. Whether
PF9 is still worth keeping over #13518 is lead-0562's call (a measured question, not taken here).

Both branches pushed to the fork by URL as new names, 2026-12-07 08:18 EST, on the MC's word #34828 (`push.sh`,
`push.log`: `git ls-remote` shows the two heads above, `master` unchanged at `dfacd7723`); each PR head checked
unchanged just before (`git ls-remote` of `refs/pull/<n>/head`, 08:17).

### 14.5 Compile checks without LTO [L, 2026-12-07 08:13-08:15 EST, workstation, plain GAP #34854-#34857, `gap.sh`, `compile.sh`]

- x64 `fa2c42aa1`, `build.py --unlocked --config fast --shorten --stubs <copy of 0960's r2 deps-pgo/stubs>` (the pin's
  marker defines on, as shipped): exit 0, 91 s; narrowing gate 797 unique sites, baseline 808, **0 new**; 0 unresolved;
  repeatability OK; DLL 16,326,144 B, SHA-256 `cc51579fddcdbb7100ebea6d1d5206d2d61eaa7c2d4bf5d8970fa235002adad0`.
- i0 `cb0831d9f`, `server/evidence/0902/build_x86.sh <tree> debug`: exit 0, cpps 29 s, link 1.3 s; DLL 22,188,544 B,
  SHA-256 `78bff700fe4a01f2c1d259230aa932b43ca079add850435b8495177d1c2cd4f5`.

### 14.6 The #13808 probe: failing first on the pin, fixed on the take [L, headless, 2026-12-07 08:15-08:17 EST]

`probe_5294.lua` through `probe.sh` (`run_server.py --lua-probe`, Continents Standard fixed seed, Release-5.5 test
database, 1 turn, 8 s a run) sets an archaeological record on six land plots and asks `Game.GetArtifactName` (which calls
`GetArtifact`, as the dig window does) 12 times per plot. **First form (ancient-ruin records): inconclusive**, one name
per plot on the pin too (`probe-lines-form1.txt`). The reason is the database [C, `artifact_candidates.py`,
`artifact_candidates.log`]: VP 5.5 has exactly ONE great work per era for the ancient-ruin, barbarian-camp,
ranged-battle and razed-city classes, so the random pick has one candidate there; only `ARTIFACT_BATTLE_MELEE` (2 per
era) and `ARTIFACT_SARCOPHAGUS` (17, no era; the class `CvCity::processBuilding` uses for a building's free artifacts
under a wonder-production trait) have more. **Second form** (sarcophagus and melee records alternating; `probes.sh`,
`probe-lines.txt`):

| Arm | DLL | sarcophagus plots (distinct great works in 12 calls) | melee plots | same on a second run |
|---|---|---|---|---|
| pin | 0960's release-pgo `34333393...` (x64 `bc9f5dde3`, the same `GetArtifact` as `b2690b0e1`) | **10, 9, 10** | **2, 2, 2** | n/a (random) |
| take | the x64 take's fast DLL `cc51579f...` (14.5) in a copy of the same layout | 1, 1, 1 | 1, 1, 1 | **yes** (`take2`: the same six names) |

So on the pins a melee battle site or a sarcophagus record gives a random artifact on each call: the dig window's name
and the received work can differ, and two machines differ. With #13808 the pick is fixed by seed and plot. In play this
matters for melee battle sites and for free artifacts under a wonder-production trait; the other classes had one
candidate already. #13807 has no headless probe: headless games make no UI-thread call, and a Lua probe cannot take the
UI role, so it rests on the reading (14.1, 14.2) [C], not run.

### 14.7 Release builds and the D24 identity check

**Builds** [L, 2026-12-07 09:05-09:14 EST, workstation, alone on the MC's GO (desk order #34861 (a); LTO START/END
#34890/#34896), `build.sh`]:

- x64 release-pgo of `fa2c42aa1` with deps/dll.lock's locked profile `vp64-b2690b0e1` (sha256 `163e9654...`):
  lld-link rc 0 in 272 s (peak private 11.0 GB), 0 unresolved, narrowing 797 / 0 new, repeatability OK, PGO **17 of
  47,492 functions unmatched** (0.036 %, under the 1 % rule; hash mismatch 7, missing 10: the functions the picks change;
  the retrain warning only because the profile is the pin's); DLL **`73212c871def6e17cc7a1225230d9b81a6a3a74c7a74f1fa629858558c208f12`**
  (19,433,472 B), out `C:/c5-64bit-work/5294/dll-pgo`, in `layout-take/bin` (a copy of 0960's `r2/srv-pgo/bin`, server.exe
  `ee255619...`). The release take retrains the profile on the batch's head (D338), as every pin change does.
- x86 release of `cb0831d9f` in the link place: cpps 37 s, link 177 s; DLL
  **`8bc735280a0b4258b03dd26789c07d0566954eb0ea0bf14cb2d6e95ab314cf67`**, in `C:/c5-64bit-work/5294/x86-take`.

**D24** [L, 2026-12-07 09:16-09:24 EST, workstation, plain GAP #34897-#34904, `d24.sh`, `d24-report.txt`,
`d24-cmp.log`]: `tools/d10/run_d10.py --games tiny,standard --allow-subset --jobs 4` with `C5_RELEASE=Release-5.5`,
x86 = the i0 take's release `8bc73528...`, x64 = `layout-take/bin` with the release-pgo `73212c87...`: **PASS**, tiny and
standard pass/pass/pass (writer identity, x86 direct = x64 direct: tiny 32,901 rows, standard 364,228 rows in 16 tables,
cross-load), 479 s. Then `tools/d10/statscmp.py` of each direct game and arm against 0960's D24 run of the pins
(`F:/c5-64bit-work/0960/r2/d24-v1`, 2026-12-05: x86 `536ab00f1`, x64 `bc9f5dde3`): **tiny x64, tiny x86, standard x64,
standard x86: IDENTICAL**, every row. So in these two games (tiny 0-100, standard 0-200) the take changes no result on
either line [L]: the speed-ups #13518 (both lines) and #13519 (i0; bypassed by P4 on x64) are IDENTICAL as required,
#13807's thread rule changes nothing headless (no UI calls; the x86 host's "always core" and the x64 server's "only in
`Update`" give the same rows, so no zone rebuild or longest-route write outside `Update` matters here), and #13808 moved
no row (no multi-candidate artifact was picked in these games). The x64 comparison also spans 5277's TRADE and P4 packages
(between `bc9f5dde3` and `b2690b0e1`), identical as 5277 found. No bisection was needed. A first run at 09:15 stopped in
13 s at the database phase on both arms because `d24.sh` (5286's template) did not set `C5_RELEASE=Release-5.5`, so
run_d10 took the descriptor's current release's database and a VP 5.5 table was missing (`CvAssert.log`: the
`UnitPromotions_TerrainHeal` query); 0960's `d24.sh` sets it.

### 14.8 Credits and upstream tracking

For the patch notes of the release that carries the next pin batch (the "Thanks" line, D346): JohnsterID (#13807,
#13808), msw1age (#13518, #13519). Fixes-list text: "AI zones and trade-route distances no longer depend on what the
interface looked at (upstream #13807, JohnsterID)." and "A dig's artifact is the same on every machine and the same as
the dig window names (upstream #13808, JohnsterID)." The two speed-ups get no player-facing line (no speed-up is claimed
here). All four are named as open pull requests until upstream merges them; if one merges in another form, master's form
replaces the pick at the next pin change, and #13807's third commit stays replaced by the project's 0116 form.

### 14.9 Not verified

- #13807 in a live game: no run on the product path (EXE + proxy + server); that the zone and longest-route reads cross
  on the `ui` channel and are non-core there rests on the proxy design and the 2800 call counts (14.2) [C/L], and that
  the religion tooltip reaches the zone rebuild in VP64's UI is [I] (no captured run lists `City.GetPressurePerTurn`).
  No case of a UI-built zone changing an AI choice was reproduced.
- #13808 in play: the probe calls `GetArtifact` through Lua (14.6); a real dig (`DoArchaeologyChoice`) and a building's
  free artifacts were not run. Whether an AI or human dig in a longer game picks another work than on the pin is
  expected (melee and sarcophagus records) but not observed: the D24 games picked none.
- #13518 and #13519: equivalence rests on the reading (14.1) and on D24's two games (14.7); huge maps, the G/L/S
  identity windows of the speed packages and a war-heavy window were not run. No timing was measured (acceptance (4)).
- #13519 on x64 is live only in a `VP64_SPEED_P4_VERIFY` build (as P4's reference); that build was not made.
- The 32-bit DLL ran only in D24 (x86 direct, continuations); no x86 probe.

## 15. #13804 re-checked on the current pins: already in, nothing to take (ticket 5345, 2026-12-07)

Ticket 5345 (p6, account B, impl-5345), D387 (schnetziomi5 joined the trusted list; a fix from the list is taken once
confirmed beneficial). Branch `task-5345-upstream-13804-pantheon-holy-city`. Evidence `server/evidence/5345/`
(`check13804.sh` / `.log`, `reach13804.sh` / `.log`; own `--shared` clone `C:/c5-64bit-work/5345/fork`, fork identity
set, nothing committed or pushed in it). Nothing was sent upstream (D344). Section 13's #13804 bullet (5286) was
checked on the x64 pin `bc9f5dde3`; 5277 has since moved the x64 pin to `b2690b0e1`, hence this re-check.

**Result: #13804 is already on both current pins and on every pending take and package branch; no pick, no fork
branch, no build** [C, 2026-12-07 13:34-13:36 EST, `check13804.log`, `reach13804.log`]:

- #13804's head is unchanged, `02551f4aba52a9de382d75873a19140ad26cf51c` (author Daniel, 2026-12-07 02:12:47 +0100,
  "Initialise the holy city coordinates of pantheons", `CvReligionClasses.cpp` +2: `, m_iHolyCityX(-1)` and
  `, m_iHolyCityY(-1)` in the initialiser list of `CvReligion(ReligionTypes, PlayerTypes, CvCity*, bool)`). Its parent
  is upstream master `525c91ea3` (master's head at the check); master does not contain it (still open).
- Pins from `deps/dll.lock` / `deps/i0.lock` at main `0977c7880`: x64 `b2690b0e1`, i0 `536ab00f1`. Both have the two
  lines at `CvReligionClasses.cpp` 202-203, added on the pin line by the project's own `4df58e43b` (bug 0508,
  2026-11-17; i0-vp55, also in the x64 line's history: `git log -S"m_iHolyCityX(-1)"` from Release-5.5's base
  `b0bce8c2f` finds that one commit on both).
- `git merge-tree --write-tree --merge-base=up/pr13804^ <pin> up/pr13804`: exit 0 on both, and the result tree equals the
  pin's own tree (x64 `d5bf3f6f5`, i0 `89638df2e`): a pick would be an empty commit.
- `4df58e43b` is an ancestor of every pending branch on the fork: `take/upstream-13798-13801-x64-b2690b0e1` `d039a0025`,
  `-i0` `dbd86bffe`, `take/upstream-13807-13808-13518-13519-x64` `fa2c42aa1`, `-i0` `cb0831d9f`, and 0562's
  `perf/speed-{trade,p3,p4,p5,p7}-55`.

**What the PR fixes and where VP64 reaches it** [C, the x64 pin's source, `reach13804.log`]: `FoundPantheon`
(`CvReligionClasses.cpp` 1118) builds the pantheon as `CvReligion(RELIGION_PANTHEON, ePlayer, NULL, true)`; without the
initialisers the two coordinates keep whatever the stack held, then `Serialize` (223-224) writes them into every save and
MP stream, and these read them: `CvReligion::GetHolyCity` (266), `CvGameReligions::GetHolyCityReligion` (1871: a city that
sits at the garbage coordinates reads as the pantheon's holy city), the achievement check (5736), and the `plot(...)`
look-ups in `CvBeliefClasses.cpp` 2145, `CvEconomicAI.cpp` 2274, `CvPlayer.cpp` 43877, `CvVotingClasses.cpp` 5338. The
garbage depends on code layout, so it differs between the x86 and x64 builds and between PGO builds of one source; it
was found that way (`IsReligionOwner` flipping on pantheon rows between two builds of one commit, bug 0508,
`upstream-drafts/0508-pantheon-holy-city.md`; `../08-performance/speedup-p1-pgo.md` section 6).

**Beneficial** (acceptance (3)): already established for the same two lines under bug 0508 [L, 2026-11-17, the draft's
"Fix branches and checks"]: D24 PASS with x86 = x64 on the fixed DLLs (tiny, standard, huge), today's games IDENTICAL to
the pin, and two builds of one source that logged different values now log the same. Every D24 and statscmp run since
(5286, 5294) was on DLLs that carry it. No new run was needed and none was made (no GAP requested).

**Take list for the next pin batch:** nothing to add for #13804. When upstream merges it, the next pin change merges it
onto the project's `4df58e43b` without a conflict (same lines, same place) and the project's commit becomes redundant
with master's.

**Credit** (D346 "Thanks" line): schnetziomi5 (#13804) reported and fixed the same defect upstream independently; VP64
ships the same fix since bug 0508. As VP64 takes no code from #13804, a credits line is the MC's choice; suggested text:
"schnetziomi5 (upstream #13804, the same pantheon fix VP64 already carries)". The 0508 upstream draft
(`upstream-drafts/0508-pantheon-holy-city.md`) need not be sent: #13804 is that pull request.

## 16. JohnsterID's #13817 (foreign key messages name the column): does not apply to either pin (ticket 5370, 2026-12-08)

Update 2026-12-08 08:16 EST (fork watcher): upstream merged #13817 at 13:16 UTC, merge `756a37aba`. Nothing changes here: it still goes in with #13791 and #13800 at the next pin taken from upstream master.

Update 2026-12-08 13:4x EST (lead-5381): that pin is beta 8's (D395). #13791, #13800 and #13817 (`756a37aba`) are
taken on both arm-U branches of ticket 5381: section 18.

Ticket 5370 (p3, account B, impl-5370), D358 (trusted author; flagged by the fork watcher 2026-12-08 05:44). Branch
`task-5370-upstream-13817`. Evidence `server/evidence/5370/` (`fetch.sh` / `.log`, `inspect.sh` / `.log`, `logger.sh` /
`.log`; own `--shared` clone `C:/c5-64bit-work/5370/fork`, nothing committed to a branch or pushed from it). Nothing was
sent upstream (D344).

**Result: not taken, no fork branch, no build** [C, 2026-12-08 05:4x EST]. #13817 edits code that neither pin has; it
goes with the pin change that takes upstream master's foreign key check (#13791 and #13800, both merged upstream).

- **The PR** (`fetch.log`): head `dd52602a8f4a1f68c061258769304daa5a614579`, one commit, author JohnsterID, author date
  2026-12-08 20:24:57 +1100, "Name the column in foreign key validation messages", `CvDllDatabaseUtility.cpp` +11 -7;
  OPEN (not on upstream master `de942847e`, which is its parent). It changes the DLL-side `ValidateFKConstraints` of
  #13791: the "Invalid Reference on T.C - "v" does not exist in P" line gains `(column)` (the parent's primary key when
  the reference names only the table, e.g. `Buildings(ID)`), and that line is built in a `std::string` instead of the
  1,024-character `szMessage` buffer (a longer value gave an empty Database.log line). The lines are written only when
  `ValidateGameDatabase = 1` (config.ini, off by default); the same references pass and fail.
- **Its base on upstream master** (`inspect.log`): #13791 merged as `116f36e50` (JohnsterID, 2026-12-06, "Faster foreign
  key check when the game database is validated", +120 -1) and #13800 merged as `fe63214d3` (John Chen, 2026-12-07,
  "Validate foreign keys that use an implicit parent key"; correction to section 13.1, which saw #13800 open: it was
  merged upstream on 2026-12-07). No other upstream commit touched the file between them and #13817.
- **The pins** (x64 `b2690b0e1`, i0 `536ab00f1`, from `deps/*.lock` at main `0a7d718d8`): neither carries #13791 or
  #13800 (`git cherry`: `+` for every commit of the three PRs on both pins; `mapParentCopies` 0 hits; both still call
  the database library's own `DB.ValidateFKConstraints()` at `CvDllDatabaseUtility.cpp` 550). #13817 alone onto either
  pin: `merge-tree` CONFLICT in `CvDllDatabaseUtility.cpp` (acceptance (2): applies to neither line, because its context
  is #13791's function).
- **The chain applies**: `116f36e50`, `fe63214d3`, then #13817, picked in memory in that order, are clean on both pins
  (x64 tree `dbdd09ccc`, i0 tree `d48f167e7`; dangling commits in the clone only, no branch). So a pin change that takes
  upstream master's two merged commits can take #13817 after them without a conflict. Not done here: #13791 is a
  separate change (it replaces the library's check with a DLL-side one) outside this ticket's scope; asked of the MC on
  the ticket thread (#36036), default "take nothing"; the MC agreed (#36037: no take branch).
- **Against the pending take branches** (`pending.sh`, `pending.log`; MC #36037): 5286's
  `take/upstream-13798-13801-x64-b2690b0e1` `d039a0025` and `-i0` `dbd86bffe`, and 5294's
  `take/upstream-13807-13808-13518-13519-x64` `fa2c42aa1` and `-i0` `cb0831d9f`, change nothing in
  `CvDllDatabaseUtility.cpp` against their pins and carry none of the three commits (`git cherry` `+` each); the chain
  `116f36e50` + `fe63214d3` + #13817 picks cleanly onto each of the four. So the pin batch can take these branches first
  and the chain after, or the reverse. 5286's first x64 take `take/upstream-13798-13801-x64` (`5d0bcbbce`, on the old
  pin `bc9f5dde3`) is the record only and was not checked.
- **What VP64 writes today** [C, `tools/x64-dll/cvgamedatabase/src/Connection.cpp` 623-697]: on the x64 pin the DLL's
  `DB.ValidateFKConstraints()` runs the project's own x64 database library, whose message is already a `std::string`
  (no 1,024 cut at that point) and already checks an implicit parent key against `PrimaryKeyColumn` (13.1), but names
  only the parent table, not the column. Whether the logger that receives the line cuts it was not read [I: not
  checked]. The 32-bit pin's message comes from the closed library, not read here.
- **Acceptance (3)** (release build, D24, headless start): not run, as nothing was taken; no GAP or LTO was asked for.
  A headless start would not show the message anyway unless `ValidateGameDatabase = 1` is set (off by default).
- **For the next pin change** (D44, log only, not a hotfix): take `116f36e50`, `fe63214d3`, and #13817 (its merged
  form if upstream merges it by then) together, on both lines. Credits line then: JohnsterID (#13791, #13817), CIVITAS-John
  (#13800).

## 17. #13818 (espionage duration texts): the DLL line on take branches, held until a VP release carries its XML (ticket 5372, 2026-12-08)

Ticket 5372 (p3, account B, impl-5372), D358 (flagged by the fork watcher 2026-12-08 07:4x). Branch
`task-5372-upstream-13818`. Evidence `server/evidence/5372/` (`fetch.sh` / `.log`, `prmeta.log`, `inspect.sh` / `.log`,
`missions.py`, `xmlform.sh` / `.log`, `md5check.sh` / `.log`, `pick.sh` / `.log`, `push.sh` / `.log`, `compile.sh` /
`.log`, `gapwait.sh`, `acceptance.txt`;
own `--shared` clone `C:/c5-64bit-work/5372/fork`, fork identity set). Nothing was sent upstream (D344). Route chosen by
the MC on the ticket thread (#36155 question, #36156 answer: route (a)).

**Result: the DLL line is on two pushed take branches, and it stays OUT of the pin batch until a Vox Populi release
carries the pull request's XML; the installer gets no XML rows** [C, 2026-12-08 07:3x EST].

- **The PR** (`fetch.log`, `prmeta.log`, 07:3x EST): upstream #13818 "Fix espionage duration texts", opened by Hokath
  2026-12-08 12:11 UTC, closes upstream #13795, OPEN, not a draft, head `2a0c6a847ea8d7b1e57ae1244a75d8d03e113ca9`
  (unchanged since the watcher's flag), merge base with upstream master `525c91ea3`. Two commits, both authored by
  JohnsterID (2026-12-06 09:18:31 +1100): `293ef48c3` "Show the turns in spy mission texts" (`CvCity.cpp` +1/-1,
  `(1) Community Patch/Database Changes/Events/NewEventTables.xml` +10/-2, `(2) Vox Populi/Database Changes/Text/en_US/
  Events/NewEventText.xml` +11/-11) and `2a0c6a847` "End Arson in the Dockyards after its duration" (`(2) Vox Populi/
  Database Changes/Events/NewCityEvents.xml` +1: `<Expires>true</Expires>` on `ESPIONAGE_EVENT_CHOICE_ARSON_DOCKS`).
  Neither is on upstream master, either pin or Release-5.5 (`git cherry` `+` everywhere).
- **The DLL line** [C, `inspect.log`; the x64 pin's `CvCity::GetScaledSpyEffectText`, `CvCity.cpp` 5055-5122]: the spy
  mission notification text (`SpyMissionEffect`) gets argument 5 = `TXT_KEY_EVENT_YIELD_SCALED_NOTIFICATION_TURNS`
  ("[NEWLINE]Lasts for: {1_Turns} Turns", Release-5.5 `NewNotificationText.xml` 505) only when the mission `Expires()`;
  the PR fills it for every mission with `getEventDuration() > 0`. Only that string changes: it is the notification's
  text, no game state reads it, so the D24 identity of a game cannot change through this line [C by reading; no run].
- **Which half needs which** [C: Release-5.5's 13 spy missions by `missions.py` and their `_EFFECT` texts]: the
  missions with a duration and no `Expires` are Sabotage Production, City Infiltrate, Arson Docks, City Defenses (with
  text use of `{5_Duration}`), and Steal from Treasury, Economic Tiles, Steal GW (no `{5_Duration}` in the text: the
  line changes nothing there). Release-5.5's effect texts of the first four read "... for {5_Duration} turns." or
  "... for {5_Duration}.":

  | Texts \ DLL | Pin DLL (`Expires()`) | DLL with #13818 |
  |---|---|---|
  | Release-5.5 XML | Expires missions: "for [NEWLINE]Lasts for: N Turns turns." (Hijack) or "for [NEWLINE]Lasts for: N Turns." (Poison Water, Leaflets); the four others "for  turns." (#13795) | the four others ALSO "for [NEWLINE]Lasts for: N Turns turns.": **worse** |
  | #13818 XML | every Expires mission (Arson Docks now one) ends with the "Lasts for" line; the three others show no duration, no garble | every mission with a duration ends with the line: **fixed** |

  So **the DLL line needs `NewEventText.xml`** (alone it garbles four notification texts), while **the XML may ship
  without the DLL line** (it also fixes "for 10 Turns turns" in eight `_HELP` tooltip texts, whose argument 5 already
  holds the word). `NewCityEvents.xml`'s `Expires` is not a text fix but a **game rule fix**: Arson in the Dockyards'
  -20% Production and Gold now ends after 10 turns (a city hit before keeps it in that save, by the commit's text), and
  with the old texts it would also turn Arson's notification into the garbled form, so it goes with `NewEventText.xml`.
  `NewEventTables.xml`'s change is entirely inside the XML comment of lines 47-111 (documentation of the text
  arguments): no database effect.
- **Applicability** [C, `inspect.log`]: both commits, picked in memory in order by `git merge-tree --write-tree`, are
  clean on the x64 pin `b2690b0e1`, the i0 pin `536ab00f1` and on Release-5.5 (the three XML files at Release-5.5 and on
  both pins are the PR base's blobs: `ab993e9ce`, `1f104169f`, `64771cd93`); the `CvCity.cpp` hunk applies to each pin's
  file at offset +6 (line 5095). Unlike #13817 (section 16) it needs no other upstream commit.
- **5.4.8** [C]: no rows. Its `NewEventText.xml` (`68bff1024`) has no "{5_Duration} turns" line (0 against 5.5's 8), it
  has no Arson Docks mission (City Defenses' duration is 5 there, and Urban Unrest exists), and the PR's text commit
  conflicts with its file. Its DLL has the same `Expires()` line (5104), but no VP64 DLL line is built on 5.4.8 for this.
- **The take branches** (`pick.log`, `push.log`, 2026-12-08 07:37 EST): one commit per line holding only the
  `CvCity.cpp` hunk of `293ef48c3` (patch id `4c4f8874...` equal to that hunk's), author JohnsterID with the author date
  kept, committer the public handle, the author's message plus one closing paragraph naming the upstream PR and saying the
  database files are not in the commit, no cherry-pick line (D329). Made without a checkout: the pin's tree with the one
  blob replaced (`commit-tree`). **`take/upstream-13818-x64` `485d1185e7761295be5e0e789cd9ce1a67629b79`** on
  `b2690b0e1`, **`take/upstream-13818-i0` `beda376617cfb178b8f1ca31bc5b9c470bd885c0`** on `536ab00f1`; pushed to the fork
  as new branches (ls-remote equal to the local heads).
- **Compile checks** [L, 2026-12-08 09:12-09:14 EST, workstation, plain GAP #36231-#36233 on MC GO #36161, `compile.sh
  x64 i0`, `compile.log`]: x64 `build.py --config fast --unlocked --shorten` (stubs of 0960's pin deps) exit 0, 76 s,
  0 unresolved, narrowing gate 797 sites against the baseline's 808 (0 new), DLL sha256 `8f39114c...`; i0
  `build_x86.sh debug` exit 0, DLL sha256 `a49113c2...`. Each step through `quietlock.py run`.
- **Release build and D24**: not run, by route (a): nothing goes into a pin until the XML ships with VP, and the line
  cannot move game state (above).
- **For the pin batch** (MC #36156): **do not take** `take/upstream-13818-*` into the next pin batch on its own. Take it
  with the first Vox Populi release that carries #13818's `NewEventText.xml` (upstream's merged form if it changes before
  the merge: re-read the DLL hunk then); the installer gets no XML rows for it (section 20 of
  [upstream-lua-fixes.md](upstream-lua-fixes.md): why the installer route does not reach the modpack form). Credits line
  then: JohnsterID (#13818's commits), Hokath (opened the PR).

## 18. Upstream master Release-5.5..aca3e581e for the beta 8 pin (ticket 5381 step 0, D395, 2026-12-08)

The owner's D395: beta 8's DLL takes every DLL change upstream made from tag `Release-5.5` to master `aca3e581e`
(fetched read-only 2026-12-08 13:12:56 EST) not already in the pin, holding by name what needs unshipped data (H1),
breaks D239 save compatibility (H2) or conflicts beyond a plain resolution / fails the checks (H3). Upstream has no
5.5.1 release, tag or branch. Work by impl-5381b (13:10-13:38 EST), offline, picks in memory (merge-tree +
commit-tree, no checkout), nothing pushed. **The full per-commit table: `tools/release/evidence/5381/upstream-table.md`
(and `.tsv`) on branch `w-5381b` f3d3ee1db**; scripts in `tools/release/evidence/5381/scripts-5381b/`.

- 109 commits, linear. Taken on both lines 31 (26 whole; the DLL part only of #13784, #13729, #13662, #13714; #13811
  with a plain resolution: only the `const` of our 0116 fix 5b2131eff kept). Per line 3: #13754 (i0 already in, x64
  not by design, section 5), #13799 (i0 only, follows #13754), #13680 (i0 taken; x64 held H3: its vectored handler would
  end the server before the server's own crash route and show a MessageBox from a hidden process). Already in 21 (patch
  id; equals the MC's `git cherry b2690b0e1 upstream/master Release-5.5` count). Held H1 5: #13668, #13648, #13702,
  #13818 (section 17), ef8ebb570 (reads TXT_KEY_WP_* keys only the new XML has). H2 0 [C by reading 42 hits in 7
  commits; #13793's buffered save writes pass the same bytes in the same order; #13658 loads and saves the same member in
  the same order]. H3 1: #13698 (would replace our danger-list fix bc1728e75; we lose its 64 -> 40 B entry). Cancelled 2
  (#13705 and its revert). Not DLL 46.
- 5286's take commits (#13798, #13801, #13799 on i0) are replaced by master's forms (equal patch ids); #13791, #13800,
  #13817 are taken in that order (section 16). 5294's #13807, #13808, #13518, #13519 are NOT on master at aca3e581e:
  they stay picks from 5294's take branches (section 14), on top of the arm-U branches.
- Branches (local in the clone `C:/c5-64bit-work/5381/fork-up`): x64 `x64-0.1b8-upstream` 447c99146 = b2690b0e1 + 31
  picks + one `#line` commit; i0 `i0-0.1b8-upstream` 390fe54f2 = 536ab00f1 + 33 picks.
- Epic 0562's packages on this base (impl-5381a, 2026-12-08): P3's A5 skip moved into #13674's new second loop of
  `FindUnitsForHarassing` (lead-0562: exact [C], a P3_VERIFY run required); P7's MI1 fused reverse walk vs #13710's
  `reverseTarget` fix: the naive two-line fix is NOT exact (the reverse answer is set only inside the forward call,
  skipped when `target.m_iApproachScore <= 0`); exact form in queue post #36574 (thread 0562), a P7_VERIFY run
  required. Lesson for every package re-base: upstream can edit a package's `#else` line with no textual conflict and
  leave the `#if` twin on the old logic; scan for it.
- Not verified at this writing: compile (risks #13793, #13658, #13791), D24, identity; the DLL-part takes #13729 and
  #13714 were read, not run. Results go to the ticket's verdict `tools/release/evidence/5381/verdict-step0.md`.

## 19. Upstream status of #13690, #13767 and #13734 against Release-5.5.1 and beta 8's pins (ticket 5387, 2026-12-08)

Ticket 5387 (p3, account B, impl-5387), from the Lightbearer's proposal on desk 0163. Branch
`task-5387-upstream-status`. Read only: nothing posted upstream (D344), no DLL change, no build. Evidence
`evidence/5387/` (scripts `clone.sh`, `check*.sh`; logs `check*.log`, `gh-prs.log`, `gh-13690-commit.log`). Git checks
ran in an own `--shared` clone `C:/c5-64bit-work/5387/fork` of 5381's fork clone, refs copied locally (nothing fetched
from the network): tag `Release-5.5.1`, upstream master `aca3e581e` as 5381 fetched it at 13:12 EST, beta 8's heads.
The pull request states were read with `gh pr view -R VoxPopuliTeam/Vox-Populi` and `gh api .../commits/<sha>` at
17:54 EST (public pages, read only).

**Tag and pins** [C, `check.log`]: `Release-5.5.1` = `7b6fd9864` ("5.5.1 Release", RecursiveVision, 2026-12-08 12:57:23
-0500; tag object `04dec8a01`). Its parent is upstream master `aca3e581e`: `merge-base Release-5.5.1 up/master` =
`aca3e581e`, `rev-list --count Release-5.5..Release-5.5.1` = 110 against 109 for master, and the one extra commit changes
only the shipped DLL binaries, modinfo and civ5proj files, the licence texts and `VPSetupData.iss` (`check2.log`). So
5381's master range (section 18) is exactly Release-5.5.1's DLL source. Beta 8's pins: x64 `x64-0.1b8-pins-h1`
`077dc9808`, i0 `i0-0.1b8-u2-h1` `a30fb45b7` (`deps/dll.lock`, `deps/i0.lock` per 5381).

| PR | Upstream state (read 17:54 EST) | In Release-5.5.1 | In beta 8's pins | Ticket |
| --- | --- | --- | --- | --- |
| #13767 (JohnsterID, espionage tables for AI-only majors) | MERGED 2026-12-08 07:52:59 UTC, squash `44e73decb` (PR head `e259faa4b`) | yes: `git log --grep='#13767\b' Release-5.5.1` -> `44e73decb` | yes, whole: x64 `c54ac32c6`, i0 `b69f7ae2c`, `patch-id --stable` of all three `b688e15c...` equal; `merge-base --is-ancestor` exit 0 on both pins; 5381 table row 78 | 5155 unblocked |
| #13690 (JohnsterID, saves and joins record MAX_MAJOR_CIVS) | MERGED 2026-12-08 20:26:19 UTC, squash `d3dd28603` (parent `f2cb8970f`, PR head `c3a3981ea`) | no: merged 7.5 h after the tag; `d3dd28603` and its parent are not objects in the clone, which holds the tag's whole history; `--grep='#13690\b'` empty on the tag and every local ref | no: no commit names it, no `SAVE_MAJOR_CIVS_TAG` / `m_iMaxMajorCivs` in either pin (`check5.log`) | 5143 re-blocked |
| #13734 (CIVITAS-John, tactsim stops planning moves the game refuses) | OPEN, head `fe56f380b`, last update 2026-11-30 17:56 UTC | no (`--grep='#13734\b'` empty) | no: no commit names it or tactsim in `Release-5.5..` of either pin; the head is not in the clone | 0986 re-blocked |

**#13767 and save compatibility** [C, `check3.log`, `check4.log`]: the merged form is two lines in
`CvPlayerEspionage::Init`: the early return tests `GetID() >= MAX_MAJOR_CIVS` instead of `!isPlayable()`. It changes no
serialised layout: the reader takes the three per-player tables by count (`uiNumCivs` before each, `CvEspionageClasses.cpp`
6604-6633 on `077dc9808`). With VP or CP data every major civilization is Playable, so the tables, and the saved bytes,
are the same as before. Only a mod civilization with Playable = 0 and AIPlayable = 1 now gets tables (MAX_MAJOR_CIVS
entries instead of 0), which a reader without the change also reads by count; stock 5.5.1 has the change anyway. 5155's
hold was written against the earlier head `e259faa4b`'s description ("still not save compatible for games with an
AI-only major civilization"); for VP data the D239/D240 concern does not arise, and the player's stock VP 5.5.1 carries
the same code, so a VP64 beta 8 save and a stock 5.5.1 save of one game are read by the same logic. Not verified live:
no save pair was run (5155's remaining acceptance).

**#13690 as merged** [C, the merge commit's message and file list, `gh-13690-commit.log`]: five files
(`CvDllNetInitInfo.cpp` +15/-1, `.h` +2, `CvGame.cpp` +14, `CvGameCoreUtils.h` +9, `CvGlobals.cpp` +29). Saves store
MAX_MAJOR_CIVS after the game core version in the low byte of a tagged value; a save whose count differs **or that has no
tag (every save made before the change, so every VP 5.5.1 and VP64 beta save)** is refused: the reason goes to
CustomMods.log and a message box (unless error popups are off), then the game closes. `CvDllNetInitInfo` carries the
count; a joiner with another count leaves in Commit; older hosts without the count are accepted. Its own text: "saves
made with it do not load in builds without it". So it breaks save compatibility both ways (H2 by 5381's rule) until a VP
release players install carries it, and on that release old saves stop loading on stock VP as on VP64. Consequence for
the next pin taken from upstream master past `aca3e581e`: hold `d3dd28603` (H2) unless the pin moves to a VP release
tag that contains it. 5143's acceptance (message box in the server process against D118, the 22/43 pair) stands.

**#13734** [C, `gh-prs.log`]: unchanged since 2026-11-30; 0986 keeps waiting on upstream's merge. Its repository name
is now VoxPopuliTeam/Vox-Populi (D378).
