"""The installer's fonts step, sharper interface text for the UI sizes of the install: vp64fonts.exe (64bit/fonts/) rebuilds
the game's interface fonts at 2x (4x when 2.5x or 3x is ticked) from the player's own install; the installer runs it after P64Install and places its output
as <game>\\Assets\\DLC\\VP64_HiDPI_Fonts\\..., recorded in the install record (dir / added with SHA-256), so that the removal
takes it away like every other file.

    python -I -X utf8 -m unittest discover -s tools/installer/tests -p test_fonts_step.py -v      (from 64bit/)

What runs where:
  * StagingTests, ScriptTests: standard library only, nothing built (build_installer.py's staging; the scripts' text).
  * PlaceFontsTests: compile tests/fonts_step_test.iss with Inno Setup 6.2.2 (C5_ISCC, else build_installer.ISCC; the pinned
    SHA-256 is checked) and run it silently: the REAL P64PlaceFonts / P64ReadRecord /
    P64Revert of install.iss, on synthetic folders whose names hold spaces and a non-ASCII character. Skipped without
    Inno Setup.
  * GeneratorContractTests: the built vp64fonts.exe on test_fonts.exe --make-synth's synthetic install (the contract
    P64PlaceFonts relies on). Skipped until `python ipc/build.py --arch x64 --target vp64fonts --target test_fonts` has run.
  * HarnessInstallerTests: the six whole-installer cases, in the style of tools/harness/tests/test_installer.py (the
    maintainers' harness, not in this repository); skipped with a reason when it is absent.
Nothing of the game is read or written; every tree is synthetic, under the user's temp folder (removed at the end).
"""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
INST = HERE.parent
REPO = INST.parent.parent
sys.path.insert(0, str(INST))
import build_installer as bi  # noqa: E402
sys.path.insert(0, str(HERE))
import rename_retry_header as rrh  # noqa: E402  (Task 25: the one rename retry, from the shared header)

ISS = INST / 'patch64.iss'
INSTALL_ISS = INST / 'install.iss'
STUB_ISS = INST / 'install_stub.iss'
TEST_ISS = HERE / 'fonts_step_test.iss'
FONTS_DIR = 'VP64_HiDPI_Fonts'
BUILD = REPO / 'build' / 'x64' / 'Release' / 'fonts'
GENERATOR = BUILD / 'vp64fonts.exe'
TEST_FONTS = BUILD / 'test_fonts.exe'
# a folder name with spaces and a non-ASCII character, as a player's game or user folder can have
ODD = 'Spiel \u00fcn\u00ef Ordner'


def sha(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def find_iscc():
    for c in (os.environ.get('C5_ISCC'), bi.ISCC):
        if c and Path(c).is_file() and bi.sha256_file(Path(c)) == bi.ISCC_SHA256:
            return Path(c)
    return None


def compile_step_exe(out: Path) -> Path:
    """fonts_step_test.iss compiled with the pinned ISCC into the folder out."""
    out.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(ISCC), '/Q', '/DP64Out=' + str(out), str(TEST_ISS)], capture_output=True, text=True,
                       errors='replace')
    if r.returncode != 0:
        raise AssertionError('ISCC failed on fonts_step_test.iss: ' + (r.stdout + r.stderr)[-2000:])
    return out / 'fonts_step_test.exe'


def run_step_exe(tc: unittest.TestCase, exe: Path, root: Path, mg: Path, game: Path, src: Path, remove=False, fault=0,
                 kill=False, genlog=None, spoil=0, spoil_all=False):
    """Runs the compiled step test; returns its result lines (entry -> list of (kind, path, sha)) and the Setup log."""
    res, log = root / 'result.txt', root / 'setup.log'
    if res.exists():
        res.unlink()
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
    if spoil:
        cmd.append('/SPOIL=%d' % spoil)
    if spoil_all:
        cmd.append('/SPOILALL=1')
    subprocess.run(cmd, capture_output=True, timeout=300)
    tc.assertTrue(res.is_file(), 'no result file; log: ' + (log.read_text(encoding='utf-8-sig', errors='replace')[-2000:]
                                                             if log.is_file() else '(none)'))
    d = {'entry': []}
    for ln in res.read_text(encoding='utf-8-sig').splitlines():
        r = ln.split('|')
        if r[0] == 'entry':
            d['entry'].append((r[1], r[2], r[3] if len(r) > 3 else ''))
        elif r[0]:
            d[r[0]] = '|'.join(r[1:])
    d['log'] = log.read_text(encoding='utf-8-sig', errors='replace') if log.is_file() else ''
    return d


# ------------------------------------------------------------------------------------------------- the build script

