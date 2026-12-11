"""Ticket 5161 (fork #38): the installer remembers the My Games folder and the game folder of the last successful
install and offers them first on the next run (Windows and Wine/Proton alike: the reporter browsed to a Steam library on
Z:\\ and to the Proton prefix's Documents at every update). A remembered folder that no longer exists or no longer holds
the game falls back to today's detection with one log line.

    python -I perf/quietlock/quietlock.py run --who <id> --what "installer tests" -- ^
        python -I -X utf8 tools/installer/tests/test_remember_folders.py [-v] [-k PATTERN]

Where they are kept: {localappdata}\\Vox Populi 64-bit patch\\installer-folders.txt (UTF-8 with a BOM); not the install
record (it lies under the My Games folder it would have to name) and not Inno's previous data (it needs the uninstall
key this installer does not create). Test mode reads and writes only /P64REMEMBERFILE=<file>; /P64FOLDERTEST=<file>
writes what a run without /DIR and /GAMEDIR would offer, read back from the wizard's own fields (test mode always names
both). It reuses tools/harness/tests/test_installer.py's fixtures (a synthetic take_release work folder, a fixture Vox
Populi DLL, the hidden desktop, silent test-mode runs); the installer is built with install_stub.iss. Nothing of the
game, of Vox Populi or of the owner's Documents is read or written; every tree is under C:/c5-64bit-work/2600/w2602/
(removed at the end). The static checks need no Inno Setup. installer-notes.md section 23.
"""
from __future__ import annotations

import json
import os
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
INST = HERE.parent
REPO = INST.parent.parent
sys.path.insert(0, str(REPO / 'tools' / 'harness' / 'tests'))
import test_installer as ti  # noqa: E402

ISS = INST / 'patch64.iss'
MAGIC = 'VP64-INSTALLER-FOLDERS\t1'
BOM = '\ufeff'


class ProtonTrees(ti.Trees):
    """A My Games folder and a game folder laid out as under Proton (fork #38): the game in a Steam library's
    steamapps\\common, My Games in a Proton prefix's Documents. Names with spaces, an apostrophe and, optionally,
    letters outside the ANSI code page (a player's own folder names)."""

    def __init__(self, root: Path, *, mods=None, user='steamuser'):
        self.root = root
        self.game = root / 'Data' / 'SteamLibrary' / 'steamapps' / 'common' / "Sid Meier's Civilization V"
        self.mg = (root / 'compatdata' / '8930' / 'pfx' / 'drive_c' / 'users' / user / 'Documents' / 'My Games'
                   / "Sid Meier's Civilization 5")
        (self.game / 'Assets' / 'DLC' / 'Expansion2').mkdir(parents=True)
        (self.game / 'Assets' / 'DLC' / 'DLC_01').mkdir()
        (self.game / 'CivilizationV_DX11.exe').write_bytes(b'not the game: a fixture file')
        self.mg.mkdir(parents=True)
        self.cp_mods = self.mg / 'MODS' / ti.CP
        self.cp_pack = self.game / 'Assets' / 'DLC' / 'MY_VP_PACK_ANY_NAME' / 'Mods' / ti.CP
        if mods is not None:
            self.cp_mods.mkdir(parents=True)
            (self.cp_mods / ti.DLL).write_bytes(mods)


def folder_lines(log: str) -> list:
    return [ln for ln in log.splitlines() if ' folders: ' in ln]


