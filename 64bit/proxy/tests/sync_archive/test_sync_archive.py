"""Offline test of the proxy's answer to the EXE's GetSyncArchive (ticket 5367, K68, fork #68): a peer that is not on the
64-bit path sends out-of-sync checks, and the EXE asks the DLL object for its sync archive and compares it. Until 5367 the
proxy's generated loud default returned a zeroed dummy archive and the EXE's compare read list[index] through its NULL
list (an access violation on Next Turn). Since 5367 the proxy's hand-written hook ends the game on the first call with
the error report (the D118 route: report, vp64helper failed, then the end, exit code 3) and the player's reason. No game
is started; nothing of the EXE is read. Every run is on a hidden desktop (COMMON rule 14; proxy/tools/test_proxy_rt.py's
OnDesktop); every report goes under --scratch (VPPROXY_TEST_CONFIG_INI), never into the real Documents folder.

    python -I proxy/tests/sync_archive/test_sync_archive.py --build <server/build_server.py --out> --scratch <dir>
        [--lua-dir DIR] [--only city|player|plot|unit] [-v]

1. static   the build's generated code: the four GetSyncArchive (ICvCity1, ICvPlayer1 through the newest ICvPlayer,
            ICvPlot1, ICvUnit1 through the newest ICvUnit) are not loud defaults any more (no ProxyRt::Unimplemented body
            in proxy_hook_defaults.gen.cpp); each wrapper's vtable slot of GetSyncArchive (the slot from the generated
            code) holds that wrapper's GetSyncArchive (the proxy's PDB and its relocated vtable word), so the stand-in
            calls the body the EXE reaches.
2. receive  per object kind, proxy/tests/sync_archive/sync_archive_standin.cpp (built here with the proxy's toolchain)
            loads the BUILT proxy as the EXE does, boots the real server, and calls GetSyncArchive through the wrapper's
            vtable as the EXE's receive path of a sync check does. Checks: the call never returns to the compare; exit
            code 3; exactly one vpproxy.log line naming the interface and the object (its handle type and id); no
            UNIMPLEMENTED line for it; one report folder whose report.txt names stage multiplayer, code mixed-lobby and
            says why in the player's words; popup-summary.txt with the reason (not on the 64-bit patch; mixed games not
            supported yet; the patch on every machine or on none) and no internal ids; the helper started as
            "failed" (here: no vp64helper.exe beside the proxy, so "does not exist"); the FATAL line; the server gone.
            On a build before 5367 the call returns the zeroed dummy (list pointer 0): the stand-in says what the
            compare would read and ends with exit code 7, and these checks fail.
Exit code 0 when every check passes. Outputs only under --scratch. Python 3 standard library only.
"""
import argparse
import ctypes
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(REPO / 'proxy' / 'tools'))
import test_proxy_rt as rt  # noqa: E402  (toolchain build, layouts, hidden desktops, OnDesktop, slots, report folders)

RESULTS = []
VERBOSE = False
DESKS = {}
# (case, wrapper class (the newest interface of the chain), the model key the EXE's slot belongs to, the object's word in
# the log line, handle id given to the stand-in)
CASES = [
    ('city', 'ICvCity1', 'ICvCity1::GetSyncArchive()', 'city', 8193),
    ('player', 'ICvPlayer3', 'ICvPlayer1::GetSyncArchive()', 'player', 1),
    ('plot', 'ICvPlot1', 'ICvPlot1::GetSyncArchive()', 'plot', 1234),
    ('unit', 'ICvUnit2', 'ICvUnit1::GetSyncArchive()', 'unit', 16385),
]
# Words a player must not read in the popup or the report's paragraph (D47/0859: no ids in what a player reads)
INTERNAL_IDS = re.compile(r'\b(ticket|tickets|issue|D\d{2,3}|K\d{2}|5366|5367|R2)\b|#\d+')
_k32 = ctypes.WinDLL('kernel32', use_last_error=True)


def check(name, ok, detail=''):
    RESULTS.append((name, bool(ok)))
    print(('ok   ' if ok else 'FAIL ') + name + (('  [' + str(detail) + ']') if (detail and (VERBOSE or not ok)) else ''))
    return ok


def desk():
    return DESKS.setdefault('d', rt.desktops.HiddenDesktop('C5T5367'))


def public_rva(dll, symbol):
    """The RVA of the public symbol `symbol` (exact name, any flags: vtables are data) from the PDB beside `dll`."""
    pdb = Path(dll).with_suffix('.pdb')
    if not pdb.exists() or not rt.PDBUTIL.exists():
        return None
    out = PUBLICS.get(str(pdb))
    if out is None:
        out = subprocess.run([str(rt.PDBUTIL), 'dump', '--publics', str(pdb)], capture_output=True, text=True,
                             errors='replace').stdout
        PUBLICS[str(pdb)] = out
    m = re.search('`' + re.escape(symbol) + '`' + r'\s*\n\s*flags = [^,]*, addr = (\d+):(\d+)', out)
    if not m:
        return None
    sec, off = int(m.group(1)), int(m.group(2))
    secs = sections(dll)
    return secs[sec - 1][0] + off if 1 <= sec <= len(secs) else None