class StagingTests(unittest.TestCase):
    def layout(self, root: Path, generator: bool):
        (root / 'bin').mkdir(parents=True)
        if generator:
            (root / 'bin' / bi.FONTS).write_bytes(b'fixture: vp64fonts.exe')
        return root

    def test_build_stages_generator(self):
        with tempfile.TemporaryDirectory() as t:
            t = Path(t)
            layout = self.layout(t / 'x64', True)
            exe = bi.require_fonts(layout, 'work')
            self.assertEqual(exe, layout / 'bin' / 'vp64fonts.exe')
            self.assertEqual(bi.FONTS, 'vp64fonts.exe')
            # stage_variant puts it in the payload beside the helper
            pack = t / 'pack'
            pack.mkdir()
            manifest = b'{"release": "x"}'
            (pack / 'manifest.json').write_bytes(manifest)
            for n in ('proxy.dll', 'helper.exe'):
                (t / n).write_bytes(b'fixture ' + n.encode())
            (layout / 'bin' / bi.UIART).write_bytes(b'fixture: vp64uiart.exe')   # the art step's generator (Task 11)
            work = types.SimpleNamespace(proxy=t / 'proxy.dll', helper=t / 'helper.exe', fonts=exe, pack=pack,
                                         uiart=layout / 'bin' / bi.UIART, config='thin', options=None,
                                         manifest_bytes=manifest)
            dst = t / 'payload' / 'std'
            bi.stage_variant(work, dst, b'notice')
            self.assertEqual((dst / 'vp64fonts.exe').read_bytes(), b'fixture: vp64fonts.exe')
            self.assertTrue((dst / bi.HELPER).is_file())
            listed = {(v, rel) for v, rel, _h, _n in bi.payload_files(t / 'payload')}
            self.assertIn(('std', 'vp64fonts.exe'), listed, 'the payload list (and so payload.iss) names the generator')

    def test_build_refuses_without_generator(self):
        with tempfile.TemporaryDirectory() as t:
            layout = self.layout(Path(t) / 'x64', False)
            with self.assertRaises(bi.Refused) as cm:
                bi.require_fonts(layout, 'work')
            self.assertIn('vp64fonts.exe', str(cm.exception))
            with self.assertRaises(bi.Refused):
                bi.require_fonts(Path(t) / 'no-such-layout', 'work')

    def test_notice_names_the_generator_in_the_licence_line(self):
        # VP64-NOTICE.txt lists every shipped binary under the GPL; vp64fonts.exe is staged into every payload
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
        for name in ('CvGameCore_Expansion2.dll', 'vp64helper.exe', 'vp64fonts.exe', 'VP64Server.exe'):
            self.assertIn(name, licence)

    def test_cleanbuild_layout_names_the_generator(self):
        text = (REPO / 'tools' / 'export' / 'cleanbuild.py').read_text(encoding='utf-8')
        self.assertIn('bin/ (VP64Server.exe, civ5save.exe, vp64fonts.exe,', text)   # ticket 5135: VP64Server.exe

    def test_work_requires_it(self):
        text = (INST / 'build_installer.py').read_text(encoding='utf-8')
        self.assertIn('self.fonts = require_fonts(self.layout, self.path)', text)


# ------------------------------------------------------------------------------------------------- the scripts' text

class ScriptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.main = ISS.read_text(encoding='utf-8')
        cls.inst = INSTALL_ISS.read_text(encoding='utf-8')
        cls.stub = STUB_ISS.read_text(encoding='utf-8')
        cls.step = cls.main[cls.main.index('procedure FontsStep;'):cls.main.index('procedure CurStepChanged')]

    def test_no_page_of_its_own_and_no_switch(self):
        # the UI sizes of the options page ([Interface], plan-ui-scale-option.md 3) are the only choice
        self.assertNotIn('FontsPage', self.main)
        self.assertNotIn('P64FONTS', self.main)
        self.assertIn('Result := (PageID = OptPage.ID) and IsRemove;', self.main)

    def test_scale_follows_the_ui_size_keys(self):
        keys = self.main[self.main.index('function FontsSizeKeys'):self.main.index('function FontsScaleWanted')]
        self.assertEqual(re.findall(r"Result\[\d\] := '(\w+)';", keys),
                         ['UIScaling', 'UIScale125', 'UIScale150', 'UIScale200', 'UIScale250', 'UIScale300'])
        w = self.main[self.main.index('function FontsScaleWanted'):self.main.index('procedure FontsStep;')]
        self.assertIn('Defs[i] := RowField(OptOpts[k], 2)', w)          # the option table's default
        self.assertIn("Defs[i] := '';", w)                              # a key this build does not have
        self.assertIn("P64FontsScale(AddBackslash(MyGames) + 'VP64Options.ini', Keys, Defs, Why)", w)
        self.assertIn("' --scale ' + IntToStr(Scale)", self.step)
        self.assertRegex(self.step, r"(?s)Scale := FontsScaleWanted\(Why\);.*if Scale = 0 then.*step skipped.*Exit;")

    def test_runs_only_after_a_successful_install(self):
        self.assertEqual(self.main.count('\n      FontsStep;'), 1)
        i = self.main.index('\n      FontsStep;')
        before = self.main[:i]
        self.assertTrue(before.rstrip().endswith("Log('vpfix: ' + P64VpFixSummary);"), before[-200:])
        self.assertIn("Log('installed: {#P64Release}", before[-400:])

    def test_every_argument_is_quoted(self):
        self.assertIn("'--game ' + FontsQuote(GameDir)", self.step)
        self.assertIn("' --out ' + FontsQuote(OutDir)", self.step)
        self.assertNotRegex(self.step, r"'\s?--(game|out) '\s*\+\s*(GameDir|OutDir)")

    def test_failure_is_one_warning_and_never_fails_the_install(self):
        self.assertEqual(self.step.count("Log('WARNING: "), 1)
        self.assertNotIn('P64Exit', self.step)
        self.assertNotIn('RaiseException', self.step)

    def test_main_script_deletes_only_its_own_temp_folder(self):
        # removal is the install record's: the main script only deletes its own temp output folder
        for m in re.finditer(r'DelTree\((\w+)', self.step):
            self.assertEqual(m.group(1), 'OutDir')
        for m in re.finditer(r'DeleteFile\((\w+)', self.step):
            self.assertEqual(m.group(1), 'LogFile')   # only its own generator log in the temp folder
        self.assertIn("ExpandConstant('{tmp}\\') + FontsLogName", self.step)
        self.assertIn("ExpandConstant('{tmp}\\') + FontsOutName", self.step)

    def test_placement_goes_through_p64placefile_and_the_record(self):
        body = self.inst[self.inst.index('function P64PlaceFonts'):]
        self.assertIn('P64PlaceFile(', body)
        self.assertIn("P64AddEntry(Added, 'added'", body)
        self.assertIn("P64AddEntry(Plan, 'dir'", self.inst)
        self.assertIn('P64WriteRecord(P64RecordFile(', body)

    def test_record_is_written_before_the_first_file_is_placed(self):
        body = self.inst[self.inst.index('function P64PlaceFonts'):]
        first_record = body.index('P64WriteRecord(P64RecordFile(H.MyGames), H, Full, True, E2)')
        self.assertLess(first_record, body.index('P64PlaceFile('))
        self.assertLess(first_record, body.index('P64FontsMakeDirs('))
        self.assertIn('P64WriteRecord(P64RecordFile(H.MyGames), H, E, True, E2)', body[body.index('except'):],
                      'a failed step puts the original record back')

    def test_generator_log_and_progress_text(self):
        self.assertIn("' --log ' + FontsQuote(LogFile)", self.step)
        self.assertIn('P64FontsCopyLog(LogFile)', self.step)
        self.assertIn("WizardForm.StatusLabel.Caption := 'Building sharper interface text", self.step)
        # restored in a finally, so that a failed Exec cannot leave the text behind
        self.assertRegex(self.step, r'(?s)finally\s+WizardForm\.StatusLabel\.Caption := OldStatus;')

    def test_stub_has_the_same_interface(self):
        sig = 'function P64PlaceFonts(const Src, GameDir: String; var Err: String): Boolean;'
        self.assertIn(sig, self.stub)
        self.assertIn(sig, self.inst)
        self.assertIn('P64FontsSummary: String;', self.stub)
        self.assertIn('procedure P64FontsCopyLog(const FileName: String);', self.stub)
        self.assertIn('procedure P64FontsCopyLog(const FileName: String);', self.inst)
        sig = 'function P64FontsScale(const IniFile: String; const Keys, Defaults: TArrayOfString; var Why: String): Integer;'
        self.assertIn(sig, self.stub)
        self.assertIn(sig, self.inst)


# ------------------------------------------------------------------------------------------------- P64PlaceFonts itself

ISCC = find_iscc()


