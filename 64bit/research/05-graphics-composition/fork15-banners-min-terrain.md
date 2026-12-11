# Fork #15 / upstream #13717: 43-civ banners, unit flags and notification icons at Terrain Detail Minimum, and what "disabling the patch" leaves loaded

Ticket 5193 (2026-12-04, impl-5193 on account B, branch `task-5193-fork15-43civ-banners`; reopens 0900, which closed
fork #15 on 2026-11-29 as not VP64's). Build 26577625 (c5h-55-a) unless marked; the build's addresses stay local (D202);
nothing of the EXE is quoted (D83). **This file is current** for fork #15's cause; it builds on 0871's mechanism
(`research/02-exe-internals/terrain-detail-0-interface-icons.md`, current for the mechanism) and corrects 0900's
closure line ("not VP64's: the 43-civ files with the DX11 game") where they differ (section 1).

## 1. Result

- **Mechanism [C + L]: 0871's fault, the EXE's own, not VP64's.** With Terrain Detail Minimum
  (`TerrainDetailLevel = 0`, `Terrain64Chunks = 4096`) a Vox Populi 5.5 game with the Community Patch only and the
  43-civ option fills the EXE's texture handle table at load (12,287 of 12,287 used, 13 handles free for reuse). After
  one ended turn the table is out (0 free) **without VP64** (VP 5.5's own 43-civ DLL, stock) [L, st0, st1]. Every
  texture created after that gets handle 0, the class of fault that 0871 showed drawing black or wrong icons. With the
  reporter's 0.1b5h1 the table is just as full at load (33 free; the patch uses about 20 handles fewer than stock), so
  the patch neither causes the fault nor removes it.
- **The broken picture itself was NOT reproduced** (correction 2026-12-04 08:25, the same session; replaces the 07:40
  line "fork #15 reproduced without VP64: eagle-head unit flags"). The eagle-head unit flags seen at player 22's
  neighbours in st1 (table exhausted) are on the same units, the same way, in stc (`Terrain64Chunks = 16`, 9,194 of
  12,287 used, the table far from full). So the eagle is those units' normal flag icon, not a texture-table fault
  [L: st1 against stc; I: most likely the Scout's, `UNIT_FLAG_ATLAS` index 5, since a player-9 Scout stood next to the
  camera and 0900's survey called every flag normal]. This also casts doubt on 0900's reading of the reporter's picture
  ("about a dozen unit flags show an eagle-head icon instead of their unit type"): at turn 41 with 43 AIs those may be
  AI scouts [I]. The reporter's black notification icon still fits a full table [I]. A stock arm one step up (Low) uses 9,433 handles; Minimum with 0984's cap
  `Terrain64Chunks = 16` uses 9,156 with 0.1b5h1. So the 43-civ variant is not the cause; it is one of the set-ups that
  sit at the limit.
- **Why upstream could not reproduce it [I]:** the 43-civ CP-only game at Minimum sits within a few handles of the
  limit at load, so whether a session runs out depends on what it loads (mods such as IGE and the reporter's two mod
  civilisations, turns played, screens). Also, a terrain-detail change takes effect only at the next EXE start (0871
  section 3: the pools are made before the main menu); a test that sets Minimum in the options menu and plays on is
  not at Minimum.
- **Fix:** none new. 0984's installer step (`terrain-cap on`, `Terrain64Chunks = 16`) is on main and in no released
  installer before beta 7; it covers this case (p0c: whole, about 3,100 handles free). Until then the advice is
  "Terrain Detail Low or higher, then restart".
- **"Disabling the patch" (question 2):** no off path loads `shell_composite.dll` [C, section 3; L: off0 with the off
  switch and s9 after the removal show it not loaded]. But the removal keeps the compositor's logs in `Logs` (box
  unticked by default) and the game does not clear them, so the reporter's Logs zip can hold a compositor log from an
  earlier patched session [L, s9]. That is the likely source of JohnsterID's finding [I: the zips' dates were not read].
  Fixed by ticket 5199 (2026-12-04, branch `task-5199-compositor-logs-outlive-removal`, not in beta 7): the removal
  with the box unticked now moves those files into `Logs\VP64\old\<stamp>\` beside a note that the patch was removed
  (`../06-tooling-and-workflows/installer-notes.md` section 22); the compositor still writes into `Logs`. Removals by
  earlier installers left them where they were.
- **Correction (2026-12-04) to 0900's closure:** 0900 closed fork #15 as "the 43-civ files with the DX11 game (possibly on
  Intel Arc)". The 43-civ files and the GPU are not the mechanism. The mechanism is the EXE's texture table at Terrain
  Detail Minimum, with or without the patch.
- **Incident (2026-12-04 07:21):** a hand-run `vp64helper off` from the test instance without explicit paths changed
  the owner's own `config.ini` and `VP64Options.ini` (section 3, last paragraph;
  `server/evidence/5193/incident-helper-off.txt`; guard ticket 5198).

## 2. The question and what was known before the runs

- Fork #15 (2026-11-28, 0.1b5h1, VP 5.5, Community Patch only with VP's 43-civ option, IGE, Intel Arc, DX11): unit flags
  drawn with one wrong icon, black notification icons, "until a save reload" (0900's reading of the picture). The
  reporter later wrote that a game with VP64 uninstalled still showed it, and 0900 closed it as not ours.
- Upstream #13717 (the same reporter, 2026-12-03/04): "Messing with terrain quality fixed the bug"; azum4roll: minimum
  terrain quality is known to break things. JohnsterID found a log of our compositor (loaded from `MODS\(1) Community
  Patch`) in both of the reporter's log zips and could not reproduce without it (Huge Archipelago, 43 civs, 20 city
  states, CP only with 5.5.0's 43-civ DLL, every graphics option at minimum, DX11 and DX9, 15 turns). The zips were not
  downloaded (D308 covers only VP64's own diagnostic zips).
- 0871 [C + L] (2026-11-30): at `TerrainDetailLevel = 0` the EXE creates 4,096 + 512 small terrain textures that levels 1
  to 3 do not, at start-up, and its texture handle table (12,287 handles, no message when full) runs out; every texture
  created after that draws black or as another texture. The interface's icons load last and break. Stock, with and
  without the patch; plain Civilization V sits 58 handles under the limit, VP's full interface goes over at once.
- 0984 (2026-11-30, on main since 4b06fc092): the installer sets `Terrain64Chunks = 16` (the EXE's own value at levels
  1-3) with a side file, the removal puts the player's value back. **No released installer carries it yet** [C, 2026-12-04:
  `terrain-cap` is not in the `payload.iss` of 0.1b5h1, 0.1b6h1 or 0.1b6h2]; it ships with beta 7 (`docs/BETA-TESTERS.md`
  section 3 "from the release after beta 6").

## 3. What "disabling the patch" can mean, and whether each leaves shell_composite.dll loaded [C, main 346c26895]

The compositor is loaded in one place only: `ProxyShell::OnBoot` (`proxy/src/proxy_shell.cpp`, the `LoadLibraryW` of
`g_cfg.compositePath`), and only when `[Renderer] ServerRenderer = 1` and `shell_composite.sha256` names this proxy's
and the compositor's SHA-256 (or the test marker `crashlogs\shell.helper`, which no installer writes). `OnBoot` is
called from `DllGetGameContext` only when the boot is not in off mode (`if (!g_offMode)`, `proxy/src/proxy_rt.cpp`
about line 3424). Every off path ends elsewhere:

| What a player may call "disabling the patch" | What runs | shell_composite.dll |
|---|---|---|
| The off switch, `vp64helper off` (`vpproxy.ini` mode=off) | the proxy loads `CvGameCore_Expansion2_x86.dll` (VP's own DLL) and forwards to it; `OnBootOff` installs only the farm builder guard and the UI queue guard (D224, D225); with config.ini still in the patch's form: no play, the report (0635) | **not loaded** [C; L in section 4 once run] |
| The failure popup's "Remove 64bit patch" (failed=1, D240) | as the off switch | **not loaded** [C] |
| An unknown EXE build, the DX9 or Touch EXE (0863) | the EXE-build gate: the 32-bit fallback DLL (or no play in the A'' form) | **not loaded** [C] |
| The installer's *Remove the patch* | every file of the record deleted when its hash matches, among them `shell_composite.dll`, `.sha256`, `.ini` (`install.iss` `P64DeleteOwn` lines 1494-1496); VP's DLL back by hash | **gone** [C]; the compositor's **logs stay** in `Documents/My Games/.../Logs` unless the box "also remove logs, reports and your settings" is ticked (unticked by default, `patch64.iss` `RemoveLogsBox`, `/REMOVELOGS=0`); since ticket 5199 (branch, 2026-12-04) the unticked removal moves them into `Logs\VP64\old\<stamp>\` |
| Unticking Community Patch in the mods menu | the EXE loads no `(1) Community Patch` DLL at all | not loaded |
| VP's own installer over the patch | VP's installer deletes `(1) Community Patch` (installer-notes 11.3) | gone; logs stay |

**Stale logs [L, 2026-12-04, c5h-55-a]:** the game does not clear files in `Logs` that it does not write itself. On
c5h-55-a `shell_composite.log` of 2026-12-02 16:23 and ten rotated `shell_composite.<stamp>.log` files were still there
after later stock starts (2026-12-03 00:55, and this ticket's stock arms at 07:03 and 07:07, whose `Lua.log` and
`APP.log` were new). The compositor's first line names the folder it was loaded from (`DLL dir ...\MODS\(1) Community
Patch\`). So a Logs folder zipped after a removal still holds the compositor's log of the last patched session, with
that path, although the compositor is no longer installed or loaded. Whether the reporter's zip held a current or a
stale log cannot be told without its dates (the zips were not downloaded).

**The helper's default paths [C, `proxy/helper/vp64helper.cpp` line 46, `proxy_cfgini.cpp` `ConfigIniPath`]:** `--config`
defaults to `VPPROXY_TEST_CONFIG_INI`, then `C5_DOCUMENTS`, else the real user's Documents (`SHGetFolderPathW`
CSIDL_PERSONAL); `--options` to the `vpproxy.ini` beside the helper. So a helper of a TEST INSTANCE run by hand without
`--config` and `--vp64-options` acts on the machine user's own `config.ini` and `VP64Options.ini`, not the instance's
(2026-12-04 07:21, this ticket: it happened; MC-B #29840). Drivers name every path (`drv_5193.sh` `helper`).

## 4. Live runs [L, 2026-12-04]

Instance c5h-55-a (F:, EXE build 26577625, VP 5.5 mods form), MC-B GO #29822, laid as VP's "43 Civ Community Patch
only" component by 0900's driver (`server/evidence/0900/drv_0900.sh prep` + `cponly`: VP 5.5's release 43-civ DLL
b65231d5..., the (3b) 43 Civs folder, UI_bc1 and VPUI out of the DLC folder, CP's own LUA folder in; every file by
SHA-256). Save: a copy of 0900's `C5H-0900-M43-T20` (43 majors + 20 city states, Huge Continents, turn 20, human India)
as `C5H-5193-M43-T20`. `GraphicsSettingsDX11.ini` backup f1d9cf01... (TerrainDetailLevel 3, Terrain64Chunks 4096), each
arm the backup with its keys changed. 2554 x 1411 windowed, RTX 4080. Stock arms on VP 5.5's -ia 43-civ DLL (4ef94f1d...,
for the Lua channel) with config.ini's six D33 keys at 0; patch arms on the 0.1b5h1 release installer (b7355a1c..., the
reporter's version; m43 variant, configuration i3, ServerRenderer = 1). One load per arm, the load screen closed, the
table read 20 s later. The table is read with `server/evidence/5193/handles_x.py` (0871's reader with the addresses
carried from build 4390913 by `tools/exebuild/addr_match.py` and kept in a local cache, D202; the allocator's 0x3000
limit is checked in the live process before anything is read). Driver `server/evidence/5193/drv_5193.sh`, one arm
`arm_5193.sh` (with STRESS=1 it also opens and closes the tech tree, F6, and the diplomacy overview, F4). Pictures
DIAGNOSTIC (D112), in Visual Checks under 5193, not in git.

| Arm | Patch | TerrainDetailLevel / Terrain64Chunks | handles: next of 12,287 / live / free for reuse | shell_composite.dll | interface at load |
|---|---|---|---|---|---|
| s0 | stock | 0 / 4096 | **12,287 / 12,274 / 13** (at the limit) | not loaded | whole |
| s1 | stock | 1 / 4096 (the EXE caps it at 16) | 9,433 / 9,432 / 1 | not loaded | whole |
| p0 | 0.1b5h1 | 0 / 4096 (the reporter's state) | **12,287 / 12,254 / 33** (at the limit) | loaded, from `MODS\(1) Community Patch` | whole |
| p0s | 0.1b5h1 | 0 / 4096, tech tree and diplomacy overview opened | 12,287 / 12,254 / 33 at every step | loaded | whole (the tech tree's icons whole too) |
| p0c | 0.1b5h1 | 0 / **16** (0984's cap, set by hand) | 9,156 / 9,155 / 1 | loaded | whole |
| off0 | 0.1b5h1 installed, **switched off** (`vp64helper off` with the instance's paths: mode=off; the fallback DLL swapped for the -ia 43-civ DLL for the Lua channel, put back by hash after; D33 keys at 0) | 0 / 4096 | 12,287 / 12,274 / 13 (= s0) | **not loaded** (the proxy and `CvGameCore_Expansion2_x86.dll` are; vpproxy.log: "boot: mode=off: the original 32-bit DLL ... loaded") | whole |
| s9 | stock **after the installer's removal** (0.1b5h1, logs box unticked) | 3 / 4096 (the instance's own) | 11,046 / 11,045 / 1 | not loaded (file gone) | whole |

**In play [L]:** st0 (stock, level 0, the same load) ended one turn (turn 20 to 21, the AI's 62 other players moved):
the table went from 13 free to **12,287 of 12,287 live, 0 free: exhausted**; every texture the session creates after
that gets handle 0. The map view at turn 21 was still whole (its textures existed before), so what breaks is whatever
the session loads next.

**Turn arms with the camera on other civilisations' units [L]** (`tarm_5193.sh`, one ended turn, then 0900's
`lookat.lua` on players 22, 30, 38, 42, 50):

| Arm | Patch | TerrainDetailLevel / Terrain64Chunks | handles after the turn: next / live / free | at player 22's neighbours |
|---|---|---|---|---|
| st1 | stock | 0 / 4096 | 12,287 / 12,287 / **0, exhausted** | two round unit flags with an eagle-head icon, a spearman flag right (vc-20261204-073811-workstation-ac95) |
| stc | stock | 0 / 16 | 9,194 / 9,194 / 0 (3,093 never used) | **the same two eagle-head flags** on the same units |
| pt0 | 0.1b5h1 | 0 / 4096 | 12,287 / 12,272 / 15 | the same two eagle-head flags on the same units |

So the eagle-head flags are not caused by the full table (section 1, correction). Correction 2026-12-04 08:25: this
paragraph first read "Fork #15 reproduced without VP64: two unit flags show one eagle-head icon instead of their unit
type"; stc, run after it, refutes that. No picture of these arms shows a black or wrong icon that the capped arm does
not show. One turn after load, the patch arm still had 15 handles free where stock had none.

**The removal and the logs [L]:** the 0.1b5h1 removal (exit 0) left the My Games tree equal to its state before the
install outside the run outputs, except `GraphicsSettingsDX11.ini` (this ticket's arms; put back by hash at the end).
`Logs/shell_composite.log` (the last patched session's, 07:20:51) and nine rotated compositor logs stayed. The stock
start s9 after the removal rewrote `Lua.log` (07:30:39) and left `shell_composite.log` byte for byte as it was
(SHA-256 7c9b56fe... before and after), with its first line still naming `MODS\(1) Community Patch\` as the folder the
compositor was loaded from. So a player's Logs folder shows the compositor's log after the patch is gone.

What the table says [L]: a 43-civ Community-Patch-only game at Terrain Detail Minimum uses every never-used handle the
EXE has by the time a turn-20 save is loaded, **with and without the patch**; only the 13 (stock) or 33 (patch) handles
given back since remain. The next textures the session needs (a new unit model, a leader scene, an era's art, a mod's
icon atlases such as IGE's) get handle 0 and draw black or as another texture: 0871's fault. One step up (Low) leaves
2,854 handles free; the cap at Minimum leaves 3,131. The patch does not add to the count: p0 holds 20 fewer live
handles than s0 [L] (why is not read: [I] the EXE's systems that the D33 keys switch off, fog, forests, decals, load
fewer textures).
Opening the tech tree and the diplomacy overview needed no new handle (their icons are in atlases loaded at start-up).

Not yet seen in these arms: the broken picture itself (the session would have to need about 15-35 more textures:
more turns, a leader screen, the reporter's IGE and mod civilisations). Planned after W246's live look and MC-B's word:
turns on s0 and p0 until the table's free list is used up, then a picture; the off switch with the module check; the
removal and one stock start after it.

## 5. Reply draft for fork #15

`server/evidence/5193/reply-fork15.txt` (plain words, name-free signature, D373; for the MC to post or change). Its
claims match section 1. It says "the same thing happens without VP64" because that was reproduced (st1).
