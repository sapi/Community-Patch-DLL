# Test runs that raise no Windows error boxes; the 0xC0000142 "no process could start" state

Ticket 5216 (D185, account B, 2026-12-04). Measured on the workstation (Windows 11 Home 26100, CMake 4.1.1, Python
3.x of `C:/ProgramData/anaconda3`, MSVC 14.43.34808). Evidence scripts: `server/evidence/5216/`. Confidence marks as in
`research/README.md`.

## 1. The incident of 2026-12-04

- W248 (epic 0042, ticket 5183) ran `render/build.py --asan --test --build-dir C:/c5-64bit-work/0042/w248/out/rb-asan`
  from a bash chain (`chain.sh` -> `run.sh` -> the step script), started 12:31:31 EST: build.py (pid 32608) ->
  `shell/tools/memcap.py --mb 6144` (a job memory cap) -> `ctest` (pid 48428). Tests 1-7 passed 12:33-12:37
  (`c5r_bake_test` 167 s, ending about 12:37:23) [C, the run's `LastTest.log.tmp8568e` and `out/allb/logs/render_asan.log`].
- Every test started after that ended with exit code 0xC0000142 (STATUS_DLL_INIT_FAILED) and raised a hard-error box
  "<test>.exe - Application Error: The application was unable to start correctly (0xc0000142)" on the owner's desktop
  (System log, provider "Application Popup", id 26) [C]: `c5r_bakeblend_test` 12:37:23, `c5r_bakegrid_test` 12:56:22,
  `bakeheight` 12:56:25, `bakelayers` 12:56:25, `bakepost` 12:56:26, `bakeresidency` 12:56:27, and
  `c5r_cities_test_catalogue` 14:14:21 (test 14, started by the same ctest after the MC ended the residency test at
  14:14; the MC then ended ctest, which removed that box). A test's "Test time" is the time its box stood: 1138 s for
  bakeblend, under 4 s for the next four (OK pressed in turn), 4674 s for bakeresidency [C, the ctest log].
- At 14:16 the same executables started normally from a fresh shell (the MC, ticket log).
- No other Application Popup event since 2026-11-20 except one game crash box on 2026-11-23 [C, System log read
  2026-12-04 14:30].

## 2. Root cause [L, replayed 2026-12-04 14:35-14:37]

1. **The trigger.** At 12:36:33.5 EST W248 ended its chain's background Bash task with TaskStop [C, W248's transcript:
   `TaskStop b7edk7ku2 (bash C:/c5-64bit-work/0042/w248/chain.sh 2 x a r)`]. TaskStop ends the task's shell and that
   shell's console host (conhost.exe), but not native grandchildren that MSYS does not know: build.py, memcap and ctest
   lived on (W248 saw pids 32608 and 48428 alive at 12:36:53), attached to a console that no longer had a host.
