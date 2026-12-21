"""The installer's art step: after the patch is installed, vp64uiart.exe (64bit/uiart/) makes the sharper interface
images for the interface sizes the player ticked (VP64Options.ini [Interface] UIScaling, UIScale125 ... UIScale300), and
the installer places its output with P64PlaceUiArt (install.iss): the package VP64_HiDPI_Art\\... under
<game>\\Assets\\DLC\\, the stores ui-art\\<pct>\\... under <game>\\VP64\\, each file recorded in the install record (dir /
added with SHA-256), so that the removal (and the removal an update does first) takes them away like every other file.

    python -m pytest 64bit/tools/installer/tests/test_uiart_step.py -q        (C5_ISCC = Inno Setup 6.2.2's ISCC.exe)

What runs where:
  * StagingTests, ScriptTests: standard library only, nothing built (build_installer.py's staging; the scripts' text).
  * PlaceUiArtTests: compile tests/uiart_step_test.iss with Inno Setup 6.2.2 (C5_ISCC, else build_installer.ISCC; the
    pinned SHA-256 is checked) and run it silently: the REAL P64PlaceUiArt / P64ReadRecord / P64Revert of install.iss,
    on synthetic folders whose names hold spaces and non-ASCII characters. Skipped without Inno Setup.
  * SetupTests: a REAL installer, built by build_installer.py (in this process, --test-build, install.iss) from a
    synthetic take_release work folder and x64 layout, run silently in test mode (/P64TEST=1) on synthetic My Games and
    game folders. Its vp64uiart.exe is a stand-in (built at test time with LLVM clang++) that runs this file with
    --standin-uiart: it records its command line and writes synthetic output (or fails with the exit code the test
    asks for), so that the whole step (UiArtSizes, the run, the placement, the finished page) runs for real. The
    staged server.exe is the options verbs' stand-in (standin_server.cpp, as test_options_schema.py builds it).
    Skipped without Inno Setup or clang++.
Nothing of the game is read or written; every tree is synthetic, under the user's temp folder (removed at the end).
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
INST = HERE.parent
REPO = INST.parent.parent

PKG = 'VP64_HiDPI_Art'
STORES = 'ui-art'
SIZES = (125, 150, 200, 250, 300)


# the stand-in's per-texture report (synthetic)
REPORT = b'#origin\tname\tformat\tw\th\tmips\ttagged\tverdict\treason\thash\nstand-in\ta.dds\t-\t-\t-\t-\t-\texcluded\tsynthetic\t-\n'


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def generator_files(sizes):
    """The stand-in generator's output for the sizes given: {files.txt path: bytes}. Synthetic bytes, no game data."""
    files = {
        PKG + '\\' + PKG + '_0.Civ5Pkg': b'<package/>',
        PKG + '\\Art\\A.dds': b'synthetic A' * 40,
        PKG + '\\Art\\Sub\\B.dds': b'synthetic B' * 10,
    }
    for pct in sizes:
        files['%s\\%d\\index.bin' % (STORES, pct)] = b'synthetic index %d' % pct
        files['%s\\%d\\a.uia' % (STORES, pct)] = b'synthetic store %d ' % pct * 20
    return files


def standin_uiart(argv) -> int:
    """The stand-in vp64uiart.exe (its native shim runs `python -I <this file> --standin-uiart <its arguments>`): the
    generator's command line and exit codes, synthetic output. VP64_TEST_UIART_CALLS = a file that gets one JSON line
    per run (the arguments); VP64_TEST_UIART_EXIT = the exit code to give (default 0: write the output)."""
    opts = {}
    i = 0
    while i < len(argv):
        if not argv[i].startswith('--') or i + 1 >= len(argv):
            return 2
        opts[argv[i][2:]] = argv[i + 1]
        i += 2
    calls = os.environ.get('VP64_TEST_UIART_CALLS')
    if calls:
        with open(calls, 'a', encoding='utf-8') as f:
            f.write(json.dumps(argv) + '\n')
    log = open(opts['log'], 'w', encoding='utf-8') if 'log' in opts else None

    def say(s):
        if log:
            log.write(s + '\n')

    try:
        if any(k not in opts for k in ('game', 'out', 'sizes')):
            say('error: usage')
            return 2
        sizes = [int(s) for s in opts['sizes'].split(',')]
        if any(s not in SIZES for s in sizes):
            say('error: a size not in the list')
            return 2
        code = int(os.environ.get('VP64_TEST_UIART_EXIT', '0'))
        if code:
            say('stand-in: sizes %s' % opts['sizes'])
            say('error: synthetic failure for the test (exit %d)' % code)
            return code
        out = Path(opts['out'])
        part = Path(opts['out'] + '.partial')
        if out.exists() or part.exists():
            say('error: the output folder exists')
            return 5
        files = generator_files(sizes)
        for rel, data in files.items():
            p = part / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        (part / 'files.txt').write_bytes(''.join('%s\t%s\n' % (r, sha(d)) for r, d in sorted(files.items()))
                                         .encode('utf-8'))
        part.rename(out)
        say('stand-in: %d files for sizes %s' % (len(files), opts['sizes']))
        if 'log' in opts:
            Path(os.path.splitext(opts['log'])[0] + '.tsv').write_bytes(REPORT)
        return 0
    finally:
        if log:
            log.close()


if __name__ == '__main__' and sys.argv[1:2] == ['--standin-uiart']:
    sys.exit(standin_uiart(sys.argv[2:]))

sys.path.insert(0, str(INST))
import build_installer as bi  # noqa: E402
sys.path.insert(0, str(HERE))
import rename_retry_header as rrh  # noqa: E402  (Task 25: the one rename retry, from the shared header)

ISS = INST / 'patch64.iss'
INSTALL_ISS = INST / 'install.iss'
STUB_ISS = INST / 'install_stub.iss'
TEST_ISS = HERE / 'uiart_step_test.iss'
CLANGXX = Path('C:/Program Files/LLVM/bin/clang++.exe')
# folder names with spaces and non-ASCII characters, as a player's game or user folder can have
ODD = 'Spiel \u00fcn\u00ef Ordner \u0434\u0430'
WARN = 'WARNING: sharper interface images not installed: '
FINISHED = ('The sharper interface images could not be installed (the patch itself is installed): details are in the '
            'install log.')
NO_KEYS = 'ui art: no interface sizes chosen, step skipped'


def find_iscc():
    for c in (os.environ.get('C5_ISCC'), bi.ISCC):
        if c and Path(c).is_file() and bi.sha256_file(Path(c)) == bi.ISCC_SHA256:
            return Path(c)
    return None


ISCC = find_iscc()


def tree(p: Path):
    return sorted(str(q.relative_to(p)) for q in p.rglob('*')) if p.is_dir() else []


