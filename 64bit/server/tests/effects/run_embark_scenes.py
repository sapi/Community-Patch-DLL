"""Ticket 5182: the recorded walk embarks (unitfeed_fixture.exe's walkembark-out0/out1/in0/in1, recorded live by
server/evidence/0042/5182/; unit-server-scene.md 17.7.7) replayed by unitfeed.exe builds, so a change to the embark path
shows differences offline. Python standard library. Own code (GPL-3.0-or-later).

    python -I server/tests/effects/run_embark_scenes.py --fixture UNITFEED_FIXTURE.EXE --arm NAME=UNITFEED.EXE [...]
        --db DB --install INSTALL --work DIR [--cases out0,in0,...] [--expect-fail NAME[,NAME]] [--csv OUT.csv]
        [--cases-json FILE]

Per case the fixture writes WORK/bundle-<case>, and each arm's unitfeed.exe replays it into WORK/<case>-<arm> (its
frame_<id>.c5units files and timeline.c5anim; the log in WORK/<case>-<arm>.txt). Then for each arm:
  - the swap frame: the first frame whose unit line's flags differ in the embarked bit from the case's first frame
    (unit-renderer.md 3: the flags field; bit 0 embarked);
  - the case PASSES for that arm when unitfeed exits 0, the swap frame is the frame of the EXE's arrival record on the
    embark plot (cases5182.json: arrival_frame_ids[0], the frame of the EXE's recorded SerialEventUnitDestroyed),
    the unit's art row changes in that same frame, and the replay printed 5171's release line "the walk embark of unit
    ... given by the arrival on its plot".
  A build before 5171 (or with UnitsCore::setHoldWalkEmbarks(false)) swaps in the frame of the DLL's call, about 1-2 s
  early: it FAILS. --expect-fail NAME: that arm must fail every case (the regression is caught); the run then passes
  only when it does.
Also prints, per case, how many files differ between the first arm and each other arm (the A/B form of runab5171.sh).
Prints one row per case and arm and `RESULT PASS|FAIL n/m`; exit 0 on PASS, 1 on FAIL, 2 on usage or a missing input.
"""
import argparse
import csv
import filecmp
import json
import pathlib
import re
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[2]
CASES_JSON = REPO / 'server' / 'evidence' / '0042' / '5182' / 'cases5182.json'
DEFAULT = ['out0', 'out1', 'in0', 'in1']
FRAME_RE = re.compile(r'^frame_(-?\d+)\.c5units$')
UNIT_FIELDS = ['player', 'id', 'unit_type', 'art_row', 'plot_x', 'plot_y', 'root_x', 'root_y', 'root_z', 'facing', 'seed',
               'damage', 'max_hp', 'alive', 'flags', 'fade_from', 'fade_to', 'fade']   # compare_c5units.py's
RELEASE = 'given by the arrival on its plot'


def units_of(path):
    out = {}
    for line in path.read_text(encoding='utf-8').splitlines():
        f = line.rstrip('\r').split('\t')
        if f[0] == 'unit' and len(f) == 1 + len(UNIT_FIELDS):
            u = dict(zip(UNIT_FIELDS, f[1:]))
            out[(u['player'], u['id'])] = u
    return out


def swap_of(outdir):
    """-> (first frame id, swap frame id or None, art row before, art row at the swap, frames)"""
    frames = sorted((int(m.group(1)), p) for p in outdir.iterdir() if (m := FRAME_RE.match(p.name)))
    if not frames:
        return None, None, None, None, 0
    first_units = units_of(frames[0][1])
    if len(first_units) != 1:
        return frames[0][0], None, None, None, len(frames)
    key = next(iter(first_units))
    emb0 = int(first_units[key]['flags']) & 1
    art0 = first_units[key]['art_row']
    for fid, p in frames:
        u = units_of(p).get(key)
        if u and (int(u['flags']) & 1) != emb0:
            return frames[0][0], fid, art0, u['art_row'], len(frames)
    return frames[0][0], None, art0, None, len(frames)


