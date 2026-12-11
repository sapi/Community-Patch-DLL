"""Ticket 5252: the unit test of the save stream's read-ahead (server/src/remote/srv_save_readahead.cpp).

    python -I server/tests/readahead/run_readahead_test.py --out DIR [--asan]

Builds server/tests/readahead/test_readahead.cpp with the module (clang-cl x64, /W3 /WX as the server's own code) and
runs it: key off (one pull per DLL read, no search), bound found with the search inline and on its own thread (blocks,
the same bytes, the engine stream never read past the body), a file differing at byte k (dropped there; also before the
search answered), a file longer than the stream (the engine's throw in a block: the residual case), a file shorter than
the stream (dropped at its end), no file (exact pulls), a session reused across calls, a session's read going back, a
load under 4096 bytes.
--asan: the same program under MSVC /fsanitize=address (x64) after a canary is caught; every case again, no report.
Exit 0 when every check passes, 1 when one fails, 2 on a set-up error. DIR must be outside the repository.
Needs only exported files (ticket 5293): the toolchain from proxy/gen/toolchain.py, check() and vcvarsall here, so it
runs the same in this repository and in the exported 64bit/ folder (proxy/tools/test_proxy_rt.py is not exported).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
MOD = REPO / 'server' / 'src' / 'remote'
sys.path.insert(0, str(REPO / 'proxy' / 'gen'))
import toolchain as tc  # noqa: E402  (clang-cl and its x64 environment, as proxy/tools/test_proxy_rt.py uses it)

VCVARSALL = Path(r'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat')
RESULTS = []
VERBOSE = False

NOWIN = 0x08000000
CANARY = ('#include <stdio.h>\n#include <stdlib.h>\nint main() { char* volatile p = (char*)malloc(16); p[16] = 1; '
          'printf("canary NOT caught\\n"); free(p); return 0; }\n')
MIN_CASES = 40
SOURCES = [HERE / 'test_readahead.cpp', MOD / 'srv_save_readahead.cpp']


def check(name, ok, detail=''):
    """test_proxy_rt.check's output: 'ok   name' or 'FAIL name  [detail]' (the detail also with -v)."""
    detail = detail if isinstance(detail, str) else repr(detail)
    RESULTS.append((name, bool(ok)))
    print(('ok   ' if ok else 'FAIL ') + name + (('  [' + detail + ']') if (detail and (VERBOSE or not ok)) else ''))
    return ok


def vcvars_env(arch):
    """The environment vcvarsall.bat ARCH sets (test_proxy_rt.vcvars_env), or None when it fails."""
    out = subprocess.run('call "%s" %s >nul && set' % (VCVARSALL, arch), shell=True, capture_output=True, text=True,
                         env=dict(os.environ, VSCMD_SKIP_SENDTELEMETRY='1'))
    if out.returncode:
        return None
    return {k: v for k, sep, v in (ln.partition('=') for ln in out.stdout.splitlines()) if sep and k}


def run_cases(exe, tag, env=None):
    cp = subprocess.run([str(exe)], capture_output=True, text=True, errors='replace', env=env, creationflags=NOWIN,
                        timeout=300, cwd=str(exe.parent))
    (exe.parent / ('%s-output.txt' % tag)).write_text(cp.stdout + cp.stderr, encoding='utf-8')
    fails = [x for x in cp.stdout.splitlines() if x.startswith('FAIL ')]
    for x in fails:
        check('%s %s' % (tag, x[5:].split(' -- ')[0]), False, x)
    m = re.search(r'^RESULT (\d+)/(\d+)', cp.stdout, re.M)
    check('%s: the program ran every case and exited 0 (%s)' % (tag, m.group(0) if m else 'no RESULT line'),
          cp.returncode == 0 and m is not None and m.group(1) == m.group(2) and int(m.group(2)) >= MIN_CASES,
          'exit %s; %s' % (cp.returncode, (cp.stdout + cp.stderr)[-1500:]))
    return cp


def unit(out):
    b = out / 'clang'
    b.mkdir(parents=True, exist_ok=True)
    exe = b / 'test_readahead.exe'
    cp = tc.run_in_env('x64', [tc.CLANG, '-m64', '/MD', '/O2', '/Zi', '/EHsc', '/std:c++14', '/W3', '/WX',
                               '/D_CRT_SECURE_NO_WARNINGS', '-fuse-ld=lld', '/I' + str(MOD)] +
                       [str(s) for s in SOURCES] + ['/Fe' + str(exe), '/link', 'kernel32.lib'], cwd=str(b))
    if check('unit: test_readahead.cpp + srv_save_readahead.cpp build (clang-cl x64, /W3 /WX)',
             cp.returncode == 0 and exe.exists(), (cp.stdout + cp.stderr)[-2000:]):
        run_cases(exe, 'clang')


def unit_asan(out):
    env = vcvars_env('x64')
    if not check('asan: vcvarsall x64', env is not None):
        return
    cl = shutil.which('cl', path=env.get('PATH', env.get('Path', '')))
    if not check('asan: cl.exe found', cl is not None):
        return
    d = out / 'asan'
    d.mkdir(parents=True, exist_ok=True)
    (d / 'canary.cpp').write_text(CANARY, encoding='ascii')
    for exe, srcs, fl in (('canary.exe', [d / 'canary.cpp'], ['/nologo', '/Zi', '/Od', '/fsanitize=address']),
                          ('test_readahead.exe', SOURCES,
                           ['/nologo', '/EHsc', '/W3', '/WX', '/Zi', '/Oy-', '/std:c++14', '/fsanitize=address',
                            '/D_CRT_SECURE_NO_WARNINGS', '/I' + str(MOD)])):
        cp = subprocess.run([cl] + fl + [str(x) for x in srcs] + ['/Fe' + str(d / exe), '/Fo' + str(d) + '\\',
                                                                  '/Fd' + str(d / (exe + '.pdb')), '/link',
                                                                  'kernel32.lib'],
                            cwd=str(d), env=env, capture_output=True, text=True, errors='replace')
        if not check('asan: %s compiled with MSVC /fsanitize=address (x64)' % exe, cp.returncode == 0,
                     (cp.stdout + cp.stderr)[-2000:]):
            return
    cp = subprocess.run([str(d / 'canary.exe')], capture_output=True, text=True, errors='replace', env=env,
                        creationflags=NOWIN, timeout=60)
    check("asan (negative): the canary's heap-buffer-overflow is reported (ASan active)",
          cp.returncode != 0 and 'heap-buffer-overflow' in cp.stdout + cp.stderr, (cp.stdout + cp.stderr)[-600:])
    cp = run_cases(d / 'test_readahead.exe', 'asan', env)
    check('asan: no AddressSanitizer report', 'AddressSanitizer' not in cp.stdout + cp.stderr,
          (cp.stdout + cp.stderr)[-1500:])


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--asan', action='store_true')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    global VERBOSE
    VERBOSE = a.v
    out = a.out.resolve()
    if REPO in out.parents or out == REPO:
        print('run_readahead_test: --out must be outside the repository')
        return 2
    out.mkdir(parents=True, exist_ok=True)
    unit(out)
    if a.asan:
        unit_asan(out)
    bad = [nm for nm, ok in RESULTS if not ok]
    print('run_readahead_test: %d/%d checks passed' % (len(RESULTS) - len(bad), len(RESULTS)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
