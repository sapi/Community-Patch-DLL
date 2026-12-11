# Map scrolling with the yield icons on (fork #18, ticket 5242, 2026-12-05)

Written 2026-12-05 from 14:50 EST by impl-5242 (account B, branch `task-5242-yield-icons`). Marks: `[C]` read in the
code, `[L]` measured live, `[I]` inferred. Times are EST.

Fork #18's reporter (Linux, Proton; the machine is in [proton-dxvk-frame-rate.md](proton-dxvk-frame-rate.md)) wrote on
2026-12-05 08:06, on 0.1b7: "The map stutters a lot more when scrolling it with the option 'Yield icons' activated." One
sentence, no attachment; not compared against the game without the patch.

**Current state (2026-12-05 18:00): the cost is named, grade A on the laptop (section 5.2).** With the yield icons on,
CP's icon Lua asks the DLL about every plot that scrolls into view (17 `CalculateYield` a plot, ten times a second); in
the product each call crosses to the server: about 15 crossings and +75 us a plot (LUA_MICRO: 10.87 against 1.87 ms for
120 plots). Zoomed out, a fast drag crosses +3,059 times and the EXE's own frame time rises (max +5.7 ms [+3.2, +8.2],
p90 +2.7 ms, frames over 20 ms +4.2 a drag) while the lockstep wait and the server's pass do not. On the laptop's 20-33
ms frames the frame interval's extra over stock stays inside the detectable (+0.5 ms mean, +2.2 ms max); at the
reporter's ~7 ms frames the same 4-8 ms in a tick's frame is a visible hitch `[I]`. The engine's own yield manager
(candidate 1.1) is not the product's difference on EXE build 4390913 (corrected 2026-12-06, impl-5242d: was "26577625"; every 5242 job's vpproxy.log says "exe build: build 4390913"): it raises `ShowHexYield` in stock too. Fix: F2 (one
crossing for a plot's yields) + F3, product-only, section 6.

**Update (2026-12-05 22:30, impl-5242b): F2 is built (section 9: `kRt_LuaSweep`, `[Performance]
PlotYieldsOneCrossing`) and verified (live on the laptop and headless: 0 mismatches over millions of local answers),
but it does not yet pay (section 10):** the icons' Lua crossings fall by two thirds, the EXE's frame time does not fall
significantly, because the product's UI-Lua mirror is in shadow mode (section 8) and its key-and-map path costs about
what a crossing does. F3 is moot while `lua_mirror=0`. Next: F2b, a lean cache for swept functions (section 10).

**Update (2026-12-06 01:0x, impl-5242c): F2b is written and unit-tested (section 11): a per-thread lean cache keyed by the
instance's token, no string key, map or lock, and no shadow-mode key work outside `local_verify=1` runs.** Build, live
verify and the series: section 12.

**Current state (2026-12-06 09:4x, impl-5242d): F2b is built, verified and measured, and gives NO significant frame
gain (section 12).** Verify on oldpc: 43,296 local answers checked, 0 mismatches. On the laptop (n = 6 an arm, F2's
form), the icons' crossings fall 72 % and their Lua time 44 % (LUA_MICRO RenderOne 12.39 -> 6.94 ms per 120 plots,
grade A), but the EXE frame time does not fall significantly (z1 fast max -1.68 [-6.45, +3.08] ms, mdd 6.5): the
expected 2-3 ms is below what the series can detect. On oldpc the icons cost no measurable frame time even with the
sweep off. **Correction:** every 5242 run, these and the 2026-12-05 ones, was on EXE build 4390913, not 26577625
(sections 1.1, 5, 6, 9, 10 corrected).

## 1. What draws the yield icons and what it asks while the map scrolls `[C]`

Code read: the fork's VP 5.5 Lua, `(1) Community Patch/Core Files/Overrides/YieldIconManager.lua` (609 lines) and
`(1) Community Patch/Core Files/New UI/CameraView.lua` (417 lines); `CvGameCoreDLL_Expansion2/Lua/CvLuaPlot.cpp`
`lCalculateYield` and `CvPlot.cpp` `calculateYield` (11208) / `calculateYieldFast`; the proxy's
`proxy/src/proxy_lua.cpp` (the Exe table, the UI-Lua mirror) and `proxy/model/lua-pure-bindings.tsv`.

- **The icons are CP's Lua, not the EXE's.** `YieldIconManager.lua` builds `WorldAnchor` image stacks per plot (the
  older memory notes confirm the engine draws none of them: research/sources/memory-notes/civ5-memory-investigation-log.md,
  10-07). The map option's checkbox calls `UI.SetYieldVisibleMode(on)`, which reaches the manager as
  `Events.RequestYieldDisplay(USER_ALL_ON / USER_ALL_OFF)`.
- **What drives them while the camera moves: `CameraView.lua`.** A CPK timer runs its `update` 10 times a second; when
  the view changed (`Events.VisibilityUpdated` sets the flag; `Events.CameraViewChanged` keeps the matrix) it back-projects
  the screen's corners onto the ground, builds the set of plots in view (with a margin: `ADJUST_*`), diffs it against the
  last set and raises `LuaEvents.PlotLeaveView(idx)` / `LuaEvents.PlotEnterView(idx)` for every plot that changed.
- **Each plot entering the view, with the icons on, runs `RenderOne(idx)` in that same tick:** `Map.GetPlotByIndex`,
  `Game.GetActiveTeam`, `plot:IsRevealed(team, false)`, then `plot:CalculateYield(y, true)` for every row of `Yields`
  (0 .. the highest ID: VP 5.5 has 17 yield types, `CvGameCoreEnums.h`), and `GetX`/`GetY` once when any yield is above 0;
  then instances are taken from pools (`MakeInstance` only when a pool is empty) and the stacks are re-laid out. About
  **21 Lua calls into the DLL a plot**, all in one EXE frame every 100 ms while the view changes. A plot that leaves the
  view is recycled (no DLL call).
- **In stock** those are calls inside the EXE's process into the 32-bit DLL. **In the product every one is a
  `rt:LuaCall` crossing to the server** `[C]`: `Plot.CalculateYield`, `Map.GetPlotByIndex` and `Game.GetActiveTeam` are
  not in `lua-pure-bindings.tsv`; `Plot.IsRevealed`, `GetX`, `GetY` are pure-listed, so the UI-Lua mirror answers their
  repeats while its epoch holds, but a first call for a plot still crosses. `calculateYield(…, bDisplay = true)` is a
  non-const function that reads the plot, its owner's city, religion and player (`calculateYieldFast`); no write was seen
  in the first 100 lines read, but it is not audited `[I]`.
- **Size, before the live series `[I]`:** 0904 measured a Lua crossing at about 5 us more than stock's in-process call on
  the laptop (the distance sort's pattern: 5,400 calls, 31.5 against 4.7 ms; [auto-cycle-pan-cost.md](auto-cycle-pan-cost.md)
  4.3). A tick that brings 20 plots into view (a column at the default zoom) is about 420 crossings, about 2 ms; a fast
  drag zoomed out (50-100 plots a tick) is 1,000-2,100 crossings, 5-10 ms more in that one frame, ten times a second; more
  if a crossing costs more under Proton.

### 1.1 The second candidate: the EXE's own yield icon manager, never switched off in the product `[C]`

