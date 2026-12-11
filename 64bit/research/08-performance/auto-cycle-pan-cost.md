# The camera pan of the auto unit cycle: where its time goes (ticket 0904, epic 0686)

Written 2026-11-29 from 02:30 EST by impl-0904 (account B, branch `task-0904-auto-cycle-pan-cost`). Marks: `[C]` read in
the code, `[L]` measured live, `[I]` inferred. Times are EST. **Current state: section 1, with fix 1 measured in
section 8 (ticket 0917, 2026-11-29): the sort's memoisation takes 17.9 ms [13.4, 22.5] off the auto pan's first frame,
+19.3 ms over stock remain (mostly fix 2's action loop); fix 2 measured in section 9 (ticket 0918, 2026-11-29): the
unit panel's actions through one Game.CanHandleActions take another 10.4 ms [7.0, 13.8] off it (65.8 -> 46.7 -> 36.4 ms
from the release through 0917 to 0918), not shipped (needs the fork DLL and the owner's yes).** (Corrected 2026-12-04,
impl-5226: 0918 shipped in beta 6 by ticket 0981, D341.) **Section 10 (ticket 5226, 2026-12-04): the WHOLE pan frame by
frame on those series: after the first frame the product's glide has about 4 intervals over 25 ms a pan against stock's
0.5; most middle-of-glide hitches are the server merging the forest's Tree_Shadow decals into a new whole decal set on
the render thread in front of the camera's frame (about 2.45 merges a pan, P(slow) 0.75 with one against 0.04 without).**
**Section 13 (ticket 5243, 2026-12-06): the tree shadows' 0.3-1 s lag is the idle re-bake after a plot's FIRST build in
a view (89 % of the lagging changes; p50 373 ms, the merge 7-9 ms); fixed offline by making every record's decal ahead
(`render_forest_shadow_ahead`, default 1 proposed), which also removes the pans' forest merges.**

The owner's report (2026-11-29 01:2x): "camera panning performance seems particularly bad on the 'auto unit selection
advance' option that automatically pans the camera to the next unit." Related: 0748/0738 (pan start), 0749/0822 (the
idle bakes after a load), 0659/0663 (far camera jumps), 0882/0899 (post-load bakes), frame-rate-phase2.md (epic 0686).

## 1. Answer

- **Reproduced, grade A** `[L]` (laptop, 6 interleaved stock/product launch pairs, 2026-11-29 03:05-04:54, the 0.1b5h2
  release installer's own layout, huge T350, 78 auto pans an arm): every pan the auto unit cycle makes **starts with one
  long frame in the product: 66.7 ms against stock's 29.3 ms, +37.4 ms [+32.9, +42.0]** (per-launch means, n = 6 an arm,
  smallest detectable 6.2 ms). The rest of the pan is also slower (longest later interval +13.5 ms [+12.4, +14.6], 54.2
  against 70.2 frames a second), and the glide lasts longer (868 against 679 ms) because it is counted in frames `[I]`.
- **A manual drag of the same screen vector has no such frame** (first interval +1.4 ms [-1.5, +4.3]); it shows only the
  product's general frame deficit (48.1 against 58.0 frames a second, the known epic 0686 gap). So the "particularly
  bad" pans are the selection, not the camera.
- **Where the time goes** `[L, C]`: in that one EXE frame the unit panel's Lua (VP's EUI `UnitPanel.lua`) runs three
  loops for the new selection, and in the product every DLL call they make crosses to the server: about 8,000 more Lua
  calls than a drag's window and 5,300 more engine calls back (four per `Game.CanHandleAction`). Timed alone (4.3,
  n = 15 an arm): the unit list's distance sort **31.5 against 4.7 ms**, the action loop (553 `CanHandleAction`)
  **16.4 against 4.5 ms**, the promotions loop 8.0 against 6.5 ms. The composite's split agrees: the EXE's own work
  before the insertion peaks at 56.5 ms in an auto pan's window against 19.5 in a drag's; the server's pass (22.6
  against 18.6 ms max) and the lockstep wait (15.8 against 9.1 ms max) are not that frame.
- **The fix, named** (section 5): first, compute each unit's distance once in the unit list's sort (Lua only: the
  memoised pattern measured 1.1 ms in the product instead of 31.5); second, `Game.CanHandleAction`'s four engine calls
  back (a batch Lua call in the DLL, or a product-only answer of three of them in the server). Together about 39 of the
  40 ms the loops cost over stock; what remains of the pan's deficit is epic 0686's general frame gap and the long
  glides' plot queries.

## 2. What the game does when a unit's moves end with the auto unit cycle on `[C]`

- The option is the player's "auto unit cycle" (`UserSettings.ini [InterfaceSettings] AutoUnitCycle`, Lua
  `OptionsManager.Get/SetAutoUnitCycle_Cached`). The DLL asks the EXE for it through `DoAutoUnitCycle()`.
- When the selected unit can no longer be selected (its moves used, a skip, a fortify, its death), the DLL sets the
  EXE's cycle counter (`setCycleSelectionCounter(1)`, `CvUnit.cpp`). The EXE then calls the DLL's
  `CvGame::updateSelectionList` (`CvGame.cpp` 2016-2057). With the option on, that calls `cycleUnits(true)`, which
  selects the next unit (`selectUnit`) and calls the EXE's `lookAtSelectionPlot()` (`CvGame.cpp` about 2650). The EXE
  moves its camera from where it is to the new selection.
- In the product the DLL runs in the server, so each of these calls (`DoAutoUnitCycle`, `GetHeadSelectedUnit`,
  `selectUnit`'s interface calls, `lookAtSelectionPlot`) crosses the process boundary. The new selection also makes
  the EXE's Lua (the unit panel, the plot help, EUI's panels) ask the DLL about the new unit; each such call crosses too
  unless the proxy answers it locally.
- The camera's move itself is the EXE's. Its controller update moves the camera toward its target (camera-and-picking.md
  2, the controller update "glide"); the server draws each EXE frame's camera under exact lockstep (D242).

## 3. The method (both arms alike) `[C: the scripts]`

`perf/evidence/0904/job0904.py` (one headed testbed job = one stock launch and one product launch on the same copy,
after job0867.py) and `meas0904.py` (the measurement):
- **Builds.** Stock: the copy's own VP 5.5 32-bit DLL. Product: the 0.1b5h2 release installer
  (`VP64-Patch-0.1b5h2-for-VP5.5.exe`, SHA-256 `366edec2...`), laid by itself on the copy with its own options, after
  `provision.py set-dll` VP 5.5's own DLL (the player's state).
- **Game.** Laptop copy `tb1-55` (VP 5.5, EXE 4390913), save `VP55-HUGE_0350-B` (huge, turn 350), CP + VP + EUI,
  windowed 1920 x 1080 requested, vsync off, no harness cap, quick movement and combat on.
- **The stimulus.** Per cycle, the head selected unit A gets the "skip turn" action (`Game.HandleAction` of the
  `MISSION_SKIP` action, as the unit panel's button). The game's own path then selects the next unit B and pans to it.
  When fewer units are ready than cycles, waiting units with moves left are woken first (`COMMAND_WAKE`, a test copy;
  nothing is saved).
- **The comparator.** A left-button drag by the same screen vector (A's plot centre, read by the EXE's camera, to the
  client's centre: the ground follows the cursor, so the camera travels the same ground vector back toward A), over
  `--drag-ms`.
- **Instruments, both arms.** `server/evidence/0748/cam0748.py` (read only: one row per EXE frame with a new camera,
  QPC); the Lua frame hook (`Events.LocalMachineAppUpdate`, `os.clock()` of every EXE frame); meas0867's load sampler.
  **Product only:** the composite's lockstep CSV (`lockstep_csv=1`), the server's `pass long:` lines (TEST ONLY
  `render_pass_long_ms=8`), and a labelled proxy snapshot around each stimulus (`vpproxy-snapshot-methods.tsv`: the
  calls crossed and answered locally per method).
- **Analysis.** `perf/evidence/0904/an0904.py`: per stimulus the latency to the first camera change, the move's
  duration, frames, fps, longest gap, the intervals over 50 ms, the travel; per arm and kind the statistics; product -
  stock and auto - drag with Welch intervals.

## 4. Results

### 4.1 The exploratory pair (job `20261129-024530-1cf5`, 2026-11-29 02:47-03:01, grade C: one launch an arm) `[L]`

Laptop `tb1-55`, order stock then product, 12 skips an arm (`--cycles 12 --csv --pass-long-ms 8`), rc 0, every file
back by hash. Load: `alone=True undisturbed=False foreign_cores=0.292`. Client 3825 x 2087. The scene: turn 350, map 128 x
80, 764 units, 118 cities; the active player has 68 units, 45 of them ready to select. Of the 12 skips, 9 moved the
camera by 112-3,321 world units (plot distances 2-58); 3 selected a unit on the same plot. The same 9 pans in both arms:
travel 1,030.5 against 1,030.6 world units (mean). Means over the 9 pans (an0904.py; camera frames = cam0748's
view-matrix rows):

| metric | stock auto | product auto | product - stock (95 %) | stock drag | product drag | product - stock |
|---|---|---|---|---|---|---|
| first camera interval of the move, ms | **27.6** | **67.6** | **+40.0 [+29.7, +50.3]** | 13.3 | 18.0 | +4.7 [+0.4, +9.0] |
| longest later interval, ms | 20.2 | 38.6 | +18.4 [+8.6, +28.2] | 59.3 | 59.3 | +0.1 [-56, +56] |
| frames a second after the first | 71.8 | 48.7 | -23.1 [-33.1, -13.1] | 58.7 | 48.7 | -10.0 [-31, +11] |
| move duration, ms | 695 | 973 | +278 [+3, +552] | 892 | 968 | +76 |
| camera frames in the move | 49.1 | 45.0 | -4.1 [-16.5, +8.3] | 48.4 | 42.1 | -6.3 |
| EXE frames over 50 ms in the 3 s (Lua hook) | 0 | 1.33 | | 0 | 0 | |

- **The cost is one frame at the start of each auto pan.** In every one of the 9 product pans the camera's second frame
  came 46-84 ms after its first; in stock 23-35 ms. The composite's CSV puts the EXE's own work before the insertion
  (`ins - pub`) at 36-79 ms in the present 37-80 ms after the move's first frame: the EXE's main thread, not the server
  (the server's pass in those windows: 14.2 ms mean, 24.3 ms max; the insertion wait 5.2 ms mean).
- **It is the selection, not the camera.** The drag of the same screen vector shows no long first frame in either arm
  (+4.7 ms) and the same longest interval (59.3 against 59.3 ms; the drags' own hitches are the posted drag's, both arms).
- **What runs in that frame: the unit panel's Lua, every call crossing to the server** (the proxy's labelled snapshots,
  pre<i> -> cyc<i> against prd<i> -> drg<i>):
  - an auto stimulus crossed 9,205 `rt:LuaCall` (UI Lua -> the DLL in the server) against 1,286 for a drag, which is
    8,400 more for about 200 frames;
  - the server served 6,339 engine calls back to the EXE against 1,136; the extra are four a call of
    `Game.CanHandleAction`: `GetHeadSelectedUnit` 1,090, `shiftKey` 1,081, `isCitySelection` 1,081,
    `CanDoInterfaceMode` 1,060, plus `Push(int)` 642 and `CallTestAll` 210 (the Lua hooks VP raises);
  - the run's Lua totals (`proxy-lua-calls.tsv`, the server's time per call): `Game.CanHandleAction` 15,688 calls, about
    1,300 a selection, **18.6 us each** (24 ms a selection); `Unit.IsHasPromotion` 13,605, `Unit.GetX`/`GetY` 13,160
    each, `Player.GetUnitByID` 12,522, `Map.PlotDistance` 11,947 (about 1,000-1,100 a selection each `[I: the totals
    / 12; the rest and drag windows make about 4 Lua calls a frame]`).
- **The Lua that makes them** `[C: VP 5.5's "(3a) VP - EUI Compatibility Files/LUA/UnitPanel.lua", read only]`:
  - `UpdateUnitActions` loops over every row of `GameInfoActions` and calls `Game.CanHandleAction(actionID, plot,
    true)` for each visible one, then again with `false` for those shown. `CvGame::canHandleAction` asks the EXE
    `shiftKey()`, `isCitySelection()`, `GetHeadSelectedUnit()` and `CanDoInterfaceMode()` each time (`CvGame.cpp`
    3190-), so in the product one action costs one crossing out and four back;
  - `UpdateDisplayNow`, when the selected unit changed: `Controls.UnitStack:SortChildren(sortUnitsByDistanceToSelectedUnit)`.
    Each comparison calls `GetUnitByID` twice, `GetX`/`GetY` six times and `Map.PlotDistance` twice: about 10
    crossings a comparison, a few hundred comparisons for 68 units;
  - `UpdateUnitPromotions`: `unit:IsHasPromotion(id)` for every row of `UnitPromotions`.
  - The panel runs them in the next frame after the selection (`ContextPtr:SetUpdate(UpdateDisplayNow)`), so they land
    in one EXE frame.
- **The second, smaller part: long glides.** The pans of 1,957-3,321 world units also have 40-67 ms intervals during
  the move (job pan 6: 13 such intervals). Their windows cross about 3,000 more plot queries than a drag (`GetPlot`,
  `IsRevealed`, `GetActiveFogOfWarMode`, `GetFeatureType`, `GetImprovementType`, `GetTerrainType`, the terrain's
  `GetWorldSoundscapeScriptId`). The plots coming into view are asked for one by one, and the drags travel less (114
  world units mean). The server's long passes in auto windows hold more `predraw` (117 against 58 ms summed) `[L]`.
  Which share is the plot queries and which the server is not split `[I]`.
- **The glide counts frames, not time** `[I: about the same number of camera frames in both arms (49 against 45) over
  695 against 973 ms]`, so a slower frame rate also makes the pan last longer.

### 4.2 The series (6 pair jobs, ABBA-style order sp ps sp ps sp ps, 16 skips an arm)

Jobs `20261129-030419-843c`, `-032110-4612`, `-034046-3b1e`, `-035822-b274`, `-041720-885e`, `-043614-2e8c`
(2026-11-29 03:05-04:54), each rc 0 and restored by hash (stock_restore ok; the DLL, vpproxy.ini and shell_composite.ini
back equal). One process at a time on the laptop: `alone=True undisturbed=False`, foreign cores 0.21-0.23. 16 skips an
arm a launch: 324 stimuli, 288 pans (36 skips selected a unit on the same plot); the same pans in both arms (travel 860.6
against 860.7 world units mean, plot distance 1-58). Run with `--cycles 16 --csv --pass-long-ms 8` (a TEST ONLY
server.cfg line in the product arm). Tables: `F:/c5-64bit-work/0904/series/an.txt` and `an.json` (an0904.py over the
six jobs).

Per-launch means (each launch's mean over its pans; n = 6 an arm; the Welch and the job-paired intervals agree):

| metric | stock | product | product - stock (95 %) | smallest detectable |
|---|---|---|---|---|
| auto: first camera interval, ms | 29.29 | 66.72 | **+37.43 [+32.90, +41.95]** | 6.20 |
| auto: EXE frame max in the 3 s (Lua hook), ms | 31.05 | 65.15 | +34.10 [+29.92, +38.28] | 5.74 |
| auto: EXE frames over 50 ms a pan | 0.01 | 1.21 | +1.19 [+0.94, +1.44] | 0.34 |
| auto: longest later interval, ms | 22.12 | 35.61 | +13.49 [+12.42, +14.56] | 1.48 |
| auto: frames a second after the first | 70.15 | 54.24 | -15.91 [-17.09, -14.72] | 1.64 |
| auto: duration, ms (camera frames) | 679 (47.0) | 868 (44.1) | +189 [+173, +205] | 22 |
| drag: first camera interval, ms | 15.93 | 17.36 | +1.43 [-1.46, +4.32] | 3.94 |
| drag: longest interval, ms | 56.27 | 61.92 | +5.64 [-1.67, +12.96] | 10.09 |
| drag: frames a second | 58.03 | 48.06 | -9.97 [-14.76, -5.19] | 6.67 |
| EXE frame at rest before the input (hook), ms | 13.07 | 15.30 | +2.23 [+1.59, +2.86] | 0.88 |

Within an arm, auto - drag on the first interval: stock +13.4 ms [+10.6, +16.2] (stock has a selection frame too),
product +49.4 ms [+46.3, +52.4] (per pan, n = 78 and 66).

Product only, per pan (78 auto, 66 drag): the EXE's own work before the insertion (`ins - pub`) max 56.5 against 19.5
ms, mean 11.3 against 9.5; the insertion wait max 15.8 against 9.1; the server's pass max 22.6 against 18.6, mean 13.3
against 12.7; the long passes' predraw 72.9 against 52.4 ms summed. Proxy snapshots a stimulus: 94,028 calls out over
202 frames (479 a frame) against 66,268 over 318 (211 a frame); 6,355 served back against 1,032.

Statistics: grade A by PERFORMANCE.md 2.6 for the launch-level rows (6 interleaved launches an arm, quiet testbed jobs,
one process at a time, load recorded), on the laptop only. Builds: the installer `VP64-Patch-0.1b5h2-for-VP5.5.exe`
(SHA-256 `366edec2...`) laid on `tb1-55`; stock = the copy's VP 5.5 DLL. Statistics and AI logging as the copy and the
installer have them; no AI turn is played (the player's turn only).

### 4.3 The three selection loops timed alone (meas0904's LUA_MICRO, jobs 2-6) `[L]`

The same Lua chunk in both arms, in the harness's Lua state, on the head selected unit after the cycles (3 repeats an
arm a job; the Lua clock counts whole milliseconds). Jobs 2-6, n = 15 an arm (the memoised pattern jobs 4-6, n = 9):

| loop (what EUI's unit panel does at a selection) | calls | stock ms | product ms | product - stock |
|---|---|---|---|---|
| `Game.CanHandleAction(i, plot, true)` for every visible action (553 rows) | 553 | 4.47 [3.92, 5.02] | 16.40 [14.97, 17.83] | +11.9 |
| the distance sort's comparison pattern, 536 comparisons (2 `GetUnitByID`, 6 `GetX`/`GetY`, 2 `PlotDistance`) | about 5,400 | 4.67 [4.02, 5.32] | 31.53 [28.72, 34.35] | +26.9 |
| the same 536 comparisons on distances computed once (fix route 1: 68 units x 4 calls) | about 270 | 0.33 | 1.11 [0.65, 1.57] | +0.8 |
| `unit:IsHasPromotion` over 429 `UnitPromotions` rows (the row iteration alone: 5.93 / 6.07 ms) | 429 | 6.53 | 8.00 | +1.5 |

The extras of the panel's three loops add to about 40 ms, the measured extra of the first frame (+37.4 ms
[+32.9, +42.0]). The real panel's comparison
count depends on its sort `[I: about n log n for 68 units, 400-550]`; `CanHandleAction` ran about 1,300 times a
selection in the exploratory run (15,688 / 12), so the panel runs its action loop more than once a selection `[I]`.

## 5. The fix, for the MC (no product code changed in this ticket)

Ranked by the time they remove from the selection's frame (laptop, 4.3; the first frame's extra is +37.4 ms):

1. **The unit list's sort: compute each unit's distance once** (measured by ticket 0917, section 8: **17.9 ms** of the
   first interval [13.4, 22.5]; corrected 2026-11-29, was "about 27 of the 40 ms" from the micro chunk's 536
   comparisons, while the real panel's sort makes about 280: about 2,800 crossings, not 5,400; the memoised pattern
   measured 1.1 ms in the product against 31.5). Done by 0917 (built, shipping pending the owner). A Lua-only change in VP's
   `(3a) VP - EUI Compatibility Files/LUA/UnitPanel.lua`, `UpdateDisplayNow` / `sortUnitsByDistanceToSelectedUnit`: read
   the head unit's position once and each ribbon unit's distance once into a table keyed by its id before
   `Controls.UnitStack:SortChildren`, then compare table entries (68 units: about 270 calls instead of about 5,400). The
   same order, so the same picture. Delivery: an upstream VP pull request, and in the meantime the installer lays VP's
   fixed file where the installed file has the release's exact hash (ticket 0638's route, D225). A product-only
   alternative without a Lua change: the proxy answers `Map.PlotDistance` locally (a pure function of the two plots and
   the map's size and wrap; about 1,070 of the 5,400 crossings) and `Player.GetUnitByID` / `Unit.GetX` / `GetY` from a
   mirror of the active player's unit positions (epic 0042 keeps unit positions for EUI's flags) `[I: that mirror's fit
   not checked]`. Files: `proxy/src/` (the UI-Lua local answers, `ProxyLocal`).
