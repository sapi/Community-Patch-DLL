# Other programs' input lags while VP64 runs (ticket 5229, from 2026-12-05)

The owner, 2026-12-04 23:2x EST [reworded for privacy]: while VP64 runs, the windows of other programs answer mouse and keyboard
choppily; closing the game ends it at once. No concrete case; no stock comparison yet. This file is what ticket 5229
found. Confidence: `[C]` the code at main 94607b1be (2026-12-04) by reading or grep, `[L]` a log or a live run (named),
`[I]` inferred, with what would confirm it.

**Current state (2026-12-06 13:2x EST, section 8): the raw-input census on the workstation (12:39-12:54, the owner's
yes) found input on time (0 of 29,518 events late by 100 ms) and the desktop compositor slow (`dwm.exe` about 1.2
cores a second at about 20 compositions, gaps up to 474 ms), worse when the whole machine is busy, the owner's own
game the largest load in the worst seconds; VP64's and the project's jobs' load is ruled out as the cause
(correlation 0.00) `[L]`, the compositor reading is `[I]`. The game stop is lifted; 5229 stays open owner-side at p3.**
Earlier state (03:1x, section 7.5): reopened; the lag stayed after builds were lowered to
below-normal priority; the raw-input census is calibrated on oldpc (it sees a low-level hook's delay one to one) and
waits for the owner's OK; no VP64 process ran in either episode. Earlier state (01:4x, section 7): the p10 episode of 2026-12-05 23:3x had no VP64 hook (the only game
was a guarded test game whose low-level hooks were all refused), and the owner's lag went on with no game running; F:
was saturated (writes 0.3-1 s) by the project's own jobs, and a background thread's 20-90 ms waits lined up with build
bursts that filled all 32 threads. Leading candidate: the workstation's own build and test load, not VP64 (section
7.4); the owner's programs' own delays are not measured.**
Earlier state (2026-12-05 02:36 EST): not reproduced on oldpc. Ten interleaved jobs (section 5): the game delays a
foreground program's key and mouse input by 0.1-0.17 ms, 0.1b7 the same as stock within 0.02 ms, no input coalesced,
no DWM frame late; with another program in front the game keeps about 3.2 of 8 threads busy in both stock and 0.1b7.
The workstation (the owner's machine) was not measured; what would settle it: section 6.
Earlier state (00:39): offline phase; the MC accepted the plan (#30796). Nothing live has been run (the owner plays on the
workstation; any live arm waits for MC-B's GO). No cause is named yet.** What is ruled out and what is open: section 3;
the measurement plan: section 4.

## 1. The owner's session, read from its logs `[L]`

Read 2026-12-05 00:05-00:20 EST, read only, under D380 (the VP64 log folder of the owner's own play, `Logs/VP64`,
run folders included; nothing copied into git, facts only): run folder of 2026-12-04 22:41:05-23:03:53 EST (the
proxy's boot to its orderly detach at 1,368 s), the last session before the report. Build: repository e626876d1,
DLL pin 35ed84e90, release (0.1b7's payload as installed). Machine: the workstation (RTX 4080, 16 GB; the window
2554 x 1411). Options: ServerRenderer, ServerUnits, ServerArc, ServerPath, ServerFarmFields, ServerCities,
ServerLandmarks, ServerCombat, ServerMinimap all 1; AiSkipVisualDrain, AiDrainUnordered, GameEventsOneCrossing,
HiddenEmbarks 1; `[Performance] MaxFrameRate = 0` (no frame cap, the default); `[Proxy] KeyboardHookThread = 1`
(default); `[Performance] RenderFrameJobs = -1` (the server chose 2 workers).

Script: `python -I -X utf8 perf/evidence/5229/owner_session_focus.py <run folder>` (prints counts and medians only).
It splits the server's per-second render lines (`terrain 1s: drawn=` = frames drawn in that second, `host 1s:
rt_cpu_ms=` = the render thread's CPU time in that second, `pass 1s: busy_mean=`) by the focus state that the
proxy's `kbhook:` lines give (`request now on` = the game's window was activated; logged at most once per 10 s, so
every second within 10 s of a change line is dropped).

| Focus (seconds in game with a drawn frame) | n | Frames a second, median (min-max) | Render thread CPU, ms a second, median (max) | Pass busy mean, ms |
|---|---|---|---|---|
| the game in front | 400 | 66 (3-166) | 844 (1,031) | 6.04 |
| another program in front | 382 | 63 (4-91) | 781 (1,000) | 6.44 |

- **With another program in front the game goes on drawing at full rate**: 63 frames a second against 66, and the
  server's render thread keeps about 0.8 of a core busy (`rt_cpu_ms` median 781 ms a second). It is real work, not a
  spin: about 140 render-loop passes a second with a busy mean of 6.4 ms (two passes a frame), with `pass long` lines of
  20-33 ms in `prepare` about twice a second. The longest unfocused stretch was about 22:50:55-22:55:33 (proxy
  590-868 s), so the owner did work in other programs for minutes with the game drawing behind them.
- **The patch's keyboard hook was off whenever another program was in front**: 26 `kbhook:` change lines, every
  "another program in front" state reads `request now off; helper hook not installed` (ticket 0720's helper installs
  the low-level keyboard hook only while the game's window is active). The largest hook lag the helper saw while
  installed was 15-16 ms (3 lines at 1,150-1,352 s), 0 ms before. Hooks the EXE leaked before the proxy's boot are not
  visible in any log (section 3, H2).
- **The EXE side** (the composite's own log of the same process, `shell_composite.log` in `Logs`; read 2026-12-05
  00:3x EST on the MC's word #30796 that D380 covers the composite's logs too; the same script with the log as its
  second argument; `pacing 1s: presents= ft_max=`, `lockstep 1s: waits= wait_mean_us= wait_p99_us= wait_max_us=`):

  | Focus | EXE Presents a second, median (min-max) | Longest frame of the second, median (max) | Lockstep waits a second, median | Wait mean, median | Wait p99, median | Longest wait |
  |---|---|---|---|---|---|---|
  | the game in front | 72 (3-166) | 51.3 ms (3,756 ms) | 66 | 5.4 ms | 19.0 ms | 129 ms |
  | another program in front | 63 (4-88) | 41.3 ms (804 ms) | 63 | 5.6 ms | 17.2 ms | 83 ms |

  So in the background the EXE's main thread still presents about 63 times a second and waits for the server's frame
  in every one of them, about 5.6 ms on average (D242's exact lockstep), about 350 ms of every second.
- **How that wait waits** `[C]` (`shell_composite.cpp` `LkExactWait`, 3660-3740): on the server's frame event or a
  **high-resolution waitable timer re-armed every 0.25 ms**, and the condition polls the ring (`poll`, a `GetData` on
  the EXE's immediate context) at most every 0.25 ms. At 63 waits of 5.6 ms a second that is about 1,400 wake-ups a
  second of the EXE's main thread on a 4 kHz timer `[I: computed from the medians, not counted]`, in front or not. A
  high-resolution timer due every 0.25 ms makes the kernel program the platform timer that often while it is armed
  `[I]`; whether that costs other programs anything is a live question (section 4: the probe reads the timer
  resolution and the interrupt rate).
- Not in either log: the EXE main thread's CPU, the GPU's busy time, DWM's frame times, and anything of stock in the
  same situation.

## 2. What the product does that could reach other programs `[C]`

Searched at main 94607b1be in `proxy/src`, `server/src`, `shell/composite`, `ipc` (2026-12-05).

| Mechanism | What the product does | Reach outside the game |
|---|---|---|
| Global input hooks | Only `WH_KEYBOARD_LL`, the EXE's own, moved by 0720 to the proxy's helper thread (a thread that does nothing but `GetMessageW`), installed only while the game's window is active (`proxy_kbhook.cpp`). No `WH_MOUSE_LL` anywhere in the product; the EXE has no raw input and no DirectInput (`architect-2026-11-16-human-input-test-harness-epic.md` 87, `nofocus-README.md` 65). The server's `WH_CBT` hook is a thread hook of its own thread (`srv_guard.cpp` 284). No `AttachThreadInput`, no `SetWinEventHook` in product code | keyboard only, only while the game is in front (section 1) |
| Message pump | The proxy replaces the EXE's `PeekMessageW` import slot (`proxy_wheel.cpp`, FixSmoothWheel: wheel messages merged or turned into WM_NULL). Window title keeper: `EnumWindows` over the game's own windows (`proxy_pack.cpp`) | none outside the process `[I]` |
| Thread priorities | Server: render thread `ABOVE_NORMAL` (`srv_render_host.cpp` 2835); the frame-job workers take the starter's priority (`srv_frame_jobs.cpp` 424, so `ABOVE_NORMAL`; 2 on the owner's machine); the busy watch `HIGHEST` but asleep except a microsecond sample every 100 ms (`srv_frame_jobs.cpp` 610); the prefetcher `LOWEST`; composite workers `BELOW_NORMAL` (`cut_tap.cpp`, `ice_tap.cpp`). No process priority class, no MMCSS, no GPU thread or scheduling priority anywhere | about 1 core at ABOVE_NORMAL, 24 h a day while the game runs, in front or not |
| Power and timers | server.exe opts out of power throttling (execution speed and timer resolution, `srv_power.h`, bug 0118) for the process and the render thread: so it is never put under EcoQoS or onto efficiency cores for being in the background. `timeBeginPeriod(1)` only in `shell/server/shell_server.cpp` (a test server, not shipped); the product's waits use high-resolution waitable timers (`srv_render_host.cpp` 2452, `shell_composite.cpp` 1996/4029/5916, `proxy_shell.cpp` 984, `proxy_farm_guard.cpp` 163) | on a hybrid CPU the server's threads keep their P-cores in the background `[I]`; timer resolution is per process on Windows 11 `[I]` |
| Spins | Bounded: the IPC's reply spin 100 us and idle spin 50 us (`ipc/include/vpipc/vpipc.h` 45-46); the composite's lockstep wait spins only over the last 0.5 ms before its deadline (`shell_composite.cpp` 1921-1938); seqlock reads spin while a writer is mid-copy | the render thread's 0.8 core is work, not spin (section 1) |
| GPU and presentation | The game's swap chain is created unchanged (`Do_CreateSc`/`Do_CreateScHwnd` pass the description through, `shell_composite.cpp` 6048-6072); a second D3D11 device in server.exe draws the world and hands it over through a shared ring with a GPU sync each frame (`gpu sync 1` in render.log). Frame cap: `[Performance] MaxFrameRate` (ticket 0959), 0 by default, and the composite does not look at the focus | two processes on the GPU every frame, in front or not |

## 3. Suspects: ruled out, open `[status as of 2026-12-05 00:30 EST]`

- **H2, a global hook of ours (the ticket's (a))**: the patch's own hook is ruled out for the time another program is in
  front `[L]` (section 1; the helper hook is not installed then). The mouse part of the report cannot come from a hook:
  nothing of ours or of the EXE hooks the mouse `[C]`. Open: hooks the EXE leaked before the proxy's boot stay on the
  EXE's main thread for the process's life, in stock too (`keyboard-hook-and-hangs.md` section 3); 0720's oldpc arm saw
  them swallow Alt+Enter but not delay keys `[L]`. The live check lists every `WH_KEYBOARD_LL`/`WH_MOUSE_LL` owner
  while the game runs (section 4, step 2).
- **H1, the game's load does not drop in the background (the ticket's (b) and (e))**: corrected 2026-12-05 02:36 by the
  oldpc series (section 5): the load is real (about 3.2 of 8 threads in stock and in 0.1b7 alike) but it delays a
  foreground program's input by under 0.2 ms there, so on oldpc it is not the cause `[L]`; on the workstation open.
  (This line said "open, the leading suspect `[I]`" until then; the reasoning that follows is kept.)
  The patch keeps drawing about 63 frames a second unfocused with about 0.8 core on the server's render thread at
  ABOVE_NORMAL, plus the EXE's main thread, plus the GPU work of two devices with a cross-process sync each frame. Stock
  also draws behind other windows (32 frames a second parked off-screen, the monitor's rate on screen:
  `sources/shell-gates/nofocus-README.md` item 8), so the question is the difference: CPU on the P-cores, GPU queue
  time in front of DWM's composition, and DWM's frame pacing, stock against the patch, focused against not.
- **H3, timer resolution (the ticket's (c))**: the shipped server does not call `timeBeginPeriod` `[C]`; it opts out of
  timer-resolution throttling, which matters only for its own waits. Unlikely to slow other programs `[I]`; the live
  check reads the system timer resolution (`NtQueryTimerResolution`) with and without the game.
- **H4, spins (the ticket's (d))**: bounded and short `[C]`; the render thread's CPU is work `[L]`. Unlikely `[I]`.
  The ring's slot polls use `GetData(..., D3D11_ASYNC_GETDATA_DONOTFLUSH)` (`shell/frame/ring_source.cpp` 501) `[C]`,
  so the 0.25 ms polling does not flush the EXE's command buffer each time (no storm of small GPU submissions).
  Related and open: the EXE main thread's lockstep wait wakes on a 0.25 ms high-resolution timer for about a third of
  every second, in the background too (section 1) `[C]` for the code, `[I]` for any effect on other programs. Stock has
  no such wait.
- **H5, the EXE's own behaviour, stock too**: open. Nobody has run stock VP behind another program on the workstation
  with an input probe; the owner's "closing the game fixes it" does not separate stock from the patch.

## 4. The measurement plan (not run; needs MC-B's GO and a START-REQUEST for game copies)

1. **Probe** (built 2026-12-05, `perf/evidence/5229/inputprobe.py`, Python standard library, no game files; command in
   the runbook, "Input delay of another program while the game runs"): a plain 640 x 480 window that takes the
   foreground and stamps every `WM_MOUSEMOVE`, `WM_KEYDOWN`/`WM_KEYUP` and `WM_PAINT` with `QueryPerformanceCounter`
   (one clock for every process); a second process sends absolute mouse moves through 64 positions of its client area
   at 125 Hz and F13 every 100 ms with `SendInput`, stamping each just before the call. Keys are matched one to one,
   each mouse arrival to the newest move sent to its position, so moves that never arrive as their own message
   (coalesced) are counted. A `DwmFlush` thread records each composition's end (interval against the refresh period from
   `DwmGetCompositionTimingInfo`; on the workstation 6.06 ms, 165 Hz `[L]` 2026-12-05). Once a second: the system timer
   resolution (`NtQueryTimerResolution`) and the CPU time of the watched processes and their busiest thread. Checked
   offline only: `run --dry-run` on synthetic rows (OK) and the sampler against a running process; no window or input
   has been made yet. On the workstation `SendInput` reaches the owner's desktop, so the workstation arms run only while
   the owner is away and with MC-B's GO; oldpc may inject freely (COMMON 24).
2. **Hook census**: listing other processes' global hooks needs the kernel's hook list (a kernel debugger, so
   administrator rights: not without asking, AGENTS.md section 4). Instead the probe measures what a hook would do:
   a low-level hook on a thread that does not answer delays every key and mouse event of the session, so the probe's
   key and mouse delays against the no-game arm show any such hook `[I: method]`; the proxy's own hook state is in its
   kbhook lines.
3. **Arms** (n >= 6 each, interleaved, PERFORMANCE.md statistics): no game; stock (the 32-bit DLL, ServerRenderer 0,
   the unpatched route); 0.1b7 product route; 0.1b7 with `MaxFrameRate = 30`; 0.1b7 with `RenderFrameJobs = 0`.
   States: main menu, a map at rest, an AI turn, a camera pan (driven by the harness, not by the probe's input). The
   game is a visible window behind the probe (D164: windowed against windowed), not minimised; one series also with
   the game minimised.
4. **Machines**: oldpc first (quiet, injection allowed, its own GPU), then the workstation in a window MC-B schedules
   while the owner is away, since the owner saw it there.
5. **Result**: per arm the probe's input-to-handling delay (median, p95, p99), its paint interval and DWM's dropped
   frames, CPU per thread of the game's processes, and the hook census. A cause is named only when an arm that removes
   it brings the probe back to the no-game arm's numbers.

## 5. Live runs on oldpc (MC-B's GO #30821, 2026-12-05)

The job: `perf/evidence/5229/job_5229.py`, one arm per quiet headed testbed job on oldpc, submitted by
`series_5229.sh` (one at a time), the 0.1b7 payload laid by `mkship_5229.sh` from take 5083r's layout
`x64-35ed84e9-pe626876-pgo` (server.exe 65035121..., proxy 94e52d70..., composite f4871cd3...: the owner's build), the
instance tb1-55 (oldpc's VP 5.5 copy), the save copy of `VP55-HUGE_0350-B`, config.ini LoggingEnabled 0, WaitForVSync 0,
no harness frame cap (`--timing`), the owner's options of 2026-12-04 in the product arms. Analysis:
`python -I perf/evidence/5229/an_5229.py <fetch root>`. The main menu state is not measured (the job loads the save
straight away).

- **Smoke, no game** `[L]` (job 20261205-005529-8d86, 00:56-00:58 EST, one 20 s window per state): key delay median
  0.29-0.30 ms (p99 0.56-0.60 ms), mouse delay median 0.25-0.28 ms (p99 0.53-0.64 ms), no mouse move coalesced, paint
  after input 0.08 ms, no DWM composition interval over 1.5 refresh periods. So the probe itself adds well under 1 ms on
  oldpc, and SendInput there reaches its window.
- **The series** `[L]` (2026-12-05 01:10-02:34 EST, ten quiet headed jobs, one at a time, ABBA order nogame, stock, b7,
  b7cap30, b7fj0, b7fj0, b7cap30, b7, stock, nogame: 34e3, 1ece, 5d64, cbf3, 22e2, 009c, bb92, 7996, 19af, 6d82; every
  job rc 0, quiet `alone`; three 20 s windows a state a job, so n = 6 windows per arm and state; an AI window counts
  only with at least 5 s inside the AI phase, every one had 18-23 s; the AI phase of this save lasts about 25-30 s).
  Machine: oldpc (i7-6700K 4 cores / 8 threads, RTX 2080, 60 Hz). Full table: `perf/evidence/5229/results/an_5229.txt`
  (mean +- sd over windows; differences with a bootstrap 95 % interval). The map at rest, in ms (pan and AI turn give the
  same picture within 0.02 ms):

  | Arm | Key delay median | Key p99 | Mouse delay median | Mouse p99 | Moves coalesced | DWM intervals > 1.5 refresh | EXE CPU | server CPU |
  |---|---|---|---|---|---|---|---|---|
  | no game | 0.285 | 0.50 | 0.257 | 0.51 | 0 | 0 | - | - |
  | stock (32-bit DLL, uncapped) | 0.383 | 0.66 | 0.409 | 0.73 | 0 | 0 | 3,238 ms/s | - |
  | 0.1b7 (owner's options) | 0.387 | 0.62 | 0.427 | 0.76 | 0 | 0 | 1,674 ms/s | 1,556 ms/s |
  | 0.1b7, MaxFrameRate = 30 | 0.321 | 0.56 | 0.342 | 0.66 | 0 | 0 | 447 ms/s | 425 ms/s |
  | 0.1b7, RenderFrameJobs = 0 | 0.373 | 0.63 | 0.413 | 0.74 | 0 | 0 | 1,433 ms/s | 1,283 ms/s |

  - **On oldpc the game delays another program's input by about 0.1-0.17 ms (median) and 0.13-0.25 ms (p99), stock
    and 0.1b7 alike**: 0.1b7 against stock +0.004 ms key (interval -0.004..+0.015) and +0.018 ms mouse (+0.011..+0.026)
    at rest; nothing is coalesced or dropped, and DWM did not compose a single frame late in any arm. Nothing a person
    could feel; the owner's report is **not reproduced on oldpc**.
  - **The background load is the same size with the patch as in stock** (about 3.2 cores of 8 threads, split between
    the EXE and server.exe with the patch); the frame cap at 30 cuts it to 0.9 cores and takes 0.06-0.07 ms off the
    probe's delay; RenderFrameJobs = 0 cuts 0.5 cores and changes the delay by at most 0.01 ms.
  - So on this machine neither the CPU load, the patch's thread priorities, its lockstep timer nor its GPU hand-over
    reaches another program's input path measurably. What oldpc does not have that the owner's workstation has: a
    165 Hz monitor (6.06 ms refresh) on an RTX 4080 with the game at 2554 x 1411, a hybrid CPU (8 P-cores, 16 E-cores),
    the project's own test load (hidden test games, builds) running beside the owner's game, and the owner's own
    programs, which draw through the GPU (the probe draws with GDI, so a GPU-bound desktop program could see a GPU
    queue the probe does not) `[I]`.

## 6. What is still open and what would settle it (2026-12-05)

1. **The workstation itself**: the same series on the workstation (MC-B's grant #30821 excluded it: SendInput there
   reaches the owner's desktop; the owner's yes through the MC is needed), with the same arms, plus the test load
   stopped for one pair to tell the project's own load from the game's.
2. **A GPU-drawing probe**: the probe repaints with GDI; a second mode presenting a small D3D11 swap chain per input
   would show a GPU queue in front of DWM that GDI does not.
3. **The owner's own facts** (one question, cheap): which programs lag (a browser, Discord, the editor), on which
   monitor, with the game windowed or full-screen, and whether stock VP (the patch off) did the same.

Fixes thought of, none built (the MC decides; anything that changes stock behaviour or costs frame rate goes to the
MC first, D255): a background frame cap (the compositor's `FrameCapWait` with a lower cap while the game's window is
not the foreground window, a new `[Performance]` key), the server's render thread and frame-job workers at NORMAL
priority while the game is not in front, and a GPU scheduling priority below normal for server.exe in the background.

## 7. The p10 report of 2026-12-05 and the hook question (ticket 5229 v2, from 2026-12-06)

The owner, 2026-12-05 23:3x EST [reworded for privacy]: the keyboard is unusable in Claude Code and Discord (large lag,
lost keys) and the mouse is choppy while VP64 runs; other games run fine. The only VP64 process on the workstation then
was an agent's hidden test game (instance c5h-55-a, EXE pid 60120, launched 23:14:58, stopped by the harness 23:40:55),
not the owner's. The MC's lead hypothesis: a `WH_KEYBOARD_LL` hook left on the EXE's main thread, which waits in
lockstep (D242). The MC stopped every game launch on the workstation until 5229 names the cause (#31965).

### 7.1 The test game of 23:3x held no low-level hook `[L]` (its logs) + `[C]`

Read 2026-12-06 00:0x EST from the instance's own logs (a test copy, not the owner's):

- **The focus guard refused both of the EXE's start-up installs**: its log for pid 60120 (`%TEMP%/civbg_guard_60120_
  <stamp>.log`) has `refused SetWindowsHookExA(WH_KEYBOARD_LL): global low-level hook while in the background` at
  23:15:26.996 and 23:15:27.165 (installs 1 and 3 of `keyboard-hook-and-hangs.md` section 3), and no install that went
  through.
- **Every caller in the process meets that refusal**: the guard patches the process's own user32 exports inline
  (`tools/harness/native/src/focus_guard.cpp`, `hookAt`, a 5-byte jump at the export; `SetWindowsHookExA/W:ok` in its
  install line), so the proxy's helper thread, which calls the real `SetWindowsHookExA`, is refused too while the game is
  not the foreground window (`d_SetWindowsHookExA`: `WH_KEYBOARD_LL` or `WH_MOUSE_LL` and `!weAreForeground()`).
- **The proxy's kbhook line is the guarded case**: `at boot the EXE's hook 0x0C1BB00C not removed (UnhookWindowsHookEx
  error 1404: already gone); the game was not in front` (0x0C1BB00C is the guard's fake handle, as in 0720's live
  check); the window was cloaked and parked off-screen (harness `park`: rect -4680,0 to -2120,1440, `cloaked: true`)
  and never activated, so the helper never asked for its hook.
- So 60120 held **no** low-level keyboard or mouse hook. The lead hypothesis cannot explain the 23:3x episode. It can
  still bear on the owner's own game (unguarded): hooks the EXE leaks at its start stay on the main thread for the life
  of the process (`keyboard-hook-and-hangs.md` sections 3-4; 0720's oldpc arm saw such leaked hooks swallow Alt+Enter
  but not delay keys).
- What 60120 did: a saved Huge game (`C5H-5252-HUGE_0350`) loaded and left at rest from about 23:19:30 to 23:40:29
  (no harness action in between), drawn at 30 frames a second (the guard's frame cap, `frame cap (issue 0157):
  installed, 30 fps`); beside it the harness's dialog watcher (one poll each 15 s) and audio-mute watcher.

### 7.2 A hook census without administrator rights `[L]` (2026-12-06, the workstation)

user32's shared handle table (`gSharedInfo`, mapped read-only into every GUI process) lists every window hook of the
session. On Windows 11 build 26100 its entries are 32 bytes; byte +16 is the object type (5 = hook, 4 = window) and the
DWORD at +8 is the owner thread id (checked against two windows whose owner `GetWindowThreadProcessId` gives; the
kernel pointers once at +0 are no longer filled). The hook's kind (`WH_KEYBOARD_LL`, `WH_CBT`, ...) is not in the table:
a hook that appears with a game and goes with it is the game's. This replaces the kernel-debugger census of section 4
step 2. At 00:1x with no game running: 3 hooks, two owned by a csrss thread and one by a `steamwebhelper.exe` thread.

Tool: `perf/evidence/5229/census.py` (read-only: no visible window, no input, no foreground change; runbook "Input
delay of another program while the game runs"): once a second the hook census, the machine's busy share, the eight
busiest processes, the threads of watched images with their priorities, the foreground process's image name, DWM's
composition intervals (a DwmFlush thread; on build 26100 `DWM_TIMING_INFO`'s frame counters advance by one per call,
not per composition, so they are not used), the timer resolution, and how late a NORMAL-priority thread of its own
wakes from a 1 ms timer. `--rawinput` adds a message-only raw-input sink (`RIDEV_INPUTSINK`) that counts keyboard and
mouse events and how late each `WM_INPUT` is handled (timing only, no key codes); it observes the owner's own input, so
it runs only with MC-B's GO. Since 00:5x it also logs, per physical disk, the average write and read latency, the queue
and the busy share, the cache manager's dirty pages against their threshold, the modified page list, and every 10 s the
free space of C:, D: and F: (performance counters through PDH, no administrator rights).

### 7.3 The workstation without any game, 2026-12-06 00:20-00:57 `[L]`

- **Baseline, 00:19:59-00:29:59** (census, no game process anywhere, 600 one-second rows; the owner at work: another
  program in front 80 % of the time): 3 hooks throughout (2 csrss, 1 steamwebhelper), never a change; the machine busy
  median 41 % (p10 31 %, p90 58 %, one second at 100 %) on 8 P-cores and 16 E-cores; DWM at 165 Hz composing about 46
  times a second; the census's NORMAL-priority thread woke from its 1 ms timer late by p99 0.97 ms in the median second,
  p99 above 1.1 ms in 10 % of seconds, and by up to 31 ms a few times a minute. So, without any game, a plain background
  thread already meets waits of 20-31 ms several times a minute on this machine, from the project's own load (builds,
  tests, agents, the tracker server) and the owner's programs.
- **The owner, 00:4x (MC #32059): the workstation is still laggy with no game running.** So no VP64 process is
  needed for the lag; the earlier "closing the game fixed it" (2026-12-04) is not reproduced by this episode `[L, the
  owner's word through the MC]`.
- **F: (an external SSD, 96 % full) was saturated** (00:51:24-00:51:35, PDH): 100 % busy, average write latency
  800-980 ms and read latency 790-980 ms, queue 7-27; at 00:56:58-00:57:16 write latency 200-890 ms, queue 2-24. C: at
  the same time: 0.05 ms write, 0.13-0.2 ms read, about 1 % busy; D: idle. Free space: C: 56 GB, F: 79 GB, D: 1,963 GB.
  The MC measured the same independently (#32059: under 0.5 MB/s at 0.5-0.9 s a transfer, "a nearly full QLC drive
  under random writes").
- **Windows' system-wide write throttle was not engaged** `[L]`: the cache manager's dirty pages stayed at 1,700-5,200
  against a threshold of 250,563, and the modified page list at 280-570 MB. So F:'s stall reaches a process only through
  its own access to F: `[I: the cache manager throttles writers once dirty pages near the threshold; below it a slow
  disk delays only the requests sent to it]`. (Corrected the same hour: impl-5229's first note to MC-B, #32094, said a
  stalled disk throttles every process's writes; the counters show the throttle was not reached.)
- **Who had files open on F: at 00:55** `[L]` (a read-only listing of every handle of the session:
  `NtQuerySystemInformation` class 64, `DuplicateHandle` from processes of the same user, `GetFileType` == disk, then
  `GetFinalPathNameByHandleW`; no administrator rights; `perf/evidence/5229/fhandles.py F`): one full build (15 clang-cl, ninja, cmake on a work folder's
  build trees), five `du` processes sizing folders on the stalled disk, `rm`, `find`, a `git archive | tar` left
  running by a stopped job, 12 `tail`, `git`, and explorer (22 handles). **Neither Discord nor claude.exe held a file on
  F:.**
- **CPU at the same time** (00:56:58-00:57:16): busy 24-44 % most seconds and 89-96 % when that build's compiles
  started; the census's NORMAL-priority thread still woke within 1-6 ms in those seconds. Plain CPU starvation of a
  background thread looked mild at that moment `[L]`; whether the owner's programs (several processes each, the one that
  draws not the one in front) fare worse is not measured.

- **30 minutes with the disk counters, 01:10:5x-01:40:5x** (census, no game; 1,786 rows; the owner had another game in
  front most of the time): 3 hooks throughout. F: 100 % busy in the median second with a median write latency of
  254-328 ms per ten minutes (worst 2.5 s), queue 5-8; its free space rose from 88 to 112 GB (the cleanup), C:'s fell
  from 52 to 41 GB (work moved to C:). The cache manager's dirty pages peaked at 159,340 of the 250,563 threshold
  (01:2x), so the global write throttle came within 36 % of engaging but did not engage. The machine was 90 % busy or
  more in 122 seconds (6.8 %).
- **The census thread's long waits line up with CPU saturation, not with F:** `[L]`: the 25 seconds in which its
  NORMAL-priority thread woke more than 20 ms late (worst 90 ms; 20-90 ms) had a median machine busy share of 93 %
  against 45 % in the 1,637 seconds with no wait over 5 ms; F:'s write latency (273 against 325 ms median) and the dirty
  pages (33 k against 26 k median) did not differ. In those seconds the busiest processes were parallel compiles
  (cl.exe, clang-cl.exe, lld-link) and test programs of the project's builds. So on this machine a build that fills all
  32 hardware threads delays a background program's thread by 20-90 ms. Discord and Claude Code each draw in a process
  that is not the foreground process (Chromium's renderer and GPU processes; a console program under its terminal), so
  they get no foreground or input boost and would see the same waits on every keystroke's work, while a game in front
  (one process, boosted) does not `[I: the mechanism is Windows' documented scheduling; the owner's programs' own
  delays are not measured]`.

### 7.5 Reopened 2026-12-06 02:5x: lag with builds at below-normal priority; hook threads and a calibration `[L]`

The owner, 02:2x (MC #32256): typing still lags after the MC set every build to below-normal priority; then CPU
39-47 %, disk queue 0 on C:, the top CPU users the owner's game (2 cores), the tracker server (1.4 cores, constant),
render tests and clang-cl. The MC's new lead `[I]`: the one non-system hook, owned by a `steamwebhelper.exe` thread.

- **Correction to sections 7.3's CPU lists** (2026-12-06 02:56): until commit 407e5cd16 the census read each process's
  CPU by opening it, which fails for processes of other accounts, so `dwm.exe`, `MsMpEng.exe` and service hosts never
  appeared in its "busiest" lists. Since then it reads every process and thread from one
  `NtQuerySystemInformation(SystemProcessInformation)` call and opens nothing. In a 1-minute smoke (02:55-02:56, no
  VP64 game; the owner's game in front) `dwm.exe` used 1.1-1.7 cores a second (base priority 13), MsMpEng about 1 core,
  WmiPrvSE about 0.7, a svchost about 1; whether DWM's share is unusual is not known (no earlier reading).
- **The hook threads** (same smoke, every 250 ms): the csrss hook thread waited in its message loop (`WrUserRequest`)
  in every sample; the **steamwebhelper hook thread waited in a plain wait (`UserRequest`, not its message loop) in
  every sample**, with 0-1 context switches and no CPU a second. A thread in that state cannot run a hook procedure
  until it pumps messages again.
- **Calibration on oldpc** (job 20261206-030005-65ce, 2026-12-06 03:00-03:05, Windows 10 22H2, no game, MC-B's grant
  #32273; `perf/evidence/5229/hookcal_5229.py`, results `perf/evidence/5229/results/hookcal-20261206-030005-65ce.jsonl`):
  per arm a test hook process, `inputprobe.py` (a foreground window, SendInput F13 every 100 ms for 12 s: the true
  delay by QPC) and `census.py --rawinput` beside it.

  | Arm | True key delay, median | Keys sent in 12 s | Raw-input sink: events late >= 32 / 100 / 300 ms |
  |---|---|---|---|
  | no hook (twice) | 0.33-0.34 ms | 120 | 0 / 0 / 0 of 240 |
  | `WH_KEYBOARD_LL`, procedure returns at once | 0.36 ms | 120 | 0 / 0 / 0 of 240 |
  | the same, procedure sleeps 50 ms | 61.6 ms | 78 | 156 / 0 / 0 of 156 (max 63 ms) |
  | the same, procedure sleeps 200 ms | 215 ms | 27 | 54 / 54 / 0 of 54 (max 219 ms) |
  | `WH_KEYBOARD_LL`, its thread then blocked in `WaitForSingleObject` | 308 ms (every key) | 19 | 38 / 38 / 27 of 38 (max 313 ms) |
  | `WH_GETMESSAGE` thread hook on its own blocked thread | 0.33 ms | 120 | 0 / 0 / 0 of 240 |

  - The sink sees a low-level hook's delay one to one: **the raw-input census is calibrated**. On the workstation it
    separates a slow system input path (late at the sink) from delay inside the owner's programs (on time at the sink).
  - A low-level keyboard hook whose thread does not pump delays **every** key by the timeout (308 ms here, the system
    default `LowLevelHooksTimeout`), and Windows did not drop it within 12 s and 38 events; `SendInput` itself blocks
    meanwhile. Raw input is delayed as much, so **games reading raw input would lag too**. The owner's games do not, so
    the steamwebhelper hook is unlikely to be a blocked low-level keyboard hook `[I]`; a thread hook on its own thread
    (the last row) delays nothing.
  - Keyboard hooks never delayed the mouse. Trap: `census.py`'s hook-table read is verified on Windows 11 26100 only;
    on Windows 10 it read 0 hooks (the entry layout differs).
- **Prepared, not run** (waits for the owner's OK, MC-B #32124/#32273): `python -I -X utf8 perf/evidence/5229/census.py
  --out C:/c5-64bit-work/5229/runs/raw-<stamp> --seconds 900 --rawinput --hookthreads --gpu --drives CD`.

### 7.4 State of the cause (2026-12-06 01:4x; 01:0x text kept below and corrected; superseded by section 8)

- **Correction 2026-12-06 13:2x** (section 8, the raw-input census): this subsection is no longer current. A hook or
  a slow input path is ruled out (input on time, 0 events late by 100 ms) `[L]`; the project's build and test load is
  ruled out as the cause (its CPU correlates 0.00 with the compositor's gaps) `[L]`; the open part is the desktop
  compositor (`dwm.exe`), which falls behind under the whole machine's load `[I]`. Replaced: "Leading candidate: the
  workstation's own build and test load" (01:4x) and "Open: a hook that delays input" (03:1x).
- **Update 2026-12-06 03:1x** (section 7.5): the lag stayed after builds were lowered, so the load bursts of 7.3 are
  not the whole story `[L, the owner's word]`. Open: a hook that delays input (the calibrated raw-input census decides
  it), delay inside the owner's programs (CPU, DWM at 1.1-1.7 cores, GPU), Steam (only the owner can test: exit it
  for 10 minutes). Still not VP64: no VP64 process ran in either episode.

- **Leading candidate** `[L for the CPU and the waits, I for the owner's programs]`: the workstation's own build and
  test load (parallel compiles saturating all 32 threads in bursts, about 7 % of seconds in the half hour measured),
  with F: saturated besides; not VP64's game. Fix candidates for the MC (not for this ticket to decide): run the
  project's builds and test suites on the workstation at below-normal priority or with a job cap of fewer threads than
  the machine has while the owner works, and keep heavy I/O off F:.
- Earlier text (01:0x):

- Ruled out for the episode of 2026-12-05 23:3x: a low-level hook of VP64 (section 7.1) `[L]`. Ruled out as a
  necessary condition: a running VP64 game (the lag stayed with none, section 7.3) `[L, the owner's word]`.
- Open, in order: (1) the workstation's own load, with F: saturated by the project's jobs and a build that bursts the CPU
  to 90-96 %; how it reaches Discord's and Claude Code's typing is not shown (neither holds a file on F:); (2) the
  owner's own game of 2026-12-04 (unguarded, its start-up hooks leaked, `keyboard-hook-and-hangs.md` sections 3-4), not
  re-measured.
- The next measurement that separates them: `census.py --rawinput` while the owner feels the lag (asked of MC-B
  #32107): events that reach a background raw-input sink late mean the system's input path is slow for everyone; events
  on time while Discord lags mean the delay is inside the programs.

## 8. The raw-input census of 2026-12-06 12:39-12:54 (the owner's yes, D-none; MC #33202)

Written 2026-12-06 13:2x EST by impl-5229r from MC-B's two readings (#33242, #33244) and the census output; nothing
was re-run. The per-minute table and the reader's totals below were re-read from the output on 2026-12-06 and agree
with MC-B's readings; the correlations were recomputed and agree (one rounds differently, noted).

**Run** `[L]`: the workstation, 2026-12-06 12:39:16-12:54:18 EST, 900 one-second rows, exit 0; started by MC-B on the
owner's yes relayed by the MC (#33202). `census.py` from branch task-5229-p10-census @3881bc10e (run from an unchanged
copy): `python -I -X utf8 perf/evidence/5229/census.py --out C:/c5-64bit-work/5229/runs/raw-20261206-123856
--seconds 900 --rawinput --hookthreads --gpu --drives CD`. Timing only: the raw-input sink reads each event's header
(keyboard or mouse, and its lateness), no key codes, no positions; logs on C: only; nothing sent to or changed in any
program. The workstation's other load was left as it was (a render test job, `sceneshot_test.exe`, and other test
jobs ran; no VP64 game ran). Output: `C:/c5-64bit-work/5229/runs/raw-20261206-123856/census.jsonl` (not in git); the
per-minute table: `census.py --summary <that folder>`.

### 8.1 Input arrives on time `[L]`

| | Events | Late >= 32 ms | Late >= 100 ms | Late >= 300 ms | Worst |
|---|---|---|---|---|---|
| Keyboard | 4,102 | 73 | 0 | 0 | 78 ms |
| Mouse | 25,416 | 533 | 0 | 0 | 79 ms |

- No second of the 900 had an event late by 100 ms or more. The 32 ms counts are the 16 ms steps of the
  `GetTickCount` time stamp the events carry, not delay `[I]`. During the owner's message typed about 12:40-12:44:
  1,108 keystrokes, worst 32 ms; 4,693 mouse events, worst 47 ms. In the owner's worst stretch (12:47:30-12:53) the
  worst event was 47 ms late.
- Hooks: 3 throughout (csrss and `steamwebhelper.exe` own the hook threads; both waited normally) `[L]`. With the
  calibration of section 7.5 (the sink sees a low-level hook's delay one to one), **a hook or a slow system input path
  is ruled out for this episode** `[L]`.
- A plain NORMAL-priority thread woke up to 76 ms late (per-second p99 11-14 ms; per-second max p50 25 ms, p99 64 ms):
  moderate, not starved `[L]`. Machine CPU busy: median 0.40, p99 0.76, max 0.88 `[L]`.

### 8.2 The desktop compositor is the slow part `[L]` (the numbers) / `[I]` (the cost per composition)

- `dwm.exe` CPU per second: median 1,203 ms, p99 1,516 ms, max 2,047 ms (12:48:31): more than one full core in
  every second.
- Compositions: median 20 a second on a 165 Hz output; the longest gap between compositions in a second: median
  94 ms, p99 179 ms, max 474 ms (12:54:04), 339 ms (12:53:15), 279 ms (12:48:29).
- So one composition costs about 50-60 ms of `dwm.exe` CPU `[I: CPU over compositions, per second]`. Every hover or
  click result on screen waits for a composition, so gaps of 100-470 ms plus an app's own work fit what the owner
  describes `[I]`. Stalls of several seconds inside one app would not show at a raw-input sink and are not visible in
  this census.
- Before 12:45: `dwm.exe` 1,156 ms CPU a second, 22 compositions, 88 ms longest gap, GPU 3D 0.4 %. After 12:45:
  1,219 ms, 19, 102 ms, GPU 3D 39 % (MC-B's reading #33242).
- GPU: the 3D engine total, per second, median 31.7 %, p99 121 %, max 164 % (the counter sums engine instances, so it
  can exceed 100 %). The render test drove the 3D engine to 100 % in short bursts (84 of its 88 busy seconds), but
  `dwm.exe`'s gaps were the same with the GPU idle: median 90 ms with 3D < 10 % against 87 ms with 3D >= 50 % (#33242).
- Also seen: `MsMpEng.exe` about 0.35 core on average (scanning build outputs); C: write latency median 0.06 ms.
- Foreground seconds by image: `Quadrillion_Carrots.exe` 375 (a game, mostly from about 12:45, about 2.8 cores and
  the GPU's 3D engine), `Discord.exe` 253, `claude.exe` 226, `explorer.exe` 15, `SnippingTool.exe` 11, `chrome.exe` 10,
  `steamwebhelper.exe` 10.

### 8.3 Per minute `[L]` (`census.py --summary`)

| Minute | Rows | CPU busy | Sched p99 med / max ms | Compositions/s med | Longest gap ms | Hooks | Keys (late32) | Mouse (late32) |
|---|---|---|---|---|---|---|---|---|
| 12:39 | 44 | 0.35 | 11.2 / 39.9 | 22 | 160 | 3 | 37 (1) | 1,446 (11) |
| 12:40 | 60 | 0.31 | 11.2 / 39.5 | 21 | 124 | 3 | 233 (1) | 1,105 (6) |
| 12:41 | 57 | 0.28 | 11.8 / 58.2 | 20 | 135 | 3 | 527 (1) | 163 (0) |
| 12:42 | 60 | 0.30 | 11.9 / 48.2 | 28 | 104 | 3 | 348 (1) | 768 (11) |
| 12:43 | 60 | 0.29 | 12.1 / 48.8 | 22 | 109 | 3 | 0 (0) | 813 (11) |
| 12:44 | 60 | 0.33 | 11.8 / 41.2 | 22 | 126 | 3 | 0 (0) | 1,844 (15) |
| 12:45 | 60 | 0.44 | 13.3 / 39.5 | 20 | 187 | 3 | 112 (4) | 2,320 (23) |
| 12:46 | 60 | 0.59 | 14.4 / 74.5 | 15 | 165 | 3 | 242 (6) | 3,082 (105) |
| 12:47 | 60 | 0.52 | 14.4 / 63.6 | 17 | 184 | 3 | 345 (14) | 2,131 (68) |
| 12:48 | 60 | 0.49 | 13.9 / 74.5 | 19 | 279 | 3 | 390 (13) | 1,961 (43) |
| 12:49 | 60 | 0.27 | 11.7 / 60.5 | 20 | 217 | 3 | 171 (1) | 880 (10) |
| 12:50 | 60 | 0.45 | 14.0 / 58.8 | 20 | 130 | 3 | 488 (8) | 1,347 (36) |
| 12:51 | 60 | 0.51 | 14.4 / 72.3 | 19 | 145 | 3 | 302 (3) | 2,035 (54) |
| 12:52 | 60 | 0.45 | 14.3 / 69.3 | 19 | 146 | 3 | 540 (13) | 1,682 (39) |
| 12:53 | 60 | 0.42 | 14.2 / 76.1 | 21 | 339 | 3 | 298 (6) | 2,958 (68) |
| 12:54 | 19 | 0.47 | 14.1 / 61.6 | 17 | 474 | 3 | 69 (1) | 881 (33) |

Display rate 165.0-165.1 Hz in every minute; no event late by 100 ms in any minute.

### 8.4 The worst seconds of 12:47:30-12:53 `[L]`

The ten seconds with the longest composition gap in the window the owner named as the worst (sorted by the gap).
CPU in ms of CPU in that second (1,000 = one core); "machine" is the whole machine's busy share.

| Time | Compositions | Longest gap ms | `dwm.exe` CPU ms | Machine | GPU 3D % | Largest CPU users (ms) |
|---|---|---|---|---|---|---|
| 12:48:29 | 12 | 279 | 1,641 | 0.57 | 36.5 | Quadrillion_Carrots 6,438; dwm 1,641; python 1,156; python 984; svchost 906 |
| 12:48:31 | 11 | 234 | 2,047 | 0.57 | 30.8 | Quadrillion_Carrots 4,625; dwm 2,047; python 1,047; python 1,000; sceneshot_test 953 |
| 12:49:31 | 10 | 218 | 1,844 | 0.46 | 24.1 | Quadrillion_Carrots 3,188; dwm 1,844; sceneshot_test 828; python 688; sublime_text 672 |
| 12:47:37 | 16 | 152 | 1,281 | 0.56 | 56.7 | Quadrillion_Carrots 8,562; dwm 1,281; python 1,000; python 1,000; python 953 |
| 12:52:05 | 14 | 147 | 1,172 | 0.41 | 36.7 | Quadrillion_Carrots 5,266; dwm 1,172; sources_test 969; svchost 797; System 641 |
| 12:51:01 | 16 | 145 | 1,313 | 0.57 | 34.6 | Quadrillion_Carrots 5,891; dwm 1,313; System 953; git 766; python 672 |
| 12:47:44 | 18 | 144 | 1,250 | 0.53 | 48.5 | Quadrillion_Carrots 7,438; dwm 1,250; svchost 953; python 953; sceneshot_test 938 |
| 12:48:30 | 11 | 142 | 1,375 | 0.57 | 35.1 | Quadrillion_Carrots 4,375; dwm 1,375; explorer 969; python 922; python 906 |
| 12:48:00 | 16 | 141 | 1,516 | 0.70 | 36.0 | Quadrillion_Carrots 5,875; System 2,172; dwm 1,516; python 906; WmiPrvSE 859 |
| 12:47:34 | 12 | 140 | 1,234 | 0.64 | 50.1 | Quadrillion_Carrots 6,609; git 4,188; dwm 1,234; svchost 875; claude 844 |

- Normal minutes earlier had 20-22 compositions a second and about 90 ms gaps. In every one of these seconds the
  foreground game (`Quadrillion_Carrots.exe`) was the largest CPU user, 3.2 to 8.6 cores, with the GPU's 3D engine at
  24-57 %. The project's test jobs then: python (test runners) about 1-2 cores, `sceneshot_test.exe` about 0.9, `git.exe`
  once 4.2 cores (12:47:34), Defender up to 1.5 cores (12:48:24).
- Outside the window, the longest gaps were 474 ms (12:54:04, game in front, `dwm.exe` 1,937 ms), 339 ms (12:53:15,
  Discord in front, `dwm.exe` 1,843 ms) and 268 ms (12:54:01).

### 8.5 Correlations over the 900 seconds `[L]`

Per second; the game's and the jobs' CPU are read from each second's eight busiest processes (0 when not among them);
"our test jobs" = `python.exe`, `sceneshot_test.exe` and `git.exe`.

| | The foreground game's CPU | Machine busy share | Our test jobs' CPU |
|---|---|---|---|
| `dwm.exe`'s longest gap | 0.35 | 0.43 | 0.00 (MC-B #33244; -0.01 recomputed 2026-12-06, also #33242) |
| `dwm.exe`'s CPU | 0.24 | not computed | 0.04 |

### 8.6 Reading and status

- **Reading** `[I]`: the desktop compositor falls behind when the whole machine is busy; in the worst seconds the
  owner's own game was the largest load. The project's jobs add to the total but do not follow the lag second by
  second. `dwm.exe` is expensive on this machine even when quiet (about 1.2 cores at about 20 compositions a second);
  why is not known (candidates MC-B named: a window or overlay that forces full recompositions, the high-resolution
  165 Hz output, or an app drawing without hardware acceleration).
- **VP64's own load is ruled out as the cause** `[L, by the correlation of 8.5]`; input is on time at the system's
  input path `[L, 8.1]`. No VP64 game ran during the census `[L]`.
- **The owner's own timing, as the MC relayed it** (reworded for privacy): at 12:45 (#33236) the owner reported that
  it was sometimes perfectly smooth, that the message typed about 12:40-12:44 had some lag, and that hover and click
  responses were very slow at the same times, sometimes taking several seconds; since then smooth. At 12:52 (#33240):
  intermittent, worst around 12:48, and the message typed about 12:49-12:52 also had quite a delay. The census's worst
  seconds (8.4) fall at 12:47:34-12:49:31 and 12:51-12:52, matching. The several-second hover and click delays are not
  visible in this census (they would be inside the app) `[I]`.
- **The MC's decisions** (#33248, 2026-12-06 13:1x): (1) the workstation game stop of 5229 is lifted; launches return
  under the standing rules (the no-focus launcher, below-normal through quietlock, the light-load rule while the owner
  has a game in front); (2) no pause A/B test for now; the owner-side checks (does the lag go when the Discord or
  Claude app window is minimised; is hardware acceleration on in both) go to the owner from the MC; (3) this section;
  (4) 5229 stays open as owner-side, at p3, for a per-thread `dwm.exe` census (with per-window composition counts) if
  the owner wants it.
