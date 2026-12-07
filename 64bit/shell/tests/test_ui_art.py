"""UI art store (shell/composite/ui_art_format.h, shared by the x64 generator and the x86 compositor) and the compositor's
art switch (shell/composite/ui_art.cpp).

- ui_art_test.exe (shell/tests/ui_art_test.cpp, built by shell\\build.cmd; started on the hidden desktop): the format section,
  the store's sizes, the texture hash and its parity vector, the index and file header parsing with every refusal (a count or
  a size that would wrap in 32 bits among them), the lookup and the file names; then the compositor's art switch
  (shell/composite/ui_art.cpp) on WARP devices and synthetic stores under a non-ASCII folder: the size picked, recording and
  substitution at 150 and 200 with the bytes read back, every texture that must not be recorded, a reused address, a view
  freed alone, a bind held across a switch on another thread, the bind's arguments, a write dropping a texture, the rebind at
  a switch (the original put back only from the slot's own reference), the switch turned off and on again with a write in
  between, another device, damaged and missing stores, a second thread and a creation while a size is in use; textures made before the switch loaded,
  recognised at their first bind (queued, read back on the render thread, recorded or marked once; DYNAMIC never read back,
  freed while queued, a deferred-context bind, the written-later rule, the queue's cap of 256 with 300 textures, a write
  while queued); block-compressed (BC1/2/3) and mipped originals with RGBA substitutes holding every level, the view formats
  mapped (SRGB to SRGB), part-of-chain views refused, wrong mips, BC4, data for level 0 only; the line at every switch; the
  map-draw audit (a substitute at a non-UI draw logged once per hash, only with ui_art_misses).
- the wiring in shell_composite.dll (test_host.exe on the hidden desktop, copied beside the run's DLL when a store is wanted,
  since the store root is <folder of the EXE>\\VP64\\ui-art): no store leaves the switch and its hooks off; a store (an
  index without records) turns its hooks on, PSSetShaderResources on every context variant; ui_art=0 keeps them off with a
  store; with hook_models=0 the art takes the shared hooks while the model tap's own stay off (test_model_filter.py checks
  that the tap then behaves as with the art off); ui_art turned off and on again while the host presents.
  Synthetic data only.
Skipped counts as failed (conftest.py).
"""
import re
import shutil
import struct
import time

import pytest

import shellrun

MIN_UNIT_CHECKS = 200   # 2026-12-06: a lower bound
SECTIONS = ("format", "pick", "record", "notrecorded", "reused", "viewonly", "held", "bindargs", "written", "rebind",
            "shadow", "switchoff", "otherdevice", "damaged", "thread", "late", "early", "earlycap",
            "bc", "mipchain", "audit", "misses", "queuedwrite", "codec", "codec1", "pipeline", "threads", "workerfail")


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


# ---- the wiring in shell_composite.dll -------------------------------------------------------------------------------------
HOST = ("--vsync", "0", "--occluded-sleep", "0", "--load", "after")
ART_HOOKS = ("ID3D11Device::CreateShaderResourceView", "ID3D11DeviceContext::PSSetShaderResources")
SHARED_HOOKS = ("ID3D11Device::CreateTexture2D", "ID3D11DeviceContext::Map", "ID3D11DeviceContext::UpdateSubresource",
                "ID3D11DeviceContext::CopyResource", "ID3D11DeviceContext::CopySubresourceRegion")


def write_store(exe_dir, pct):
    """An empty store for pct under <exe_dir>/VP64/ui-art: an index header without records (ui_art_format.h)."""
    d = exe_dir / "VP64" / "ui-art" / str(pct)
    d.mkdir(parents=True, exist_ok=True)
    (d / "index.bin").write_bytes(struct.pack("<8s6I", b"VP64UIA\x00", 2, pct, 0, 0, 0, 0))


def host_beside(run, name="test_host.exe"):
    """A copy of a host EXE in the run's folder, so its store root is the run's own."""
    exe = run.dir / name
    shutil.copy2(shellrun.bin_dir() / name, exe)
    return exe


def host_run(run, exe=None, seconds=4):
    """test_host (or its copy) on the hidden desktop until it exits; the composite's log lines."""
    e = {"VPSHELL_LOG": str(run.composite_log), "VPSHELL_SECTION": run.section, "VPSHELL_SHOT_DIR": str(run.dir)}
    args = [str(exe or shellrun.bin_dir() / "test_host.exe"), "--dll", str(run.dll), "--seconds", str(seconds),
            "--log", str(run.host_log), "--pos", "0,0", *HOST]
    run.host = shellrun.launch(args, run.desktop, env=e)
    code = run.host.wait(40)
    assert code == 0, (code, shellrun.tail(run.host_log, 10), shellrun.tail(run.composite_log, 20))
    return run.log_lines()


def hook_line(lines, name):
    hits = [ln for ln in lines if re.search(r"\bhook %s var 0 " % re.escape(name), ln)]
    assert hits, (name, [ln for ln in lines if " hook " in ln][:40])
    return hits[0]


def all_switches(lines):
    """Every "hooks:" line's switches, in order."""
    return [dict(re.findall(r"(\w+)=(\d)\b", ln.split("hooks: ", 1)[1].split(" (", 1)[0]))
            for ln in lines if re.search(r"\bhooks: present=", ln)]


