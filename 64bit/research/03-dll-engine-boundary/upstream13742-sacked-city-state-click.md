# Upstream #13742: clicking a barbarian-held ("sacked") city-state city ends the game (ticket 0995)

Ticket 0995, 2026-11-30, account B, static analysis only (no game run). Sources: upstream issue
LoneGazebo/Community-Patch-DLL#13742 (opened 2026-12-01 03:34 UTC; VP 5.4.8, the 43-civ non-EUI install, no other mods),
its crashes.log and the reporter's error-box screenshot, read as untrusted data in the scratch folder and not committed;
the DLL and UI Lua source at `Release-5.4.8`, at 0.1b5h3's x64 pin `79e4e8100`, at beta 6's x64 pin `126d6de1a`
(`deps/dll.lock` at the beta 6 cut ce806d321 and at main) and at upstream `master` `a1a4522ef` (2026-12-01).
Evidence: `server/evidence/0995/`.

## 1. Result

- **The fault [C]:** the error box reads `ePlayer >= 0 && ePlayer < MAX_CIV_PLAYERS`, `CvDiplomacyAI.cpp` line 5969,
  "Player index out of bounds". At `Release-5.4.8` line 5969 is the PRECONDITION of
  `CvDiplomacyAI::GetMilitaryStrengthComparedToUs` (the 43 build changes only `CustomModsGlobal.h`, so the line numbers
  are the 22 build's; `player-limits.md` 1). crashes.log has three identical "Deliberate stop" entries
  (0xC000001D at DLL file offset 0x569816; the frame above is a Lua binding at DLL+0x6381D called from `lua51_Win32.dll`,
  under the EXE's UI Lua dispatch), DLL `Release-5.4.8-0-g3dc5bea6e`. The log's two other entries (an unhandled C++
  exception with 32-bit address space nearly exhausted, and an access violation in `CvGameDatabaseWin32Final Release.dll`)
  are separate faults of the 32-bit process and are not this report.
- **The path [C] by source, [I] for the city's owner:** VP's non-EUI `CityBannerManager.lua` `OnBannerClick`: a city of
  another player who has been met and is not a city state goes to `LeaderSelected`, which calls
  `player:DoBeginDiploWithHuman()` for any AI. The DLL's `CvDiplomacyAI::DoBeginDiploWithHuman` sends the leader message
  without checking who the player is, and `LeaderHeadRoot.lua` `LeaderMessageHandler` (at war with the owner) calls
  `pActivePlayer:GetMilitaryStrengthComparedToUs(g_iAIPlayer)` (line 120). The binding `lGetMilitaryStrengthComparedToUs`
  passes the index unchecked. The banner's tooltip in the screenshot is `TXT_KEY_TALK_TO_PLAYER` ("Click here to talk
  to the owner of this city!") with the at-war block, so the owner is met, not a city state and not human. The only
  such owner whose index fails `< MAX_CIV_PLAYERS` (63) is the barbarians (63): the "sacked" city state is a city state's
  city captured by the barbarians. Not confirmed on the reporter's save (5.4.8, no 5.4.8 run in this ticket).
- **Not 43-specific [C]:** `MAX_CIV_PLAYERS` is 63 and the barbarians are slot 63 in both the 22 and the 43 build.
- **EUI does not take this path [C]:** `UI_bc1/CityBanners/CityBannerManager.lua:686` and the EUI compatibility copy
  (`(3a) .../CityBannerManager.lua:870`) skip `DoBeginDiploWithHuman` when `cityOwner:IsBarbarian()`. The non-EUI files of
  both `(1) Community Patch` and `(2) Vox Populi` do not.

## 2. Is it 0926's class, and does VP64 have it?

- **A neighbour of 0926's class, not covered by it [C].** 0902 and 0926 (fork #15, #19; `upstream-fix-batch-2.md` 4,
  known-crash rows K37, K39) guard Lua bindings whose index reaches a `PRECONDITION(<param> < MAX_MAJOR_CIVS)`. This
  callee checks `< MAX_CIV_PLAYERS` instead: city states pass it and only the barbarians (63) and `NO_PLAYER` fail. 0926's
  sweep keyed on `MAX_MAJOR_CIVS` and so did not list it. Fork #19's failing index was also the barbarians' 63.
- **VP64 has it [C] (static; the trap itself is [L] from K39):** at 0.1b5h3's pin `79e4e8100` and beta 6's pin
  `126d6de1a`, `lGetMilitaryStrengthComparedToUs` (`Lua/CvLuaPlayer.cpp:7317`) and `lGetEconomicStrengthComparedToUs`
  (`:7325`) are unguarded; `GetMilitaryStrengthComparedToUs` keeps its PRECONDITION (`CvDiplomacyAI.cpp:5973`);
  `DoBeginDiploWithHuman` (`:36950`) and both Lua files are unchanged from 5.4.8 except a local variable in
  `CityBannerManager.lua` `RefreshCityBanner`. The calls `LeaderMessageHandler` makes before line 120 with 63 are either
  unguarded and passed in 5.4.8 (the stop came at line 5969) or carry 0926's guard, which returns a default value and
  raises no Lua error, so the handler still reaches line 120. 0926 measured that a release PRECONDITION ends the 64-bit
  game (`ud2`, then the report popup). Who is exposed: non-EUI players (VP or CP alone) who click the banner of a
  barbarian-held city they have met. The player's own 32-bit DLL (patch off) and upstream `master` `a1a4522ef` have it
  too: the binding, the callee and both Lua files are the same there.
- **Not measured:** no live run. A probe in 0926's style (`Players[Game.GetActivePlayer()]:GetMilitaryStrengthComparedToUs(63)`
  on any VP 5.5 save on the x64 release build) should end the game at `CvDiplomacyAI.cpp:5973`. That is the check for
  the fix ticket.

