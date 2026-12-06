"""Hermetic tests of the options page's data (one-off 9081): tools/installer/options_schema.py and build_installer.py's
run of the staged server.exe.

    python -I -X utf8 -m unittest discover -s tools/installer/tests -p test_options_schema.py -v

The inputs are the REAL outputs of the options verbs: a stand-in server.exe is built at test time with LLVM clang++ from
tools/installer/tests/standin_server.cpp + server/src/srv_write_options.cpp + options/src/vp64_options.cpp (the same
two files the shipped server.exe links), in a temporary folder under C:/c5-64bit-work/2600/w9081/ (removed at the
end). Refusal cases mutate those outputs. Nothing of the game is read or written; no installer is run.
"""
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
INST = HERE.parent
REPO = INST.parent.parent
sys.path.insert(0, str(INST))
import build_installer as bi  # noqa: E402
import options_schema as osch  # noqa: E402

CLANGXX = Path('C:/Program Files/LLVM/bin/clang++.exe')
SCRATCH_ROOT = Path('C:/c5-64bit-work/2600/w9081')
STATE = {}


def setUpModule():
    if not CLANGXX.is_file():
        raise unittest.SkipTest(f'LLVM clang++ is not at {CLANGXX}')
    SCRATCH_ROOT.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix='t9081-', dir=SCRATCH_ROOT))
    STATE['tmp'] = tmp
    exe = tmp / 'standin' / 'VP64' / 'server.exe'
    exe.parent.mkdir(parents=True)
    r = subprocess.run([str(CLANGXX), '-O1', '-std=c++14', '-I', str(REPO / 'options' / 'include'),
                        '-I', str(REPO / 'server' / 'src'), str(HERE / 'standin_server.cpp'),
                        str(REPO / 'server' / 'src' / 'srv_write_options.cpp'),
                        str(REPO / 'options' / 'src' / 'vp64_options.cpp'), '-o', str(exe)],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError('clang++: ' + r.stdout + r.stderr)
    STATE['exe'] = exe
    ini, schema, sha = bi.run_options_verbs(exe.parent.parent, tmp / 'run')
    STATE['ini'], STATE['schema'], STATE['sha'] = ini, schema, sha


def tearDownModule():
    if 'tmp' in STATE:
        shutil.rmtree(STATE['tmp'], ignore_errors=True)
        try:
            SCRATCH_ROOT.rmdir()
        except OSError:
            pass


def page(config='i3', option_set=None, ini=None, schema=None):
    return osch.build_page(schema if schema is not None else STATE['schema'], ini if ini is not None else STATE['ini'],
                           option_set or {}, config)


def schema_row(key):
    for ln in STATE['schema'].split('\n'):
        if ln.split('\t')[2:3] == [key]:
            return ln
    raise KeyError(key)


def set_schema_field(key, idx, value):
    ln = schema_row(key)
    f = ln.split('\t')
    f[idx] = value
    return STATE['schema'].replace(ln, '\t'.join(f))


class VerbOutput(unittest.TestCase):
    def test_the_ini_is_the_default_file_text(self):
        self.assertTrue(STATE['ini'].startswith('; VP64Options.ini - options of the Vox Populi 64-bit patch.\r\n'))
        self.assertNotIn('\n', STATE['ini'].replace('\r\n', ''))

    def test_schema_rows_in_table_order_and_reserved_ids_left_out(self):
        rows = [ln.split('\t') for ln in STATE['schema'].split('\n') if ln]
        text_rows = [r for r in rows if r[0].startswith('t')]   # ticket 0745: the text options, after the others
        self.assertEqual(rows[-len(text_rows):], text_rows)
        self.assertEqual([r[:8] for r in text_rows], [['t0', 'Shell', 'WindowTitlePrefix', '[VP64] ', '-', '-', '-', '-']])
        rows = rows[:-len(text_rows)]
        ids = [int(r[0]) for r in rows]
        self.assertEqual(ids, sorted(ids))
        self.assertNotIn(3, ids)   # a reserved id (empty key); 14 is FixUnknownWonderBase since 0613
        self.assertNotIn(39, ids)   # ticket 0896 (D316): reserved, was 0784's HideTreadEffect
        self.assertTrue(all(len(r) == 10 for r in rows + text_rows))
        self.assertEqual(ids[-28:], [33, 34, 35, 36, 37, 38, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61])   # plan-ui-scale-option.md: UIScaling, the five sizes, UIScale (55-61); 5175: FixFieldsOverRoads (54); 5159: FixHitlessCityStrike (53); 5146: RoadConnectionAnyOwner (52); 5203: ServerMinimap (51); 4988: AirAnimationMaxSeconds (50); 0959: MaxFrameRate (49); 0925: ModelCaptureStaging (48); 4987: AirRebaseFlight (47); 0891: FixPillageAtOnce (46); ticket 0745: KeyboardHookThread,
                                                                   # LeaderScenes, RenderFrameJobs; ticket 0755: FixSmoothWheel;
                                                                   # 0747: KeepRuns; 39 reserved since 0896 (D316); ticket 0789:
                                                                   # ModelStore; ticket 0787: DeferAIDiplomacy (41) and
                                                                   # EnableGameplayChanges (43); ticket 0797: QuickCombatAnimations
                                                                   # (42); ticket 0807: RoadConnectionLook (44) and
                                                                   # RailConnectionLook (45)
        titles = {r[2]: r[8] for r in rows}   # the owner's titles (2026-11-21), from the table
        self.assertEqual(titles['ServerRenderer'], "Server draws the map's terrain")
        self.assertEqual(titles['EnableBugfixes'], 'Bugfixes')
        self.assertTrue(all(1 <= len(t) <= 45 and not t.endswith('.') for t in titles.values()), titles)
        self.assertTrue(STATE['schema'].endswith('\n') and '\r' not in STATE['schema'])

    def test_usage_and_failure_exit_codes(self):
        exe = STATE['exe']
        self.assertEqual(subprocess.run([str(exe), '--write-options'], capture_output=True).returncode, 2)
        self.assertEqual(subprocess.run([str(exe), '--write-options', 'a', '--x'], capture_output=True).returncode, 2)
        self.assertEqual(subprocess.run([str(exe), '--write-options', 'a', '--write-options', 'b'],
                                        capture_output=True).returncode, 2)
        bad = STATE['tmp'] / 'no-such-folder' / 'x.ini'
        self.assertEqual(subprocess.run([str(exe), '--write-options', str(bad)], capture_output=True).returncode, 1)
        self.assertEqual(subprocess.run([str(exe)], capture_output=True).returncode, 3)   # the stand-in: no verb


class ThePage(unittest.TestCase):
    def test_option_lines_are_the_last_strict_line_of_each_block(self):
        order, blocks = osch.parse_ini(STATE['ini'])
        keys = [k for _s, k, _d, _h in blocks]
        self.assertEqual(len(keys), len(set(keys)))
        self.assertEqual(sorted(keys), sorted(r.split('\t')[2] for r in STATE['schema'].split('\n') if r))
        # the trap: ServerPath's help has the line "; ServerRenderer = 1)." in [Renderer]
        self.assertIn('; ServerRenderer = 1).\r\n', STATE['ini'])
        # [Renderer] three times in the file; [Shell] since ticket 0680's WindowTitlePrefix (main 964849f24; this pin was
        # not updated then and failed on main until ticket 4984, 2026-11-24); [Logs] since ticket 0747's KeepRuns;
        # [Interface] since plan-ui-scale-option.md's UI scale (the whole-number sections come before the text ones)
        self.assertEqual(order, ['Renderer', 'Performance', 'Proxy', 'Logs', 'Interface', 'Shell', 'Extras'])

    def test_interface_scale_tree(self):
        # plan-ui-scale-option.md 3 (the owner, 2026-12-06): "Scale the interface" with the five sizes and the size in use
        # under it (their help's "needs UIScaling = 1"); 1.5x and 2x ticked; UIScale's buttons cover 0..5 one by one
        s = osch.summary(page('i3'))
        i = s.index('[Interface]')
        self.assertEqual(s[i:i + 8], ['[Interface]', '  UIScaling = 1 (checkbox)', '    UIScale125 = 0 (checkbox)',
                                      '    UIScale150 = 1 (checkbox)', '    UIScale200 = 1 (checkbox)',
                                      '    UIScale250 = 0 (checkbox)', '    UIScale300 = 0 (checkbox)',
                                      '    UIScale = 0 (radio 0, 1, 2, 3, 4, 5)'])
        titles = {r.split('\t')[2]: r.split('\t')[8] for r in STATE['schema'].split('\n') if r}
        self.assertEqual([titles[k] for k in ('UIScaling', 'UIScale125', 'UIScale300', 'UIScale')],
                         ['Scale the interface', 'Interface size 1.25x', 'Interface size 3x', 'Interface size in use'])
        # the player's own file starts the page in patch64.iss (OptLoad), not here; the size in use is preselected there
        # (OptUiPreselect), from the ticks and the monitor, until the player or their file chooses it

    def test_tree(self):
        p = page('i3', {('renderer', 'serverunits'): 1, ('performance', 'hiddenembarks'): 1})
        s = osch.summary(p)
        self.assertEqual(s[0], '[Renderer]')
        self.assertIn('  ServerRenderer = 1 (checkbox, locked)', s)
        self.assertEqual(s[s.index('  ServerRenderer = 1 (checkbox, locked)') + 1], '    ServerUnits = 1 (checkbox)')
        self.assertIn('      ServerCombat = 1 (checkbox)', s)               # needs ServerUnits = 1
        self.assertIn('  AiDrainUnordered = 0 (checkbox)', s)               # needs AiSkipVisualDrain = 1 or 2 (no box)
        self.assertIn('  BakedTileCameraRadius = -1 (radio -1, 0..128)', s)
        self.assertIn('  AiUpdateTickMs = 0 (radio 0, 1..100, -1)', s)
        self.assertIn('  HiddenEmbarks = 1 (checkbox)', s)                  # the release's set over the default
        self.assertIn('    ModelStore = 1 (checkbox)', s)                   # ticket 0789: on by default (D255), under
                                                                            # ServerRenderer (it needs the server's renderer)
        ex = s[s.index('[Extras]'):]
        self.assertEqual(ex[1], '  EnableBugfixes = 1 (checkbox)')
        bug = ex[2:ex.index('  EnableVisualAdditions = 0 (checkbox)')]
        self.assertTrue(bug and all(x.startswith('    Fix') for x in bug), bug)
        vis = ex[ex.index('  EnableVisualAdditions = 0 (checkbox)') + 1:ex.index('  EnableGameplayChanges = 0 (checkbox)')]
        self.assertTrue(vis and all(x.startswith('    ') and 'Fix' not in x for x in vis), vis)
        # ticket 0787 (the MC 2026-11-27, #19072): the third switch closes [Extras], its gameplay changes under it
        gp = ex[ex.index('  EnableGameplayChanges = 0 (checkbox)') + 1:]
        self.assertEqual(gp, ['    DeferAIDiplomacy = 0 (checkbox)'])
        # ticket 4983 (D243): the players' garrison option under the visual additions; GarrisonVisible, a test value
        # (Def::testOnly), is on neither the page, the schema nor the default file
        self.assertIn('    PerimeterGarrisons = 0 (checkbox)', vis)
        self.assertFalse(any('GarrisonVisible' in x for x in s), s)
        self.assertNotIn('GarrisonVisible', STATE['schema'])
        self.assertNotIn('GarrisonVisible', STATE['ini'])
        # one-off 9081 (the owner, 2026-11-23): RoadLayout a visual addition, the road options together at the end;
        # ticket 0807: the two city connection options close them (Rail* keys count as road options); ticket 4936:
        # RoadClearance (id 20) after RoadLayout; ticket 5146: RoadConnectionAnyOwner (id 52) last
        self.assertEqual([x.split(' = ')[0].strip() for x in vis[-7:]],
                         ['RoadLayout', 'RoadClearance', 'RoadJunction', 'RoadJitter', 'RoadConnectionLook', 'RailConnectionLook',
                          'RoadConnectionAnyOwner'])
        self.assertIn('    RoadConnectionAnyOwner = 0 (checkbox)', vis)
        self.assertIn('    RoadClearance = 0 (checkbox)', vis)
        self.assertIn('    RoadConnectionLook = 0 (radio 0, 1, 2, 3, 4, 5, 6)', vis)
        self.assertIn('    RailConnectionLook = 0 (radio 0, 1, 2, 3, 4, 5, 6)', vis)
        self.assertIn('    RoadLayout = 0 (radio 0, 1, 2)', vis)
        # D250 (ticket 4984): ShipsMoored's three values, 1 = look (d), 2 = look (b), under the visual switch
        self.assertIn('    ShipsMoored = 0 (radio 0, 1, 2)', vis)
        sm = next(o for o in p.opts if o.key == 'ShipsMoored')
        self.assertEqual((sm.min, sm.max, sm.default, sm.category, sm.parent),
                         (0, 2, 0, osch.CAT_VISUAL, 'EnableVisualAdditions'))
        self.assertEqual([(lo, hi) for lo, hi, _c, _t in sm.values], [(0, 0), (1, 1), (2, 2)])
        self.assertIn('bow to the city', sm.values[1][3] + sm.values[1][2])
        self.assertIn('alongside the shore', sm.values[2][3] + sm.values[2][2])
        self.assertEqual(sum(1 for x in s if not x.startswith('[')), len(p.opts))

    def test_d255_rows(self):
        """Ticket 0745 (D255 G1-G4): the four rows on the page, at the behaviour main had before the keys."""
        p = page('i3')
        s = osch.summary(p)
        self.assertEqual(s[s.index('[Shell]') + 1], '  WindowTitlePrefix = 1 (text checkbox: "[VP64] " or "")')
        px = s[s.index('[Proxy]') + 1:]
        self.assertEqual(px[:3], ['  GuardsWhenOff = 1 (checkbox)', '  KeyboardHookThread = 1 (checkbox)',
                                  '  LeaderScenes = 0 (radio 0, 1, 2)'])
        self.assertIn('  RenderFrameJobs = -1 (radio -1, 0, 1..8)', s[s.index('[Performance]'):s.index('[Proxy]')])
        self.assertIn('  ModelCaptureStaging = 1 (checkbox)', s[s.index('[Performance]'):s.index('[Proxy]')])   # ticket 0925; 1 since 0980 (D340)
        # ticket 0959 (fork #21): the frame-rate cap, two value lines (0 = no limit, 1 to 1000 with a number box), no
        # parent ("Works with ServerRenderer = 1" is no "needs" and names another section's box anyway)
        perf = s[s.index('[Performance]'):s.index('[Proxy]')]
        self.assertIn('  MaxFrameRate = 0 (radio 0, 1..1000)', perf)
        self.assertGreater(perf.index('  MaxFrameRate = 0 (radio 0, 1..1000)'), perf.index('  ModelCaptureStaging = 1 (checkbox)'))
        # ticket 0980 (D340): the AMD fix on by default; the release's option set does not name it, so the page starts ticked
        _i, mc = p.by_key('ModelCaptureStaging')
        self.assertEqual((mc.default, mc.start, mc.min, mc.max, mc.parent), (1, 1, 0, 1, None))
        _i, mf = p.by_key('MaxFrameRate')
        self.assertIsNone(mf.parent)
        self.assertEqual((mf.min, mf.max, mf.default, mf.title), (0, 1000, 0, 'Frame rate limit (pictures a second)'))
        self.assertEqual([v[2] for v in mf.values], ['0 = no limit (default)', '1 to 1000 = at most this many pictures a second, for example 60 or 30'])
        _i, rfj = p.by_key('RenderFrameJobs')
        self.assertIsNone(rfj.parent)   # "needs ServerRenderer = 1" names a box of another section
        self.assertEqual([v[2] for v in rfj.values], ['-1 = automatic (default)', '0 = none', '1 to 8 = that many helper threads'])
        _i, ls = p.by_key('LeaderScenes')
        self.assertIn('about 32 MB', ls.help)
        _i, t = p.by_key('WindowTitlePrefix')
        self.assertEqual((t.text, t.default, t.min, t.max, t.start, t.title, t.values),
                         ('[VP64] ', 1, 0, 1, 1, 'Show [VP64] in the window title', []))
        lines = osch.pascal(p)
        self.assertIn("  Opts.Add('Shell|WindowTitlePrefix|1|0|1|T|1|0|-1|Show [VP64] in the window title|[VP64] ');",
                      lines)
        self.assertIn("  Opts.Add('Proxy|KeyboardHookThread|1|0|1|B|1|0|-1|Keyboard hook off the game''s main thread');",
                      lines)
        self.assertEqual(sum(1 for ln in lines if ln.startswith('  Opts.Add(')), len(p.opts))

    def test_smooth_wheel_row(self):
        """Ticket 0755 (D255): [Extras] FixSmoothWheel, a bugfix checkbox under EnableBugfixes, ticked (default 1)."""
        p = page('i3')
        s = osch.summary(p)
        ex = s[s.index('[Extras]'):]
        bug = ex[2:ex.index('  EnableVisualAdditions = 0 (checkbox)')]
        self.assertEqual(bug[-4], '    FixSmoothWheel = 1 (checkbox)')   # ticket 0891's FixPillageAtOnce, 5159's FixHitlessCityStrike and 5175's FixFieldsOverRoads after it
        _i, o = p.by_key('FixSmoothWheel')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Extras', 0, 1, 1, 1, osch.CAT_BUGFIX, 'EnableBugfixes', 'Trackpad and smooth wheel zoom per notch'))
        self.assertIn("  Opts.Add('Extras|FixSmoothWheel|1|0|1|B|1|0|", ''.join(osch.pascal(p)))

    def test_pillage_at_once_row(self):
        """Ticket 0891 (MC #22209, #22224; D255, D328): [Extras] FixPillageAtOnce, a bugfix checkbox under
        EnableBugfixes, ticked (default 1 by the owner's D328)."""
        p = page('i3')
        s = osch.summary(p)
        ex = s[s.index('[Extras]'):]
        bug = ex[2:ex.index('  EnableVisualAdditions = 0 (checkbox)')]
        self.assertEqual(bug[-3], '    FixPillageAtOnce = 1 (checkbox)')   # ticket 5159's FixHitlessCityStrike and 5175's FixFieldsOverRoads after it
        _i, o = p.by_key('FixPillageAtOnce')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Extras', 0, 1, 1, 1, osch.CAT_BUGFIX, 'EnableBugfixes', 'Pillaged farm fields at once'))
        self.assertIn('pillaged farm', o.help)
        self.assertIn("  Opts.Add('Extras|FixPillageAtOnce|1|0|1|B|1|0|", ''.join(osch.pascal(p)))

    def test_hitless_city_strike_row(self):
        """Ticket 5159 (D255, D169/D170): [Extras] FixHitlessCityStrike, a bugfix checkbox under EnableBugfixes, ticked
        (default 1); 5175's FixFieldsOverRoads after it."""
        p = page('i3')
        s = osch.summary(p)
        ex = s[s.index('[Extras]'):]
        bug = ex[2:ex.index('  EnableVisualAdditions = 0 (checkbox)')]
        self.assertEqual(bug[-2], '    FixHitlessCityStrike = 1 (checkbox)')
        _i, o = p.by_key('FixHitlessCityStrike')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Extras', 0, 1, 1, 1, osch.CAT_BUGFIX, 'EnableBugfixes', 'City attacks without a hit moment end'))
        self.assertIn('Mobile SAM', o.help)
        self.assertIn("  Opts.Add('Extras|FixHitlessCityStrike|1|0|1|B|1|0|", ''.join(osch.pascal(p)))

    def test_fields_over_roads_row(self):
        """Ticket 5175 (fork #45, D255, D169): [Extras] FixFieldsOverRoads, a bugfix checkbox under EnableBugfixes,
        ticked (default 1), the last bugfix row."""
        p = page('i3')
        s = osch.summary(p)
        ex = s[s.index('[Extras]'):]
        bug = ex[2:ex.index('  EnableVisualAdditions = 0 (checkbox)')]
        self.assertEqual(bug[-1], '    FixFieldsOverRoads = 1 (checkbox)')
        _i, o = p.by_key('FixFieldsOverRoads')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Extras', 0, 1, 1, 1, osch.CAT_BUGFIX, 'EnableBugfixes', 'Roads over rice farm fields'))
        self.assertIn('rice', o.help)
        self.assertIn("  Opts.Add('Extras|FixFieldsOverRoads|1|0|1|B|1|0|", ''.join(osch.pascal(p)))

    def test_hide_tread_effect_gone(self):
        """Ticket 0896 (D316, the owner 2026-11-28): [Renderer] HideTreadEffect (ticket 0784) is no option any more: the
        tread filter is a bug fix, always on with ServerUnits = 1. Neither the page, its Pascal rows, the schema nor
        the default ini the server writes carry it; ServerUnits keeps its place."""
        p = page('i3', {('renderer', 'serverunits'): 1})
        s = osch.summary(p)
        self.assertNotIn('HideTreadEffect', s)
        self.assertIn('    ServerUnits = 1 (checkbox)', s)
        self.assertNotIn('HideTreadEffect', ''.join(osch.pascal(p)))
        self.assertNotIn('HideTreadEffect', STATE['schema'])
        self.assertNotIn('HideTreadEffect', STATE['ini'])
        self.assertEqual(p.by_key('HideTreadEffect'), (None, None))
        # a release's option set that still names it is refused at build time, so no installer writes the line
        with self.assertRaises(osch.SchemaError) as cm:
            page('i3', {('renderer', 'hidetreadeffect'): 1})
        self.assertIn('which the schema does not have', str(cm.exception))

    def test_quick_combat_animations_row(self):
        """Ticket 0797 (D270, D255): [Extras] QuickCombatAnimations, a visual addition checkbox under
        EnableVisualAdditions (its help's "Needs ServerUnits = 1" and "ServerCombat = 1" name no switch and no box of
        [Extras]), unticked (default 0), among the visual additions before the road options; not in the release's set."""
        p = page('i3')
        s = osch.summary(p)
        ex = s[s.index('[Extras]'):]
        vis = ex[ex.index('  EnableVisualAdditions = 0 (checkbox)') + 1:]
        self.assertIn('    QuickCombatAnimations = 0 (checkbox)', vis)
        keys = [x.split(' = ')[0].strip() for x in vis]
        self.assertLess(keys.index('PerimeterGarrisons'), keys.index('QuickCombatAnimations'))
        self.assertLess(keys.index('QuickCombatAnimations'), keys.index('RoadLayout'))
        i, o = p.by_key('QuickCombatAnimations')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Extras', 0, 1, 0, 0, osch.CAT_VISUAL, 'EnableVisualAdditions', 'Quick combat animations'))
        self.assertIsNone(o.needs)
        self.assertIn('Needs ServerUnits = 1', ' '.join(o.help.split()))
        self.assertIn("  Opts.Add('Extras|QuickCombatAnimations|0|0|1|B|0|", ''.join(osch.pascal(p)))
        self.assertEqual(schema_row('QuickCombatAnimations').split('\t')[:8],
                         ['42', 'Extras', 'QuickCombatAnimations', '0', '0', '1', '3', '-'])
        self.assertIn('\n; QuickCombatAnimations = 0\n', STATE['ini'].replace('\r\n', '\n'))
        # a release's option set may switch it on, inside its range only
        _i, o = page('i3', option_set={('extras', 'quickcombatanimations'): 1}).by_key('QuickCombatAnimations')
        self.assertEqual(o.start, 1)
        with self.assertRaises(osch.SchemaError) as cm:
            page('i3', option_set={('extras', 'quickcombatanimations'): 2})
        self.assertIn('outside 0 to 1', str(cm.exception))

    def test_defer_ai_diplomacy_row(self):
        """Ticket 0787 (D255; the MC 2026-11-27 on spec O1, #19072): the group "Gameplay changes" is the switch
        [Extras] EnableGameplayChanges (category 1, unticked, default 0), last in [Extras]; DeferAIDiplomacy (category 4,
        unticked, default 0) under it; its help names every effect the owner accepted (acceptance 2) and no other switch."""
        p = page('i3')
        i, sw = p.by_key('EnableGameplayChanges')
        self.assertEqual((sw.section, sw.min, sw.max, sw.default, sw.start, sw.category, sw.parent, sw.title),
                         ('Extras', 0, 1, 0, 0, osch.CAT_SWITCH, None, 'Gameplay changes'))
        j, o = p.by_key('DeferAIDiplomacy')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title, o.needs),
                         ('Extras', 0, 1, 0, 0, osch.CAT_GAMEPLAY, 'EnableGameplayChanges', 'AI diplomacy waits for your turn',
                          None))
        self.assertTrue(o.binary and not sw.locked and not o.locked)
        flat = ' '.join(o.help.split())
        for effect in ("you see the AI's contacts only at the start of your turn",
                       'an AI that offers peace keeps attacking for the rest of its turn',
                       'an offer may be rebalanced or withdrawn by your turn',
                       "pacts and deals you accept start in your turn, not in the AI's",
                       'the AI reacts to your answers a turn later',
                       'Single player and hot seat only', 'Not kept in saves'):
            self.assertIn(effect, flat)
        self.assertEqual([m.group(1) for m in osch.NEEDS_RE.finditer(flat)], ['EnableGameplayChanges'])
        self.assertEqual(schema_row('DeferAIDiplomacy').split('\t')[:8],
                         ['41', 'Extras', 'DeferAIDiplomacy', '0', '0', '1', '4', '-'])
        self.assertEqual(schema_row('EnableGameplayChanges').split('\t')[:8],
                         ['43', 'Extras', 'EnableGameplayChanges', '0', '0', '1', '1', '-'])
        pas = ''.join(osch.pascal(p))
        self.assertIn("  Opts.Add('Extras|EnableGameplayChanges|0|0|1|B|0|0|-1|Gameplay changes');", pas)
        self.assertIn(f"  Opts.Add('Extras|DeferAIDiplomacy|0|0|1|B|0|0|{i}|AI diplomacy waits for your turn');", pas)
        # the display order: the switch at level 1, the member at level 2 right after it, both the last of [Extras]
        items = [it for it in p.items if it[0] == 'O']
        self.assertEqual(items[-2:], [('O', 1, i), ('O', 2, j)])
        ini = STATE['ini'].replace('\r\n', '\n')
        self.assertTrue(ini.endswith('\n; DeferAIDiplomacy = 0\n'), ini[-200:])
        self.assertLess(ini.index('\n; EnableVisualAdditions = 0\n'), ini.index('\n; EnableGameplayChanges = 0\n'))
        self.assertLess(ini.index('\n; EnableGameplayChanges = 0\n'), ini.index('\n; FixUnknownWonderBase = 1\n'))
        # a release's option set may set them, inside their range only
        q = page('i3', option_set={('extras', 'enablegameplaychanges'): 1, ('extras', 'deferaidiplomacy'): 1})
        self.assertEqual((q.by_key('EnableGameplayChanges')[1].start, q.by_key('DeferAIDiplomacy')[1].start), (1, 1))
        with self.assertRaises(osch.SchemaError) as cm:
            page('i3', option_set={('extras', 'deferaidiplomacy'): 2})
        self.assertIn('outside 0 to 1', str(cm.exception))

    def test_keep_runs_row(self):
        """Ticket 0747 (D255 G5): [Logs] KeepRuns, its own section after [Performance] and before [Shell]; one radio
        button "1 to 100" with the page's number box (the default 10 in it); not in the option set."""
        p = page('i3')
        s = osch.summary(p)
        self.assertIn('[Logs]', s)
        self.assertEqual(s[s.index('[Logs]') + 1], '  KeepRuns = 10 (radio 1..100)')
        self.assertLess(s.index('[Performance]'), s.index('[Logs]'))
        self.assertLess(s.index('[Logs]'), s.index('[Shell]'))
        i, o = p.by_key('KeepRuns')
        self.assertEqual((o.section, o.min, o.max, o.default, o.start, o.category, o.parent, o.title),
                         ('Logs', 1, 100, 10, 10, osch.CAT_NONE, None, 'How many diagnostic logs are kept'))
        self.assertEqual([(lo, hi) for lo, hi, _c, _t in o.values], [(1, 100)])
        self.assertTrue(o.values[0][2].startswith('1 to 100 = keep that many of each'), o.values[0][2])
        lines = osch.pascal(p)
        self.assertIn("  Opts.Add('Logs|KeepRuns|10|1|100|R|10|0|-1|How many diagnostic logs are kept');", lines)
        self.assertIn(f"  Vals.Add('{i}|1|100|1 to 100 = keep that many of each (default 10); the newest is always kept');",
                      lines)
        # a release's option set may set it like any whole-number option, inside its range only
        _i, o = page('i3', option_set={('logs', 'keepruns'): 25}).by_key('KeepRuns')
        self.assertEqual(o.start, 25)
        with self.assertRaises(osch.SchemaError) as cm:
            page('i3', option_set={('logs', 'keepruns'): 0})
        self.assertIn('outside 1 to 100', str(cm.exception))

    def test_text_rows_refused(self):
        """Ticket 0745: a text row that the page could not carry, or that disagrees with the default file."""
        def refused(fragment, **kw):
            with self.assertRaises(osch.SchemaError) as cm:
                page(**kw)
            self.assertIn(fragment, str(cm.exception))
        refused('the default file has [Shell] WindowTitlePrefix',
                ini=STATE['ini'].replace('; WindowTitlePrefix = "[VP64] "\r\n', '; WindowTitlePrefix = "[X] "\r\n'))
        refused('no option line for WindowTitlePrefix',
                ini=STATE['ini'].replace('; WindowTitlePrefix = "[VP64] "\r\n', '; WindowTitlePrefix = [VP64]\r\n'))
        refused('is not at most 64 bytes', schema=set_schema_field('WindowTitlePrefix', 3, 'a|b'))
        refused('is not at most 64 bytes', schema=set_schema_field('WindowTitlePrefix', 3, 'x' * 65))
        refused('is not t<id>', schema=set_schema_field('WindowTitlePrefix', 4, '0'))
        refused('its title', schema=set_schema_field('WindowTitlePrefix', 8, ''))
        refused('a whole-number row after a text row',
                schema=STATE['schema'] + schema_row('WhiteFogMask').replace('WhiteFogMask', 'WhiteFogMask2') + '\n')
        refused('the text option [Shell] WindowTitlePrefix', option_set={('shell', 'windowtitleprefix'): 0})

    def test_server_renderer_follows_the_configuration(self):
        for cfg, want in (('thin', 0), ('i2', 1), ('i3', 1)):
            _i, o = page(cfg).by_key('ServerRenderer')
            self.assertTrue(o.locked)
            self.assertEqual(o.start, want, cfg)

    def test_pascal_data(self):
        lines = osch.pascal(page())
        self.assertEqual(lines[0], 'procedure P64OptData(Opts, Help, Vals, Items: TStringList);')
        self.assertIn("  Opts.Add('Renderer|ServerRenderer|0|0|1|B|1|1|-1|Server draws the map''s terrain');", lines)
        self.assertIn("  Items.Add('S|Extras');", lines)
        self.assertTrue(any(ln.startswith("  Vals.Add('0|0|128|0 to 128 = ") for ln in lines))
        self.assertTrue(any("map''s terrain" in ln and '#13#10' in ln for ln in lines))

    def test_one_line_value_form(self):
        o = osch.Opt(0, 'Extras', 'X', 0, 0, 2, 3, None, 'Text.\n  0 = off (default). 1 = on (needs Y = 1). 2 = more.')
        v = osch.value_lines(o)
        self.assertEqual([(a, b) for a, b, _c, _t in v], [(0, 0), (1, 1), (2, 2)])
        self.assertEqual(v[0][2], '0 = off (default)')
        self.assertEqual(osch.covers(o, v), '')


