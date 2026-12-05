# Fork #22: "crashed after I locked my laptop screen" is a false server-hung verdict after a system suspend (ticket 0994)

Ticket 0994 (D185 root cause, D295 fork report), 2026-11-30, impl-0994 (account B). Source: the report folder attached
to fork issue #22 (`20261130-205204.zip`, 13 files, read as untrusted data, never committed; scrubbed excerpts in
`server/evidence/0994/report-excerpts.txt`). Live repro: section 5.

## 1. Result

**Not a crash and not a hang of the server: the composite's hung rule fired on the first frame after the laptop woke
from a system suspend** `[C]` (report + source), **reproduced on the laptop** `[L]` (section 5, arm 3: the same log text
and the same end of the game on 0.1b5h3).

- The laptop froze **every process of the game for 622 s** (from about 20:41:43 to 20:52:04, the player's clock):
  the EXE's main thread, the composite's control thread, the proxy's sound and pacing threads and the server's render
  loop all stopped logging at the same moment and resumed at the same moment. That is the machine's sleep (on a
  Modern Standby laptop: the screen goes off about a minute after a lock, then the system enters standby, where
  desktop processes are suspended) `[I]` for the cause of the freeze, `[C]` for the freeze itself.
- QPC ran on through the freeze: the composite's frame-time maximum over that second is `ft_max=621474.8` ms and the
  proxy's QPC log clock jumped from `[703.643]` to `[1326.374]` (622.7 s) `[C]`.
- On the first Present after the thaw (frame 133812, 20:52:04.492) the composite's exact lockstep wait made its first
  check before the server's render thread (thawed at the same moment, the heartbeat's only writer) had run once: the heartbeat was 621.5 s old, more
  than `lockstep_hung_ms=30000`, so the wait returned `LKX_HUNG_HB` at once: **"server drew no frame for 0.0 s
  (heartbeat age 621.5 s)"** `[C]`. The 0.0 s is the wait's own stall: the server was never waited for.
- The composite told the proxy (ticket 0691, D242), the proxy took the failure route of a hung server: report folder,
  helper, popup "The 64-bit part of the patch failed (server-hung: no-frame); the game was ended", and with
  `on_server_death=exit` it ended the EXE (`Fatal(3, "the server hung (on_server_death=exit)")`) `[C]`. The helper
  logged "the EXE ended" one second later; the player saw a game that closed itself, hence "crashed".
- No minidump, no exception, no device loss: the EXE's Present of frame 133812 went through (`vtable route: 133811
  Present ... 133812 Presents`), no `ResizeBuffers`, no `DXGI_ERROR_DEVICE_REMOVED` or device-lost line in any log,
  and the server's process was still running when the report was written `[C]`. The device-lost rebuild
  (renderer-in-server-design.md) never ran; crash-ledger-audit.md rows 13 and O3 (stock's `DXGI_ERROR_DEVICE_REMOVED`)
  are not this.

## 2. The build the player ran

Not VP 5.4.8 as the issue says: the report's pack is **Release-5.5**, the 32-bit DLL is Release-5.5's
(`fd2fc01f...`), Community Patch mod version 152 `[C]`. The patch is **0.1b5h3** (ticket 0944): proxy `a492b5ef...`
(build line `repo 76216dd32 dirty=0 dll_pin 79e4e8100 ... built 2026-11-29T23:36:04+0000`), server.exe `65bdd381...`,
x64 DLL `c9ee1120...`, purity `b70aebb1...`, all equal to the 0.1b5h3 release payload (`payload/std`)
by SHA-256 `[C]`. EXE Steam build 26577625. Mods: (1) Community Patch, (2) Vox Populi, (3a) VP - EUI Compatibility
Files. Options: the release's (`ServerArc 0`, `ServerPath 0`, all other server keys 1; quick-mode performance keys
on). Windowed (`FullScreen = 0`), `WaitForVSync = 1`, MSAA 4, 1920x1080 at 144 Hz, RTX 4060 Laptop GPU, driver
32.0.15.9166, Windows build 26200, 16 GB.

## 3. The rule that fired (source, `shell/composite/shell_composite.cpp`, unchanged on main b65cd78d9)

`LkExactWait` (the composite's exact lockstep wait, one per lockstep frame) runs its slow checks on the first pass and
then every 10 ms. Among them:

- `hbAgeMs = now - hb` and `if (hb && now - hb > hung) return LKX_HUNG_HB;`: the heartbeat's age is measured from the
  server's last heartbeat QPC, not from the wait's start `t0`. Any pause of the whole machine longer than
  `lockstep_hung_ms` (30 s) therefore ends the game on the first frame after it, before the server had a chance to run.
- The no-progress rule beside it (`now - progQpc > hung`, `progQpc` starts at `t0`) is not affected: it counts only
  the wait's own time.

The same clock appears in two more places that a suspend can trip `[C]` (read, not seen failing):
- the held-run clock of ticket 0880 (`g_lkHeldRunMs += now - g_lkHeldRunCountQpc` between held frames): a suspend
  between two held frames counts the whole sleep and ends the game with "server held frame ... for EXE inputs";
- the unit filter's stale rule in `PollServer` (`heartbeat age > stale_ms`): logged at the thaw as `unit_filter:
  latched word 0x0 (raw 0x17, server stale) at present 133812: every draw passes`; a picture effect for a few frames,
  not a failure.

The proxy has no heartbeat clock of its own (it only receives the composite's verdict), and the server's watchdogs log
stalls (`the server's render loop did not run for 302 ms`) without ending anything `[C]`.

