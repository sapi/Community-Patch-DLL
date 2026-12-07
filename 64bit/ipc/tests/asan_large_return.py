r"""Ticket 5248: ipc/tests/test_large_return.cpp under MSVC /fsanitize=address (x86 and x64), plain MSVC beside it.

    python -I ipc/tests/asan_large_return.py --scratch DIR [--no-asan] [--arch x86|x64|both]

Builds test_large_return.cpp with the vpipc sources (ipc/src/*.cpp) and proxy/include/vp_stream_push.h by MSVC cl, runs
every test of it, and checks "0 failure(s)" and no AddressSanitizer report. On x86 the test cuts its own free address
space into holes below 8 MiB (the stand-in for the EXE's fragmented space) and shows the RETURN path of before 5248
failing there (one malloc of the 21,360,124-byte payload) and the push path passing. Under ASan the failed malloc must
return NULL instead of ending the process: ASAN_OPTIONS carries allocator_may_return_null=1. The ASan build also runs
its canary ("canary" argument: a heap-buffer-overflow that must be reported). The ipc ctest runs the same file in the
clang-cl trees (python ipc/build.py --test). Exit 0 when every check passes.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
VCVARSALL = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat")
RESULTS = []


def check(name, ok, detail=''):
    RESULTS.append((name, bool(ok)))
    print(('ok   ' if ok else 'FAIL ') + name + (('  [' + detail.strip()[-2500:] + ']') if detail and not ok else ''),
          flush=True)
    return ok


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


def build(d, env, asan):
    d.mkdir(parents=True, exist_ok=True)
    cl = shutil.which('cl', path=env.get('PATH', env.get('Path', '')))
    if not cl:
        return None, 'cl.exe not found'
    flags = ['/nologo', '/EHsc', '/W3', '/Zi', '/O1', '/std:c++14', '/D_CRT_SECURE_NO_WARNINGS', '/DWIN32_LEAN_AND_MEAN',
             '/DNOMINMAX', '/D_WIN32_WINNT=0x0601', '/I' + str(REPO / 'ipc' / 'include'), '/I' + str(REPO / 'ipc' / 'src'),
             '/I' + str(REPO / 'ipc' / 'tests')] + (['/fsanitize=address'] if asan else [])
    srcs = [str(HERE / 'test_large_return.cpp')] + [str(p) for p in sorted((REPO / 'ipc' / 'src').glob('*.cpp'))]
    exe = d / 'test_large_return.exe'
    cp = subprocess.run([cl] + flags + srcs + ['/Fe' + str(exe), '/Fo' + str(d) + '\\', '/Fd' + str(d / 'tlr.pdb')],
                        cwd=str(d), env=env, capture_output=True, text=True, errors='replace')
    if cp.returncode != 0:
        return None, cp.stdout + cp.stderr
    return exe, None


def run(exe, d, env, args=()):
    e = dict(env)
    e['ASAN_OPTIONS'] = "allocator_may_return_null=1:log_path='%s'" % (d / 'asan').as_posix()
    return subprocess.run([str(exe)] + list(args), cwd=str(d), env=e, capture_output=True, text=True,
                          errors='replace', timeout=600)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--scratch', required=True, type=Path, help='build folder outside the repository')
    ap.add_argument('--no-asan', action='store_true')
    ap.add_argument('--arch', default='both', choices=['x86', 'x64', 'both'])
    a = ap.parse_args()
    if REPO in a.scratch.resolve().parents:
        raise SystemExit('--scratch must be outside the repository')
    for arch in (['x86', 'x64'] if a.arch == 'both' else [a.arch]):
        env = vcvars_env(arch)
        if not check('%s: vcvarsall' % arch, env is not None):
            continue
        for asan in ([False] if a.no_asan else [False, True]):
            label = '%s %s' % (arch, 'asan' if asan else 'plain')
            d = a.scratch / ('%s-%s' % (arch, 'asan' if asan else 'plain'))
            exe, err = build(d, env, asan)
            if not check('%s: built' % label, exe is not None, err or ''):
                continue
            r = run(exe, d, env)
            out = r.stdout + r.stderr
            for f in d.glob('asan*'):
                out += f.read_text(errors='replace')
            (d / 'output.txt').write_text(out, encoding='utf-8')
            m = re.search(r'(\d+) test\(s\), (\d+) failure\(s\)', out)
            want = 4 if arch == 'x86' else 2
            check('%s: %s, exit %d%s' % (label, m.group(0) if m else 'no summary', r.returncode,
                                          ', no AddressSanitizer report' if asan else ''),
                  r.returncode == 0 and m and m.group(1) == str(want) and m.group(2) == '0' and
                  'AddressSanitizer' not in out, out)
            if arch == 'x86':
                check('%s: the RETURN path of before 5248 failed under the cut (the fork #59 fault)' % label,
                      'RETURN path under the cut: ProtocolError' in out, out)
                check('%s: the push path passed under the cut with no CHUNK' % label,
                      re.search(r'push path under the cut: Ok, 21360124 of 21360124 bytes, 0 wrong, 21360124 pushed in '
                                r'\d+ pieces, 0 CHUNKs in', out) is not None, out)
            if asan:
                for f in d.glob('asan*'):
                    f.unlink()
                c = run(exe, d, env, ['canary'])
                cout = c.stdout + c.stderr + ''.join(f.read_text(errors='replace') for f in d.glob('asan*'))
                check('%s (negative): the canary\'s heap-buffer-overflow is reported (ASan active)' % label,
                      c.returncode != 0 and 'heap-buffer-overflow' in cout, cout)
    passed = sum(1 for _, ok in RESULTS if ok)
    print('asan_large_return: %d/%d checks passed' % (passed, len(RESULTS)))
    return 0 if passed == len(RESULTS) else 1


if __name__ == '__main__':
    sys.exit(main())