class Refusals(unittest.TestCase):
    def refused(self, fragment, **kw):
        with self.assertRaises(osch.SchemaError) as cm:
            page(**kw)
        self.assertIn(fragment, str(cm.exception))

    def test_default_differs(self):
        self.refused('the default file has [Renderer] BakedTileCameraRadius = 5',
                     ini=STATE['ini'].replace('; BakedTileCameraRadius = -1\r\n', '; BakedTileCameraRadius = 5\r\n'))

    def test_ini_lacks_a_key(self):
        self.refused('no option line for WhiteFogMask',
                     ini=STATE['ini'].replace('; WhiteFogMask = 1\r\n', '; WhiteFogMask = 1 (x)\r\n'))

    def test_ini_names_an_unknown_key(self):
        self.refused('the schema does not name', ini=STATE['ini'].replace('; WhiteFogMask = 1\r\n', '; WhiteFog = 1\r\n'))

    def test_ini_uncommented_line(self):
        self.refused('not a comment', ini=STATE['ini'].replace('; WhiteFogMask = 1\r\n', 'WhiteFogMask = 1\r\n'))

    def test_help_differs(self):
        self.refused("WhiteFogMask: the default file's help differs",
                     ini=STATE['ini'].replace('; Whether the patch gives the game', '; Whether the patch lends the game'))

    def test_schema_malformed(self):
        self.refused('fields, 10 expected', schema=STATE['schema'] + 'x\ty\n')
        self.refused('is not id, section', schema=STATE['schema'].replace('t0\tShell', 'tx\tShell'))
        self.refused('unknown escape', schema=set_schema_field('WhiteFogMask', 9, 'a\\qb'))

    def test_every_row_needs_a_title(self):
        for bad in ('', 'Textures for models.', 'x' * 46, 'a|b', 'a\\tb'):
            self.refused('its title', schema=set_schema_field('WhiteFogMask', 8, bad))
        self.assertEqual(page(schema=set_schema_field('WhiteFogMask', 8, 'x' * 45)).by_key('WhiteFogMask')[1].title,
                         'x' * 45)

    def test_radio_values_must_cover_the_range_once(self):
        self.refused('the values end at 127, the range at 128',   # a range end moved: 0 to 127 leaves 128 out
                     schema=STATE['schema'].replace('0 to 128 = only', '0 to 127 = only'),
                     ini=STATE['ini'].replace('0 to 128 = only', '0 to 127 = only'))
        self.refused('listed twice',
                     schema=STATE['schema'].replace('0 to 128 = only', '-1 to 128 = only'),
                     ini=STATE['ini'].replace('0 to 128 = only', '-1 to 128 = only'))
        self.refused('the values end at 1, the range at 2',   # a checkbox made 0..2 without a value line for 2
                     schema=set_schema_field('HiddenEmbarks', 5, '2'))
        o = osch.Opt(0, 'Renderer', 'X', 0, 0, 2, 0, None, 'No value lines at all.')
        self.assertIn('lists no value lines', osch.covers(o, osch.value_lines(o)))
        self.assertIn('the value 1 is not listed', osch.covers(o, [(0, 0, '', ''), (2, 2, '', '')]))

    def test_option_set_checked(self):
        self.refused('which the schema does not have', option_set={('renderer', 'nosuch'): 1})
        self.refused('which `vp64helper on` sets', option_set={('renderer', 'serverrenderer'): 1})
        self.refused('outside 0 to 1', option_set={('renderer', 'serverunits'): 2})
        self.refused('which the schema does not have', option_set={('performance', 'serverunits'): 1})

    def test_extras_name_one_switch(self):
        sch = STATE['schema'].replace('(also needs EnableVisualAdditions = 1)', '(also needs EnableBugfixes = 1)')
        ini = STATE['ini'].replace('(also needs EnableVisualAdditions = 1)', '(also needs EnableBugfixes = 1)')
        self.refused('two categories of extras name the same switch', schema=sch, ini=ini)

    def test_gameplay_change_names_another_switch(self):
        """Ticket 0787: a gameplay change whose help names another category's switch is refused (its category's switch
        would be two), and so is one that names no switch; category 5 does not exist."""
        for other in ('EnableVisualAdditions', 'EnableBugfixes'):
            sch = STATE['schema'].replace('(also needs EnableGameplayChanges = 1)', f'(also needs {other} = 1)')
            ini = STATE['ini'].replace('(also needs EnableGameplayChanges = 1)', f'(also needs {other} = 1)')
            self.refused('two categories of extras name the same switch', schema=sch, ini=ini)
        sch = STATE['schema'].replace('(also needs EnableGameplayChanges = 1)', '(also with the switch on)')
        ini = STATE['ini'].replace('(also needs EnableGameplayChanges = 1)', '(also with the switch on)')
        self.refused('the extra DeferAIDiplomacy names 0 category switches', schema=sch, ini=ini)
        self.refused('is not id, section', schema=set_schema_field('DeferAIDiplomacy', 6, '5'))

    def test_needs_cycle(self):
        sch = set_schema_field('RoadLayout', 7, 'FixAirBases')   # ticket 4940: was FixRoadLayout
        sch = sch.replace(schema_row('FixAirBases'), '\t'.join(
            schema_row('FixAirBases').split('\t')[:7] + ['RoadLayout'] + schema_row('FixAirBases').split('\t')[8:]))
        self.refused('in a circle', schema=sch)

    def test_option_set_file_rows(self):
        with self.assertRaises(osch.SchemaError):
            osch.parse_option_set('Renderer\tServerUnits\n')
        with self.assertRaises(osch.SchemaError):
            osch.parse_option_set('Renderer\tServerUnits\t1\r\nrenderer\tserverunits\t0\r\n')
        self.assertEqual(osch.parse_option_set('# c\r\nRenderer\tServerUnits\t1\r\n'), {('renderer', 'serverunits'): 1})


