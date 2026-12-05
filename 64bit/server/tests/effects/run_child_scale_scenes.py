"""Ticket 5095: a projectile's ProjectileEnd child starts at the EXE's scale for a NULL ProjectileChildEffectScale (0.14,
the weapon record's constructor value; effects-server.md 1.1.1 [C]), not 1.0 (about 7 x stock's size), on the install's
art (trigger_scene.exe, built by build_trigger_scene.py).

    python -I server/tests/effects/run_child_scale_scenes.py --exe TRIGGER_SCENE.EXE --game INSTALL --db DB --work DIR
        [--seed N] [--cases b1,...] [--off] [--exe-base BASE_TRIGGER_SCENE.EXE] [--expect-fail] [--csv OUT.csv]

Each case is one ranged fight with the server's geometry (--ranged --geometry: the product's planner,
srv_fight_geometry.cpp plan()). From WORK/<case>/triggers.log the tool counts the landing one-shots (EffectStart records
with trig=-1: the ProjectileEnd children and the weapon's HitEffect) by (name, scale) and prints them as the case's pin
(`pin NAME scale=S n=N`).

- `b1`, the ticket's failing case (a bomber on a rifleman, seed 1): passes when its 12 ART_DEF_VEFFECT_TANK_IMPACT_DIRT
  starts are at 0.14 and none at 1 (with --off: the 12 at 1). Every case also needs exit 0 and `trigger_scene: OK`.
- --exe-base BASE (a trigger_scene built from the branch's base) runs the same arguments on BASE too, without
  --no-projectile-child-scale. With --off (EXE gets --no-projectile-child-scale: the key
  render_units_projectile_child_scale = 0) the `trigger_scene:` line and triggers.log must be byte-identical (the key
  off equals the code before it). Without --off the pins are compared: the only change allowed is landing one-shots
  moving from scale 1 to 0.14 under one name (`moved NAME n=N`); any other difference fails the case.
- --expect-fail is the regression arm (a build before 5095, or --off): it passes when b1's dirt impacts are at scale 1.

Prints one row per case, the pins, `RESULT PASS|FAIL n/m`; exit 0 on PASS, 1 on FAIL, 2 on usage. Names from the install
go only into WORK and the console, never into git; the CSV holds counts only. Python standard library.
"""
import argparse
import csv
import pathlib
import re
import subprocess
import sys

# label: (kind, attacker, defender, extra arguments): the weapons with ProjectileEnd children named in 5095's ticket
# (bombs, shells, rockets, cannon, stones) and two small-arms fights, all on trigger_scene's flat field
CASES = {
    'b1': ('air', '0:2013:UNIT_BOMBER:49:15:0:0:100', '63:2014:UNIT_RIFLEMAN:51:15:0:30:100', []),
    'r1': ('siege', '0:2007:UNIT_ARTILLERY:49:15:0:0:100', '63:2008:UNIT_MACHINE_GUN:51:15:0:35:100', []),
    'f1': ('siege', '0:2005:UNIT_FIELD_GUN:49:15:0:0:100', '63:2006:UNIT_RIFLEMAN:51:15:0:40:100', []),
    'c1': ('siege', '0:2015:UNIT_CATAPULT:49:15:0:0:100', '63:2016:UNIT_SPEARMAN:51:15:0:30:100', []),
    'k1': ('siege', '0:2017:UNIT_CANNON:49:15:0:0:100', '63:2018:UNIT_MUSKETMAN:51:15:0:30:100', []),
    'q1': ('siege', '0:2019:UNIT_ROCKET_ARTILLERY:49:15:0:0:100', '63:2020:UNIT_INFANTRY:51:15:0:30:100', []),
    'n2': ('naval_ranged', '0:2011:UNIT_DREADNOUGHT:49:15:0:0:100', '63:2012:UNIT_LANCER:51:15:0:30:100', []),
    'a1': ('ranged', '0:2003:UNIT_ARCHER:49:15:0:0:100', '63:2004:UNIT_WARRIOR:51:15:0:25:100', []),
    'g1': ('ranged', '0:2001:UNIT_GATLINGGUN:49:15:0:0:100', '63:2002:UNIT_RIFLEMAN:51:15:0:30:100', []),
}
B1_CHILD = 'ART_DEF_VEFFECT_TANK_IMPACT_DIRT'
B1_COUNT = 12
NEW_SCALE = 0.14
OFF = ['--no-projectile-child-scale']

REC = re.compile(r'^R .*?kind=EffectStart .*?\bname=(\d+) .*?\bscale=(\S+) .*?\btrig=(-?\d+)')
NAME = re.compile(r'^N (\d+) effect (\S+)')


def is_new(s):
    return abs(s - NEW_SCALE) < 1e-6


def landing_starts(log):
    """(name, scale) -> count of the landing one-shots (EffectStart with trig=-1) in a triggers.log."""
    names, pin = {}, {}
    for line in log.read_text(encoding='utf-8', errors='replace').splitlines():
        m = NAME.match(line)
        if m:
            names[m.group(1)] = m.group(2)
            continue
        m = REC.match(line)
        if m and m.group(3) == '-1':
            s = float(m.group(2))
            key = (names.get(m.group(1), '#' + m.group(1)), NEW_SCALE if is_new(s) else s)
            pin[key] = pin.get(key, 0) + 1
    return pin