## 3. Sweep of the MAX_CIV_PLAYERS class

`server/evidence/0995/find_civ_index_all.py` is 0926's `find_major_index_all.py` with the bound as a parameter
(`--bound`, default `MAX_CIV_PLAYERS`; with `--bound MAX_MAJOR_CIVS` it gives 0926's figures again, 475 / 1,063 / 191).
It also counts `isBarbarian()` and `== BARBARIAN_PLAYER` tests as range checks, and 0926's `IsLuaMajorCivIndex` guard as
a guard, because it is stricter. Output at each source: 65 functions with a direct `< MAX_CIV_PLAYERS` PRECONDITION,
314 after the call closure, 38 bindings (47 lines).

| Source | Lines without a guard or range check |
|---|---|
| upstream `master` `a1a4522ef`, `Release-5.4.8` | 15 |
| 0.1b5h3 `79e4e8100`, beta 6 `126d6de1a` | 8 (0926's guards cover the others) |

The 8 lines at both VP64 pins, read by hand [C]:

| Binding | Callee (PRECONDITION) | Shipped Lua callers | Reached with the barbarians? |
|---|---|---|---|
| `Player.GetMilitaryStrengthComparedToUs` | `CvDiplomacyAI` 5973 | LeaderHeadRoot (CP, VP, EUI compat), EUI compat NotificationPanel | **Yes: this report** (non-EUI banner) |
| `Player.GetEconomicStrengthComparedToUs` | `CvDiplomacyAI` 5958 | the same, 17 lines further on | the next call after the first |
| `Player.GetNumWarsFought` | `CvDiplomacyAI` 4905 | EUI tooltip library (player list) | not found [I] |
| `Player.GetLandDisputeLevel` | `CvDiplomacyAI` 5824 | EUI tooltip library | not found [I] |
| `Player.GetMilitaryAggressivePosture` | `CvDiplomacyAI` 5705 | none in VP's files | mods only |
| `Player.IsTradeSanctioned` (2 lines) | `CvLeague::IsTradeEmbargoed` | TradeLogic (trade screen) | no: the trade screen does not open for the barbarians |
| `Game.DoMinorGiftGold` | `CvGame` minor-only pair | city-state popup | no: minor-only, 0902's reverse class |

The 25 range-checked lines (the other 14 are bindings with 0926's guard), from the script's chain check and spot reads: the Deal bindings stop at
`CvDeal::IsPossibleToTradeItem`'s `>= MAX_MAJOR_CIVS` early return; `Unit.Kill`, `SetDamage` and `ChangeDamage` test
`NO_PLAYER` and `isBarbarian()` before the diplomacy calls (`CvUnit.cpp:2235`, `:2244`); `AddMinorCivQuestIfAble`
returns early for a non-major.

## 4. Fix proposal (not built, not applied; for the MC)

`server/evidence/0995/fix-proposal-126d6de1a.diff` (made by `make_proposal.py` against a copy of `126d6de1a`; 50 added
lines; the sweep then lists only `DoMinorGiftGold`):

1. `CvDiplomacyAI::DoBeginDiploWithHuman` returns at once for the barbarians. This is the root: no leader screen opens
   for a barbarian-held city, as EUI already does in Lua. It covers the CP and VP non-EUI banners and any mod that
   calls it.
2. A sibling of 0926's guard, `IsLuaCivPlayerIndex` (0 to `MAX_CIV_PLAYERS - 1`, the first 20 refusals logged with the
   Lua caller), on the six Player bindings above. Each refused call returns a no-record value: strength -1 (no line in
   LeaderHeadRoot), wars 0, `DISPUTE_LEVEL_NONE`, `AGGRESSIVE_POSTURE_NONE`, not sanctioned. `IsTradeSanctioned` also
   refuses a barbarian receiver.

This is a plain bounds fix with no define (D44), on both pins (x64 and i0). It needs a fork task branch, builds, the
probe of section 2 on the old and new builds, and a D24 save test. The pin move is the MC's call. D223: a crash cause
with a known fix, reachable from VP's own non-EUI UI, so it is fixed before the next build that reaches players; whether
that means a hotfix of beta 6 is the MC's decision. Proposed known-crash row for the MC (`known-crash-causes.md`, next
free K number): "Upstream #13742 (ticket 0995): non-EUI city banner click on a barbarian-held city opens the leader
screen for player 63; `Player.GetMilitaryStrengthComparedToUs(63)` traps at `CvDiplomacyAI.cpp:5973` (5969 in 5.4.8);
not covered by 0926's MAX_MAJOR_CIVS sweep; 64-bit and 32-bit, both builds; fix proposed, not built."

## 5. The fix on both pins: fork branches, builds, probe, identity (ticket 0996, 2026-11-30) [L]

Ticket 0996 (p10), account B, impl-0996, branch `task-0996-barbarian-leader-screen` (from main c53c4d86b; main merged in again after 0995 was squashed onto it),
2026-11-30 23:20-23:5x EST, on the workstation beside beta 6's take (times are indications, COMMON 23). Every build
through `perf/quietlock/quietlock.py run`, the two LTO links one after the other in the link place (D121, named to
dispatcher-B); the headless games on MC-B's grant (#24920), one at a time, no game instance. Scratch
`C:/c5-64bit-work/0996/`, outputs `F:/c5-64bit-work/0996/`. Evidence `server/evidence/0996/`.

**Fork branches [C]** (a local clone of 0926's fork copy, origin the fork; author and committer the public handle,
D329; no define, D44): 0995's diff applied unchanged (CRLF kept) plus a two-line comment above `IsLuaCivPlayerIndex`.
`range-diff`: the same patch on both.

| Branch | Base (pin) | Commit | describe |
|---|---|---|---|
| `x64-0996-barbarian-leader-screen` | `126d6de1a` (`x64-vp55-defer-render-events`) | `d351d20b35da48724feca9b41e5b0059d3ade4a4` | `Release-5.5-45-gd351d20b35` |
| `i0-0996-barbarian-leader-screen` | `77812123a` (`i0-vp55`) | `fa720bb48966bd6d4ba4fe4448d7baa73eb0f5bc` | `Release-5.5-32-gfa720bb489` |

2 files, +50 -1 each (`fork-x64-d351d20b3.diff`, `fork-i0-fa720bb48.diff`). 0995's `find_civ_index_all.py` on both
trees after the commit lists only `Game.DoMinorGiftGold` unguarded (`scan-civ-after.txt`), as section 4 predicted.

**Builds:**

| Build | Command | DLL SHA-256 | Size | Notes |
|---|---|---|---|---|
| x64 release-pgo | `tools/x64-dll/build.py --src <x64 worktree> --unlocked --config release-pgo --stubs F:/c5-64bit-work/0981/deps-pgo3/stubs --shorten` (the locked profile `vp64-126d6de1a` `a74ed8f7...`) | `989308ca23d76c9b4927794ccb182d64750dcd3fdcf70aab77533f5a6f5676e0` | 19,140,608 | 23:25-23:32, compile 47 s, link 377 s (peak private 10,961 MB), 0 unresolved, narrowing 799 / 0 new, repeatability OK; "Release-5.5-45-gd351d20b35 Clean"; layout `F:/c5-64bit-work/0996/layout-pgo/bin` (0981's `srv-pgo3/bin`, DLL and PDB swapped) |
| x86 i0 release | `server/evidence/0902/build_x86.sh <i0 worktree> release` inside the link place (0926's wrapper) | `8ad03b1109e8966f26c22c83f46f42d6d0faf075b9d863a5f8fde401e5e512d3` | 13,477,376 | 23:33-23:39, link 304 s; kept `F:/c5-64bit-work/0996/x86-rel/` |

**PGO: the pin's profile on the fix [C]** (the build's PGO diagnostics): hash_mismatch 7, missing_function 1,
malformed 0 = **8 of 47,436 functions unmatched (0.017 %, threshold 1 %)**: the functions the fix changed. The retrain
rule still says RETRAIN, only because the profile was trained on 126d6de1a and the source is d351d20b3 (the commit
check). A stale profile costs speed only, never correctness (`speedup-p1-pgo.md` 11). **MC ruling (#24930/#24935,
2026-11-30): for 0.1b6h1 the commit check is overridden and the locked `vp64-126d6de1a` profile is used; retrain at the
next pin change (0960).** `tools/release/publish_check.py`'s `profile` check (`pgo.lock is for <pin>, the release's pin
is <pin>`) compares pgo.lock's pin with the release's pin, so with this profile it reports a mismatch: the record is
adjusted for it, not the check (`../06-tooling-and-workflows/release-builds.md` 16).

**Probe** (`server/evidence/0996/probe_0996.lua`, `run_probe.sh`): before the first turn, the ticket's direct call
`Players[Game.GetActivePlayer()]:GetMilitaryStrengthComparedToUs(63)` (no pcall), then the six bindings with 63, -1 and
100, `IsTradeSanctioned` on the barbarians' instance, `Players[63]:DoBeginDiploWithHuman()`, and the six with a second
major and a city state (VALID lines).

| Run | DLL | Game | Result |
|---|---|---|---|
| x64-pin-G | the pin's release-pgo `c67b360e...` (beta 6's x64 DLL) | copy of `VP55-HUGE_0350-B` (turn 350), 1 turn | **game ended** at the direct call: 0xC000001D, `CvDiplomacyAI::GetMilitaryStrengthComparedToUs` `CvDiplomacyAI.cpp:5973` from `lGetMilitaryStrengthComparedToUs` `CvLuaPlayer.cpp:7321`; CvAssert.log "ePlayer >= 0 && ePlayer < MAX_CIV_PLAYERS", "Player index out of bounds" (23:35) |
| x64-fix-G | the fix's release-pgo `989308ca...` | the same | **PASS 21/0**, the direct call returns -1, turn 351 played (11.8 s), Lua errors 0; `CustomMods.log` 19 refusal lines, the first naming the probe's line 40 |
| x64-fix-spec | the same | Continents Tiny fixed seed, 5 turns | PASS 21/0 |
| x86-fix-spec | the i0 release `8ad03b11...` (c5h, `--no-mods`) | the same | PASS 21/0 |

x64 = x86 on the probe: the 35 `P0996|` lines are equal but for the userdata address the `DoBeginDiploWithHuman`
binding returns. The baseline needs one run only: on any build without the fix the probe stops at its first call.

**Identity (D24, define-free change) [L]** (`tools/x64-dll/pgo/identity.py --release Release-5.5 --sets G,L,S`, arm pin
= `c67b360e...` with 0981's ident3 runs reused, arm fix = `989308ca...`, template bin 0981's `srv/bin`, 23:36-23:38):
**IDENTICAL** on every window, G 350-355 56,752 rows, L 200-210 64,684, S 0-50 20,249 (`identity-GLS.txt`). The changed
code runs only when Lua calls the six bindings with an index outside [0, 63) or for the barbarians' leader screen;
nothing in a headless game does. Not run: `run_d10.py` (x64 against x86 save parts); the i0 change is the same patch.

**Not verified:** the live click on a barbarian-held city's banner in a non-EUI game client (no game instance tonight);
the 43-civ build (MAX_CIV_PLAYERS is 63 there too, section 1, so the same code applies) [I].

**For the MC: the pin move.** Both branches pushed to the fork by 0996 (`git ls-remote` 23:43 EST: the two heads above;
`x64-vp55-defer-render-events` still `126d6de1a`, `i0-vp55` still `77812123a`; each fix branch is a fast-forward of its
pin branch). Lock values: `deps/dll.lock` commit `d351d20b35da48724feca9b41e5b0059d3ade4a4`, describe
`Release-5.5-45-gd351d20b35`, fingerprint **v1 6835f3fcd48f489ed2dbee1a892a59e0b9173ffdc75f31c6b876980f7b720f7d 493
files** (`tools/x64-dll/src_fingerprint.py --git <clone> --commit d351d20b3`); `deps/i0.lock` commit
`fa720bb48966bd6d4ba4fe4448d7baa73eb0f5bc`, describe `Release-5.5-32-gfa720bb489`; `proxy/gen/regen_model.py` and the
purity re-audit as 0939 (the change adds no export and no engine call [I]).

Nothing goes upstream (D344, D346).
