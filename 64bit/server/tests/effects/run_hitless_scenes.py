"""Ticket 5121: a strike whose clip has no hit trigger lands (CombatParams::hitless_strike_lands, unit-combat-server.md
"5121"), on the install's art (trigger_scene.exe, built by build_trigger_scene.py).

    python -I server/tests/effects/run_hitless_scenes.py --exe TRIGGER_SCENE.EXE --game INSTALL --db DB --work DIR
        [--exe-base BASE_TRIGGER_SCENE.EXE] [--seeds 1,2,3,4,5,6] [--cases scout,sam] [--base-only] [--key0]

Cases (facing the defender, attacker turn 0; the plots are trigger_scene's flat field):
  scout  VP's Scout (2/2173, 0 -> 20) charges a barbarian Spearman (63/2753, 0 -> 25): the 4780 soak's fight seq 175995.
         The Scout's 1140 clip (Scout_Charge_Attack) has no Action and no Transfer trigger.
  sam    the Mobile SAM (0/4096, 0 -> 10) attacks a city (63:city:0, 0 -> 20 of 200): 4781's live K2, fight seq 496. Its
         1160 clip is its AttackA, whose Action triggers the trigger file lists under 1100 only.
EXE (built with 5121, the switch on by default) passes a case's seed when the fight ends under HOLD_BAR seconds and the
attacker's strikes with the hitless code land (at least one hit of that code). --exe-base (a trigger_scene.exe built
without 5121, or with the switch off) passes a seed when the fight is at the 12.000 s limit and no strike of that code
lands: the rule before 5121, the failing case on main. --base-only runs only the base arm (with --exe-base) and applies
its expectation; without --exe-base, --base-only applies the base expectation to EXE (FAIL by design on a 5121 build,
PASS on a main build: the case failing on main).
Ticket 5159: --key0 adds an arm that runs EXE with --no-hitless-city-strike ([Extras] FixHitlessCityStrike = 0,
CombatParams::hitless_city_strike_lands off). Its expectation: the sam case (code 1160) as the base (stock's hold to
12.000 s, no 1160 landed); the scout case (code 1140) as the on arm (it lands: the key leaves the 1140 alone).
Prints one row per case and seed and `RESULT PASS|FAIL n/m`; exit 0 on PASS, 1 on FAIL, 2 on usage. Python standard
library. Own code (GPL-3.0-or-later).
"""
import argparse
import csv
import pathlib
import re
import subprocess
import sys

HOLD_BAR = 6.0     # seconds: on a 5121 build both cases end in 2.1-3.4 s (offline, 2026-12-02); main holds to 12.000
LIMIT = 12.0
CASES = {
    'scout': ('2:2173:UNIT_SCOUT:10:10:0:20:100', '63:2753:UNIT_BARBARIAN_SPEARMAN:11:10:0:25:100', '1140'),
    'sam': ('0:4096:UNIT_MOBILE_SAM:50:15:0:10:100', '63:city:0:51:15:-:20:200', '1160'),
}


def run_one(a, exe, out, att, dfn, seed, extra=()):
    out = pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    cmd = [exe, '--game', a.game, '--db', a.db, '--out', str(out), '--attacker', att, '--defender', dfn,
           '--seed', seed, '--attacker-turn', '0', '--dump-core'] + list(extra)
    p = subprocess.run(cmd, capture_output=True, text=True, errors='replace')
    text = (p.stdout + p.stderr).strip()
    d = {'ok': p.returncode == 0 and any(l.startswith('trigger_scene: OK') for l in text.splitlines())}
    m = re.search(r'elapsed=([0-9.]+)', text)
    d['end'] = float(m.group(1)) if m else -1.0
    d['strikes'] = d['hits'] = -1
    if d['ok']:
        player = att.split(':')[0]
        with open(out / 'steps.csv', newline='', encoding='utf-8') as f:
            steps = [s for s in csv.DictReader(f) if s['player'] == player and s['state'].lower() == 'strike']
        with open(out / 'hits.csv', newline='', encoding='utf-8') as f:
            hits = [h for h in csv.DictReader(f) if h['player'] == player]
        d['steps'] = steps
        d['hitrows'] = hits
    return d


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--exe', required=True)
    ap.add_argument('--exe-base')
    ap.add_argument('--game', required=True)
    ap.add_argument('--db', required=True)
    ap.add_argument('--work', required=True)
    ap.add_argument('--seeds', default='1,2,3,4,5,6')
    ap.add_argument('--cases', default='scout,sam')
    ap.add_argument('--base-only', action='store_true')
    ap.add_argument('--key0', action='store_true')
    a = ap.parse_args()
    cases = [c for c in a.cases.split(',') if c]
    if any(c not in CASES for c in cases):
        print('unknown case in --cases', file=sys.stderr)
        return 2
    arms = []
    if not a.base_only:
        arms.append(('on', a.exe, False, ()))
    if a.key0:
        arms.append(('key0', a.exe, None, ('--no-hitless-city-strike',)))   # 5159: base for 1160, on for the rest
    if a.exe_base:
        arms.append(('base', a.exe_base, True, ()))
    elif a.base_only:
        arms.append(('base', a.exe, True, ()))
    work = pathlib.Path(a.work)
    passed = total = 0
    for c in cases:
        att, dfn, code = CASES[c]
        for seed in [s for s in a.seeds.split(',') if s]:
            for arm, exe, base, extra in arms:
                if base is None:
                    base = code == '1160'
                d = run_one(a, exe, work / c / ('s%s-%s' % (seed, arm)), att, dfn, seed, extra)
                total += 1
                if not d['ok']:
                    print('%s s%s %s: FAIL trigger_scene did not run cleanly (end %.3f)' % (c, seed, arm, d['end']))
                    continue
                strikes = sum(1 for s in d['steps'] if s['code'] == code)
                landed = sum(1 for h in d['hitrows'] if h['code'] == code)
                if base:
                    good = abs(d['end'] - LIMIT) < 1e-6 and landed == 0 and strikes > 0
                else:
                    good = d['end'] < HOLD_BAR and landed > 0
                passed += good
                print('%s s%s %s: %s end=%.3f strikes_%s=%d landed_%s=%d' %
                      (c, seed, arm, 'PASS' if good else 'FAIL', d['end'], code, strikes, code, landed))
    ok = passed == total and total > 0
    print('RESULT %s %d/%d' % ('PASS' if ok else 'FAIL', passed, total))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
