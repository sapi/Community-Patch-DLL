# Peak combined memory: stock 32-bit against the 64-bit patch with minimal and maximal caching (ticket 5104)

Ticket 5104 (the owner, 2026-12-01: "How much memory usage is there from 64bit-only caching?"), impl-5104 on account B,
branch `task-5104-memory-matrix`. A matrix of peak combined memory (RAM and video memory of the EXE plus the server)
for three setups on three maps at turns 100 and 300. Memory only: no timing claim (`docs/briefs/PERFORMANCE.md` section
on memory numbers; the workstation is shared, which moves no per-process byte count but is named for each run). Marks:
`[L]` measured here, `[C]` read in code, a log or a build record, `[I]` inferred.

**In brief** `[L, 2026-12-01, workstation, 0.1b6, VP 5.5, 37 runs, all ok]`: the 64-bit-only caching (S2 against S1)
costs **+0.42-0.45 GB of RAM and +0.36-0.38 GB of video memory on Standard Communitu, +0.58 GB / +0.50 GB on Huge
Communitu, and +1.8-2.0 GB / +1.7-1.9 GB on the 43-civ 180x112 Tectonic** (combined peaks, EXE + server). Almost all of
it is the whole-map terrain bake (`BakedTileCameraRadius = -1`): 277, 405 and 1,493 MB of bake array for 3,224, 4,853
and 17,803 land tiles (about 86 KB a land tile) in the server's video memory, with a server RAM rise of about the same
size; the 43-civ map adds about 0.2 GB in the EXE for the leader scenes of players 22-41 (`LeaderScenes = 2`). The
64-bit path at its smallest (S1) already uses +1.25-1.58 GB RAM and +0.86-0.96 GB video memory more than stock 32-bit
on the Communitu maps (+2.26-2.28 GB / +1.39-1.42 GB on M3), while the EXE itself shrinks by 0.42-0.86 GB of RAM and
0.16-0.18 GB of video memory. Table: section 4; data: `evidence/5104/results.json`.

## 1. Setups, maps, builds

| Setup | What runs | Files |
|---|---|---|
| S0 stock 32-bit | patch off: the stock EXE route with VP 5.5's own 32-bit DLL in the instance-aware build (the Lua channel the driver needs; the release DLL has none, runbook 3.7 trap 0679) | `vp55-ia` `63e997c1...` (22 majors), `vp55-ia-m43` `4ef94f1d...` (43) from `C:/c5-64bit-work/keep/vp-release/dlls/` |
| S1 64-bit minimal caching | the 0.1b6 release installer laid over the player's VP 5.5 DLL (std `fd2fc01f...`, m43 `b65231d5...`), its options file then set by `evidence/5104/options-S1-minimal.tsv` | installer `VP64-Patch-0.1b6-for-VP5.5.exe` `845a18ed...` (the released beta 6, SHA256SUMS.txt); x64 pin 126d6de1a release-pgo, server.exe `253e7c4c...` (build record) |
| S2 64-bit maximal caching | the same layout, options by `evidence/5104/options-S2-maximal.tsv` | as S1 |

**The option sets** (written down before any cell ran, 2026-12-01 13:5x; every key not listed keeps 0.1b6's release
value, which `release-options.txt` sets for ServerUnits, ServerCombat, ServerCities, ServerLandmarks, ServerFarmFields
= 1, ServerArc, ServerPath = 0, the AI pacing keys, HiddenEmbarks = 1, or the table default). The keys that size a cache
or a resident set, from `research/07-architecture-decisions/options-file.md` section 2 and the D255 audit's resource
column (10.1, 10.2):

