"""Ticket 5200 (epic 0377, R2): the minimap texture probe, shell/composite/minimap_copy.cpp.

- minimap_copy_host.exe (shell/tests/minimap_copy_host.cpp, built by shell\\build.cmd): a real D3D11 device on WARP and a
  synthetic view table in the host's memory. The view table's byte pattern on fake images of every known build (zeros,
  one byte broken, the symbol not carried, an unknown build: refused; laid: the table's address from the build table).
  The reusable part: a handle resolved through an SRV, an RTV or a texture word; a bad handle, an empty entry, an object
  that is not D3D11's, a faulting object, an unreadable table and another device's texture refused; the copy rules
  (IMMUTABLE, DYNAMIC, multisampled, depth refused; STAGING allowed); a pattern copied and read back; a source of another
  size refused; the block's seqlock (never written, odd, unknown version). The probe end to end on a fake main section:
  one resolve and one log line per broadcast, a copy at every Present, a wrong-size texture LOUD and off until the next
  load, each failure LOUD and off, B8G8R8A8, minimap_probe=1 (no copy) and 1 -> 2 at run time, a resize, the EXE not
  validated (refused for the process).
- the wiring: the composite calls the probe at Present and releases it with its resources, reads and logs the key, the
  shipped ini carries minimap_probe=0, the build makes the DLL with it and the host; the proxy reads the same key and the
  bridge has the minimap listener.
- the pattern row against the golden EXEs of both builds (the same row as fow_models.cpp's).
Skipped counts as failed (conftest.py).
"""
import re
import subprocess

import pytest

import shellrun

MIN_UNIT_CHECKS = 100   # 2026-12-01: 101 checks with the pattern section on both known builds


def run_unit(built):
    exe = built / "minimap_copy_host.exe"
    if not exe.exists():
        pytest.fail("minimap_copy_host.exe missing in %s: rebuild with shell\\build.cmd" % built)
    return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120, creationflags=subprocess.CREATE_NO_WINDOW)


def test_minimap_copy_unit(built):
    p = run_unit(built)
    assert p.returncode == 0, p.stdout + p.stderr
    m = re.search(r"minimap_copy_host: OK (\d+) checks", p.stdout)
    assert m and int(m.group(1)) >= MIN_UNIT_CHECKS, p.stdout
    for part in ("patterns", "resolve", "probe"):
        assert "minimap_copy_host: %s: done" % part in p.stdout, p.stdout


def test_minimap_copy_unit_runs_both_builds(built):
    p = run_unit(built)
    assert p.returncode == 0, p.stdout + p.stderr
    for sb in ("4390913", "26577625"):
        assert re.search(r"minimap_copy_host: patterns on .*%s.*: done" % sb, p.stdout), p.stdout


def test_wiring():
    src = (shellrun.SHELL / "composite" / "shell_composite.cpp").read_text(encoding="utf-8")
    assert '#include "minimap_copy.h"' in src
    assert "MinimapProbe_OnPresent(mme);" in src and "MinimapProbe_Shutdown(why);" in src
    assert 'get(L"minimap_probe", v, MAX_PATH)' in src and 'add("minimap_probe", "%d", ' in src
    ini = (shellrun.SHELL / "composite" / "shell_composite.ini").read_text(encoding="utf-8")
    assert re.search(r"^minimap_probe=0$", ini, re.M)
    build = (shellrun.SHELL / "build.cmd").read_text(encoding="utf-8")
    assert '"%ROOT%composite\\minimap_copy.cpp"' in build and "minimap_copy_host.exe" in build
    shared = (shellrun.SHELL / "common" / "shell_shared.h").read_text(encoding="utf-8")
    assert "#define VPSHELL_MINIMAP_OFFSET 640u" in shared and "static_assert(sizeof(VPShellMinimap) == 64" in shared
    rt = (shellrun.REPO / "proxy" / "src" / "proxy_ui_bridge_rt.cpp").read_text(encoding="utf-8")
    assert 'L"minimap_probe"' in rt and 'L"VPSHELL_MINIMAP_PROBE"' in rt and "VPSHELL_MINIMAP(g_mmHdr)" in rt
    assert "UiBridge::ConfigureMinimap(true);" in rt
    bridge = (shellrun.REPO / "proxy" / "src" / "proxy_ui_bridge.cpp").read_text(encoding="utf-8")
    assert "int MinimapListener(lua_State* L)" in bridge


X_RE = re.compile(r'X\(\s*([A-Za-z0-9_]+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"([^"]*)"\s*\)')


@pytest.mark.parametrize("rel", ["shell/composite/minimap_copy.cpp", "shell/composite/minimap_copy.h"])
def test_no_va_literal_and_rows_name_symbols(rel):
    """No hex literal in the EXE's address range outside the pattern row (D202: the addresses are the build table's), and
    the row names catalogue symbols; the row is fow_models.cpp's own (one pattern, checked by gen_table there)."""
    import sys
    sys.path.insert(0, str(shellrun.REPO))
    from tools.exebuild import table
    text = (shellrun.REPO / rel).read_text(encoding="utf-8")
    src = X_RE.sub("", text)
    bad = [m.group(0) for m in re.finditer(r"0x([0-9A-Fa-f]{6,8})\b", src) if 0x400000 <= int(m.group(1), 16) < 0x6900000]
    assert not bad, (rel, bad)
    names = table.by_name()
    rows = X_RE.findall(text)
    assert len(rows) == (1 if rel.endswith(".cpp") else 0), (rel, len(rows))
    fow = X_RE.findall((shellrun.REPO / "shell/composite/fow_models.cpp").read_text(encoding="utf-8"))
    for at, name, tmpl in rows:
        assert at.startswith("VPX_") and at[4:] in names, (rel, name, at)
        for op in re.findall(r"[RC]\(([^)]*)\)", tmpl):
            assert op.replace("VPX_", "") in names, (rel, name, op)
        assert (at, name, tmpl) in fow, (rel, name)


def test_the_row_matches_both_golden_exes():
    """The row against the golden EXE of both known builds, with this catalogue's local tables (gen_table's rules).
    Missing tables or golden copies fail naming them."""
    import exe_golden
    from tools.exebuild import gen_table, pe32, table
    rel = "shell/composite/minimap_copy.cpp"
    syms = table.symbols()
    names = {s.name for s in syms}
    by_anchor = {s.anchor: s.name for s in syms if s.anchor is not None}
    rows = exe_golden.rows(rel)
    assert len(rows) == 1
    for build in exe_golden.BUILDS:
        pe = pe32.PE(str(exe_golden.golden(build)))
        vals = exe_golden.values(build)
        bad = [(name, at, reason) for _f, name, at, res, reason in gen_table.check_patterns(rows, pe, vals, by_anchor, names)
               if res != "OK"]
        assert not bad, (build, [(n, a) for n, a, _r in bad])
