"""Tests of run_all.py's scene-bundle timeout handling and build_scenebundle_tests.py's timeouts (ticket 0800). Own code,
2026-11-26 (GPL-3.0-or-later). No build, no game: the modules are imported and their functions called.

    PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 python -I -m pytest -q -p no:cacheprovider server/tests/render/test_run_all.py

What it checks: (1) run_all forwards --sb-timeout / --sb-timeout-scale to build_scenebundle_tests.py --run-only, and the
builder scales sceneshot_test's TIMEOUTS entry (7200 s) by --timeout-scale; (2) a program that times out is reported as
a TIMEOUT naming it, NOT A RESULT: the builder exits 4 (NO VERDICT) when timeouts are the only problem, run_all marks the
suite TIMEOUT (never FAIL) and ends with `run_all: NO VERDICT: ...` and exit 4; a real failure still wins (exit 1).
(3) Ticket 5271: a rule A selection (no --only, or --only naming only offline-equals-live, render-host,
scenebundle-programs, scenebundle-py) opens a quietlock priority window of its --who bound to run_all's pid before its
first build and ends it on every path (pass, a failing suite, STOP, an exception); a killed run_all's window closes by
the pid binding; another owner's run_blocking_windows lists it, run_all's own who does not, and run_all's own gated
children start inside it; --no-window, a non rule A selection and a copy without quietlock.py open none; a window of the
same who bound to another process is left alone; a failure to open is one line and the run goes on. Every window test
uses a temporary lock folder (C5_QUIETLOCK_DIR) and stubbed suites: no build, no game, never the real lock folder.
"""
import importlib.util
import os
import subprocess
import sys
import time
import types
from datetime import datetime
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ra = _load('run_all_0800', HERE / 'run_all.py')
sbt = _load('build_scenebundle_tests_0800', HERE / 'scenebundle' / 'build_scenebundle_tests.py')


def test_sceneshot_test_floor_is_7200_and_scales():
    assert sbt.TIMEOUTS['sceneshot_test'] == 7200
    assert sbt.timeout_for('sceneshot_test', 600) == 7200
    assert sbt.timeout_for('sceneshot_test', 600, 2.0) == 14400
    assert sbt.timeout_for('sceneshot_test', 9000) == 9000          # a larger --timeout still wins
    assert sbt.timeout_for('recorder_test', 600) == 600
    assert sbt.timeout_for('recorder_test', 600, 1.5) == 900
    assert sbt.timeout_for('recorder_test', 600, 0.0001) == 1       # never 0 s


def _args(**kw):
    a = types.SimpleNamespace(sb_timeout=None, sb_timeout_scale=1.0)
    a.__dict__.update(kw)
    return a


def test_run_all_forwards_timeout_options(tmp_path):
    c = ra.Ctx(tmp_path, False, None)
    base = ra.sb_argv(c, _args())
    assert '--run-only' in base and '--timeout' not in base and '--timeout-scale' not in base
    argv = ra.sb_argv(c, _args(sb_timeout=900, sb_timeout_scale=2.0))
    assert argv[argv.index('--timeout') + 1] == '900'
    assert argv[argv.index('--timeout-scale') + 1] == '2'
    asan = ra.sb_argv(ra.Ctx(tmp_path, True, None), _args(sb_timeout_scale=1.5))
    assert '--asan' in asan and asan[asan.index('--timeout-scale') + 1] == '1.5'


def test_run_all_options_parse():
    a = ra.parse_args(['--list', '--sb-timeout', '900', '--sb-timeout-scale', '2'])
    assert a.sb_timeout == 900 and a.sb_timeout_scale == 2.0
    a = ra.parse_args(['--list'])
    assert a.sb_timeout is None and a.sb_timeout_scale == 1.0


def _fake_run(timeout_stems):
    """subprocess.run for run_tests: TimeoutExpired for the stems named, else a passing program."""
    def run(cmd, **kw):
        stem = Path(cmd[0]).stem
        if stem in timeout_stems:
            raise subprocess.TimeoutExpired(cmd, kw.get('timeout'))
        return subprocess.CompletedProcess(cmd, 0, stdout='RESULT: 3 passed, 0 failed, 0 skipped\n', stderr='')
    return run