**Fixed already? No.** Not in 0.1b5h3 (the player's build) and not on main or in beta 6 (ticket 0905's cut from main):
**Correction (2026-12-01, ticket 0997):** fixed on branch `task-0997-lockstep-freeze` (section 7), for 0.1b6h1; the
paragraph above stays as the state of 0.1b5h3, main 48962ea76 and beta 6.
ticket 0922 step 2 (`69edcfa75`, a busy server on a slow disk) changed when the server heartbeats and added the busy
cap, but the `LKX_HUNG_HB` line is unchanged. Not in known-crash-causes.md (no row for a suspend or a screen lock) `[C]`.

## 4. Proposed fix (for the MC's next ticket; no product code in 0994; built by ticket 0997, section 7)

In `LkExactWait`, count the heartbeat's age from the later of the heartbeat and the wait's start:
`const int64_t hbRef = std::max(hb, t0); if (hb && now - hbRef > hung) return LKX_HUNG_HB;` (and report
`hbAgeMs` as today for the log). A server that really hangs is still ended after `lockstep_hung_ms` of waiting, as
every lockstep frame waits; only a heartbeat that was already old when the wait began (a suspend, a debugger break of
both processes) no longer ends the game at once. The same "count only time this process ran" guard for the held-run
clock (cap one step of `g_lkHeldRunMs` at, say, 1 s, or restart the run when the composite's own Present-to-Present
gap exceeds `lockstep_hung_ms`) and for the unit filter's stale rule. Test: a rt_test that sets the heartbeat
`hung + 1 s` in the past before the wait starts and delivers a frame 1 s later (expected `LKX_READY`), next to the
existing hung tests in `proxy/tools/rt_tests/`; live: section 5's arm 3 (`lockjob_0994.py --suspend-for 60
--suspend-after 45 --render-late 3`, on any testbed host's headed slot) with the fixed composite, expected to survive
with the server's frame drawn about 3 s after the thaw.
A suspend-aware clock (`QueryUnbiasedInterruptTime`) is not proposed: whether it stops during Modern Standby's
desktop-app suspension is not established `[I]`, and the `max(hb, t0)` rule needs no clock change.

Severity: every player on a laptop (or a desktop with sleep on) who leaves a game open across a sleep loses the
session (the save state is the last autosave; the patch stays on, D240). Known-crash-causes.md should get a row for
it when the MC files the fix (that file is outside 0994's touches).

## 5. Live repro on the laptop (2026-11-30, MC-B's GO #24864, MC #24862)

Laptop testbed job `20261130-222846-3397`, instance tb1-55 (VP 5.5 as mods, EXE 26577625), the 0.1b5h3 payload by
SHA-256 (the files above, the release's `shell_composite.dll` and `shell_composite.ini`), the reporter's
VP64Options.ini, windowed, a copy of `REL55-TINY_0008`, single player, mods cp, vp, eui. Job script
`server/evidence/0994/lockjob_0994.py`: prep by `product_path.prep` (backups by SHA-256), launch, READY when the map's
first frame is in, then a hold that only watches: a tick every 2 s (wall, monotonic, perf counter) to `out/ticks.tsv`
and a `gap` event when the job itself was not run for more than 10 s, the run folder's server and proxy logs for a
failure; read-only power facts at the end (`powercfg /a`, Kernel-Power events). Steam's install read before (22:54) and
after (23:51) by `server/evidence/0994/steamstate_0994.py`: buildid 4390913, StateFlags 6, EXE `ba0c491b...`,
unchanged. Every job restored tb1-55 and verified it by SHA-256. Excerpts: `server/evidence/0994/laptop-arms.txt`.

**The lock round did not happen**: the job `20261130-222846-3397` was in game from 22:31:56 and held 41 min without an
answer from the owner. **The laptop cannot show the player's sleep anyway** `[L]`: `powercfg /a` lists Standby (S3),
Hibernate and Hybrid Sleep, and says S0 Low Power Idle (Modern Standby) is not supported by its firmware, so a lock
there turns the screen off without suspending desktop processes. The reporter's QPC ran on through the freeze (section
1), which fits Modern Standby (S0) rather than S3 `[I]`. The MC's fallback (#24892) froze the game by hand instead:

| Arm (job) | What the job did, 45 s after the map's first frame | Outcome |
|---|---|---|
| 1 (`20261130-231551-a4c5`) | `NtSuspendProcess` on the EXE and server.exe, 60 s, `NtResumeProcess` on both (EXE first) | **survived**: the server's render loop logged "did not run for 60101 ms" at 23:21:54.515, before the composite's next frame; EXE frame 60290.7 ms, `hung=0` |
| 2 (`20261130-233301-4e6a`) | as 1, server.exe resumed 3 s after the EXE | **survived**: the EXE's frame took 63013.9 ms: while server.exe is frozen the EXE blocks in its calls into the DLL and never reaches the lockstep wait |
| 3 (`20261130-234411-0fa7`) | as 1, but the server's `vp-render` thread (the only writer of the heartbeat) held 3 s after both processes resumed (`SuspendThread`/`ResumeThread` by the thread's description) | **ended**: composite `23:48:41.674 LOUD: lockstep: the server is HUNG: server drew no frame for 0.0 s (heartbeat age 60.3 s); frame 1438 not drawn`; proxy `server-hung ... (ticket 0691)`, `FATAL: the server hung in a D33 session (no play, D125): the process ends with exit code 3` |

Arm 3 is the report's exact text with 60.3 s in place of 621.5 s `[L]`. (The test copy has `pack=0`, so no report
folder or popup: "server-hung: no report (pack=0)"; the player's `pack=1` made both.) So the condition is: **after
the thaw, the server answers the EXE's DLL calls before its render thread has run once**. Why the render thread came
back later than the RPC side on the player's laptop is not measured `[I]`: the render thread's first work after a
standby is GPU work (a D3D11 device whose GPU powers up again on resume), the RPC side's is not. The same arm also
logged `fow_models: LOUD: the server's mask has been late for 60320 ms` (a log line, not a failure).
Job `20261130-222846-3397` was ended by `tb.py cancel`, which kills the job's process tree at once
(`tools/testbed/remote/wrapper.py`), not through the job's cancel flag: its game and the product layout stayed until
job `a4c5` (`--recover-from`) stopped the game and restored the copy from 3397's own backup by hash. Do not end a
headed product job by cancel; give it a `--hold`.