2. **The mechanism.** A console process started into a console whose host has gone fails in its loader
   initialisation with 0xC0000142 before its first instruction; processes already running go on (c5r_bake_test, running
   at the stop, passed). A child started with DETACHED_PROCESS or CREATE_NO_WINDOW (a console of its own) starts
   normally. Measured twice:
   - `server/evidence/5216/console_gone_5216.py`: a process in a window-less console of its own ends its own
     conhost.exe (exact pid): `cmd /c exit 7` before: rc 7; after, inheriting the console: 0xC0000142 (twice);
     DETACHED_PROCESS: 7; CREATE_NO_WINDOW: 7 [L, 14:35].
   - The exact trigger: `server/evidence/5216/nest_5216.sh` (bash -> python -> python, the shape of W248's chain) as a
     background Bash task, stopped by TaskStop at about 14:37:10: the grandchild python lived on (it ended itself at
     14:37:45) and its children went from rc 7 (14:37:04-14:37:09) to 0xC0000142 (every start 14:37:11-14:37:43) [L].
     With python as the task shell's direct child (`spawn_loop_5216.py`), TaskStop ended the python too [L].
3. **Why boxes this time.** Agents' shells on account B carry error mode 0x3 (SEM_FAILCRITICALERRORS |
   SEM_NOGPFAULTERRORBOX), and Python's subprocess children inherit it [L, `probe_desktop_5216.py`: Bash tool shell
   python 0x3]. ctest does not pass it on: CMake 4.1.1's ctest starts each test with error mode 0 [L,
   `ctest_probe_5216.sh`: the probe as a ctest test reports 0x0, run beside it from the same shell 0x3]. Under mode 0
   the loader's start failure is a hard-error box on the interactive desktop (all agents' processes run on
   `WinSta0\Default`, the owner's desktop, session 1 [L]); under an inherited SEM_FAILCRITICALERRORS it is only the
   exit code [L: the replays above raised no Application Popup event; section 4's tests].
4. **Not the cause** [C]: the job memory cap (memcap's line at the end: "peak committed memory of the job 1550 MB (cap
   6144 MB)"); machine memory (the standing diskwatch record 12:20-12:58: 13.9-22.4 GB available, 575-660 processes,
   about 580k handles, nothing unusual at 12:37); desktop heap (no Win32k event 243 in the System log since
   2026-11-20; the failing set was exactly the children of one ctest while the machine's other processes started).
   The beta 7 take's build (5083) at 12:37 was coincidence: its lld-link was a short 32-bit link.

## 3. Earlier "no process could start" episodes, read again [I]

The same state explains, without boxes because their parents were Python processes that pass on mode 0x3:
2026-11-17 11:09 (0463's wholegames arms "failed within 0 s with rc 0xC0000142 ... the agent session was paused by the
account's usage limit at the same time", `research/03-dll-engine-boundary/upstream-fix-batch-2.md`), 2026-11-19 (4883's
first lld-link, `offline-scene-harness.md`), 2026-11-24 02:55 (0714's scenebundle-py, 12 starts,
`server/evidence/0714/acceptance.txt`). Each is consistent with a stopped or paused task shell whose native
grandchildren lived on; what would confirm it: the task stop or pause time in those agents' transcripts against the
first failing start.

## 4. The fix (ticket 5216)

- **The rule (MC-B #30281, 2026-12-04):** never stop a chain or script by TaskStop on its shell while its children
  (build.py, ctest, memcap, runners) still run; stop it with its STOP file at a step boundary and let the running step
  end; a worker's runs end with it (D217).
- **`render/cmake/c5r_test_launcher.cpp`**, ctest's command for every `c5r_add_test()` test (`render/CMakeLists.txt`):
  sets SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX, starts the test (inherits the mode)
  in a job with KILL_ON_JOB_CLOSE and BREAKAWAY_OK, returns the test's exit code (77 passes through), names a
  start-failure status in one stderr line. Imports KERNEL32 only (static CRT, the target's ASan options cleared). A test
  that cannot start (missing DLL, DLL init failure) now ends with 0xC0000135 / 0xC0000142 in ctest's log and no box; a
  test that crashes raises no WER box; a ctest TIMEOUT ends the test's whole tree.
  It cannot start itself into a console without a host (no console process can).
- **`tools/testrun/testrun.py`**, a wrapper for any test command (ctest, build.py --test, pytest, a test executable):
  the same error mode for everything below it, the command in a console of its own without a window
  (CREATE_NO_WINDOW, this process's stdout and stderr passed on, stdin NUL unless `--stdin inherit`), and a
  kill-on-close job, so (a) a stop of the shell above cannot leave the run on a dead console, and (b) when testrun is
  the task shell's direct child, a TaskStop ends the whole run instead of orphaning it. Exit code the command's own.
- **Tests:** `tools/testrun/tests/test_testrun.py` (section 5 for the command): the wrapper's error mode against a
  control started the same way without it; exit codes; the console-loss replay, failing first without the wrapper
  (children 0xC0000142) and passing with it (children rc 7); the wrapper and the launcher each end what their command
  left running; the launcher, started like ctest (CREATE_DEFAULT_ERROR_MODE), gives the test its mode (guard), a
  missing-DLL stand-in ends with 0xC0000135 and a DllMain-FALSE stand-in with 0xC0000142, each with no Application
  Popup event; argument quoting and exit codes 77/2/127; dumpbin shows KERNEL32.dll only; a real ctest run: the bare
  probe has mode 0, the launched one SEM_FAILCRITICALERRORS.
- **The console-loss test on a loaded machine (ticket 5232, 2026-12-05).** At 5216's merge the test failed once in a
  66-test run while a render ctest of another worktree ran, and passed 4 times alone (20-25 s). The 5216 version was
  clock-bound in two places [C, read of the test]: it counted the loop's `rc ` lines BEFORE it ended the console host
  and skipped one child, so a test thread kept off the CPU for more than about 0.5 s (the loop's pause) plus one
  child's run between the count and the host's death let a child start with the host alive (bare arm `rc 0x7`); and
  the loop ran a fixed 8 s from its own start, so on a slow machine few or no children were left after the skip (an
  empty list fails `assert bare and ...`). Since 5232 every wait is on the observed state, each with a bound that only
  turns a hang into a named failure: the first child's line (90 s), the ended host no longer running (30 s), then the
  lines counted and the child in flight skipped, then 3 more complete lines (120 s); the loop's own bound is 180 s and
  the arm ends the top process by pid (the wrapped arm through testrun's job). Alone the test takes about 9 s. It still
  fails when the wrapper does not give the loop its own console (a pass-through stand-in for testrun: wrapped arm
  `['rc 0xC0000142' x3]`) and when the bare arm is protected (`['rc 0x7' x3]`) [L, 2026-12-05 17:31]. Under load
  [L, 2026-12-05 18:39-18:55, branch task-5232-console-loss-timing; load stand-in `F:/c5-64bit-work/5232/load5232.py`:
  one busy Python process per logical core, 32 on 32, CPU 100 % busy, with 1-7 heavy jobs of other teams running]:
  the 5216 version failed 1 of 10 runs (bare arm `[]`; its loop had written only `rc 0x7, rc 0xC0000142` in its 8 s:
  the clock-bound loop length, not the count-before-death race, was what failed); the 5232 version passed 17 of 17
  (8.5-34 s each), and 5 of 5 more in a second load 20:52-20:55 (13.8-21.9 s each): 22 of 22 under load.
  The same suite's `test_launcher_imports_kernel32_only` had (until 5263) a fixed 120 s bound on a second
  `cmd /c vcvars64.bat` + dumpbin: on 2026-12-05 20:55 (no load stand-in, 5-6 heavy jobs of others running) vcvars took
  117 s in the build fixture and that test timed out at 120 s [L, `F:/c5-64bit-work/5232/suite-run1.txt`].
  Fixed by 5263 (2026-12-06) [L]: dumpbin `/dependents` now runs in the module's one build batch (one vcvars call) for
  the launcher and for a control stand-in that imports `c5tr_dep_5216.dll`; the test reads the two listings with no
  bound of its own and first asserts the control's non-kernel32 import is seen; the build (1200 s) and cmake/ctest
  (600 s) bounds only catch a hang. The launcher built `/MD` instead of `/MT` fails it (VCRUNTIME140.dll and
  api-ms-win-crt-*); runs and per-run load in `server/evidence/5263/acceptance.txt`.
- **Not covered yet:** the other ctest projects (`models/`, `ipc/tests`, `options/`) and render's Python tests
  registered with a plain `add_test` (`render/tests/common/`) still start with ctest's mode 0; run them under
  `testrun.py` (their console is then safe; a start failure of one of their tests would still box). No system-wide
  setting (WER, registry) was changed or is proposed without the owner.

## 5. Commands

- A test run that cannot leave boxes (the wrapper outermost):
  `python -I tools/testrun/testrun.py -- python -I perf/quietlock/quietlock.py run --who <t> --what "<what>" -- <command>`.
- The tests: `PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 python -I perf/quietlock/quietlock.py run --who <t> --what "testrun tests"
  -- python -I -m pytest -q -p no:cacheprovider tools/testrun/tests` (needs VS 2022 and cmake on PATH).
- A render ASan test executable by hand (the runtime is the toolset's, not on PATH by default):
  `PATH="/c/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/14.43.34808/bin/Hostx64/x64:$PATH"
  python -I tools/testrun/testrun.py -- <build tree>/tests/<module>/<test>.exe`.
- Reading the System log's popups for a window (UTC times): `python -I -X utf8 server/evidence/5216/events_5216.py
  2026-12-04T17:25:00 2026-12-04T19:25:00 System` (wevtutil from Python: MSYS rewrites `/q:` under Git Bash).
