"""Ticket 5242 (fork #18): hermetic tests of the server's kRt_LuaSweep loop (server/src/remote/srv_lua_sweep.cpp;
research/08-performance/yield-icons-scroll.md section 8).

    python -I -X utf8 server/tests/remote/lua_sweep/test_lua_sweep.py --out DIR --stubs STUBS --src SRC [--asan] [-v]

STUBS: a tools/x64-dll/build_all.py --out folder's stubs/ (lua51_x64.lib and .dll); SRC: the DLL fork source at the
pin (its ThirdPartyLibs/Lua51/include). The unit: sweep_unit.cpp + srv_lua_sweep.cpp, clang-cl x64 /W3 /WX /O2 as the
server's own code, linked with lua51_x64. Its stand-in for Plot.CalculateYield is a C function (self, y, display).
Cases:
  check    the request's shape: k among the arguments, 1..64 values, each an integer 0..63; every other shape refused
  basic    the 17 yields of a plot: 17 calls in the order of the values, each reply what the same call alone gives
           (results, no results, two results, a Lua error in one value that leaves the others), the swept argument's
           placeholder and the rest of the stack untouched, every reply seen at the entry top
  first    the swept argument is the first one (math.max(y, 3))
  refused  (negative) relative indexes or arguments past the top: nothing runs, the stack as it was
  rounds   2,000 sweeps of 64 values: the stack never grows
  values   the proxy's half: proxy/tools/rt_tests/sweep_values_unit.cpp (clang-cl -m32 as the proxy, /W3 /WX) over
           vp_wire.h's value set: integers 0..63 only; a sweep starts on a miss of the set's smallest value once two
           values are known, never for a value asked alone; the values in ascending order
--asan: the cases once more with an MSVC /fsanitize=address build (x64) after a canary is caught; no ASan report.
Every program runs on a hidden desktop (COMMON rule 14). Exit 0 when every check passes. Outputs only under --out.
Start it through perf/quietlock/quietlock.py run.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
sys.path.insert(0, str(REPO / 'proxy' / 'tools'))
import test_proxy_rt as rt  # noqa: E402  (toolchain, hidden desktops, vcvarsall, check)

SRCS = [HERE / 'sweep_unit.cpp', REPO / 'server' / 'src' / 'remote' / 'srv_lua_sweep.cpp']
check = rt.check
DESKS = {}


def desk():
    return DESKS.setdefault('d', rt.desktops.HiddenDesktop('C5T5242'))


def build_clang(out, stubs, src):
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    cp = rt.tc.run_in_env('x64', [rt.tc.CLANG, '-m64', '/MD', '/O2', '/Zi', '/EHsc', '/std:c++14', '/W3', '/WX',
                                  '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', '-fuse-ld=lld',
                                  '/I' + str(REPO / 'server' / 'src'),
                                  '/I' + str(src / 'ThirdPartyLibs' / 'Lua51' / 'include')] +
                          [str(s) for s in SRCS] + ['/Fe' + str(out), str(stubs / 'lua51_x64.lib')],
                          cwd=str(out.parent))
    if cp.returncode == 0 and out.exists():
        shutil.copy2(stubs / 'lua51_x64.dll', out.parent / 'lua51_x64.dll')
    return cp.returncode == 0 and out.exists(), cp.stdout + cp.stderr


def build_values(out):
    """The proxy's half (x86, the proxy's toolchain): vp_wire.h's value set."""
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    cp = rt.tc.run_in_env('x86', [rt.tc.CLANG, '-m32', '/MT', '/O2', '/EHsc', '/W3', '/WX', '-fuse-ld=lld',
                                  '/I' + str(REPO / 'proxy' / 'include'),
                                  str(REPO / 'proxy' / 'tools' / 'rt_tests' / 'sweep_values_unit.cpp'), '/Fe' + str(out)],
                          cwd=str(out.parent))
    return cp.returncode == 0 and out.exists(), cp.stdout + cp.stderr


def run(exe, case, tag, env=None):
    out = Path(exe).parent / ('%s-%s.txt' % (tag, case))
    p = rt.OnDesktop(desk().name, [str(exe), case], dict(env or os.environ), out, cwd=Path(exe).parent)
    p.wait(300)
    rc = p.code & 0xFFFFFFFF if p.code is not None else None
    return rc, rt.text(out)


