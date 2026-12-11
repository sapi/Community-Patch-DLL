"""Ticket 5365 (fork #67): the processor line of the three reports names the native machine from IsWow64Process2 beside
GetNativeSystemInfo's architecture (shell/common/vp_native_machine.h). Offline; nothing is played, no game is started.

    python -I proxy/tests/report_processor/test_report_processor.py --scratch <empty or new dir> [--no-asan] [-v]

1. source   proxy/src/proxy_report.cpp, proxy/helper/vp64helper.cpp and server/src/remote/srv_exe_crash.cpp include the
            header by path and build their "processors:" line with VpNativeMachine::ArchText(si.wProcessorArchitecture);
            none of them prints "native architecture %u" by itself any more.
2. build    report_processor_unit.cpp in the proxy's toolchain (clang-cl -m32, VC9 headers, /MT, /W3: as proxy_report.cpp
            and vp64helper.cpp) and in the server's (clang-cl -m64, /W3 /WX: as srv_exe_crash.cpp); no warning in the
            header or the unit.
3. stub     each build, on a hidden desktop (COMMON rule 14): a stub stands in for IsWow64Process2: ARM64 under x64
            emulation (architecture 9, the case of fork #67's server: "native architecture 9; native machine ARM64
            (0xAA64)"), ARM64 under WOW64, x64, x86, ARMNT, IA64, an unknown machine (named by its value); the negatives:
            no function (Windows before 1709: "not known (IsWow64Process2 is not available on this Windows)", the stub not
            called) and a failing call ("failed, error 87"; error 0 too); the stub is handed the caller's process handle.
4. real     each build asks kernel32 about itself: the function resolves (Windows 10 1709+), the clause names the same
            native machine that this Python reads through ctypes' IsWow64Process2, and "native architecture N" is
            GetNativeSystemInfo's value as before.
5. asan     the unit once more under MSVC /fsanitize=address (x64) with a canary that must be caught (COMMON rule 9).
Exit code 0 when every check passes. Outputs only under --scratch. Python 3 standard library only.
"""
import argparse
import ctypes
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(REPO / 'proxy' / 'tools'))
import test_proxy_rt as rt  # noqa: E402  (toolchain, hidden desktops, OnDesktop, vcvarsall)

UNIT = HERE / 'report_processor_unit.cpp'
HEADER = REPO / 'shell' / 'common' / 'vp_native_machine.h'
CALLERS = {
    'proxy/src/proxy_report.cpp': '../../shell/common/vp_native_machine.h',
    'proxy/helper/vp64helper.cpp': '../../shell/common/vp_native_machine.h',
    'server/src/remote/srv_exe_crash.cpp': '../../../shell/common/vp_native_machine.h',
}
RESULTS = []
VERBOSE = False
DESKS = {}
NOT_AVAILABLE = 'native machine not known (IsWow64Process2 is not available on this Windows)'
STUB_CASES = {  # name: (text, the handle the stub saw, its calls)
    'missing': ('native architecture 9; ' + NOT_AVAILABLE, 'none', 0),
    'arm64-x64emu': ('native architecture 9; native machine ARM64 (0xAA64)', 'same', 1),
    'arm64-wow': ('native architecture 0; native machine ARM64 (0xAA64)', 'same', 1),
    'amd64': ('native architecture 9; native machine x64 (AMD64) (0x8664)', 'same', 1),
    'x86': ('native architecture 0; native machine x86 (0x014C)', 'same', 1),
    'armnt': ('native architecture 5; native machine ARM (ARMNT) (0x01C4)', 'same', 1),
    'ia64': ('native architecture 6; native machine IA64 (0x0200)', 'same', 1),
    'unknown': ('native architecture 9; native machine 0x1234 (not a machine this report names)', 'same', 1),
    'failed': ('native architecture 9; native machine not known (IsWow64Process2 failed, error 87)', 'same', 1),
    'failed-0': ('native architecture 9; native machine not known (IsWow64Process2 failed, error 0)', 'same', 1),
}
NAMES = {0x014C: 'x86', 0x8664: 'x64 (AMD64)', 0xAA64: 'ARM64', 0x01C4: 'ARM (ARMNT)', 0x0200: 'IA64'}


