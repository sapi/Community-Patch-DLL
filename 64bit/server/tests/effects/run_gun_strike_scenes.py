"""Ticket 5060: a gun attacker (stock's fight type 1: both sides have a HasShortRangedAttack member) strikes from its
slots and never runs up to its target (CombatParams::answerer_holds, ticket 0886, unit-combat-server.md 18.54; stock:
23 of 23 type-1 melee attackers did not move in phase 5, 18.15.1), on the install's art (trigger_scene.exe, built by
build_trigger_scene.py). A regression guard: the run-up W90 measured (18.32: strike p95 60.7 world units, stock 14.1)
must not come back.

    python -I server/tests/effects/run_gun_strike_scenes.py --exe TRIGGER_SCENE.EXE --game INSTALL --db DB --work DIR
        [--seed N] [--cases g_rifle,g_tank] [--turns 0,1,2,3] [--csv OUT.csv] [--after-only] [--before-only]

Cases (0557's four recorded gun-attacker pairs, their plots and dice: render/evidence/0042/4776's side arguments), each
with the attacker K = 0, 1, 2, 3 facings away (--attacker-turn K: K >= 1 reforms first, 4745):
  g_rifle  a Rifleman attacks a Gatling gun (0557 s-i3)
  g_inf    an Infantry attacks an Infantry (0557 s-d1)
  g_tank   a Tank attacks an Artillery (0557 s-d2; before 0886 it ran 51 world units and re-approached after its hit)
  g_mech   a Mechanized Infantry attacks a Machine Gun (0557 s-d3)
Each runs twice: `before` with --no-answerer-holds (the rule before 0886) and `after` (the default). `after` passes when
the attacker has no Charge or Approach step (the core's steps, --dump-core), no 1120 (charge) move, and no move before
its first strike other than its reform's runs; `before` must differ (it charges). --after-only runs only the default arm
(on a trigger_scene built before 0886, or with C5_TRIGGER_SCENE_NO_0886=1 set, whose default is the old rule: FAIL by
design, the regression case failing). --before-only runs only `before` and applies the `after` expectation to it (FAIL by
design). Prints one row per case and `RESULT PASS|FAIL n/m`; exit 0 on PASS, 1 on FAIL, 2 on usage. Python standard
library. Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import csv
import pathlib
import subprocess
import sys

CASES = {
    'g_rifle': ('0:1067:UNIT_RIFLEMAN:49:15:0:24:115', '63:1066:UNIT_GATLINGGUN:50:16:0:44:100'),
    'g_inf': ('0:1069:UNIT_INFANTRY:49:15:0:29:125', '63:1068:UNIT_INFANTRY:50:16:0:30:125'),
    'g_tank': ('0:1071:UNIT_TANK:49:15:0:5:100', '63:1070:UNIT_ARTILLERY:50:16:0:100:100'),
    'g_mech': ('0:1073:UNIT_MECHANIZED_INFANTRY:52:12:0:26:125', '63:1072:UNIT_MACHINE_GUN:53:12:0:33:100'),
}
TURNS = '0,1,2,3'


def run_one(a, out, att, dfn, k, off):
    out = pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    cmd = [a.exe, '--game', a.game, '--db', a.db, '--out', str(out), '--attacker', att, '--defender', dfn,
           '--seed', a.seed, '--attacker-turn', k, '--dump-core'] + (['--no-answerer-holds'] if off else [])
    p = subprocess.run(cmd, capture_output=True, text=True, errors='replace')
    text = (p.stdout + p.stderr).strip()
    d = {'ok': p.returncode == 0 and any(l.startswith('trigger_scene: OK') for l in text.splitlines()), 'text': text}
    d['charge_steps'] = d['charges'] = d['moved'] = -1
    d['first_strike'] = -1.0
    if d['ok']:
        aid = att.split(':')[1]
        with open(out / 'steps.csv', newline='', encoding='utf-8') as f:
            steps = [s for s in csv.DictReader(f) if s['id'] == aid]
        with open(out / 'moves.csv', newline='', encoding='utf-8') as f:
            moves = [m for m in csv.DictReader(f) if m['id'] == aid]
        first = min((float(s['time']) for s in steps if s['state'].lower() == 'strike'), default=1e9)
        d['first_strike'] = first
        d['charge_steps'] = sum(1 for s in steps if s['state'].lower() in ('charge', 'approach'))
        d['charges'] = sum(1 for m in moves if m['code'] == '1120')
        # moves before the first strike other than the reform's (a reform step and its run start at the same time)
        reform = {(s['figure'], round(float(s['time']), 4)) for s in steps if s['state'].lower() == 'reform'}
        d['moved'] = sum(1 for m in moves if float(m['t0']) < first - 1e-6 and
                         (m['figure'], round(float(m['t0']), 4)) not in reform)
    return d


def meets(r):
    return r['ok'] and r['charge_steps'] == 0 and r['charges'] == 0 and r['moved'] == 0 and r['first_strike'] < 1e8


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', required=True)
    ap.add_argument('--game', required=True)
    ap.add_argument('--db', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--seed', default='1')
    ap.add_argument('--cases', default=','.join(CASES))
    ap.add_argument('--turns', default=TURNS)
    ap.add_argument('--csv', default=None)
    ap.add_argument('--after-only', action='store_true')
    ap.add_argument('--before-only', action='store_true')
    a = ap.parse_args()
    if not pathlib.Path(a.exe).is_file():
        print('missing ' + a.exe)
        return 2
    want = [c for c in a.cases.split(',') if c]
    for c in want:
        if c not in CASES:
            print(f'{c}: not a case ({",".join(CASES)})')
            return 2
    rows, passed, total = [], 0, 0
    for label in want:
        att, dfn = CASES[label]
        for k in [t for t in a.turns.split(',') if t]:
            name = '%s-k%s' % (label, k)
            b = None if a.after_only else run_one(a, pathlib.Path(a.work) / 'before' / name, att, dfn, k, True)
            r = b if a.before_only else run_one(a, pathlib.Path(a.work) / 'after' / name, att, dfn, k, False)
            ok = meets(r) and (b is None or a.before_only or (b['ok'] and not meets(b)))
            total += 1
            passed += ok
            row = {'case': name, 'result': 'pass' if ok else 'FAIL', 'charge_steps_after': r['charge_steps'],
                   'charges_after': r['charges'], 'moved_after': r['moved'], 'first_strike_after': r['first_strike'],
                   'charges_before': b['charges'] if b else '', 'moved_before': b['moved'] if b else ''}
            rows.append(row)
            print('%-10s %-4s after: chargeSteps=%s charges=%s moved=%s firstStrike=%.3f | before: charges=%s moved=%s' % (
                name, row['result'], r['charge_steps'], r['charges'], r['moved'], r['first_strike'],
                row['charges_before'], row['moved_before']), flush=True)
            for d in (b, r):
                if d is not None and not d['ok']:
                    print('      ' + d['text'].replace('\n', '\n      ')[-1500:])
    if a.csv:
        with open(a.csv, 'w', newline='', encoding='utf-8') as f:
            w = csv.DictWriter(f, fieldnames=sorted(set(k for r in rows for k in r)), extrasaction='ignore')
            w.writeheader()
            w.writerows(rows)
    print('RESULT %s %d/%d' % ('PASS' if passed == total else 'FAIL', passed, total))
    return 0 if passed == total else 1


if __name__ == '__main__':
    sys.exit(main())
