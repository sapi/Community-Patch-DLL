"""Ticket 5381 (beta 8, 2026-12-09): the server's database write recording covers every database import of the DLL.

server/src/remote/srv_remote_db.cpp SrvDbInstall fails the run loudly when the game DLL imports a member of
CvGameDatabase_x64.dll that is neither hooked (kHooks) nor known not to write (kNeutral). Beta 8's pin (upstream #13791
and #13800) started to import Connection::LogError and LogMessage; nothing caught it before the take's offline stage.

Checks:
- static (always): the two tables parse, hold no duplicates, and name the three logging members;
- every built x64 DLL named in C5_DB_COVERAGE_DLLS (paths joined by ';', e.g. a take's std and m43 builds): its whole
  import list from CvGameDatabase_x64.dll is covered. Skipped when the variable is not set.
Own code (GPL-3.0-or-later).
"""
import os
import re
import struct
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'server' / 'src' / 'remote' / 'srv_remote_db.cpp'
DB_DLL = 'cvgamedatabase_x64.dll'


def table(text, start):
    """The string literals of the C array that begins at the line containing start."""
    i = text.index(start)
    j = text.index('};', i)
    body = re.sub(r'//[^\n]*', '', text[i:j])
    return re.findall(r'"([^"]+)"', body)


def tables():
    text = SRC.read_text(encoding='utf-8')
    return table(text, 'const HookDef kHooks[] = {'), table(text, 'const char* const kNeutral[] = {')


def imports_from(dll_path, dll_name=DB_DLL):
    """The names a PE32+ image imports from dll_name (case-insensitive), by its import directory."""
    data = Path(dll_path).read_bytes()
    pe = struct.unpack_from('<I', data, 0x3C)[0]
    assert data[pe:pe + 4] == b'PE\0\0', 'not a PE image'
    nsec, opt_size = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
    opt = pe + 24
    assert struct.unpack_from('<H', data, opt)[0] == 0x20B, 'not PE32+'
    imp_rva = struct.unpack_from('<I', data, opt + 112 + 8)[0]   # data directory 1 (imports)
    secs = []
    for k in range(nsec):
        s = opt + opt_size + 40 * k
        vsize, va, rsize, raw = struct.unpack_from('<IIII', data, s + 8)
        secs.append((va, max(vsize, rsize), raw))

    def off(rva):
        for va, size, raw in secs:
            if va <= rva < va + size:
                return rva - va + raw
        raise ValueError(f'RVA {rva:#x} in no section')

    def cstr(rva):
        o = off(rva)
        return data[o:data.index(b'\0', o)].decode('ascii')

    names = []
    d = off(imp_rva)
    while True:
        oft, _, _, name_rva, ft = struct.unpack_from('<IIIII', data, d)
        if not (oft or name_rva or ft):
            break
        if cstr(name_rva).lower() == dll_name:
            t = off(oft or ft)
            while True:
                entry = struct.unpack_from('<Q', data, t)[0]
                if not entry:
                    break
                if not entry & (1 << 63):
                    names.append(cstr((entry & 0x7FFFFFFF) + 2))   # IMAGE_IMPORT_BY_NAME: hint (2 bytes), name
                t += 8
        d += 20
    return names


class Tables(unittest.TestCase):
    def test_tables_parse_and_have_no_duplicates(self):
        hooks, neutral = tables()
        self.assertGreaterEqual(len(hooks), 20, hooks)
        self.assertGreaterEqual(len(neutral), 25, neutral)
        both = hooks + neutral
        self.assertEqual(len(both), len(set(both)), sorted({n for n in both if both.count(n) > 1}))

    def test_logging_members_are_neutral(self):
        _, neutral = tables()
        for n in ('?LogError@Connection@Database@@QEBAXPEBD@Z', '?LogMessage@Connection@Database@@QEBAXPEBD@Z',
                  '?LogWarning@Connection@Database@@QEBAXPEBD@Z'):
            self.assertIn(n, neutral)


class BuiltDlls(unittest.TestCase):
    def test_every_database_import_is_covered(self):
        paths = [p for p in os.environ.get('C5_DB_COVERAGE_DLLS', '').split(';') if p.strip()]
        if not paths:
            raise unittest.SkipTest('C5_DB_COVERAGE_DLLS names no built x64 DLL')
        hooks, neutral = tables()
        known = set(hooks) | set(neutral)
        for p in paths:
            with self.subTest(dll=p):
                imps = imports_from(p)
                self.assertGreater(len(imps), 0, f'{p}: no import from {DB_DLL}')
                self.assertEqual(sorted(set(imps) - known), [], f'{p}: {len(imps)} imports from {DB_DLL}')
                print(f'{p}: {len(imps)} imports from {DB_DLL}, all covered')


if __name__ == '__main__':
    unittest.main()
