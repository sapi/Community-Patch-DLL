"""One rename retry for all of VP64 (Task 25): its count and interval are defined in exactly one place,
64bit/common/include/vp64_rename_retry.h, and every user takes them from there: the installer (install.iss #includes the
header; its test programs get it through install.iss), vp64fonts (fonts/include/vp64_fonts.h #includes it) and the
Python tests (rename_retry_header.py parses it).

    python -m pytest 64bit/tools/installer/tests/test_rename_retry.py -q

Standard library only, nothing built: a sweep of the source tree (64bit/ without deps/, research/ and docs).
Allowed outside the header: a unit test of RenameWithRetry itself (C++ under a tests/ folder) may pass small numbers of
its own, so that it runs fast; that is the function under test, not the setting.
"""
from __future__ import annotations

import re
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import rename_retry_header as rrh  # noqa: E402

ROOT = HERE.parents[2]   # 64bit/
HEADER = ROOT / 'common' / 'include' / 'vp64_rename_retry.h'
SKIP_DIRS = {'deps', 'research', 'docs', 'build', '.git', '__pycache__'}
SOURCE_SUFFIXES = {'.c', '.cpp', '.h', '.hpp', '.inl', '.iss', '.pas', '.py', '.cmd', '.bat', '.ps1'}

# a constant named for a rename or move retry, set to a number: kRenameTries = 40, P64MoveRetries = 25, rename_wait_ms=5
NAMED_CONSTANT = re.compile(r'\b\w*(?:rename|move)\w*(?:retr|tries|wait)\w*\s*(?::=|=)\s*\d', re.I)
# a product call of the generator's retry with numbers of its own (the defaults come from the header)
LITERAL_CALL = re.compile(r'\bRenameWithRetry\s*\([^;]*?\b\d+\s*,\s*\d+\b')
# an expected retry log line with its numbers written out (tests take them from the header)
LITERAL_LOG = re.compile(r'retry \d+ of \d+|of \d+ in \d+ ms|after \d+ retries|\b\d+ x \d+ ms|\d+ times, \d+ ms apart', re.I)


def sources():
    for p in ROOT.rglob('*'):
        rel = p.relative_to(ROOT)
        if any(part in SKIP_DIRS for part in rel.parts[:-1]) or not p.is_file():
            continue
        if p.suffix.lower() in SOURCE_SUFFIXES and p.resolve() != Path(__file__).resolve():
            yield p, rel


def in_tests(rel: Path) -> bool:
    return 'tests' in rel.parts


class SingleSourceTests(unittest.TestCase):

    def test_the_header_defines_both_numbers_once(self):
        self.assertTrue(HEADER.is_file(), HEADER)
        retries, wait_ms = rrh.read(HEADER)
        self.assertGreater(retries, 0)
        self.assertGreater(wait_ms, 0)

    def test_the_header_keeps_to_what_both_preprocessors_accept(self):
        # ISPP (Inno Setup 6.2.2) and the C preprocessor: whole-line // comments, #ifndef/#define/#endif, no /* */,
        # nothing after a #define's value
        for n, line in enumerate(HEADER.read_text(encoding='utf-8').splitlines(), 1):
            s = line.strip()
            if not s or s.startswith('//'):
                continue
            self.assertRegex(s, r'^#(?:ifndef \w+|define \w+(?: \d+)?|endif)$', f'line {n}: {line!r}')
            self.assertNotIn('/*', s)

    def test_no_retry_count_or_interval_is_defined_anywhere_else(self):
        found = []
        for p, rel in sources():
            if p.resolve() == HEADER.resolve():
                continue
            text = p.read_text(encoding='utf-8', errors='replace')
            for n, line in enumerate(text.splitlines(), 1):
                if NAMED_CONSTANT.search(line):
                    found.append(f'{rel}:{n}: a named retry constant: {line.strip()}')
                if not in_tests(rel) and LITERAL_CALL.search(line):
                    found.append(f'{rel}:{n}: RenameWithRetry with numbers of its own: {line.strip()}')
                if p.suffix.lower() in ('.py', '.iss') and LITERAL_LOG.search(line):
                    found.append(f'{rel}:{n}: retry numbers written out: {line.strip()}')
        if found:
            self.fail('define the rename retry only in ' + str(HEADER.relative_to(ROOT)) + ':\n' + '\n'.join(found))

    def test_the_installer_takes_them_from_the_header(self):
        text = (ROOT / 'tools' / 'installer' / 'install.iss').read_text(encoding='utf-8')
        self.assertTrue('#include "..\\..\\common\\include\\vp64_rename_retry.h"' in text, 'install.iss: no #include')
        self.assertTrue(re.search(r'\bP64MoveRetries\s*=\s*\{#VP64_RENAME_RETRIES\}\s*;', text), 'P64MoveRetries')
        self.assertTrue(re.search(r'\bP64MoveWaitMs\s*=\s*\{#VP64_RENAME_WAIT_MS\}\s*;', text), 'P64MoveWaitMs')

    def test_the_fonts_generator_takes_them_from_the_header(self):
        h = (ROOT / 'fonts' / 'include' / 'vp64_fonts.h').read_text(encoding='utf-8')
        self.assertTrue('#include "../../common/include/vp64_rename_retry.h"' in h, 'vp64_fonts.h: no #include')
        self.assertTrue(re.search(r'int tries\s*=\s*VP64_RENAME_RETRIES', h), 'RenameWithRetry: default tries')
        self.assertTrue(re.search(r'int waitMs\s*=\s*VP64_RENAME_WAIT_MS', h), 'RenameWithRetry: default waitMs')
        gen = (ROOT / 'fonts' / 'src' / 'generate.cpp').read_text(encoding='utf-8')
        self.assertFalse(re.search(r'kRename(?:Tries|WaitMs)', gen), 'generate.cpp still has kRenameTries/kRenameWaitMs')

    def test_the_python_tests_take_them_from_the_header(self):
        for name in ('test_uiart_step.py', 'test_fonts_step.py'):
            self.assertTrue('import rename_retry_header' in (HERE / name).read_text(encoding='utf-8'), name)


if __name__ == '__main__':
    unittest.main()