def _builder_run(monkeypatch, tmp_path, capsys, timeout_stems, fail_stems=(), scale=1.0):
    monkeypatch.setattr(sbt.subprocess, 'run', _fake_run(timeout_stems))
    exes = [tmp_path / (s + '.exe') for s in ('a_test', 'recorder_test', 'sceneshot_test')]
    failures, timeouts = sbt.run_tests(tmp_path, tmp_path / 'work', exes, False, 600, scale)
    failures += [f'{s}.exe: exit 1' for s in fail_stems]
    with pytest.raises(SystemExit) as e:
        sbt.finish_run(tmp_path, exes, failures, timeouts)
        raise SystemExit(0)
    return e.value.code, capsys.readouterr().out


def test_builder_timeout_is_no_verdict(monkeypatch, tmp_path, capsys):
    code, out = _builder_run(monkeypatch, tmp_path, capsys, {'sceneshot_test'}, scale=2.0)
    assert code == sbt.EXIT_NO_VERDICT == 4
    assert 'build_scenebundle_tests: TIMEOUT sceneshot_test.exe: no verdict after 14400 s (NOT A RESULT' in out
    assert 'build_scenebundle_tests: FAIL ' not in out
    assert 'build_scenebundle_tests: SUMMARY 2 passed, 0 failed, 1 timed out of 3 test program(s)' in out
    assert out.rstrip().splitlines()[-1].startswith('build_scenebundle_tests: NO VERDICT: 1 of 3')
    # run_all reads that output as a TIMEOUT suite, never a failed one
    n = ra.sb_counts(out)
    assert n['passed'] == 2 and n['failed'] == 0 and n['timeouts'] == ['sceneshot_test.exe after 14400 s']
    reasons, timeouts = ra.verdict(n, code, 'sbrun')
    assert reasons == [] and timeouts == ['sceneshot_test.exe after 14400 s']


def test_builder_failure_still_fails(monkeypatch, tmp_path, capsys):
    code, out = _builder_run(monkeypatch, tmp_path, capsys, {'sceneshot_test'}, fail_stems=('a_test',))
    assert code == 1
    assert 'SUMMARY 1 passed, 1 failed, 1 timed out of 3' in out
    assert 'timed out (no verdict, NOT A RESULT): sceneshot_test.exe after 7200 s' in out
    n = ra.sb_counts(out)
    reasons, _ = ra.verdict(n, code, 'sbrun')
    assert n['failed'] == 1 and 'exit 1' in reasons


def test_builder_all_pass(monkeypatch, tmp_path, capsys):
    code, out = _builder_run(monkeypatch, tmp_path, capsys, set())
    assert code == 0 and 'build_scenebundle_tests: OK: 3 test program(s) passed' in out
    n = ra.sb_counts(out)
    assert n == {'passed': 3, 'failed': 0, 'skipped': 0, 'errors': 0, 'timeouts': []}


def test_sb_counts_old_builder_output():
    out = 'build_scenebundle_tests: FAIL x.exe: exit 1\nbuild_scenebundle_tests: FAILED: 1 failure(s) in 3 test program(s)\n'
    assert ra.sb_counts(out) == {'passed': 0, 'failed': 1, 'skipped': 0, 'errors': 0, 'timeouts': []}


def test_exit_4_without_timeouts_is_a_failure():
    reasons, _ = ra.verdict({'passed': 3, 'failed': 0, 'skipped': 0, 'errors': 0, 'timeouts': []}, 4, 'sbrun')
    assert 'exit 4' in reasons
    reasons, _ = ra.verdict({'passed': 3, 'failed': 0, 'skipped': 0, 'errors': 0}, 4, 'pytest')
    assert 'exit 4' in reasons