def differ(a, b):
    n = 0
    for p in sorted(set(x.name for x in a.iterdir()) | set(x.name for x in b.iterdir())):
        pa, pb = a / p, b / p
        if not (pa.is_file() and pb.is_file()) or not filecmp.cmp(pa, pb, shallow=False):
            n += 1
    return n


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--fixture', required=True, type=pathlib.Path)
    ap.add_argument('--arm', action='append', required=True, help='NAME=UNITFEED.EXE')
    ap.add_argument('--db', required=True, type=pathlib.Path)
    ap.add_argument('--install', required=True, type=pathlib.Path)
    ap.add_argument('--work', required=True, type=pathlib.Path)
    ap.add_argument('--cases', default=','.join(DEFAULT))
    ap.add_argument('--expect-fail', default='')
    ap.add_argument('--csv', type=pathlib.Path)
    ap.add_argument('--cases-json', type=pathlib.Path, default=CASES_JSON)
    a = ap.parse_args(argv)
    arms = []
    for s in a.arm:
        if '=' not in s:
            print('run_embark_scenes: --arm takes NAME=UNITFEED.EXE, not %r' % s)
            return 2
        n, p = s.split('=', 1)
        arms.append((n, pathlib.Path(p)))
    expect_fail = set(x for x in a.expect_fail.split(',') if x)
    unknown = expect_fail - set(n for n, _ in arms)
    missing = [str(p) for p in [a.fixture, a.db, a.cases_json] + [p for _, p in arms] if not p.is_file()]
    if unknown or missing or not a.install.is_dir():
        print('run_embark_scenes: INPUT: missing %s%s%s' % (', '.join(missing), ' unknown --expect-fail ' + ','.join(sorted(unknown))
              if unknown else '', '' if a.install.is_dir() else ' install ' + str(a.install)))
        return 2
    info = {c['name']: c for c in json.loads(a.cases_json.read_text(encoding='utf-8'))}
    cases = [c for c in a.cases.split(',') if c]
    bad = [c for c in cases if 'walkembark-' + c not in info]
    if bad:
        print('run_embark_scenes: INPUT: no case %s in %s' % (','.join(bad), a.cases_json))
        return 2
    a.work.mkdir(parents=True, exist_ok=True)
    rows, npass, ntotal = [], 0, 0
    for c in cases:
        ci = info['walkembark-' + c]
        want = ci['arrival_frame_ids'][0]
        call = ci['call_frame_id']
        bundle = a.work / ('bundle-' + c)
        if bundle.exists():
            for p in sorted(bundle.rglob('*'), reverse=True):
                p.unlink() if p.is_file() else p.rmdir()
            bundle.rmdir()
        r = subprocess.run([str(a.fixture), 'walkembark-' + c, str(bundle), str(a.db)], capture_output=True, text=True)
        if r.returncode != 0:
            print('run_embark_scenes: fixture %s exit %d: %s' % (c, r.returncode, (r.stdout + r.stderr).strip()[-300:]))
            return 2
        outs = []
        for name, exe in arms:
            out = a.work / ('%s-%s' % (c, name))
            if out.exists():
                for p in sorted(out.rglob('*'), reverse=True):
                    p.unlink() if p.is_file() else p.rmdir()
                out.rmdir()
            r = subprocess.run([str(exe), '--bundle', str(bundle), '--db', str(a.db), '--install', str(a.install),
                                '--out', str(out)], capture_output=True, text=True)
            (a.work / ('%s-%s.txt' % (c, name))).write_text(r.stdout + r.stderr, encoding='utf-8')
            first, swap, art0, art1, nfr = swap_of(out) if out.is_dir() else (None, None, None, None, 0)
            released = RELEASE in r.stdout
            ok = r.returncode == 0 and swap == want and art1 is not None and art1 != art0 and released
            fail_expected = name in expect_fail
            passed = (not ok) if fail_expected else ok
            ntotal += 1
            npass += passed
            row = {'case': c, 'arm': name, 'exit': r.returncode, 'frames': nfr, 'call_frame': call, 'exe_swap_frame': want,
                   'swap_frame': swap if swap is not None else '', 'swap_vs_exe_frames': (swap - want) if swap is not None else '',
                   'art_before': art0 or '', 'art_after': art1 or '', 'release_line': int(released),
                   'expect': 'fail' if fail_expected else 'pass', 'result': 'PASS' if passed else 'FAIL'}
            rows.append(row)
            outs.append((name, out))
            print('%-5s %-8s exit %d frames %d call %d exe swap %d replay swap %s (%s) art %s -> %s release line %d: %s%s' % (
                c, name, r.returncode, nfr, call, want, swap, '%+d' % (swap - want) if swap is not None else '-', art0,
                art1, released, row['result'], ' (expected to fail)' if fail_expected else ''))
        for name, out in outs[1:]:
            print('%-5s %s-%s: %d files differ' % (c, outs[0][0], name, differ(outs[0][1], out)))
    if a.csv:
        with open(a.csv, 'w', newline='', encoding='utf-8') as fh:
            w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
    res = 'PASS' if npass == ntotal else 'FAIL'
    print('RESULT %s %d/%d' % (res, npass, ntotal))
    return 0 if res == 'PASS' else 1


if __name__ == '__main__':
    sys.exit(main())