class StaticTests(unittest.TestCase):
    """The script's text (no installer is built)."""

    @classmethod
    def setUpClass(cls):
        cls.text = ISS.read_text(encoding='utf-8')

    def setup_lines(self, key):
        return [ln.split('=', 1)[1].strip() for ln in self.text.splitlines()
                if ln.split('=', 1)[0].strip().lower() == key.lower() and not ln.lstrip().startswith(';')]

    def test_nothing_written_to_the_registry(self):
        # installer-notes 4.1 and docs/INSTALL.md: "changes nothing in Windows' registry"
        for fn in ('RegWriteStringValue', 'RegWriteExpandStringValue', 'RegWriteMultiStringValue',
                   'RegWriteDWordValue', 'RegWriteQWordValue', 'RegWriteBinaryValue', 'RegDeleteValue',
                   'RegDeleteKeyIncludingSubkeys', 'RegDeleteKeyIfEmpty', 'RegisterPreviousData', 'SetPreviousData'):
            self.assertNotIn(fn, self.text)
        self.assertNotIn('[Registry]', self.text)

    def test_inno_previous_data_stays_off(self):
        # the reason the folders have their own file: Inno's previous data lives in the uninstall key, never made here
        self.assertEqual(self.setup_lines('UsePreviousAppDir'), ['no'])
        self.assertEqual(self.setup_lines('Uninstallable'), ['no'])
        self.assertEqual(self.setup_lines('CreateUninstallRegKey'), ['no'])

    def test_real_file_and_test_file(self):
        m = re.search(r"function RememberFile: String;\s*begin\s*if TestMode then\s*"
                      r"Result := ExpandConstant\('\{param:P64REMEMBERFILE\|\}'\)\s*else\s*"
                      r"Result := ExpandConstant\('\{localappdata\}\\Vox Populi 64-bit patch\\installer-folders\.txt'\);",
                      self.text)
        self.assertIsNotNone(m, 'RememberFile: the test file only in test mode, else {localappdata}')
        self.assertEqual(self.text.count('{param:P64REMEMBERFILE|}'), 1)
        self.assertIn("if TestMode and (ExpandConstant('{param:P64FOLDERTEST|}') <> '') then", self.text)

    def test_the_real_apply_is_never_in_test_mode(self):
        self.assertRegex(self.text, r"if not TestMode then\s+RememberApply\(ExpandConstant\('\{param:DIR\|\}'\) = '', "
                                    r"GameDirPage\.Values\[0\] = ''\);")

    def test_written_only_after_a_successful_install(self):
        self.assertEqual(len(re.findall(r'^\s*RememberSave;', self.text, re.M)), 1, 'one call')
        self.assertEqual(len(re.findall(r'^\s*RememberForget;', self.text, re.M)), 1, 'one call')
        self.assertRegex(self.text, r"if RemoveLogsBox\.Checked then\s+RememberForget;")
        m = re.search(r"Log\('installed: \{#P64Release\}.*?RememberSave;", self.text, re.S)
        self.assertIsNotNone(m)
        self.assertLess(len(m.group(0)), 400, 'RememberSave is not right after the "installed:" line')

    def test_self_test_default_is_default_dir_name(self):
        default = self.setup_lines('DefaultDirName')
        self.assertEqual(default, ["{userdocs}\\My Games\\Sid Meier's Civilization 5"])
        self.assertIn("WizardForm.DirEdit.Text := ExpandConstant('%s');" % default[0].replace("'", "''"), self.text)