def check(name, ok, detail=''):
    RESULTS.append((name, bool(ok)))
    print(('ok   ' if ok else 'FAIL ') + name + (('  [' + str(detail) + ']') if (detail and (VERBOSE or not ok)) else ''))
    return ok


def desk():
    return DESKS.setdefault('d', rt.desktops.HiddenDesktop('C5T5365'))


def text(p):
    try:
        return Path(p).read_bytes().decode('utf-8', errors='replace')
    except OSError:
        return ''


def run(exe, out, env=None, timeout=60):
    p = rt.OnDesktop(desk().name, [str(exe)], dict(env if env is not None else os.environ), out, cwd=Path(exe).parent)
    rc = p.wait(timeout)
    return rc, p.text()


def python_native_machine():
    """This machine's native machine as kernel32 tells this Python (independent of the header); None where missing."""
    k32 = ctypes.WinDLL('kernel32', use_last_error=True)
    fn = getattr(k32, 'IsWow64Process2', None)
    if fn is None:
        return None
    fn.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_ushort), ctypes.POINTER(ctypes.c_ushort)]
    k32.GetCurrentProcess.restype = ctypes.c_void_p
    pm, nm = ctypes.c_ushort(), ctypes.c_ushort()
    return nm.value if fn(k32.GetCurrentProcess(), ctypes.byref(pm), ctypes.byref(nm)) else None


def source_checks():
    for rel, inc in CALLERS.items():
        src = text(REPO / rel)
        line = [ln.strip() for ln in src.splitlines() if '"processors: ' in ln]
        nxt = src[src.find('"processors: '):][:300] if line else ''
        check('source %s: includes %s and builds its processors line with VpNativeMachine::ArchText' % (rel, inc),
              ('#include "%s"' % inc) in src and len(line) == 1 and
              'VpNativeMachine::ArchText(si.wProcessorArchitecture)' in nxt and 'native architecture %u' not in src,
              '%s | %s' % (line, nxt))


def build(s, arch):
    d = s / arch
    d.mkdir(parents=True, exist_ok=True)
    exe = d / 'report_processor_unit.exe'
    if arch == 'x86':   # the proxy's and the helper's toolchain
        cmd = [rt.tc.CLANG, '-m32', '/MT', '/O2', '/EHsc', '/W3', '-fuse-ld=lld', '/D_CRT_SECURE_NO_WARNINGS']
    else:               # the server's (test_exe_crash_report.py build_clang)
        cmd = [rt.tc.CLANG, '-m64', '/MD', '/O2', '/EHsc', '/std:c++14', '/W3', '/WX', '/DWIN32_LEAN_AND_MEAN',
               '/DNOMINMAX', '/D_CRT_SECURE_NO_WARNINGS', '-fuse-ld=lld']
    cp = rt.tc.run_in_env(arch, cmd + [str(UNIT), '/Fe' + str(exe)], cwd=str(d))
    out = (cp.stdout + cp.stderr)[-3000:]
    ok = check('build %s: report_processor_unit.cpp with vp_native_machine.h (%s)' % (
        arch, 'clang-cl -m32, VC9 headers, /MT, /W3' if arch == 'x86' else 'clang-cl -m64, /W3 /WX'),
        cp.returncode == 0 and exe.exists(), out)
    warn = [ln for ln in out.splitlines() if 'warning' in ln and ('vp_native_machine' in ln or 'report_processor' in ln)]
    check('build %s: no warning in the header or the unit' % arch, not warn, '\n'.join(warn))
    return exe if ok else None