2. **`Game.CanHandleAction`'s four engine calls back** (about 12 ms a pass of the action loop). Done by 0918 with
   route (a) (section 9, 2026-11-29: -10.4 ms [7.0, 13.8] on the first interval against 0917; built, not shipped; route
   (b) would have removed only about 3 of the 8 crossings a call, 9.1). Each call asks the EXE
   `shiftKey`, `isCitySelection`, `GetHeadSelectedUnit` and `CanDoInterfaceMode` (`CvGame::canHandleAction`). Two
   routes: (a) a batch Lua function in the DLL, `Game.CanHandleActions(plot, bTestVisible)` returning the whole list in
   one call (fork: `CvGameCoreDLL_Expansion2/Lua/CvLuaGame.{h,cpp}`, `CvGame.cpp`), used by the same UnitPanel.lua when
   present: one crossing instead of about 2,700 (in and out) a pass, and faster on the 32-bit DLL too; (b) product-only:
   the proxy sends the EXE's `shiftKey`, `isCitySelection` and the head selected unit with each UI Lua call, and the
   server answers those three from the call's values while the EXE's UI thread is blocked in that call (`proxy/src/`
   the Lua call path, `server/src/` the engine stub) `[I: correct only while the EXE cannot change them during the
   call; three of the four calls back]`.
3. **The promotions loop** (about 1.5 ms): leave it.
4. **The long glides' plot queries and the server's predraw** (section 4.1, the second part): not split here; a
   follow-up measurement if the first frame's fix does not bring the pans to stock's.

Epic 0686 (frame pacing): this is a new item for its list, apart from F0-F4 (frame-rate-phase2.md 4.3): an
EXE-main-thread cost per selection, from UI Lua crossing call by call.

## 6. Not verified

- The micro chunk runs in the harness's Lua state, not in the unit panel's; the crossing cost of a call is the same on
  either channel `[I]`.
- How often the unit panel runs its action loop per selection (more than once, 4.3) was not traced.
- Only the laptop (Quadro P3000, i7-7700HQ, EXE 4390913), the huge T350 save, quick modes on, vsync off. A player with
  fewer units has a shorter sort (it grows with the units: n log n).
- The first frame's cost in the owner's own session was not read (no report of theirs was used).
- No fix was built or run: the gains in section 5 are the timed patterns of 4.3, not a patched unit panel.
- The real panel's loop counts in that frame (its sort's comparisons, the action loop's passes) are inferred from
  the proxy's totals and the code, not counted inside the panel.
- The long glides' extra (the longest later interval +13.5 ms, against +5.6 ms not significant on the shorter drags)
  is not split between the plot queries crossing and the server's predraw.
- The meas0904 skip uses `Game.HandleAction` through the Lua channel, as the unit panel's button does; the owner's
  pans follow a move that used the unit's moves. Both end in the same `updateSelectionList` path `[C]`.

## 7. Commands

```
# offline checks
python -X utf8 -m unittest discover -s perf/evidence/0904 -p test_an0904.py
python -I -X utf8 perf/evidence/0904/job0904.py --save VP55-HUGE_0350-B --dry-run
# the laptop series (in the background, inside MC-B's grant; the job runs the submitting HEAD: commit first)
# (the harness natives first: cmd //c "$(cygpath -w "$PWD/tools/harness/native/build.bat")")
ORDERS="sp ps sp ps sp ps" OUT=F:/c5-64bit-work/0904/series JOBARGS="--cycles 16 --csv --pass-long-ms 8" \
  bash perf/evidence/0904/series0904.sh          # about 17 min a pair job on the huge T350 save
# the tables (plain python: drag0738's helpers import OpenCV from the user site)
python -X utf8 perf/evidence/0904/an0904.py F:/c5-64bit-work/0904/series/2026* --json <f> --tsv <f>
```

## 8. Fix 1 measured: the unit panel's sort with each distance computed once (ticket 0917, 2026-11-29)

Written 2026-11-29 10:3x by impl-0917 (account A, branch `task-0917-unitpanel-distance-memo`). The change:
`tools/installer/vp_own_fixes.py` `unitpanel-sort` (`../03-dll-engine-boundary/upstream-lua-fixes.md` section 9).

### 8.1 Method `[C: the scripts]`

`perf/evidence/0917/job0917.py`: 0904's job with arms by letter, one launch each on the same copy: s = stock (the
copy's VP 5.5), p = product (the 0.1b5h2 installer laid, as 0904), f = product with the fixed `UnitPanel.lua` laid by
copy over VP's after the installer (VP's file kept, its SHA-256 `fbf8cab0...` checked before and put back by hash after
the stop), t = stock with the fixed file (acceptance (5)). Everything else is 0904's (save `VP55-HUGE_0350-B`, 16
skips, `--csv --pass-long-ms 8`, quick modes on, vsync off, meas0904's measurement). Each arm also runs LUA_EQUIV after
its cycles: the release's comparator and the fixed one (the very text of the edits, in the harness's InGame Lua state,
the same game calls) over every ordered pair of the active player's 68 units plus one missing ID, and an insertion
sort with each. Analysis `perf/evidence/0917/an0917.py` (an0904's per-stimulus metrics, the arm named by its folder;
launches as the runs, Welch and job-paired intervals; the Lua crossings per stimulus window from the proxy's labelled
snapshots). On 0904's own series an0917 gives 0904's numbers (product - stock first interval +37.43 [32.90, 41.95]).

Series: laptop `tb1-55` (EXE 4390913), 6 quiet headed jobs, orders `spft fps pfs sfp psf fsp` (each of s, p, f once
in each position twice), jobs `20261129-074912-2140`, `-082232-bfc7`, `-084743-5802`, `-091254-36b4`,
`-093829-2d59`, `-100439-a4b6`, 2026-11-29 07:49-10:30, each rc 0, `alone=True undisturbed=False`, foreign cores
0.25-0.27; every arm's file and DLL back by hash. About 8 min a launch. Tables `perf/evidence/0917/an0917-series.tsv`
(and `F:/c5-64bit-work/0917/series/an0917.json`).

### 8.2 Results `[L]` (per-launch means, n = 6 an arm, 78 auto pans and 60 drags an arm)

| metric | stock | product | product + fix | fix - product (95 %) | fix - stock (95 %) |
|---|---|---|---|---|---|
| auto: first camera interval, ms | 24.59 | 61.85 | **43.91** | **-17.94 [-22.47, -13.42]** (paired -17.94 [-21.60, -14.29]; mdd 6.3) | +19.32 [+16.64, +22.01] |
| auto: EXE frame max in the 3 s (Lua hook), ms | 28.32 | 60.40 | 43.03 | -17.37 [-21.54, -13.20] | +14.71 [+11.75, +17.66] |
| auto: EXE frames over 50 ms a pan | 0.03 | 1.08 | 0.28 | -0.79 [-1.07, -0.52] | +0.26 [+0.12, +0.40] |
| auto: the EXE's own work before the insertion, max (composite CSV), ms | - | 56.34 | 37.91 | -18.44 [-22.47, -14.40] | - |
| auto: longest later interval, ms | 18.28 | 28.36 | 29.65 | +1.29 [-1.36, +3.94] | +11.37 |
| auto: frames a second after the first | 82.16 | 67.21 | 65.79 | -1.42 [-5.25, +2.41] | -16.37 |
| auto: duration, ms | 593 | 746 | 738 | -8 [-43, +26] | +144 |
| drag: first camera interval, ms | 14.10 | 14.83 | 15.57 | +0.74 [-1.89, +3.36] | +1.47 [-4.08, +7.01] |
| drag: longest interval, ms | 37.71 | 45.05 | 46.02 | +0.96 [-5.82, +7.75] | +8.31 |
| Lua crossings (`rt:LuaCall`) per auto stimulus window | - | 7,010 | 4,184 | -2,827 | - |
| Lua crossings per drag window | - | 414 | 420 | +6 | - |

- The product's deficit reproduces 0904's: product - stock first interval **+37.27 [+32.87, +41.66]** (0904: +37.43).
- **The fix takes 17.9 ms off the first frame of every auto pan and leaves +19.3 ms over stock** (the ticket's
  expectation was "toward about +10 ms"). Nothing else moves: the rest of the pan, the drag (+0.7 ms [-1.9, +3.4]) and
  the frame at rest are unchanged within their intervals. The EXE frames over 50 ms fall from 1.08 to 0.28 a pan.
- **Why it moved, and why less than 0904 expected** `[L]`: the fixed arm crosses 2,827 fewer Lua calls per auto
  stimulus (7,010 -> 4,184; drags unchanged), so the real panel's sort made about 3,100 calls with the release's
  comparator (about 280 comparisons of 68 entries plus its own calls, against 0904's micro chunk of 536 comparisons
  and 5,400 calls). 17.9 ms / 2,827 = 6.3 us a crossing, the per-call cost 0904 measured ((31.5 - 4.7) ms / 5,400 =
  5.0 us). So the sort's share of the deficit was about 18 ms, not 27.
- **What remains of the +19.3 ms** `[I from 4.3 and these rows]`: the action loop's `Game.CanHandleAction` with its four
  engine calls back (micro 13.5 against 4.9 ms in this series, and the panel runs it more than once a selection, 4.3),
  the promotions loop (+1.7 ms), and the product's general frame gap (+2.4 ms at rest). Fix 2 of section 5 is the next
  step for the auto pan's first frame.
- **Same order** `[L]`: LUA_EQUIV in all 19 arms: 68 units, 4,761 ordered pairs, **0 pairs where the two comparators
  differ**, the same insertion-sort order; the release's comparator over the 4,761 pairs took 30-38 ms in stock and
  about 210 ms in the product, the fixed one 2-4 ms (the Lua clock, whole ms). The 16 selections of the auto cycle
  chose the same 16 units in the same order in all 19 launches (one distinct sequence). No `UnitPanel` line in
  `Lua.log` in any arm.
- **The 32-bit game with the fixed file** (arm t, job 1, one launch) `[L]`: the same 16 selections and pans, LUA_EQUIV
  0 differences, first interval 20.90 ms against the same job's stock 22.56 ms (one launch: a smoke, not a
  statistic); micro sort pattern 4.0 / memoised 0 ms.

Statistics: grade A by PERFORMANCE.md 2.6 for the s/p/f rows (6 interleaved launches an arm in rotating order, quiet
testbed jobs, one process at a time, load recorded), laptop only; arm t is one launch.

### 8.3 Not verified