PUBLICS = {}


def sections(dll):
    """[(virtual address, raw size, raw pointer)] of the PE file's sections, in order."""
    b = Path(dll).read_bytes()
    pe = struct.unpack_from('<I', b, 0x3C)[0]
    nsec, optsize = struct.unpack_from('<H', b, pe + 6)[0], struct.unpack_from('<H', b, pe + 20)[0]
    table = pe + 24 + optsize
    return [(struct.unpack_from('<I', b, table + 40 * i + 12)[0], struct.unpack_from('<I', b, table + 40 * i + 16)[0],
             struct.unpack_from('<I', b, table + 40 * i + 20)[0]) for i in range(nsec)]


def dword_at_rva(dll, rva):
    b = Path(dll).read_bytes()
    for va, size, raw in sections(dll):
        if va <= rva < va + size:
            return struct.unpack_from('<I', b, raw + rva - va)[0]
    return None


def image_base(dll):
    b = Path(dll).read_bytes()
    pe = struct.unpack_from('<I', b, 0x3C)[0]
    return struct.unpack_from('<I', b, pe + 24 + 28)[0]   # IMAGE_OPTIONAL_HEADER32.ImageBase


def kind_of(build_dir, iface):
    m = re.search(r'static const uint32_t kT_%s = (\d+)u;' % re.escape(iface),
                  rt.text(build_dir / 'gen' / 'common' / 'vp_ids.gen.h'))
    return int(m.group(1)) if m else None


def gone(pid, seconds):
    """True when process `pid` has ended within `seconds` (or cannot be opened: gone)."""
    h = _k32.OpenProcess(0x00100000, False, pid)   # SYNCHRONIZE
    if not h:
        return True
    try:
        return _k32.WaitForSingleObject(h, int(seconds * 1000)) == 0
    finally:
        _k32.CloseHandle(h)


def test_static(build_dir, proxy):
    ok = True
    for case, iface, key, _, _ in CASES:
        ok &= check('static %s: %s is not a generated loud default any more' % (case, key),
                    not rt.is_loud_default(build_dir, key), 'proxy_hook_defaults.gen.cpp still has its Unimplemented body')
        slot = rt.slot_of(build_dir, key)
        vt = public_rva(proxy, '??_7Proxy_%s@@6B@' % iface)
        meth = public_rva(proxy, '?GetSyncArchive@Proxy_%s@@UAGAAVFAutoArchive@@XZ' % iface)
        word = dword_at_rva(proxy, vt + 4 * slot) if (vt is not None and slot is not None) else None
        ok &= check('static %s: Proxy_%s\'s vtable slot %s (the generated code\'s) holds its GetSyncArchive' % (case, iface, slot),
                    None not in (slot, vt, meth, word) and word - image_base(proxy) == meth,
                    'slot %s vtable rva %s method rva %s word %s' % (slot, vt, meth, word))
    return ok