def res(out, key):
    m = re.search(r'^RESULT %s(?: (.*))?$' % re.escape(key), out, re.M)
    return (m.group(1) or '').strip() if m else None


def expected_reply(y):
    """The stand-in's answer for yield y with self.base 7 and display true."""
    if y == 3:
        return 'err:'
    if y == 5:
        return 'ok:'
    if y == 6:
        return 'ok:713,six'
    return 'ok:%d' % (700 + 2 * y + 1)


def cases(exe, tag, env=None):
    t = tag + ': '
    rc, out = run(exe, 'check', tag, env)
    want = {'ok': 'accepted', 'k-out': 'refused', 'm-zero': 'refused', 'm-max': 'accepted', 'm-over': 'refused',
            'fraction': 'refused', 'negative': 'refused', 'too-big': 'refused', 'no-args': 'refused'}
    got = {k: res(out, k) for k in want}
    check(t + 'check: k among the arguments, 1..64 values, integers 0..63 accepted; k past the arguments, no value, '
          '65 values, a fraction, -1, 64 and no arguments refused', rc == 0 and got == want, 'rc=%s %s' % (rc, got))

    rc, out = run(exe, 'basic', tag, env)
    replies = [res(out, 'reply %d' % i) for i in range(17)]
    exp = [expected_reply(y) for y in range(17)]
    match = all(r is not None and (r == e if e != 'err:' else r.startswith('err:') and 'stand-in refuses yield 3' in r)
                for r, e in zip(replies, exp))
    top = (res(out, 'top') or '').split()
    check(t + 'basic: 17 values -> 17 calls in order 0..16, 17 replies (a value, none, two, one Lua error that leaves '
          'the other 16), each the same as the call alone, seen at the entry top; the stack (marker, the swept '
          'argument\'s placeholder 99) untouched',
          rc == 0 and res(out, 'ran') == '1' and res(out, 'calls') == '17' and res(out, 'replies') == '17' and match
          and len(top) == 2 and top[0] == top[1] and res(out, 'marker') == 'marker' and res(out, 'placeholder') == '99'
          and res(out, 'order') == ','.join(str(i) for i in range(17)) and res(out, 'same-as-single') == '17'
          and res(out, 'bases') == '1' and res(out, 'indexes') == '1', 'rc=%s %s' % (rc, out[-1500:]))

    rc, out = run(exe, 'first', tag, env)
    check(t + 'first: the swept argument may be the first (math.max(y, 3) for y = 0..5)',
          rc == 0 and res(out, 'ran') == '1' and res(out, 'first') == 'ok:3 ok:3 ok:3 ok:3 ok:4 ok:5'
          and res(out, 'top') == '4', 'rc=%s %s' % (rc, out[-600:]))

    rc, out = run(exe, 'refused', tag, env)
    m = re.search(r'^RESULT calls (\d+) replies (\d+) top (\d+) (\d+)$', out, re.M)
    check(t + 'refused (negative): a relative function or argument index, or arguments past the top: false, nothing '
          'called, the stack as it was', rc == 0 and res(out, 'refused') == '0 0 0' and m is not None
          and m.group(1) == '0' and m.group(2) == '0' and m.group(3) == m.group(4), 'rc=%s %s' % (rc, out[-600:]))

    rc, out = run(exe, 'rounds', tag, env)
    check(t + 'rounds: 2,000 sweeps of 64 values, the stack never grows (128,000 calls)',
          rc == 0 and res(out, 'rounds-bad') == '0 calls 128000', 'rc=%s %s' % (rc, out[-600:]))

    rc, out = run(exe, 'nosuchcase', tag, env)
    check(t + 'an unknown case (negative): exit 2', rc == 2, 'rc=%s' % rc)