- The fixed file was laid by copy over the installer-laid product, not by an installer carrying the row (the
  installer's handling is proved by the hermetic suites, `../03-dll-engine-boundary/upstream-lua-fixes.md` 9.3).
- Laptop only (Quadro P3000, i7-7700HQ), the huge T350 save with 68 units; a player with fewer units has a shorter sort.
- The split of the remaining +19.3 ms between the action loop, the promotions loop and the general gap is inferred,
  not measured with fix 1 in place.

### 8.4 Commands

```
# the fixed file once (vp_own_fixes.apply on the clone's Release-5.5 file, CRLF): C:/c5-64bit-work/0917/UnitPanel.fixed.lua
ORDERS="spft fps pfs sfp psf fsp" OUT=F:/c5-64bit-work/0917/series FIXED=C:/c5-64bit-work/0917/UnitPanel.fixed.lua \
  FIXED_SHA=806f7cb2b276d61e485021e5c97800b3b0c1778bc778ecd6187ee5a6292c336b JOBARGS="--cycles 16 --csv --pass-long-ms 8" \
  bash perf/evidence/0917/series0917.sh            # in the background; about 25 min a 3-letter job
python -X utf8 perf/evidence/0917/an0917.py F:/c5-64bit-work/0917/series/2026* --tsv <f> --json <f>
```

## 9. Fix 2: the unit panel's actions through one batch call, Game.CanHandleActions (ticket 0918, 2026-11-29)

Written 2026-11-29 from 14:14 EST by impl-0918 (account A, branch `task-0918-canhandleaction-crossings`). Route (a) of
section 5 item 2, approved by the MC (#22865, 14:4x): a batch Lua function in the DLL, used by the unit panel only when
the DLL has it. Shipping waits for the owner's yes with the measured gain; not in beta 6.

### 9.1 Why route (a), not (b) `[L: 0917's fixed-arm snapshots; C: CvGame.cpp]`

In 0917's fixed arm (job `20261129-100439-a4b6`, out/fixed, `vpproxy-snapshot-methods.tsv`, window cyc02, 201 frames)
one auto stimulus served `GetHeadSelectedUnit` 1,128, `isCitySelection` 1,120, `shiftKey` 1,120 and
`CanDoInterfaceMode` 1,099 times back to the EXE, and crossed `ICvPlayer1::GetUnit(int)` 1,504,
`ICvUnit1::IsDelayedDeathExported() const` 1,501 and `ICvUnknown::Destroy()` about 1,500 times to the server. The EXE's
`GetHeadSelectedUnit` turns the selection's head (an IDInfo) into a unit object by asking the DLL for it, so each
`Game.CanHandleAction` is about 8 crossings: the Lua call, four calls back, and three calls forward nested in the
`GetHeadSelectedUnit` callback. Route (b) (the proxy sends shiftKey, isCitySelection and the head unit with the Lua call)
removes three calls back but not the nested three: the proxy too can get the head unit only by that same EXE call, so
about 3 of 8 crossings (`[I]` about 40 %). Route (a) makes the whole loop one Lua crossing plus the four callbacks once
(and `CanDoInterfaceMode` once per interface mode met). `proxy-calls.tsv` of that run times the EXE's side of each
callback: `GetHeadSelectedUnit` 10.4 us a call (it holds the three nested crossings), `CanDoInterfaceMode` 1.8 us,
`shiftKey` 1.0 us, `isCitySelection` 0.95 us.

### 9.2 The change

- **DLL** (fork, local clone `C:/c5-64bit-work/0918/fork`, handle identity D329; not pushed until the hand-back): one
  commit, the same patch-id `b7cc450f2f65` on three branches: `x64-0918-canhandleactions-on-8459e414d` 3a3ebeac1 (on
  8459e414d, 0.1b5h2's x64 DLL commit, for the laptop A/B), `x64-0918-canhandleactions` 9bbfe1907 (on ac472986a, main's
  x64 pin) and `i0-0918-canhandleactions` 63003af46 (on a7949901d, main's i0 pin). (Two earlier forms, amended before
  any push: 7ed916c89 failed the narrowing gate, 366dbf991 tested hidden actions too, see 9.4.) `CvGame::canHandleAction(iAction, pPlot,
  bTestVisible)` is unchanged in behaviour: it calls a new overload with a `CvGame::ActionTestCache*` of NULL. The
  overload reads the shift key, the city selection, the head selected unit and `CanDoInterfaceMode(mode, bTestVisible)`
  through the cache when one is given; the cache asks the engine for each at most once while it lives (the head unit's
  engine reference is kept until the cache ends, as canHandleAction keeps it until it returns). Lua:
  `Game.CanHandleActions(pPlot, bTestVisible [, aiActions])` makes `canHandleAction` for every VISIBLE action
  (`CvActionInfo::isVisible`, the `Visible` of `GameInfoActions`, the rows a unit panel tests) or for the IDs in the
  array, with one cache, and returns a table with `[actionID] = true` for each action allowed. Hidden actions are not
  tested by default because one of them stops the game (9.4). `canDoControl`'s own
  engine reads (`isFocused`, `getSelectionPlot`) stay per action (about 20 control actions).
- **Why the cache is exact inside one call** `[C: CvGame.cpp canHandleAction, CvLuaGame.cpp; I: the EXE side]`: the
  batch is one DLL call; the EXE's UI thread is blocked in it (in the product: in the proxy's wait, which pumps no
  window messages, `proxy_rt.cpp` has no PeekMessage/GetMessage on that path; in the 32-bit game: in the DLL), and
  nothing in canHandleAction selects, presses, opens or changes the interface. So the four values cannot change between
  two actions of the batch. `[I]` A GameEvents hook raised from CanStartMission/canDoCommand runs Lua in the EXE's
  state; a mod whose hook changed the selection in the middle of the loop would see the old selection in the batch
  where the release's loop would see the new one. No such hook is known.
- **Unit panel** (`tools/installer/vp_own_fixes.py` `unitpanel-actions`, `'shipped': False`, so out of
  `for_release`, the fix table and every installer): the visible-actions loop takes `Game.CanHandleActions(plot, true)`
  once; the shown actions are tested with `Game.CanHandleActions(plot, false, <their IDs>)` once; where the DLL has no
  such function (VP's own DLL, the player's 32-bit DLL) the release's calls are made, unchanged. The edits do not touch
  0917's lines and apply with or without them. Shipping: the installer replaces a file by one table row, so the two
  fixes become one row of the file then (vp_lua_fixes.tsv regenerated; a touch outside this ticket).
- **Tests**: `tools/installer/tests/test_vp_own_fixes_actions.py` (6/6, 2026-11-29): the release's whole
  `UpdateUnitActions` and the fixed one, run under Lua 5.1 (lupa) on 120 random scenes, give the same buttons, order,
  enabled state and panel state; with the batch the panel calls `CanHandleAction` 0 times and `CanHandleActions` 1-2
  times; without it, exactly the release's calls; a batch wrong on one action is caught (>= 35 of 40); the fix is not
  shipped; it compiles; release + sort + actions in CRLF is the file the series measured (`d7a0f171...`).

### 9.3 Method (laptop, `perf/evidence/0918/job0918.py`, `series0918.sh`, `an0918.py`) `[C: the scripts]`

0917's job with arms by letter on the laptop's `tb1-55` (VP 5.5, EXE 4390913), save `VP55-HUGE_0350-B`, 16 skips,
`--csv --pass-long-ms 8`, quick modes on, vsync off: o = the 0.1b5h2 installer as is (0904's baseline), f = o + 0917's
UnitPanel.lua (`806f7cb2...`, 0917's arm), c = f + the x64 DLL of 3a3ebeac1 laid over the installer's (`df40f3af...`)
with `VP64/manifest.json`'s `x64_dll.sha256` set to it (both kept and put back by hash), b = c with 0918's
UnitPanel.lua (`d7a0f171...`), u = stock with the 32-bit DLL of 63003af46 (provision.py set-dll) and 0918's panel. The
x64 DLL is built `release-pgo` with 0.1b5h2's own profile (`keep/pgo/vp64-8459e414d.profdata`; 1 hash mismatch and 8
missing functions of 47,427, the new code), so c differs from f only in canHandleAction's code and the new function. In
c, b and u LUA_IDENT runs after the cycles: 12 units selected in turn (UI.SelectUnit), each on its plot, on nil and on a
plot two away, with bTestVisible true and false, every VISIBLE action's `Game.CanHandleAction` against
`Game.CanHandleActions` (the default, and the list form); then the visible-action loop against one batch call on the
head unit (5 repeats, the Lua clock). Recovery of an arm left by a failed job: `perf/evidence/0918/recover0918.py`.

### 9.4 Two smoke failures and what they taught `[L, C]`

- **Job 20261129-152445-50ae (15:28, arm b): "pack: hash-mismatch".** The proxy checks the x64 DLL against
  `VP64/manifest.json`'s `x64_dll.sha256` (`proxy/src/proxy_pack.cpp`, kHashMismatch) and the job had laid the DLL
  alone; the patch ended the game and showed its D118 popup, as designed. A swap of the x64 DLL into an installed
  layout must rewrite that hash (job0918's `lay_x64` now does, by hash both ways). Recovered by job
  20261129-153417-5b45 (rc 0, every file back by hash).
- **Job 20261129-153853-a788 (15:41, arm b): the server's dll-fatal `check: iData1 != NO_PLAYER
  (CvUnitMission.cpp:1017)`** during LUA_IDENT, after the 16 cycles had run with the batch panel. Root cause `[C:
  CvUnitMission.cpp CanStartMission, CvGameCoreUtils.cpp CvPreconditionFailedFormat; L: the D119 report
  `VP64/reports/20261129-154735`, "the Lua call that led there: Game.CanHandleActions(a Plot object, true, a table (640
  entries)) on the core channel"]`: LUA_IDENT asked the list form for every row of `GameInfoActions`, 640 rows of which
  553 are visible (the "553" of 4.3 is the visible ones), so 87 hidden actions were tested (the default form, meant to
  test every action, in fact tested none: the third bullet; the per-action loop would have met the same check next);
  for the hidden action of
  `MISSION_MOVE_TO_UNIT` the action's mission data is no player, and `CvUnitMission::CanStartMission` meets
  `PRECONDITION(iData1 != NO_PLAYER)`, which shows its dialog and traps in every build, stock VP's release DLL
  included (`CvPreconditionFailedFormat` ends in `BUILTIN_TRAP`). So `Game.CanHandleAction(<that action>)` from any
  Lua stops stock VP as well; the unit panels never reach it because they test only `action.Visible` rows. Fix: the
  batch's default is the visible actions (3a3ebeac1); LUA_IDENT tests the visible rows only. The game was ended by the
  server's fatal path and the patch's popup shown (D118, as designed). Recovered by job 20261129-160515-999d (rc 0).
- **Job 20261129-170028-8f72 (17:01, arms b, u): LUA_IDENT diff 488 of 39,816 tests**, every one "single true,
  list form true, default form false". Root cause `[C: CvLuaGame.cpp lCanHandleActions; L: proxy-lua-calls.tsv]`: the
  binding pushed its result table before it asked `lua_istable(L, 3)`, so with two arguments it found its own empty
  table at index 3, took the list path over 0 IDs and returned an empty table (the UI's calls: 36, 11 us and 16 bytes
  out each; the same in smoke 2's build). So the panel showed no action buttons in that arm and the crossing counts of
  smoke 2 (9.4 first lines of the issue log) measured a panel that tested nothing: they are void. The identity check
  did its job. Fixed in 0b3e5312d (the argument read first), heads `x64-0918-canhandleactions-on-8459e414d` 0b3e5312d,
  `x64-0918-canhandleactions` 00e33b6b8, `i0-0918-canhandleactions` 751942871, patch-id `ac8545d52aec` (this
  replaces the heads named in 9.2). The u arm (32-bit) never got in game: the harness's Lua channel needs the
  instance-aware build, and 0766's IA patch does not apply to i0-vp55's tree with 0902's Lua commits
  (CvLuaSupport.cpp/.h); the 32-bit arm was dropped from the series. All of the job's files were put back by its own
  restore (exit 10 is the identity's).

### 9.5 Results `[L]` (laptop series, grade A, 2026-11-29 18:02-21:32)

Six quiet headed jobs on `tb1-55`, one launch an arm each, orders `ofcb fcbo cbof bofc bcfo fobc`
(`F:/c5-64bit-work/0918/series3`, jobs `20261129-180213-56d9`, `-183758-be43`, `-191250-5199`, `-194740-3d83`,
`-202220-ac0d`, `-205748-88a7`), every job rc 0 and every file back by hash, `alone=True undisturbed=False`, foreign
cores 0.21-0.24; about 34 min a 4-arm job. Builds: the 0.1b5h2 installer (`366edec2...`; its x64 DLL `df40f3af...`,
release-pgo); the x64 DLL of 0b3e5312d `d2cd7662...` (release-pgo, the same profile). Smoke job `20261129-175237-30c7`
(arm b alone) is not in the tables. Tables `perf/evidence/0918/an0918-series.tsv` (an0918.py; JSON in the series
folder). Per-launch means, n = 6 an arm (78 auto pans and 60 drags an arm):

| metric | o: release | f: + 0917's sort | c: f + the batch DLL | b: c + the batch panel |
|---|---|---|---|---|
| auto: first camera interval, ms | 65.81 [61.54, 70.09] | 46.74 [43.77, 49.72] | 44.32 [42.79, 45.85] | **36.36 [33.84, 38.89]** |
| auto: EXE frame max in the 3 s (Lua hook), ms | 64.54 | 47.54 | 44.17 | 38.54 |
| auto: the EXE's own work before the insertion, max (composite CSV), ms | 59.88 | 40.73 | 38.17 | 29.98 |
| auto: EXE frames over 50 ms a pan | 1.26 | 0.59 | 0.42 | 0.32 |
| auto: frames a second after the first | 56.30 | 58.27 | 57.51 | 56.33 |
| drag: first camera interval, ms | 17.18 | 15.71 | 16.17 | 15.50 |

| comparison (auto: first camera interval) | Welch 95 % | paired by job | smallest detectable |
|---|---|---|---|
| b - o (against 0904's baseline) | **-29.45 [-33.89, -25.01]** | -29.45 [-33.10, -25.80] | 6.16 |
| b - f (against 0917) | **-10.38 [-13.78, -6.99]** | -10.38 [-13.49, -7.27] | 4.73 |
| b - c (the panel alone, same DLL) | -7.95 [-10.59, -5.32] | -7.95 [-9.87, -6.04] | 3.66 |
| c - f (the DLL build alone) | -2.43 [-5.46, +0.61] (not significant) | -2.43 [-4.94, +0.09] | 4.20 |
| f - o (0917 again) | -19.07 [-23.66, -14.48] | -19.07 [-22.62, -15.52] | 6.38 |

- **The batch takes 10.4 ms off the first frame of every auto pan against 0917's panel** (29.5 ms against the
  release); the EXE's own work before the insertion falls by 10.75 ms [7.65, 13.85] against f. f - o reproduces 0917
  (-19.1 against 0917's -17.9). The drag is unchanged (b - f +-0.2 ms [-2.2, +1.8]), as are the frame at rest and the
  glide's duration; the frame rate after the first frame is 1.9 fps lower in b than f, not significant
  (-1.94 [-5.00, +1.12]; at rest -3.14 [-6.23, -0.04] Welch, paired [-6.83, +0.56]) `[I: noise; nothing in the batch runs after the selection's frame]`.
- **The DLL build alone (c - f) is not a significant difference**: -2.4 ms [-5.5, +0.6]. With the same DLL, the panel's
  batch is worth 7.95 ms [5.3, 10.6]; the rest of b - f (about 2.4 ms) is c - f, inside its interval of zero. The
  claim of this ticket is the b - f and b - c rows.
- **Why it moved** (the proxy's labelled snapshots, mean an auto stimulus's window, n = 6): f against b:
  `rt:LuaCall` 4,255 -> 3,120 (-1,135: about 1,120 CanHandleAction calls become 2-3 CanHandleActions a selection);
  calls back to the EXE `shiftKey` 1,123 -> 6, `isCitySelection` 1,123 -> 6, `GetHeadSelectedUnit` 1,132 -> 16,
  `CanDoInterfaceMode` 1,100 -> 40 (once per interface mode met); nested in GetHeadSelectedUnit, `ICvPlayer1::GetUnit`
  1,541 -> 415 and `ICvUnit1::IsDelayedDeathExported` 1,548 -> 422. About 7,800 crossings fewer a selection for
  10.4 ms: 1.3 us each on average, the callbacks being cheaper than 0917's Lua crossings (6.3 us) `[I]`. c's counts
  equal f's (the DLL alone changes no call). In the harness's Lua state (LUA_IDENT micro, the Lua clock, 5 repeats):
  the 553 visible actions one call each 6.4-15.0 ms, one batch call 0.8-1.6 ms.
- **Identity** `[L]`: LUA_IDENT in all 12 arms with the batch DLL (c and b) and in the smoke: 12 units selected in
  turn, 553 visible actions, 3 plots (the unit's, nil, two away), bTestVisible true and false, the default and the list
  form: **0 differences in 39,816 tests each** (488 allowed), 517,608 tests in all. No `UnitPanel` error line in
  `Lua.log` in any arm. The panel's own tests: 9.2.
- **What remains**: b's first interval 36.4 ms; stock's was 24.6 ms in 0917's series (another set: not comparable at
  grade A, `[I]` about +12 ms). Of it the promotions loop (+1.5 ms, 4.3), the general frame gap (+2.4 at rest, 8.2),
  and the rest of the selection's Lua (the 3,120 remaining Lua calls a window: plot queries of the panel's other
  updates) `[I]`.

### 9.6 Not verified

- The 32-bit DLL with the function (751942871, release build `2f1d786f...`, it links) was not run: the laptop's
  instance needs the instance-aware build for the harness's Lua channel, and 0766's IA patch conflicts with i0-vp55's
  Lua commits (9.4). (Since 2026-11-29 evening main has `tools/release/ia/ia-a7949901d.patch`, ticket 0825: an IA patch
  for exactly that pin, which would make the u arm of job0918 runnable.) The 32-bit argument is code only: canHandleAction's behaviour is unchanged (a NULL cache), and the
  panel keeps the release's loop where the function is missing (the lupa test).
- The batch DLL was laid by copy over the installer's (with the manifest's hash), not built by a release take; it is
  not in any installer. The panel row is not shipped (`'shipped': False`); shipping needs the fork branch in the
  release's DLL, one row for the file with 0917's edits, and the owner's yes.
- Laptop only, the huge T350 save, quick modes on, vsync off. EUI's panel only; VP's and CP's own unit panels
  (`(2) Vox Populi/LUA/UnitPanel.lua`, `(1) Community Patch/LUA/UnitPanel.lua`) have the same loops and are not changed.
- The GameEvents caveat of 9.2 (a hook that changes the selection in the middle of the batch) is not tested.
- No D10 run: canHandleAction is reached only from UI paths (Lua, handleAction, GetAction for keys) `[C]`, so no
  game state can change.

### 9.7 Commands

```
# the fork branches (pushed at the hand-back): x64-0918-canhandleactions (ac472986a), i0-0918-canhandleactions
# (a7949901d), x64-0918-canhandleactions-on-8459e414d (8459e414d, the A/B's DLL)
python -I perf/quietlock/quietlock.py run --who <t> --what "x64 DLL" -- python -I -X utf8 tools/x64-dll/build.py \
  --src <fork tree at the -on-8459e414d branch> --unlocked --config release-pgo \
  --profile C:/c5-64bit-work/keep/pgo/vp64-8459e414d.profdata --profile-unlocked \
  --stubs C:/c5-64bit-work/keep/pins-5.5-8459e414d/deps-x64-release/stubs --out <out> --shorten --jobs 8 --clean
python -I perf/evidence/0918/mkfixed0918.py C:/c5-64bit-work/0917/UnitPanel.fixed.lua <out>/UnitPanel.batch.lua
python -X utf8 tools/installer/tests/test_vp_own_fixes_actions.py -v
ORDERS="ofcb fcbo cbof bofc bcfo fobc" OUT=<fetch root> FIXED=C:/c5-64bit-work/0917/UnitPanel.fixed.lua \
  BATCH=<UnitPanel.batch.lua> X64=<the x64 DLL> JOBARGS="--cycles 16 --csv --pass-long-ms 8" \
  bash perf/evidence/0918/series0918.sh            # in the background; about 34 min a 4-arm job; stops on a failed job
python -X utf8 perf/evidence/0918/an0918.py <fetch root>/2026* --tsv <f> --json <f>
# a job that stopped with a box open (exit 8) left its arm on the copy: put it back
python -I -X utf8 tools/testbed/tb.py --host laptop submit --headed --name "0918 recover <job>" --timeout 3600 \
  --file tools/harness/native/bin=native --file <installer .exe>=inst/installer.exe -- \
  "%TESTBED_PYTHON%" perf/evidence/0918/recover0918.py --job <job> --instance tb1-55 --dismiss-patch-popup
```

## 10. The whole pan, frame by frame (ticket 5226, 2026-12-04): step 0, offline, on 0917's and 0918's series

Written 2026-12-04 from 23:15 EST by impl-5226 (account B, branch `task-5226-auto-cycle-pan`). The owner, 2026-12-04
23:0x, after playing 0.1b7: "Camera movement is still choppy on the unit auto-cycle pan, even early game its quite
noticeable." Sections 4-9 measured the pan's FIRST interval; this section reads EVERY camera interval of every pan of the
series already fetched (no new run). Live 0.1b7 series (early and mid game): section 11, after MC-B's GO.

### 10.1 Method `[C: the script]`

`perf/evidence/5226/an5226.py` (tests `test_an5226.py`, 7/7, 2026-12-04) over the fetched jobs of 0917 (arms stock,
product = 0.1b5h2, fixed = + 0917's sort) and 0918 (series3: product, fixed, dllctl, batch = + 0918's
`Game.CanHandleActions` panel, the panel beta 6 and 0.1b7 ship). Both: laptop `tb1-55`, EXE 4390913, save
`VP55-HUGE_0350-B` (huge T350, 68 units of the active player), 16 skips and 16 drags a launch, vsync off, quick modes on,
TEST ONLY `render_pass_long_ms=8`; per-launch means, n = 6 launches an arm, grade A within each series (PERFORMANCE.md 2.6),
never across the two series. Per pan (cam0748's camera rows, one per EXE frame with a new camera, as an0904): intervals
g_1..g_n binned **first** (g_1, the selection's frame), **early** (g_2, g_3), **middle**, **last** (the last 3, the
ease-out); per pan the median interval, jank (intervals over 1.5x / 2x the pan's own median), intervals over 25 / 33.4 /
50 ms. Product arms: each camera interval split from the composite's lockstep rows (matched by `pub_qpc` within 8 ms of
the camera row) into **pre** (present to the next publish: the EXE's frame start, its update and the UI Lua run there),
**exe** (publish to insertion: the EXE's own work before the server's picture), **wait** (the lockstep wait), **tail**
(insertion to present). A slow interval (over 25 ms and over 1.5x its pan's median) gets the class of the part with the
largest excess over the same launch's drag frames: EXE-update, EXE-before-insertion, **server** (wait, with the server's
pass itself over its control by more than half the wait's excess), **publish-to-ready** (wait, the pass not longer:
the server started late or did other work before it), present, extra-frames (more than one EXE frame for one camera step:
the drags' posted moves, both arms). Beside it: the server's `pass long:` lines overlapping the interval (their stages),
and the decal work the server logs with a wall clock (`forest: merged N Tree_Shadow decals ... X ms`, `decals: set
generation ... in use: ... X ms`, put on the QPC scale by the `pass long:` lines, which carry both).

### 10.2 The whole auto pan against stock (0917's series: stock, release, + sort) `[L]`

Per-launch means, n = 6 an arm (`perf/evidence/5226/an5226-0917.tsv`; 247 auto pans, 190 drags):

| auto pan | stock | 0.1b5h2 | + 0917 sort | sort - stock (95 %) |
|---|---|---|---|---|
| first interval, ms | 24.59 | 61.85 | 43.91 | +19.32 [+16.64, +22.01] |
| early (2-3) mean, ms | 12.77 | 18.43 | 18.58 | +5.81 [+4.93, +6.69] |
| middle mean, ms | 12.43 | 15.79 | 16.06 | +3.63 [+2.85, +4.41] |
| middle max, ms | 17.47 | 27.88 | 29.28 | **+11.81 [+9.71, +13.92]** |
| last 3 mean, ms | 11.80 | 13.74 | 13.82 | +2.01 [+1.37, +2.65] |
| median interval of the pan, ms | 12.24 | 14.79 | 15.08 | +2.83 [+2.15, +3.52] |
| sd of the pan's intervals, ms | 2.61 | 8.29 | 6.11 | +3.50 [+3.10, +3.91] |
| intervals over 25 ms a pan | 0.50 | 4.10 | 4.31 | **+3.81 [+3.52, +4.10]** |
| intervals over 33.4 ms a pan | 0.08 | 2.49 | 2.42 | **+2.35 [+2.06, +2.63]** |
| jank (> 1.5x the pan's median) a pan | 1.47 | 4.00 | 3.65 | +2.18 [+1.85, +2.51] |
| longest interval, ms | 24.83 | 61.90 | 44.72 | +19.89 [+17.16, +22.62] |
| duration, ms (intervals) | 593 (46.6) | 746 (44.4) | 738 (44.3) | +144 [+117, +171] |

The drags of the same launches (control): middle mean 13.77 / 17.45 / 18.05, intervals over 25 ms 5.50 / 7.57 / 7.85 a
drag (the drag's own posted-move cadence makes uneven intervals in both arms; product - stock +2.07 [+0.31, +3.82]).

- **What "choppy" is in numbers:** stock's auto pan has about one interval in two pans over 25 ms and almost none over
  33 ms (an even 80 fps glide); the product's has about 4 over 25 ms and 2.4 over 33 ms **in every pan**, three of them
  after the first frame. The first frame is one hitch; the rest are in the glide's middle.

### 10.3 Which frames, and why (0918's series: the beta-6/0.1b7 panel, arm batch) `[L]`

`perf/evidence/5226/an5226-0918.tsv` (312 auto pans, 240 drags). Arm batch (the panel 0.1b7 ships): first 36.36 ms,
middle mean 18.26 ms (product 17.55; drag of the same launches 20.98), longest 39.38 ms, 5.44 intervals over 25 and 2.64
over 33.4 ms a pan. Slow intervals of the 78 batch auto pans by class and position:

| class | first | early | middle | last | ms over the pan's median, per pan |
|---|---|---|---|---|---|
| EXE-before-insertion | 74 | 7 | 22 | 0 | 24.1 |
| **server** | 0 | 9 | **103** | 0 | **25.9** |
| **publish-to-ready** | 0 | 1 | **43** | 0 | **10.4** |
| EXE-update | 0 | 4 | 9 | 0 | 3.5 |
| unmatched | 0 | 0 | 7 | 0 | 1.3 |

- **The first frame** is the EXE's own work before the insertion (the unit panel's Lua at the selection, sections 4-9):
  first `exe` 29.9 ms in batch against 59.9 in the release; what is left there is section 9.5's remainder.
- **The middle of the glide is the server**, and the server's long passes in those intervals are `polls` (server class:
  45 of 54 with a long pass, polls 12.3 ms an interval) or `prepare` (publish-to-ready: 21 of 24, prepare 11.9 ms):
  the same work, the drain and the polls of the scene's taps (`TakeInputs` / `Scene::poll`), run before the camera's
  frame in either kind of pass (pan-coherence.md 5.17).
- **The work in those polls is the forest's Tree_Shadow decals merged into the decal set** `[L, C]`. As the glide
  brings forest plots into view, the server's forest module builds them and makes their Tree_Shadow decals
  (`ForestScene::addShadow`, `srv_forest_scene.cpp`); the next poll (`Scene::forestDecalPoll`, `srv_render_scene.cpp`)
  composes a NEW whole decal set (`ForestScene::composeDecals` -> `c5f::mergeShadows`, `render/src/forest/shadows.cpp`:
  a copy of the tap's every decal and vertex, about 17,800 decals on this save, plus every shadow and the marks) and hands
  it to the residency (`ResidencySource::setDecals`, `srv_residency_source.cpp`: every texture name checked against the
  install, about 261 names, and the whole set copied once more when it holds farm references). Logged: the merge
  **8.0-17.1 ms (median 10.7)** and the set **0-7.4 ms (median 4.0)**, about **2.45 times a pan**, 46.7 ms of render
  thread work a pan in arm batch (33.6 merge + 13.1 set); drags (short travel, 131 world units) almost never
  (0.03 a drag). On the render thread, in front of the camera's frame the EXE waits for (D242), each one is a hitch:

| arm (0918 series) | auto intervals | with decal work | slow with it | slow without | P(slow given decal work) | P(slow otherwise) | its excess over the pan's median, ms a pan |
|---|---|---|---|---|---|---|---|
| batch | 3,366 | 214 | 161 | 118 | **0.752** | 0.037 | **38.5** |
| product | 3,374 | 217 | 150 | 106 | 0.691 | 0.034 | 41.1 |

  (0917's series: 0.650 / 0.030 with the sort, 0.623 / 0.031 release.) So in the beta-6 panel's pans, 161 of the 279
  slow intervals carry a decal merge, and nearly every middle-of-glide hitch of the server classes is one.
- **The rest of the middle**: the product's frame is serial under lockstep: the server's pass (12.9 ms middle mean in
  batch, `srv`) starts at the publish and the EXE's work before the insertion (10.0 ms) runs beside it, so the frame is
  about the server's pass + the EXE's start and end (pre 3.2 + wait 4.5 + exe 10.0 + tail 0.5 = 18.3 ms against stock's
  12.4 ms in the other series `[I: across series]`). That is epic 0686's general gap, not this ticket's selection.
- **Why the glide also lasts longer** (+144 ms): the EXE's glide counts frames (section 4.1), and the product's frames
  are longer.

### 10.4 Fixes named (for MC-B; none built yet)

Ranked by the hitches they remove on this save `[I: from 10.3]`:

1. **Take the Tree_Shadow merge and the set hand-over off the camera's frame** (product-only, server; no stock behaviour,
   no memory beyond one set copy in flight): compose the merged set on a worker (`composeDecals` is a pure function of
   the tap's set, a snapshot of the shadows and the marks) and hand the finished set and its tile changes to the
   residency in a later poll; or, simpler, coalesce: while cameras arrive, apply the forest's pending decal changes at most
   once per a set time and otherwise between camera frames. The Tree_Shadows reach the picture only through the
   tiles' re-bake, which the server already does 120-220 ms after the change (render.log `decals: generation ... re-baked
   ..., the last 120.2 ms after the publication`), so one or two frames more do not change what the player sees `[I]`.
   Expected: most of the 38.5 ms a pan of decal hitches, about 2 of the 2.6 intervals over 33 ms a pan.
2. **Make the set cheaper** where it must stay on the thread: cache `setDecals`' texture-name checks (the names rarely
   change between generations) and avoid the second whole-set copy for farm references; append the shadows to a kept
   copy of the tap's set instead of copying the tap's 17,800 decals again (`mergeShadows`).
3. **The first frame** (36.4 ms against stock's 24.6): what section 9.5 left (promotions loop, the panel's other
   updates); and epic 0686's general frame gap for the rest of the glide.

### 10.4a Fix 1 as written (2026-12-04, commit 592b5ac7d; built and measured in section 11) `[C]`

- **Key** `render_forest_decal_async` (server.cfg; `0 | 1`, default 1 in `ParseHostConfig`, `srv_render_host.cpp`
  `g_forestDecalAsync`; `SceneOptions::forestDecalAsync`, false for tools, the offline player and scene tests;
  `ForestSceneOptions::asyncCompose`). The key's existence and default are the MC's call (D255; MC-B #30724).
- **What changes** (`server/src/forest/srv_forest_scene.cpp`): while the tap's set is the one of the last merge, a change
  of the Tree_Shadow decals no longer merges on the caller's thread: `composeDecals` hands on the last finished set and
  starts one merge on a worker (`std::async`; a copy of the built decals and the marks, the tap set held by its
  `shared_ptr`, `c5f::mergeShadows` unchanged); the changes pending at its start ride with it and `takeDecalChanges` hands
  them on only once its set is taken (`asyncCollect`, never blocking), so the residency still gets the set before the
  changes that need it (P13). A new tap set (the EXE's decal tap, the roads' or the farm's compose, the fields' cap) or the
  first set of a load still merges at once and then holds every change so far (`asyncAllReady`; a worker merge in flight is
  dropped when it ends). A new load or a restored span drops what is in flight (`asyncReset`). A worker that cannot start
  (no thread) is LOUD once and the scene merges on the caller's thread from then on.
- **What the player could see** `[I]`: a newly built plot's Tree_Shadow reaches the residency's set one worker merge later
  (about 10 ms on the huge save, so one frame or two while moving); its tiles are raised for the re-bake only then, and the
  re-bake itself already lands 120-220 ms after the change (measured on the mid save, 11.5a: p50 330-480 ms, p90 up to
  1.1 s, with the key on or off; corrected 2026-12-05). The `decals: set ... in use` hand-over (4-6 ms) stays on the
  render thread (fix 2 of 10.4).
- **Log**: the worker's merge line reads `..., on a worker, X ms` (an5226 counts it apart, `ev_worker_*`); `forest 1s:`
  gains `| async started= taken= dropped= held= worker_ms_max=` when the key is on.
- **Tests** (`server/tests/render/forest/test_forest_scene.cpp`, not yet run: the build waits for its START-REQUEST):
  `shadow_async` (nothing goes on before a set holds it; the compose after a build hands on the old set with no merge on the
  caller's thread and starts one worker; a change goes on only with a taken set, whichever finishes first; the worker's set
  equals a scene's without the option byte for byte; a drop, then a new tap set: merged at once with the drop, the worker's
  merge taken or dropped, never used after; the second line; a new load while a merge may run), `shadow_async_off_fails`
  (the same case with the option off must fail at "the compose merged on the caller's thread": the failing-first form),
  `host_config` (the key's 0 / 1 / refusal).

### 10.5 Not verified (step 0)

- The 0.1b7 build (the roads and farm decal producers of 4934/4852 also compose the set, `farmDecalPoll`,
  `roadsDecalPoll`; the minimap tick of 5203 in `TakeInputs`) and the early game: section 11 will measure them.
- The decal log line's time is a 1-ms wall clock put on the QPC scale through the `pass long:` lines: a line counts to
  an interval when it falls inside it or up to 10 ms after; the split of the polls stage into the merge and the other taps
  is by this time match, not by a timer inside the poll.
- Laptop only, huge T350 save, EXE 4390913 (the laptop has 26577625 since), vsync off.

### 10.5a The owner's own 0.1b7 session (read only under D380, 2026-12-05) `[L]`

The owner's run folder of the reported play (VP64 run `20261204-224105`, 22:41-23:03 EST, the workstation, 0.1b7 installed,
the server's `render_pass_long_ms` default 20 ms; path masked), its `render.log` read with
`python -I perf/evidence/5226/polls_neighbours.py <render.log> 15` (the logged work beside each polls / prepare pass):
- 4,457 `pass long:` lines (passes over 20 ms) in about 20 minutes; top stage **polls 2,118, prepare 1,014**, idle 434,
  predraw 405, models 242, units 196. The polls / prepare top stage of the drawn frames: median 11.0, p90 34.7, max 112.9 ms.
- The forest's Tree_Shadow merges are small in that game (605 merges, median 2.0 ms, p90 3.3, max 5.5; the set hand-over
  median 1.3 ms; the tap set 314 -> 5,594 decals): of the 668 drawn frames whose polls / prepare stage was over 15 ms,
  about 100 have a merge or a set beside them, and **502 log no other work at all**. So on 0.1b7 in the owner's game the
  polls stage holds a larger cost that 0917/0918's series (before the minimap) did not have and that fix 1 does not touch.
- Candidates `[I]`: the server minimap of 5203/5207, whose tick and mesh conversion (`MinimapPass::meshes`: the polar ice
  mesh, 611,220 triangles converted in that run; the River mesh) run inside the polls stage (`TakeInputs`); its stats line
  at the end: 9,431 pictures published, 97 full, 2,465 partial, 6,869 frame-only, 54,003 unchanged; the live terrain
  step; the taps' polls. The `polls split:` line (10.4b) names the step.

### 10.4b The polls stage split by step (2026-12-05, commit after 592b5ac7d) `[C]`

`Scene::poll` times each step (units, tap, water, overlay, decal, shadow, ice, forest, forest_decal, roads, farm, models,
residency, live_terrain, tiles; one Qpc pair a step, `Scene::pollSplit`) and `TakeInputs` times `PollScene` and the
minimap's meshes and tick; with each `pass long:` line whose polls + prepare stage is 4 ms or more the host logs
`polls split: frame= polls_ms= qpc0= | scene= fatal_steps= minimap= | <step>=<ms> ...` (steps under 0.05 ms left out).
In every build of this branch; nothing else changes.

## 11. The live 0.1b7 series (ticket 5226, 2026-12-05): result in 11.3 and 11.5

Written 2026-12-05 from 01:30 EST by impl-5226. Laptop testbed, copy `tb1-55` (VP 5.5 mods, EXE 26577625), MC-B's grant
#30724, window to about 05:30 (#30850). Tools: `perf/evidence/5226/job5226.py` (arms s stock, p 0.1b7 as released, m p
with `render_minimap=0`, c p with this branch's server.exe and x64 DLL at 35ed84e90 and `render_forest_decal_async=0`, f
the same with `=1`), `series5226.sh`, analysis `an5226.py`, `stages5226.py`, `lkparts5226.py`. Installer
`VP64-Patch-0.1b7-for-VP5.5.exe` SHA-256 132c61b1...; its installed x64 DLL b6246f42..., server.exe 65035121...; the
build (`C:/c5-64bit-work/5226/srv/bin`, build_server OK in 1,076 s, 2026-12-05 01:1x): server.exe 1149196b..., x64 DLL
778fd342... Saves: named copies `C5226-LARGE-T200` (of HI-KIT-MEDIEVAL-LARGE-55-T200, 699e9bde...) and
`C5226-REL55-TINY_0008` (of REL55-TINY_0008, 6d1f3a10...).

### 11.1 Before the series: the copy's state (2026-12-05 00:00-00:55) `[L]`

tb1-55 was left in the proxy layout with the patch's `[DisableSystems]` keys in its config.ini by earlier jobs; the stock
arm first never reached the game, then crashed at file offset 0x4cc892 (River render, the D33-without-proxy crash). Put
back on MC-B's GO (jobs 06f4, 761e, a9e2, 6bc9; runbook 3.12 "TRAP: a copy left in the proxy layout").

### 11.2 Smokes, one launch an arm (grade C) `[L]`

- **Early save, Tiny T8** (job 20261205-005353-8128): only 2 units, one auto pan a launch: no statistics. The early series
  uses `--spawn 8` (8 warriors placed by Lua, the same in every arm).
- **Mid save, Large T200** (job 20261205-010907-c5ab, s then p, 16 skips, 6 auto pans an arm): product against stock,
  auto pans: median interval **22.2 against 15.1 ms**, intervals over 25 ms **13.3 against 0.8 a pan**, over 33 ms 2.3
  against 0.3, first interval 53.8 against 44.6 ms, middle mean 23.1 against 15.2 ms, glide 920 against 683 ms. The
  product's whole glide runs at about 45 frames a second against 66: on this save "choppy" is a slower pace of every
  frame more than single spikes. The frame's parts in the glide's middle (product): previous present to publish 3.3 ms,
  publish to insertion (the EXE) 13.2 ms, lockstep wait 5.9 ms, tail 0.5 ms; the server's submit - wake 15.5 ms is
  longer than the EXE's work, so the frame is about the EXE's start + the server's pass + the tail. Over the whole arm
  (`lkparts5226.py`): server wake - publish p50 0.9 ms, submit - wake p50 11.9 / p90 14.4 ms, ready - publish p50 13.3
  / p90 17.7 ms, the EXE's insertion - publish p50 10.0 ms. The server's long passes in the glide (sampled: at most 20
  `pass long:` lines a second) are led by `units` (2.3-5.2 ms an interval), then predraw, prepare, models. Decal merges:
  1.7 a pan, 11.3 + 6.7 ms (P(slow) 0.44 with one, 0.03 without).

### 11.3 The mid-save series (6 jobs 'spcf pcfs cfsp fspc fcps sfcp'), Large T200, grade A `[L]`

Fetch root `F:/c5-64bit-work/5226/mid`, job list `F:/c5-64bit-work/5226/mid/jobs.txt`: jobs 20261205-012708-375c to
20261205-042952-ed8c, 01:28-05:03 EST, every job rc 0, quiet and alone on the laptop (foreign cores 0.22-0.29), every file
back by hash. Arms s (stock VP 5.5), p (0.1b7 as released), c (this branch's server.exe + x64 DLL at 35ed84e90, key
`render_forest_decal_async=0`), f (the same, `=1`). Per-launch means, n = 6 an arm, Welch 95 % and job-paired
(`perf/evidence/5226/an5226-mid.tsv`; read 2026-12-05 06:4x by impl-5226's account-A successor). 36 auto pans and 18
drags an arm.

**(1) The whole auto pan, 0.1b7 against stock** (p - s, Welch 95 %):

| auto pan | stock | 0.1b7 | p - s (95 %) |
|---|---|---|---|
| first interval, ms | 48.35 | 53.77 | +5.42 [+1.10, +9.73] |
| early (2-3) mean, ms | 13.84 | 20.43 | +6.59 [+4.94, +8.24] |
| middle mean, ms | 14.90 | 20.88 | **+5.97 [+4.93, +7.02]** |
| middle max, ms | 19.76 | 32.10 | +12.34 [+8.13, +16.55] |
| last 3 mean, ms | 14.45 | 19.59 | +5.14 [+3.88, +6.39] |
| median interval of the pan, ms | 14.72 | 20.16 | **+5.43 [+4.47, +6.40]** |
| p95 interval, ms | 18.26 | 28.82 | +10.56 [+7.35, +13.77] |
| intervals over 25 ms a pan | 0.81 | 6.56 | **+5.75 [+4.42, +7.08]** |
| intervals over 33.4 ms a pan | 0.25 | 1.44 | +1.19 [+0.42, +1.97] |
| glide duration, ms (intervals) | 681 (43.9) | 870 (40.2) | +189 [+156, +221] |

The same launches' drags (the control, same travel each time): median interval 14.09 / 19.30, **+5.21 [+2.83, +7.59]**;
middle mean +5.93 [+3.70, +8.17]. **So on the mid save every frame of the auto pan, first to last, is about 5.5 ms
longer than stock's (about 50 against 68 frames a second), and a manual pan pays the same +5.2-5.9 ms a frame.** The
"choppy" glide is the product's general frame cost under lockstep, not something the auto cycle adds; the auto cycle adds
only its first frame (+5.4 ms here) and the decal hitches of (3). With a 20 ms median, ordinary jitter pushes 6.6
intervals a pan over 25 ms where stock (14.7 ms median) has 0.8.

**(2) Where the frame goes** (product arms; the frame split of 10.1, middle of the glide, ms):
pre 3.0 + exe 11.7 + wait 5.6 + tail 0.5 = 20.8; the server's pass from the publish (srv) 14.9. The EXE's own part (pre +
exe = 14.7 ms) equals stock's whole interval (14.7); the excess is the lockstep wait for the server's pass, which starts at
the publish and is longer than the EXE's work after it. `perf/evidence/5226/movestages5226.py` (tests
`test_movestages5226.py`) over every product arm's lockstep CSV and render.log, moving (a camera row within 60 ms before)
against rest; the six 0.1b7 arms, ranges over the jobs:

| server, ms | moving | rest |
|---|---|---|
| submit - wake (the drawing pass) p50 | 13.5-15.7 | 11.9-12.0 (all arms 11.9-12.2) |
| ready - publish p50 | 14.9-17.8 | 12.6-13.0 |
| the EXE's insertion - publish p50 | 10.6-12.9 | 9.6-10.1 |
| present interval p50 | 17.7-21.8 | 15.6-16.2 |
| drawn long passes: busy p50 | 14.0-16.8 | 12.2-12.9 |
| **units stage** (mean per drawn long pass) | **6.2-7.2** | 5.0-5.4 |
| models | 1.7-2.4 | 2.0-2.2 |
| predraw | 1.8-2.3 | 0.8-0.9 |
| draw / terrain / water | 1.0-1.3 / 0.8-1.0 / 0.6-0.9 | 1.1-1.3 / 0.8-0.9 / 0.8-0.9 |
| polls | 0.6-0.9 | under 0.1 |

(The host logs at most about 20 `pass long:` lines a second, so the stage means are a sample of the long passes.) **The
units stage is the largest part of the server's pass, at rest too** (`units 1s` on this save: table 980, about 15 animated
figures drawn, `begin_ms` mean 3.0 ms, `job_ms` 8.0, `join_wait_ms` mean 4.1-4.3, max 6.3-8.7). That is ticket 0909's
finding (`units-stage-cost.md` section 1: the stage is the camera-movement frame gap on a server-bound machine; its cuts 1-6
and 8 were proposed, cut 7 landed); moving adds about 1.3 ms of units and 1.1 ms of predraw. The models poll of job 1's
reading (below) is in the polls / prepare passes WITHOUT a frame (publish-to-ready class) and is small in the frame passes.

**(3) The slow intervals by class** (over 25 ms and 1.5x the pan's median; per launch, 36 auto pans an arm):
0.1b7: EXE-before-insertion 32 (25 of them the first frame: the unit panel's Lua at the selection, sections 4-9),
server 21 (15 middle), publish-to-ready 9 (middle), unmatched 6. Decal work: 1.56 Tree_Shadow merges a pan (11.7 ms) +
the set hand-over (5.6 ms); P(slow | decal work) 0.27 against 0.03 without.

**(4) Fix 1 alone (f - c, the same build, key on against off; Welch, job-paired)**: the server-class slow intervals
**-0.44 a pan [-0.83, -0.06]** (0.64 -> 0.19) and their excess **-9.1 ms a pan [-17.0, -1.3]**; merges on the render
thread 1.58 -> 0 a pan (1.64 a pan on the worker, 14.6 ms each). Not moved: the median interval +0.50 [-0.77, +1.78],
over 25 ms +0.69 [-2.29, +3.68], max +3.3 [-7.7, +14.3], glide +2.4 ms [-30.7, +35.6]; the set hand-over stays on the
thread (8.4 ms a pan with the key on, 5.9 off: in one pass now, where it was spread). **Why the numbers moved, or did
not**: on this save the merges are 1.6 a pan and 11.7 ms each, so they make one or two of the 6.6 slow intervals a pan;
the rest is the general frame cost of (1)-(2), which the fix does not touch. On 0917/0918's huge save (2.45 merges a pan,
38.5 ms of hitch excess a pan, section 10.3) the gain should be larger `[I: not measured on that save]`.

**(5) The first frame** (p - s +5.4 ms; first `exe` 48.4 ms in p): the selection's Lua (sections 4-9's remainder) on a
save with 21 majors; unchanged by c and f.

**Job 1 alone** (20261205-012708-375c, 01:28-02:01, order s p c f, rc 0, every file back by hash; one launch an arm,
grade C, an indication only) `[L]`: auto pans' median interval stock 14.2, 0.1b7 20.5, build key off 22.7, key on 22.0 ms;
intervals over 25 ms a pan 1.0 / 5.3 / 12.0 / 9.5. With the key on the merges ran on the worker (1.67 `on a worker` lines a
pan, 0 on the render thread) and the set hand-over stayed (9.1 ms a pan). **The `polls split:` lines name the polls stage
of 0.1b7 on this save: the models poll (`Scene::poll`'s `m_models->poll`, the city and landmark model tap of 4875,
`render_cities` / `render_landmarks`) is 88-91 % of it: per logged long pass (polls >= 4 ms, under 200 ms) polls p50 8.8 ms,
models p50 8.5 ms, p90 10.3 ms; the minimap 0.00 ms on average** (300 lines in arm c, 227 in arm f). The forest merge,
decal, live terrain and farm steps are each under 0.5 ms on average there. ~~So the next suspect for the mid game is the
models poll's cost on the render thread in front of the camera's frame.~~ (Corrected 2026-12-05 06:5x by the whole
series, item (2) above: the polls stage is a small part of the pan's frames (0.6-0.9 ms an interval while moving); the
pace gap is the drawing pass, led by the units stage. The models poll stays a cause of some publish-to-ready hitches.)

**The models poll, read further** (2026-12-05 02:15-02:30, impl-5226's successor; job 375c arm f's render.log; code at
35ed84e90) `[L]` unless marked:
- The long models polls sit almost all in passes WITHOUT a frame: 198 of 220 `polls split:` lines with a models step in
  arm f (269 of 293 in arm c) carry `frame=0`, i.e. the polls / prepare passes that run before the camera's frame (the
  publish-to-ready class of 10.3). In the frame passes the `models` stage (the model draw and `ModelsScene::beginFrame`) is
  1.9-2.4 ms on average per logged long pass, and their `polls` stage about 0.
- They come in bursts while the camera moves: the gap between two such lines p10 25 ms, **p50 71 ms**, p90 2.1 s; models
  step min 0.09, p50 8.49, max 18.08 ms (n = 220). Only 9 identity sets were published in the launch, so the 500-ms
  `publishIfChanged` rebuild is not the burst `[C: its 500-ms bound and the 9 'identity set:' lines]`.
- What the poll does each time the compositor published a new tap `[C: srv_models_scene.cpp, srv_model_tap.cpp]`:
  `ModelTapReader::poll` copies the slot, checks it, and runs the validator, which is the layer's whole
  `ModelLayerC5r::accept` (`readTap`, `resolve` against the library index, `resolveCpu`, the keep and R5 sets, the tap's
  camera rows); then the image compare, the geometry section's poll (`ModelGeomReader::poll`) and `freshness`. The models
  1s line's `copy_ms` (copy + checks + validator of the LAST frame, sampled once a second) reads **2.5-9.4 ms** in the pans
  (01:56-01:58) and 1.3-1.7 ms later in the launch, so the accept is the bulk of the step `[I]`.
- `ModelsScene::beginFrame` calls the same accept when the tap paired with the frame's Present is not the one the layer
  holds; with `pair older=19074 exact=0` and `max_lag=1` it pairs the tap of Present P - 1. Whether that second accept runs
  in every frame is not logged; the frame passes' `models` stage of about 2 ms says it is at most a small part `[I]`.
- Not the palette work of ticket 5234 (fork #52): that stays in the compositor (`shell/composite/unit_filter.cpp`), and
  touches neither `accept`, `readTap` nor `ModelTapReader::poll` (impl-5234 via dispatcher-B, 2026-12-05 02:2x).
- PLAN sent to MC-B (0136 #30932, 02:2x; no code until its GO): step 1, log only, time the accepts in the poll and in
  `beginFrame` and split `accept` into readTap / resolve / resolveCpu / sets (models 1s line, `polls split:` line); step 2
  by the numbers: one accept a frame (the poll checks structure only), or the parse and resolve on a worker with the
  pairing unchanged (P13: the layer takes a finished scene only). **Not built** (2026-12-05 06:5x): the whole series put
  the models poll among the minor classes (11.3 (2)), so the step-1 commit 18036e2c2 was reverted on the branch by a new commit
  (it stays in the history for a later ticket) and step 2 was not proposed.

### 11.4 The early-save series measured nothing (Tiny T8 with `--spawn 8`, 2026-12-05 05:03-07:1x) `[L]`

Jobs 20261205-050347-0113, -053017-8e5f, -055703-a002 (rc 0, all four arms) and -062434-2ead; the series was stopped at
the job boundary after job 4 (MC #31096, the STOP file; nothing killed). In every arm of every job the 16 skips leave the
SAME unit selected: `A` = `B` = unit 131081 (a warrior at (50, 11), 3 plots from the capital at (47, 11)), `plot_distance`
0, the selection's counts `ready 10 -> 9, waiting 0 -> 1`. So there is no auto pan, and since the job drags only the
vector of a pan, no drag either; `an5226` finds no pans. The 8 warriors made by Lua `InitUnit` in the middle of the turn
(`job5226.py spawn_lua`, `made=8` in every arm) are counted ready but the EXE's auto cycle does not move to them `[I: the
unit cycle order is built at the turn's start; not read in the DLL]`. **For a re-run**: a save whose units are the
game's own (a Small or Standard game played by autoplay to turn 20-30 on a VP 5.5 copy), or spawn and then end the turn
once (quick modes on) so the next turn starts with them; check one launch's `B` against `A` before the series (a smoke
that only checks rc 0 does not see it: smoke 3 had one pan, with the save's own second unit). The early-game claim
therefore rests on (1) of 11.3 and on the owner's own session (10.5a), not on a series of its own.

### 11.5 Causes and fixes, for the MC (2026-12-05) `[I from 11.3 unless marked]`

**The cause of the owner's "choppy" auto pan on 0.1b7**: not the auto cycle. Every frame of every camera move (auto or
manual) costs about 5.5 ms more than stock on the mid save (11.3 (1)): under lockstep (D242) the EXE waits for the
server's drawing pass, which starts at the publish and runs 14-16 ms while the camera moves (12 at rest), against 10.6-12.9
ms of the EXE's own work beside it. The auto cycle adds only (a) its first frame (+5.4 ms, the selection's Lua) and (b) the
Tree_Shadow merge hitches (1.6 a pan here, 2.45 on the huge save). At a 20 ms median every jitter of a few ms crosses 25 ms
(6.6 a pan against 0.8), which is what reads as choppy.

**The units job on the critical path** `[L: unitsline5226.py over the 12 product and fix arms of the mid series]`: per
second, median (p90) across the launch: the job (`job_ms`) 7.5-8.5 (10.3-11.5) ms = build + fog 0.8-1.0, the controller
3.0-3.4 (3.9-4.3), prepare 3.6-4.1 (5.7-6.3); the render thread's wait at the join (`join_wait_ms` mean) 3.9-4.3 (6.8-7.4)
ms; 980 units held, 15 (40 while panning over armies) animated figures drawn. The job is forked right after `decide`
(`srv_render_host.cpp`, ticket 0711) and joined in `unitShadowStep` before the shadow cast; beside it run the predraw,
the fog and 0753's record-ahead (about 3.5-4 ms), so about 4 ms of the job is the frame's critical path. **Taking the job
off the critical path is worth up to that wait: about 4 ms a frame on this save, two thirds of the +5.5 ms gap.**

Ranked levers (sizes are agent hours with tests; gains on the laptop's Large T200, per drawn frame, while moving):

| # | lever | gain | size | owner / needs |
|---|---|---|---|---|
| U1 | **0909's cut 3: Controller::apply skips the quiet units** (an index of units with a settle pending or a program that may fail, kept by the events), instead of walking all 980 held units twice | most of the controller's fixed part: about 1.5-2 of its 3.2 ms (15 of 980 units animated) | 4-6 h | epic 0042's folders (`render/src/unitanim/controller.cpp`); picture identical when the index is exact |
| U2 | **0909's cut 1: prepare split over the idle second frame-jobs worker** | about half of prepare: 1.8-2.0 ms (p90 about 3) | 8-12 h | the Architect first (frame-jobs R5: the pool never splits a job), then lead-0042 |
| U3 | **0909's cut 8, extended: record more of the pass beside the job** (the models' set-up and draw, the forest pass and the draw stage's middle, which do not read the units' output), so the wait is filled with work that must be done anyway | up to the wait left after U1-U2 (models about 2 + forest 0.5 + draw 1.1 ms of render-thread work today after the join) | 8-12 h | the Architect (0753's record-ahead design), then the frame-pacing epic 0686 |
| U4 | 0909's cuts 2, 4, 5, 6 (fillFigures once a frame, pose calls without repeated work, prepare's containers, one palette upload) | 0.5-1 ms together at 15-40 drawn | 6-8 h | epic 0042's folders; picture identical by construction |
| D1 | fix 1 of this ticket (`render_forest_decal_async`, built and measured: 11.3 (4)) | -0.44 server-class hitches a pan [-0.83, -0.06] on the mid save; more on forest-heavy maps (2.45 merges a pan on the huge save) | done | the MC: key and default (D255); product only, one set copy in flight, a new tree shadow one worker merge (10-15 ms) later |
| D2 | 10.4 fix 2: the decal set hand-over cheaper (cache `setDecals`' name checks, no second whole-set copy) | the 5.6-8.4 ms a pan of hand-over, about half `[I]` | 4-6 h | server residency; product only |

U1 + U2 together take the job from about 8 to about 4-4.5 ms, about the work already beside it, so the wait (and with it
most of the gap) goes `[I: the parts add only while the job is longer than the work beside it]`; U3 is the route when the
units grow (40 drawn while panning over armies: the job's p90 is 10.3-11.5 ms). Expected after U1-U2: the moving frame from
about 20 to about 16-17 ms against stock's 14.7; the rest is the predraw's move cost (+1.1 ms while moving) and the
serial pass. None changes stock behaviour or the picture; none costs memory beyond U2's second pose memo (small). Each
needs its own ticket and an oldpc or laptop A/B (PERFORMANCE.md) with the per-part `units 1s` numbers as the explanation.

**Follow-ups proposed**: (F1) the early-game re-run of 11.4 with a natural save (n = 6, arms s and p, about 3 h of laptop
jobs, plus a save made by autoplay, about 1 h); (F2) tickets for U1-U4 under 0686 / 0042 (U2 and U3 after the Architect);
(F3) D2.

### 11.5a Fix 1 and D242: can the later tree shadow show a picture the interface does not match? (2026-12-05) 

Asked by the MC (#31109) before the key keeps default 1. **Answer: no** `[C, L]`; it lengthens a delay that exists with the
key off as well, and that delay is inside the world picture. It is not a mismatch between the interface and the world.
- **What D242 binds** (the owner, 2026-11-22): the composite's lockstep shows every EXE frame over the server's picture of
  the SAME camera, never an older world, however slow. Fix 1 changes neither the camera, nor the pairing, nor the
  lockstep's wait: `decide()` and the frame hold wait only for the fog and the height field (`Scene::holdReasons`:
  `VPHOLD_FOG_*`, `VPHOLD_NO_FIELD`, `srv_render_scene.h` and `vp_frame.h`), never for a decal set, with the key on or off
  `[C]`. So which decal generation a frame holds was never tied to the camera frame. Fix 1 changes only how soon a
  generation exists.
- **What the interface shows of trees and their shadows**: nothing. The EXE's interface (unit flags, city banners, the
  plot's tooltip and yields, the selection) depicts features (a plot has a forest) but no tree shadow. The trees
  themselves are drawn by the server's forest module from its own build at once. Only their Tree_Shadow decal on the
  ground goes through the decal set, the residency and the tiles' re-bake `[C: srv_forest_scene.cpp, 10.3]`.
- **The delay, key off and on** `[L: perf/evidence/5226/rebake5226.py over the mid series' c and f arms, 6 launches each]`:
  - From a forest decal generation's publication to its last re-baked land tile, p50 342-480 ms (p90 686-1,082) with the
    key off, and p50 326-439 ms (p90 700-842) with it on: the same within the spread.
  - Fix 1 puts one worker merge in front of the publication: p50 7.9-10.1 ms, max 13.3 ms. The render thread's merges with
    the key off were p50 4.4-6.0, max 11.0 ms, and the key on keeps only the synchronous merges of a load or a new tap
    set (4 a launch).
  - So the shadow of a newly built (or removed) tree reaches the picture about 2-3 % later than it already does: one
    frame at most, on top of a third of a second.
- **Bounded** `[C: ForestScene::asyncStart / asyncCollect / asyncAllReady / asyncReset]`: at most one merge is in flight.
  Changes that arrive meanwhile wait for the next start, taken at the next poll after it finishes. A new tap set or a
  load merges on the caller's thread with every change so far and drops what is in flight. A change therefore waits at
  most about two worker merges. The residency still gets the set before the changes that need it (P13).
- **The real deviation is the existing one** `[I]`: stock bakes the shadow with the tree, and the product shows a tree
  without its ground shadow (or the shadow of a removed tree) for about 0.3-1 s after the change. That is a D66
  pixel-faithfulness lag of the decal re-bake path, present before this ticket and not caused by fix 1. It is worth a
  ticket of its own, under the decal residency's owner.
- **NOTE for a new ticket** (MC #31124; filed by the MC as ticket 5243, `tracker/issues/5243-tree-shadow-lag.md`; *2026-12-06,
  5243: measured per cause and fixed by making every record's decal ahead, section 13; "stock bakes the shadow with the
  tree" above is `[I]`, 13.2*). Title: "Tree shadows reach the ground 0.3-1 s
  after their trees (D66)". Measured on the 0.1b7 mid save (Large T200, laptop tb1-55, VP 5.5, 2026-12-05, 12 launches)
  `[L]`:
  - A forest Tree_Shadow decal generation's last re-baked land tile lands p50 326-480 ms and p90 686-1,082 ms after its
    publication, max 1,192 ms; 10-12 forest generations a launch.
  - The tiles are raised in the publishing pass, and the re-bake runs in the tile source's idle slices (`Scene::idle`,
    none while a camera waits), so the delay grows while the camera moves `[I]`.
  - Stock draws the shadow with its tree, so in the product a newly built tree stands without its ground shadow, and a
    removed tree's shadow stays, for that time.
  - Candidate routes `[I]`: bake the raised decal tiles in the frame's pre-draw for the tiles in view, as the pre-draw
    bakes already do; or draw the forest's shadow decals directly over the baked ground until their tiles are re-baked.
  - Reader: `perf/evidence/5226/rebake5226.py <arm folders>`.

### 11.6 Not verified

- The early game (11.4): no series; the claim that early-game pans pay the same per-frame cost is inferred from the mid
  save, the drags and the owner's own session (10.5a), not measured.
- The "same-length manual pan" control: the job's drag travels 124.8 world units against the auto pan's 470 (both arms
  the same); the per-frame cost is compared, not the whole pan's.
- The vsync-on pair (allowed last in MC-B's window) was not run: the window was used by the series.
- Fix 1's gain on the huge, forest-heavy save of 10.3 (the mid save has 1.6 merges a pan). (The rebuild on the merged head
  was done 2026-12-05 06:58-07:09: the forest scene tests 31/31 plain and 31/31 ASan, server.exe at the lock OK; the
  measured binaries are the 01:1x build at 35ed84e90 before `main` was merged; rule A passed 2026-12-05 11:58 at
  4acbe3d69: render-host 321, scenebundle-programs 5, scenebundle-py 42, offline-equals-live 17 passed, none failed or
  skipped.)
- U1-U4's gains are read from 0909's per-part data and this series' `units 1s` parts, not measured as cuts.

### 10.6 Commands

```
python -X utf8 -m unittest discover -s perf/evidence/5226 -p test_an5226.py
python -X utf8 perf/evidence/5226/an5226.py F:/c5-64bit-work/0917/series/2026* --tsv perf/evidence/5226/an5226-0917.tsv --json <f>
python -X utf8 perf/evidence/5226/an5226.py F:/c5-64bit-work/0918/series3/20261129-1[89]* F:/c5-64bit-work/0918/series3/20261129-20* \
  --base product --tsv perf/evidence/5226/an5226-0918.tsv --json <f>      # about 1 min each (plain python: OpenCV import)
# section 11 (2026-12-05): every helper's tests, then the mid series
python -X utf8 -m unittest discover -s perf/evidence/5226 -p "test_*5226.py"           # 10 tests
python -X utf8 perf/evidence/5226/an5226.py F:/c5-64bit-work/5226/mid/2026* --base stock --tsv perf/evidence/5226/an5226-mid.tsv --json <f>
python -X utf8 perf/evidence/5226/an5226.py F:/c5-64bit-work/5226/mid/2026* --base control --arms control,fix --json <f2>   # f - c
python -I -X utf8 perf/evidence/5226/stages5226.py <f>
python -I -X utf8 perf/evidence/5226/movestages5226.py F:/c5-64bit-work/5226/mid/2026*/out/product      # moving vs rest
python -I -X utf8 perf/evidence/5226/unitsline5226.py F:/c5-64bit-work/5226/mid/2026*/out/product/render.log   # units job parts
python -I -X utf8 perf/evidence/5226/rebake5226.py F:/c5-64bit-work/5226/mid/2026*/out/control F:/c5-64bit-work/5226/mid/2026*/out/fix   # 11.5a
# fix 1's suites and server.exe on the merged head (forest tests plain + ASan, server at the lock with the 01:0x deps):
bash C:/c5-64bit-work/5226/rebuild2.sh      # outside git; its steps: test_forest_build.py --out <B>/forest [--asan], the exe, build_server.py --deps
# the series themselves (laptop, under a TB_GRANT; the job runs the submitting HEAD: commit first)
N0=0 ORDERS="spcf pcfs cfsp fspc fcps sfcp" bash perf/evidence/5226/midseries.sh      # OUT F:/c5-64bit-work/5226/mid, about 33 min a job
# stop at a job boundary: touch <OUT>/STOP
```

## 12. U2 step 1: the units' prepare in three phases on one thread (ticket 5240, impl-5240, 2026-12-05/06)

The Architect's design: [architect-2026-12-05-units-prepare-split.md](../07-architecture-decisions/architect-2026-12-05-units-prepare-split.md)
(sections 4 and 9, step 1). Branch `task-5240-units-prepare-3phase`. Step 2 (the pure range and the helpers in the frame
jobs) is ticket 5250. Marks: `[C]` read in the branch's code, `[L]` run here (workstation, offline, no game), `[I]` inferred.

### 12.1 The change `[C]`

`UnitRenderer::prepare` (`render/src/units/draw.cpp`) now runs three phases; the one-pass prepare before 5240 is kept
unchanged as `prepareOnePass`, the **reference path**, behind `UnitRenderer::setPrepareReference(true)` (default off: the
new path). No server key (MC #31957); no installer option (D255: none needed).

- **Resolve** (calling thread, scene order): the one-pass loop with the arithmetic taken out. Players, colour, art cache
  (`rowOf`, `loadRow`), the figure map, placement, the draws list built straight into the plan, and per placed figure and
  mesh that needs a pose the pose source's new `PoseSource::resolve` (units.h). A unit that fails keeps nothing and takes
  no block (its draws and pose items are rolled back). Each unit that passes gets `first_block`, its block numbers in
  `MeshDraw::blocks` and its static cb0 slots as if every unit succeeds; `out.palette` is sized once.
- **Evaluate** (`evaluateUnit`, a free function in draw.cpp over a const `UnitWork`, the claimer's `PoseScratch`, the
  unit's own `UnitSlot`): `evaluatePose` (pose.h) per pose item, the identity rows and the bone rows written straight into
  the unit's palette region, the two header rows, `staticCb0` / `yawRows` into the draw's cb0 slot. How it runs is
  `UnitRenderer::setEvaluateRunner(runner)`: `runner(n, fn)` calls `fn(i, slot)` once per unit, slot < 4
  (`kEvaluateSlots`); null = a loop in order on the calling thread, slot 0. This is the seam ticket 5250's range uses:
  since 5250 (2026-12-06) the server's units host sets it to `FrameJob::runRange` (the frame job's pure range, helped by the
  render thread at the join and, with `render_frame_jobs_help=all`, an idle worker; [units-stage-cost.md](units-stage-cost.md) 11).
- **Emit** (calling thread): a unit that failed in the evaluation keeps nothing; every later unit's palette region is moved
  down (`memmove`) and its `first_block` and block numbers lowered (the compaction); draws without instances are dropped;
  `out.blocks` and `out.palette`'s size set.
- **The pose split** (pose.h, pose.cpp): `ModulePose::resolve` / `resolveProgram` do what `rows` / `rowsProgram` /
  `memoRows` do up to the arithmetic, with their statuses and messages, cache calls (`model`, `usableClip`, so the
  ClipCache fills and 5215's dropped-clip swap happen here) and counters (`samples`, `worldHits`, `worldSamples`), and
  append a `PoseWork` item (Identity, Sample, Program, Reuse, or Rows for a source that does not split) to a
  `PoseResolve`. `evaluatePose(ctx, i, scratch, out, fail)` computes the rows. `sampleWorld`, `programWorld` and
  `paletteOf` became thin wrappers of `sampleWorldWith`, `programWorldWith`, `paletteOfWith`, which take the containers
  from the caller: the reference path and the evaluation run the same arithmetic functions (risk 5).
- **The memo per figure** (design 4.3): decided in the resolve: an item whose figure already has a Sample or Program item
  with the same PoseModel, skeleton and pose (clip binding, t bits and loop rule; or the same program object) becomes a
  Reuse of that item's world slot (slots numbered per figure, kept in the scratch). The old ring of 8 stays for `rows()`.
- **The controller's source** (`controller_pose.h/.cpp`): `ControllerPose::resolve` does `rows()`'s look-up and mask
  resolve, then `ModulePose::resolveProgram`. A program whose masks are resolved by binding (4410) is kept per (model
  file, skeleton) for the frame in `Entry::split` (objects that never move; storage reused; `setProgram` resets the count):
  `rows()` keeps one resolved copy and overwrites it when the pair changes, which an evaluation after the resolve would
  read wrongly for a figure whose meshes use two skeletons.
- Sources that do not split (tests' fixed sources, the oracle) are asked `rows()` in the resolve; their 96 rows are kept in
  `PoseResolve::rows` and copied in the evaluation.

**Two deviations from the design, both for exactness** `[C]`:
1. programWorld's two basis checks ("blend of clips in different file bases", "a rest bone and a clip in different file
   bases") are made in the **resolve**, not the evaluation. They read only the bindings (each Sample's clip basis, and
   which bones a node leaves at rest: a Sample when its clip has no track for the bone, a Blend when both inputs do), so
   they can be made there in node order (`restMixAt` in pose.cpp computes the rest flags only in the rare case of a node
   whose basis differs from the model's). With them in the resolve the first failure of a unit in figure-mesh order is
   the one the one-pass rule reports, and the resolve stops where it stopped. The evaluation's only remaining failure is
   `world_from_local`'s, which cannot happen on a PoseModel `buildPoseModel` accepted (it refuses a parent at or after its
   child, the only other refusal). So the compaction has no natural trigger: `setEvaluateFailureForTests(pred)` makes a
   unit fail in the evaluation after writing its rows, for the compaction's tests.
2. The memo is decided in the resolve, not in the evaluation: the counters are exact per frame without summing slots,
   and the evaluation is order-free (a Reuse needs only an earlier item of the same unit, which the same call evaluates).

Counters that differ from the reference path by design: `worldHits` / `worldSamples` (per figure, not the ring's
cross-figure hits), `droppedRequests` on the program path (a Sample node's swap counts once per figure sample, where the
ring skipped it on a cross-figure hit), `sampleMs` (not counted on the new path). None is in a plan, a picture or
`units 1s` (`grep` of server/: no caller reads them; bench_frame prints the hits).

What 0909's cuts 4 and 5 this contains `[C]`: no per-call vectors in the evaluation (`local`, `world`, the program's
poses, `skin`, `rows` in the scratch), one identity fill per pose (the rows are written once into the palette, not into
an array and copied), checkProgram still once per mesh (it stays in the resolve, as in `memoRows`), the palette written
once into the plan (no per-unit vector copied into `out.palette`). Not in it: `figIn` / `drawOf` maps per unit (`drawOf`
became a per-member offset vector; `figIn` stays), cuts 2 and 6 (U4).

### 12.2 Tests `[L, 2026-12-06, workstation, F:/c5-64bit-work/5240/rb, Release]`

- `render/tests/units/test_pose.cpp` (ctest `c5r_units_test_pose`, synthetic, no game file), new cases:
  **split_rows_byte_equal**: two ModulePoses, `rows()`/`rowsProgram()` against `resolve()`/`resolveProgram()` then
  `evaluatePose()` (the frame resolved first, evaluated after, one scratch), 4 frames x 23 figures x 4 meshes (Body and
  Legs on skeleton 0, Cart on skeleton 1, Prop without bindings), stock and y-up models: 263 requests evaluated byte-equal,
  105 failures with the same code and message (7 distinct: a clip in no source, not named, not earlier nodes, a mask out
  of range, a weight not finite, a blend of clips in different file bases, a rest bone against a clip in another basis),
  61 memo reuses, 122 samples, 80 identity; the same clip files read. **split_memo_per_figure**: Sample, Reuse, Sample
  (Cart: another skeleton), Identity per figure; counters 2 hits, 4 samples. 15 of 15 cases pass.
- `render/tests/units/test_prepare_phases.cpp` (ctest `c5r_units_test_prepare_phases`, new; real art: the install, the
  0327 database copy, 4354's catalogue of 229 art rows plus one that does not load), two renderers, reference and new,
  each with its own pose source and caches, plans compared field by field and the palette byte for byte:
  - **phases_equal_reference_module** (ModulePose): 3 seeds x 60 frames x 1-3 wrap copies: 367 prepare calls equal,
    8,494 units drawn, 3,984 unit failures (BadInput 236, ClipNotFound 3,112, NoArtRow 215, PlacementFailed 421), 148
    dropped-clip requests (the loader refuses `archer_shuffle.gr2` as undecodable); evaluation in order, in reverse and
    shuffled over the 4 slots.
  - **phases_equal_reference_controller** (ControllerPose, 51,088 programs: Sample, blends, masks with bones, masks named
    by binding, five-node chains, dropped-clip Samples, figures without a program, programs failing their checks): 357
    calls equal, 8,137 drawn, 4,001 failures.
  - **phases_equal_reference_rows_only** (a source that does not split): 367 calls equal.
  - **evaluate_failure_compaction**: 24 frames x 5 sets (the first, a middle, the last unit, two, all): 120 cases, 571
    units failed in the evaluation, every plan equal to an oracle written in the test from the reference plan.
  - **evaluate_allocates_nothing** (the failing-first property): heap allocations in the evaluation per frame (a counting
    `operator new` in the test): controller `0:30 1:0 ... 11:0`, module `0:18 1:0 ... 11:0`; the ModulePose's and the
    ClipCache's counters unchanged across every evaluation (no cache asked).
  5 of 5 pass (`perf/evidence/5240/tests-plain.txt`).
- **Failing-first** (`perf/evidence/5240/ff5240.sh`, `failing-first.txt`, 2026-12-06 01:4x): both test files built on a
  copy of main 9711c2baa: neither builds (no `setPrepareReference`, `setEvaluateRunner`, `EvaluateFn`,
  `kEvaluateSlots`; no `PoseResolve`, `PoseScratch`, `PoseWork`, `resolve`, `resolveProgram`).
- **Mutations** (`mut5240.sh`, `mutations.txt`, 01:2x-01:4x; each mutant built, its test run): M1 the compaction left out
  (no `memmove`): 73 FAIL lines in test_prepare_phases (palette rows); M2 the block numbers not lowered: 73 (block
  numbers); M3 the figure memo keyed without the skeleton: 22 in test_pose (the Cart mesh, program path). 3 of 3 caught.
  (Whether M3 also fails test_prepare_phases on the real catalogue was not run.)
- Trap met: copies of the whole tree (`git archive | tar`) for these runs crawled on F: while F: was saturated (about
  8 KB/s; Git Bash's tar stalled twice); the scripts now archive to a file only what `render/build.py` reads (render,
  models, exebuild, deps, server/src, shell/common, shell/tools, tools/release, tools/exebuild, tools/testrun,
  perf/quietlock: about 50 MB) and extract with Windows' `tar.exe` on C:, a few seconds.
- Offline cost, an INDICATION (COMMON 23; the loaded workstation, the first frames' loads included, the two sides in
  turns): prepare total, reference against three phases: module 9,888 / 9,479 ms (-4 %), controller 11,926 / 11,229 ms
  (-6 %), rows-only 10,206 / 10,210 ms (no split, as expected). Not a result: the live series decides (12.5).

### 12.3 Suites and builders `[L, 2026-12-06, C:/c5-64bit-work/5240, head 165cdbb52 (main merged)]`

`perf/evidence/5240/allb5240.sh` (5239's form; `acceptance.txt`, `allb-chain.txt`): the whole render tree builds (473
targets, clang-cl); render ctest `c5r_unitanim|c5r_units_` plain 46/46; test_scene_units 175/175; test_units_extras 14/14;
unitfeed pytest 25 passed; trigger scene and unit shadow built; effect routes and the units fights, queue, records, seed
runners 0 failing; ASan (MSVC): build_units_tests `--asan` and test_scene_units 175/175 (peak 1,582 MB); the render ctest
`c5r_unitanim|c5r_units_` under `--asan` 46/46, 0 ASan reports (test_prepare_phases takes 2,539 s under ASan, about
3 min plain). The ASan render build first failed on the new
test (MSVC /W4 /WX C4457: a constructor parameter hidden by a loop variable; clang-cl does not warn): fixed. The whole
render ctest (116 tests) was not run to the end (stopped at 17/116 when F: saturated and the bake/decal tests crawled);
only the units' 46 ran. Rule A: run 2026-12-06, PASS (12.5; was "not run (12.4)").

### 12.5 Rule A `[L, 2026-12-06 08:39-09:30 EST, workstation, impl-5240ra, head e7210dae3 = d279e9ef2 + main 1a8ab2457]`

`run_all.py --only render-host --only scenebundle-programs --only scenebundle-py --only offline-equals-live
--sb-timeout-scale 2` through `quietlock.py run`, alone on 0136 (RULE A START #32762, END #32870), EXE copy build 4390913,
`C5_SCENE_LIBRARY` on the C: copy (run_all's scenelib check OK: 17 bundles, synced 2026-12-05 17:38), asset root
mods548-vt, out `C:/c5-64bit-work/5240/rulea` (867 MB): exit 0, `run_all: OK: 4 suite(s) passed (plain)`. render-host
326 passed (1,210 s); scenebundle-programs 5 passed (512 s, no timeout); scenebundle-py 42 passed (184 s);
offline-equals-live 17 passed, 1 xfailed (693 s): the xfailed case is `C5H-0742-OVERTAKE_0009_20261204-055050`, the
eighth in sorted order, held by 5262's dated `KNOWN_GAPS` entry (5237's walk stop, not 5240). So every live-recorded
bundle replays byte-equal through the three-phase prepare. Trap met: the first attempt stopped in 1 s at the c5render
build because main's catalogue (hash 99b0affcd0351a3d, `exebuild/symbols/shell.tsv` grew) had no EXE tables yet; runbook
1.14's two `gen_table.py` commands made them (498 of 498 each), then the run went through.

### 12.4 Not verified

- (Done 2026-12-06, 12.5: rule A passed. Replaced: "Rule A ... requested on 0136 ... no live-recorded bundle was
  replayed through the new path in this session.")
- The live series of the design (laptop, n = 6 an arm, base / step 1 / step 1 with `render_frame_jobs=0`): not run in
  this session; the workstation has no game runs until 5229 lifts its stop (MC 2026-12-05 23:2x), and the laptop needs
  MC-B's window. So section 7's two questions (was U1's +0.95 ms while moving the heap; why the job is slower on a worker
  than inline) are still open, and the bar "prepare not slower in any window" is not measured.
- That no multi-skeleton figure of the real catalogue met the memo: the synthetic Cart covers it (and catches mutation M3).
- (2026-12-06, ticket 5250, step 2: answered in part.) The evaluation's thread-independence, which step 1 only exercised
  on one thread in any order and slot: now run on 1, 2 and 3 real claimers of the frame-jobs pool, under the jitter,
  plans byte-equal to the reference path on the real catalogue, and the frozen check saw no resolve cache written while
  a range was open ([units-stage-cost.md](units-stage-cost.md) 11.3). Still open: the live series of step 1 and of step 2
  (step 2's `perf/evidence/5250/job5250.py`, arms help 0 / join / all); section 7's two questions of the design stay
  unanswered until one of them runs.

## 13. Tree shadows with their trees (ticket 5243, impl-5243, 2026-12-06)

Written 2026-12-06 from 10:48 EST by impl-5243 (account B, branch `task-5243-tree-shadow-lag`, from main 75b3a26ed). The
question (11.5a's note): after a forest change the server's Tree_Shadow decals reach the ground 0.3-1 s after their trees.
Offline only (MC-B #33002): the code, 5226's logs read-only, the forest scene's cases. **Answer: 89 % of the lagging
changes are a plot's FIRST build in a view, and the time is the idle re-bake of the raised tiles (p50 373 ms), not the
merge (7-9 ms) or the set (4 ms). Fix: every forest / jungle record's decal is made ahead, at the table's apply and at a
record's change, so a plot's first build in a view changes no decal: nothing to merge, raise or re-bake, and the tiles
the bake-ahead made already hold the shadow when the trees are first drawn.**

### 13.1 Where the time goes, per cause `[C, L]`

The path `[C: srv_forest_scene.cpp, srv_render_scene.cpp forestDecalPoll, srv_residency_source.cpp decalChanges,
residency.cpp idle]`: (a) `drawStage` builds a plot the first frame its centre is inside a view (frustum + 64 units, as
stock's 0x654420), and `hook` -> `addShadow` pends its decal; (b) the next poll merges every decal into a new whole set
(`composeDecals`; with `render_forest_decal_async=1` on a worker, taken at a later poll); (c) the residency takes the set on
the render thread (`setDecals`); (d) the change raises the decal's tiles; (e) the idle slices re-bake them
(`render_bake_stale_before_draw=0`: a stale visible tile is drawn with its old bake until then, issue 0140), one bake a
slice when a camera waits (`render_bake_yield=1`). (a) is not logged; it lasts at most one pass.

`server/evidence/5243/lag5243.py` (tests `test_lag5243.py`, 4/4) over 5226's mid series (Large T200, laptop tb1-55, 0.1b7
build of 35ed84e90, 6 launches an arm, `F:/c5-64bit-work/5226/mid`, read 2026-12-06 11:1x) `[L]`:

| arm | forest generations with land tiles (first sight / cut / ?) | (b) merge, ms p50 / p90 | (c) set, ms p50 / p90 | (e) raise to the last re-bake, ms p50 / p90 / max |
|---|---|---|---|---|
| c (`render_forest_decal_async=0`) | 69 (61 / 6 / 2) | 6.8 / 9.6 (render thread) | 3.3 / 4.9 | **379.8 / 848.5 / 1,139.1** |
| f (`=1`) | 71 (64 / 6 / 1) | 8.5 / 10.8 (worker) | 4.8 / 6.4 | **361.8 / 796.1 / 1,191.6** |

- (e) is 95-98 % of the delay in both arms. First-sight generations p50 372-394 ms, cut rebuilds p50 211-328 ms.
- Per tile: generations of 1-8 land tiles (103 of 140) take p50 342 ms, **68 ms a tile**; the load's first view (55
  tiles, at rest) 8.5 ms a tile. While the camera moves the idle slice bakes about one tile a pass (`pipeline steps 1s:
  idle n=40` at 40 passes a second, 01:57:35 in job 375c's f arm), and the forest's tiles, at the view's edge, wait behind
  stale tiles nearer the view (the idle order is rings from the visible set `[C: residency.cpp idle]`). The generations
  still re-baking at the raise: 0 -> p50 213 ms, 2-6 -> p50 366-479 ms `[L, the same TSV]`.
- So no faster merge (fix 2 of 10.4) or set can close the gap; the tiles have to be baked before the trees appear.

### 13.2 What stock does `[C, L from earlier sections; I where marked]`

Stock adds a plot's Tree_Shadow decal the first frame the plot is in a view (0x439E00 -> 0x770EE0; `trees.md` 2.5) and
AddDecal invalidates its tiles (+0x1CC; `terrain-bake-residency.md` 3.2). A tile already baked for the view (state 3) is
**not** re-baked while it stays in view (`terrain-bake-residency.md` 3.3, live road, 70.8 s); a tile entering the view
from the bake-ahead (state 1 -> request 3) is baked for the view within the frame's bake budget `[C: 3.5.1 of
terrain-bake-passes.md]`, and with the decal added in the same cull it would hold the shadow `[I: the order of 0x439E00
and the terrain cull in one frame is not traced]`. So 11.5a's "stock draws the shadow with its tree" is `[I]`, likely
for plots entering the view in a pan and not for a tile already in view. The fix below does not depend on it: the server
shows every tree's shadow in the tree's first frame, which is the picture D66 asks for wherever stock gets it right.

### 13.3 The fix: shadows made ahead (`render_forest_shadow_ahead`, default 1) `[C]`

Commit 16c098b88 and after on the branch; files `server/src/forest/srv_forest_scene.{h,cpp}`, the key in
`srv_render_host.cpp` / `srv_render_scene.{h,cpp}`, the player's line in `server/tools/sceneshot/sceneshot.cpp`.
- **At the table's apply** (a load, a re-read, new ids: `applyAll` -> `loadMarks`): `loadMarks` already builds every
  record's blocks and decal to set stock's tile marks (20-26 ms for the mid save's 228 records on the laptop, 5226's logs)
  and threw the decals away; now they are kept as the plots' own (`m_shadows`, pended as one change). The load's first
  composed set holds them, so the bake-ahead bakes them in and the first view needs no re-bake (the mid save's first view
  re-baked 55 tiles 373 ms after the first frame before).
- **A plot's first build in a view** (`drawStage`) runs as before; `addShadow` finds the same decal (hash and quads) and
  changes nothing: no merge, no change, no raise. Counted `seen_kept` / `seen_changed`.
- **A record's add or change** (`onBatch` -> `applyPlot` -> `aheadPlot`): its decal is made at once (its old one was dropped
  by the change), whether or not it is in a view.
- **The cut** (`pollCut`): the plots built in a view keep 4553's rule (`rebuildBuilt`, every built plot at once); the others
  are refreshed by a pass (`aheadRestart` / `aheadStep` / `aheadApply`): `kShadowAheadPerPoll` = 8 plots a poll (about 0.8
  ms on the laptop), their changes handed on as ONE change at the pass's end; a cut change during a pass hands on what it
  built and starts again (so changes closer than a pass still move the decals on). The same pass after a live window
  (4904), the field applied again (a device rebuild) and a new cut source. A plot seen during a pass is built under the cut
  in force; if the pass has not reached it its decal changes then, as before 5243 (the only remaining lag of this kind, for
  the 1-3 s after a cut change). The load's own cut changes (gens 2-3 at 0.6-2.6 s after the table on the mid save, 5226's
  logs) are such passes, before the first drawn frame.
- **Kept as before**: the area marks (stock's tile+0x300 bits), the merge and its worker (5226), the residency, D242's holds
  (`Scene::holdReasons` never waits for a decal set). In-view changes (a forest planted or cut in view, a cut rebuild of a
  seen plot) still go through the idle re-bake (p50 211-328 ms); stock does not re-bake such a tile in view at all (13.2).
- **What a player sees besides the lag** `[I]`: nothing. A plot not yet built in a view now has its shadow in the baked
  tiles, but that shadow is visible only on screen: its quads lie within the plot's trees plus 6 units, so a quad on
  screen means a plot centre within the view's 64-unit margin, which is a plot built in a view (stock builds it then
  too). Under the fog the baked shadow is covered as the plot's trees are. A refresh pass costs the polls stage up to
  about 0.8 ms a poll for ceil(n / 8) polls after a cut change (mid about 25, huge about 65 polls); cut changes are rare in
  play (5 a launch on the mid series, 3 of them at the load) `[L: 5226's forest 1s lines]`.
- **The replay**: `spanState` lists every decal's plot when the option is on (forest.bin's `built`, no format change), the
  player restores them as built plots; the bundle records `render_forest_shadow_ahead` and the player uses it (absent = 0:
  bundles before 5243). `[I]` a refresh pass under way at the span's start restores those plots under the span's cut.
- **Logs**: `forest: shadows ahead: N Tree_Shadow decals made at the table's apply ...`, `forest: shadows ahead: refreshed
  after <why>: ... decals changed, X ms in P polls`; `forest 1s:` gains `| ahead made= seen_kept= seen_changed= passes=
  pass_changed= pending=` with the key on. `lag5243.py` reads the effect: with the key on, the first-sight generations
  should be gone.

### 13.4 Cost `[C, I; measured offline in 13.5]`

- **CPU at the load**: none new for the builds (loadMarks built them already); one copy of each decal into `m_shadows`.
- **Memory** (8-byte vertices, about 690 a decal: 5226's merge lines, 11,550 vertices for 17 decals): mid 228 decals about
  1.2 MB, huge 584 records (0917's logs) about 3.2 MB in `m_shadows`, the same again in the merged set and once more while
  a worker merge runs; against today's seen plots only (mid 29: 0.16 MB; huge 64: 0.35 MB). So +2.5 MB (mid) to +8.5 MB
  (huge) of server memory at most `[I: arithmetic]`.
- **Each merge on the render thread** (a new tap set, the roads' or farm's compose, a load: `composeDecals`) copies every
  decal: the merged set grows from the tap's plus the seen shadows to the tap's plus every record's (huge: 0.79 M tap
  vertices + 0.40 M shadow vertices instead of + 0.04 M). From 5226's and 0917's merge lines (`lag5243.py --merge-fit`): ms
  = a + b tap_kdecals + c shadow_kvertices, c = 0.029 ms a thousand vertices on 0917's huge series (429 merges, rms 2.1
  ms) and 0.22-0.25 on 5226's mid series (123 + 71 merges; there the shadow count grows with the session, so c is
  confounded) `[L fit, I as a cost]`: +10 to +35 ms a merge by the fits, an upper bound. *Replaced by the direct measure
  (2026-12-06 13:3x, `shadow_ahead_merge_cost`, workstation, plain Release, two runs, other teams' plain builds beside it:
  an indication, not a timing result)* `[L]`: mergeShadows of a synthetic tap set without a walk, the median of 7 merges:
  **mid sizes** (9,080 tap decals / 0.41 M vertices) 29 shadows 2.89-2.95 ms against every record's 228 4.16-4.48 ms,
  **+1.3 to +1.5 ms a merge**; **huge sizes** (17,700 / 0.80 M) 64 shadows 6.47-6.76 ms against 584 8.81-10.26 ms, **+2.3
  to +3.5 ms a merge**. So the fits' coefficients were confounded; a laptop is about 1.5-2x slower than the workstation
  (5226's logs: huge merges 7-17 ms there) `[I]`.
- **The pan merges go away**: 5226's 2.45 merges a pan on the huge save (11-12 a launch on the mid series), each a worker
  merge plus a 4-6 ms set hand-over on the render thread, become 0 at first sight.
- **Re-bakes**: none new in play; at the load, the forest tiles already baked when the forest's first set arrives are
  re-baked once in the bake-ahead (on the mid save few: 35 tiles had a bake when the tap's first generation was raised,
  01:55:29 in job 375c's f arm, 9 s before the first drawn frame) `[I]`.

### 13.5 Tests

Runs `[L]` (workstation, `run_all.py --only forest-scene`, out `C:/c5-64bit-work/5243/ra`, EXE copy 4390913):
- 2026-12-06 13:22-13:32 (head a765f3cb6): built (c5render 197 s, forest 260 s); 33 of 35 cases passed; `shadow_ahead`
  and `shadow_ahead_off_fails` failed on the test's camera (the main camera sees every plot of the 32-record table, so
  nothing was left to make ahead), fixed in f948fae79 (a narrow camera panned a plot east).
- 2026-12-06 15:25-15:32 (head 1b5c7f5d2, main merged): built (c5render 131 s, forest 194 s); **36 of 37 cases passed**,
  every 5243 case among them (`shadow_ahead`, `shadow_ahead_off_fails`: the option off fails at "a plot's first build in
  a view changed the decals", `shadow_ahead_cut`: 32 decals, 16 plots not built in a view, the passes 4 and 2 polls,
  `shadow_ahead_merge_cost`, `host_config`) and 5226's; `ids_wait_reads` failed on time ("counted 200 held 2362", a
  load-sensitive case of 0961: eight plain GAPs and an LTO link ran beside it, MC-B #33475; it passed in the 13:2x run).
- **ASan** 2026-12-06 17:37-17:44 (impl-5243b, head 9d62b21e7 = this branch with main 8f3aeda2d merged; out
  `F:/c5-64bit-work/5243/ra-asan`, a new tree on F: under MC-B #33666; beside two plain GAPs): built (c5render-asan
  143 s, forest `/fsanitize=address` 86 s); the 37 cases ran to the end in 212 s, **36 passed**, every 5243 case among
  them; **no memory error**: the ASan report folder `asan-logs/forest-scene` stayed empty and no log has an
  AddressSanitizer or LeakSanitizer line. The one failure is again `ids_wait_reads` on time ("counted 200 held 2382"),
  main's 0961 case, which the change does not touch: a known flake under load (the check's strict `counted > 200`;
  [terrain-bake-slow-first-use.md](../05-graphics-composition/terrain-bake-slow-first-use.md) 7.7). (Replaced 2026-12-06: "ASan: NOT RUN", C: under the 46 GiB guard
  from 15:3x; the guard for this run was 43 GiB, its trees being on F:.)

Forest scene cases (`server/tests/render/forest/test_forest_scene.cpp`): `shadow_ahead` (the load's change holds every
record's decal; a narrow and then the main camera build plots for the first time with no change, no merge and the same
set; the decals equal a scene's without the option after the same frames; a record's add makes its decal at once; the
span state and a restored scene; a new load), `shadow_ahead_off_fails` (the same case with the option off must fail at
"a plot's first build in a view changed the decals": the failing-first form), `shadow_ahead_cut` (a new cut source and its
first grid, a full cut, two changes closer than a pass: the plots not built in a view refreshed in ceil(n / 8) polls,
one change at the end, the decals equal the plot built under the cut in force), `shadow_ahead_merge_cost` (an indication:
mergeShadows of synthetic mid / huge tap sets with the seen against every record's shadows), `host_config` (the key's 0 / 1
/ refusal). Also `test_render_host.py` (the key's refusals) and `test_recorder_host.py` (the bundle records "1"), run in
rule A.

### 13.6 Not verified

- Live: measured in 13.8. A first try (2026-12-06 19:00, job 20261206-185943-85cb) did not reach the game `[L]`: this
  branch's server.exe and x64 DLL swapped into the 0.1b7 installation ended the server at the save load with "save-read:
  the DLL threw a C++ exception while reading the save in ICvNetLoadGameInfo1::Read(FDataStream &) (FMemoryStream::ReadIt:
  read past the end of the stream)". Cause (ticket 5282, corrected 2026-12-06 20:4x; it replaced "the older pin's save on
  the newer pin's DLL" [I]): a MIXED set, 0.1b7's proxy from before ticket 5248 beside a server from after it (every
  Write* fails "bad arguments", then the read fails); the save and the DLL were fine
  ([cut-saves.md](../03-dll-engine-boundary/cut-saves.md) 5; runbook TRAP: never swap a server without its own proxy).
  tb1-55 was put back by `server/evidence/5243/recover5243.py` (job 20261206-191436-5fb9, every hash back).
- Stock's own timing at first sight (13.2) is `[I]`.
- (Measured 2026-12-07 in 13.9: pans from about 4 s after the load-screen dismiss on oldpc, 6 + 6 launches, frame
  intervals not worse than main. Replaced: "The load's extra re-bakes (13.8) were seen in the render log only: their effect
  on a pan made during the first 20 s after a load is not measured (the series' pans start after the settle).")
- Every job of the series was disturbed by the laptop's own background load (13.8): no frame-time speed-up is claimed.
- The merge cost of 13.4 on a real tap set with its walk (the indication uses synthetic decals without a walk).

### 13.8 Live A/B on whole product sets (ticket 5243, impl-5243b, 2026-12-06 21:47-23:36) `[L]`

Laptop tb1-55 (VP 5.5 mods, EXE 26577625), MC-B's grant #34200; save C5243-LARGE-T200 (a copy of
HI-KIT-MEDIEVAL-LARGE-55-T200, 699e9bde...); 1920x1080 windowed, gfx base, vsync off, 16 auto-cycle pans a launch after
a 90 s settle (meas0904); six headed quiet jobs `mb bm mb bm mb bm`, two launches each.
Each arm is a whole product set laid by the D33 product path (`server/evidence/5243/job5243p.py`: product_path's prep and
restore, job5226's measurement), server and proxy built together:
- **m** = main at the merge base 8f3aeda2d: server.exe e566d8a5..., proxy 6c6a8b3a...;
- **b** = this branch (`render_forest_shadow_ahead` at its default 1): server.exe 89b5539e..., proxy ea879b7a...;
- both: composite 61e56ca7..., x64 DLL 343333930c... (0960's release-pgo at the pin bc9f5dde3).
Every arm ended in game, product_path's restore ok and provision verify 0 after each; tb1-55 back to its start each job.

**Quiet:** all six jobs `undisturbed=False`, alone, foreign cores 0.23-0.28 a job against the 0.1 limit (job 1's top:
MsMpEng.exe 91 s, audiodg.exe 54 s, svchost.exe 30 s, Memory Compression 23 s). The A/B order spreads it over both arms,
but under PERFORMANCE.md no frame-time speed-up is claimed from this series.

**The lag (sum5243.py, `server/evidence/5243/sum5243-live.tsv`; the first forest generation, the load's apply, counted
apart):**

| per launch (6 + 6) | m (main) | b (branch) | b - m, Welch 95 % |
|---|---|---|---|
| forest generations with land tiles | 11.5 | 3.0 | -8.5 +- 0.6 |
| of them a plot's first build in a view | 9.5 | **0** | -9.5 +- 0.6 |
| first sight: raise to last re-bake, p50 / max | 130 ms / 382-569 ms | none | - |
| cut generations | 1.0 | 2.0 | +1.0 |
| land tiles raised by the load's generations (within 30 s of it) | 100 | 1,248 | +1,148 +- 5 |
| the load's generations: raise to their last re-bake | 2.0 s | 16.7 s | +14.7 +- 4.8 s |

So the change works as meant: in all six branch launches no plot's first sight in a view changed a decal, so a tree's
shadow is on the ground in the tree's first frame (main: 9-10 such changes a launch, each shadow 0.1-0.57 s late). The
cost moved to the load: every record's decal joins the load's first forest set (228 plots made ahead on this save) and
two cut changes right after it change 69-76 and then 84-86 of them again (1 s and 15 s later), so about 1,250 land tiles are re-baked in idle
slices for about 15-20 s after the load instead of about 100 for 2 s. Against the moment the harness hands the map over
(its load-screen dismiss in steps.jsonl, the same machine's clock; `server/evidence/5243/loadwin5243.py`) the
load's re-bakes end 12.3-27.5 s after it on the branch (six launches) and 6.4-8.2 s after it on main (five; one before
it): a player who pans in the first 10-25 s on the map does so while about 1,100 extra tiles re-bake. The pans of the
series start 110 s after the dismiss (20 s settle-load + 90 s settle), so they do not see it.

**The pans (an5226.py, auto pans, launch means, n = 6 + 6; `server/evidence/5243/an5226-5243.tsv`):** the forest's work
inside the pans is gone: set hand-overs 1.58 -> 0 a pan (5.96 ms -> 0 on the render thread), worker merges 1.58 -> 0
(10.05 ms -> 0 on the worker). The frame intervals show no difference past their noise: median interval -0.18 ms
[-1.21, 0.85], p95 +0.56 [-1.63, 2.74], max +2.73 [-1.28, 6.73], jank (> 1.5x median) +0.22 [-0.45, 0.90], frames
over 33 ms -0.08 [-0.33, 0.16]; one part moved in the Welch test only: early_exe +0.76 ms [0.06, 1.46] (job-paired
[-0.10, 1.63]), and middle_wait -0.14 ms [-0.27, -0.02]. Why the frame time did not move: the removed work was 1.6 set
hand-overs of 6 ms in 44 intervals a pan (about 0.2 ms an interval on average), below the 1.4 ms smallest detectable
difference of the median interval at this noise.

### 13.9 The early-pan case on oldpc: pans from about 4 s after the load (ticket 5243, impl-5243a, 2026-12-07 05:48-07:10) `[L]`

The MC's condition for the default (#34505, D255): `render_forest_shadow_ahead` = 1 only if a pan started within 5 s of the
load's end is not worse than main: the auto pans' frame-interval p95 and max, branch - main, Welch 95 % interval including
0 or below it. Run on the QUIET oldpc (MC grant #34762; RTSS not running, the queue empty): tb1-55 (VP 5.5 mods, EXE
26577625), the same product sets, save, graphics and measurement as 13.8 (shipA = main at 8f3aeda2d, shipB = the branch;
composite 61e56ca7..., x64 DLL 343333930c...), `job5243p.py --cycles 16 --csv --pass-long-ms 8 --settle-load 0 --settle 0`,
six headed quiet jobs `mb bm mb bm mb bm`, two launches each (jobs 20261207-054732-544b ... 20261207-065649-e8c2, fetched
to `F:/c5-64bit-work/5243/early`; about 13.5 min a job). Every arm in game, restored by hash, provision verify 0.
**Quiet:** all six jobs alone but `undisturbed=False`, foreign cores 0.19-0.22 a job (limit 0.1; job 1's top: MsMpEng.exe
54 s, one svchost.exe 53 s, Memory Compression 7 s): spread over both arms by the A/B order, as on the laptop.

**Timing of the case.** The load's end = the harness's load-screen dismiss (steps.jsonl); the server's load apply lies
-1.8 to +4.2 s around it. The first auto pan started 3.6-4.8 s after the dismiss in all twelve launches, the next two at
about 11 and 18 s; the pans within 30 s of the dismiss (3 a launch, 4 in one) are "early". The load's forest re-bakes
(loadwin5243.py's reading) ended 4.2-15.8 s after the dismiss on the branch and 11.3-12.9 s on main (on main the
first-sight re-bakes of these early pans fall in the same 30 s), so the first two pans of every launch ran while
re-bakes were still queued.

**Result: PASS** (`server/evidence/5243/early5243.py`, auto pans, launch means, n = 6 + 6;
`server/evidence/5243/early5243-oldpc.tsv`):

| early pans (within 30 s of the dismiss) | main | branch | branch - main, Welch 95 % | mdd |
|---|---|---|---|---|
| p95 interval, ms | 27.88 | 24.84 | -3.04 [-16.37, 10.29] | 18.6 |
| max interval, ms | 88.69 | 87.06 | -1.63 [-90.56, 87.30] | 124.0 |
| median interval, ms | 15.69 | 15.68 | -0.00 [-0.10, 0.10] | 0.14 |
| intervals over 33 ms a pan | 1.64 | 1.39 | -0.25 [-2.17, 1.67] | 2.7 |
| the same with the units' start-up frame's pans left out (`--drop-units-ms 250`): p95 | 24.15 | 21.00 | -3.15 [-13.18, 6.89] | 14.0 |
| ... max | 55.14 | 53.87 | -1.27 [-22.37, 19.82] | 29.4 |
| all 16 pans a launch: p95 / max | 19.47 / 36.98 | 19.08 / 37.92 | -0.38 [-3.52, 2.75] / +0.94 [-17.88, 19.76] | 4.4 / 26.2 |

Both intervals include 0, with and without the units' frame; the branch's means are lower, not higher. The power is low:
a regression smaller than the mdd (about 14-19 ms on p95, 29 ms on max without the units' frame) would not be seen.
**The max's spread is not the forest:** one early pan in each of two launches (branch in job 20261207-064301-7038, main
in job 20261207-065649-e8c2) holds a 620-635 ms interval whose server pass is the units stage (600.9 and 621 ms: render.log
"units: slow frame ... (drawn frame 1)", the units controller's first drawn frame after the load, 980 units held, about
475 ms in the controller). Every launch of both arms has that frame (354-621 ms; 17.8-23.3 s after the load's kLoadBegin,
alike in both arms); it lands inside a measured pan or not by timing alone. The forest stage of that pass took 0.49 ms.
A pan in the first seconds after a load can thus meet a 0.35-0.6 s stall from the units' start-up on either build (not
this ticket's; noted for the units epic). Each launch's first pan also has a 95-170 ms selection frame on both arms.
**Update (ticket 5298, 2026-12-07 13:30, `[L]` oldpc, 6 + 6 launches a series):** that units frame is now 69-78 ms
(mean 73.1) against main's 349-441 ms (Welch -320 [-358, -282] ms): fresh graph instances from one prototype per
(member, state), the art shared per row, and the controller, its pose module and its art resolver warmed on the
0704 worker before the first frame. What is left (controller about 30 ms, prepare about 37 ms of first-use pose
clips) and why it is not under 33 ms: unit-controller.md 22.5.
Drags (the third cycle's, within 30 s): p95 +0.01 [-0.34, 0.36], max +10.47 [-15.66, 36.60] (one drag a launch).

**The lag on oldpc** (sum5243.py, `server/evidence/5243/sum5243-oldpc.tsv`): first-sight forest generations a launch main
10.3, branch 0.8 (-9.5 +- 2.1); main's first-sight shadows land late by p50 0.6-1.6 s a launch (max 0.8-5.9 s), slower
than the laptop's 130 ms (13.10: the visible part is the pan's camera-moving bake hold, not the queue). The branch had
none in five launches and 4 in one (job 20261207-060204-1774; sum5243.py counts 5, the fifth being the ahead refresh's
own generation, 13.10): there the load's second cut change came 15 s after the load's apply, as the first auto pan
started, while the first view was being built. Load re-bakes: branch 1,250 land tiles, main 159 (+1,091 +- 14), as on
the laptop. *(Corrected 2026-12-07 by ticket 5299, 13.10. Replaced: "generations at 06:05:07.025-.077 ... waited up to
8.4 s for their re-bake behind the load's 1,935 raised tiles", with the follow-up "apply the cut refresh before the
builds, or bake visible raised tiles first".)*

**Default implied: 1** (the pass rule holds). The cost to name in the notes: about 1,100 more land tiles re-baked in idle
slices in the first 5-25 s after a load, no measured frame-time effect on pans made in those seconds (oldpc, n = 6 + 6,
mdd 14-19 ms on p95).

### 13.10 The one launch's late shadows re-read: no wait behind the load's queue (ticket 5299, impl-5299a, 2026-12-07) `[L]`

Ticket 5299 (p4) asked whether forest shadows the view needs wait behind the load's re-bakes of plots out of view. They
do not; **13.9's reading was wrong in two parts**, from the same render.logs (`F:/c5-64bit-work/5243/early`, the twelve
launches of 13.9) and the code:
- **The 8.4 s generation is not a first sight.** In job 20261207-060204-1774's branch arm the forest generations after the
  load's are 2-5 (06:05:07.025-.077; 50, 6, 4, 6 land tiles; last re-bake 4,429, 1,011, 741, 748 ms after the raise)
  and 6 (06:05:07.172, 360 tiles, 8,421 ms). Generation 6 follows the line "shadows ahead: refreshed after a cut change:
  204 plots not built in a view, 81 decals changed" (06:05:07.163): the ahead refresh of plots never built in a view,
  out of view by definition. lag5243.py's cause label is per second (a plot built in that second's 'forest 1s' line
  makes every generation raised in it "sight"), so it called the refresh "sight" here; every other branch launch has
  the same refresh generation (344-370 tiles, last re-bake 3.8-9.8 s), labelled "cut" (`perf/evidence/5299/vis5299-oldpc.tsv`).
  Generations 2-5 are the cut change's rebuild of the plots built so far (18 rebuilds) and 7 first builds in that
  second, 4 of them with a changed decal (seen_changed 0 -> 4): those decals changed because the cut changed the plots'
  trees, so applying the refresh before the builds would have raised the same tiles.
- **Visible tiles are not queued behind out-of-view ones.** c5r::bake::Residency re-bakes a stale tile (a bake older
  than its content) in ring order from the visible tiles, nearest first: `idle()` walks `order` (computeRings: a
  breadth-first ring walk from the view, rebuilt at every change of the visible set) from a cursor that every raiseTile
  resets to 0 (render/src/bakeresidency/residency.cpp; staleFirst 0 and staleBeforeDraw 0 in the product: a visible
  stale tile is drawn with its old bake until an idle slice re-bakes it) `[C]`. The residency counts every frame with a
  visible land tile whose bake is older than its content (terrain 1s `stale_frames=`): in that launch it grew 17 -> 193
  in the second to 06:05:08.105 (176 of 189 frames) and never again (193 to the end), while the load's stale tiles
  (1,195 pending at 06:05:08) were re-baked until 06:05:16 `[L]`. So the visible tiles of generations 2-6 were re-baked
  at most 1.03-1.08 s after their raise; the later "last re-bake" times are their tiles out of view, taken by distance.
  The camera moved 06:05:06.9-08.0 (near 1s cam_moving_frames 22 -> 86: the first auto pan), and in the 60 s after a
  load's first drawn frame no idle bake starts while the camera moves (ticket 0749), so the visible tiles waited for
  the pan's end `[I: the timing matches; the hold is the configured rule]`.

Upper bound of the visible staleness after each forest generation, all twelve launches (`perf/evidence/5299/vis5299.py`;
1 s resolution, any stale source counts, so an upper bound): the branch's first sights (one launch) 1.03-1.08 s; the
branch's refreshes 0.33-0.93 s; main's first sights 0.08-2.49 s, 1.1-2.5 s for those raised during the first auto pan
(every main launch). The same hold explains main's 0.6-1.6 s first-sight lag on oldpc against the laptop's 130 ms (13.8,
pans after the 110 s settle, outside the hold's 60 s) `[I]`. **No change made**: the order ticket 5299 asked for is
already the residency's. A pan in the first 60 s after a load can show a just-changed shadow until the pan ends, on
either build (the cost of 0749's frame-time rule); with `render_forest_shadow_ahead` = 1 that needs a cut change during
the pan (1 launch in 6). Ticket 5299 proposed for close. For lag measures, read vis5299.py beside sum5243.py: the
latter's "sight" is a per-second label and its delays run to the generation's last tile, in view or not.

### 13.7 Commands

```
python -I -X utf8 server/evidence/5243/lag5243.py --tsv <out.tsv> F:/c5-64bit-work/5226/mid/2026*/out/control F:/c5-64bit-work/5226/mid/2026*/out/fix
python -I -X utf8 server/evidence/5243/lag5243.py --merge-fit F:/c5-64bit-work/0917/series/2026*/out/product F:/c5-64bit-work/0917/series/2026*/out/fixed
python -I -X utf8 -m unittest discover -s server/evidence/5243 -p test_lag5243.py      # 4 tests, under a second
# a product set's server + proxy, built together (2026-12-06: 392 s for the branch, 212 s for the merge base from a
# `git archive` copy with --repo-commit; no build_all and no LTO link: 0960's finished release-pgo deps at bc9f5dde3, read
# only; --src any plain copy whose fingerprint matches deps/dll.lock); the composite once (shell/build.cmd, ~2 min)
C5_RELEASE_TEST_DB=C:/c5-64bit-work/keep/release-5.5-db/Civ5DebugDatabase.db python -I perf/quietlock/quietlock.py run --who 5243 \
  --what "build_server" -- python -I -X utf8 server/build_server.py --config release --offline --src <pin source copy> \
  --deps F:/c5-64bit-work/0960/r2/deps-pgo --out <out>
# ship folders <ship>/bin (server.exe, the x64 DLL as CvGameCore_Expansion2.dll, lua51_x64, CvGameDatabase_x64,
# CvLocalization_x64), <ship>/proxy/CvGameCore_Expansion2.dll, <ship>/composite/shell_composite.dll; then, under a TB_GRANT
# (about 17.5 min a job of two launches on the laptop):
TB_GRANT=<grant> ORDERS="mb bm mb bm mb bm" OUT=F:/c5-64bit-work/5243/livep SAVE=C5243-LARGE-T200 SAVEFILE=<copy of HI-KIT-MEDIEVAL-LARGE-55-T200> \
  SHIPA=F:/c5-64bit-work/5243/shipA SHIPB=F:/c5-64bit-work/5243/shipB JOBARGS="--cycles 16 --csv --pass-long-ms 8" \
  bash server/evidence/5243/series5243p.sh
python -I -X utf8 server/evidence/5243/sum5243.py F:/c5-64bit-work/5243/livep/2026120*-* --tsv server/evidence/5243/sum5243-live.tsv
python -X utf8 perf/evidence/5226/an5226.py F:/c5-64bit-work/5243/livep/2026120*-* --base main --arms main,branch --tsv server/evidence/5243/an5226-5243.tsv
# 13.9, the early-pan case on oldpc (about 13.5 min a job; per-job START/END notes by a wrapper):
TB_GRANT=<grant> HOST=oldpc ORDERS="mb bm mb bm mb bm" OUT=F:/c5-64bit-work/5243/early SAVE=C5243-LARGE-T200 SAVEFILE=<copy> \
  SHIPA=F:/c5-64bit-work/5243/shipA SHIPB=F:/c5-64bit-work/5243/shipB \
  JOBARGS="--cycles 16 --csv --pass-long-ms 8 --settle-load 0 --settle 0" bash server/evidence/5243/series5243p.sh
python -X utf8 server/evidence/5243/early5243.py F:/c5-64bit-work/5243/early/2026120*-* --tsv server/evidence/5243/early5243-oldpc.tsv
python -X utf8 server/evidence/5243/early5243.py F:/c5-64bit-work/5243/early/2026120*-* --drop-units-ms 250   # sensitivity
python -I -X utf8 server/evidence/5243/sum5243.py F:/c5-64bit-work/5243/early/2026120*-* --tsv server/evidence/5243/sum5243-oldpc.tsv
python -I server/evidence/5243/loadwin5243.py F:/c5-64bit-work/5243/early/2026120*-*
# 13.10 (ticket 5299): visible staleness per forest generation against its last re-bake, the same twelve launches
python -I -X utf8 perf/evidence/5299/vis5299.py F:/c5-64bit-work/5243/early/2026120*-* --tsv perf/evidence/5299/vis5299-oldpc.tsv
# (series5243.sh, the first route: a server and x64 DLL swapped into an installed release, is WRONG for any server after
# ticket 5248 beside an older release's proxy: 13.6)
```