def run_case(s, build_dir, proxy, exe, lua_dir, case, iface, key, what, hid):
    set_slot = rt.slot_of(build_dir, 'ICvGameContext1::SetDLLIFace(ICvEngineUtility1 *)')
    slot = rt.slot_of(build_dir, key)
    vt = public_rva(proxy, '??_7Proxy_%s@@6B@' % iface)
    kind = kind_of(build_dir, iface)
    if not check('%s: the SetDLLIFace and GetSyncArchive slots, the vtable and the kind found' % case,
                 None not in (set_slot, slot, vt, kind), '%s %s %s %s' % (set_slot, slot, vt, kind)):
        return
    d = rt.layout(s, 'case-' + case, proxy, build_dir, ini='mode=on\n')
    cfg = rt.test_config(s, 'sa-' + case)
    env = {k: v for k, v in os.environ.items() if k != 'VPPROXY_INI'}
    env['VP64_OPTIONS'] = str(s / 'VP64Options.ini')   # never the real Documents\My Games
    env['VPPROXY_TEST_CONFIG_INI'] = str(cfg)           # the reports root under --scratch
    out_file = s / ('standin-%s.txt' % case)
    t0 = time.perf_counter()
    p = rt.OnDesktop(desk().name, [exe, d / 'CvGameCore_Expansion2.dll', lua_dir, set_slot, vt, slot, kind, hid, key],
                     env, out_file, cwd=exe.parent, detached=True)
    rc = p.wait(120)
    rc = -1 if rc is None else rc
    out = p.text()
    took = time.perf_counter() - t0
    if VERBOSE:
        print('    ' + out.replace('\n', '\n    '))
    lt = rt.text(rt.newest_log(d / 'VP64' / 'run'))
    reps = sorted(q for q in (Path(cfg).parent / 'VP64' / 'reports').glob('*') if q.is_dir())
    rep = rt.text(reps[0] / 'report.txt') if len(reps) == 1 else ''
    summ = rt.text(reps[0] / 'popup-summary.txt') if len(reps) == 1 else ''
    print('    %s: exit code %s in %.1f s' % (case, rc, took))
    check('%s: the call never returns to the compare (no zeroed dummy archive handed to it)' % case,
          'standin: GetSyncArchive returned' not in out and ('standin: %s: calling GetSyncArchive' % key) in out,
          out[-700:])
    check('%s: the process ends with exit code 3 (the report route)' % case, rc == 3, 'rc %s: %s' % (rc, out[-400:]))
    line = re.compile(r'^.*multiplayer: %s called for the %s of handle \(type 0x%X, id %d\).*$'
                      % (re.escape(key), what, kind, hid), re.M)
    hits = line.findall(lt)
    check('%s: exactly one vpproxy.log line names the interface and the object' % case, len(hits) == 1,
          '%d lines; %s' % (len(hits), lt[-1500:]))
    check('%s (negative): no UNIMPLEMENTED line for it (not the loud default)' % case,
          'UNIMPLEMENTED %s' % key not in lt, lt[-800:])
    check('%s: one report folder: stage multiplayer, code mixed-lobby, the player\'s reason' % case,
          len(reps) == 1 and '\nstage: multiplayer\ncode: mixed-lobby\n' in rep and
          'not running the 64-bit patch' in rep and 'on every machine or on none' in rep and key in rep,
          'reports %d: %s' % (len(reps), rep[:1500]))
    # the report's paragraph for the player: between its header (title, time, folder: a path under --scratch) and [failure]
    head_and_para = rep.split('\n[failure]')[0].split('\n\n', 1)
    para = head_and_para[1] if len(head_and_para) == 2 else ''
    check('%s: popup-summary.txt gives the reason in the player\'s words, no internal ids' % case,
          'not running the 64-bit patch' in summ and 'not supported yet' in summ and 'on every machine or on none' in summ
          and not INTERNAL_IDS.search(summ) and 'not running the 64-bit patch' in para and not INTERNAL_IDS.search(para),
          summ + ' | ' + para)
    check('%s: the report and vp64helper "failed" (the game ends whatever the session; here no helper beside the proxy)'
          % case, 'stage multiplayer, code mixed-lobby' in lt and 'starting vp64helper failed' in lt and
          re.search(r'helper: .*vp64helper\.exe does not exist: not started', lt) is not None, lt[-1500:])
    check('%s: the FATAL line, exit code 3' % case,
          'FATAL: a player in this multiplayer game is not on the 64-bit patch, so the game was ended: the process ends '
          'with exit code 3' in lt, lt[-600:])
    m = re.search(r'server pid (\d+)', lt)
    check('%s: the server is gone after the end' % case, m is not None and gone(int(m.group(1)), 15),
          m.group(0) if m else 'no server pid in the log')


def main():
    global VERBOSE
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--build', type=Path, required=True, help='server/build_server.py --out directory')
    ap.add_argument('--scratch', type=Path, required=True, help='a directory for the stand-in and the layouts')
    ap.add_argument('--lua-dir', default=rt.DEFAULT_LUA_DIR, help='a folder with lua51_Win32.dll (the proxy imports it)')
    ap.add_argument('--only', choices=[c[0] for c in CASES], default=None)
    ap.add_argument('-v', action='store_true')
    a = ap.parse_args()
    VERBOSE = rt.VERBOSE = a.v
    s = a.scratch.resolve()
    s.mkdir(parents=True, exist_ok=True)
    build_dir = a.build.resolve()
    proxy = build_dir / 'proxy' / 'bin' / 'CvGameCore_Expansion2.dll'
    t0 = time.perf_counter()
    try:
        if check('built proxy present', proxy.exists(), str(proxy)):
            test_static(build_dir, proxy)
            exe = s / 'standin' / 'sync_archive_standin.exe'
            exe.parent.mkdir(parents=True, exist_ok=True)
            if check('stand-in built (the proxy\'s toolchain)', rt.build(exe, [HERE / 'sync_archive_standin.cpp'], [])):
                for c in CASES:
                    if a.only in (None, c[0]):
                        run_case(s, build_dir, proxy, exe, a.lua_dir, *c)
    finally:
        for dk in DESKS.values():
            dk.close()
    bad = [n for n, ok in RESULTS if not ok]
    print('test_sync_archive: %d/%d checks passed (%.0f s)' % (len(RESULTS) - len(bad), len(RESULTS),
                                                              time.perf_counter() - t0))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