def test_asan(s, stubs, src):
    env = rt.vcvars_env('x64')
    if not check('asan: vcvarsall x64', env is not None):
        return
    cl = shutil.which('cl', path=env.get('PATH', env.get('Path', '')))
    if not check('asan: cl.exe found', cl is not None):
        return
    d = s / 'asan-build'
    d.mkdir(parents=True, exist_ok=True)
    (d / 'canary.cpp').write_text('#include <stdio.h>\n#include <stdlib.h>\nint main() { char* volatile p = (char*)malloc(16);'
                                  ' p[16] = 1; printf("canary NOT caught\\n"); free(p); return 0; }\n', encoding='ascii')
    flags = ['/nologo', '/EHsc', '/W3', '/Zi', '/Oy-', '/O2', '/MD', '/fsanitize=address', '/DWIN32_LEAN_AND_MEAN',
             '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', '/I' + str(REPO / 'server' / 'src'),
             '/I' + str(src / 'ThirdPartyLibs' / 'Lua51' / 'include')]
    for exe, srcs, fl, libs in (('canary.exe', [d / 'canary.cpp'], ['/nologo', '/Zi', '/Od', '/fsanitize=address'], []),
                                ('sweep_unit.exe', SRCS, flags, [str(stubs / 'lua51_x64.lib')])):
        cp = subprocess.run([cl] + fl + [str(x) for x in srcs] + ['/Fe' + str(d / exe), '/Fo' + str(d) + '\\',
                                                                  '/Fd' + str(d / (exe + '.pdb'))] + libs,
                            cwd=str(d), env=env, capture_output=True, text=True, errors='replace')
        if not check('asan: %s compiled with MSVC /fsanitize=address (x64)' % exe, cp.returncode == 0,
                     (cp.stdout + cp.stderr)[-2000:]):
            return
    shutil.copy2(stubs / 'lua51_x64.dll', d / 'lua51_x64.dll')
    rc, out = run(d / 'canary.exe', 'canary', 'asan', env)
    check('asan (negative): the canary\'s heap-buffer-overflow is reported (ASan active)',
          rc != 0 and 'heap-buffer-overflow' in out, out[-600:])
    first = len(rt.RESULTS)
    cases(d / 'sweep_unit.exe', 'asan', env)
    reports = [p for p in d.glob('asan-*.txt') if 'AddressSanitizer' in rt.text(p) and p.name != 'asan-canary.txt']
    check('asan: no AddressSanitizer report in any run of the ASan build (%d checks above)'
          % (len(rt.RESULTS) - first), not reports, ', '.join(str(p) for p in reports[:5]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--stubs', type=Path, required=True, help='a build_all.py --out folder\'s stubs/ (lua51_x64.lib/.dll)')
    ap.add_argument('--src', type=Path, required=True, help='the DLL fork source (ThirdPartyLibs/Lua51/include)')
    ap.add_argument('--asan', action='store_true')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    rt.VERBOSE = a.v
    s = a.out.resolve()
    shutil.rmtree(s, ignore_errors=True)
    s.mkdir(parents=True)
    stubs, src = a.stubs.resolve(), a.src.resolve()
    try:
        if check('inputs: %s has lua51_x64.lib and .dll, %s has the Lua headers' % (stubs, src),
                 (stubs / 'lua51_x64.lib').exists() and (stubs / 'lua51_x64.dll').exists() and
                 (src / 'ThirdPartyLibs' / 'Lua51' / 'include' / 'lua.h').exists()):
            vexe = s / 'values' / 'sweep_values_unit.exe'
            ok, txt = build_values(vexe)
            if check('build: proxy/tools/rt_tests/sweep_values_unit.cpp (clang-cl -m32, /W3 /WX)', ok, txt[-2000:]):
                rc, out = run(vexe, 'values', 'x86')
                m = re.search(r'sweep_values_unit: (\d+)/(\d+) checks passed', out)
                check('values: the proxy\'s value set (%s)' % (m.group(0) if m else 'no summary'),
                      rc == 0 and m is not None and m.group(1) == m.group(2), out[-1500:])
            unit = s / 'clang' / 'sweep_unit.exe'
            ok, txt = build_clang(unit, stubs, src)
            if check('build: sweep_unit.cpp + srv_lua_sweep.cpp (clang-cl x64, /W3 /WX /O2)', ok, txt[-2000:]):
                cases(unit, 'clang')
                if a.asan:
                    test_asan(s, stubs, src)
    finally:
        for dk in DESKS.values():
            dk.close()
    bad = [nm for nm, ok in rt.RESULTS if not ok]
    print('test_lua_sweep: %d/%d checks passed' % (len(rt.RESULTS) - len(bad), len(rt.RESULTS)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