@unittest.skipUnless(ISCC, 'Inno Setup 6.2.2 (the pinned ISCC.exe) is not installed')
class PlaceFontsTests(unittest.TestCase):
    FILES = {  # a stand-in for the generator's output: not game data, synthetic bytes
        FONTS_DIR + '\\Fonts\\A.dds': b'synthetic A' * 40,
        FONTS_DIR + '\\Fonts\\B.dds': b'synthetic B' * 10,
        FONTS_DIR + '\\' + FONTS_DIR + '_0.Civ5Pkg': b'<package/>',
    }

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='t8-'))
        cls.exe = compile_step_exe(cls.tmp / 'exe')
        cls.n = 0

    def fonts_scale(self, ini_text, defs='1,0,1,1,0,0'):
        """P64FontsScale on an ini with ini_text (None = no file) and the table defaults defs ('-' = no such key)."""
        self.__class__.n += 1
        root = self.tmp / ('scale%d' % self.n)
        root.mkdir()
        ini, res = root / 'VP64 Options é.ini', root / 'result.txt'
        if ini_text is not None:
            ini.write_text(ini_text, encoding='utf-8')
        subprocess.run([str(self.exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SCALEINI=' + str(ini),
                        '/SCALEDEFS=' + defs, '/RES=' + str(res)], capture_output=True, timeout=120)
        d = dict(ln.split('|', 1) for ln in res.read_text(encoding='utf-8-sig').splitlines() if '|' in ln)
        return int(d['scale']), d['why']

    def test_scale_from_the_ui_size_keys(self):
        # 0 none, 2 the 2x chain (1.25x/1.5x/2x), 4 the 4x chain (2.5x or 3x); the table's defaults (the owner's:
        # UIScaling 1, 1.5x and 2x ticked) fill keys the file does not set; UIScaling = 0 builds nothing
        cases = [
            (None, 2),                                                          # no file: the defaults
            ('[Interface]\n', 2),
            ('[Interface]\nUIScaling = 0\n', 0),
            ('[Interface]\nUIScale150 = 0\nUIScale200 = 0\n', 0),               # no size ticked
            ('[Interface]\nUIScale150 = 0\nUIScale200 = 0\nUIScale125 = 1\n', 2),
            ('[Interface]\nUIScale250 = 1\n', 4),
            ('[Interface]\nUIScale150=0\nUIScale200=0\nUIScale300=1\n', 4),
            ('[Interface]\nUIScaling = 0\nUIScale300 = 1\n', 0),
            ('[Other]\nUIScaling = 0\n[Interface]\nUIScale200 = 1\n', 2),       # only [Interface] counts
            ('[Interface]\nUIScale = 5\n', 2),                                  # the size in use does not decide
        ]
        for text, want in cases:
            with self.subTest(text=text):
                self.assertEqual(self.fonts_scale(text)[0], want)
        scale, why = self.fonts_scale('[Interface]\nUIScale250 = 1\n')
        self.assertIn('UIScaling=1', why)
        self.assertIn('UIScale250=1', why)

    def test_scale_is_zero_when_the_build_has_no_size_keys(self):
        # a build whose option table lacks the keys (before the UI size options) builds no fonts and says why
        scale, why = self.fonts_scale('[Interface]\nUIScaling = 1\nUIScale200 = 1\n', defs='-,-,-,-,-,-')
        self.assertEqual(scale, 0)
        self.assertIn('no UI size option UIScaling', why)
        self.assertEqual(self.fonts_scale(None, defs='1,0,1,1,0,-')[0], 0)

    @classmethod
    def tearDownClass(cls):
        if os.environ.get('C5_KEEP_SCRATCH') == '1':
            print('scratch kept: %s' % cls.tmp, file=sys.stderr)
        else:
            shutil.rmtree(cls.tmp, ignore_errors=True)

    def case(self, files=None, list_lines=None, dlc=True, existing=None):
        """A My Games folder, a game folder and the generator's output folder, all under a name with spaces and a
        non-ASCII character."""
        type(self).n += 1
        root = self.tmp / ('case%d %s' % (self.n, ODD))
        mg, game, src = root / ('My Games ' + ODD), root / ('Civ V ' + ODD), root / 'fonts-out'
        mg.mkdir(parents=True)
        (game / 'Assets' / 'DLC' if dlc else game).mkdir(parents=True)
        files = self.FILES if files is None else files
        lines = []
        src.mkdir(parents=True)
        for rel, data in files.items():
            p = src / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
            lines.append('%s\t%s' % (rel, sha(data)))
        if list_lines is not None:
            lines = list_lines
        (src / 'files.txt').write_bytes(('\r\n'.join(lines) + '\r\n').encode('utf-8'))
        for rel, data in (existing or {}).items():
            (game / 'Assets' / 'DLC' / rel).parent.mkdir(parents=True, exist_ok=True)
            (game / 'Assets' / 'DLC' / rel).write_bytes(data)
        return types.SimpleNamespace(root=root, mg=mg, game=game, src=src, dlc=game / 'Assets' / 'DLC')

    def run_step(self, c, remove=False, fault=0, kill=False, genlog=None, spoil=0, spoil_all=False):
        return run_step_exe(self, self.exe, c.root, c.mg, c.game, c.src, remove, fault, kill, genlog, spoil, spoil_all)

    def test_rename_waits_for_a_held_destination(self):
        # P64MoveFileRetry: an antivirus scan (here: this process) holds the destination open without delete sharing, so
        # MoveFileEx(replace) is refused; it is tried again, one log line per try, and lands once the hold ends
        self.__class__.n += 1
        root = self.tmp / ('move%d' % self.n)
        root.mkdir()
        src, dest, res, log = root / 'new é.dds', root / 'held é.dds', root / 'result.txt', root / 'setup.log'
        src.write_bytes(b'new bytes')
        dest.write_bytes(b'old bytes')
        held = open(dest, 'rb')        # Python opens with read/write sharing only: no FILE_SHARE_DELETE
        # the hold ends once Setup has logged its first refused rename (Setup's own start, unpacking itself, can take
        # longer than any fixed hold), or after 3 s at the latest (at most 60 % of the rrh.RETRIES x rrh.WAIT_MS window,
        # so that it ends well inside it)

        def release():
            end = time.monotonic() + min(3.0, 0.6 * rrh.RETRIES * rrh.WAIT_MS / 1000.0)
            while time.monotonic() < end:
                try:
                    if 'rename refused' in log.read_text(encoding='utf-8-sig', errors='replace'):
                        break
                except OSError:
                    pass
                time.sleep(0.05)
            held.close()
        releaser = threading.Thread(target=release)
        releaser.start()
        try:
            subprocess.run([str(self.exe), '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/MOVESRC=' + str(src),
                            '/MOVEDEST=' + str(dest), '/RES=' + str(res), '/LOG=' + str(log)], capture_output=True,
                           timeout=120)
        finally:
            releaser.join()
            held.close()
        d = dict(ln.split('|', 1) for ln in res.read_text(encoding='utf-8-sig').splitlines() if '|' in ln)
        text = log.read_text(encoding='utf-8-sig', errors='replace')
        self.assertEqual(d['move'], 'True', text[-2000:])
        self.assertEqual(dest.read_bytes(), b'new bytes')
        self.assertFalse(src.exists())
        self.assertIn('LOUD: rename refused (error 5', text)
        self.assertIn('retry 1 of %d in %d ms' % (rrh.RETRIES, rrh.WAIT_MS), text)
        self.assertIn('LOUD: rename done at retry ', text)

    def test_a_file_changed_after_placing_is_placed_again(self):
        # the check after placing: the 2nd file changed (as a scanner would) is found by its SHA-256 and placed again
        c = self.case()
        r = self.run_step(c, spoil=2)
        self.assertEqual(r['result'], 'True', r)
        for rel, data in self.FILES.items():
            self.assertEqual((c.dlc / rel).read_bytes(), data, rel)
        self.assertEqual(len(re.findall(r'is not the file placed \(SHA-256 [0-9a-f]{64}\), placing it again', r['log'])), 1)
        self.assertEqual(len([k for k, _p, _h in r['entry'] if k == 'added']), len(self.FILES))

    def test_a_file_that_stays_wrong_fails_and_takes_everything_back(self):
        c = self.case()
        r = self.run_step(c, spoil=2, spoil_all=True)
        self.assertEqual(r['result'], 'False', r)
        self.assertIn('is still not the file placed after placing it again', r['err'])
        self.assertFalse((c.dlc / FONTS_DIR).exists())
        self.assertEqual(r['entry'], [], 'nothing recorded')

    def tree(self, p: Path):
        return sorted(str(q.relative_to(p)) for q in p.rglob('*')) if p.is_dir() else []

    def test_fonts_installed_and_recorded(self):
        c = self.case()
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        target = c.dlc / FONTS_DIR
        for rel, data in self.FILES.items():
            self.assertEqual((c.dlc / rel).read_bytes(), data, rel)
        self.assertEqual([p for p in self.tree(c.dlc) if p.endswith('.p64tmp')], [])
        added = {p: h for k, p, h in r['entry'] if k == 'added'}
        self.assertEqual(added, {str(c.dlc / rel): sha(d) for rel, d in self.FILES.items()})
        dirs = [p for k, p, _h in r['entry'] if k == 'dir']
        self.assertEqual(dirs, [str(target), str(target / 'Fonts')])   # outermost first, each once
        self.assertIn('3 files placed', r['summary'])
        self.assertIn('placed ' + str(c.dlc / FONTS_DIR / 'Fonts' / 'A.dds'), r['log'])   # the P64PlaceFile route

    def test_fonts_removed_with_patch(self):
        c = self.case()
        (c.dlc / 'Other').mkdir()
        (c.dlc / 'Other' / 'keep.txt').write_bytes(b'not ours')
        r = self.run_step(c, remove=True)
        self.assertEqual(r['result'], 'True', r)
        self.assertEqual(r['revert'], 'True', r)
        self.assertFalse((c.dlc / FONTS_DIR).exists(), 'the files and folders are removed by the record')
        self.assertEqual((c.dlc / 'Other' / 'keep.txt').read_bytes(), b'not ours')
        self.assertTrue(c.dlc.is_dir())

    def test_fonts_existing_folder_left_alone(self):
        mine = {FONTS_DIR + '\\Fonts\\A.dds': b"somebody else's font"}
        c = self.case(existing=mine)
        before = self.tree(c.dlc)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)            # left out on purpose: not a failure
        self.assertTrue(r['summary'].startswith('left out:'), r)
        self.assertEqual(self.tree(c.dlc), before)
        self.assertEqual((c.dlc / FONTS_DIR / 'Fonts' / 'A.dds').read_bytes(), b"somebody else's font")
        self.assertEqual(r['entry'], [], 'nothing recorded')

    def test_existing_folder_survives_a_removal(self):
        c = self.case(existing={FONTS_DIR + '\\Fonts\\A.dds': b"somebody else's font"})
        r = self.run_step(c, remove=True)
        self.assertEqual(r['revert'], 'True', r)
        self.assertEqual((c.dlc / FONTS_DIR / 'Fonts' / 'A.dds').read_bytes(), b"somebody else's font")

    def test_bad_list_places_nothing(self):
        good = sha(b'x')
        bad = {
            'a path with ..': 'VP64_HiDPI_Fonts\\..\\Evil.dds\t' + good,
            'outside the folder': 'Other\\Evil.dds\t' + good,
            'absolute': 'C:\\Evil.dds\t' + good,
            'rooted': '\\VP64_HiDPI_Fonts\\Evil.dds\t' + good,
            'no sha': 'VP64_HiDPI_Fonts\\Fonts\\A.dds',
            'a short sha': 'VP64_HiDPI_Fonts\\Fonts\\A.dds\t' + good[:60],
            'a wrong sha': 'VP64_HiDPI_Fonts\\Fonts\\A.dds\t' + good,
            'a missing file': 'VP64_HiDPI_Fonts\\Fonts\\Gone.dds\t' + good,
            'no lines': None,
        }
        for what, line in bad.items():
            with self.subTest(what):
                c = self.case(list_lines=[] if line is None else [line])
                before = self.tree(c.dlc)
                r = self.run_step(c)
                self.assertEqual(r['result'], 'False', r)
                self.assertTrue(r['err'], 'an error text')
                self.assertEqual(self.tree(c.dlc), before, 'nothing placed')
                self.assertEqual(r['entry'], [], 'nothing recorded')
                self.assertEqual(r['summary'], '')

    def test_failure_midway_takes_back_what_was_placed(self):
        # P64FaultAt (the installer's own fault injection) fails the step after its second file was placed: both files
        # and both folders are taken back, nothing is recorded
        for n in (1, 2, 3):
            with self.subTest(fault_at=n):
                c = self.case()
                before = self.tree(c.dlc)
                r = self.run_step(c, fault=n)
                self.assertEqual(r['result'], 'False', r)
                self.assertIn('injected fault', r['err'])
                self.assertEqual(self.tree(c.dlc), before, 'the placed files and folders are gone again')
                self.assertEqual(r['entry'], [], 'nothing recorded')
                self.assertIn('taking back', r['log'])

    def test_killed_step_leaves_a_folder_the_installer_removes(self):
        # P64FaultKill makes the injected fault leave everything as a killed process would: no undo, the record not put
        # back. The record was written before the first file, so the removal (P64Revert) takes folder and files away.
        for n in (1, 2, 3):
            with self.subTest(killed_after_file=n):
                c = self.case()
                before = self.tree(c.dlc)
                r = self.run_step(c, fault=n, kill=True, remove=True)
                self.assertEqual(r['result'], 'False', r)
                placed = [ln for ln in r['log'].splitlines() if 'P64: placed ' in ln and FONTS_DIR in ln]
                self.assertEqual(len(placed), n, 'the killed step had placed %d files when it stopped' % n)
                self.assertIn('left as a killed process would leave it', r['log'])
                dirs = [p for k, p, _h in r['entry'] if k == 'dir']
                self.assertEqual(dirs, [str(c.dlc / FONTS_DIR), str(c.dlc / FONTS_DIR / 'Fonts')], 'recorded before placing')
                self.assertEqual(len([1 for k, _p, _h in r['entry'] if k == 'added']), len(self.FILES), 'files planned in the record')
                self.assertEqual(r['revert'], 'True', r)
                self.assertEqual(self.tree(c.dlc), before, 'removal takes away everything the killed step left')

    def test_generator_log_lines_land_in_the_setup_log(self):
        c = self.case()
        g = c.root / 'gen-log.txt'
        g.write_text('stage one\nerror: TwCenMT20.ggxml: cannot read it\n\n' + 'x' * 600 + '\n', encoding='utf-8')
        r = self.run_step(c, genlog=g)
        self.assertIn('P64: fonts: generator: stage one', r['log'])
        self.assertIn('P64: fonts: generator: error: TwCenMT20.ggxml: cannot read it', r['log'])
        self.assertIn('x' * 500 + '...', r['log'])
        self.assertNotIn('x' * 501, r['log'])
        c2 = self.case()
        r2 = self.run_step(c2, genlog=c2.root / 'no-such-log.txt')
        self.assertIn('P64: fonts: the generator left no log', r2['log'])

    def test_no_dlc_folder_fails_cleanly(self):
        c = self.case(dlc=False)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'False', r)
        self.assertIn('Assets', r['err'])
        self.assertFalse((c.game / 'Assets').exists())
        self.assertEqual(r['entry'], [])

    def test_slash_separators_are_accepted(self):
        lines = ['%s\t%s' % (rel.replace('\\', '/'), sha(d)) for rel, d in self.FILES.items()]
        c = self.case(list_lines=lines)
        r = self.run_step(c)
        self.assertEqual(r['result'], 'True', r)
        for rel, data in self.FILES.items():
            self.assertEqual((c.dlc / rel).read_bytes(), data)


