"""Ticket 5469 (5462's fix): hermetic tests of the reply body of a DLL Lua call (server/src/remote/srv_lua_result.cpp;
research/03-dll-engine-boundary/upstream-lua-fixes.md section 22).

    python -I -X utf8 server/tests/remote/lua_result/test_lua_result.py --out DIR --stubs STUBS --src SRC [--asan] [-v]

STUBS: a tools/x64-dll/build_all.py --out folder's stubs/ (lua51_x64.lib and .dll); SRC: the DLL fork source at the
pin (its ThirdPartyLibs/Lua51/include). Both as in runbook 2.10 (C:/c5-64bit-work/keep/pins-5.5/...).
The unit: result_unit.cpp + srv_lua_result.cpp + ipc/src/marshal.cpp, clang-cl x64 /W3 /WX /O2 as the server's own
code, linked with lua51_x64. Its encoder models the server's EncodeValue for a DLL list result; the rows are shaped as
Player:GetTradeRoutesAvailable()'s. Cases:
  bound     the result bound is above kLuaMaxBytes (4 MiB, arguments unchanged) and holds six times the 5,794 rows
  rows5794  22.2's 90-city list (5,794 rows, about 5 MB, over the old 4 MiB): arrives whole, every field equal
  rows4252  22.2's 70-city list (under 4 MiB): arrives whole (it did before the fix too)
  over      a result over the result bound: never a nil; the reply is a Lua error naming the function, its size and
            the bound, and the other results are not written
  oversmall the same under a 256 KiB bound, another function's name
  edge      a table of exactly the bound crosses; one byte over is refused; no name -> "a DLL Lua function"
  mixed     nil, booleans, a number, a string, a table, an instance: every result in order, each equal
  none      no result: status 0, count 0
  (negative) an unknown case exits 2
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

SRCS = [HERE / 'result_unit.cpp', REPO / 'server' / 'src' / 'remote' / 'srv_lua_result.cpp',
        REPO / 'ipc' / 'src' / 'marshal.cpp']
INCS = [REPO / 'server' / 'src', REPO / 'server' / 'src' / 'remote', REPO / 'proxy' / 'include', REPO / 'ipc' / 'include']
CASES = ['bound', 'rows5794', 'rows4252', 'over', 'oversmall', 'edge', 'mixed', 'none']
check = rt.check
DESKS = {}


def desk():
    return DESKS.setdefault('d', rt.desktops.HiddenDesktop('C5T5469'))


def build_clang(out, stubs, src):
    out = Path(out)
    out.parent.mkdir(parents=True, exist_ok=True)
    cp = rt.tc.run_in_env('x64', [rt.tc.CLANG, '-m64', '/MD', '/O2', '/Zi', '/EHsc', '/std:c++14', '/W3', '/WX',
                                  '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', '-fuse-ld=lld'] +
                          ['/I' + str(i) for i in INCS] +
                          ['/I' + str(src / 'ThirdPartyLibs' / 'Lua51' / 'include')] +
                          [str(s) for s in SRCS] + ['/Fe' + str(out), str(stubs / 'lua51_x64.lib')],
                          cwd=str(out.parent))
    if cp.returncode == 0 and out.exists():
        shutil.copy2(stubs / 'lua51_x64.dll', out.parent / 'lua51_x64.dll')
    return cp.returncode == 0 and out.exists(), cp.stdout + cp.stderr


def run(exe, case, tag, env=None):
    out = Path(exe).parent / ('%s-%s.txt' % (tag, case))
    p = rt.OnDesktop(desk().name, [str(exe), case], dict(env or os.environ), out, cwd=Path(exe).parent)
    p.wait(600)
    rc = p.code & 0xFFFFFFFF if p.code is not None else None
    return rc, rt.text(out)


def summary(out, case):
    m = re.search(r'^RESULT case=%s checks=(\d+) failed=(\d+)$' % re.escape(case), out, re.M)
    return (int(m.group(1)), int(m.group(2))) if m else None


def cases(exe, tag, env=None):
    t = tag + ': '
    for case in CASES:
        rc, out = run(exe, case, tag, env)
        s = summary(out, case)
        fails = re.findall(r'^FAIL (.*)$', out, re.M)
        lines = [ln for ln in out.splitlines() if ln.startswith('RESULT ') and 'case=' not in ln]
        check(t + '%s: %s' % (case, '; '.join(lines)[:600] or 'no result line'),
              rc == 0 and s is not None and s[0] > 0 and s[1] == 0,
              'rc=%s failed checks: %s\n%s' % (rc, ' | '.join(fails), out[-1500:]))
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
    flags = ['/nologo', '/EHsc', '/W3', '/Zi', '/Oy-', '/O2', '/MD', '/std:c++14', '/fsanitize=address',
             '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS'] + ['/I' + str(i) for i in INCS] + \
            ['/I' + str(src / 'ThirdPartyLibs' / 'Lua51' / 'include')]
    for exe, srcs, fl, libs in (('canary.exe', [d / 'canary.cpp'], ['/nologo', '/Zi', '/Od', '/fsanitize=address'], []),
                                ('result_unit.exe', SRCS, flags, [str(stubs / 'lua51_x64.lib')])):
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
    cases(d / 'result_unit.exe', 'asan', env)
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
            unit = s / 'clang' / 'result_unit.exe'
            ok, txt = build_clang(unit, stubs, src)
            if check('build: result_unit.cpp + srv_lua_result.cpp + marshal.cpp (clang-cl x64, /W3 /WX /O2)', ok,
                     txt[-2000:]):
                cases(unit, 'clang')
                if a.asan:
                    test_asan(s, stubs, src)
    finally:
        for dk in DESKS.values():
            dk.close()
    bad = [nm for nm, ok in rt.RESULTS if not ok]
    print('test_lua_result: %d/%d checks passed' % (len(rt.RESULTS) - len(bad), len(rt.RESULTS)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