def test_finish_lines_and_exit(tmp_path):
    c = ra.Ctx(tmp_path, False, None)
    lines = []
    assert ra.finish(c, [('render-host', 'PASS'), ('scenebundle-programs', 'TIMEOUT')], 'plain', lines) == 4
    assert lines[-1].startswith('run_all: NO VERDICT: 1 of 2 suite(s) timed out (plain): scenebundle-programs')
    assert (tmp_path / 'summary.txt').read_text(encoding='utf-8').strip().endswith(lines[-1])
    lines = []
    assert ra.finish(c, [('render-host', 'FAIL'), ('scenebundle-programs', 'TIMEOUT')], 'plain', lines) == 1
    assert lines[-1] == ('run_all: FAILED: 1 of 2 suite(s) (plain): render-host; timed out (no verdict): '
                         'scenebundle-programs')
    lines = []
    assert ra.finish(c, [('render-host', 'PASS')], 'plain', lines) == 0
    assert lines[-1] == 'run_all: OK: 1 suite(s) passed (plain)'


# --- ticket 5271: a rule A run opens its own pid-bound priority window ------------------------------------------------

WHO = 'impl-t5271'
OTHER = 'other-t5271'
CLEAN_ENV = ('C5_SCENE_LIBRARY', 'C5_SCENE_ASSET_ROOT', 'C5_GAME_DIR', 'C5_JOB_CLASS', 'C5_WINDOW_WAIT_MIN',
             'C5_QUIETLOCK_OVERRIDE', 'C5_MEMORY_OVERRIDE')
NO_WINDOW_FLAGS = 0x08000000 if sys.platform == 'win32' else 0   # CREATE_NO_WINDOW


@pytest.fixture
def ql():
    """The quiet-lock tool run_all uses (run_all.QL), imported (its functions read the temporary lock folder each test
    names). An export carries no quiet lock (research/06 upstream-export.md section 31, ticket 5292): there, a tree
    without tracker/ and without the tool, the window tests skip naming it; in this repository a missing tool fails."""
    if not ra.QL.is_file() and not (REPO / 'tracker').is_dir():
        pytest.skip(f'needs the quiet-lock tool {ra.QL.relative_to(REPO).as_posix()}, which an export does not carry')
    return _load('quietlock_5271', ra.QL)


@pytest.fixture
def rig(tmp_path, monkeypatch):
    """A temporary lock folder (C5_QUIETLOCK_DIR), no memory floor, a stand-in EXE and game folder, no EXE build check:
    run_all.main() runs in this process with gated() stubbed."""
    lockdir = tmp_path / 'locks'
    monkeypatch.setenv('C5_QUIETLOCK_DIR', str(lockdir))
    monkeypatch.setenv('C5_HEAVY_MIN_FREE_COMMIT_GB', '0')
    for k in CLEAN_ENV:
        monkeypatch.delenv(k, raising=False)
    monkeypatch.setattr(ra, 'EXE_BUILD', tmp_path / 'no_exe_build.py')
    game = tmp_path / 'game'
    game.mkdir()
    exe = game / 'CivilizationV_DX11.exe'
    exe.write_bytes(b'MZ')
    out = tmp_path / 'out'
    return types.SimpleNamespace(lockdir=lockdir, out=out, tmp=tmp_path,
                                 base=['--out', str(out), '--exe', str(exe), '--game', str(game), '--who', WHO])


def _stub(ql, lockdir, seen, mode='pass'):
    """gated() for run_all.main(): records the open windows (who, pid, what) and run_blocking_windows(<the step's who>)
    at every step, then 'runs' the step: mode pass, fail (render-host fails), stop (a STOP file at the first build),
    raise (the first suite raises)."""
    def gated(c, who, what, argv, env, log, gate_wait_s):
        seen.append((what, [(w.get('who'), w.get('pid'), w.get('what')) for w in ql.windows(lockdir)],
                     [w.get('who') for w in ql.run_blocking_windows(who, lockdir)]))
        if mode == 'stop' and ' build ' in what:
            (c.out / 'STOP').write_text('5271 test\n', encoding='utf-8')
        if mode == 'raise' and ' suite ' in what:
            raise RuntimeError('5271 test: a suite raised')
        rc = 1 if (mode == 'fail' and ' suite render-host ' in what) else 0
        Path(log).write_text(('1 failed, 2 passed in 0.1s' if rc else '3 passed in 0.1s')
                             + '\nbuild_scenebundle_tests: SUMMARY 3 passed, 0 failed, 0 timed out\n', encoding='utf-8')
        return rc
    return gated