## 6. Side finding: the report's helper.log carries the player's user name

`report.txt` says "every path is written relative to %USERPROFILE%" and its own paths are, but `helper.log`, copied
into the same report folder, writes the full `C:\Users\<name>\...` paths of the report, `config.ini` and
`vpproxy.ini` `[C]` (fork #22's report; masked in this repository's excerpts). A follow-up for the helper: write its
paths relative to `%USERPROFILE%` as the proxy's report does (diagnostic-report.md, D239/D240 report rules).

## 7. The fix (ticket 0997, 2026-12-01, impl-0997, branch `task-0997-lockstep-freeze` a9583a89b on main 48962ea76)

Section 4's fix, in the composite only (no server, proxy or DLL change). The rules moved into a header,
`shell/composite/lk_hung.h` (header-only, no Windows types), which `LkExactWait` uses and the rt_test includes `[C]`:

- **The exact wait** (`lkhung::Wait`): the heartbeat's age counts from `max(heartbeat, the wait's start)`; a gap of more
  than `kFreezeGapMs` = 1000 ms between two passes of the wait loop (a pass is at most a few ms after the last: 2-ms
  waits) is a freeze inside the wait and moves the wait's start, its last progress and the busy word's last move past
  it (the busy cap of 0922 counts from the moved start). The no-progress rule and the busy rule are unchanged. The log's
  "heartbeat age" stays the age from the heartbeat itself. New lines (up to 20 each per process): `lockstep: exact: the
  server's heartbeat was N s old when the wait began ... (ticket 0997)` and `lockstep: exact: the wait was not run for N
  s ... (ticket 0997)`.
- **The held-run clock** (0880): one step counts at most 1000 ms (`lkhung::HeldStepMs`, in `LkHeldSkip`,
  `LkHeldRunEnd` and `LkHeldRunNoLockstepFrame`), with a line `lockstep: held run: N s between two clock reads ... (ticket
  0997)`. A stuck hold while the EXE presents normally (steps of one frame) still reaches `lockstep_hung_ms`; with EXE
  frames over 1 s it takes proportionally more frames `[I]`.
- **The stale rules**: the main thread's clock reads (each Present, each v3 poll) mark a **thaw** after a gap over 1000
  ms (`lkhung::Thaw`, line `thaw: the main thread read no clock for N s before ... (thaw K; ticket 0997)`, up to 20); the
  v3 poll's stale rule (`PollServer`), the unit filter's (`UnitFilterEnv::thawQpc`, `unit_filter.cpp`) and the model
  fog's late clock (`FowModelsEnv::thawQpc`, `fow_models.cpp`: the late start and the LOUD after
  `fow_models_late_loud_ms`) count from `max(heartbeat, last thaw)`. A load's long EXE frames also mark thaws (4 at the
  arm's load below): the stale rules then wait their own limit again after them, a delay of at most `stale_ms` (1 s) or
  `fow_models_stale_ms` (2 s), never a false verdict `[C]`.

What a real hang does now `[C]` (rt_test) `[L]` (stand-in suite): a heartbeat that stops is still ended after
`lockstep_hung_ms` of waiting (each lockstep frame waits); a heartbeat already older than the limit when the wait begins
gets a full `lockstep_hung_ms` of waiting instead of none. A server that hangs during a sleep is therefore ended 30 s
after the thaw, not at once.

**Tests** (2026-12-01, workstation, no timing):
- rt_test `TestHungFreeze` in `proxy/tools/rt_tests/shell_unit.cpp` (22 checks, next to the 0691 hung-sink test): a
  simulated wait (passes every 1 ms, slow checks every 10 ms) with the heartbeat `lockstep_hung_ms + 1 s` old at the
  wait's start and a frame 1 s later -> READY; 621.5 s and 60.3 s old with the frame 3 s later -> READY; unchanged: an
  old or stopping heartbeat with no frame -> HUNG_HB after 30.0-30.02 s, a ticking heartbeat with no frame -> HUNG_NOPROG,
  busy with a moving word -> HUNG_BUSYCAP at the cap; a 60-s freeze inside the wait not counted (READY 1 s after the
  thaw; with no frame HUNG_HB 30 s after the start, the freeze left out); 2-ms passes never a freeze; the held step cap;
  the thaw and `AgeFrom`. `python -I -X utf8 proxy/tools/test_proxy_rt.py --build <build_server out> --scratch <dir>
  --only-shell --asan`: **221/221**, shell_unit **607/607** under the proxy's toolchain and under MSVC ASan (181 s) `[L]`.
- The composite's stand-in suites on this branch's shell build: `test_lockstep.py -k exact_` **19 passed** (360 s; the
  0691 hung cases, the 0922 busy, frozen and cap cases); `test_unit_filter.py test_lsprobe.py
  test_model_programs_table.py` **76 passed**; `test_fow_models.py -k late` **1 passed** `[L]`.

**Live on the laptop** (2026-12-01, MC-B's GO #24999, tb1-55, VP 5.5 mods, EXE 26577625, the same lock job as section 5
arm 3: `lockjob_0994.py --suspend-for 60 --suspend-after 45 --render-late 3 --hold 300`; excerpts
`server/evidence/0997/laptop-arms.txt`) `[L]`:

| Arm (job) | Build | Outcome |
|---|---|---|
| FIXED (`20261201-002542-6778`) | beta 6's `x64-126d6de1` (proxy `c61998c7`, server.exe `253e7c4c`, x64 DLL `21adcfbd`; no product change in shell/, server/src, proxy/src or ipc/ between beta 6's cut ce806d321 and main 48962ea76) with this branch's composite `0c1ff643` | **survived**: `00:30:35.546 lockstep: exact: the server's heartbeat was 60.3 s old when the wait began ...`, the server's frame came **2.76 s** later (`wait_max_us=2760619.8`, the render thread held 3 s after both processes resumed), `hung_ends=0` in every 1-s line, no fog LOUD late, no unit-filter stale latch; the game ran on to the hold's end (300 s after READY, 191 s after the thaw), then stopped and restored |
| CONTROL (`20261201-003706-4cea`) | the 0.1b5h3 payload (proxy `a492b5ef`, server.exe `65bdd381`, composite `67b3c674`) | **ended as before**: `LOUD: lockstep: the server is HUNG: server drew no frame for 0.0 s (heartbeat age 60.3 s)`, `unit_filter: latched word 0x0 (raw 0x17, server stale)`, `fow_models: LOUD: the server's mask has been late for 60324 ms`; proxy `FATAL: the server hung ... exit code 3` |

Both jobs restored tb1-55 by SHA-256; Steam's state read before (job `20261201-001956-ba6a`) and after
(`20261201-004313-8ac0`): buildid 4390913, StateFlags 6, EXE `ba0c491b...`, unchanged. The first submit was refused by
product_path's clean-start rule (20 VP64 report files of 2026-11-29 left on tb1-55); a granted `product_path.py --phase
clean --instance tb1-55` job (`20261201-002431-0df5`) moved them into the job (no saves among them), then the arm ran.

**Not verified**: a real Modern Standby sleep (the laptop is S3 only, section 5); a freeze inside a wait (the
arms freeze between frames; the rt_test covers it); the held-run cap live (no held run crossed the freeze).
