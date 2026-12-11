"""test_particle_check.py - ticket 4789: the error paths of particle_check.py (exit codes and the named reason).

    python -I -m pytest -q -p no:cacheprovider render/tools/effects/test_particle_check.py

Every case stops before any record is read. The last case needs the fit table, the census and the records at their
default places (outside git) and an install; without them it FAILS (a skipped check is a failed check).
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / 'particle_check.py'


def run(*args):
    cp = subprocess.run([sys.executable, '-I', '-X', 'utf8', str(SCRIPT)] + [str(a) for a in args],
                        capture_output=True, text=True, timeout=600)
    return cp.returncode, cp.stdout + cp.stderr


def test_out_inside_the_repository_is_refused():
    rc, text = run('--tool', SCRIPT, '--out', HERE / 'no-such-out')
    assert rc == 2 and 'outside the repository' in text
    assert not (HERE / 'no-such-out').exists()


def test_absent_table_is_a_named_failure():
    with tempfile.TemporaryDirectory() as d:
        rc, text = run('--tool', SCRIPT, '--out', Path(d) / 'o', '--table', Path(d) / 'none.jsonl')
        assert rc == 3 and 'SKIP = FAIL: fit table absent' in text
        assert not (Path(d) / 'o').exists()


def test_absent_tool_is_a_named_failure():
    with tempfile.TemporaryDirectory() as d:
        table = Path(d) / 't.jsonl'
        table.write_text('', encoding='ascii')
        rc, text = run('--tool', Path(d) / 'none.exe', '--out', Path(d) / 'o', '--table', table)
        assert rc == 3 and 'SKIP = FAIL: tool absent' in text


def test_absent_census_and_records_are_named_failures():
    with tempfile.TemporaryDirectory() as d:
        table = Path(d) / 't.jsonl'
        table.write_text('', encoding='ascii')
        rc, text = run('--tool', SCRIPT, '--out', Path(d) / 'o', '--table', table, '--census', Path(d) / 'nc')
        assert rc == 3 and 'SKIP = FAIL: census absent' in text
        (Path(d) / 'c').mkdir()
        (Path(d) / 'c' / 'cover_set.tsv').write_text('order\tviseffect\tpsb_files\n', encoding='ascii')
        rc, text = run('--tool', SCRIPT, '--out', Path(d) / 'o', '--table', table, '--census', Path(d) / 'c',
                       '--sweep', Path(d) / 'no-sweep')
        assert rc == 3 and 'SKIP = FAIL: records absent' in text


def test_no_row_to_check_fails():
    # the real inputs at their default places, an order that does not exist: nothing checked -> exit 4
    table = Path('C:/c5-64bit-work/5265/table/fit_table.jsonl')
    assert table.is_file(), 'the fit table is absent: this check FAILS (it is not skipped)'
    with tempfile.TemporaryDirectory() as d:
        rc, text = run('--tool', SCRIPT, '--out', Path(d) / 'o', '--orders', '99999')
        assert rc == 4 and 'no row could be checked' in text, text