- VP 5.5's `YieldIconManager.lua` calls `Exe.TryDisableEngineYieldIconManager()` at load (line 601). In stock, on an EXE
  build that upstream's address table knows and with `MOD_BIN_HOOKS` on, the DLL's `Exe::TryDisableEngineYieldIconManager`
  (upstream `Exe/CvExe.cpp`) finds the interface's yield icon manager and calls the EXE's own
  `YieldIconManager_UnregisterForEvents` on it: the engine's C++ manager stops listening to the game's events.
- In the product the DLL runs in the server, so the proxy answers the `Exe` table itself (ticket 0765,
  `proxy_lua.cpp` about 1580-1600) and answers this one `false, "not_implemented"`. **So in the product the engine's own
  manager stays registered and keeps raising `Events.ShowHexYield` per hex** (VP's Lua does not listen to it). The memory
  notes of 2026-10-08 counted 2,744 `ShowHexYield` a load with it registered and 0 unregistered, and one 61 MB EXE-side
  block that exists only while it is registered (research/sources/memory-notes/civ5-memory-investigation-log.md).
  [vp55-patch-side.md](../03-dll-engine-boundary/vp55-patch-side.md) left "its cost on a large map not measured".
  Whether it asks the DLL anything per hex (crossings) is not known `[I]`; the series counts `ShowHexYield` in both arms.
- **Measured 2026-12-05 (section 5):** on EXE build 4390913 the engine's manager raises `ShowHexYield` in stock as
  often as in the product (z0 about 110-220 a drag in both), so stock VP 5.5 does not unregister it on this build either;
  this candidate is not the product's extra cost there. (Corrected 2026-12-06, impl-5242d: the build was written as
  "26577625", with the reason "presumably the build is not in VP 5.5's address table `[I]`". Every 5242 job's vpproxy.log
  says `exe build: build 4390913 (stamp 0x546CD0A8)`, so that reason is withdrawn, and why stock does not unregister
  the manager on 4390913 is not known.)

### 1.2 Not the server's picture (`[I]` here; confirmed by the composite's split in 5.2)

The icons are EXE UI anchors drawn in the EXE's UI pass over the composite; the server draws no icon, and turning them on
changes nothing the server draws. A lockstep or compositor cost would show as the same frame time with the icons off and
on; the series checks it with the composite's lockstep CSV (the EXE's own time before the insertion against the wait).

## 4. The method (both arms alike) `[C: the scripts]`

`perf/evidence/5242/meas5242.py` (the measurement), `job5242.py` (one headed testbed job = one stock launch and one
product launch on the same copy; the launch, install, restore and stop steps are job5226's / job0918's, unchanged),
`an5242.py` (the analysis; standard library; `test_an5242.py`, 6 tests), `series5242.sh` (one job at a time, fetched).

- **Builds.** Stock: the copy's VP 5.5 32-bit DLL. Product: the 0.1b7 installer (`VP64-Patch-0.1b7-for-VP5.5.exe`,
  SHA-256 `132c61b1...`) laid by itself, its defaults.
