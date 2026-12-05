# Fork #26 / #27: the Worker Planner crash on VP 5.5 with EUI (ticket 5092, 2026-12-01)

Fork issue #26 (beta 6, VP 5.5 modpack with EUI, EXE build 26577625, Linux/Proton): opening VP 5.5's Worker Planner
crashes the EXE every time, an access violation reading NULL on the main (UI) thread. Fork issue #27 (beta 6, VP 5.5
mods form with EUI, Windows): "Game crashed when clicking the hex grid icon", an access violation on one of the EXE's
render worker threads. Marks: `[C]` decompile or file read, `[L]` live, `[I]` inferred. Addresses are build 4390913
VAs (ImageBase 0x400000); no build 26577625 address is written here (D202). Two EUI icons look like a hex grid: the
Worker Planner's (top right, a hex with a road under a paint brush) and the minimap panel's Strategic View toggle
(bottom right, a honeycomb; tooltip "Toggles between the Strategic View and Normal Game View (F10)") [L, pictures of
2026-12-01]. Driver and readers:
`server/evidence/5092/` (README there).

## 1. Result

**#26 is a Vox Populi install mismatch that the EXE's own highlight code turns into a crash; the patch is not in the
faulting path, and the stock game (patch off) is exposed the same way [C + L].**

- VP 5.5's Worker Planner (`(1) Community Patch/Core Files/New UI/WorkerPlanner.lua`, upstream #13428) highlights plots
  with 18 named styles; 17 of them (`WorkerPlanSelected`, `WorkerPlanBuilt`, ... `WorkerPlanRouteStrategic`) exist only
  in VP 5.5's `Assets/DLC/VPUI/Core/Highlights.xml` (60 styles). VP 5.4.8's copy of that file has 43 styles and none of
  the 17 (`RoutePlannerCityConnection` is in both) [C, file reads of the Release-5.5 tree and of a 5.4.8 instance,
  2026-12-01; SHA-256 5.5 `d4faaa5934ee...`, 5.4.8 `8d6854d8bea3...`].
- The EXE loads `Highlights.xml` once per Overlay start-up into a hash map of style records; the
  `SerialEventHexHighlight` handler (0x574A00) looks the style up with the map's `operator[]` (0x755430), which on a
  miss inserts a record copied from an uninitialised stack buffer, then compares that record's first word (the style's
  name pointer) with `"ValidFireTargetBorder"` by an inline `strcmp`: **0x574B03 `mov al,[ecx]`** [C, decompile of build
  4390913; the same function in build 26577625 by a 16-byte unique match at the fault, `tools/exebuild/addr_match.py`].
  This is bug 0127's mechanism (`../02-exe-internals/disable-systems-and-masks.md`, "Hex highlights with the Overlay
  system off"), there reached through an empty map.