# ------------------------------------------------------------------------------------------------- the generator

@unittest.skipUnless(GENERATOR.is_file() and TEST_FONTS.is_file(),
                     'vp64fonts.exe / test_fonts.exe are not built (python ipc/build.py --arch x64 --target vp64fonts '
                     '--target test_fonts); the contract is checked when Task 7 has landed')
class GeneratorContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='t8g-'))
        cls.game = cls.tmp / ('game ' + ODD)
        r = subprocess.run([str(TEST_FONTS), '--make-synth', str(cls.game)], capture_output=True, text=True)
        if r.returncode != 0:
            raise AssertionError('--make-synth failed: ' + r.stdout + r.stderr)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_gen(self, out: Path, game=None):
        return subprocess.run([str(GENERATOR), '--game', str(game or self.game), '--out', str(out)], capture_output=True,
                              text=True, timeout=600)

    def test_generator_output_contract(self):
        out = self.tmp / ('out ' + ODD)
        r = self.run_gen(out)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = (out / 'files.txt').read_text(encoding='utf-8').splitlines()
        self.assertTrue(lines)
        rels = []
        for ln in lines:
            rel, h = ln.split('\t')
            rels.append(rel)
            self.assertFalse(Path(rel).is_absolute() or rel.startswith(('\\', '/')), rel)
            self.assertNotIn(':', rel)
            self.assertNotIn('..', rel.replace('\\', '/').split('/'))
            self.assertTrue(rel.startswith(FONTS_DIR + '\\'), rel)
            self.assertEqual(h, sha((out / rel).read_bytes()), rel)
        self.assertEqual(rels, sorted(rels), 'files.txt is sorted')
        self.assertEqual(len(set(rels)), len(rels))
        # a second run into the same --out is refused (exit 5): the installer starts from a fresh folder
        r2 = self.run_gen(out)
        self.assertEqual(r2.returncode, 5, r2.stdout + r2.stderr)

    def test_log_file_holds_the_reason_even_on_failure(self):
        log = self.tmp / 'gen.log'
        out = self.tmp / 'out-log-missing'
        r = subprocess.run([str(GENERATOR), '--game', str(self.tmp / 'no such game'), '--out', str(out), '--log', str(log)],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 3, r.stdout + r.stderr)
        text = log.read_text(encoding='utf-8')
        self.assertIn('error:', text)
        self.assertEqual(text.strip(), r.stderr.strip(), 'the file holds what stderr got')
        self.assertFalse(out.exists())
        # a usage error is not logged to the file (only stderr), and the log is never part of --out
        log2 = self.tmp / 'gen2.log'
        r2 = subprocess.run([str(GENERATOR), '--game', str(self.game), '--log', str(log2)], capture_output=True, text=True)
        self.assertEqual(r2.returncode, 2)
        self.assertFalse(log2.exists())

    def test_generator_output_goes_through_p64placefonts(self):
        # the real generator output (LF files.txt, sorted, nested folders) through the real P64PlaceFonts and its removal
        if not ISCC:
            self.skipTest('Inno Setup 6.2.2 (the pinned ISCC.exe) is not installed')
        out = self.tmp / ('real out ' + ODD)
        r = self.run_gen(out)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        root = self.tmp / 'place'
        mg, game = root / ('My Games ' + ODD), root / ('Civ V ' + ODD)
        mg.mkdir(parents=True)
        (game / 'Assets' / 'DLC').mkdir(parents=True)
        exe = compile_step_exe(self.tmp / 'exe')
        d = run_step_exe(self, exe, root, mg, game, out, remove=True)
        self.assertEqual(d['result'], 'True', d)
        self.assertEqual(d['revert'], 'True', d)
        listed = [ln.split('\t')[0] for ln in (out / 'files.txt').read_text(encoding='utf-8').splitlines()]
        added = [p for k, p, _h in d['entry'] if k == 'added']
        self.assertEqual(len(added), len(listed))
        self.assertIn('%d files placed' % len(listed), d['summary'])
        self.assertFalse((game / 'Assets' / 'DLC' / FONTS_DIR).exists(), 'removed again by the record')
        # placed (no removal): every file equals the generator's
        root2 = self.tmp / 'place2'
        mg2, game2 = root2 / 'mg', root2 / 'game'
        mg2.mkdir(parents=True)
        (game2 / 'Assets' / 'DLC').mkdir(parents=True)
        d2 = run_step_exe(self, exe, root2, mg2, game2, out)
        self.assertEqual(d2['result'], 'True', d2)
        for rel in listed:
            self.assertEqual((game2 / 'Assets' / 'DLC' / rel).read_bytes(), (out / rel).read_bytes(), rel)

    def test_missing_game_is_exit_3_and_leaves_out_empty(self):
        out = self.tmp / 'out-missing'
        r = self.run_gen(out, game=self.tmp / 'no such game')
        self.assertEqual(r.returncode, 3, r.stdout + r.stderr)
        self.assertEqual(list(out.rglob('*')) if out.exists() else [], [])


