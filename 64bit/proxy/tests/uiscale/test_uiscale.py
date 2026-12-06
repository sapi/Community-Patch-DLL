"""Offline test of the proxy's interface size (research/05-graphics-composition/plan-ui-scale-option.md stage 3):
proxy/src/proxy_uiscale.cpp with options/src/vp64_options.cpp, driven by uiscale_test.cpp, and the VP64UIScale Lua
table (proxy/src/proxy_uiscale_lua.cpp, stage 4) against stock Lua 5.1.4 built from source (tools/x64-dll/lua51/fetch.py:
the verified tarball of deps/third-party.lock, never committed), driven by uiscale_lua_test.cpp. Nothing is played; no
game is started; nothing of the EXE is read. Written after proxy/tests/options_boot/test_options_boot.py and
proxy/tests/ui_bridge/test_ui_bridge.py.

    python -I proxy/tests/uiscale/test_uiscale.py --scratch <empty or new dir> [--no-asan] [--lua-tarball PATH] [-v]

1. proxy    both programs built with the proxy's toolchain (clang-cl -m32, VC9 headers, /MT), run, then run with
            --expect-fail (each program's own failure path: exit 1, one more FAIL line, the summary one short).
2. asan     the same programs under MSVC /fsanitize=address (x86), with a canary that must be caught (COMMON rule 9),
            under shell/tools/memcap.py.
Exit code 0 when every check passes. Outputs only under --scratch. Python 3 standard library only.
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
sys.path.insert(0, str(REPO / 'proxy' / 'gen'))
sys.path.insert(0, str(REPO / 'tools' / 'x64-dll' / 'lua51'))
import toolchain as tc  # noqa: E402
import fetch  # noqa: E402

SRC = REPO / 'proxy' / 'src'
COMMON = REPO / 'shell' / 'common'
OPT_INC = REPO / 'options' / 'include'
CORE = [SRC / 'proxy_uiscale.cpp', REPO / 'options' / 'src' / 'vp64_options.cpp']
INCLUDES = ['/I' + str(SRC), '/I' + str(COMMON), '/I' + str(OPT_INC)]
LUA_SKIP = {'lua.c', 'luac.c', 'print.c'}


def programs(lua_src):
    """(name, sources, includes) of each test program; the Lua one only with a Lua source tree."""
    out = [('uiscale_test', [HERE / 'uiscale_test.cpp'] + CORE, INCLUDES)]
    if lua_src:
        out.append(('uiscale_lua_test', [HERE / 'uiscale_lua_test.cpp', SRC / 'proxy_uiscale_lua.cpp'] + CORE +
                    sorted(p for p in lua_src.glob('*.c') if p.name not in LUA_SKIP), INCLUDES + ['/I' + str(lua_src)]))
    return out
VCVARSALL = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat")
RESULTS = []
VERBOSE = False


def check(name, ok, detail=''):
    RESULTS.append((name, bool(ok)))
    print(('ok   ' if ok else 'FAIL ') + name + (('  [' + detail + ']') if (detail and (VERBOSE or not ok)) else ''))
    return ok


def run_unit(argv, label, cwd, scratch, env=None, expect_fail=False, name='uiscale_test'):
    args = [str(a) for a in argv] + [str(scratch)] + (['--expect-fail'] if expect_fail else []) + (['-v'] if VERBOSE else [])
    cp = subprocess.run(args, capture_output=True, text=True, errors='replace', cwd=str(cwd), env=env, timeout=600)
    out = cp.stdout + cp.stderr
    m = re.search(name + r': (\d+)/(\d+) checks passed', out)
    if expect_fail:
        return check('%s (negative, --expect-fail): exit code 1, one more FAIL line, the summary one short' % label,
                     cp.returncode == 1 and m and int(m.group(2)) - int(m.group(1)) == 1 and
                     out.count('FAIL the deliberate failure') == 1, 'exit %d; %s' % (cp.returncode, out[-1500:]))
    for ln in out.splitlines():
        if ln.startswith('FAIL') or VERBOSE:
            print('    ' + ln)
    return check('%s: %s' % (label, m.group(0) if m else 'no summary line (exit %d)' % cp.returncode),
                 cp.returncode == 0 and m and m.group(1) == m.group(2) and 'AddressSanitizer' not in out, out[-2000:])


def test_proxy(s, lua_src):
    for name, srcs, incs in programs(lua_src):
        d = s / 'proxy' / name
        d.mkdir(parents=True, exist_ok=True)
        exe = d / (name + '.exe')
        cp = tc.run_in_env('x86', [tc.CLANG, '-m32', '/MT', '/O2', '/EHsc', '-Wno-everything', '-fuse-ld=lld'] + incs +
                           [str(x) for x in srcs] + ['/Fe' + str(exe)], cwd=str(d))
        if not check('%s, proxy toolchain: built (clang-cl -m32, VC9 headers)' % name, cp.returncode == 0 and exe.exists(),
                     (cp.stdout + cp.stderr)[-3000:]):
            continue
        run_unit([exe], name + ', proxy toolchain', d, s / ('run-' + name), name=name)
        run_unit([exe], name + ', proxy toolchain', d, s / ('run-x-' + name), expect_fail=True, name=name)


def vcvars_env(arch):
    out = subprocess.run('call "%s" %s >nul && set' % (VCVARSALL, arch), shell=True, capture_output=True, text=True,
                         env=dict(os.environ, VSCMD_SKIP_SENDTELEMETRY='1'))
    if out.returncode:
        return None
    env = {}
    for line in out.stdout.splitlines():
        k, sep, v = line.partition('=')
        if sep and k:
            env[k] = v
    return env


def test_asan(s, lua_src):
    env = vcvars_env('x86')
    if not check('asan: vcvarsall x86', env is not None):
        return
    cl = shutil.which('cl', path=env.get('PATH', env.get('Path', '')))
    if not check('asan: cl.exe found', cl is not None):
        return
    d = s / 'asan'
    d.mkdir(parents=True, exist_ok=True)
    (d / 'canary.cpp').write_text('#include <stdio.h>\n#include <stdlib.h>\nint main() { char* volatile p = (char*)malloc(16);'
                                  ' p[16] = 1; printf("canary NOT caught\\n"); free(p); return 0; }\n', encoding='ascii')
    cp = subprocess.run([cl, '/nologo', '/Zi', '/Od', '/fsanitize=address', str(d / 'canary.cpp'), '/Fe' + str(d / 'canary.exe'),
                         '/Fo' + str(d) + '\\', '/Fd' + str(d / 'canary.pdb')], cwd=str(d), env=env, capture_output=True,
                        text=True, errors='replace')
    if not check('asan: canary.exe compiled with MSVC /fsanitize=address', cp.returncode == 0, (cp.stdout + cp.stderr)[-2000:]):
        return
    memcap = [sys.executable, '-I', str(REPO / 'shell' / 'tools' / 'memcap.py'), '--mb', '2048', '--']
    cp = subprocess.run(memcap + [str(d / 'canary.exe')], cwd=str(d), env=env, capture_output=True, text=True,
                        errors='replace')
    check('asan (negative): the canary\'s heap-buffer-overflow is reported (ASan active)',
          cp.returncode != 0 and 'heap-buffer-overflow' in cp.stdout + cp.stderr, (cp.stdout + cp.stderr)[-800:])
    for name, srcs, incs in programs(lua_src):
        o = d / name
        o.mkdir(parents=True, exist_ok=True)
        exe = o / (name + '.exe')
        flags = ['/nologo', '/EHsc', '/W3', '/Zi', '/Oy-', '/fsanitize=address', '/D_CRT_SECURE_NO_WARNINGS'] + incs
        cp = subprocess.run([cl] + flags + [str(x) for x in srcs] + ['/Fe' + str(exe), '/Fo' + str(o) + '\\',
                                                                    '/Fd' + str(o / (name + '.pdb'))],
                            cwd=str(o), env=env, capture_output=True, text=True, errors='replace')
        if not check('%s, asan: compiled with MSVC /fsanitize=address' % name, cp.returncode == 0,
                     (cp.stdout + cp.stderr)[-2000:]):
            continue
        run_unit(memcap + [exe], name + ', asan', o, s / ('run-asan-' + name), env=env, name=name)


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--scratch', required=True, type=Path)
    ap.add_argument('--no-asan', action='store_true')
    ap.add_argument('--lua-tarball', default=None, help='an explicit Lua 5.1.4 tarball (else fetch.py finds it)')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    VERBOSE = a.v
    s = a.scratch.resolve()
    s.mkdir(parents=True, exist_ok=True)
    lua_src = None
    try:
        lua_src = Path(fetch.ensure_lua(s / 'lua', tarball=a.lua_tarball))
        check('stock Lua 5.1.4: verified and unpacked', True)
    except Exception as e:   # thirdparty.ThirdPartyError: no tarball (offline) or a bad one; the Lua program is not built
        check('stock Lua 5.1.4: verified and unpacked (the VP64UIScale program needs it)', False, str(e)[-800:])
    test_proxy(s, lua_src)
    if a.no_asan:
        print('note: asan NOT run (--no-asan)')
    else:
        test_asan(s, lua_src)
    bad = [n for n, ok in RESULTS if not ok]
    print('test_uiscale: %d/%d passed%s' % (len(RESULTS) - len(bad), len(RESULTS), ' (asan NOT run)' if a.no_asan else ''))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