class BuildRun(unittest.TestCase):
    def test_a_server_without_the_verb_is_refused(self):
        d = STATE['tmp'] / 'old' / 'std'
        (d / 'VP64').mkdir(parents=True)
        shutil.copyfile(Path('C:/Windows/System32/where.exe'), d / 'VP64' / 'server.exe')
        with self.assertRaises(bi.Refused) as cm:
            bi.run_options_verbs(d, STATE['tmp'] / 'old-run')
        self.assertIn('older than one-off 9081', str(cm.exception))
        (d / 'VP64' / 'server.exe').write_bytes(b'MZ not a program')
        with self.assertRaises(bi.Refused):
            bi.run_options_verbs(d, STATE['tmp'] / 'old-run2')
        (d / 'VP64' / 'server.exe').unlink()
        with self.assertRaises(bi.Refused) as cm:
            bi.run_options_verbs(d, STATE['tmp'] / 'old-run3')
        self.assertIn('is missing', str(cm.exception))

    def test_variants_must_agree(self):
        pay = STATE['tmp'] / 'pay'
        for v in ('std', 'm43'):
            (pay / v / 'VP64').mkdir(parents=True)
            shutil.copyfile(STATE['exe'], pay / v / 'VP64' / 'server.exe')
        lines, rec = bi.options_page(pay, {'std': None, 'm43': None}, STATE['tmp'] / 'out1', 'thin')
        self.assertEqual(rec['server_exe_sha256'], {'std': STATE['sha'], 'm43': STATE['sha']})
        self.assertEqual(rec['option_set'], None)
        self.assertTrue(lines[0].startswith('procedure P64OptData'))
        orig = bi.run_options_verbs

        def other(variant_dir, run_dir):
            ini, schema, sha = orig(variant_dir, run_dir)
            return (ini, schema.replace('\t-1\t-1\t128\t', '\t-1\t-1\t127\t'), sha) if variant_dir.name == 'm43' \
                else (ini, schema, sha)
        bi.run_options_verbs = other
        try:
            with self.assertRaises(bi.Refused) as cm:
                bi.options_page(pay, {'std': None, 'm43': None}, STATE['tmp'] / 'out2', 'thin')
            self.assertIn('another options schema', str(cm.exception))
        finally:
            bi.run_options_verbs = orig


if __name__ == '__main__':
    unittest.main()
