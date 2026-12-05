"""Ticket 5106: a projectile's landing starts ONE entry of its ProjectileEnd event (picked at random when it has
several) at the identity rotation, as the EXE does (effects-server.md 1.1.1 [C]), not every entry oriented by the
flight's last frame, on the install's art (trigger_scene.exe, built by build_trigger_scene.py).

    python -I server/tests/effects/run_end_one_scenes.py --exe TRIGGER_SCENE.EXE --game INSTALL --db DB --work DIR
        [--seed N] [--cases b1,...] [--off] [--exe-base BASE_TRIGGER_SCENE.EXE] [--expect-fail] [--csv OUT.csv]

Each case is one ranged fight with the server's geometry (--ranged --geometry: the product's planner and routes). From
WORK/<case>/triggers.log the tool reads the landing one-shots (EffectStart records with trig=-1: the ProjectileEnd
children and the weapon's HitEffect) with their name, scale, position and orientation.

- The pinned cases (PINS): a weapon whose projectile has a known ProjectileEnd child. A case passes when every start of
  that child is at the identity rotation (orient 0,0,0,1), and, for a child of a several-entry event, when the case's
  landings start one entry each (the count of the event's starts equals the count of the case's landings, taken from
  the weapon's HitEffect starts). With --off (EXE gets --no-projectile-end-one: the key
  render_units_projectile_end_one = 0) the rule is reversed: the child is NOT at the identity (the flight's last frame).
- --exe-base BASE (a trigger_scene built from the branch's base) runs the same arguments on BASE too, without
  --no-projectile-end-one. With --off the `trigger_scene:` line and triggers.log must be byte-identical (the key off
  equals the code before it). Without --off the landing one-shots are compared: a name whose starts are the same on both
  sides (position, scale, orientation) is a hit effect; every other name's starts must be at the identity on EXE, each at
  the position and scale of a base start of that name or of a sibling (`moved n=N dropped n=D`); anything else fails.
  Every case also needs exit 0 and `trigger_scene: OK`.
- --expect-fail is the regression arm (a build before 5106, or --off): it passes when every pinned child is at the
  flight's last frame (not the identity).

Prints one row per case, its landing pins, `RESULT PASS|FAIL n/m`; exit 0 on PASS, 1 on FAIL, 2 on usage. Names from
the install go only into WORK and the console, never into git; the CSV holds counts only. Python standard library.
"""
import argparse
import csv
import pathlib
import re
import subprocess
import sys

# label: (kind, attacker, defender, extra arguments): 5095's cases (the weapons with ProjectileEnd children on
# trigger_scene's flat field)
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
# label: (the child's names (several = the entries of one event), the weapon's HitEffect name or None: one start per
# landing, the landings' count)
# (the install has no VisEffect with more than one ProjectileEnd entry, census of 2026-12-02, effects-server.md 4.1:
# the pick is checked by render/tests/effects/test_projectile.cpp; here every pin is a one-entry event)
PINS = {
    'b1': (('ART_DEF_VEFFECT_TANK_IMPACT_DIRT',), 'ART_DEF_VEFFECT_FIGHTER_MACHINE_GUN_HIT_DIRT'),
    'c1': (('ART_DEF_VEFFECT_CATAPULT_ROCK_IMPACT_DIRT',), None),
    'q1': (('ART_DEF_VEFFECT_TANK_IMPACT_DIRT',), None),
    'a1': (('ART_DEF_VEFFECT_PROJ_ARROW_IMPACT',), None),
}
OFF = ['--no-projectile-end-one']
EPS = 1e-5

REC = re.compile(r'^R .*?kind=EffectStart .*?\bname=(\d+) .*?\bpos=(\S+) scale=(\S+) orient=(\S+) .*?\btrig=(-?\d+)')
NAME = re.compile(r'^N (\d+) effect (\S+)')


def is_identity(q):
    return abs(q[0]) < EPS and abs(q[1]) < EPS and abs(q[2]) < EPS and abs(abs(q[3]) - 1) < EPS


def landing_starts(log):
    """[(name, scale, pos, orient)] of the landing one-shots (EffectStart with trig=-1) of a triggers.log, in order."""
    names, out = {}, []
    for line in log.read_text(encoding='utf-8', errors='replace').splitlines():
        m = NAME.match(line)
        if m:
            names[m.group(1)] = m.group(2)
            continue
        m = REC.match(line)
        if m and m.group(5) == '-1':
            pos = tuple(round(float(x), 3) for x in m.group(2).split(','))
            q = tuple(float(x) for x in m.group(4).split(','))
            out.append((names.get(m.group(1), '#' + m.group(1)), round(float(m.group(3)), 6), pos, q))
    return out


def key(r):
    return (r[0], r[1], r[2], tuple(round(x, 5) for x in r[3]))


def compare(base, new):
    """(moved, dropped, problems): the landing one-shots from BASE to NEW. Names with the same starts on both sides are
    left alone (hit effects); every other start of NEW must be at the identity and take a base start of a changed name
    at its position and scale (siblings of one event share their landing's position)."""
    bk, nk = {}, {}
    for r in base:
        bk.setdefault(r[0], []).append(key(r))
    for r in new:
        nk.setdefault(r[0], []).append(key(r))
    same = {n for n in set(bk) | set(nk) if sorted(bk.get(n, [])) == sorted(nk.get(n, []))}
    pool = {}
    for r in base:
        if r[0] not in same:
            pool.setdefault((r[1], r[2]), []).append(r)
    problems, moved = [], 0
    for r in new:
        if r[0] in same:
            continue
        if not is_identity(r[3]):
            problems.append('%s not at the identity' % r[0])
            continue
        slot = pool.get((r[1], r[2]), [])
        if not slot:
            problems.append('%s at no base landing' % r[0])
            continue
        slot.pop(0)
        moved += 1
    dropped = sum(len(v) for v in pool.values())
    return moved, dropped, problems