def _assert_own_window(seen):
    """Every step ran inside one window of WHO bound to this process (run_all's pid), and none held run_all's who."""
    assert seen
    for what, ws, blocking in seen:
        assert len(ws) == 1, (what, ws)
        who, pid, wwhat = ws[0]
        assert who == WHO and pid == os.getpid() and 'rule A' in wwhat, (what, ws)
        assert blocking == [], (what, blocking)


def test_rule_a_selection():
    assert ra.rule_a_selection([])
    assert ra.rule_a_selection(['offline-equals-live'])
    assert ra.rule_a_selection(['render-host', 'scenebundle-programs', 'scenebundle-py', 'offline-equals-live'])
    assert not ra.rule_a_selection(['cut-tap'])
    assert not ra.rule_a_selection(['render-host', 'cut-tap'])
    assert set(ra.RULE_A_SUITES) == {'offline-equals-live', 'render-host', 'scenebundle-programs', 'scenebundle-py'}


def test_window_options_parse():
    a = ra.parse_args(['--list'])
    assert a.no_window is False and a.window_minutes == ra.WINDOW_MINUTES >= 70
    a = ra.parse_args(['--list', '--no-window', '--window-minutes', '30'])
    assert a.no_window is True and a.window_minutes == 30


@pytest.mark.parametrize('mode,only,rc', [
    ('pass', [], 0),                                                     # no --only: all suites but unchanged-vs-main
    ('pass', ['render-host', 'offline-equals-live'], 0),                 # --only, rule A's suites only
    ('fail', ['render-host', 'scenebundle-py'], 1),
    ('stop', ['render-host'], 9),
])
def test_rule_a_run_opens_and_ends_its_window(ql, rig, monkeypatch, capsys, mode, only, rc):
    seen = []
    monkeypatch.setattr(ra, 'gated', _stub(ql, rig.lockdir, seen, mode))
    argv = rig.base + sum((['--only', s] for s in only), []) + ['--window-minutes', '45']
    assert ra.main(argv) == rc
    _assert_own_window(seen)
    if mode == 'stop':
        assert len(seen) == 1
    assert ql.windows(rig.lockdir) == []                                 # ended at the run's end
    out = capsys.readouterr().out
    assert sum('priority window opened' in ln for ln in out.splitlines()) == 1
    log = (rig.out / 'logs' / 'window.log').read_text(encoding='utf-8')
    assert 'opened' in log and 'ended' in log


def test_window_ended_after_an_exception(ql, rig, monkeypatch):
    seen = []
    monkeypatch.setattr(ra, 'gated', _stub(ql, rig.lockdir, seen, 'raise'))
    with pytest.raises(RuntimeError, match='5271 test'):
        ra.main(rig.base + ['--only', 'render-host'])
    _assert_own_window(seen)
    assert ql.windows(rig.lockdir) == []


def test_window_planned_length(ql, rig, monkeypatch):
    lengths = []

    def gated(c, who, what, argv, env, log, gate_wait_s):
        for w in ql.windows(rig.lockdir):
            lengths.append((datetime.fromisoformat(w['end']) - datetime.fromisoformat(w['start'])).total_seconds())
        Path(log).write_text('3 passed in 0.1s\n', encoding='utf-8')
        return 0
    monkeypatch.setattr(ra, 'gated', gated)
    assert ra.main(rig.base + ['--only', 'render-host', '--window-minutes', '45']) == 0
    assert lengths and all(abs(x - 45 * 60) < 1 for x in lengths)
    with pytest.raises(SystemExit):
        ra.parse_args(rig.base + ['--window-minutes', '0'])