@unittest.skipUnless(ti.ISCC.is_file(), 'Inno Setup 6.2.2 is not installed')
class SilentRunTests(unittest.TestCase):
    """Silent test-mode runs of a stub installer (install_stub.iss)."""

    run_setup = ti.InstallerTests.run_setup

    @classmethod
    def setUpClass(cls):
        ti.SCRATCH_ROOT.mkdir(parents=True, exist_ok=True)
        cls.tmp = Path(tempfile.mkdtemp(prefix='t5161-', dir=ti.SCRATCH_ROOT))
        cls.env = dict(os.environ, C5_QUIETLOCK_DIR=str(cls.tmp / 'locks'), C5_JOB_OWNER='test-5161')
        cls.desk = ti.HiddenDesktop('C5T5161')
        cls.vt = ti.version_table(cls.tmp / 'vp_releases.tsv')
        w = ti.make_work(cls.tmp / 'w22', 22, ti.VP_STD)
        out = cls.tmp / 'out'
        rc, txt = ti.build(w, out, vt=cls.vt, env=cls.env)
        if rc != 0:
            raise AssertionError('the fixture build failed (exit %d): %s' % (rc, txt))
        rec = json.loads((out / 'build-record.json').read_text(encoding='utf-8'))
        cls.exe = out / rec['exe']['file']
        cls.n = 0

    @classmethod
    def tearDownClass(cls):
        cls.desk.close()
        if os.environ.get('C5_KEEP_SCRATCH') == '1':
            print('scratch kept: %s' % cls.tmp, file=sys.stderr)
        else:
            shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        type(self).n += 1
        self.base = self.tmp / ('case%02d' % self.n)
        # the remembered folders' file, as under {localappdata} (a folder of its own, removed with the file)
        self.rem = self.base / 'appdata' / 'Vox Populi 64-bit patch' / 'installer-folders.txt'

    def proton(self, name='a', **kw):
        return ProtonTrees(self.base / name, **kw)

    def plain(self, name, **kw):
        return ti.Trees(self.base / name, **kw)

    def remember_arg(self):
        return '/P64REMEMBERFILE=' + ti.q(str(self.rem))

    def offered(self, t, *extra, action='install'):
        """A run with /P64FOLDERTEST: the rows it wrote, as {'mygames': (folder, source), 'gamedir': (...)}."""
        f = t.root / ('offer-%d.txt' % self.n)
        rc, log = self.run_setup(t, action, self.remember_arg(), '/P64FOLDERTEST=' + ti.q(str(f)), *extra)
        self.assertTrue(f.is_file(), log[-3000:])
        rows = {}
        for ln in f.read_text(encoding='utf-8-sig').splitlines():
            k, folder, src = ln.split('|')
            rows[k] = (folder, src)
        self.assertEqual(sorted(rows), ['gamedir', 'mygames'])
        return rc, log, rows

    def remembered(self) -> dict:
        raw = self.rem.read_bytes()
        self.assertTrue(raw.startswith(b'\xef\xbb\xbf'), 'not UTF-8 with a BOM')
        lines = raw.decode('utf-8-sig').splitlines()
        self.assertEqual(lines[0], MAGIC)
        return dict(ln.split('\t', 1) for ln in lines[1:] if ln)

    def write_rem(self, *lines, bom=True):
        self.rem.parent.mkdir(parents=True, exist_ok=True)
        self.rem.write_bytes((BOM if bom else '').encode('utf-8') + '\r\n'.join(lines).encode('utf-8') + b'\r\n')

    # --- (1) remembered after an install with custom folders, offered on the next run

    def test_install_with_proton_folders_then_the_next_run_offers_them(self):
        t = self.proton(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIsNotNone(t.record(), 'the stub install wrote no record')
        rem = self.remembered()
        self.assertEqual(rem['mygames'], str(t.mg))
        self.assertEqual(rem['gamedir'], str(t.game))
        # the patch release the install log names (the fixture's layout name)
        self.assertEqual(rem['release'], re.search(r'installed: ([^,]+),', log).group(1))
        self.assertIn('folders: none remembered (no %s): today\'s detection' % self.rem, log)
        self.assertIn('folders: remembered for the next run in %s: My Games %s; game %s' % (self.rem, t.mg, t.game), log)
        # the next run (its own /DIR and /GAMEDIR name another place: the offer comes from the file alone)
        other = self.plain('other', mods=ti.VP_STD)
        rc, log, rows = self.offered(other)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'], (str(t.mg), 'remembered'))
        self.assertEqual(rows['gamedir'], (str(t.game), 'remembered'))
        self.assertIn('folders: the My Games folder of the last install is offered: %s' % t.mg, log)
        self.assertIn('folders: the game folder of the last install is offered: %s' % t.game, log)
        # that run installed into its own /DIR (test mode) and now remembers those folders
        self.assertIsNotNone(other.record())
        rem = self.remembered()
        self.assertEqual((rem['mygames'], rem['gamedir']), (str(other.mg), str(other.game)))

    def test_folder_names_outside_the_code_page_round_trip(self):
        t = self.proton(mods=ti.VP_STD, user='Игрок Ærøskøbing')
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(self.remembered()['mygames'], str(t.mg))
        rc, log, rows = self.offered(self.plain('other', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'], (str(t.mg), 'remembered'))

    def test_the_same_folders_again_on_an_update(self):
        t = self.proton(mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        rc, log, rows = self.offered(t)
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'], (str(t.mg), 'remembered'))
        self.assertEqual(rows['gamedir'], (str(t.game), 'remembered'))

    # --- (2) a remembered folder that no longer holds the game: today's detection, one log line

    def check_detection(self, rows):
        self.assertEqual(rows['mygames'][1], 'detection')
        self.assertTrue(rows['mygames'][0].endswith("\\My Games\\Sid Meier's Civilization 5"), rows['mygames'])
        self.assertEqual(rows['gamedir'], ('', 'detection'))

    def test_folders_gone_fall_back_with_one_line_each(self):
        gone_mg, gone_game = self.base / 'gone' / 'mg', self.base / 'gone' / 'game'
        self.write_rem(MAGIC, 'mygames\t%s' % gone_mg, 'gamedir\t%s' % gone_game, 'release\tRelease-0.0.1')
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.check_detection(rows)
        lines = folder_lines(log)
        mg_lines = [ln for ln in lines if 'My Games folder' in ln]
        game_lines = [ln for ln in lines if 'game folder' in ln and 'My Games' not in ln]
        self.assertEqual(len(mg_lines), 1, lines)
        self.assertEqual(len(game_lines), 1, lines)
        self.assertIn('folders: the remembered My Games folder %s no longer exists or holds neither config.ini nor '
                      'MODS: today\'s detection' % gone_mg, mg_lines[0])
        self.assertIn('folders: the remembered game folder no longer holds the game (%s is not the Civilization V '
                      'folder: it has no Assets\\DLC\\Expansion2 (Brave New World).): today\'s detection' % gone_game,
                      game_lines[0])

    def test_folders_that_exist_but_no_longer_hold_the_game(self):
        old = self.plain('old', mods=ti.VP_STD)
        shutil.rmtree(old.mg / 'MODS')                     # neither config.ini nor MODS
        (old.game / 'CivilizationV_DX11.exe').unlink()     # the game uninstalled, its folder left
        self.write_rem(MAGIC, 'mygames\t%s' % old.mg, 'gamedir\t%s' % old.game)
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.check_detection(rows)
        self.assertIn('%s has no CivilizationV_DX11.exe' % old.game, log)
        self.assertEqual(len([ln for ln in folder_lines(log) if "today's detection" in ln]), 2, folder_lines(log))

    def test_my_games_with_config_ini_only_is_still_offered(self):
        old = self.plain('old', config_ini=True)
        self.write_rem(MAGIC, 'mygames\t%s' % old.mg)
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'], (str(old.mg), 'remembered'))
        self.assertEqual(rows['gamedir'], ('', 'detection'))   # no game line: nothing said about it

    def test_one_folder_good_the_other_gone(self):
        good = self.plain('good', mods=ti.VP_STD)
        self.write_rem(MAGIC, 'mygames\t%s' % (self.base / 'nowhere'), 'gamedir\t%s' % good.game)
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'][1], 'detection')
        self.assertEqual(rows['gamedir'], (str(good.game), 'remembered'))

    def test_no_file_detection(self):
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.check_detection(rows)
        self.assertIn('folders: none remembered (no %s): today\'s detection' % self.rem, log)

    def test_a_file_of_another_format_is_not_read(self):
        good = self.plain('good', mods=ti.VP_STD)
        for n, lines in enumerate((('VP64-INSTALLER-FOLDERS\t2', 'mygames\t%s' % good.mg),
                                   ('mygames\t%s' % good.mg, 'gamedir\t%s' % good.game),
                                   ())):
            self.write_rem(*lines)
            rc, log, rows = self.offered(self.plain('t%d' % n, mods=ti.VP_STD))
            self.assertEqual(rc, 0, log[-3000:])
            self.check_detection(rows)
            self.assertIn('folders: %s is not a file of remembered folders of format 1: today\'s detection' % self.rem,
                          log)
            self.assertEqual(len(folder_lines(log)), 2, folder_lines(log))   # that line, then the install's own

    def test_a_file_without_bom_is_read(self):
        good = self.plain('good', mods=ti.VP_STD)
        self.write_rem(MAGIC, 'mygames\t%s\\' % good.mg, 'gamedir\t%s' % good.game, bom=False)
        rc, log, rows = self.offered(self.plain('t', mods=ti.VP_STD))
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(rows['mygames'], (str(good.mg), 'remembered'))   # a trailing backslash is dropped
        self.assertEqual(rows['gamedir'], (str(good.game), 'remembered'))

    # --- nothing remembered from a run that did not install

    def test_a_refused_install_remembers_nothing(self):
        t = self.plain('t')                       # no Vox Populi: refused
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 7, log[-3000:])
        self.assertFalse(self.rem.exists())
        self.assertNotIn('folders: remembered', log)

    def test_a_failed_install_remembers_nothing_and_keeps_the_old_file(self):
        good = self.plain('good', mods=ti.VP_STD)
        self.write_rem(MAGIC, 'mygames\t%s' % good.mg, 'gamedir\t%s' % good.game)
        before = self.rem.read_bytes()
        t = self.plain('t', mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', self.remember_arg(), '/P64STUBFAIL=install')
        self.assertEqual(rc, 20, log[-3000:])
        self.assertEqual(self.rem.read_bytes(), before)
        self.assertNotIn('folders: remembered', log)

    def test_an_unwritable_file_is_one_line_and_the_install_stands(self):
        t = self.plain('t', mods=ti.VP_STD)
        self.rem.mkdir(parents=True)              # a folder where the file goes: it cannot be written
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        self.assertIsNotNone(t.record())
        self.assertIn('folders: %s could not be written (the next run offers today\'s detection; the install is not '
                      'affected)' % self.rem, log)

    # --- removal

    def test_removal_keeps_the_file_unless_settings_go_too(self):
        t = self.plain('t', mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        before = self.rem.read_bytes()
        rc, log = self.run_setup(t, 'remove', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(self.rem.read_bytes(), before, 'a plain removal changed the remembered folders')
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        rc, log = self.run_setup(t, 'remove', self.remember_arg(), '/REMOVELOGS=1')
        self.assertEqual(rc, 0, log[-3000:])
        self.assertFalse(self.rem.exists())
        self.assertFalse(self.rem.parent.exists(), 'its empty folder was left')
        self.assertIn('folders: %s removed (the remembered folders)' % self.rem, log)

    def test_a_failed_removal_keeps_the_file(self):
        t = self.plain('t', mods=ti.VP_STD)
        rc, log = self.run_setup(t, 'install', self.remember_arg())
        self.assertEqual(rc, 0, log[-3000:])
        rc, log = self.run_setup(t, 'remove', self.remember_arg(), '/REMOVELOGS=1', '/P64STUBFAIL=remove')
        self.assertEqual(rc, 21, log[-3000:])
        self.assertTrue(self.rem.is_file())

    # --- test mode without /P64REMEMBERFILE: nothing read or written

    def test_test_mode_without_the_file_reads_and_writes_nothing(self):
        real = Path(os.environ.get('LOCALAPPDATA', '')) / 'Vox Populi 64-bit patch' / 'installer-folders.txt'
        stamp = (real.stat().st_mtime_ns, real.stat().st_size) if real.is_file() else None
        t = self.plain('t', mods=ti.VP_STD)
        f = t.root / 'offer.txt'
        rc, log = self.run_setup(t, 'install', '/P64FOLDERTEST=' + ti.q(str(f)))
        self.assertEqual(rc, 0, log[-3000:])
        self.assertEqual(folder_lines(log), [])
        rows = dict((ln.split('|')[0], ln.split('|')[2]) for ln in f.read_text(encoding='utf-8-sig').splitlines())
        self.assertEqual(rows, {'mygames': 'detection', 'gamedir': 'detection'})
        self.assertEqual((real.stat().st_mtime_ns, real.stat().st_size) if real.is_file() else None, stamp,
                         'a test-mode run touched the real remembered-folders file')
        self.assertFalse(self.rem.exists())


if __name__ == '__main__':
    unittest.main()