def switches(lines):
    """The last "hooks:" line's switches."""
    hits = [ln for ln in lines if re.search(r"\bhooks: present=", ln)]
    assert hits, lines[:60]
    return dict(re.findall(r"(\w+)=(\d)\b", hits[-1].split("hooks: ", 1)[1].split(" (", 1)[0]))


def test_composite_without_a_store_leaves_the_art_off(run, built):
    """No VP64/ui-art beside the EXE: one line says so, the switch is off and its own hooks are created disabled; the
    shared hooks follow hook_models."""
    lines = host_run(run)
    assert any("ui art: no store, off" in ln for ln in lines), [ln for ln in lines if "ui art" in ln]
    sw = switches(lines)
    assert sw["uiart"] == "0" and sw["models"] == "1", sw
    for name in ART_HOOKS:
        ln = hook_line(lines, name)
        assert "switch ui_art created, disabled" in ln, ln
    for name in SHARED_HOOKS:
        ln = hook_line(lines, name)
        assert "switch hook_models (or ui_art) created, enable queued" in ln, ln


def test_composite_with_a_store_turns_the_art_hooks_on(run, built):
    """A loaded store turns the switch on: its own hooks are enabled, PSSetShaderResources on every context variant."""
    exe = host_beside(run)
    write_store(run.dir, 200)
    lines = host_run(run, exe)
    assert any("ui art: 1 store(s) loaded" in ln for ln in lines), [ln for ln in lines if "ui art" in ln]
    assert not any("ui art: no store" in ln for ln in lines)
    assert switches(lines)["uiart"] == "1"
    for name in ART_HOOKS:
        assert "switch ui_art created, enable queued" in hook_line(lines, name)
    ps = [ln for ln in lines if re.search(r"\bhook ID3D11DeviceContext::PSSetShaderResources var \d ", ln)]
    assert len(ps) >= 2, ps   # the immediate and the deferred context's implementations
    assert not any("ui art: EXCEPTION" in ln for ln in lines)


def test_composite_ui_art_0_keeps_the_art_off_with_a_store(run, built):
    """Negative: ui_art=0 with a store installed: the switch stays off, its hooks disabled."""
    exe = host_beside(run)
    write_store(run.dir, 200)
    run.set_ini(ui_art="0")
    lines = host_run(run, exe)
    assert any("ui art: off (ui_art=0)" in ln for ln in lines), [ln for ln in lines if "ui art" in ln]
    assert switches(lines)["uiart"] == "0"
    for name in ART_HOOKS:
        assert "switch ui_art created, disabled" in hook_line(lines, name)


def test_composite_art_alone_takes_the_shared_hooks(run, built):
    """hook_models=0 with the art on: the shared hooks are enabled for the art, the model tap's own (CreateBuffer, Unmap)
    stay disabled."""
    exe = host_beside(run)
    write_store(run.dir, 150)
    run.set_ini(hook_models="0")
    lines = host_run(run, exe)
    sw = switches(lines)
    assert sw["uiart"] == "1" and sw["models"] == "0", sw
    for name in SHARED_HOOKS + ART_HOOKS:
        assert "created, enable queued" in hook_line(lines, name), name
    for name in ("ID3D11Device::CreateBuffer", "ID3D11DeviceContext::Unmap"):
        ln = hook_line(lines, name)
        assert "switch hook_models created, disabled" in ln, ln


def test_composite_ui_art_off_and_on_at_run_time(run, built):
    """ui_art=0 written while the host presents: the next Present lets go of the art once (one line); ui_art=1 again turns
    it back on (one line), with no exception."""
    exe = host_beside(run)
    write_store(run.dir, 200)
    e = {"VPSHELL_LOG": str(run.composite_log), "VPSHELL_SECTION": run.section, "VPSHELL_SHOT_DIR": str(run.dir)}
    args = [str(exe), "--dll", str(run.dll), "--seconds", "12", "--log", str(run.host_log), "--pos", "0,0", *HOST]
    run.host = shellrun.launch(args, run.desktop, env=e)
    run.wait_log(r"\bui art: 1 store\(s\) loaded", timeout_s=15)
    run.wait_log(r"\badopted swap chain", timeout_s=15)
    time.sleep(1.0)
    run.set_ini(ui_art="0")
    off = run.wait_log(r"\bui art: off at run time", timeout_s=10)
    n = len(run.log_lines())
    run.set_ini(ui_art="1")
    run.wait_log(r"\bui art: on again", timeout_s=10, start=n)
    code = run.host.wait(40)
    assert code == 0, (code, shellrun.tail(run.host_log, 10), shellrun.tail(run.composite_log, 20))
    lines = run.log_lines()
    assert sum("ui art: off at run time" in ln for ln in lines) == 1, [ln for ln in lines if "ui art" in ln]
    assert sum("ui art: on again" in ln for ln in lines) == 1, [ln for ln in lines if "ui art" in ln]
    assert "every record released" in off, off
    assert [s["uiart"] for s in all_switches(lines)][-3:] == ["1", "0", "1"], all_switches(lines)
    assert not any("ui art: EXCEPTION" in ln for ln in lines)
