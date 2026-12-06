"""UI art store (shell/composite/ui_art_format.h, shared by the x64 generator and the x86 compositor) and the compositor's
art switch (shell/composite/ui_art.cpp).

- ui_art_test.exe (shell/tests/ui_art_test.cpp, built by shell\\build.cmd; started on the hidden desktop): the format section,
  the store's sizes, the texture hash and its parity vector, the index and file header parsing with every refusal (a count or
  a size that would wrap in 32 bits among them), the lookup and the file names; then the compositor's art switch
  (shell/composite/ui_art.cpp) on WARP devices and synthetic stores under a non-ASCII folder: the size picked, recording and
  substitution at 150 and 200 with the bytes read back, every texture that must not be recorded, a reused address, a view
  freed alone, a bind held across a switch on another thread, the bind's arguments, a write dropping a texture, the rebind at
  a switch (the original put back only from the slot's own reference), another device, damaged and missing stores, a second thread and a creation while a size is in use.
  Synthetic data only.
Skipped counts as failed (conftest.py).
"""
import re

import pytest

import shellrun

MIN_UNIT_CHECKS = 200   # 2026-12-06: a lower bound
SECTIONS = ("format", "pick", "record", "notrecorded", "reused", "viewonly", "held", "bindargs", "written", "rebind",
            "shadow", "otherdevice", "damaged", "thread", "late")


def run_unit(built, tmp_path, hidden_desktop, *args):
    exe = built / "ui_art_test.exe"
    if not exe.exists():
        pytest.fail("ui_art_test.exe missing in %s: rebuild with shell\\build.cmd" % built)
    out = tmp_path / "unit.txt"
    p = shellrun.launch([str(exe), *args], hidden_desktop, console=True, out_path=out)
    try:
        code = p.wait(120)
    finally:
        p.kill()
        p.close()
    return code, out.read_text(encoding="utf-8", errors="replace") if out.exists() else ""


def test_ui_art_unit(built, tmp_path, hidden_desktop):
    code, text = run_unit(built, tmp_path, hidden_desktop, str(tmp_path / "scratch"))
    assert code == 0, text
    m = re.search(r"ui_art_test: OK (\d+) checks", text)
    assert m and int(m.group(1)) >= MIN_UNIT_CHECKS, text
    for part in SECTIONS:
        assert "ui_art_test: %s: done" % part in text, (part, text)


def test_ui_art_unit_fails_on_a_failed_check(built, tmp_path, hidden_desktop):
    """The runner's own negative: one check that must fail makes the program exit 1 with no OK line."""
    code, text = run_unit(built, tmp_path, hidden_desktop, str(tmp_path / "scratch"), "--expect-fail")
    assert code == 1 and "FAIL line" in text and "OK " not in text, text


def test_ui_art_unit_usage(built, tmp_path, hidden_desktop):
    code, text = run_unit(built, tmp_path, hidden_desktop)
    assert code == 2 and "usage" in text and "OK" not in text, text
