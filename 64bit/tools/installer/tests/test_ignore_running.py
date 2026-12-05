"""Epic 0673 (the project owner's order, 2026-11-22): /P64IGNORERUNNING=1 is a dev-only switch that exists only in TEST
builds. Static checks of tools/installer/patch64.iss (no installer is built here):

- the parameter is read only between `#if P64TestBuild` and its `#endif` (a release installer has no such code);
- it only returns early from RunningGame and says so in the log;
- the README documents it as test-build and dev only.

    python -I -X utf8 -m unittest discover -s tools/installer/tests -p test_ignore_running.py
"""
import re
import unittest
from pathlib import Path

INST = Path(__file__).resolve().parents[1]
ISS = INST / 'patch64.iss'
README = INST / 'README.md'


def _blocks(text):
    """(start, end) line spans of every `#if P64TestBuild` ... matching `#endif` (nested #if counted)."""
    lines = text.splitlines()
    spans, i = [], 0
    while i < len(lines):
        if re.match(r'\s*#if\s+P64TestBuild\b', lines[i]):
            depth, j = 1, i + 1
            while j < len(lines) and depth:
                if re.match(r'\s*#if', lines[j]):
                    depth += 1
                elif re.match(r'\s*#endif', lines[j]):
                    depth -= 1
                j += 1
            spans.append((i, j - 1))
            i = j
        else:
            i += 1
    return spans


class IgnoreRunningSwitch(unittest.TestCase):
    def setUp(self):
        self.text = ISS.read_text(encoding='utf-8')
        self.lines = self.text.splitlines()

    def test_read_only_inside_a_test_build_block(self):
        uses = [n for n, ln in enumerate(self.lines) if 'P64IGNORERUNNING' in ln and 'param:' in ln]
        self.assertTrue(uses, 'the switch is not read anywhere in patch64.iss')
        spans = _blocks(self.text)
        for n in uses:
            self.assertTrue(any(a < n < b for a, b in spans),
                            'line %d reads /P64IGNORERUNNING outside #if P64TestBuild' % (n + 1))

    def test_it_lives_in_RunningGame_and_logs(self):
        m = re.search(r'function RunningGame: String;(.*?)\nend;', self.text, re.S)
        self.assertIsNotNone(m, 'RunningGame not found')
        body = m.group(1)
        self.assertIn('P64IGNORERUNNING', body)
        self.assertRegex(body, r"Log\('checks: /P64IGNORERUNNING=1[^']*SKIPPED'\)")

    def test_documented_as_dev_only(self):
        readme = README.read_text(encoding='utf-8')
        self.assertIn('/P64IGNORERUNNING=1', readme)
        i = readme.index('/P64IGNORERUNNING=1')
        self.assertIn('TEST builds only', readme[max(0, i - 400):i + 400])


if __name__ == '__main__':
    unittest.main()