# ------------------------------------------------------------------------------------------------- the whole installer

HARNESS = REPO / 'tools' / 'harness' / 'tests'
ti = None
if (HARNESS / 'test_installer.py').is_file():
    sys.path.insert(0, str(HARNESS))
    try:
        import test_installer as ti  # noqa: E402
    except ImportError:   # pragma: no cover
        ti = None
WHY_HARNESS = ("the maintainers' harness tools/harness/tests/test_installer.py is not in this repository; these six "
               'cases need it (synthetic work folders with bin/vp64fonts.exe, the hidden desktop, real install.iss runs)')


NO_SCALING = '/P64OPT=Interface.UIScaling=0'


@unittest.skipIf(ti is None or not GENERATOR.is_file(), WHY_HARNESS + ' and a built vp64fonts.exe')
class HarnessInstallerTests(unittest.TestCase):
    """Written in the style of the harness's test_vpui.py: a fixture installer from synthetic work folders with the
    REAL install.iss, silent test-mode runs. Not run here (no harness); each case says what it checks."""

    case = ti.InstallerTests.case if ti else None
    run_setup = ti.InstallerTests.run_setup if ti else None

    def record_text(self, t):
        rec = t.record()
        return rec if isinstance(rec, str) else (rec or '')

    def test_fonts_off_without_ui_scaling(self):
        # UIScaling = 0: no generator run, no VP64_HiDPI_Fonts folder, nothing about it in the record
        t = self.case(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', NO_SCALING)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIn('fonts: no UI size of this install needs them, step skipped', log)
        self.assertFalse((t.game / 'Assets' / 'DLC' / FONTS_DIR).exists())
        self.assertNotIn(FONTS_DIR, self.record_text(t))

    def test_fonts_installed_and_recorded(self):
        # the default sizes (1.5x and 2x) on a synthetic game install: the generator runs with --scale 2; the 30
        # textures and 3 package files under Assets\DLC\VP64_HiDPI_Fonts, each an `added` line with its SHA-256, every
        # folder a `dir` line
        t = self.case(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install')
        self.assertIn(' --scale 2', log)
        self.assertEqual(rc, 0, log[-3000:])
        folder = t.game / 'Assets' / 'DLC' / FONTS_DIR
        self.assertTrue(folder.is_dir(), log[-3000:])
        rec = self.record_text(t)
        self.assertGreaterEqual(len(re.findall(r'^added\t[0-9a-f]{64}\t-\tAB\\.*' + FONTS_DIR, rec, re.M)), 33)
        self.assertRegex(rec, r'(?m)^dir\t-\t-\tAB\\.*' + re.escape(FONTS_DIR) + r'\r?$')
        self.assertNotIn('WARNING: sharper interface text', log)

    def test_fonts_removed_with_patch(self):
        t = self.case(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install')
        self.assertEqual(rc, 0, log[-3000:])
        rc, log = self.run_setup(t, 'remove')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertFalse((t.game / 'Assets' / 'DLC' / FONTS_DIR).exists())

    def test_fonts_follow_the_sizes_on_an_update(self):
        # 3x ticked: the 4x chain; an update keeps the ticks (VP64Options.ini) and builds again; UIScaling = 0 on the
        # next update leaves the fonts out (the update's removal took the old ones)
        t = self.case(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', '/P64OPT=Interface.UIScale300=1')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIn(' --scale 4', log)
        rc, log = self.run_setup(t, 'install')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertTrue((t.game / 'Assets' / 'DLC' / FONTS_DIR).is_dir(), log[-3000:])
        self.assertIn(FONTS_DIR, self.record_text(t))
        rc, log = self.run_setup(t, 'install', NO_SCALING)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertFalse((t.game / 'Assets' / 'DLC' / FONTS_DIR).exists())

    def test_fonts_generator_failure_installs_without_fonts(self):
        # a game folder the generator cannot read (exit 3): the patch installs (exit 0), one WARNING line, no fonts
        t = self.case(mods=ti.VP_STD)
        shutil.rmtree(t.game / 'Assets' / 'UI' / 'Fonts', ignore_errors=True)
        rc, log = self.run_setup(t, 'install')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIsNotNone(t.record(), 'the patch is installed')
        self.assertEqual(len([ln for ln in log.splitlines() if 'WARNING: sharper interface text not installed' in ln]), 1)
        self.assertFalse((t.game / 'Assets' / 'DLC' / FONTS_DIR).exists())
        self.assertNotIn(FONTS_DIR, self.record_text(t))

    def test_fonts_existing_folder_left_alone(self):
        t = self.case(mods=ti.VP_STD)
        mine = t.game / 'Assets' / 'DLC' / FONTS_DIR
        mine.mkdir(parents=True)
        (mine / 'mine.txt').write_bytes(b'not from the installer')
        rc, log = self.run_setup(t, 'install')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual([p.name for p in mine.iterdir()], ['mine.txt'])
        self.assertIn('is not from this installer', log)
        self.assertNotIn(FONTS_DIR, self.record_text(t))


if __name__ == '__main__':
    unittest.main()