def moved(base, new):
    """The pin change from BASE to NEW: ({name: n moved from 1 to 0.14}, other differences)."""
    out, other = {}, []
    names = {k[0] for k in list(base) + list(new)}
    for name in sorted(names):
        b = {s: n for (nm, s), n in base.items() if nm == name}
        w = {s: n for (nm, s), n in new.items() if nm == name}
        k = b.get(1.0, 0) - w.get(1.0, 0)
        if k > 0 and w.get(NEW_SCALE, 0) - b.get(NEW_SCALE, 0) == k:
            b[1.0] = b.get(1.0, 0) - k
            b[NEW_SCALE] = b.get(NEW_SCALE, 0) + k
            out[name] = k
        if {s: n for s, n in b.items() if n} != {s: n for s, n in w.items() if n}:
            other.append(name)
    return out, other


def run(exe, a, att, dfn, extra, out, flags):
    out.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe), '--game', a.game, '--db', a.db, '--out', str(out), '--attacker', att, '--defender', dfn,
           '--seed', a.seed, '--ranged', '--geometry'] + extra + flags
    p = subprocess.run(cmd, capture_output=True, text=True, errors='replace')
    text = (p.stdout + p.stderr).strip()
    tline = next((l for l in text.splitlines() if l.startswith('trigger_scene:')), '')
    ok = p.returncode == 0 and tline.startswith('trigger_scene: OK')
    pin = landing_starts(out / 'triggers.log') if (out / 'triggers.log').is_file() else {}
    return ok, p.returncode, tline, pin, text


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', required=True)
    ap.add_argument('--exe-base', default=None)
    ap.add_argument('--game', required=True)
    ap.add_argument('--db', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--seed', default='1')
    ap.add_argument('--cases', default=','.join(CASES))
    ap.add_argument('--off', action='store_true', help='5095 off on EXE only: --no-projectile-child-scale')
    ap.add_argument('--expect-fail', action='store_true')
    ap.add_argument('--csv', default=None)
    a = ap.parse_args()
    if not pathlib.Path(a.exe).is_file() or (a.exe_base and not pathlib.Path(a.exe_base).is_file()):
        print('missing exe')
        return 2
    flags = OFF if a.off else []
    rows, failed, b1_old = [], 0, None
    for label in [c for c in a.cases.split(',') if c]:
        if label not in CASES:
            print(f'{label}: unknown case')
            return 2
        kind, att, dfn, extra = CASES[label]
        out = pathlib.Path(a.work) / label
        ok, rc, tline, pin, text = run(a.exe, a, att, dfn, extra, out, flags)
        same, moves = '-', {}
        if a.exe_base:
            bout = pathlib.Path(a.work) / 'base' / label
            bok, _, btline, bpin, _ = run(a.exe_base, a, att, dfn, extra, bout, [])
            if a.off:
                try:
                    logs = (out / 'triggers.log').read_bytes() == (bout / 'triggers.log').read_bytes()
                except OSError:
                    logs = False
                same = 'same' if (tline == btline and logs and bok) else 'DIFF(line %s log %s)' % (tline == btline, logs)
            else:
                moves, other = moved(bpin, pin)
                same = ('moved %d' % sum(moves.values())) if (bok and not other) else 'DIFF(%s)' % ','.join(other)
        rule = True
        if label == 'b1':
            dirt_new = pin.get((B1_CHILD, NEW_SCALE), 0)
            dirt_one = pin.get((B1_CHILD, 1.0), 0)
            b1_old = dirt_one == B1_COUNT
            rule = b1_old if a.off else (dirt_new == B1_COUNT and dirt_one == 0)
        good = ok and (a.expect_fail or rule) and (same == '-' or same == 'same' or same.startswith('moved'))
        failed += not good
        at_one = sum(n for (_, s), n in pin.items() if s == 1.0)
        at_new = sum(n for (_, s), n in pin.items() if s == NEW_SCALE)
        rows.append({'case': label, 'kind': kind, 'result': 'pass' if good else 'FAIL', 'identity': same, 'rc': rc,
                     'landing': sum(pin.values()), 'atOne': at_one, 'atNew': at_new, 'moved': sum(moves.values())})
        print('%-3s %-12s %-4s landing=%d atOne=%d at014=%d %s' % (
            label, kind, 'ok' if good else 'FAIL', sum(pin.values()), at_one, at_new, same), flush=True)
        for (name, s), n in sorted(pin.items()):
            print('      pin %s scale=%.6g n=%d' % (name, s, n))
        for name, n in moves.items():
            print('      moved %s n=%d (1 -> 0.14)' % (name, n))
        if not ok:
            print('      ' + text.replace('\n', '\n      ')[-1200:])
    if a.csv and rows:
        with open(a.csv, 'w', newline='', encoding='utf-8') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
    n = len(rows)
    if a.expect_fail:
        passed = failed == 0 and bool(b1_old)
        print('RESULT %s %d/%d (expect-fail: b1 dirt impacts at scale 1: %s)' % (
            'PASS' if passed else 'FAIL', n - failed, n, 'yes' if b1_old else 'no'))
    else:
        passed = failed == 0
        print('RESULT %s %d/%d' % ('PASS' if passed else 'FAIL', n - failed, n))
    return 0 if passed else 1


if __name__ == '__main__':
    sys.exit(main())