- **#26's fault is that instruction**: its proxy record (`exe-crash.txt`) names the EXE offset whose build-4390913
  equivalent is 0x574B03, a read of 0x00000000 on the main thread [C, the report's `exe-crash.txt` + the address map].
  The run had `[Renderer] ServerRenderer = 0` (no composite, no view-mask write: the EXE drew the world itself), so no
  renderer part of the patch was in play [C, the report's `vpproxy.log`].
- #26's player installed VP 5.5 as our `vp5.5-modpack-test` zip (fork release for issue #16), which carries only
  `VP_MODPACK/` (Mods, Override, UI, the package file; no `Highlights.xml`) [C, the zip's listing, the
  build's own copy of the release asset]; VP's installer lays `Assets/DLC/VPUI` (and EUI's `UI_bc1`) beside it. A player who drops the
  zip over an install made by VP 5.4.8's installer keeps the 5.4.8 `VPUI/Core/Highlights.xml` [I: the player's install
  was not listed; to confirm, ask for that file's size or SHA-256].

**#27: the same trigger is likely, not established [I].** The icon EUI shows for the Worker Planner (`DC45_WorkerPlanner.dds`,
(3a) EUI compatibility files) is a hex with a road under a paint brush, which a player can call a "hex grid icon". A
missed style leaves a record of stack garbage in the map; when the strcmp survives (the garbage word is readable), the
plot keeps that record and the EXE's overlay renderer later draws with its garbage type, texture and colour fields. #27's
fault is in the EXE's draw-list executor (build 4390913 0x8BF5B0, at 0x8BF643: `movzx eax, word [ecx+2]` with ecx a
garbage state pointer, read of 0x8B3F8D4A) on a render worker thread [C, decompile + the report]. Whether the player's
VPUI is 5.4.8's, and which icon they clicked, are open (questions asked on #27).
*Corrected 2026-12-02 (ticket 5115): the player answered that it was "something in the bottom right" (the minimap
panel's Strategic View button or its hex grid toggle), not the Worker Planner; the garbage pointer is a draw record
pointer taken from a command entry, not a style record; the Worker Planner trigger does not fit #27. Section 6 is
current for #27.*

## 2. Live checks (c5h-55-mpk, EXE 26577625, VP 5.5 modpack + EUI, save copy MPK55-STD-T0019, 2026-12-01) [L]

The style map was read by `server/evidence/5092/stylemap.py` (ReadProcessMemory: count and names only).

| Arm | VPUI Highlights.xml | Patch | Style map after load | Worker Planner / planner styles | EXE |
|---|---|---|---|---|---|
| S1 10:28 | VP 5.5 (60) | off (VP's own 32-bit DLL, -ia build) | 60, all 17 planner styles | opened (interface mode 25), no insert | alive |
| P1 10:45 | VP 5.5 (60) | 0.1b6 by its installer (ServerRenderer = 1; the composite never inserts on this test instance, runbook trap 0865) | 60 | opened, no insert | alive |
| P2 11:07 | VP 5.4.8 (43), swapped in after a SHA-256 backup | 0.1b6 | 43, the 17 missing | opened; one `WorkerPlanSelected` highlight from the Lua channel inserted a record (count 44) whose first word points at junk bytes ("dM-*"); three more left on: 46 records, EXE alive 30 s | alive (the stack word was readable: the lottery of bug 0127) |
| P3 11:15 | VP 5.4.8 (43) | 0.1b6 | 43 | opened, then a posted click on a revealed plot: the planner's own update selected it (`SelectPlot` -> `WorkerPlanSelected`), count 44, the new record's first word again junk; no selection outline drawn; alive 60 s | alive |
| S2 11:23 | VP 5.4.8 (43) | off (the installer's removal, VP's -ia DLL) | 43 | the same click: count 44, first word junk; no selection outline; alive 30 s | alive |

**What the live runs settle:** the insert of an uninitialised style record for every planner style is the same with
the patch on and off; whether it then faults depends on the stack word the EXE copies, which differs by caller and by
system. On this Windows workstation it was a readable pointer in all four inserts; on #26's Linux/Proton system it was
NULL, every time. The fault itself was therefore not reproduced here; its site and mechanism are `[C]`, the trigger
`[L]`. The style map: build 4390913 global 0xCF0A48 (list head pointer at +8, count at +0xC; nodes `next`, `prev`,
key, then the record, whose first word is the interned name), read only.

## 3. Fix (proposal to the MC; no instruction bytes, D228)

No change of the patch's product code is needed for the cause: the patch is not in the faulting path, and the stock
game crashes the same way on such an install. The faulting code is the EXE's; filling its style map from the proxy
would need EXE code or the EXE's allocator (the map frees its nodes with the EXE's heap), and dropping unknown styles
would mean wrapping `Events.SerialEventHexHighlight` in every UI Lua state. The cause is the player's install, so the
fix is there, ranked:

1. **The installer** (`tools/installer`, outside this ticket's files; the MC filed it as ticket 5096 for beta 7, a
   warning page rather than a refusal; not in 0.1b6h1): before installing into a VP 5.5 layout (the CP mod has `Core Files/New UI/WorkerPlanner.lua`),
   read `<game>/Assets/DLC/VPUI/Core/Highlights.xml`; when it is missing or lacks `name="WorkerPlanSelected"`, stop with
   a message (and exit code) such as: "Vox Populi's interface files in Assets\DLC\VPUI are from an older Vox Populi (or
   missing). With them, VP 5.5's Worker Planner crashes the game, with or without this patch. Run Vox Populi 5.5's own
   installer once, then this one." Read only; it never writes VP's DLC folder. A failing-first test: a fixture game tree
   with the 5.4.8 file (and one with none) must refuse; the 5.5 file must pass.
   **Built (ticket 5096, 2026-12-01, branch `task-5096-vpui-check`): `installer-notes.md` section 20.** As the ticket
   set it, a warning page rather than a stop: the installer compares the file's highlight-style count (and
   `WorkerPlanSelected`) with a per-release table (5.4.8: 43, 5.5: 60), for both forms, and lets the player go on or
   cancel; a silent run logs one WARNING line and installs. Live on c5h-55-mpk: warns with 5.4.8's file, quiet with 5.5's.
2. **Our shared modpack** (fork release `vp5.5-modpack-test`, the source of #26's install): its text says "put VP_MODPACK
   into Assets\DLC". **Done in this ticket (MC #25938):** a corrected zip with VP 5.5's own `VPUI` beside `VP_MODPACK`
   (section 4a); the MC replaces the asset and the text.
3. **Known issue line** in the release notes until 1 ships, with the workaround below.
4. **Upstream (VP)**: none needed; VP's installer always lays VPUI 5.5. Lua cannot see the EXE's style map, so
   WorkerPlanner.lua cannot guard itself.

Rejected: a proxy-side guard that reads the map at game start and only logs (prevents nothing); swapping or writing VP's
DLC files from the installer (changes another product's files; the removal would have to restore them).

**Workaround** for #26 and #27 players: run Vox Populi 5.5's own installer (with EUI) once, or copy VP 5.5's
`Assets/DLC/VPUI/Core/Highlights.xml` over the old one; until then do not open the Worker Planner.

## 4. Replies for the fork issues (drafts for the MC)

**#26:** Thank you, the report folder pinned it down. The crash is in the game's own highlight code, not in the 64-bit
patch: Vox Populi 5.5's Worker Planner colours plots with highlight styles that only VP 5.5's interface files define
(`Assets\DLC\VPUI\Core\Highlights.xml`). When that file is still an older Vox Populi's, the game builds the missing styles
from garbage memory and crashes, with or without the patch. Our test modpack carries only the `VP_MODPACK` folder, so on
a game where VP 5.5's own installer has not run, the old file stays; that was our mistake. Fix: the test modpack's
release now carries VP 5.5's `VPUI` folder too: put both folders, `VP_MODPACK` and `VPUI`, into `Assets\DLC`
(replacing the old `VPUI`). Running Vox Populi 5.5's own installer once (with EUI) fixes it as well. Could you tell us whether your
`Assets\DLC\VPUI\Core\Highlights.xml` mentions `WorkerPlanSelected`? The next patch installer will check this file and
tell you before installing.

**#27:** Thank you for the crash files. Two icons look like a hex grid: the Worker Planner's (a hex with a road under a
paint brush, top right) and the Strategic View button (a honeycomb, bottom right beside the minimap). If it was the
Worker Planner's, the same cause as #26 fits your crash. Which one was it? Could you also check whether
`Assets\DLC\VPUI\Core\Highlights.xml` in your Civilization V folder mentions `WorkerPlanSelected`, and whether you
installed Vox Populi 5.5 with its own installer? If the file does not mention it, running VP 5.5's installer once fixes
it. Until then, please avoid that icon.

## 4a. The corrected test modpack zip (MC #25938 (b), 2026-12-01)

The MC ruled the cause out of 0.1b6h1 (stock crashes the same way) and had the zip fixed inside this ticket.
`server/evidence/5092/make_zip.py` copies the released zip (`VP-5.5-modpack-VP_MODPACK.zip`, SHA-256 `abea1097...`,
checked) byte for byte and joins VP 5.5's own `VPUI/` folder after its entries (10 files, each checked by SHA-256 and
size against the Release-5.5 tree's manifest; the zip writes paths with `\`, which Python's append mode would rewrite,
so the new entries are joined by hand in the same separator and one new end record written). Result
`VP-5.5-modpack-VP_MODPACK-VPUI.zip`, 125,610,178 B, SHA-256 `fcb2f8898f70b93efa92c0ea0d0ce5e7fc7cc0eb93d0db4ba63ed481f493889a`,
2,769 entries; read back by Python (CRC, hashes) and extracted by Windows' `tar` (2,753 files) [C]. Its `VP_MODPACK/`
equals c5h-55-mpk's file for file; EUI's `UI_bc1` differs between 5.4.8 and 5.5 in one file only
(`CityView/CityView.lua`), not added. The release text must say: put both folders, `VP_MODPACK` and `VPUI`, into
`Assets\DLC`.

Live check [L] (c5h-55-mpk, EXE 26577625; the instance first set to the player's state, VP 5.4.8's VPUI
`Highlights.xml`, then the zip's two folders laid over `Assets/DLC`):

| Arm | Style map | Worker Planner by its EUI icon (a click, top right) | plot click in the planner | minimap panel's hex icon (Strategic View toggle) twice | EXE |
|---|---|---|---|---|---|
| ZS 11:38, patch off (VP's -ia DLL) | 60, no insert after the clicks | opened (interface mode 25) | white selection outline drawn, map still 60 | strategic view and back | alive |
| ZP 11:43, 0.1b6 by its installer (ServerRenderer = 1) | 60, no insert | opened (mode 25) | white selection outline drawn, map still 60 | strategic view and back | alive |

Against S2 / P3 above (VP 5.4.8's VPUI): there the same click inserted a record and drew no outline. The sequence of
both arms, as `drv_5092.sh` phases: `vpui old`, `layzip`,
`map`, `click 0.972 0.0355` (the planner's EUI icon at 2560x1440), `click 0.55 0.5`, `key Escape`,
`click 0.8536 0.982` (twice), `alive`, `watch 20`.

## 5. Open

- #26: the player's VPUI file is not confirmed old (asked); the NULL word is `[C]` from the report, not reproduced here
  (the word was readable on this workstation in all four inserts).
- #27: see section 6 (ticket 5115): not the Worker Planner; not reproduced; cause open. (Was: "trigger and VPUI
  version unconfirmed (asked); the render-thread fault through a garbage style record is `[I]`", 2026-12-01.)
- The installer check (fix 1): built by ticket 5096 on 2026-12-01 for beta 7 (`installer-notes.md` 20); was "not
  built" until then.
- Not in 0.1b6h1 (MC #25938: stock crashes the same way). The corrected zip waits for the MC to replace the
  prerelease asset and its text.

## 6. Fork #27 again: the minimap panel's toggles (ticket 5115, 2026-12-01/02)

The reporter's answer on #27 (2026-12-02 02:53 UTC): "something in the bottom right, maybe Strategic View, maybe the hex
grid toggle". Re-read and live runs by impl-5115 (account B), branch `task-5115-minimap-toggle-crash`, driver and README
`server/evidence/5115/`. Marks as above; addresses are build 4390913 VAs; no build 26577625 address is written here (D202).

### 6.1 What #27's report holds [C, the zip `20261201-221715`, read as data in its own folder]

- 0.1b6 (proxy `c61998c7...`, server `253e7c4c...`, x64 DLL `21adcfbd...`, the player's VP 5.5 DLL `fd2fc01f...`),
  VP 5.5 in the MODS form with EUI, EXE build 26577625 (Windows 10 19045, RTX 3070, 3840 x 2160 display, a 2560 x 1440
  game target). Options file = the installer's defaults (`ServerRenderer = 1`, units, landmarks, farm fields, combat,
  cities on; path and arc off; the four performance keys as installed). `render.log`: MSAA 8 samples, FOW level 3.
- A new game (Continental Drift map script; "the last save load began: none"); the crash at turn 21, in the human turn,
  601 s after the server attached. The EXE process had started 25 min earlier: **the proxy had booted before in that
  process** (`white mask: ... the white texture an earlier boot of the proxy in this process loaded ... taken over`), so
  the player had left an earlier game (or re-activated the mods) before this one. Consistent with it: `uidraw: grown;
  grown 0 (regrown 0)`: the UI draw buffers were already 4 MB / 16,384 when this boot looked (the earlier boot grew them).
- The last 8 s of `render.log` (22:17:07-22:17:14, the crash 22:17:15.096): the server drew every second (`terrain
  state=OK hidden=0`): the game was **not** in Strategic View during those 8 s (in view mode 2 the composite reports
  NOT_MAP and the server's terrain is hidden). So the click that preceded the crash was either the entry into Strategic
  View (its first frames) or a map-options toggle; which one is not in the logs.
- The fault: an access violation reading 0x8B3F8D4A on EXE thread 412, one of the six EXE worker threads that start
  together (`MSVCR90.dll+0x14710`) and call the DLL's `GetMap` (proxy log 111.3-112.2 s); no stack (D83).

### 6.2 The faulting code [C, decompile of build 4390913; the build-26577625 site by 5092's unique match]

- 0x8BF5B0 executes one draw: its **second** stack argument is the **draw record pointer** (the first is the D3D11
  context); 0x8BF626-0x8BF643 load it into ecx, compare it with the state cache's last record (the cache is the 14th
  argument) and read its topology word `[ecx+2]`. ecx was 0x8B3F8D48. *(Corrected 2026-12-02 by 5115 v2: "its third
  stack argument" and "not a pointer into any stream's data"; the callers below build the record pointer from an index.)*
- Its callers 0x8BFE30 and 0x8C0820 walk one **set** of a command stream: commands `[set+0x58, set+0x5C)` of the
  stream's other half (`stream+0x2070`, 32-byte entries; the same `CCommandStream` layout as the UI draw list of
  `../03-dll-engine-boundary/upstream-13406-product.md` 2.1). The record pointer they pass is always **the draw-object
  table 0x313DE88 + index x 0x80** (the 128-byte draw objects of the pool that
  `../02-exe-internals/disable-systems-and-masks.md` (white mask table, rows 0x4C69B0 / 0x4C5C84) names, limit 0x20000
  objects): for a command with `cmd[3] == 0` the index is `cmd[0]` and `cmd[5]` (a pointer into the stream's data,
  `(cmd[5] - stream[+0x2068]) >> 4`) is the third argument; for a command with `cmd[3] != 0` the index is `[0]` and the
  data pointer `[5]` of each 0x24-byte entry of a list owned by the object `*cmd[7]` (`+0x28` the list, `+0x30` its
  count, `+0x24` its data base) whose mask `[1]` matches `cmd[1]`. So a **bad draw-object index** came from a command
  entry or from such a list. *(Corrected 2026-12-02 by 5115 v2: was "passes `cmd[5]`" / "passes `[5]`" as the record.)*
- The renderer queues up to 0x8000 (stream, set) pairs a frame (`renderer+0x1046C`, `+0x20470`, count `+0x30474`);
  0x8C2960 hands each to a worker job (0x81D950) that records it into a deferred context (`FinishCommandList`, vtable
  0x1C8) when the multithreaded flag is set, which is how a worker thread runs the executor.
- Objects drawn by such lists are released through a reference-counted, frame-deferred free (0x8C4040 -> 0x8C3280: the
  count drops; at zero the id joins the current frame's free list), so a simple "freed on the main thread while a worker
  draws it" race is not what the code shows. Example of such an owner: the trade-route visuals (`TradeVisSystem.cpp`:
  four meshes at 0x1A0C7B8-0x1A0C7C4 drawn by 0x42EA40 inside the Terrain Overlay pass 0x6EAD50, rebuilt by 0x45D740
  when the "show trade routes" flags 0x1A0C77C/0x1A0C77D change: the handlers 0x5B8000 and 0x5C92D0). Note: 0x42EA40 is
  **not** the hex grid (corrects nothing written before; noted because its pass is next to the grid's).

### 6.3 Live runs [L] (c5h-55-d, VP 5.5 mods form + EUI, EXE 26577625, 0.1b6 by its installer with its defaults, 2026-12-01 22:37 to 2026-12-02 00:2x)

Stimuli by posted clicks on EUI's own buttons (the minimap panel's Strategic View button; the Hex Grid, Trade Routes,
Yield Icons and Resource Icons rows of its map options panel) and keys (F10), as a player does; a Strategic View entry is
counted from the composite's `camera: status OK -> NOT_MAP` line, the grid state read through the Lua channel before and
after a storm. A modal popup (a new technology after an AI turn) swallows clicks: arm L3's clicks after such a popup are
not counted below; the counted arm L4 re-ran them.

| Arm | Save copy, settings | Patch | Stimuli (each a toggle) | EXE |
|---|---|---|---|---|
| L1 22:37-23:13 | T5115-CD-T0 (Tiny Continental Drift, turn 0), MSAA 1 | on (ServerRenderer 1, the composite and server drawing: render.log OK) | SV button 20 + 30 (25 entries counted), Hex Grid 42 + 41, both alternating 30 + 40 (the latter while panning 70 s), grid 30 fast (0.15 s) while panning, SV/grid in the short AI turns of turns 0-1 | alive, no box, 0 LOUD in vpproxy.log |
| L2-L4 23:14-23:58 | T5115-LARGE-T200 (Large, 21 majors, turn 200), **MSAA 8** as #27 | on | inside four AI turns (201-206, each 2-5 min): both alternating 20 x 4, F10 10 x 3, while panning; human turn: SV 20 (10 entries), grid 21 (flipped), Trade Routes 21, Yield Icons 21, Resource Icons 21; inside the AI turn of 205: both 20 and SV 20 (10 + 10 entries, all counted) | alive, no box, 0 LOUD in vpproxy.log (server LOUD lines only the known model-store and embarked-unit kinds) |
| OFF 00:00-00:15 | the same Large save, MSAA 8 | **off** (installer's removal; VP 5.5's release DLL `fd2fc01f`, no Lua channel: clicks and keys only, alive and box checks, pictures) | SV button 31, Hex Grid 31, both alternating 30 while panning 60 s, Trade Routes 21, F10 20 (the last picture: in Strategic View with the options panel, as expected) | alive, no box |
| MPK 00:18-00:31 | c5h-55-mpk (VP 5.5 MODPACK form + EUI), T5115-MPK-T19 (copy of MPK55-STD-T0019: Standard Continents, turn 20 as the player's 21), MSAA 8 | on (`C5_FRAME_CAP_AFTER=shell_composite.dll`; render.log terrain OK, msaa 8) | Trade Routes, Yield Icons, Resource Icons 21 each; inside the AI turns of 20 and 21: both alternating 20 and SV 20 each (40 entries counted), while panning; human turn 22: Hex Grid 21 (flipped), SV 20 (10 entries) | alive, no box, 0 LOUD in vpproxy.log |
| MPK-OFF 00:32-00:41 | the same | **off** (installer's removal, `fd2fc01f`, no Lua channel) | as arm OFF: SV button 31, Hex Grid 31, both 30 while panning, Trade Routes 21, F10 20 | alive, no box |

Totals with the patch on: about 95 + 95 + 50 Strategic View entries by the composite's count over the three launches, about
200 hex grid toggles, 21 each of the other three rows. **Not reproduced.** Not run: a second proxy boot in one EXE process before the toggles (6.1),
the reporter's 3840 x 2160 display.

### 6.4 Cause: open [D185 not met]

What is established: the EXE read a garbage draw record pointer out of a command set on a worker thread right after a
click in the minimap panel, with the patch on, in the second proxy boot of that EXE process. What is not: which stream
or list held the garbage, and whether the patch put it there. *(2026-12-02, 5115 v2: the second report (6.6) has the
same executor, the same entry into Strategic View and an earlier proxy boot too; the bad value is a draw-object index.)*
*(2026-12-02, 5115 v2b: the replay of the player's process history ran, 6.8: 416 Strategic View entries in later boots,
not reproduced; candidate 1 is not shown by it.)* Candidates, none shown [I]:

1. **A leftover of the earlier proxy boot in the same process** (6.1): the class of `../03-dll-engine-boundary/proxy-design.md`
   38.3 (C functions and objects of an unloaded proxy image still reachable from the EXE) or EXE state the first boot
   changed and the second took over (the white mask's view entry and base layer, the grown UI draw streams). This is
   the one thing #27's run has that none of the runs here had.
2. **The grown UI draw stream**: its command blocks come from the EXE's `operator new[]` and are not cleared; a set
   whose range ever passed the commands written in a frame would read heap garbage there, where the stock arrays hold
   old, still-pointing entries. No path that reads past the count is known [I].
3. **A stock EXE fault** in the Strategic View or overlay code that the toggles exercise, independent of the patch:
   the stock game was not run under #27's conditions (MSAA 8, 4K) here.

**What would settle it** (proposals to the MC; none built here):
- A replay of the player's process history: a game, back to the main menu (stock menu flow, mods re-activated: the
  second boot), a new game, then the toggles; the 0805 driver (`proxy/tests/reload_after_game/drv_0805.sh`) has the menu
  steps.
- More in the proxy's crash record (`proxy_crash_filter.cpp`, ticket 0419): the faulting thread's return addresses that
  lie inside the EXE (and the proxy's own image), as module + offset, the way `where:` is written now; no data, no
  memory. With them the next report names the stream's owner. Whether that stays within D83 is the MC's (or the owner's) call.
- An opt-in full dump of the EXE on its crash for beta testers who agree (not shipped today: D83 left the EXE's memory out).

### 6.5 The plain-words line for #27 (D295 form, draft)

"We tried both icons in the bottom right of the minimap several hundred times, on a Vox Populi 5.5 game with EUI and
beta 6, with 8x anti-aliasing as on your machine, in your turn and during the AI's turns, with the patch on and off, and
the game did not crash. Your report shows one more thing we have not tried yet: the patch had already been started once
in the same game session (you had played or loaded another game before, without restarting Civilization V). If it
happens again, please send the new report and say which icon it was and whether you had returned to the main menu
before."

### 6.6 The second report and what both crashes share (5115 v2, 2026-12-02 06:05-06:19, impl-5115, account B)

The reporter on #27 (2026-12-02 05:45 EST): "definitely Strategic View" (not the hex grid), with a second report,
`20261202-204247.zip` (30,495 B, SHA-256 `3952424d...`; downloaded by the D308 standing yes into its own new folder
under `C:/c5-64bit-work/reports/`, unpacked with path checks, read as data with `python -I`; not committed).

**What the second report holds [C].** The same 0.1b6 files by hash (proxy `c61998c7...`, server `253e7c4c...`, x64 DLL
`21adcfbd...`, the player's VP 5.5 DLL `fd2fc01f...`), the same EXE build 26577625, the same machine (RTX 3070, 3840 x
2160 display, a 2560 x 1440 target), `VP64Options.ini` and `vpproxy.ini` byte-identical to the first report's (the
installer's defaults), MSAA 8, FOW level 3. A new game again (0 save loads in this boot); the crash at turn 77, in the
human turn, 4006 s (67 min) after the server attached; the EXE had started 227 s before the proxy's boot. `render.log`'s
last second (0.87 s before the crash) has the server drawing (`terrain state=OK hidden=0`), as in the first report: the
click that preceded both crashes was the **entry into Strategic View**, in its first frame(s). No LOUD line in the last
64 KB of `vpproxy.log` but the crash; the server's last LOUD lines are the known model-store kind.

**The fault [C, decompile of build 4390913; the site carried by `tools/exebuild/addr_match.py`, unique bytes, high].**
The same executor 0x8BF5B0, at 0x8BF6ED (the first report: 0x8BF643), an access violation **reading 0x34**, on an EXE
worker thread. 0x8BF6ED is the first compare of the pixel-shader resource loop: `[state cache + i*4 + 0x34]` with
i = 0, so the state cache pointer (the 14th argument, `[esp+0x16C]`) read 0. It was not 0 at entry: 0x8BF63B had
already read `[cache]` through the same slot. Between the two reads the function runs only the topology calls
(ID3D11DeviceContext `IASetPrimitiveTopology`, when the topology changes) and 0x8BD160, which copies the record's
texture handles into two stack arrays: `count = byte [record+0x7C]` shader-resource pointers from the texture table into
`[esp+0xCC]` (22 dwords below the saved registers) and the samplers (`byte [record+0x7E]`, or the same count) into
`[esp+0x64]`, with **no bound**. A count of 41 or more writes over the saved registers, the return address and the
arguments; slot 40 of the resource array is `[esp+0x16C]`. So [I, strong: the only write path between the two reads]:
the record was readable memory that is not a draw object, its "texture count" byte was large, and the copy zeroed the
cache argument (a texture-table entry of 0). That is the first report's fault one step later: there the record pointer
itself was unreadable.

**The first report's pointer is a draw-object index [C, arithmetic].** 0x8B3F8D48 = the build-26577625 draw-object
table + **0x1108540 x 0x80 exactly** (remainder 0; the table carried by `addr_match.py`, three data xrefs, high; its
26577625 value is kept local, D202). An index of 17,859,904 in a pool whose limit is 0x20000 (131,072): the command
or list entry that named it was not a draw command.

**Both crashed processes had an earlier proxy boot [C, the two reports' logs].** Both `vpproxy.log` tails say
`uidraw: grown; grown 0 (regrown 0)`: the UI draw streams were already 4 MB / 16,384 when that proxy image first
looked, and only a proxy grows them (`proxy_uidraw.cpp`: `grown` counts this image's growths; a fresh EXE has the
stock 1 MB / 4,096). Every one of the ten 0.1b6 launches on c5h-55-d (2026-12-01 21:18 to 2026-12-02 04:48, v1 and
others; run folders read 2026-12-02 06:2x) logs `grown: stream ..., after 2 frames (growth 1 this process)`. The first
report adds the white mask's "earlier boot ... taken over" lines (6.1); the second report's tail starts at 2883 s and
does not reach its boot lines. So **every crash has the second (or later) boot in one EXE process, and none of the
~460 Strategic View entries of 6.3 did**: v1's launches each loaded one save into a fresh EXE.

What this does not show: which stream or list held the bad entry, and through what the earlier boot leads to it.
Candidates in 6.4 stand; the first is now the leading one. The test: 6.7 (live, the player's process history).

### 6.7 The second-boot arm: first attempt, and how to run it (2026-12-02, c5h-55-d, MC-B GO #27383) [L]

Set-up: c5h-55-d (VP 5.5 mods form + EUI, EXE 26577625), 0.1b6 laid by its installer with its defaults, MSAA 8
(`drv_5115.sh msaa 8`, backup by hash), save copy `T5115B-LARGE-T200` (= `HI-KIT-MEDIEVAL-LARGE-55-T200`, SHA-256
`699e9bde...`), the harness's front end (`frontend.py prepare --mods cp,vp,eui --load ...`). Work folder
`F:/c5-64bit-work/5115v2/run`.

What ran (06:24-06:28): boot 1 (run folder `...-062403-...-1`, `growth 1 this process`), in game at turn 200, 10
Strategic View entries by the minimap button, then `drv_5115.sh exitmenu` (`Events.ExitToMainMenu`): the main menu
came up (picture `shot-b1-menu`). MODS (0.4996, 0.4709 of the client) opened the mods browser; its **Back** (0.3563,
0.7078) was clicked. Then account B reached its weekly limit (06:27) and the run stood until 12:33.

Result: **no second boot happened.** At 12:33 the EXE (alive, no box, at the main menu) still had only boot 1's run
folder; boot 1's `vpproxy.log` has no shutdown line before the exit, so Back on the mods browser under the harness's
front end did not unload the proxy here (unlike `../03-dll-engine-boundary/proxy-design.md` 38.2 session 1, on build
4390913). The EXE was ended by the main menu's EXIT and its Yes (0.4996, 0.6454 and 0.4996, 0.5106): the proxy's
orderly shutdown ran, the server logged `shutdown complete`, leftovers clean. No autosave was written in the run.
Restored: layout removed by the installer (tree diff outside Logs/cache: only the save copy, then removed by hash),
MSAA back by hash, autosave folders and the other saves equal to their snapshots, front end restored, `provision.py
verify` ok, instance released (12:3x).

How to get the second boot next time [I, from 38.2]: the **stock-acting** front end (`frontend.py prepare --mods ""`,
0805's `menu` phase): the stock MainMenu calls `Modding.ActivateDLC()` when it is shown after Exit to Main Menu, which
unloads the proxy (path B); then MODS, NEXT loads it again (boot 2, `grown 0` expected in its `vpproxy.log`), then
SINGLE PLAYER, LOAD GAME, the save row, Load Game by clicks (positions in proxy-design.md 24.5, 2554 x 1410 client,
each checked on a picture first). The first boot with that front end also needs the clicks (MODS, NEXT, SINGLE
PLAYER, LOAD GAME). Check `drv_5115.sh boots` after each step: a second run folder for the same EXE pid with
`grown 0` is the condition both player crashes had. Then the Strategic View storm (100+ entries, human and AI turns,
panning) and a long session (40-60 min). *(Done 2026-12-02 by 5115 v2b: 6.8.)*

### 6.8 The second-boot arm run (5115 v2b, 2026-12-02 12:48-15:4x, impl-5115b, account B, MC-B GO #27478) [L]

Set-up: c5h-55-d (VP 5.5 mods form + EUI, EXE build 26577625), 0.1b6 laid by its installer with its defaults (proxy
`c61998c7...`, the player's file), MSAA 8 (`drv_5115.sh msaa 8`, backup by hash), save copy `T5115C-LARGE-T200`
(= `HI-KIT-MEDIEVAL-LARGE-55-T200`, `699e9bde...`), the stock-acting front end (`frontend.py prepare --mods ""`),
hidden and frame-capped (30 fps), one D155 watcher per launch, no timing. Work folder `F:/c5-64bit-work/5115v2b/`
(pictures DIAGNOSTIC, not committed). Every menu step by posted clicks (positions in `server/evidence/5115/README.md`);
no Lua-channel request from Exit to Main Menu until the next game was on screen (38.3's harness-only fault).

**The player's process state was reproduced [L].** One EXE process (pid 40340), three proxy boots, each its own run
folder: boot 1 (MODS, NEXT; LOAD the save; 10 Strategic View entries; `grown: ... (growth 1 this process)`); Exit to
Main Menu (`Events.ExitToMainMenu`): the stock MainMenu's `ActivateDLC` unloaded the proxy in order (`detach: after the
orderly shutdown`); MODS, NEXT: boot 2 (`white mask: ... an earlier boot ... taken over`, base layer taken over, farm
guard `attach 2 in this process`, uidraw `EXE checks passed` and no `grown:` line, so `grown 0` as in both reports;
pool pass at boot 2: high-water 80,372, live 38,575; #27's first report: 81,892 / 38,319). So an earlier game in the
same process and the "taken over" state are the player's, number for number.

| Arm | Boot, game | Stimuli | Result |
|---|---|---|---|
| B2 13:15-13:56 | boot 2, the Large T200 copy loaded by clicks (turns 200-209) | 120 Strategic View button clicks in a row, then 8 rounds of: 20 clicks in the human turn, the turn ended, 20 clicks and 6 F10 inside the AI turn while panning (key pans 40 s); a tech popup swallowed some clicks (closed by its Continue) | **171 Strategic View entries** (composite `camera: OK -> NOT_MAP`), 41 min in game: alive, no box, no exe-crash record |
| B3 14:02-14:57 | boot 3 (after Exit to Main Menu from boot 2, the same EXE), a NEW game (Communitas, Huge, Emperor, the setup screen's Start Game), turns 1-22 (#27's first crash: turn 21 of a new game) | the same rounds; from 14:35 the storms by F10 (the button clicks toggled only about one time in six in this game; F10 about one in two) | **245 Strategic View entries**, 55 min in game: alive, no box, no exe-crash record |

End (15:00): Exit to Main Menu (boot 3 unloaded in order), the main menu's EXIT and Yes: EXE exit code 0, watcher
`boxes_seen 0`. Totals in one EXE process: 10 + 171 + 245 = **426 Strategic View entries, 416 of them in a later
boot**, about 100 min in game, with the player's settings and the player's "taken over" state. **Not reproduced.**
So a later proxy boot is not enough by itself; with #27's two reports it stays a condition both crashes had [C], not a
cause [I]. Restored: MSAA by hash, the save copy removed by hash, `auto` and `auto/prev` back to their snapshots (the
new game had moved the 62 autosaves into `auto/prev` as `0ld*` copies; all 76 files there were copies or this run's
own), the layout removed by the installer, front end restored, `provision.py verify` ok, instance released.

What remains different from the player's two crashes [I]: the 3840 x 2160 display (the game at 2560 x 1440 there,
2554 x 1410 here), the GPU and driver (RTX 3070), a human's input timing, and run length (the second crash came after
67 min of one game). Cause open (D185 not met); 6.4's candidates stand, and the next lever is 6.9.

### 6.9 Proposal: EXE return addresses in the proxy's crash record (for the MC; not built)

*Built 2026-12-02 by ticket 5142 (branch `task-5142-crash-return-addresses`): see 6.10 for the record's new lines, how to
read them and the tests. The text below is the proposal as written.*

The MC's ruling of 2026-12-02 01:0x (ticket log) allows reading return addresses in a player's crash record and mapping
them locally (commit only build-4390913 VAs or function names, never a 26577625 value, D202). Today's record
(`proxy_crash_filter.cpp`, ticket 0419) holds none ("no code bytes, no stack and no memory"). A small addition would
let the next #27-type report name the stream's owner: in `Record`, under SEH, read up to 256 dwords from the faulting
thread's `ContextRecord->Esp` and list, as `module+offset`, the first 24 values that fall inside the `.text` of the EXE,
the proxy, the composite or `d3d11.dll` (module ranges from `GetModuleHandleEx`/`VirtualQuery`), plus `Ebp`'s frame
chain where it stays inside the stack. No stack data, no memory content, only addresses inside code sections. It needs
proxy code (outside 5115's touches), a unit test with a fake exception record, and the MC's D83 word that the record
may carry them; a player's next crash file then answers the question this ticket could not.

Harness notes found on the way [L]:
- **c5h-55-d's install `MainMenu.lua` is not stock**: its install-manifest copy (`5c525c54...`) loads the newest save
  on `SystemUpdateUI.ReloadUI` (after a mod activation). A launch whose prepared front end was put back (here: a launch
  that failed on a missing `tools/harness/native/bin/bg_helper32.exe`; set `C5_HARNESS_BIN` or build the helpers)
  then loads whatever autosave is newest: here a 43-civ autosave, which the patch refused by design (`m43-save-m22-dll`,
  a report folder, exit 3, no box). Always `prepare` again after a failed launch.
- One `cli.py status --json` under load answered `running: false` for the live game (13:16:24); `drv_5115.sh alive`
  now looks twice, 3 s apart.
- The mods menu's SINGLE PLAYER screen holds SET UP GAME and LOAD GAME at 0.4071 and 0.4383 of the client (24.5's
  LOAD GAME 0.471 is the unmodded menu's).

### 6.10 The crash record's code addresses (ticket 5142, built 2026-12-02, account B, impl-5142)

Branch `task-5142-crash-return-addresses`. Code `proxy/src/proxy_crash_filter.{h,cpp}` (`FormatRecord` takes the faulting
thread's `CONTEXT`; `Record` passes `ep->ContextRecord`); tests `proxy/tests/crash_filter_standin.cpp` and
`test_crash_filter.py`; live tools `server/evidence/5142/` (README there). The MC's D83 word: 6.9's ruling of
2026-12-02 01:0x.

**What the filter now reads [C, the code].** From the faulting thread's `esp` (rounded up to 4) upward: the readable
committed region holding `esp` (VirtualQuery: committed, no guard or no-access page) bounds the read, at most 256 slots
(1 KB on x86); each slot read under SEH (`__try` around a non-inlined read). A value is kept only when VirtualQuery
puts it in a committed, executable page (`PAGE_EXECUTE*`) of an image (`MEM_IMAGE`) whose allocation base is the EXE,
the proxy (the image holding `Filter`), or by mapped file name (`K32GetMappedFileNameA`, no loader lock)
`shell_composite.dll` or `d3d11.dll`. The first 24 kept values are written in slot order; then the `ebp` chain:
`[ebp]` the caller's `ebp`, `[ebp+4]` the return address, while `ebp` stays 4-aligned inside `[esp, region end - 8]`,
up to 16 frames; it stops when the return slot holds no code, or the next `ebp` is not above the last. Nothing else of
the stack is written: no other value, no `esp`/`ebp` value, no code bytes. x64 builds (`_WIN64`) read `rsp`/`rbp` and
8-byte slots (compiled clean in the test; no x64 product uses it today). The record buffer grew from 2,048 to 6,144
bytes (a full record is about 4 KB; the live one was 2,010 bytes).

**The new lines** (between `flags:` and `written by:`; every line still starts with a known key):
```
stack: 256 4-byte slots read upward from the faulting thread's esp; 13 hold code addresses of the EXE, the proxy, shell_composite.dll or d3d11.dll; 12 hold code addresses of other modules (not listed); no other value is written
return: at esp+0x<slot>: CivilizationV_DX11.exe+0x<rva> (VA 0x<va>)
return: at esp+0x<slot>: CvGameCore_Expansion2.dll+0x<rva>
frame: 3 at esp+0x<slot>: shell_composite.dll+0x<rva>
frame: 1 at esp+0x<slot>: a code address of another module (not listed)
frame: the ebp chain ends after 3 frames: the next frame pointer is not above this one
written by: the proxy's chained unhandled-exception filter (tickets 0419, 5142); no code bytes and no memory content of the process: of its stack only addresses inside the code of the EXE, the proxy, shell_composite.dll and d3d11.dll, as module + offset (D83)
```
Other forms: `stack: N 4-byte slots ... (its readable memory ends there)` (N < 256), `... (a read failed there)`,
`, the first 24 listed` when more were found, `stack: the faulting thread's esp is not in readable memory: no scan and
no frame chain`, `stack: no context record: no scan and no frame chain`; chain ends `the frame pointer is not inside
the stack` (0 frames: `ebp` not in the stack, as in FPO code), `its return slot holds no code address`, `the frame limit
(16)`, `a slot of the chain could not be read`. `return:` lines are every code value in the window, so a stale return
address of a frame that already returned appears too; the `frame:` lines are the ones a frame pointer vouches for.
Module names are file names only; the EXE's VA is at its file's ImageBase (0x400000), the knowledge base's form.

**How to read a player's record (the next #27-type crash).** Keep it local (D202 for build 26577625). For each
`CivilizationV_DX11.exe` line take the VA, carry it to build 4390913 with `tools/exebuild/addr_match.py <26577625 EXE>
<4390913 EXE> vas.txt` (the two EXE files in that order: new to old; `match_code`, unique bytes = high) and name the
function from the 4390913 decompile; commit only the 4390913 VA or the function name (6.9's ruling). (`addr_match.py`'s
OLD is the build the VAs are of, 26577625 here, and NEW is 4390913.) Proxy and composite lines map to this repository's
build of the release the report names, by its PDB beside the DLL: `llvm-symbolizer --obj=<that build's
CvGameCore_Expansion2.dll or shell_composite.dll> --relative-address 0x<rva>` [L 2026-12-02: the live record's proxy
line gave `ProxyWheel::(anonymous namespace)::PeekThunk`, `proxy/src/proxy_wheel.cpp:136`: the main thread was in the
proxy's PeekMessage hook]. The lowest `return:` lines are the faulting function's own callees' leftovers
and its caller; for 6.1/6.6's fault (the executor 0x8BF5B0 on a worker) the caller chain up to the worker job 0x81D950
says which (stream, set) walker queued the draw.

**Tests [L offline, 2026-12-02, workstation, clone of main 3e3553b6d + this branch].**
- Failing first: the new stand-in against main's `proxy_crash_filter.{h,cpp}` does not compile (FormatRecord takes no
  context: 11 errors; `server/evidence/5142/failing_first.py`).
- `python -I -X utf8 proxy/tests/test_crash_filter.py --scratch <dir>`: **195/195** (17:0x, with ASan and the case `external`; 185/185 at 16:15 before it; unit 71/71 under
  clang-cl -m32 and again under MSVC `/fsanitize=address`, canary caught). The unit's StackUnit: a fake stack (two
  committed pages, then a reserved one) and a fake CONTEXT with code of the stand-in, of `d3d11.dll` (listed by name),
  of kernel32 (code, not listed), a heap pointer, the stand-in's data, the number 0x8B3F8D48: exactly the six listed
  code values in slot order, nothing else written; 30 code values: the first 24; the scan stopping at the readable end
  (4 slots); the ebp chain (two frames, the end where the next frame pointer is not above), a frame whose return slot
  holds no code, a 20-frame chain cut at 16; a bad esp as 0x10, a reserved page, a no-access page, 0xFFFFFFF0: one
  line, no scan; a cut at cap - 1 inside the return lines. Fault cases: every recorded case has the stack line and the
  chain's end; the stand-in's code is listed in 11 of them; `planted` (a local array with three code addresses, a heap
  pointer, a data address and a number at a real fault) lists the three 12 and 8 bytes apart and writes none of the
  others. The x64 compile (clang-cl -m64 /c, /W3): no warning.
- TRAP [L]: a `volatile ULONG_PTR a[6]` local array was split by clang /O2 into scalar slots (the three planted values
  appeared 4 bytes apart, in another order); an array whose address escapes (`Escape(a)`) stays one array.
- `external` (16:3x, 32/32 with `planted`): `proxy/tests/provoke_fault.py` on the stand-in waiting in `Sleep`
  three calls deep: the main thread suspended, its WOW64 `eip` set to 0x10, resumed: the thread leaves the kernel wait
  into 0x10 (`access: execution at 0x00000010`) and the record lists the stand-in's frames from the untouched stack.
- `proxy/build_proxy.py --src <copy at d351d20b3> --out C:/c5-64bit-work/5142/proxy`: OK in 60 s, purity cached
  (`e757d0da...`, 1,844,736 B). A debug pair of the same lock for the end-to-end suites (runbook 1.1, 0896: no LTO place;
  `C5_RELEASE=Release-5.5 build_all.py --config debug --offline` 27 min and `build_server.py --config debug` 35 min under a
  loaded machine, F:/c5-64bit-work/5142): `test_proxy_session.py --build <it>` **206/206** (17:42-17:46; the case
  `exe-crash`: the loader's ud2 record now carries `stack:` with 21 code addresses, all of `loader.exe` (21 found, 24 the limit), and
  the server's D119 report holds the whole record); `test_proxy_rt.py --build <it>` **245/245** (17:46-17:50).

**Live smoke [L, 2026-12-02 16:35-16:53, c5h-55-c (VP 5.5 mods form, EXE 26577625), MC-B GO #27836].** 0.1b6h1 laid by
its installer; the installed proxy (`70a90b22...`) and `shell_composite.sha256` kept by SHA-256, this branch's release
proxy laid and the manifest rewritten (check OK); a copy of `HI-0766-BASIC55-T0` loaded (16:41:37 launch, 16:44:00 in
game); saves settled 30 s; 16:49:25.403 `provoke_fault.py` on the EXE's oldest thread (the main thread = the proxy's
boot thread, 86 threads). 16:49:25.845 the record: `exception 0xC0000005 EXCEPTION_ACCESS_VIOLATION at an address in
no module (0x00000010), thread ... (the proxy's boot thread)`, `access: execution at 0x00000010`, `stack: 256 4-byte
slots ...; 13 hold code addresses of the EXE, the proxy, shell_composite.dll or d3d11.dll; 12 ... other modules`, 13
`return:` lines (EXE 10, `shell_composite.dll` 2, `CvGameCore_Expansion2.dll` 1), the ebp chain 3 frames (2 in other
modules, then the composite's), 28 lines, 2,010 bytes. The process ended 0xC0000005; the dialog watcher saw no box and
took the signature from the record. The server wrote its D119 exe-crash report (`stage: exe-crash`) with a copy of the
whole record. Restored: proxy and manifest back by hash, the save copy removed by hash, ModdedSaves (87 files) and
Saves identical before and after, the installer removed, `provision.py verify --quick` ok, the front end restored,
`leftovers` clean. The record's values stay in the local work folder (never committed, D202).
- Side finding [L, not this ticket's fault]: the server's start of `vp64helper.exe popup` failed with CreateProcessW
  error 1114 (ERROR_DLL_INIT_FAILED) on this hidden harness instance (server.log `exe-crash: helper: ... could not be
  started`), so no popup showed; why is not established (the hidden desktop or the job the harness runs the game in
  are candidates [I]).
- TRAP [L]: editing a bash script while it runs (here the wrapper `d.sh`) makes bash read on at the old byte offset:
  the wrapper ran its last line a second time (the driver's `provoke` then refused: "the game does not run"). Never
  edit a running script.

**Not verified.** A crash on an EXE worker thread (the #27 case): the live fault was on the main thread. A fault inside
`d3d11.dll` (no line from it in the live record: the main thread was not in a draw call). The x64 form at run time
(compiled only).