- **Game.** Laptop copy `tb1-55` (VP 5.5, CP + VP + EUI), save copy `C5226-LARGE-T200` (Large, turn 200; SHA-256
  `699e9bde...`, a copy of ticket 5226's test copy), windowed 1920 x 1080, vsync off, no cap.
- **Stimulus.** Per zoom level (the load's zoom, then 4 of the game's own steps out, `Events.SerialEventCameraOut` as
  WorldView.lua's key makes them), blocks in the order off, on, on, off (`UI.SetYieldVisibleMode`, what the checkbox
  calls; the options file is not written); each block 3 s still (turning the icons on renders every plot in view at once:
  not part of a drag), then left-button drags through the client's centre, 40 % of the client width, alternating
  direction: in the smoke 6 slow (1.5 s) a block; in the series 4 slow (1.5 s) and 4 fast (0.3 s) a block. The smoke
  also had a diagnostic block (icons on, `LuaEvents.PlotEnterView.RemoveAll()` from the harness's state); it did not stop
  CP's refresh and is off by default (`--diag`).
- **Instruments, both arms.** The Lua frame hook (meas0904's: `os.clock()` of every EXE frame over the drag window), cam0748
  on the game's pid, the load sampler, Lua-only counters of `LuaEvents.PlotEnterView` and `Events.ShowHexYield`, the
  `Exe.CanDisableEngineYieldIconManager()` answer, and LUA_MICRO: RenderOne's DLL calls for the 120 plots nearest the
  capital, timed by the Lua clock, and the `CalculateYield` calls alone. **Product only:** labelled proxy snapshots per
  drag (`pre-<tag>` / `drg-<tag>`: crossings by method), the composite's lockstep CSV (`--csv`).
- **Analysis.** Per launch, zoom and state the mean over the drags of the EXE frame interval (mean, max, p95, counts over
  25 / 33 / 50 ms); across launches mean, sd, 95 % interval; on - off paired by launch per arm; the product's on - off
  against stock's (Welch, smallest detectable difference).

## 5. Results

### 5.1 The smoke pair (job `20261205-151026-fca6`, 2026-12-05 15:10-15:31, grade C: one launch an arm) `[L]`

Laptop `tb1-55` (EXE build 4390913; corrected 2026-12-06, was "26577625"), order stock then product, slow drags only (1.5 s, 40 % of the 1914 x 1018
client), 6 a block, blocks off on on off at the load's zoom (z0) and 4 steps out (z1); rc 0, every file back by hash
(`dll_end_equal`, restore ok). Tables: `an5242.py` over the job folder (F:/c5-64bit-work/5242/smoke/).

| per 1.5 s drag (means over 12 drags a state) | stock off | stock on | product off | product on |
|---|---|---|---|---|
| z0: EXE frame interval mean / max, ms | 13.10 / 20.5 | 13.16 / 21.8 | 19.76 / 30.8 | 19.85 / 29.9 |
| z1: EXE frame interval mean / max, ms | 21.67 / 33.0 | 21.94 / 32.5 | 32.36 / 47.9 | 32.17 / 46.0 |
| z0 / z1: plots entering the view (PlotEnterView) | 29 / 184 | 28 / 183 | 32 / 182 | 32 / 186 |
| z0 / z1: `rt:LuaCall` crossings in the window | - | - | 44 / 24 | 745 / 2,419 |
| z1: composite, EXE's own time before the insertion, max / mean, ms | - | - | 31.2 / 18.5 | 30.7 / 18.9 |
| z1: composite, lockstep wait max / mean, ms | - | - | 16.1 / 9.4 | 14.4 / 8.8 |

- **The icons' Lua crosses as read in section 1:** with the icons on the product crosses about 13 more `rt:LuaCall` a
  plot that enters the view (17 `CalculateYield`; the pure-listed `IsRevealed`, `GetX`, `GetY` mostly answered by the
  mirror). The proxy's own totals (`proxy-lua-calls.tsv`): `Plot.CalculateYield` 55,203 calls on the UI channel at 3.2 us
  each server side.
- **LUA_MICRO (RenderOne's 2,630 DLL calls for 120 plots, 3 runs an arm):** stock 1-2 ms, product 11-18 ms: about
  0.1-0.15 ms a plot in the product against about 0.01 ms in stock (the Lua clock counts whole ms).
- **At a slow drag the frame time does not move with the icons, in either arm** (product on - off +0.08 ms at z0, -0.19 ms
  at z1; stock +0.06 / +0.27): 30-180 plots over 1.5 s is 2-12 plots a 100 ms tick, about 0.3-1.8 ms a tick in the
  product, inside the frame-to-frame spread of a 20-32 ms frame. The composite's split agrees (the EXE's own time and the
  wait unchanged).
- **`Events.ShowHexYield` fires in stock too** (218-395 a drag once the icons were on once, also in later "off" blocks):
  on this EXE build stock VP 5.5 cannot unregister the engine's manager either (`Exe.CanDisable...` answers
  `not_ui_thread` from the harness's state, so its value on the UI thread was not read); candidate 1.1 is not a
  product-only difference on build 4390913 (corrected 2026-12-06, was "26577625") `[L for the count]`; why stock does not unregister it on this build is not known (the reason written first, "the build is not in VP 5.5's table", was for 26577625 and is withdrawn).
- **The diagnostic block does not isolate CP's Lua:** `LuaEvents.PlotEnterView.RemoveAll()` from the harness's state
  returned true, yet 2,346 Lua crossings a drag remained; it is off by default from then on.
- Consequence for the series: a fast drag (0.3 s) was added to every block, because the product's cost grows with the
  plots entering in one tick (a fling or a jump brings dozens to hundreds in one tick: 100 plots = 10-15 ms in one frame).

### 5.2 The series (grade A: 6 interleaved launches an arm) `[L]`

Jobs `20261205-153511-e280` (sp), `-160101-c572` (ps), `-162409-02fa` (sp), `-164548-af88` (ps), `-170723-555f` (sp),
`-173001-954d` (ps), 2026-12-05 15:35-17:51, laptop `tb1-55` (EXE 4390913; corrected 2026-12-06, was "26577625"), each rc 0 and restored by hash (restore ok,
`dll_end_equal` true), one process at a time (`alone=True undisturbed=False`, foreign cores 0.20-0.23). Builds: stock =
the copy's VP 5.5 DLL; product = the 0.1b7 installer `132c61b1...` laid by itself. Save copy `C5226-LARGE-T200`
(`699e9bde...`; Large 87 x 59, turn 200, 980 units, 105 cities). Client 1914 x 1018, vsync off, uncapped, statistics and
AI logging as the copy has them (no AI turn is played). `job5242.py --csv --drags 4` at commit 69e6eaa6a: per launch
and zoom, blocks off on on off, each 4 slow (1.5 s) and 4 fast (0.3 s) drags of 40 % of the client width. Per launch
the mean over its 8 drags a state; n = 6 launches an arm; intervals are 95 %; "extra" = product (on - off) - stock
(on - off), Welch, with the smallest detectable difference (mdd). Tables: `F:/c5-64bit-work/5242/series/an.tsv` and
`an.json` (`an5242.py` over the six job folders).

| zoomed out (z1), fast drag, per drag | stock on - off | product on - off | extra (mdd) |
|---|---|---|---|
| EXE frame interval over the move, mean ms | +0.41 [-0.00, +0.83] | +0.93 [-0.25, +2.10] | +0.52 [-0.66, +1.69] (1.62) |
| EXE frame interval over the move, max ms | -0.83 [-4.41, +2.74] | +1.33 [-0.42, +3.09] | +2.17 [-1.47, +5.80] (5.02) |
| `rt:LuaCall` crossings (product: 41 off, 3,100 on) | - | **+3,059 [+2,527, +3,591]** | - |
| composite: EXE's own time before the insertion, max ms | - | **+5.69 [+3.21, +8.16]** (27.5 -> 33.2) | - |
| composite: EXE's own time, p90 / mean ms | - | **+2.71 [+0.91, +4.51] / +1.52 [+0.61, +2.42]** | - |
| composite: EXE frames over 20 ms | - | **+4.21 [+1.56, +6.85]** (14.2 -> 18.4) | - |
| composite: lockstep wait, mean ms | - | -0.29 [-0.67, +0.09] | - |
| composite: the server's CPU ms, max | - | -0.07 [-0.23, +0.08] | - |

| other cells (product on - off unless named) | value |
|---|---|
| z1 slow: `rt:LuaCall` crossings | +2,798 [+2,381, +3,215] (184 plots entering a drag: about 15 a plot) |
| z1 slow: EXE's own time mean / frames over 20 ms | +0.87 [-0.09, +1.84] / +7.69 [-0.34, +15.71] |
| z1 slow: frame interval mean, extra over stock | +0.20 [-1.42, +1.82] (mdd 2.21) |
| z0 (the load's zoom, 31 plots a drag): crossings slow / fast | +699 / +713 |
| z0 fast: EXE's own time p90; frame interval max, extra over stock | +0.55 [+0.02, +1.07]; +2.98 [+0.03, +5.92] (mdd 4.10) |
| z0 slow: every frame metric | within +-0.6 ms of zero |
| `Events.ShowHexYield` a drag, on - off, extra over stock | z0 +4.4 [-13.5, +22.3], z1 -1.4 [-9.8, +7.0]: the same in both arms |
| LUA_MICRO, 120 plots, RenderOne's 2,630 calls (n = 18 runs an arm) | stock 1.87 ms (sd 0.83), product 10.87 ms (sd 1.55): **+75 us a plot, +3.4 us a call** |
| LUA_MICRO, the 2,040 `CalculateYield` calls alone | stock 1.27 ms, product 7.60 ms: +3.1 us a call |

**What it shows:**
- **The cost is the EXE's own frame work: CP's yield-icon Lua crossing to the server**, about 15 `rt:LuaCall` for each
  plot that enters the view (17 `CalculateYield` less the mirror's hits), +75 us a plot on the laptop. It lands in the
  EXE's part of the frame (the composite's time before the insertion: max +5.7 ms, p90 +2.7 ms in the fast zoomed-out
  drags), not in the lockstep wait or the server's pass (both unchanged or slightly lower), and not in the engine's own
  yield manager (its `ShowHexYield` count is the same in stock, where the Lua's calls are in-process and cost +0.4 ms at
  most).
- **On the laptop it is small in the frame interval** (the extra over stock is +0.5 ms mean, +2.2 ms max, inside the
  series' detectable 1.6 / 5.0 ms) because the laptop's frames are 20-33 ms and part of the EXE's extra work fills time
  the frame would otherwise spend waiting for the server (the wait falls by 0.3-0.4 ms). It is concentrated: CameraView's
  10 Hz tick renders every newly visible plot in one frame, so a fling or a far jump zoomed out puts 50-100 plots
  (4-8 ms on the laptop) into single frames.
- **Why the reporter sees "a lot more" stutter** `[I]`: at about 145 fps (7 ms frames, their 2026-12-05 table on fork #18)
  a 4-8 ms extra in one frame every 100 ms during a scroll doubles that frame: a hitch ten times a second, where the
  laptop's 33 ms frames hide it. At 1440p and zoomed out (their view about 600 tiles) more plots enter a tick. Their
  per-crossing cost under Proton was not measured for Lua calls (0.65-0.72 us for engine calls,
  [proton-focus-hitch.md](proton-focus-hitch.md)); a Lua call here costs about 3.4 us more than stock on the laptop.
- Not verified: the reporter's own scroll speed and view; a 1440p client; any machine faster than the laptop; the
  per-tick frame (the hook's clock cannot tell which frame carries CameraView's tick).

## 6. Fix routes, sized (for the MC; none built)

Ranked by the series (2026-12-05): F2 + F3 remove most of the measured cost; F1 is not indicated on EXE 4390913 (corrected 2026-12-06, was "26577625").

- **F1 (not indicated by the series; kept for builds where stock does unregister), product only, small (about half a day):** the proxy answers `Exe.TryDisableEngineYieldIconManager` as upstream
  does on a known build: the build table's site of the interface's manager and of the EXE's own unregister function,
  checked against the expected bytes, then one call on the EXE's main thread; "unsupported_exe" with one log line
  otherwise. No code write (D228 allows calling the EXE's own behaviour; the address data of a build stays local where
  D202). Removes candidate 1.1's work if the series shows it costs.
- **F2, product only, about a day:** a plot's yields in one crossing. On the first `Plot.CalculateYield(plot, y, display)`
  of a plot the proxy fetches all 17 values with one call (a server-side batch that calls `CvPlot::calculateYield` for
  each) and answers the other 16 from the UI-Lua mirror under its epoch rule; needs a purity audit of `calculateYield`
  with `bDisplay = true`. Turns about 15 crossings a plot (measured) into about 3: expected about 75 -> 20 us a plot on
  the laptop (the `CalculateYield` part, +3.1 us x 17 = 53 us, becomes one crossing of about 5-8 us) `[I: from LUA_MICRO;
  to be measured with the same job, the product arm's on - off EXE time]`. Where it lives: `LuaCallImpl`
  (`proxy/src/proxy_lua.cpp` about 1172) on a mirror miss of the pure-listed `Plot.CalculateYield`, one new request that
  sweeps the yield argument over the `Yields` rows server side, each answer `LuaPut` under the same key form; the epoch
  rule unchanged (a plot's 17 calls come back to back in `RenderOne`).
- **F3, small:** audit and pure-list `Map.GetPlotByIndex` and `Game.GetActiveTeam` (repeats then answered locally).
- **Upstream-style alternative (not product-only):** a DLL Lua method returning all of a plot's yields at once, used by
  `YieldIconManager.lua`: the fork's DLL and Lua, the owner's yes (as 0918 was).

## 7. F2's purity audit of `Plot.CalculateYield(y, true)` (2026-12-05 18:2x, impl-5242, MC-B GO #31541) `[C]`

Source: the 0.1b7 DLL pin `35ed84e90` (fork repository), `CvPlot.cpp` 10198-11500 (`calculateNatureYield`,
`calculateReligionNatureYield`, `calculateReligionImprovementYield`, `calculateImprovementYield`, `calculatePlayerYield`,
`calculateYield` 11382, `calculateYieldFast` 11420) and `CvLuaPlot::lCalculateYield`. Method: every method called in that
range (178 names) classified by its header declaration (scratch helper F:/c5-64bit-work/5242/tools/constscan.py, not
committed); the bodies of the non-const ones read; the `mutable` members of the classes on the path and their writers read.

- `calculateYield` / `calculateYieldFast` are non-const but assign no member; the five `calculate*Yield` callees are const.
- The non-const callees are getters: `CvPlayerPolicies::GetNumericModifier` and `GetImprovementCultureChange` (array
  reads, a loop), `CvCityReligions::GetSecondaryReligionPantheonBelief` (reads, `GetReligionByAccumulatedPressure`),
  `CvTraitEntry::GetResourceYieldChangesFromGoldenAge(Cap)` (a member copy), `GC.get*Info` / `getNum*Infos`,
  `GetGameLeagues` / `GetGameReligions` (pointer getters). No random draw in the range.
- `mutable` members on the path are memo caches that hold the value they would compute: `CvGameReligions::m_religionIndex`
  (filled by `GetReligion`), `CvCity::m_GwYieldCache` (filled by `GetBaseYieldRateFromGreatWorksTimes100`),
  `CvPlayer::m_iNumUnitsSupplied*Cached`. `CvPlot`'s fresh-water / lake flags are written only by `updateWaterFlags` (not on
  this path); `CvCity::m_hGarrisonOverride` only by `OverrideGarrison` (combat).
- The answer depends on the active team / player (`bDisplay`); a change of the active player comes through EXE -> DLL
  calls that are impure crossings, so it moves the mirror's epoch.
- **Verdict: pure for the mirror's purposes (reads; memo fills change no answer).** Not a full transitive audit of every
  second-level callee: the mirror's verify mode over a live run (0 mismatches, MC-B's condition) is the empirical check.
  `Map.GetPlotByIndex` and `Game.GetActiveTeam` (F3) are not audited yet.
- Files F2 would touch (a search, 2026-12-05): `proxy/src/proxy_lua.cpp` (`LuaCallImpl`), `proxy/include/vp_wire.h`
  (a request beside `kRt_LuaCall`), `proxy/src/proxy_local.cpp/.h` (the Lua table's put), `proxy/model/lua-pure-bindings.tsv`
  and the derived purity data (`proxy/tools/derive_purity.py`, `gen_pure_list.py`, `test_purity.py`),
  `server/src/remote/srv_remote_lua.cpp`, `srv_remote.h`, `srv_rt.cpp` (the sweep handler), tests beside them
  (`proxy/tools/rt_tests/`, `server/tests/remote/`), `proxy/tools/calls_report.py` if it lists request kinds.

## 8. F2 step (b): what the product's UI-Lua mirror does today (2026-12-05 18:4x, impl-5242b, offline) `[C]` `[L]`

- **The product ships `lua_mirror=0`: the UI-Lua mirror only counts, it answers nothing.** The installer's `vpproxy.ini`
  (`tools/installer/build_installer.py` `VPPROXY_INI`) sets only `mode`, `fallback_dll`, `x64_dir`, `pack`; the proxy's
  default is `luaMirror(false)` (`proxy_rt_logic.cpp`), so `ProxyLocal::LuaMode()` is 1 (shadow). In the series' product
  runs `vpproxy.log` says "UI-Lua mirror shadow only (lua_mirror=0 ...)" and ends with "hits 0, would-hits 1,626"
  (job `20261205-153511-e280`, `out/product/vpproxy.log` line 4580) `[L]`. proxy-design.md 17.12 keeps it 0 until the
  pure list covers more calls.
- **Correction to 5.1 / 5.2's "less the mirror's hits":** no Lua call is answered locally in the product. The pure-listed
  `IsRevealed`, `GetX`, `GetY` of `RenderOne` have no repeats either (would-hits 0: each is asked once a plot). The
  average of about 15 crossings a plot entering the view is 22 for a revealed plot (`GetPlotByIndex`, `GetActiveTeam`,
  `IsRevealed`, 17 `CalculateYield`, `GetX`, `GetY`) and 3 for an unrevealed one (`RenderOne` returns after
  `IsRevealed`) `[C: YieldIconManager.lua 349-365]`.
- **The plots are keyable:** `Plot.IsRevealed` / `GetX` / `GetY` count as mirror candidates (4,689 / 5,247 / 5,247, as
  many as their calls in `proxy-lua-calls.tsv`) with fills = candidates: the plot instances of VP 5.5 (master form,
  issue 0314) pass `ArgsSimple`, and the server did not call the engine while serving them (1 tainted in the run) `[L]`.
- **Consequence for F2:** as planned in section 6 ("answers the other 16 from the UI-Lua mirror") it would change nothing
  in the product, because the mirror is in shadow mode there. F3 (pure-listing `GetPlotByIndex`, `GetActiveTeam`) also
  saves nothing in the product for the same reason (their repeats would only be answered with `lua_mirror=1`).
  Routes put to MC-B (PLAN, 5242 thread): the sweep's own entries answered whenever local answers are on (both mirror
  modes, under the Lua epoch rule, which shadow mode keeps exactly as mirror mode does); or `lua_mirror=1` in the
  product (a wider change); see the thread for the decision.
- **Decided (MC #31575/#31584 via MC-B #31576, 2026-12-05 18:1x):** route (A), behind its own D255 key `[Performance]
  PlotYieldsOneCrossing` (default 1 proposed; the owner's call at the merge). Route (B), `lua_mirror=1` in the product, is
  out. F3 not built (no effect while `lua_mirror=0`).

## 9. F2 as built: one crossing for a plot's yields (`kRt_LuaSweep`, 2026-12-05, impl-5242b, branch `task-5242-f2-build`) `[C]`

- **Wire** (`proxy/include/vp_wire.h`): `kRt_LuaSweep = 0xFFF00015` (the Lua family's numbers, written at the end of the
  proxy -> server list so a kind appended after `kRt_UiRecord` by another branch cannot collide). Args: the callee as
  `kRt_LuaCall`'s (a `kLCFunc` only), the swept argument's index, m values (f64, integers 0..63, m <= 64), the nargs word
  (phase bits as `kRt_LuaCall`'s), the arguments. Return: m, then m byte blocks, each exactly what `kRt_LuaCall`'s RETURN
  would be for that value (status 0 + results, or 1 + the Lua error).
- **Server** (`server/src/remote/srv_lua_sweep.*`, the loop, Lua-only, unit-tested alone; the case in
  `srv_remote_lua.cpp`): decodes the callee and arguments once as `kRt_LuaCall` does, the stale-instance guard once (a
  stale Unit/City argument answers nil for every value, as `kRt_LuaCall` would), then per value pushes the function and
  the arguments with the swept one replaced and runs the same protected call (`LuaPCall`); a Lua error in one value is
  that value's reply only. Each value is counted in `proxy-lua-calls.tsv` under the function's row (so the per-function
  DLL call counts stay comparable); the crossing itself is `kRt_LuaSweep`'s row in `proxy-calls.tsv`; `server-report.txt`
  has a line "Lua: N kRt_LuaSweep ... calls of the DLL function in them ...".
- **Proxy** (`proxy/src/proxy_lua.cpp`, `SweepCall`): the swept functions are a table (`kSweepFns`: only
  `Plot.CalculateYield`, argument 1 = the yield; the name must also be `pure` in the loaded purity.tsv). Each call whose
  swept argument is an integer 0..63 adds the value to the function's set (two 32-bit words). A miss sweeps only when
  the asked value is the set's smallest and the set holds two or more values (`vpw::LuaSweepTrigger`): the start of
  `RenderOne`'s loop. So the first plot teaches the set with single crossings, every later plot is one sweep + 16 local
  answers; a caller that asks one yield alone (UnitPanel, MapmakerUtilities) or a loop broken by an impure crossing
  crosses singly as before and never makes the server run 17 calls. Each scalar reply is stored under its own key (the
  call's encoded arguments with the swept one replaced) with the token taken before the crossing (the D30 bracket:
  Lua epoch, in-flight count, the server's engine word, exactly as a `kRt_LuaCall` fill). Hits of a swept function are
  answered in shadow mode too (`ProxyLocal::LuaGet(..., answered = true)` counts them as hits): in shadow mode the Lua
  epoch moves on every impure crossing and on none of the pure-listed ones, as in mirror mode, so an entry of the current
  Lua epoch is what the server would answer now. `local_verify=1` verifies every such hit with a single `kRt_LuaCall`
  (the existing path). A failed or malformed sweep switches sweeps off for the process with one LOUD line and the call
  crosses alone. vpproxy.log: "local: Lua sweeps (ticket 5242, PlotYieldsOneCrossing on): kRt_LuaSweep N over V values,
  kept K, answered here H, failed F".
- **Purity**: `Plot.CalculateYield` is a `pure` row of `proxy/model/lua-pure-bindings.tsv` with section 7's audit
  (`[cited at 35ed84e90]`: `CvLuaPlot.cpp:1802-1810`, `CvPlot.cpp:11382-11417`, `11420-11489`); `derive_purity.py
  --make-baseline` at 35ed84e90: 170 entries (140 method, 30 lua), 0 unresolved; the only entry added is this one.
  Any later change of a cited line or of a called function's definition drops the row at the next derivation (and with
  it the sweep: the function is no longer pure-listed).
- **Option**: `[Performance] PlotYieldsOneCrossing` (`options/`, id 56 on this branch; 0 = every call crosses alone).
- **Tests** (2026-12-05, workstation, `[L]`): `server/tests/remote/lua_sweep/test_lua_sweep.py` (the loop with a stand-in
  for CalculateYield: order, replies equal to the single calls, an error in one value, no results, two results, the
  first argument swept, refusals, 2,000 rounds without stack growth; the proxy's value set at x86: 44 checks) 20/20 with
  ASan, failing first at the missing source. Headless offline verify and the live verify run: below when run.
- **Live verify run, PASS** (2026-12-05 19:44-19:55, laptop `tb1-55`, EXE 4390913 (corrected 2026-12-06, was "26577625"), job `20261205-194330-eb19`,
  `perf/evidence/5242/job5242b.py --order v`, grant MC-B #31706) `[L]`: the 0.1b7 installer laid silently, then this
  branch's proxy (ec5651f4..., 8601965a9) and server.exe (50d933cc...) laid over it with `purity.tsv` + the
  `Plot.CalculateYield` line, VP64Options.ini `PlotYieldsOneCrossing = 1`, vpproxy.ini `local_verify=1 strict=1`; save
  copy `C5226-LARGE-T200` (Large, T200), icons off/on drags (slow and fast, both zooms, 4 a block). vpproxy.log:
  `kRt_LuaSweep 3444 over 58548 values, kept 58548, answered here 55104, failed 0`; `UI-Lua mirror (shadow): hits 55104
  ... verified 55104, LUA MISMATCHES 0`; no LOUD line; server-report.txt `4166 kRt_LuaSweep, 70822 calls of the DLL
  function` (0.11 s in all: about 27 us a sweep of 17 values server side). 16 local answers a sweep, as designed. Every
  laid file back by hash, the installer removed, the copy's DLL back.
- **Headless offline verify** (2026-12-05 21:3x-22:2x, workstation through quietlock, no rule A open, `[L]`):
  `run_proxy_game.py` Tiny 0-50 (`continents-tiny-fixed-seed`, release-5.5 databases), strict, `local_answers=1
  local_verify=1 test_slot_poll=4`, this build's server and proxy, `VP_PROXY_PURITY` = the derived purity.tsv (170
  rows, `F:/c5-64bit-work/5242/f2/purity`). First leg (display form only): `lua_mirror=1` PASS (2,859,829 sweep answers,
  4,060,117 Lua hits verified, 0 mismatches), `lua_mirror=0` PASS (2,859,829 verified, 0); but the negative
  `local_test=luastale` also PASSED (2.88 M stale answers, 0 mismatches): headless, the display form reads the active
  team's revealed state, which did not change on the leg's 64 sample plots over 50 turns. **The leg was given a second
  loop without the display flag (the owner's yields, as UnitPanel.lua asks)**; then `luastale` FAILS as it must (exit 6
  at `VERIFY MISMATCH Lua Plot.CalculateYield`, 43 s), and both positive legs PASS: `lua_mirror=0` 42,368 sweeps over
  720,245 values, 5,719,669 answered here, all verified, 0 mismatches; `lua_mirror=1` 6,919,957 Lua hits verified, 0.
  Lesson: a stale-answer negative test needs values that change in the run; check its power, not only its pass.
- **Other checks** (2026-12-05, `[L]`): `build_server.py --config release` OK (1,466 s, test_purity 98/98 inside),
  `test_options` 1,561/1,561 in both trees, `test_options_schema` 33/33, `test_proxy_rt.py` 245/245 (797 s),
  `test_lua_sweep.py` 22/22 with ASan.

## 10. F2's laptop series: crossings down two thirds, no frame-time gain (2026-12-05, grade A on crossings) `[L]`

Jobs (laptop `tb1-55`, EXE 4390913 (corrected 2026-12-06, was "26577625"), grant MC-B #31706, `perf/evidence/5242/series5242b.sh`, `job5242b.py --order ny|yn
--csv --drags 4`): `20261205-195646-72a9`, `-201848-f03f`, `-204059-d6dd`, `-210348-b0ff`, `-212657-2593`,
`-214953-b8d9`, 19:56-22:12, each rc 0, alone, every laid file back by hash, the installer removed, the copy's DLL back.
Both arms are this branch's build (8601965a9) over 0.1b7; n = `PlotYieldsOneCrossing = 0`, y = `1`. Save copy
`C5226-LARGE-T200`. n = 6 launches an arm. Tables: `F:/c5-64bit-work/5242/f2/series/an.tsv` / `an.json`
(`an5242.py --arms sweepoff,sweepon`; columns "stock" = sweep off, "product" = sweep on).

| per drag, icons on - off (paired by launch) | sweep off | sweep on | on - off difference [95 %] (mdd) |
|---|---|---|---|
| z1 fast: Lua crossings | +2,982 | +998 | **-2,019 [-2,935, -1,103]** |
| z1 slow: Lua crossings | +2,479 | +860 | **-1,619 [-2,051, -1,187]** |
| z0 fast / slow: Lua crossings | +690 / +652 | +196 / +192 | -494 / -460 (both significant) |
| z1 fast: EXE's own time before the insertion, max ms | +8.90 | +7.90 | -1.00 [-4.81, +2.81] (5.32) |
| z1 fast: the same, mean / p90 ms | +2.27 / +3.98 | +1.48 / +2.22 | -0.79 [-1.86, +0.28] / -1.76 [-4.00, +0.48] |
| z1 fast: EXE frames over 20 ms | +5.17 | +2.90 | -2.27 [-5.14, +0.60] (3.99) |
| z1 fast: frame interval over the move, mean / max ms | +1.58 / +3.17 | +0.78 / +2.60 | -0.80 [-2.06, +0.47] / -0.56 |
| LUA_MICRO, 120 plots (n = 18 runs an arm): RenderOne / its CalculateYield ms | 16.50 / 13.28 | 12.72 / 8.28 | - |

- The sweep cuts the icons' Lua crossings by about two thirds, as designed (a revealed plot 22 -> 6).
- **The EXE's frame time does not fall significantly** (every interval holds 0; the absolute icons-on max is 34.95 ms
  off, 35.20 ms on). LUA_MICRO says why `[I]`: with the sweep OFF the icons' Lua costs 16.50 ms per 120 plots against
  0.1b7's 10.67 ms in section 5.2's series (same laptop, save and day; the arms differ only in this branch's proxy and
  server.exe and the pure-listing), i.e. about +2.8 us a `CalculateYield` call; with the sweep ON 12.72 ms, still above
  0.1b7. Pure-listing makes every call a UI-Lua mirror candidate, and in the product's shadow mode
  (`lua_mirror=0`) every candidate pays the mirror's key encoding (`LuaKey`), `LuaBegin` and a locked insert into a
  `std::map<std::string>` of up to 200,000 entries; the sweep's local answers pay the same key and a lookup in that map.
  So the local answers cost about what the crossings they replace saved. Not yet profiled on the proxy side.
- **General finding `[I]`:** the product's shadow-mode Lua mirror charges every call of the 29 other pure-listed Lua
  functions that key-and-store work for counters only (would-hits). Its cost per call is the +2.8 us above, if the
  reading holds.
- **Next (F2b, recommended to MC-B 22:3x):** a lean cache for swept functions (per function, instance pointer and a small
  key of the other arguments, an array of the 64 values with the Lua epoch token; no string key, no global map, no
  shadow fill), and the shadow mode's key/fill work skipped when `lua_mirror=0` unless counters are asked for; then the
  same series. Until then `PlotYieldsOneCrossing` gives fewer crossings but no measured frame gain.

## 11. F2b: a lean cache for the swept functions, and no shadow key work (2026-12-06, impl-5242c, branch `task-5242-f2b`) `[C]`

Ticket 5242 v2 (MC #31943): F2b on F2's branch, accepted only with a significant frame gain in section 10's series form
(arms n = `PlotYieldsOneCrossing = 0` against y = `1` on this build, MC-B #32046) and the live verify at 0 mismatches;
the key's default 0 until the owner's word. PLAN #32039, GO #32046. Proxy only; the server and the wire are F2's.

- **The lean cache** (`proxy/include/vp_wire.h` `LuaLean*`, pure functions; `proxy/src/proxy_lua.cpp` `LeanKeyOf`,
  `SweptCall`, `SweepCall`): a call of a swept function is "lean" when argument 0 is an instance, the swept argument an
  integer 0..63 and every other argument nil or a boolean (`Plot.CalculateYield(y)` and `(y, true)` both are). Its key
  is (function id, the instance's **token**, a small key: nargs + 2 bits an argument). The token is the instance
  table's `__instance` light userdata (or a master-form instance's token): one token per (type name, server pointer)
  for the process's life, never reused, so the key needs no `TokenLookup` (a `LuaLock` and a `std::string` copy in
  `LuaKey`'s encoding), no string and no map. Each thread holds, per swept function, 4 entries (round robin) of 64 reply
  blocks of at most 32 bytes (the exact `kRt_LuaCall` reply bytes: a number reply is 20) with a presence mask and the
  Lua epoch they were read in; about 8.5 KB a thread (`__declspec(thread)`, as proxy_local's per-thread state).
- **Hit** (in both mirror modes, as F2): the value's bit is held, `ProxyLocal::LuaNow` says nothing impure is in flight
  and no generation change runs (LuaGet's condition) and the entry's epoch is the Lua epoch now (any epoch under
  `local_test=luastale`). Counted as a UI-Lua hit (`LuaAnswered`) and in the sweep line; `local_verify=1` re-asks it
  with one `kRt_LuaCall` and compares the bytes, as before. **Fill**: the sweep's replies, or a single crossing's,
  are kept only when `ProxyLocal::LuaKeep(t)` passes LuaPut's checks (the Lua epoch and in-flight count as at the
  token, the engine word unchanged: else counted as "not kept", no generation change); an entry of another epoch is
  emptied before it takes new values. A swept call that is not lean crosses as a plain pure-listed call (counted:
  "calls not held by the lean key" in the sweep line). The swept functions never touch `g_luaMirror` now.
- **The shadow skip** (`LuaCallImpl`): with `lua_mirror=0` a pure-listed call no longer builds its key, looks up or
  fills the mirror (they only counted would-hits) unless `local_verify=1`; it still crosses with the shadow discount
  (`LuaShadowMarkNext`/`End`), so the Lua epoch, which the sweep's answers rely on, moves exactly as before. Effect on
  readers: product runs log would-hits 0 and `calls_report.py`'s `would_hit` column stays empty;
  `perf/evidence/5043/analyze5043.py` needs a `local_verify=1` run for its would-hit figures. F2's `LuaGet(...,
  answered)` flag is gone again (LuaGet is main's).
- **Offline test** (2026-12-06 00:5x, workstation, no rule A open, light): `server/tests/remote/lua_sweep/test_lua_sweep.py
  --out C:/c5-64bit-work/5242c/t-sweep --stubs <keep 8459e414d deps>/stubs --src <keep 8459e414d src>` 10/10; the x86
  unit `sweep_values_unit` 101/101 checks (the small key, find, get by epoch and under luastale, too-long replies, the
  high word, same-epoch keep, later-epoch emptying, round-robin replacement) `[L]`.
- **The key** (2026-12-06, the branch tip's KEY commit, as F2's): `[Performance] PlotYieldsOneCrossing` is **id 57** on
  this branch (main's 5260 took 56 for `ProtonDescriptorHeapOff`; the id is re-taken at the merge) with **default 0**
  until the owner's word (MC #31943). `test_options` 1583/1584 in both trees (the one `TestDescribeExtra` failure main
  also has), `test_options_schema` 34/34 `[L]`. Section 9's "id 56, default 1 proposed" is replaced by this.
- Built, verified and measured in section 12 (2026-12-06, impl-5242d). (Was: "Not yet: the release build ..., the
  live verify job and the series.")

## 12. F2b built, verified and measured on oldpc (2026-12-06, impl-5242d, branch `task-5242-f2c`) `[L]`

- **Build** (workstation, through `quietlock.py run` at below-normal priority, no LTO): `server/build_server.py --src
  <pin>/src --deps <pin>/deps --config release --offline --out C:/c5-64bit-work/5242d/srv`, the pin 35ed84e90's source
  and release deps copied once from F2's `f2/pin` (904 MB, 3,581 files). **The first build failed at the proxy**: F2b's
  lean key named a variable `small`, which the Windows SDK's `rpcndr.h` defines as a macro (`#define small char`), so
  every unit that includes `windows.h` before `vp_wire.h` failed (3 units: `proxy_brief_movement.cpp`,
  `proxy_budget.cpp`, `proxy_guard.cpp`). The x86 unit test `sweep_values_unit` had not caught it because it does not
  include `windows.h`. Renamed to `skey` (commit 68b3d79c7). **Lesson:** a new identifier in a header the proxy shares
  must avoid the SDK's macro names (`small`, `near`, `far`, `min`, `max`, `interface`). The section 11 test only
  compiled `vp_wire.h` through its own unit, so it could not catch this; only the proxy build does.
  Second build OK in 357 s (`test_purity` 98/98 inside): server.exe `a90b9aea...`, proxy `e110c6e3...` (the tree of
  68b3d79c7; built from the working tree before that commit, so `vp_build_info.h` says 0a9e7a2df dirty). After the
  fix: `test_lua_sweep` 10/10, `test_options` 1,584/1,584 in x86 and x64, `test_options_schema` 34/34.
- **Machine.** MC-B granted **oldpc**, not the laptop (#32321: the laptop was held for the 5264 hotfix checks).
  oldpc's `tb1-55` runs **EXE build 4390913** (vpproxy.log: `exe build: build 4390913 (stamp 0x546CD0A8, SizeOfImage
  0x06519000): known and supported`). **So does the laptop's `tb1-55`**: F2's series (section 10), the first series
  (section 5) and this ticket's laptop series (12.2) all log build 4390913, with the same EXE file hash on the laptop
  (`ba0c491b...`) as on 2026-12-05. Sections 5-10 named "26577625" and are corrected. oldpc's EXE file differs
  (`d2ccb491...`) but reports the same build. Both arms n and y run on one machine, so the comparison between them
  holds. oldpc's absolute numbers are not comparable with the laptop's.
- **Autosaves** (MC-B #32321): `job5242b.py` now copies the instance's `ModdedSaves/single/auto` and
  `Saves/single/auto` before a job and puts them back after, checked by hash. Files the job added move to the job's
  `OUT/auto-added`, and changed or missing files come back from the copy; the job exits 8 if the folders do not match.
  The record is `autosaves5242b.json`. Two hermetic tests: `test_job5242b.py` 9/9.
- **Live verify, PASS** (job `20261206-035134-4fd8`, oldpc `tb1-55`, 03:54-04:06, rc 0, quiet and alone, grant
  MC-B #32321; `job5242b.py --order v`: `PlotYieldsOneCrossing = 1`, `local_verify=1 strict=1`, save copy
  `C5226-LARGE-T200` = `HI-KIT-MEDIEVAL-LARGE-55-T200` 699e9bde..., the 0.1b7 installer 132c61b1... laid first).
  vpproxy.log: `kRt_LuaSweep 2706 over 46002 values, kept 46002, answered here 43296, failed 0; calls not held by the
  lean key (crossed alone) 0`; `UI-Lua mirror (shadow): hits 43296 ... verified 43296, LUA MISMATCHES 0`; no LOUD
  line. server-report.txt: `3429 kRt_LuaSweep, 58293 calls of the DLL function in them, 0 answered nil for a stale
  argument`. As in F2, the server counts more sweeps than the proxy's last log line (3,429 against 2,706). The
  likely reason `[I]` is that the proxy writes that line at its last report (589 s into the process), and the game
  kept making crossings until it stopped. Every laid file was back by hash, the installer removed (rc 0), and the 22 autosaves were unchanged.

### 12.1 The oldpc series (grade A for crossings and LUA_MICRO; no frame-time effect to measure there) `[L]`

Jobs (oldpc `tb1-55`, EXE 4390913, grant MC-B #32321, `series5242b.sh` with `HOST=oldpc`, `job5242b.py --order
ny|yn --csv --drags 4`): `20261206-040823-8e10`, `-043649-02e0`, `-050139-7ec5`, `-060539-f7bf`, `-062958-d91e`,
`-065433-f380`, 04:09-07:18. The series paused 05:26-06:05 between jobs 3 and 4 for another team's oldpc job (MC-B
#32415). Each job carries one launch of each arm, so the pause cannot bias the pairs. Each job ran rc 0, quiet and
alone (the testbed's `alone=True`, foreign cores 0.20-0.24), every laid file was back by hash and the autosaves were
equal in all six. Both arms are this build (section 12) over 0.1b7; n = `PlotYieldsOneCrossing = 0`, y = `1`; n = 6
launches an arm. Tables: `C:/c5-64bit-work/5242d/series/an.tsv` / `an.json` (`an5242.py --arms sweepoff,sweepon`;
columns "stock" = sweep off, "product" = sweep on).

| per drag, icons on - off (paired by launch) | sweep off | sweep on | on - off difference [95 %] (mdd) |
|---|---|---|---|
| z1 fast: Lua crossings | +2,343 | +797 | **-1,547 [-1,812, -1,281]** |
| z1 slow: Lua crossings | +2,293 | +690 | **-1,603 [-1,853, -1,353]** |
| z0 fast / slow: Lua crossings | +656 / +656 | +211 / +235 | **-445 / -421** (both significant) |
| z1 fast: EXE's own time before the insertion, max ms | +0.54 [-1.10, +2.19] | +1.65 | +1.11 [-1.03, +3.25] (2.99) |
| z1 fast: the same, mean / p90 ms | +0.28 / +0.42 | +0.54 / +0.66 | +0.26 [-0.18, +0.69] / +0.24 [-0.54, +1.03] |
| z1 slow: the same, max ms | -0.40 | +2.37 | +2.77 [-0.15, +5.70] (4.07) |
| z0 slow: the same, max ms | +1.48 | -0.46 | -1.94 [-3.65, -0.22] (2.36) |
| z1 fast: frame interval over the move, mean / max ms | +0.09 / -0.29 | +0.39 / +0.62 | +0.30 / +0.92 (both hold 0) |
| LUA_MICRO, 120 plots (18 runs an arm): RenderOne ms | 8.28 (sd 2.05) | 3.78 (sd 0.88) | **-4.50 [-5.53, -3.47]** |
| LUA_MICRO: its 17 CalculateYield calls a plot, ms | 6.17 (sd 1.79) | 1.83 (sd 0.51) | **-4.33 [-5.19, -3.47]** |

- **F2b works as designed.** It cuts the icons' crossings by about two thirds, as F2 did. Unlike F2 it also cuts their
  Lua time: RenderOne 8.28 -> 3.78 ms per 120 plots (-54 %), and CalculateYield 6.17 -> 1.83 ms (-70 %). F2 on the
  laptop had only gone from 16.50 to 12.72 ms (-23 %; section 10). So section 10's reading holds: the local answers'
  cost was the mirror's key and map work, and the lean cache removes it.
- **No frame-time gain on oldpc, because there is nothing to remove there.** With the sweep off, the icons add no
  significant frame time on oldpc. z1 fast EXE max +0.54 [-1.10, +2.19] and mean +0.28 [-0.13, +0.69], against
  +8.90 / +2.27 ms on the laptop in section 10. oldpc's frames are about 9 ms (z0) and 16 ms (z1), and the icons' Lua
  is about 8 ms per 120 plots spread over the 10 Hz ticks, so it hides in frame time the EXE spends anyway `[I]`. One interval of about 40 clears 0
  (z0 slow max -1.94); at 95 % one is expected by chance, so it is not counted as a gain.
- **Machine note:** a fast machine is the wrong place to test a fix for a cost it does not show. The laptop series
  (MC-B #32455) is the acceptance form; see 12.2.

### 12.2 The laptop series: the acceptance form, and no significant frame gain (grade A) `[L]`

Jobs (laptop `tb1-55`, EXE 4390913, EXE file `ba0c491b...` as on 2026-12-05, grant MC-B #32455, `series5242b.sh`
with `HOST=laptop`, the same build and arms as 12.1): `20261206-071540-b21d`, `-073754-80d5`, `-080010-fb7d`,
`-082202-2fd8`, `-084440-9f24`, `-090646-c0fd`, 07:16-09:28. Each ran rc 0, quiet and alone (foreign cores 0.21-0.24),
every laid file was back by hash and the 26 autosaves were equal in all six. n = 6 launches an arm. Tables:
`C:/c5-64bit-work/5242d/lap/an.tsv` / `an.json`.

| per drag, icons on - off (paired by launch) | sweep off | sweep on | on - off difference [95 %] (mdd) |
|---|---|---|---|
| z1 fast: Lua crossings | +3,267 | +923 | **-2,344 [-3,266, -1,422]** |
| z1 slow: Lua crossings | +2,841 | +852 | **-1,989 [-2,595, -1,384]** |
| z0 fast / slow: Lua crossings | +678 / +671 | +194 / +204 | **-484 / -467** (both significant) |
| z1 fast: EXE's own time before the insertion, max ms | +5.60 [+0.84, +10.37] | +3.92 [+2.95, +4.89] | -1.68 [-6.45, +3.08] (6.49) |
| z1 fast: the same, mean / p90 ms | +1.40 / +2.50 | +1.28 / +1.98 | -0.12 [-1.26, +1.03] / -0.53 [-2.82, +1.76] |
| z1 fast: EXE frames over 20 ms | +2.44 | +4.08 | +1.65 [-1.43, +4.72] (4.29) |
| z1 slow: EXE time max / mean ms | +2.49 / +0.93 | +0.53 / +0.65 | -1.96 [-6.31, +2.38] / -0.29 [-1.40, +0.83] |
| z0 slow: EXE time max ms | +1.20 | -1.98 | -3.18 [-6.35, -0.01] (4.42) |
| z1 fast: frame interval over the move, mean / max ms | +0.62 / +1.00 | +0.52 / -0.08 | -0.10 / -1.08 (both hold 0) |
| LUA_MICRO, 120 plots (18 runs an arm): RenderOne ms | 12.39 (sd 2.30) | 6.94 (sd 1.39) | **-5.44 [-6.69, -4.20]** |
| LUA_MICRO: its CalculateYield calls, ms | 9.00 (sd 2.66) | 3.33 (sd 0.84) | **-5.67 [-6.95, -4.38]** |

- **Result: F2b gives no significant frame-time gain on the laptop.** This is the acceptance metric (MC #31943, the
  EXE's frame time in F2's series form, grade A). Every z1 interval holds 0. The point estimates lean the right way
  (z1 fast max -1.68, z1 slow max -1.96), but within noise. z0 slow max -3.18 [-6.35, -0.01] is the only interval
  clear of 0 among about 40 metrics, which is what chance gives at 95 %. The frame interval shows nothing. **Ticket
  5242's F2b is not accepted under its bar.**
- **What F2b does, grade A:** the icons' crossings fall by about 72 % (z1 fast +3,267 -> +923 a drag) and their Lua
  time by 44 % (RenderOne 12.39 -> 6.94 ms per 120 plots; CalculateYield 9.00 -> 3.33 ms, -63 %). F2 on the same
  laptop, build and save had gone only from 16.50 to 12.72 ms (section 10). LUA_MICRO against 0.1b7 is given for
  information only (MC-B #32046): 0.1b7 measured 10.67 ms in section 5.2's series and the 32-bit game 1.87 ms, so F2b
  with the key on (6.94 ms) is below 0.1b7, still about 3.7 times stock's cost.
- **Why the frames do not move (the cost model) `[I]`:** with the sweep off, the icons cost the laptop +5.6 ms on the
  worst frame of a fast zoomed-out drag and +1.4 ms on the mean. F2b removes about half of the icons' Lua time, about
  45 us of the ~100 us a revealed plot cost. A fast drag at z1 brings about 60 plots into view in a 100 ms tick, which
  is about 2.7 ms saved in that tick's frame. That is below the 6.5 ms this series can detect on the max (sd of the
  paired difference about 4 ms), so the series could not show it. With the sweep on the icons still cost +3.9 ms on
  the max: the rest of the icons' Lua (RenderOne's own work, `GetPlotByIndex`, `IsRevealed`, `GetX`/`GetY` crossings)
  and the EXE's own work for the icon anchors, which the sweep does not touch.
- **Power:** detecting a 3 ms gain on the max at this spread needs about (6.5 / 3)^2 x 6, about 28 launches an arm
  (about 14 h of laptop time). A more sensitive metric (the frame that contains the icon tick, not the drag's max)
  would cut that but needs a meas5242 change. Neither has been done.
- **Recommendation (for the MC):** keep F2b behind `[Performance] PlotYieldsOneCrossing` at default 0. Either do not
  merge it (the bar is not met), or merge it as a measured CPU saving with no frame claim (its options text now says
  "less processor time; a smoother scroll was not measured"). The reporter's case (fork #18: Proton, about 7 ms
  frames) is where 2-3 ms on a tick frame would show, but no such machine has been measured.