def unit_checks(exe, tag, s, env=None):
    rc, out = run(exe, s / ('unit-%s.txt' % tag), env)
    check('%s: exit 0%s' % (tag, ', no AddressSanitizer report' if env is not None else ''),
          rc == 0 and 'AddressSanitizer' not in out, '%s %s' % (rc, out[-500:]))
    got = {}
    for m in re.finditer(r'(?m)^CASE ([^|]+)\|([^|]*)\|([^|]*)\|calls=(\d+)\r?$', out):
        got[m.group(1)] = (m.group(2), m.group(3), int(m.group(4)))
    for name, want in STUB_CASES.items():
        check('%s stub %s: "%s"; the stub saw %s, %d call(s)' % (tag, name, want[0], want[1], want[2]),
              got.get(name) == want, str(got.get(name)))
    m = re.search(r'(?m)^REAL resolve=(\d)\|([^|]*)\|([^|]*)\|arch=(\d+)\|ptr=(\d+)\r?$', out)
    check('%s real: the REAL line' % tag, m is not None, out[-500:])
    if not m:
        return
    nm = python_native_machine()
    want = (NOT_AVAILABLE if nm is None else
            'native machine %s (0x%04X)' % (NAMES[nm], nm) if nm in NAMES else
            'native machine 0x%04X (not a machine this report names)' % nm)
    check('%s real: IsWow64Process2 resolves as it does for Python (%s); the clause "%s"' % (
        tag, 'missing' if nm is None else 'present', want),
        m.group(1) == ('0' if nm is None else '1') and m.group(2) == want, m.group(0))
    check('%s real: ArchText = "native architecture <GetNativeSystemInfo\'s %s>; " + the clause; a %s-bit build' % (
        tag, m.group(4), m.group(5)),
        m.group(3) == 'native architecture %s; %s' % (m.group(4), want) and
        m.group(5) == ('32' if tag.startswith('x86') else '64'), m.group(0))


def asan(s):
    env = rt.vcvars_env('x64')
    if not check('asan: vcvarsall x64', env is not None):
        return
    cl = shutil.which('cl', path=env.get('PATH', env.get('Path', '')))
    if not check('asan: cl.exe found', cl is not None):
        return
    d = s / 'asan'
    d.mkdir(parents=True, exist_ok=True)
    (d / 'canary.cpp').write_text('#include <stdio.h>\n#include <stdlib.h>\nint main() { char* volatile p = (char*)malloc(16);'
                                  ' p[16] = 1; printf("canary NOT caught\\n"); free(p); return 0; }\n', encoding='ascii')
    for exe, src, fl in (('canary.exe', d / 'canary.cpp', ['/nologo', '/Zi', '/Od', '/fsanitize=address']),
                         ('report_processor_unit.exe', UNIT, ['/nologo', '/EHsc', '/W3', '/Zi', '/Oy-', '/fsanitize=address',
                                                              '/D_CRT_SECURE_NO_WARNINGS'])):
        cp = subprocess.run([cl] + fl + [str(src), '/Fe' + str(d / exe), '/Fo' + str(d) + '\\',
                                         '/Fd' + str(d / (exe + '.pdb'))], cwd=str(d), env=env, capture_output=True,
                            text=True, errors='replace')
        if not check('asan: %s compiled with MSVC /fsanitize=address (x64)' % exe, cp.returncode == 0,
                     (cp.stdout + cp.stderr)[-2000:]):
            return
    rc, out = run(d / 'canary.exe', d / 'canary.txt', env)
    check('asan (negative): the canary\'s heap-buffer-overflow is reported (ASan active)',
          rc != 0 and 'heap-buffer-overflow' in out, out[-600:])
    unit_checks(d / 'report_processor_unit.exe', 'x64-asan', d, env)   # vcvars' PATH: the ASan runtime DLL


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--scratch', type=Path, required=True)
    ap.add_argument('--no-asan', action='store_true')
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    VERBOSE = a.v
    rt.VERBOSE = a.v
    s = a.scratch.resolve()
    shutil.rmtree(s, ignore_errors=True)
    s.mkdir(parents=True)
    try:
        check('header exists: %s' % HEADER.relative_to(REPO), HEADER.is_file())
        source_checks()
        for arch in ('x86', 'x64'):
            exe = build(s, arch)
            if exe:
                unit_checks(exe, arch, s)
        if not a.no_asan:
            asan(s)
    finally:
        for dk in DESKS.values():
            dk.close()
    bad = [nm for nm, ok in RESULTS if not ok]
    print('test_report_processor: %d/%d checks passed' % (len(RESULTS) - len(bad), len(RESULTS)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