def run(exe, a, att, dfn, extra, out, flags):
    out.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe), '--game', a.game, '--db', a.db, '--out', str(out), '--attacker', att, '--defender', dfn,
           '--seed', a.seed, '--ranged', '--geometry'] + extra + flags
    p = subprocess.run(cmd, capture_output=True, text=True, errors='replace')
    text = (p.stdout + p.stderr).strip()
    tline = next((l for l in text.splitlines() if l.startswith('trigger_scene:')), '')
    ok = p.returncode == 0 and tline.startswith('trigger_scene: OK')
    starts = landing_starts(out / 'triggers.log') if (out / 'triggers.log').is_file() else []
    return ok, p.returncode, tline, starts, text


def pin_rule(label, starts, off):
    """(passes, old, text) for a pinned case: `old` = every start of the child is off the identity (the rule before)."""
    if label not in PINS:
        return True, None, ''
    kids, hit = PINS[label]
    ks = [r for r in starts if r[0] in kids]
    at_id = sum(1 for r in ks if is_identity(r[3]))
    landings = sum(1 for r in starts if r[0] == hit) if hit else None
    old = bool(ks) and at_id == 0
    if off:
        good = old
    else:
        good = bool(ks) and at_id == len(ks) and (landings is None or len(kids) == 1 or len(ks) == landings)
    return good, old, 'child=%d atIdentity=%d landings=%s' % (len(ks), at_id, landings)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', required=True)
    ap.add_argument('--exe-base', default=None)
    ap.add_argument('--game', required=True)
    ap.add_argument('--db', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--seed', default='1')
    ap.add_argument('--cases', default=','.join(CASES))
    ap.add_argument('--off', action='store_true', help='5106 off on EXE only: --no-projectile-end-one')
    ap.add_argument('--expect-fail', action='store_true')
    ap.add_argument('--csv', default=None)
    a = ap.parse_args()
    if not pathlib.Path(a.exe).is_file() or (a.exe_base and not pathlib.Path(a.exe_base).is_file()):
        print('missing exe')
        return 2
    flags = OFF if a.off else []
    rows, failed, olds = [], 0, []
    for label in [c for c in a.cases.split(',') if c]:
        if label not in CASES:
            print(f'{label}: unknown case')
            return 2
        kind, att, dfn, extra = CASES[label]
        out = pathlib.Path(a.work) / label
        ok, rc, tline, starts, text = run(a.exe, a, att, dfn, extra, out, flags)
        same, moved, dropped, problems = '-', 0, 0, []
        if a.exe_base:
            bout = pathlib.Path(a.work) / 'base' / label
            bok, _, btline, bstarts, _ = run(a.exe_base, a, att, dfn, extra, bout, [])
            if a.off:
                try:
                    logs = (out / 'triggers.log').read_bytes() == (bout / 'triggers.log').read_bytes()
                except OSError:
                    logs = False
                same = 'same' if (tline == btline and logs and bok) else 'DIFF(line %s log %s)' % (tline == btline, logs)
            else:
                moved, dropped, problems = compare(bstarts, starts)
                same = ('moved %d dropped %d' % (moved, dropped)) if (bok and not problems) else \
                    'DIFF(%s)' % '; '.join(sorted(set(problems))[:6])
        prule, old, ptext = pin_rule(label, starts, a.off)
        if old is not None:
            olds.append(old)
        if a.expect_fail:
            prule = old is not False
        good = ok and prule and (same == '-' or same == 'same' or same.startswith('moved'))
        failed += not good
        n_id = sum(1 for r in starts if is_identity(r[3]))
        rows.append({'case': label, 'kind': kind, 'result': 'pass' if good else 'FAIL', 'identity': same, 'rc': rc,
                     'landing': len(starts), 'atIdentity': n_id, 'moved': moved, 'dropped': dropped})
        print('%-3s %-12s %-4s landing=%d atIdentity=%d %s %s' % (
            label, kind, 'ok' if good else 'FAIL', len(starts), n_id, same, ptext), flush=True)
        pins = {}
        for r in starts:
            k = (r[0], r[1], 'identity' if is_identity(r[3]) else 'frame')
            pins[k] = pins.get(k, 0) + 1
        for (name, s, o), n in sorted(pins.items()):
            print('      pin %s scale=%.6g %s n=%d' % (name, s, o, n))
        if not ok:
            print('      ' + text.replace('\n', '\n      ')[-1200:])
    if a.csv and rows:
        with open(a.csv, 'w', newline='', encoding='utf-8') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
    n = len(rows)
    if a.expect_fail:
        passed = failed == 0 and bool(olds) and all(olds)
        print('RESULT %s %d/%d (expect-fail: pinned children at the last frame: %s)' % (
            'PASS' if passed else 'FAIL', n - failed, n, 'yes' if olds and all(olds) else 'no'))
    else:
        passed = failed == 0
        print('RESULT %s %d/%d' % ('PASS' if passed else 'FAIL', n - failed, n))
    return 0 if passed else 1


if __name__ == '__main__':
    sys.exit(main())