def write_list(src: Path, files: dict, lines=None):
    src.mkdir(parents=True, exist_ok=True)
    for rel, data in files.items():
        p = src / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
    if lines is None:
        lines = ['%s\t%s' % (rel, sha(data)) for rel, data in files.items()]
    (src / 'files.txt').write_bytes(('\r\n'.join(lines) + '\r\n').encode('utf-8'))


# ------------------------------------------------------------------------------------------------- the build script

class StagingTests(unittest.TestCase):
    def layout(self, root: Path, uiart: bool):
        (root / 'bin').mkdir(parents=True)
        (root / 'bin' / bi.FONTS).write_bytes(b'fixture: vp64fonts.exe')
        if uiart:
            (root / 'bin' / bi.UIART).write_bytes(b'fixture: vp64uiart.exe')
        return root

    def test_build_stages_generator(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            layout = self.layout(t / 'x64', True)
            exe = bi.require_uiart(layout, 'work')
            self.assertEqual(exe, layout / 'bin' / 'vp64uiart.exe')
            self.assertEqual(bi.UIART, 'vp64uiart.exe')
            pack = t / 'pack'
            pack.mkdir()
            manifest = b'{"release": "x"}'
            (pack / 'manifest.json').write_bytes(manifest)
            for n in ('proxy.dll', 'helper.exe'):
                (t / n).write_bytes(b'fixture ' + n.encode())
            work = types.SimpleNamespace(proxy=t / 'proxy.dll', helper=t / 'helper.exe',
                                         fonts=layout / 'bin' / bi.FONTS, uiart=exe, pack=pack, config='thin',
                                         options=None, manifest_bytes=manifest)
            dst = t / 'payload' / 'std'
            bi.stage_variant(work, dst, b'notice')
            # beside the fonts generator in {tmp}\payload\<variant>\ (the variant folder is extracted whole)
            self.assertEqual((dst / 'vp64uiart.exe').read_bytes(), b'fixture: vp64uiart.exe')
            self.assertTrue((dst / bi.FONTS).is_file())
            listed = {(v, rel) for v, rel, _h, _n in bi.payload_files(t / 'payload')}
            self.assertIn(('std', 'vp64uiart.exe'), listed, 'the payload list (and so payload.iss) names the generator')

    def test_build_refuses_without_generator(self):
        with tempfile.TemporaryDirectory() as t:
            layout = self.layout(Path(t) / 'x64', False)
            with self.assertRaises(bi.Refused) as cm:
                bi.require_uiart(layout, 'work')
            self.assertIn('vp64uiart.exe', str(cm.exception))
            with self.assertRaises(bi.Refused):
                bi.require_uiart(Path(t) / 'no-such-layout', 'work')

    def test_work_requires_it(self):
        text = (INST / 'build_installer.py').read_text(encoding='utf-8')
        self.assertIn('self.uiart = require_uiart(self.layout, self.path)', text)
        self.assertIn("'uiart_sha256': sha256_file(w.uiart)", text)

    def test_notice_names_the_generator_in_the_licence_line(self):
        import notices
        saved = notices.licence_texts, notices.helper_zlib_text   # ticket 5456: vp64helper.exe's zlib too
        notices.licence_texts = lambda deps_dir=None: ('lua text', 'zlib text')
        notices.helper_zlib_text = lambda deps_dir=None: ('1.3.1', 'helper zlib text')
        try:
            text = notices.notice(release_name='r', vp_version='1', tools_commit='a' * 40, fork_commit='b' * 40,
                                  shell_config='release', inno_licence='inno text')
        finally:
            notices.licence_texts, notices.helper_zlib_text = saved
        text = text.decode('utf-8') if isinstance(text, bytes) else text
        licence = text[text.index('Licence: the patch'):].split('is free', 1)[0]
        for name in ('vp64fonts.exe', 'vp64uiart.exe', 'VP64Server.exe'):
            self.assertIn(name, licence)


# ------------------------------------------------------------------------------------------------- the scripts' text

class ScriptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.main = ISS.read_text(encoding='utf-8')
        cls.inst = INSTALL_ISS.read_text(encoding='utf-8')
        cls.stub = STUB_ISS.read_text(encoding='utf-8')
        cls.step = cls.main[cls.main.index('procedure UiArtStep;'):cls.main.index('procedure FontsStep;')]

    def test_runs_after_the_fonts_step_only_after_a_successful_install(self):
        self.assertEqual(self.main.count('\n      UiArtStep;'), 1)
        i = self.main.index('\n      UiArtStep;')
        self.assertTrue(self.main[:i].rstrip().endswith('FontsStep;'), self.main[i - 200:i])

    def test_command_line(self):
        for part in ("'--game ' + FontsQuote(GameDir)",
                     "' --mods ' + FontsQuote(AddBackslash(MyGames) + 'MODS')",
                     "' --db ' + FontsQuote(AddBackslash(MyGames) + 'cache\\Civ5DebugDatabase.db')",
                     "' --out ' + FontsQuote(OutDir)",
                     "' --sizes ' + Sizes",
                     "' --log ' + FontsQuote(LogFile)"):
            self.assertIn(part, self.step)
        self.assertIn("UiArtExeName = 'vp64uiart.exe';", self.main)
        self.assertIn("ExpandConstant('{tmp}\\payload\\') + Variant + '\\' + UiArtExeName", self.step)
        self.assertIn("ExpandConstant('{tmp}\\') + UiArtOutName", self.step)
        self.assertIn("UiArtOutName = 'uiart-out';", self.main)
        self.assertIn("UiArtLogName = 'uiart-log.txt';", self.main)

    def test_failure_is_one_warning_and_never_fails_the_install(self):
        self.assertEqual(self.step.count("Log('WARNING: "), 1)
        self.assertIn("Log('" + WARN + "' + Err);", self.step)
        self.assertIn("UiArtNote := '" + FINISHED + "';", self.step)
        self.assertNotIn('P64Exit', self.step)
        self.assertNotIn('RaiseException', self.step)
        self.assertIn('P64UiArtCopyLog(LogFile)', self.step)

    def test_skip_line_and_options_file(self):
        self.assertIn("Log('" + NO_KEYS + "');", self.step)
        self.assertIn("AddBackslash(MyGames) + 'VP64Options.ini'", self.step)
        self.assertIn('function UiArtSizes(const OptionsIni: String): String;', self.main)

    def test_finished_page_has_the_note(self):
        fill = self.main[self.main.index('procedure FinishedFill;'):self.main.index('procedure FinishedSelfTest')]
        self.assertIn("if UiArtNote <> '' then\n      Details := Details + UiArtNote + #13#10#13#10;", fill)
        self.assertLess(fill.index('FontsNote + '), fill.index('UiArtNote + '))

    def test_main_script_deletes_only_its_own_temp_folder(self):
        import re
        for m in re.finditer(r'DelTree\(([^,]+),', self.step):
            self.assertIn(m.group(1).strip(), ('OutDir', "OutDir + '.partial'"))
        for m in re.finditer(r'DeleteFile\((\w+)', self.step):
            self.assertIn(m.group(1), ('LogFile', 'ReportTmp', 'Report'))

    def test_report_is_kept_in_the_logs_folder(self):
        self.assertIn("UiArtReportName = 'uiart-log.tsv';", self.main)
        self.assertIn("ReportTmp := ExpandConstant('{tmp}\\') + UiArtReportName;", self.step)
        self.assertIn("Report := AddBackslash(MyGames) + 'Logs\\VP64\\' + UiArtReportName;", self.step)
        self.assertIn('FileCopy(ReportTmp, Report, False)', self.step)
        # the stale report goes before the run, and before either skip (review M6), the temporary copy after it
        run = self.step.index('Exec(Exe, Args')
        self.assertLess(self.step.index('DeleteFile(Report);'), run)
        self.assertLess(self.step.index('DeleteFile(Report);'), self.step.index("Log('" + NO_KEYS + "');"))
        self.assertLess(self.step.index('DeleteFile(Report);'), self.step.index('Sizes := UiArtSizes(Ini);'))
        self.assertGreater(self.step.rindex('DeleteFile(ReportTmp);'), run)
        self.assertIn("P64DelTreeSafe(AddBackslash(MyGames) + 'Logs\\VP64');", self.inst, 'the removal takes it away')

    def test_record_is_written_before_the_first_file_is_placed(self):
        body = self.inst[self.inst.index('function P64PlaceUiArt'):]
        first_record = body.index('P64WriteRecord(P64RecordFile(H.MyGames), H, Full, True, E2)')
        self.assertLess(first_record, body.index('P64PlaceFile('))
        self.assertIn('P64WriteRecord(P64RecordFile(H.MyGames), H, E, True, E2)', body[body.index('except'):],
                      'a failed step puts the original record back')
        self.assertIn('if P64FaultKill then', body)

    def test_stub_has_the_same_interface(self):
        sig = 'function P64PlaceUiArt(const OutDir, GameDir: String; var Err: String): Boolean;'
        self.assertIn(sig, self.stub)
        self.assertIn(sig, self.inst)
        for s in ('P64UiArtSummary: String;', 'P64UiArtLeftOut: String;',
                  'procedure P64UiArtCopyLog(const FileName: String);'):
            self.assertIn(s, self.stub)
            self.assertIn(s, self.inst)


# ------------------------------------------------------------------------------------------------- P64PlaceUiArt itself

def compile_step_exe(out: Path) -> Path:
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(ISCC), '/Q', '/DP64Out=' + str(out), str(TEST_ISS)], capture_output=True, text=True,
                       errors='replace')
    if r.returncode != 0:
        raise AssertionError('ISCC failed on uiart_step_test.iss: ' + (r.stdout + r.stderr)[-2000:])
    return out / 'uiart_step_test.exe'


