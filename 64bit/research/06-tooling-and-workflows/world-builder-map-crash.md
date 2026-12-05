# A new game on a World Builder map file crashed the server (ticket 5100, 2026-12-01)

Written 2026-12-01 by impl-5100 (account B). Found by impl-5093 (one run on c5h-55-mpk2, 11:4x). Known crash list row:
[known-crash-causes.md](known-crash-causes.md) K45 (5093's branch numbers its fog fault on maps that do not wrap K44
and this crash K45; the row's text is written at the merge of 5093 and 5100).

## 1. Symptom [L]

A new game on a World Builder map file (`.Civ5Map`) from the setup screen, with the 64-bit patch on (0.1b6, beta 6's
defaults, ServerRenderer = 1): the x64 DLL in server.exe asserts `Empty World Builder Map!` (`CvGame.cpp:564`), then
`All adjacent plots are invalid???` (`CvPlot.cpp:7461`), and faults (0xC0000005, a read of 0x9) inside
`ICvGame1::Init2`; the proxy reports the server's death (`PeerDied`) and the D118 popup follows. Every stock and DLC
World Builder map is hit: the map never reached the server's DLL.

| run | instance | map | patch | result |
|---|---|---|---|---|
| 5093's, 11:43-11:50 | c5h-55-mpk2 (F:) | DLC Bering Strait, Standard, 5 AIs | 0.1b6 | asserts + fault in Init2, report 20261201-114920 |
| off1, 12:16-12:33 | c5h-55-mpk (C:) | DLC Bering Strait, Standard, 5 AIs | **off** (VP 5.5's own 32-bit DLL fd2fc01f, no proxy) | **in game at turn 0** (load screen, Begin Your Journey, turn 0 4000 BC; Visual Checks entries of 12:30) |
| on0, 12:35-12:36 | c5h-55-mpk | stock Americas, Standard, 5 AIs | 0.1b6 (server.exe 253e7c4c) | the same two asserts, server-death PeerDied in Init2, report 20261201-123601 |
| on1, 12:38-12:40 | c5h-55-mpk | DLC Bering Strait, Standard, 5 AIs | 0.1b6 + the 5100 server.exe 3e73d2e4 | the map loads; ended 10 s into the map by 5093's fog fault (section 5) |
| on2, 12:47-12:54 | c5h-55-mpk | DLC Bering Strait, Standard, 5 AIs | 0.1b6 + server.exe 559f556e (5093's fix + 5100's) | in game, **20 turns**, no assert, no box (section 5) |
| on3, 12:54-12:59 | c5h-55-mpk | stock Americas (Small by its own size), 5 AIs | the same | in game, **20 turns**, no assert, no box (section 5) |

All on EXE build 26577625 (stamp 0x6AF3837D), VP 5.5 modpack form, Quick speed, Prince, default city-states (16 on Standard,
12 on Americas at its own Small), no other mod. Stock starts the game, so the fault is the patch's.

The patch-off arm has no Lua channel (the player's own VP DLL has none, runbook 0176): `frontend.py ingame` stays
"silent" for the whole load and the load screen is closed with a click on Begin Your Journey (`cli.py click`).
The stock load was first looked at 13 min after the menu started the game (12:17 -> 12:30) and was already at
Begin Your Journey; its real length was not measured.

## 2. How a World Builder map reaches the DLL [C]

- The setup screen lists map files with `Modding.GetMapFiles()`; for the game's and its DLC's maps the `File` field is
  a path **relative to the game folder**: `Assets\DLC\DLC_SP_Maps\Maps\BeringStrait.Civ5Map`,
  `Assets\Maps\Americas.Civ5Map` ([L], the front end's `Lua.log` lines of off1 and on0). It is stored as the pregame's
  map script (`PreGame.SetMapScript`); `CvPreGame::isWBMapScript()` is true for the `.Civ5Map` extension.
- At the game's start the EXE calls `ICvWorldBuilderMapLoader1::Preload(file, bScenario)` on the DLL (once; on0's
  `vpproxy-calls.tsv`: `Preload` 1 call, 76 bytes out, the size of a handle, this relative name and the flag) [L].
  `CvWorldBuilderMapLoader::Preload` (`CvWorldBuilderMapLoader.cpp:181`) re-initialises the map info and calls
  `CvWorldBuilderMap::Load(name, ...)`, the closed library's reader (x64: `tools/x64-dll/closedlib-stubs/
  CvWorldBuilderMap/wbm_map.cpp`), which opens the name with `CreateFileW` as given. Only on success are the map's width,
  height, wrap and start positions put into `sg_kMapInfo`.
- `ICvGame1::Init2` -> `CvGame::InitMap` (`CvGame.cpp:523`): for a World Builder map script it reads
  `GetCurrentMapInfo()`; when width x height is 0 it asserts `Empty World Builder Map!` and makes a 1 x 1 map "to avoid
  crashes"; `updateAdjacency` then asserts `All adjacent plots are invalid???` and the rest of Init2 faults on the 1 x 1
  map (stock would fault the same way on an empty map [I]: the 1 x 1 fallback is the DLL's own).
- The setup screen's preview (`UI.GetMapPreview(file)`, `GetMapPlayers`) and `PreviewPlayableCivCount(file)` read the
  same file by the same name.

In stock all of this runs in the EXE's process, whose working folder is the game folder, so the relative name opens.

## 3. Root cause [C, L]

The server's working folder is its run folder: `srv_main.cpp` sets it with `SetCurrentDirectoryA(run_dir)` at start
(server.log's guard line: `cwd ...\Logs\VP64\run\<run>`). The proxy forwards `Preload` mechanically (policy table:
`bool,wstr,bool`, sync), so the x64 DLL received `Assets\Maps\Americas.Civ5Map` and its `CreateFileW` looked for
`<run folder>\Assets\Maps\Americas.Civ5Map`, which does not exist. `Preload` returned false, the map info stayed
0 x 0, and Init2 crashed as in section 2. The same name failed in `GetMapPreview` on the setup screen: the front end's
`UI.GetMapPreview` returned `nil` with the patch on and a table with it off ([L]: on0's `Lua.log` "preview true nil",
off1's "preview true table").

Not the cause: the proxy (it carries the name unchanged), the map file (stock opens it), the x64 reader (A/B equal to
the 32-bit library on 100 maps, [civ5map-format.md](../03-dll-engine-boundary/civ5map-format.md) 6). The 2026-11-15
live game of `civ5map-format.md` 7 (Hormigas pack, `MapPack highjacking - Setting Map`) passed because that pack names
its map by a path the server could open [I: its name was not logged; the pack lives in the user's folder]. The same
class of fault, a relative path that the server resolves against its run folder, was fixed before for
`FIFileSystem::Exist` (ticket 0864) and for VP's Modpack Maker (ticket 0879,
[multiplayer-missing-dlc.md](../03-dll-engine-boundary/multiplayer-missing-dlc.md) 8).

## 4. The fix (server only) [C]

`server/src/remote/srv_remote_wbpath.cpp`: the five methods that take a map file name pass the DLL the name rebased on
the game folder (`SrvGameDir()`, the EXE's working folder) when it is relative: `Preload`, `PreviewPlayableCivCount`
and `Save` by server hooks (the generated dispatch then calls the hook instead of the DLL; their bodies are the
generated ones plus the rebase), `GetMapPreview` and `GetMapPlayers` in `srv_remote_lua.cpp` `WbServe` (their first
Lua argument, UTF-8). The rule is 0864's disk rule (`fileexist::DiskExist`): `/` turned into `\`; a name with a drive or
UNC stays as given; a name starting with one `\` takes the game folder's drive; any other is `<game folder>\<name>`; a
result of `MAX_PATH` characters or more stays as given (the DLL's Lua methods copy the name into a `MAX_PATH` buffer).
The process's working folder is not changed (unlike 0879, no lock and no effect on other threads). Logged once per
method and server (since dfc49eeb7; 3e73d2e4 logged only the first of all): `remote: ticket 5100: World Builder
Preload("Assets\..."): a relative map name, opened as "<game>\Assets\..."`, and the first name passed as given; a failed
`Preload` is logged `LOUD`. No proxy, DLL or EXE change; the 32-bit path is untouched.

Test (failing first, offline, about 20 s): `python -I server/tests/wbpath/run_wbpath_test.py --out <dir> [--asan]
[--unfixed]` extracts the block `5100 WB MAP PATH` and runs 31 cases from a stand-in run folder against a stand-in game
folder (relative, `/`, non-ASCII, trailing separator, root-relative, absolute, the Lua UTF-8 route; refusals; a missing map
stays missing). 2026-12-01: `--unfixed` (every name passed on as given, the server before 5100) 19/31, exit 1; fixed
72/72 checks with the ASan build and the canary, exit 0.

## 5. Live check of the fix

Server built from beta 6's tools commit ce806d321 with the fix applied (`git apply`, clean), at beta 6's pin
126d6de1a with its PGO deps (`build_server.py --config release --offline --no-proxy`, 125 s), only server.exe swapped
into the installed 0.1b6 layout by SHA-256 (`drv_5100.sh swapsrv`), the rest of 0.1b6 as installed.

**on1 (5100's fix alone, Bering Strait, 12:38-12:40) [L].** server.log: `remote: ticket 5100: World Builder
GetMapPreview("Assets\Maps\Americas.Civ5Map"): a relative map name, opened as "<instance>\install\Assets\Maps\
Americas.Civ5Map"` (the setup screen's previews; this build logged only the first rebase of all methods), then
`CreateLuaThread(WorldBuilderMapLoader)` (InitMap's path: the map was loaded) and no assert. The game reached the map
(302 frames drawn by the EXE) and was ended 10 s later by the server's fog check: `render: LOUD: fog of war: the plot
table is 77x52, the field's map 81x52 (grid 81x56)`, stage server-death, code render-fog, report 20261201-123946.
That is ticket 5093's fault (a map that does not wrap: the EXE's terrain grid has 4 margin columns the fog did not
expect; Bering Strait does not wrap), fixed on 5093's branch (4bbea7305). So a World Builder map needs both fixes; the
MC joins 5093 and 5100 to 0.1b6h1 together (ticket log, 2026-12-01 12:5x).

**on2 (5093's fix + 5100's, Bering Strait) [L].** Server built from ce806d321 + 4bbea7305's code (render/include,
server/src, the fog test) + this branch's server changes (`git apply`, both clean), 78 s; server.exe 559f556e.
Launched 12:47:41, in game 12:49:06. The setup screen's preview now works with the patch on (`Lua.log`: "preview true
table"); server.log: `ticket 5100: World Builder Preload("Assets\DLC\DLC_SP_Maps\Maps\BeringStrait.Civ5Map"): a
relative map name, opened as "<instance>\install\Assets\DLC\DLC_SP_Maps\Maps\BeringStrait.Civ5Map"` at 35.4 s, then
`CreateLuaThread(WorldBuilderMapLoader)`, `feed: snapshot 77 x 52 at turn 0 (4004 plots)`, the terrain field 81x56
(wrap 0) and the fog installed with the table 77x52 (5093's rule). 20 turns by `drv_5100.sh turns 20` (12:49:45-12:52:18,
3-4 s per turn): turn 20, `Map.GetNumPlots()` 4004, `CvAssert.log` empty, no box; one LOUD line in server.log (a Unit
instance no longer live, issue 0314's notice; not this fix's). Visual Checks entries of 12:49 (turn 0) and 12:53 (turn
20), described.

**on3 (the same server, stock Americas) [L].** Launched 12:54:47, in game 12:56:02. The setup screen's preview gave the
map's own size (`Lua.log`: "preview true table", world size WORLDSIZE_SMALL, 12 city-states; with the patch on and
unfixed the preview was nil and the size stayed Standard); server.log: `Preload("Assets\Maps\Americas.Civ5Map")` rebased,
`feed: snapshot 63 x 54 at turn 0 (3402 plots)`, fog installed with the table 63x54. 20 turns 12:56:15-12:58:10: turn
20, `Map.GetNumPlots()` 3402, `CvAssert.log` empty, no LOUD line, no box. Visual Checks entry of 12:58, described.

**Not verified.** EXE build 4390913 (the cause does not depend on the EXE build [I]: the name comes from the front end
and the working folder from the server); a user map in `My Games\...\Maps` (an absolute name, passed as given; the test
covers the rule, no live run); a scenario map (`bScenario` true; same `Preload` path); the in-game World Builder's
`Save` (no live run; same rule); the 43-civ variant (same server source).

**The mods form (ticket 5110, 2026-12-01).** All runs above are on the modpack form. On the mods form Bering Strait is
not offered at all, patch on or off: VP's `(2) Vox Populi` modinfo blocks the DLC `DLC_SP_Maps`, so
`Modding.GetMapFiles()` lists 70 files, not 75; not a fault of the patch or of 5100's fix
([civ5map-format.md](../03-dll-engine-boundary/civ5map-format.md) 11). A World Builder test there uses stock Americas.

**The instance afterwards.** 0.1b6 removed by its installer (`drv_5100.sh remove`), the CP DLL back to
`dll.original_sha256` fd2fc01f by hash, `provision.py verify --quick` exit 0, the front end restored, no leftovers; the
two error reports the runs made were moved to the work folder by hash and the `VP64` folder they made removed.

## 6. Commands

- Driver (a copy of 5093's): `bash server/evidence/5100/drv_5100.sh <inst> stamp|install|new MAP SIZE AIS|watch S TAG|
  turns N|stop|collect TAG|swapsrv BIN|swapsrv back|remove`, from the worktree root with the claim (`W5100` sets the
  work folder, default `C:/c5-64bit-work/5100/run`). `new` takes a map script's or a `.Civ5Map`'s base name (5093's
  `wbmap_lookup.lua` finds the file with `Modding.GetMapFiles()`).
- A non-invasive look at a busy EXE without a Lua channel: `cdb.exe -pv -p <pid> -c "~0k 30; !runaway 3; qd"` (the x86
  debugger of the Windows Kits); off1's main thread was in `IDXGISwapChain::Present` at the load screen.