| Key | S1 | S2 | What it sizes |
|---|---|---|---|
| `[Renderer] BakedTileCameraRadius` | 0 (the view only, the smallest the key allows) | -1 (every land tile, the release default) | the server's baked terrain cache, video memory (about 413 MB on huge at -1, issue 3023) |
| `[Renderer] ModelStore` | 0 (ticket 0709's short keep) | 1 (the release default) | the server's model store, server RAM (240-280 B an entry) |
| `[Performance] RenderFrameJobs` | 0 (no worker) | 8 (the most; the release's -1 is 2 workers here) | worker threads of the server's renderer |
| `[Performance] ModelCaptureStaging` | 0 (no staging copy) | 1 (the release default since beta 6, D340) | the model tap's CPU staging copies in the EXE |
| `[Proxy] LeaderScenes` | 0 | 2 (all at load) | 3D leader scenes of majors 22-42, about 32 MB of EXE address space each (43-civ only; nothing with 22 majors) |

Not keyed and so the same in S1 and S2 (options-file.md 10.2 R1): the compositor's taps (height field 126 + 42 MiB of
commit while a copy exists, the overlay target about 67 MB of video memory, shadow, ice, water, decal, cut), the ring of
4 shared frame textures, the decal loader. They are part of every 64-bit cell; S1 against S0 contains them, S2 against
S1 does not.

**Maps and saves.** One save per map and turn, the same save for the three setups (like with like, D94, D164); all
VP 5.5 (CP v152, VP v17, EUI compatibility), mods form, Steam build 26577625 (test copies), Vibrant Textures in
every copy's install.

| Map | Game | Saves |
|---|---|---|
| M1 | `Communitu_79a`, Standard (the script makes it 79 x 53), 8 majors, 16 city states (the size's default), Prince, Standard speed, Ancient start, player 0 America (human), seeds 5104/5105 | T100 (America 5 cities), T300 (10 cities, 8 majors and 16 city states alive) |
| M2 | `Communitu_79a`, Huge (the script makes it 97 x 66), VP's default players for Huge: 12 majors, 24 city states (the `Worlds` table), Prince, Standard, player 0 Egypt, seeds 5108/5109 (5106/5107 first: Egypt is dead by turn 300 there, in c5h and in the x64 server alike) | T100 (Egypt 3 cities), T300 (4 cities) |
| M3 | Tectonic Stress 1.20 (180 x 112 = 20,160 plots; `tools/stressmap/tectonic_stress.py --factor 1.20` from VP 5.5's `Tectonic v6 - VI.lua` `346e9bf8...`, the same source hash as 9073's), Marathon, Prince, 42 majors + 20 city states on the 43-civ builds, all of 9071's TS1.20 map options, no victories, max turns 3000, seeds 9071/9072, player 0 Ottomans (human) | T100, T300 |

**Why M3 was played again** `[C]`: the ticket named 9071's TS1.20 saves (`F:/c5-64bit-work/9071/stress/saves/`), but they
are VP 5.4.8 games, and no 5.4.8 save loads on a 5.5 build (upstream #13643 writes a new `CvPlayer::Serialize` field
without a version guard; `research/06-tooling-and-workflows/human-input-testing.md` 8.11). The product (0.1b6) is VP 5.5.
So M3 is the same recipe (`F:/c5-64bit-work/9071/stress/headless/spec-1.20.json`) on 5.5 with a human slot 0
(MC-B agreed, #26192).

**How the saves were made** `[L]`: headless by beta 6's own x64 server, `server/run_server.py` in direct mode
(`evidence/5104/srv_5104.sh`, `srvchain_5104.sh`) with the layout of 0.1b6's take (`x64-126d6de1-pce806d3-pgo`, server.exe
`253e7c4c...`, x64 DLL std `21adcfbd...`, m43 `8d2c5e60...`, copied into `C:/c5-64bit-work/5104/in/layout-*`),
`C5_RELEASE=Release-5.5` (the descriptor's database and game folder), `--dll-log-flags 0`; each game to turn 100
(`--save-out`), then that save on to 300 (`--load`). Specs: `evidence/5104/specs/m1-std8.json`, `m2-huge*.json`,
`m3-ts120-x64.json` (the stress script by absolute path). Player 0 is seated as a human in every save (the server's
new game takes slot 0, as `server/evidence/1505` shows).

**First route, dropped: civ5-headless saves do not load in the real EXE** `[L, 2026-12-01 14:21-14:41]`. The first
saves were played in civ5-headless (`c5h run`, the 32-bit host) by ticket 0771/0836's recipe (`evidence/5104/c5h_5104.sh`;
the c5h-built cp,vp,eui database `vp55-cpvpeui-c5hbuilt.db` `1f487697...`, the toolkit game folder without the modpack
and VT, `--low-priority`). Every load of the M1 T100 save on the fresh mods55 copy `c5h-55-d` ended in VP's "Game
Crash" box about 2 min into the load: 0xe06d7363 (an unhandled C++ exception) thrown in the EXE (`CivilizationV_DX11.exe
+0x78b65` <- `+0x7e4da` <- `+0x399700`) under the DLL's save load. Symbolized with the pin `-ia` PDB the DLL frames are
`CvGame::Serialize` (CvGame.cpp:11086) -> `CvGameTrade::Serialize` -> `TradeConnection::Serialize` -> the plot list's
`TradeConnectionPlot` ints read through the EXE's `FDataStream` (CvTradeClasses.cpp:2449-2521 at i0 77812123a): the
EXE's stream read throws, so the save body does not hold what the reader expects at the trade section. Four loads, four
crashes: on the save made in c5h with beta 6's pin plain 32-bit DLL (`i0ship-77812123` `144d7dfa`), VP 5.5's tag `-ia`
DLL `63e997c1` twice (14:21:44, 14:26:06) and beta 6's pin `-ia` `8ec8bc39` once (14:30:53); on the same game played in
c5h with the tag DLL `fd2fc01f`, the pin `-ia` (14:41:25). The crash markers each time: Sub2G committed about 1.66 GB,
largest Sub2G free block 4.8 MB, 1.66 GB free above 2 GB, so not an exhausted address space. In the same minutes 0836's kit save `HI-KIT-MEDIEVAL-LARGE-55-T200` (also c5h-made, 2026-11-27) loaded
and played a turn on the same copy with the pin `-ia`, and the same M1 spec played by the x64 server loaded clean with
both `-ia` DLLs (`S0-warmx-t100-r1`, `S0-warmxtag-t100-r1`). civ5-headless has not changed since 2026-10-27 (00ce9f6).
**Cause (ticket 5112, 2026-12-01, `[C, L]`)**: the save header's DLC list, not the body. This run's c5h game folder
held only 2 keyed DLC packages, so the c5h saves name 2 DLC (BNW, Upgrade 1) where the EXE names 13; the EXE loads a
save with the DLC set its header names, the DLL warns `Save data hash mismatch` and misreads until the trade section runs
off the file's end. The same c5h M1 save with only its header's DLC list set to 13 loads; the kit save cut to 2 crashes
the same way (`../03-dll-engine-boundary/save-mod-mismatch.md` section 7, known-crash row K49). Test-tool only: a
player's header is written from their own install. (Corrected 2026-12-01 by 5112; replaced: "Cause not found [I]: a
c5h write of a game state the kit save does not have ... is the likeliest reading".) Crash files:
`%USERPROFILE%/c5-instances/c5h-55-d/install/crashlogs/` (minidumps `CvMiniDump_20261201_142144_*`, `142606`, `143053`,
`144125`; `crashes.log`) and the harness's full dumps `%USERPROFILE%/c5-instances/c5h-55-d/run/crash/20261201_142158_pid7272`,
`142610_pid48756`, `143104_pid35912`, `144139_pid10072` (each box recorded and dumped first, then closed by the claim's
owner with `cli.py dismiss --fatal`, COMMON 29).

**Which 32-bit DLL is S0** `[L]`: both `-ia` DLLs load the x64-made saves; on the M1 T100 warm-up the EXE's peaks were
private 1,941 MB / video 1,360 MB (tag `-ia` `63e997c1`) against 1,958 / 1,345 MB (pin `-ia` `8ec8bc39`), one run each.
S0 uses the tag `-ia`: VP 5.5's own released DLL with the Lua channel added, the nearest to "the player's own 32-bit
DLL" that the driver can play (the released DLL `fd2fc01f` has no Lua channel).

## 2. One cell

`evidence/5104/drv_5104.py cell` under `evidence/5104/run_5104.sh` (instance state) and `map_5104.sh` (one map's cells
unattended):

1. The save copy (`C5104-<map>-T<turn>`) is in the copy's `ModdedSaves/single` by hash; the front end prepared with
   `cp,vp,eui` and the save; `cli.py launch --assert-policy record-and-continue` (hidden window, dialog watcher, the
   harness's 30 fps cap, the copy's own graphics settings).
2. The sampler (`evidence/5104/memsample_5104.py`) starts on the EXE's pid at once and finds the server process
   (a descendant named `*server.exe`) when it appears. Every 1 s: private bytes (`GetProcessMemoryInfo` PrivateUsage =
   commit charge, "RAM" below) and working set of each process, the OS's PeakWorkingSetSize and PeakPagefileUsage so
   far, and `\GPU Process Memory(pid_<pid>_*)\Dedicated Usage` and `Shared Usage` summed over the process's adapters
   ("video memory" below = dedicated). It holds a handle to each process, so the OS peaks are read again after the
   process has ended.
3. Load (phase `load`), the load screen dismissed, 30 s settle (`settle`).
4. A camera pan over the whole revealed map (`pan`, `evidence/5104/pan_5104.lua`): the map cut into cells of 8 x 8 plots,
   in each the revealed plot nearest the centre, visited row by row (serpentine) every 0.5 s of game time by
   `UI.LookAt` on the main thread (it does not move to an unrevealed plot, runbook 3.6). The pan covers what the
   human's team has revealed at that turn, not the unrevealed map.
5. Five forced End Turns with the AI turns (`turn1`..`turn5`): before each, every city without production gets a unit
   and the player a research (`tools/instances/evidence/0766/choose.lua`) and the human's units rest (0843's chunk);
   `turns.end_turn` + `turns.wait_turn`, the harness's diplomacy handler closing AI leader screens.
6. `UI.ExitGame()` by the Lua channel once the newest save has settled (`exit`), then `cli.py stop` tidies the state.
7. `cell.json`: the save, DLL and options hashes, the game state at the load and at the end, the pan's counts, the
   turns, the sampler's summary, and for S1/S2 the patch's own option lines from the run folder (`server.log`,
   `vpproxy.log`, `render.log`: every `(from the file)` value, `frame jobs:`, `BakedTileCameraRadius`, the model store,
   the terrain residency maximum) and the number of terrain frames the server drew; a 64-bit cell where the server drew
   none is marked `no-render` and does not count.

Per cell n = 2 (a third when the two combined peaks differ by more than 5 %, `aggregate_5104.py` lists them). Order per
copy: the S0 runs first (T100 r1, T300 r1, T100 r2, T300 r2), then the installer, then per run and turn S1 then S2 (only
the options file changes between them), then the removal; the copy's own DLL back by hash and `provision.py verify`.

**Which copy ran which map** `[L]`: every cell ran on `c5h-55-d`, a fresh mods55 copy made for this ticket on C:
(MC-B #26211, `provision.py create c5h-55-d --like c5h-55-c --profile mods55 --exe-build 26577625 --dll mod`, 8.21 GB,
88 s, verify ok): M1 14:57-16:06, M3 16:06-17:25, M2 17:25-18:43, M3's third S2 T100 run 18:44-18:50 EST. Its
`config.ini` has every `[DisableSystems]` key of the patch at 0 at rest (stock), so `stockcfg on` changed nothing. A
copy that keeps the patch's keys at rest (`c5h-55-a`: FluidFOW, FOW, Forest, Decal, DistanceFog, YieldIcons = 1; runbook
3.6, 0865) would make S0 lighter than stock: `run_5104.sh <inst> stockcfg on|off` sets them to 0 and puts the file back
by hash. After each map: the installer's removal, the tree diff of My Games and the DLC folder against before the
install (0 differences outside the run outputs, three times), the DLL back to the copy's `fd2fc01f` by hash. The
copy's `install/crashlogs/crashes.log` had grown by the four crash records of section 1 (copies kept in
`C:/c5-64bit-work/5104/crash-c5h-55-d/`); it was cut back to its manifest size and checked against the manifest's
SHA-256 (`faf85f14...`), and `provision.py verify c5h-55-d --quick` then passed (18:51).

## 3. The driver smoke (c5h-55-mpk, 2026-12-01 14:03-14:11) `[L]`

On the modpack copy `c5h-55-mpk` with a copy of `MPK55-STD-T0019` (Standard, turn 20), one S0 cell and one S2 cell (one
turn each) ran end to end: sampler 123 rows, the OS peaks read after the EXE ended, the installer laid and removed
(tree diff clean apart from the run outputs), the DLL back to `fd2fc01f` by hash, `provision verify` ok.

- **The server drew nothing on the modpack copy** `[L]`: `shell_composite.log` "hook IDXGISwapChain::Present: target
  ... is in steam_api.dll ... NOT hooked", `render.log` `terrain 1s: state=NO_CAMERA` throughout and `terrain totals:
  drawn 0`. Runbook 3.6's modpack trap (0865: the test copy's own `steam_api.dll` wraps Present on c5h-55-mpk) still holds on
  0.1b6's installer-laid layout (2026-12-01). So the matrix runs on mods-form copies only, and each S1/S2 cell checks
  that the server drew terrain. The smoke's S2 numbers are not a product measurement.
- **S0's exit crash is the known `-ia` unload fault** `[L, C]`: the S0 cell's EXE ended 0xC0000005 about 4 s after
  `UI.ExitGame()` (dialog watcher note #26207, signature "exe-crash: 0xC0000005 ... (no proxy crash record)"); this is
  ticket 0483's fault (the EXE unloads the `-ia` DLL, then calls its stale MemoryImports `operator new` slot;
  `research/06-tooling-and-workflows/scene-catalogue.md` 12), harmless, after the cell's work. The sampler records each
  process's exit code since this smoke.

## 4. Results `[L, 2026-12-01 14:57-18:50 EST, c5h-55-d, the workstation (shared: other teams' games and builds ran; no per-process byte count depends on that)]`

Every cell's outcome is `ok`: loaded, settled, panned, five AI turns played, ended by `UI.ExitGame()`; no box, no
crash; in every S1/S2 run the server drew terrain (render.log `terrain totals: drawn` 5,151-11,678 frames) and its logs
show the option set (`(from the file)` lines; `leaderscene: on ... asked the EXE to load players 22-41` in S2 on M3,
`off` in S1). Exit codes: S1/S2 EXE and server 0; S0 EXE 0xC0000005 (section 3: 0483's known `-ia` unload fault after
`UI.ExitGame()`, after the cell's work). n = 2 per cell; one cell needed a third run (below). Values are the mean of the
runs (MB); the runs and every extra field (shared GPU memory, working-set sums, the OS's PeakPagefileUsage at exit, the
phase of each peak, the pan's counts) are in `evidence/5104/results.json`; the per-second samples and each cell's
record in `F:/c5-64bit-work/5104/cells/` (not committed).

**Combined peaks (EXE + server; S0: the EXE alone).** RAM = private bytes; VRAM = dedicated video memory.

| Map | Turn | S0 RAM | S1 RAM | S2 RAM | S0 VRAM | S1 VRAM | S2 VRAM |
|---|---|---|---|---|---|---|---|
| M1 Communitu Standard, 8 majors | 100 | 1,938 | 3,188 | 3,609 | 1,473 | 2,334 | 2,695 |
| | 300 | 2,044 | 3,425 | 3,871 | 1,472 | 2,355 | 2,732 |
| M2 Communitu Huge, 12 majors | 100 | 2,072 | 3,435 | 4,013 | 1,589 | 2,503 | 3,008 |
| | 300 | 2,185 | 3,762 | 4,340 | 1,625 | 2,581 | 3,078 |
| M3 Tectonic 180x112, 42 majors + 20 CS | 100 | 2,516 | 4,773 | 6,553 (3 runs) | 1,736 | 3,122 | 4,844 (3 runs) |
| | 300 | 2,812 | 5,090 | 7,048 | 1,801 | 3,221 | 5,101 |

**What the 64-bit-only caching costs: S2 - S1** (the owner's question):

| Map | Turn | RAM | VRAM | Bake array in S2 (S1) | Land tiles | EXE RAM / VRAM | Server RAM / VRAM |
|---|---|---|---|---|---|---|---|
| M1 | 100 | +421 | +361 | 277 (10.7) | 3,224 | -8 / 0 | +434 / +361 |
| M1 | 300 | +446 | +377 | 277 (10.7) | 3,224 | 0 / 0 | +448 / +377 |
| M2 | 100 | +579 | +505 | 405 (10.7) | 4,853 | -4 / -1 | +589 / +506 |
| M2 | 300 | +578 | +497 | 405 (10.7) | 4,853 | -1 / 0 | +574 / +497 |
| M3 | 100 | +1,779 | +1,722 | 1,493 (10.7) | 17,803 | +212 / +215 | +1,598 / +1,508 |
| M3 | 300 | +1,958 | +1,880 | 1,493 (10.7) | 17,803 | +233 / +254 | +1,681 / +1,627 |

- **The bake is most of it** `[L for the sizes, I for the split]`: the server's own residency line (`render.log`
  `terrain 1s: ... residency land=N resident=N cache_mb=X array_mb=Y`) reads at -1 every land tile resident, 277 / 405 /
  1,493 MB of texture array (cache 268 / 401 / 1,469 MB at T300), about 86 KB a land tile; at radius 0 about 105 tiles
  and 10.7 MB. The server's video memory rises by the array plus 84-134 MB (M3 T100's three-run mean less, run 2's
  unfinished bake), and its RAM (commit) rises by about as much as its video memory: the bake also holds a copy on the
  CPU side or the driver charges the textures to the process's commit `[I]`
  (what would confirm: a commit census of server.exe with the radius alone changed). The issue-3023 figure "about 413 MB
  on huge at -1" (options-file.md section 2) matches M2's 405 MB array `[L]`.
- **Leader scenes are the EXE's part on M3**: +212 / +233 MB of EXE RAM and +215 / +254 MB of EXE video memory with
  `LeaderScenes = 2` (20 scenes, players 22-41), about 11 MB each, below the 32 MB of address space per scene the option
  text names (that is address space, this is private bytes) `[L]`. On 22 majors (M1, M2) the key does nothing and the
  EXE is unchanged.
- **The other three keys show no separate effect** at this resolution: `RenderFrameJobs` 0 against 8 workers, the
  model store off against on, `ModelCaptureStaging` 0 against 1 move the EXE by under 10 MB and are inside the server's
  numbers above `[I]`.
- **The third run** (acceptance 4): S2 M3 T100's two runs differed by 5.6 % (RAM 6,680 against 6,316 MB, VRAM 4,964
  against 4,611). Cause `[L]`: run 2's whole-map bake had not finished when the short T100 cell ended (array 1,152 of
  1,493 MB at its last residency line); run 3 (18:44-18:50) reached the full array and 6,661 / 4,956, beside run 1. The
  full-bake value is the steady state; the three-run mean is in the table.

**What the 64-bit path costs at its smallest: S1 - S0**, and where it lands:

| Map | Turn | Combined RAM | Combined VRAM | EXE RAM | EXE VRAM | Server RAM | Server VRAM |
|---|---|---|---|---|---|---|---|
| M1 | 100 / 300 | +1,250 / +1,381 | +861 / +883 | -415 / -464 | -157 / -165 | 1,666 / 1,847 | 1,018 / 1,048 |
| M2 | 100 / 300 | +1,363 / +1,578 | +914 / +956 | -460 / -450 | -176 / -170 | 1,826 / 2,035 | 1,090 / 1,126 |
| M3 | 100 / 300 | +2,257 / +2,278 | +1,386 / +1,420 | -671 / -860 | -177 / -174 | 2,962 / 3,194 | 1,563 / 1,594 |

- The EXE gives back 0.42-0.86 GB of its 32-bit address space (the DLL and the world drawing left it), which is what
  the 64-bit patch is for: stock's EXE reached 2.81 GB private on M3 T300 (of the 4 GB a 32-bit process has), the S1
  EXE 1.95 GB.
- The server holds the DLL's game, the renderer and its taps' copies: 1.7-3.2 GB of commit and 1.0-1.6 GB of video
  memory even at minimal caching. Its working set is lower than its commit (peak working set 1.2-2.1 GB, `results.json`).

**When the peaks happen** `[L]`: the combined RAM peak falls in the five AI turns in 36 of 37 runs (most often turn 4),
the combined video memory peak in turn 5 or at the exit in 35 of 37: video memory is still rising at the end (the EXE
keeps loading unit and leader art, the server keeps its bake), so a longer session can peak higher than these cells.
Loads took 99-158 s (launch to in game).

**The OS's peaks at exit** (PeakWorkingSetSize, MB, means): S0 EXE 1,575 / 1,681 (M1), 1,734 / 1,855 (M2), 2,266 /
2,588 (M3); S1 EXE 1,171-1,749, server 1,204-2,118; S2 EXE 1,168-1,966, server 1,231-2,209. PeakPagefileUsage at exit
is 0-32 MB above the 1 s samples' private-bytes peak for the EXE and 2-87 MB above for the server (short peaks between
two samples; `results.json`).

## 5. Not verified

- **Which key moves how much.** S1 and S2 change five keys at once; the split between them is read from the logs and the
  per-process numbers (section 4), not measured key by key. The bake's share is measured by the server's own residency
  line (`array_mb`); the rest of the server's RAM difference is `[I]`.
- **Private bytes are commit, not RAM in use.** The server commits much more than its working set (M1 S1: about 1.7 GB
  private against 1.2 GB peak working set); the ticket's "RAM" is the commit charge, which is what a machine's commit
  limit sees. Both are in `results.json`.
- **Video memory is the dedicated counter.** Shared GPU memory is recorded beside it (`*_gpu_shared_peak_mb`, small:
  at most 135 MB in the EXE and 142 MB in the server in any run) and summed in `combined_gpu_all_peak_mb`.
- **Peaks are 1 s samples**: a peak shorter than a second can be missed; the OS's PeakPagefileUsage at exit bounds it
  (section 4: at most 87 MB higher).
- **One GPU, one driver, one resolution:** the workstation's RTX 4080 (16 GB; `frame-rate-1440p-vsync.md`), the copy's
  own `GraphicsSettingsDX11.ini` (TextureQuality 1, LeaderQuality 3, LeaderTextureReduction 1), a hidden 2554 x 1411
  client window, the harness's 30 fps cap. Another GPU, resolution or texture quality moves the EXE's
  video memory; the bake's size moves with the map's land tiles only `[I]`.
- **The pan covers the revealed map only** (T100 M3: 804 plots of 20,160), so S1's on-demand bake saw only what the
  human's camera reached; a player who scrolls over a whole revealed late map sees S1 bake more than these cells did.
- **The S0 DLL is VP 5.5's `-ia` build**, not the released DLL (no Lua channel in it). Against beta 6's own pin `-ia`
  build the warm-up pair (section 1) differed by 17 MB of private bytes and 14 MB of video memory `[L, one run each]`;
  the released DLL itself was not measured.
- **The c5h load crash** (section 1) is not root-caused.
- **No timing claim.** Turn times in the cells' records are logged for orientation only (shared workstation, PERFORMANCE.md).

## 6. Commands (for the runbook; `runbook.md` is not in this ticket's touches: for the MC to add, section 3/5)

```
# inputs into C:/c5-64bit-work/5104/in (hashes in in/SHA256.txt): beta 6's installer, the take's x64 layouts, the -ia DLLs
bash research/08-performance/evidence/5104/inputs_5104.sh
# a save by beta 6's own x64 server (direct mode, C5_RELEASE=Release-5.5), to T100 then on to T300 (~1-20 min each)
sh research/08-performance/evidence/5104/srvchain_5104.sh <name> <spec.json> std|m43
# one map's 12 cells on a claimed mods55 copy, unattended (~70-80 min a map on C:); third runs alike
bash research/08-performance/evidence/5104/map_5104.sh <inst> M1|M2|M3 std|m43 <save T100> <save T300>
bash research/08-performance/evidence/5104/third_5104.sh <inst> <map> std|m43 <save T100> <save T300> 3 S2:100 ...
# the table and results.json
python -I -X utf8 research/08-performance/evidence/5104/aggregate_5104.py
```
TRAPS `[L, 2026-12-01]`: a civ5-headless save is a test input only after one load in the real EXE (section 1);
`c5h-55-mpk` (the modpack copy) draws no server picture (Present not hooked), so a product-path memory cell needs a
mods-form copy; the 1 s sampler (`memsample_5104.py`) holds a handle on each process to read the OS peaks after exit.