def run_step_exe(tc, exe, root, mg, game, src, remove=False, fault=0, kill=False, genlog=None, again=None, seed=False):
    res, log = root / 'result.txt', root / 'setup.log'
    for p in (res, log):
        if p.exists():
            p.unlink()
    cmd = [str(exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/MG=' + str(mg), '/GAME=' + str(game),
           '/SRC=' + str(src), '/RES=' + str(res), '/LOG=' + str(log)]
    if remove:
        cmd.append('/REMOVE=1')
    if fault:
        cmd.append('/FAULT=%d' % fault)
    if kill:
        cmd.append('/KILL=1')
    if genlog:
        cmd.append('/GENLOG=' + str(genlog))
    if again:
        cmd.append('/AGAIN=' + str(again))
    if seed:
        cmd.append('/SEED=1')
    subprocess.run(cmd, capture_output=True, timeout=300)
    tc.assertTrue(res.is_file(), 'no result file; log: ' + (log.read_text(encoding='utf-8-sig', errors='replace')[-2000:]
                                                             if log.is_file() else '(none)'))
    d = {'entry': [], 'h2': []}
    for ln in res.read_text(encoding='utf-8-sig').splitlines():
        r = ln.split('|')
        if r[0] == 'entry':
            d['entry'].append((r[1], r[2], r[3] if len(r) > 3 else ''))
            d['h2'].append(r[4] if len(r) > 4 else '')
        elif r[0]:
            d[r[0]] = '|'.join(r[1:])
    d['log'] = log.read_text(encoding='utf-8-sig', errors='replace') if log.is_file() else ''
    return d


@unittest.skipUnless(ISCC, 'Inno Setup 6.2.2 (the pinned ISCC.exe) is not installed')
class PlaceUiArtTests(unittest.TestCase):
    FILES = generator_files((150, 200))

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='t11-'))
        cls.exe = compile_step_exe(cls.tmp / 'exe')
        cls.n = 0

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('C5_KEEP_SCRATCH') == '1':
            print('scratch kept: %s' % cls.tmp, file=sys.stderr)
        else:
            shutil.rmtree(cls.tmp, ignore_errors=True)

    def case(self, files=None, list_lines=None, dlc=True, existing=None):
        """A My Games folder, a game folder and the generator's output folder, all under names with spaces and non-ASCII
        characters. existing = {path under the game folder: bytes} put there before the step."""
        type(self).n += 1
        root = self.tmp / ('case%d %s' % (self.n, ODD))
        mg, game, src = root / ('My Games ' + ODD), root / ('Civ V ' + ODD), root / ('uiart-out ' + ODD)
        mg.mkdir(parents=True)
        (game / 'Assets' / 'DLC' if dlc else game).mkdir(parents=True)
        write_list(src, self.FILES if files is None else files, list_lines)
        for rel, data in (existing or {}).items():
            (game / rel).parent.mkdir(parents=True, exist_ok=True)
            (game / rel).write_bytes(data)
        return types.SimpleNamespace(root=root, mg=mg, game=game, src=src, dlc=game / 'Assets' / 'DLC',
                                     vp64=game / 'VP64')

    def run_step(self, c, **kw):
        return run_step_exe(self, self.exe, c.root, c.mg, c.game, c.src, **kw)

    def dest(self, c, rel):
        return (c.dlc / rel) if rel.startswith(PKG + '\\') else (c.vp64 / rel)

    def test_places_both_prefixes_and_records_every_file(self):
        c = self.case()
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        for rel, data in self.FILES.items():
            self.assertEqual(self.dest(c, rel).read_bytes(), data, rel)
        self.assertEqual([p for p in tree(c.game) if p.endswith('.p64tmp')], [])
        added = {p: h for k, p, h in r['entry'] if k == 'added'}
        self.assertEqual(added, {str(self.dest(c, rel)): sha(d) for rel, d in self.FILES.items()})
        dirs = [p for k, p, _h in r['entry'] if k == 'dir']
        pkg, stores = c.dlc / PKG, c.vp64 / STORES
        self.assertEqual(sorted(dirs), sorted(str(p) for p in (pkg, pkg / 'Art', pkg / 'Art' / 'Sub', c.vp64, stores,
                                                               stores / '150', stores / '200')))
        self.assertLess(dirs.index(str(c.vp64)), dirs.index(str(stores)), 'outermost first')
        self.assertLess(dirs.index(str(stores)), dirs.index(str(stores / '150')))
        self.assertEqual(len(dirs), len(set(dirs)), 'each folder once')
        # the record names every folder and file before the first file is placed
        first_place = r['log'].index('P64: placed ')
        self.assertLess(r['log'].index('ui art: the install record now names the'), first_place)
        self.assertIn('placed ' + str(c.dlc / PKG / 'Art' / 'A.dds'), r['log'])   # the P64PlaceFile route
        self.assertIn('3 files placed in ' + str(pkg), r['summary'])
        self.assertIn('4 files placed in ' + str(stores), r['summary'])
        self.assertEqual(r['leftout'], '')

    def test_removed_with_patch_and_vp64_kept_when_not_ours(self):
        # <game>\VP64 created by the step: removed with it. <game>\VP64 that existed before (the patch's other files):
        # not recorded, kept with its files
        c = self.case()
        r = self.run_step(c, remove=True)
        self.assertEqual((r['result'], r['revert']), ('True', 'True'), r)
        self.assertFalse((c.dlc / PKG).exists())
        self.assertFalse(c.vp64.exists(), 'created by this install, removed when empty')
        self.assertTrue(c.dlc.is_dir())
        c2 = self.case(existing={'VP64\\other.txt': b'the patch\'s other file'})
        r2 = self.run_step(c2, remove=True)
        self.assertEqual((r2['result'], r2['revert']), ('True', 'True'), r2)
        self.assertNotIn(str(c2.vp64), [p for k, p, _h in r2['entry'] if k == 'dir'])
        self.assertEqual(tree(c2.vp64), ['other.txt'])
        self.assertFalse((c2.dlc / PKG).exists())

    def test_the_install_record_keeps_every_field_of_its_lines(self):
        # the step writes the record again (its lines and the plan): a 'replaced' line keeps its H2, which the removal
        # checks the patch's DLL against; also when the step fails and the record is put back
        for fault in (0, 2):
            with self.subTest(fault=fault):
                c = self.case()
                r = self.run_step(c, seed=True, fault=fault)
                self.assertEqual(r['result'], 'False' if fault else 'True', r)
                self.assertEqual(r['entry'][0][0], 'replaced')
                self.assertEqual((r['entry'][0][2], r['h2'][0]), ('a' * 64, 'b' * 64))

    def test_bad_list_places_nothing(self):
        good = sha(b'x')
        bad = {
            'a path with ..': STORES + '\\150\\..\\..\\Evil.uia\t' + good,
            'a .. segment in the package': PKG + '\\..\\Evil.dds\t' + good,
            'outside both prefixes': 'Other\\Evil.dds\t' + good,
            'the fonts folder': 'VP64_HiDPI_Fonts\\Evil.dds\t' + good,
            'absolute': 'C:\\Evil.dds\t' + good,
            'rooted': '\\' + PKG + '\\Evil.dds\t' + good,
            'no sha': PKG + '\\Art\\A.dds',
            'a short sha': PKG + '\\Art\\A.dds\t' + good[:60],
            'a sha not hex': PKG + '\\Art\\A.dds\t' + 'g' * 64,
            'a wrong sha': PKG + '\\Art\\A.dds\t' + good,
            'a missing file': STORES + '\\150\\Gone.uia\t' + good,
            'no lines': None,
            'a non-ASCII name': PKG + '\\Art\\Spiel\u00e4.dds\t' + good,
            'a control character': PKG + '\\Art\\A\x01.dds\t' + good,
        }
        for what, line in bad.items():
            with self.subTest(what):
                lines = [] if line is None else ['%s\t%s' % (r, sha(d)) for r, d in self.FILES.items()] + [line]
                c = self.case(list_lines=lines)
                before = tree(c.game)
                r = self.run_step(c)
                self.assertEqual(r['result'], 'False', r)
                self.assertTrue(r['err'], 'an error text')
                if what in ('a non-ASCII name', 'a control character'):
                    self.assertIn('not printable ASCII', r['err'])
                self.assertEqual(tree(c.game), before, 'nothing placed')
                self.assertEqual(r['entry'], [], 'nothing recorded')
                self.assertEqual(r['summary'], '')

    def test_failure_midway_takes_back_what_was_placed(self):
        for n in (1, 4, len(self.FILES)):
            with self.subTest(fault_at=n):
                c = self.case()
                before = tree(c.game)
                r = self.run_step(c, fault=n)
                self.assertEqual(r['result'], 'False', r)
                self.assertIn('injected fault', r['err'])
                self.assertEqual(tree(c.game), before, 'the placed files and folders are gone again')
                self.assertEqual(r['entry'], [], 'the record is as before the step')
                self.assertIn('taking back', r['log'])

    def test_killed_step_leaves_folders_the_removal_takes_away(self):
        for n in (1, 4, len(self.FILES)):
            with self.subTest(killed_after_file=n):
                c = self.case()
                before = tree(c.game)
                r = self.run_step(c, fault=n, kill=True, remove=True)
                self.assertEqual(r['result'], 'False', r)
                placed = [ln for ln in r['log'].splitlines() if 'P64: placed ' in ln]
                self.assertEqual(len(placed), n, 'the killed step had placed %d files when it stopped' % n)
                self.assertIn('left as a killed process would leave it', r['log'])
                added = sorted(p for k, p, _h in r['entry'] if k == 'added')
                self.assertEqual(added, sorted(str(self.dest(c, rel)) for rel in self.FILES), 'every planned file')
                self.assertEqual(r['revert'], 'True', r)
                self.assertEqual(tree(c.game), before, 'the removal takes away everything the killed step left')

    def test_unrecorded_package_folder_skips_only_the_package(self):
        c = self.case(existing={'Assets\\DLC\\' + PKG + '\\mine.dds': b"somebody else's art"})
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        self.assertEqual(tree(c.dlc / PKG), ['mine.dds'])
        self.assertTrue(r['leftout'].startswith('left out: ' + str(c.dlc / PKG) + ' exists'), r)
        self.assertNotIn(str(c.dlc / PKG), [p for _k, p, _h in r['entry']])
        for rel, data in self.FILES.items():
            if rel.startswith(STORES):
                self.assertEqual((c.vp64 / rel).read_bytes(), data)
        self.assertEqual(len([1 for k, _p, _h in r['entry'] if k == 'added']), 4)

    def test_unrecorded_stores_folder_skips_only_the_stores(self):
        c = self.case(existing={'VP64\\' + STORES + '\\mine.txt': b'not ours'})
        r = self.run_step(c, remove=True)
        self.assertEqual(r['result'], 'True', r)
        self.assertTrue(r['leftout'].startswith('left out: ' + str(c.vp64 / STORES) + ' exists'), r)
        self.assertEqual(len([1 for k, _p, _h in r['entry'] if k == 'added']), 3)
        self.assertTrue(all(PKG in p for _k, p, _h in r['entry']), r['entry'])
        self.assertEqual(r['revert'], 'True', r)
        self.assertEqual(tree(c.vp64), [STORES, STORES + '\\mine.txt'])
        self.assertFalse((c.dlc / PKG).exists())

    def test_both_roots_taken_place_nothing_and_succeed(self):
        c = self.case(existing={'Assets\\DLC\\' + PKG + '\\mine.dds': b'x', 'VP64\\' + STORES + '\\mine.txt': b'y'})
        before = tree(c.game)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        self.assertEqual(tree(c.game), before)
        self.assertEqual(r['entry'], [])
        self.assertIn(str(c.dlc / PKG), r['leftout'])
        self.assertIn(str(c.vp64 / STORES), r['leftout'])

    def test_roots_named_by_the_record_are_left_as_they_are(self):
        c = self.case()
        again = c.root / 'again'
        write_list(again, generator_files((300,)))
        r = self.run_step(c, again=again)
        self.assertEqual((r['result'], r['result2']), ('True', 'True'), r)
        self.assertIn('already in place', r['summary2'])
        self.assertEqual(r['leftout2'], '')
        self.assertFalse((c.vp64 / STORES / '300').exists())

    def test_generator_log_lines_land_in_the_setup_log(self):
        c = self.case()
        g = c.root / 'gen-log.txt'
        g.write_text('stage one\nerror: Civ5DebugDatabase.db: cannot open it\n\n' + 'x' * 600 + '\n', encoding='utf-8')
        r = self.run_step(c, genlog=g)
        self.assertIn('P64: ui art: generator: stage one', r['log'])
        self.assertIn('P64: ui art: generator: error: Civ5DebugDatabase.db: cannot open it', r['log'])
        self.assertIn('x' * 500 + '...', r['log'])
        self.assertNotIn('x' * 501, r['log'])
        c2 = self.case()
        r2 = self.run_step(c2, genlog=c2.root / 'no-such-log.txt')
        self.assertIn('P64: ui art: the generator left no log', r2['log'])

    def test_no_dlc_folder_fails_cleanly(self):
        c = self.case(dlc=False)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'False', r)
        self.assertIn('Assets', r['err'])
        self.assertEqual(tree(c.game), [])
        self.assertEqual(r['entry'], [])

    def test_slash_separators_are_accepted(self):
        lines = ['%s\t%s' % (rel.replace('\\', '/'), sha(d)) for rel, d in self.FILES.items()]
        c = self.case(list_lines=lines)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        for rel, data in self.FILES.items():
            self.assertEqual(self.dest(c, rel).read_bytes(), data)


    def move(self, src, dst):
        root = Path(tempfile.mkdtemp(prefix='mv ', dir=self.tmp))
        res, log = root / 'res.txt', root / 'setup.log'
        subprocess.run([str(self.exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/MOVESRC=' + str(src),
                        '/MOVEDST=' + str(dst), '/RES=' + str(res), '/LOG=' + str(log)], capture_output=True, timeout=120)
        d = dict(ln.split('|', 1) for ln in res.read_text(encoding='utf-8-sig').splitlines() if '|' in ln)
        return d, log.read_text(encoding='utf-8-sig', errors='replace')

    def test_rename_retries_only_while_the_file_is_held(self):
        # P64MoveFileRetry (P64PlaceFile, P64WriteRecord; ticket 5233): a destination held open (as an antivirus scan
        # holds it) is tried again rrh.RETRIES times, rrh.WAIT_MS apart (common/include/vp64_rename_retry.h); a
        # permanent error (a folder that does not exist) returns at once; a read-only destination is refused at once,
        # not retried
        root = self.tmp / ('move ' + ODD)
        root.mkdir()
        d, log = self.move(root / 'a.tmp', root / 'a.txt')
        self.assertEqual(d['move'], 'True', log[-2000:])
        self.assertEqual((root / 'a.txt').read_bytes(), b'moved')
        d, log = self.move(root / 'b.tmp', root / 'no such folder' / 'b.txt')
        self.assertEqual((d['move'], d['code']), ('False', '3'), log[-2000:])
        self.assertNotIn('rename refused', log)
        held = root / 'held.txt'
        held.write_bytes(b'held')
        with open(held, 'rb'):   # no FILE_SHARE_DELETE: the rename over it is refused while it is open
            d, log = self.move(root / 'c.tmp', held)
        self.assertEqual(d['move'], 'False', log[-2000:])
        self.assertIn(d['code'], ('5', '32'))
        self.assertEqual(log.count('LOUD: rename refused (error'), rrh.RETRIES, log[-2000:])
        self.assertIn('retry %d of %d in %d ms' % (rrh.RETRIES, rrh.RETRIES, rrh.WAIT_MS), log)
        self.assertEqual(log.count('LOUD: rename still refused after %d retries' % rrh.RETRIES), 1)
        ro = root / 'read-only.txt'
        ro.write_bytes(b'ro')
        os.chmod(ro, stat.S_IREAD)
        try:
            d, log = self.move(root / 'd.tmp', ro)
        finally:
            os.chmod(ro, stat.S_IREAD | stat.S_IWRITE)
        self.assertEqual((d['move'], d['code']), ('False', '5'), log[-2000:])
        self.assertIn('not retried: the target is read-only', log)
        self.assertNotIn('LOUD: rename refused', log)


# ------------------------------------------------------------------------------------------------- UiArtSizes

SIZES_ISS = '''; generated by test_uiart_step.py: patch64.iss's UiArtKey, UiArtChosen and UiArtSizes, as they are
[Setup]
AppName=P64 ui art sizes test
AppVersion=1
DefaultDirName={tmp}\\p64uiartsizes
PrivilegesRequired=lowest
OutputDir=%(out)s
OutputBaseFilename=uiart_sizes_test
Compression=none
Uninstallable=no
CreateAppDir=no
DisableProgramGroupPage=yes
DisableWelcomePage=yes
DisableDirPage=yes

[Code]
%(code)s

function InitializeSetup: Boolean;
var
  Ini: String;
begin
  Result := False;
  Ini := ExpandConstant('{param:INI|}');
  if UiArtChosen(Ini) then
    SaveStringsToUTF8File(ExpandConstant('{param:RES|}'), ['chosen|1', 'sizes|' + UiArtSizes(Ini)], False)
  else
    SaveStringsToUTF8File(ExpandConstant('{param:RES|}'), ['chosen|0', 'sizes|' + UiArtSizes(Ini)], False);
end;
'''


@unittest.skipUnless(ISCC, 'Inno Setup 6.2.2 (the pinned ISCC.exe) is not installed')
class UiArtSizesTests(unittest.TestCase):
    """patch64.iss's own UiArtSizes (its text, cut out of the script) in a small compiled Setup: no clang++ needed."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='t11z-'))
        main = ISS.read_text(encoding='utf-8')
        code = main[main.index('{ One key of the [Interface] section'):main.index('{ The art step, after the fonts step')]
        iss = cls.tmp / 'uiart_sizes_test.iss'
        iss.write_text(SIZES_ISS % {'out': cls.tmp, 'code': code}, encoding='utf-8')
        r = subprocess.run([str(ISCC), '/Q', str(iss)], capture_output=True, text=True, errors='replace')
        if r.returncode != 0:
            raise AssertionError('ISCC failed on the sizes test: ' + (r.stdout + r.stderr)[-2000:])
        cls.exe = cls.tmp / 'uiart_sizes_test.exe'
        cls.n = 0

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def sizes(self, text):
        type(self).n += 1
        d = self.tmp / ('c%d %s' % (self.n, ODD))
        d.mkdir()
        ini, res = d / 'VP64Options.ini', d / 'res.txt'
        if text is not None:
            ini.write_bytes(text.encode('utf-8'))
        subprocess.run([str(self.exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/INI=' + str(ini), '/RES=' + str(res)],
                       capture_output=True, timeout=120)
        r = dict(ln.split('|', 1) for ln in res.read_text(encoding='utf-8-sig').splitlines())
        return r['chosen'] == '1', r['sizes']

    def test_the_four_cases(self):
        self.assertEqual(self.sizes(interface_ini(1, (1, 1, 1, 1, 1))), (True, '125,150,200,250,300'))
        self.assertEqual(self.sizes(interface_ini(0, (1, 1, 1, 1, 1))), (True, ''))
        self.assertEqual(self.sizes(interface_ini(1, (0, 0, 0, 0, 0))), (True, ''))
        self.assertEqual(self.sizes(None), (False, ''))
        self.assertEqual(self.sizes('[Renderer]\r\nSomething = 1\r\n'), (False, ''))
        self.assertEqual(self.sizes('[Interface]\r\n; UIScaling = 1\r\nUIScale = 2\r\n'), (False, ''))

    def test_defaults_and_spelling(self):
        self.assertEqual(self.sizes('[Interface]\r\nUIScaling=1\r\n'), (True, '150,200'))
        self.assertEqual(self.sizes('\ufeff[interface]\r\nuiscaling = "1" ; on\r\nUIScale300 = 1\r\nUIScale150 = 0\r\n'
                                    '[Other]\r\nUIScale250 = 1\r\n'), (True, '200,300'))
        self.assertEqual(self.sizes('[Interface]\r\nUIScaling = 2\r\n'), (True, ''))


# ------------------------------------------------------------------------------------------------- the whole installer

STANDIN_CPP = r'''// a test-only stand-in vp64uiart.exe: runs test_uiart_step.py --standin-uiart with the same arguments
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <string>

static std::wstring Env(const wchar_t* name)
{
	static wchar_t buf[32768];
	const DWORD n = GetEnvironmentVariableW(name, buf, 32768);
	return (n > 0 && n < 32768) ? std::wstring(buf, n) : std::wstring();
}

int main()
{
	const std::wstring py = Env(L"VP64_TEST_PYTHON");
	const std::wstring script = Env(L"VP64_TEST_STANDIN");
	if (py.empty() || script.empty())
		return 3;
	const wchar_t* p = GetCommandLineW();
	bool quoted = false;
	while (*p && (quoted || (*p != L' ' && *p != L'\t')))
	{
		if (*p == L'"')
			quoted = !quoted;
		++p;
	}
	std::wstring cmd = L"\"" + py + L"\" -I \"" + script + L"\" --standin-uiart" + p;
	STARTUPINFOW si = {};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi = {};
	if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
		return 3;
	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD code = 3;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return static_cast<int>(code);
}
'''
TAG = 'Release-9.9.9'
VP_DLL = b'synthetic Vox Populi 32-bit DLL (a test fixture, not a program)'


def clang(args, what):
    r = subprocess.run([str(CLANGXX), '-O1', '-std=c++14'] + args, capture_output=True, text=True)
    if r.returncode != 0:
        raise AssertionError('clang++ (%s): %s' % (what, r.stdout + r.stderr))


def make_work(root: Path) -> Path:
    """A synthetic take_release work folder (state.json, the pack, the build's proxy and helper) and x64 layout (bin/
    with vp64fonts.exe and the stand-in vp64uiart.exe). The pack's server.exe is the options verbs' stand-in."""
    layout = root / 'layout'
    (layout / 'bin').mkdir(parents=True)
    (layout / 'bin' / bi.FONTS).write_bytes(b'fixture: vp64fonts.exe (never run: the fonts box is not ticked)')
    src = root / 'standin_uiart.cpp'
    src.write_text(STANDIN_CPP, encoding='utf-8')
    clang([str(src), '-o', str(layout / 'bin' / bi.UIART)], 'vp64uiart stand-in')
    proxy = layout / 'proxy' / 'bin'
    proxy.mkdir(parents=True)
    (proxy / bi.PROXY).write_bytes(b'fixture: the 32-bit proxy')
    (proxy / bi.HELPER).write_bytes(b'fixture: vp64helper.exe')
    pack = root / 'pack'
    pack.mkdir()
    clang(['-I', str(REPO / 'options' / 'include'), '-I', str(REPO / 'server' / 'src'), str(HERE / 'standin_server.cpp'),
           str(REPO / 'server' / 'src' / 'srv_write_options.cpp'), str(REPO / 'options' / 'src' / 'vp64_options.cpp'),
           '-o', str(pack / 'server.exe')], 'server stand-in')
    (pack / 'CvGameCore_Expansion2_x64.dll').write_bytes(b'fixture: the x64 DLL')
    (pack / 'purity.json').write_bytes(b'{}')
    manifest = {'format': 1, 'release': TAG, 'major_civs': 22,
                'x64_dll': {'file': 'CvGameCore_Expansion2_x64.dll',
                            'sha256': bi.sha256_file(pack / 'CvGameCore_Expansion2_x64.dll')},
                'purity': {'file': 'purity.json', 'sha256': bi.sha256_file(pack / 'purity.json')},
                'files': {'server.exe': bi.sha256_file(pack / 'server.exe')},
                'x86_dlls': [{'file': 'CvGameCore_Expansion2.dll', 'sha256': sha(VP_DLL)}]}
    (pack / 'manifest.json').write_text(json.dumps(manifest, indent=1), encoding='utf-8')
    work = root / 'work'
    work.mkdir()
    state = {'tag': TAG, 'stages': [
        {'name': 'build', 'status': 'ok', 'outputs': {'proxy_dll': str(proxy / bi.PROXY), 'x64_layout': str(layout)}},
        {'name': 'pack', 'status': 'ok', 'outputs': {'pack': str(pack), 'manifest': str(pack / 'manifest.json')}}]}
    (work / 'state.json').write_text(json.dumps(state, indent=1), encoding='utf-8')
    return work


def build_setup(root: Path) -> Path:
    """build_installer.py on the synthetic work folder, in this process (the third-party licence texts stubbed: they
    are read from archives this test does not need), --test-build, the real install.iss."""
    import notices
    work = make_work(root)
    out = root / 'out'
    saved = notices.licence_texts
    notices.licence_texts = lambda deps_dir=None: ('lua licence (test)', 'zlib licence (test)')
    try:
        rc = bi.main(['--work', str(work), '--out', str(out), '--test-build', '--release-name', 'uiart-test',
                      '--install-inc', 'install.iss', '--iscc', str(ISCC)])
    finally:
        notices.licence_texts = saved
    if rc != 0:
        raise AssertionError('build_installer.py exit %d (iscc.log: %s)' % (
            rc, (out / 'iscc.log').read_text(encoding='utf-8', errors='replace')[-2000:]
            if (out / 'iscc.log').is_file() else '-'))
    rec = json.loads((out / 'build-record.json').read_text(encoding='utf-8'))
    return out / rec['exe']['file']


def interface_ini(scaling=1, ticks=(0, 1, 1, 0, 0)):
    lines = ['; VP64Options.ini (a test file)', '[Renderer]', 'Something = 1', '', '[Interface]',
             'UIScaling = %d' % scaling]
    lines += ['UIScale%d = %d' % (pct, t) for pct, t in zip(SIZES, ticks)]
    lines += ['UIScale = 1', '']
    return '\r\n'.join(lines)


@unittest.skipUnless(ISCC and CLANGXX.is_file(), 'Inno Setup 6.2.2 (the pinned ISCC.exe) or LLVM clang++ is missing')
class SetupTests(unittest.TestCase):
    """Silent test-mode runs of a real installer (install.iss) whose vp64uiart.exe is the stand-in."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='t11s-'))
        cls.exe = build_setup(cls.tmp / 'build')
        cls.n = 0

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('C5_KEEP_SCRATCH') == '1':
            print('scratch kept: %s' % cls.tmp, file=sys.stderr)
        else:
            shutil.rmtree(cls.tmp, ignore_errors=True)

    def case(self, ini=None):
        type(self).n += 1
        root = self.tmp / ('case%d %s' % (self.n, ODD))
        mg, game = root / ('My Games ' + ODD), root / ('Civ V ' + ODD)
        cp = mg / 'MODS' / '(1) Community Patch'
        cp.mkdir(parents=True)
        (cp / 'CvGameCore_Expansion2.dll').write_bytes(VP_DLL)
        (game / 'Assets' / 'DLC' / 'Expansion2').mkdir(parents=True)
        (game / 'CivilizationV_DX11.exe').write_bytes(b'fixture: not a program (test mode skips the build check)')
        if ini is not None:
            (mg / 'VP64Options.ini').write_bytes(ini.encode('utf-8'))
        return types.SimpleNamespace(root=root, mg=mg, game=game, cp=cp, calls=root / 'calls.txt',
                                     pkg=game / 'Assets' / 'DLC' / PKG, stores=game / 'VP64' / STORES)

    def run_setup(self, c, action='install', exit_code=0, finish=False):
        log = c.root / ('setup-%s.log' % action)
        if log.exists():
            log.unlink()
        cmd = [str(self.exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/P64TEST=1', '/DIR=' + str(c.mg),
               '/GAMEDIR=' + str(c.game), '/P64PROCROOT=' + str(c.root), '/ACTION=' + action, '/LOG=' + str(log)]
        fin = c.root / 'finished.txt'
        if finish:
            cmd.append('/P64FINISHTEST=' + str(fin))
        env = dict(os.environ, VP64_TEST_PYTHON=sys.executable, VP64_TEST_STANDIN=str(Path(__file__).resolve()),
                   VP64_TEST_UIART_CALLS=str(c.calls), VP64_TEST_UIART_EXIT=str(exit_code))
        r = subprocess.run(cmd, capture_output=True, timeout=600, env=env)
        text = log.read_text(encoding='utf-8-sig', errors='replace') if log.is_file() else ''
        if finish:
            self.assertTrue(fin.is_file(), text[-3000:])
            # the memo's lines as FinishedSelfTest writes them ("text|<line>", wrapped at the memo's width): joined
            text_f = ''.join(ln[5:] for ln in fin.read_text(encoding='utf-8', errors='replace').splitlines()
                             if ln.startswith('text|'))
            return r.returncode, text, text_f
        return r.returncode, text

    def calls(self, c):
        return [json.loads(ln) for ln in c.calls.read_text(encoding='utf-8').splitlines()] if c.calls.is_file() else []

    def record(self, c):
        """[(kind, sha, path)] of the install record."""
        rec = c.mg / 'VP64' / 'install' / 'record.txt'
        out = []
        for ln in rec.read_text(encoding='utf-8-sig').splitlines():
            f = ln.split('\t')
            if len(f) == 4 and f[3].startswith('AB\\'):
                out.append((f[0], f[1], f[3][3:]))
        return out

    def art_entries(self, c):
        return [e for e in self.record(c) if PKG in e[2] or ('\\' + STORES) in e[2]]

    def expect_placed(self, c, sizes):
        files = generator_files(sizes)
        for rel, data in files.items():
            dest = (c.game / 'Assets' / 'DLC' / rel) if rel.startswith(PKG) else (c.game / 'VP64' / rel)
            self.assertEqual(dest.read_bytes(), data, rel)
        added = {p: h for k, h, p in self.art_entries(c) if k == 'added'}
        self.assertEqual(len(added), len(files))
        self.assertEqual(sorted(p.name for p in c.stores.iterdir()), sorted(str(s) for s in sizes))

    def test_all_ticked_runs_every_size_and_places_the_art(self):
        c = self.case(interface_ini(1, (1, 1, 1, 1, 1)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        calls = self.calls(c)
        self.assertEqual(len(calls), 1, log[-3000:])
        a = dict(zip(calls[0][0::2], calls[0][1::2]))
        self.assertEqual(a['--sizes'], '125,150,200,250,300')
        self.assertEqual(a['--game'], str(c.game))
        self.assertEqual(a['--mods'], str(c.mg / 'MODS'))
        self.assertEqual(a['--db'], str(c.mg / 'cache' / 'Civ5DebugDatabase.db'))
        self.assertTrue(a['--out'].endswith('\\uiart-out'), a)
        self.assertTrue(a['--log'].endswith('\\uiart-log.txt'), a)
        self.expect_placed(c, SIZES)
        self.assertNotIn(WARN, log)
        self.assertIn('P64: ui art: generator: stand-in: ', log)
        self.assertFalse(Path(a['--out']).exists(), 'the temporary output is deleted')
        report = c.mg / 'Logs' / 'VP64' / 'uiart-log.tsv'
        self.assertEqual(report.read_bytes(), REPORT, 'the per-texture report is kept in the logs folder')
        self.assertIn('ui art: the per-texture report is ', log)
        self.assertFalse(Path(a['--log'][:-4] + '.tsv').exists(), 'the temporary report is deleted')
        # and the removal takes it all away again
        rc, log = self.run_setup(c, 'remove')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertFalse(c.pkg.exists())
        self.assertFalse((c.game / 'VP64').exists())

    def test_default_ticks(self):
        c = self.case(interface_ini(1, (0, 1, 1, 0, 0)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual([dict(zip(x[0::2], x[1::2]))['--sizes'] for x in self.calls(c)], ['150,200'])
        self.expect_placed(c, (150, 200))

    def test_options_file_as_a_player_edits_it(self):
        # a UTF-8 BOM before the section, comments, quotes, keys in another case; a size key not set takes the UI
        # scaling work's default (200 ticked), a key in another section does not count
        ini = ('\ufeff[Interface]\r\nuiscaling = 1 ; on\r\nUIScale300 = "1"\r\nUIScale150=0\r\n;UIScale125 = 1\r\n'
               '[Other]\r\nUIScale250 = 1\r\n')
        c = self.case(ini)
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual([dict(zip(x[0::2], x[1::2]))['--sizes'] for x in self.calls(c)], ['200,300'])
        self.expect_placed(c, (200, 300))

    def test_scaling_off_runs_no_generator(self):
        c = self.case(interface_ini(0, (1, 1, 1, 1, 1)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(self.calls(c), [])
        self.assertIn('ui art: UIScaling is not 1 or no interface size is ticked', log)
        self.assertFalse(c.pkg.exists())

    def test_none_ticked_runs_no_generator(self):
        c = self.case(interface_ini(1, (0, 0, 0, 0, 0)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(self.calls(c), [])
        self.assertIn('ui art: UIScaling is not 1 or no interface size is ticked', log)

    def test_keys_missing_skips(self):
        for ini in (None, '[Renderer]\r\nSomething = 1\r\n', '[Interface]\r\n; UIScaling = 1\r\nUIScale = 2\r\n'):
            with self.subTest(ini=ini):
                c = self.case(ini)
                rc, log = self.run_setup(c)
                self.assertEqual(rc, 0, log[-3000:])
                self.assertEqual(self.calls(c), [])
                self.assertIn(NO_KEYS, log)
                self.assertNotIn(WARN, log)

    def test_reinstall_with_150_only_removes_the_200_store(self):
        c = self.case(interface_ini(1, (0, 1, 1, 0, 0)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.expect_placed(c, (150, 200))
        (c.mg / 'VP64Options.ini').write_bytes(interface_ini(1, (0, 1, 0, 0, 0)).encode('utf-8'))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual([dict(zip(x[0::2], x[1::2]))['--sizes'] for x in self.calls(c)], ['150,200', '150'])
        self.expect_placed(c, (150,))
        self.assertFalse((c.stores / '200').exists())
        self.assertFalse([p for _k, _h, p in self.art_entries(c) if '\\200' in p])

    def test_generator_exit_4_warns_and_installs(self):
        c = self.case(interface_ini(1, (0, 1, 1, 0, 0)))
        rc, log, fin = self.run_setup(c, exit_code=4, finish=True)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertTrue((c.mg / 'VP64' / 'install' / 'record.txt').is_file(), 'the patch is installed')
        warns = [ln for ln in log.splitlines() if WARN in ln]
        self.assertEqual(len(warns), 1, log[-3000:])
        self.assertIn('exited with code 4', warns[0])
        self.assertIn('P64: ui art: generator: error: synthetic failure for the test (exit 4)', log)
        self.assertFalse((c.mg / 'Logs' / 'VP64' / 'uiart-log.tsv').exists(), 'a failed run leaves no report')
        self.assertIn(FINISHED, fin)
        self.assertFalse(c.pkg.exists())
        self.assertFalse(c.stores.exists())
        self.assertEqual(self.art_entries(c), [])

    def test_generator_exit_5_warns_and_places_nothing(self):
        c = self.case(interface_ini(1, (1, 1, 1, 1, 1)))
        rc, log, fin = self.run_setup(c, exit_code=5, finish=True)
        self.assertEqual(rc, 0, log[-3000:])
        warns = [ln for ln in log.splitlines() if WARN in ln]
        self.assertEqual(len(warns), 1, log[-3000:])
        self.assertIn('exited with code 5', warns[0])
        self.assertIn(FINISHED, fin)
        self.assertFalse(c.pkg.exists())
        self.assertFalse((c.game / 'VP64').exists())
        self.assertEqual(self.art_entries(c), [])

    def test_finished_page_without_failure_has_no_sentence(self):
        c = self.case(interface_ini(1, (0, 1, 0, 0, 0)))
        rc, log, fin = self.run_setup(c, finish=True)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertNotIn(FINISHED, fin)
        self.assertNotIn('Sharper interface images', fin)

    def test_scaling_off_on_a_reinstall_removes_the_art(self):
        c = self.case(interface_ini(1, (0, 1, 1, 0, 0)))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.expect_placed(c, (150, 200))
        report = c.mg / 'Logs' / 'VP64' / 'uiart-log.tsv'
        self.assertTrue(report.is_file(), 'the first run kept its report')
        (c.mg / 'VP64Options.ini').write_bytes(interface_ini(0, (0, 1, 1, 0, 0)).encode('utf-8'))
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(len(self.calls(c)), 1, 'no generator run on the reinstall')
        self.assertFalse(c.pkg.exists())
        self.assertFalse((c.game / 'VP64').exists())
        self.assertEqual(self.art_entries(c), [])
        self.assertFalse(report.exists(), 'a skipped run leaves no earlier report (review M6)')

    def test_no_sizes_chosen_removes_an_earlier_report(self):
        c = self.case(None)  # no options file: the "no interface sizes chosen" skip
        report = c.mg / 'Logs' / 'VP64' / 'uiart-log.tsv'
        report.parent.mkdir(parents=True)
        report.write_bytes(b'an earlier run\n')
        keep = report.parent / 'other.log'
        keep.write_bytes(b'not ours to delete\n')
        rc, log = self.run_setup(c)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIn(NO_KEYS, log)
        self.assertEqual(self.calls(c), [])
        self.assertFalse(report.exists())
        self.assertTrue(keep.is_file())


if __name__ == '__main__':
    unittest.main()