@pytest.mark.parametrize('extra', [['--no-window', '--only', 'render-host'], ['--only', 'cut-tap'],
                                   ['--only', 'render-host', '--only', 'cut-tap']])
def test_no_window_and_other_selections_open_none(ql, rig, monkeypatch, capsys, extra):
    seen = []
    monkeypatch.setattr(ra, 'gated', _stub(ql, rig.lockdir, seen))
    assert ra.main(rig.base + extra) == 0
    assert seen and all(ws == [] for _, ws, _ in seen), seen
    assert 'priority window opened' not in capsys.readouterr().out


def test_copy_without_quietlock_opens_none_with_one_warning(ql, rig, monkeypatch, capsys):
    seen = []
    monkeypatch.setattr(ra, 'QL', rig.tmp / 'no-quietlock' / 'quietlock.py')
    monkeypatch.setattr(ra, 'gated', _stub(ql, rig.lockdir, seen))
    assert ra.main(rig.base + ['--only', 'render-host']) == 0
    assert seen and all(ws == [] for _, ws, _ in seen)
    lines = capsys.readouterr().out.splitlines()
    assert sum('quietlock.py not found' in ln for ln in lines) == 1
    assert [ln for ln in lines if 'priority window' in ln] == [ln for ln in lines if 'quietlock.py not found' in ln]


@pytest.mark.parametrize('bound', [True, False])
def test_same_who_window_of_another_process_is_left_alone(ql, rig, monkeypatch, capsys, bound):
    other_pid = os.getppid() if bound else None
    ql.window_announce(WHO, 'held by another 5271 process', WHO, minutes=30, lock_dir=rig.lockdir, pid=other_pid)
    seen = []
    monkeypatch.setattr(ra, 'gated', _stub(ql, rig.lockdir, seen))
    assert ra.main(rig.base + ['--only', 'render-host']) == 0
    assert seen and all([(w, p) for w, p, _ in ws] == [(WHO, other_pid)] for _, ws, _ in seen), seen
    left = [(w.get('who'), w.get('pid')) for w in ql.windows(rig.lockdir)]
    assert left == [(WHO, other_pid)]                                    # neither replaced nor ended
    out = capsys.readouterr().out
    assert sum('left alone' in ln for ln in out.splitlines()) == 1 and 'priority window opened' not in out


def test_window_failure_is_one_line_and_the_run_goes_on(ql, rig, monkeypatch, capsys):    # ql: needs the tool (5292)
    bad = rig.tmp / 'a-file-not-a-folder'
    bad.write_text('x', encoding='utf-8')
    monkeypatch.setenv('C5_QUIETLOCK_DIR', str(bad))                    # quietlock.py window cannot write there

    def gated(c, who, what, argv, env, log, gate_wait_s):
        Path(log).write_text('3 passed in 0.1s\n', encoding='utf-8')
        return 0
    monkeypatch.setattr(ra, 'gated', gated)
    assert ra.main(rig.base + ['--only', 'render-host']) == 0
    lines = capsys.readouterr().out.splitlines()
    assert sum('priority window not opened' in ln for ln in lines) == 1
    assert lines[-1] == 'run_all: OK: 1 suite(s) passed (plain)'


# run_all in a process of its own (the window is bound to its pid; this test process is then neither it nor its
# descendant, so another owner's view of the window is the real one)
CHILD = r'''
import importlib.util, os, subprocess, sys, time
from pathlib import Path
ra_path, tmp, who = sys.argv[1], Path(sys.argv[2]), sys.argv[3]
spec = importlib.util.spec_from_file_location('run_all_5271_child', ra_path)
ra = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ra)
ra.EXE_BUILD = tmp / 'no_exe_build.py'
real_gated = ra.gated
calls = []
def gated(c, who_, what, argv, env, log, gate_wait_s):
    calls.append(what)
    if len(calls) == 1:
        # run_all's own gated child through the real `quietlock.py run --who <its who>` (same who)
        rc_own = real_gated(c, who_, '5271 test own child', [sys.executable, '-I', '-c', 'print(1)'], env,
                            tmp / 'own_child.log', 0)
        # a child of run_all under another owner's name (5210's ancestor rule)
        r = subprocess.run([sys.executable, '-I', str(ra.QL), 'run', '--who', 'anc-t5271', '--what', '5271 test',
                            '--window-wait', '0', '--', sys.executable, '-I', '-c', 'print(1)'], env=env,
                           capture_output=True, text=True, errors='replace')
        (tmp / 'child_rcs.txt').write_text('%d %d\n%s%s' % (rc_own, r.returncode, r.stdout, r.stderr), encoding='utf-8')
        (tmp / 'ready').write_text(str(os.getpid()), encoding='utf-8')
        t_end = time.time() + 300
        while not (tmp / 'go').exists() and time.time() < t_end:
            time.sleep(0.2)
    with open(log, 'w', encoding='utf-8') as f:
        f.write('3 passed in 0.1s\n')
    return 0
ra.gated = gated
sys.exit(ra.main(sys.argv[4:]))
'''


def _start_child(rig):
    script = rig.tmp / 'child_5271.py'
    script.write_text(CHILD, encoding='utf-8')
    env = dict(os.environ)
    for k in CLEAN_ENV:
        env.pop(k, None)
    p = subprocess.Popen([sys.executable, '-I', str(script), str(HERE / 'run_all.py'), str(rig.tmp), WHO]
                         + rig.base + ['--only', 'render-host'], env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True, errors='replace', creationflags=NO_WINDOW_FLAGS)
    t_end = time.time() + 300
    while not (rig.tmp / 'ready').exists() and p.poll() is None and time.time() < t_end:
        time.sleep(0.2)
    if not (rig.tmp / 'ready').exists():
        p.kill()
        pytest.fail('run_all child did not reach its first step: ' + (p.communicate()[0] or '')[-2000:])
    return p


def test_window_holds_other_owners_not_run_alls_own(ql, rig):
    p = _start_child(rig)
    try:
        ws = ql.windows(rig.lockdir)
        assert [(w.get('who'), w.get('pid')) for w in ws] == [(WHO, p.pid)]          # bound to run_all's pid
        assert [w.get('who') for w in ql.run_blocking_windows(OTHER, rig.lockdir)] == [WHO]
        assert ql.run_blocking_windows(WHO, rig.lockdir) == []
        own, anc = (rig.tmp / 'child_rcs.txt').read_text(encoding='utf-8').split()[:2]
        assert (own, anc) == ('0', '0')            # run_all's own gated child and a descendant under another name ran
        r = subprocess.run([sys.executable, '-I', str(ra.QL), 'run', '--who', OTHER, '--what', '5271 test other',
                            '--window-wait', '0', '--', sys.executable, '-I', '-c', 'print(1)'], capture_output=True,
                           text=True, errors='replace', creationflags=NO_WINDOW_FLAGS)
        assert r.returncode == 2 and 'refused, command not started' in r.stdout + r.stderr and WHO in r.stdout + r.stderr
    finally:
        (rig.tmp / 'go').write_text('', encoding='utf-8')
        out = p.communicate(timeout=300)[0]
    assert p.returncode == 0, out[-2000:]
    assert ql.windows(rig.lockdir) == []


def test_killed_run_all_window_closes_by_its_pid(ql, rig):
    p = _start_child(rig)
    try:
        assert [(w.get('who'), w.get('pid')) for w in ql.windows(rig.lockdir)] == [(WHO, p.pid)]
    finally:
        p.kill()                                   # this test's own child, waiting in its stub (no children of its own)
        p.communicate(timeout=60)
    assert ql.windows(rig.lockdir) == []
    assert ql.run_blocking_windows(OTHER, rig.lockdir) == []


if __name__ == '__main__':
    sys.exit(pytest.main([__file__, '-q']))
