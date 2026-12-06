"""UI scaling for large resolutions (ini keys ui_scale, ui_clip_scale, ui_mouse_scale of [composite], experimental;
research/05-graphics-composition/idea-ui-scaling.md): shell/composite/ui_scale.cpp and its wiring in shell_composite.cpp.

- ui_scale_test.exe (shell/tests/ui_scale_test.cpp, built by shell\\build.cmd; started on the hidden desktop: it makes one
  window, never shown): the layout and its 768-high cap, the UI projection and the data write; the scale's state over
  game sequences (the first write on the map camera, kept through the Strategic View, written again after the EXE's own
  write, the full size back when the map grid goes, a game DLL unload and the wait for a new load, the front end never
  scaled); the clip factor and each draw's viewport transform; the clip programs' scan on a synthetic image (the handle
  after the create call, and its negatives, among them the `push 0` site of a program whose blob is absent); the
  programs' objects; the per-draw constant buffer on a WARP device; the mouse mapping through a scripted PeekMessageW, the
  import slot, and the hook surviving the unload of the module it chained to (ui_peek_peer.dll).
- the composite on the stand-in (test_host --fake-exe with --fake-ui / --fake-peek): the layout, projection and g_Viewport
  written at 2x (capped at 768 high), written again after a window resize, the full size back when the map grid goes and
  scaled again when it comes back; the mouse probes mapped to layout pixels through the fake image's own PeekMessageW
  import while a re-posted probe is left alone; the game DLL stand-in in that slot unloaded (Exit to Main Menu): the hook
  goes to user32, the host runs on, the scale ends and waits for a new load; the refusals ("off: ...") on the real host
  image and on a fake image without clip programs or import; the shipped defaults leave all of it off.
- the wiring: the module in the build, the keys read and logged, the hooks and the Present tick calling it.
Skipped counts as failed (conftest.py).
"""
import ctypes
import re
import shutil
import time
from ctypes import wintypes

import pytest

import desktops
import shellrun

MIN_UNIT_CHECKS = 300   # 2026-12-06: a lower bound
SECTIONS = ("layout", "state", "clip-math", "scan", "objects", "draw", "mouse", "unload")
# The camera (and with it the scale) is read only while a server's section exists, as in the game: each run starts one.
HOST = ("--vsync", "0", "--occluded-sleep", "0", "--borderless", "--size", "1920x1080")

_u32 = ctypes.WinDLL("user32", use_last_error=True)
_WNDENUM = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
_u32.EnumWindows.argtypes = [_WNDENUM, wintypes.LPARAM]
_u32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
_u32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
_u32.IsWindowVisible.argtypes = [wintypes.HWND]
WM_KEYDOWN, VK_F3 = 0x0100, 0x72


def _post_key(pid, vk):
    """WM_KEYDOWN vk to the visible top-level windows of pid on the calling thread's desktop; the number posted."""
    posted = []

    def cb(hwnd, _):
        owner = wintypes.DWORD()
        _u32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and _u32.IsWindowVisible(hwnd) and _u32.PostMessageW(hwnd, WM_KEYDOWN, vk, 0):
            posted.append(hwnd)
        return True

    _u32.EnumWindows(_WNDENUM(cb), 0)
    return len(posted)


# ---- the unit program ---------------------------------------------------------------------------------------------------
def run_unit(built, tmp_path, hidden_desktop, *args):
    exe = built / "ui_scale_test.exe"
    if not exe.exists():
        pytest.fail("ui_scale_test.exe missing in %s: rebuild with shell\\build.cmd" % built)
    out = tmp_path / "unit.txt"
    p = shellrun.launch([str(exe), *args], hidden_desktop, console=True, out_path=out)
    try:
        code = p.wait(120)
    finally:
        p.kill()
        p.close()
    return code, out.read_text(encoding="utf-8", errors="replace") if out.exists() else ""


def test_ui_scale_unit(built, tmp_path, hidden_desktop):
    code, text = run_unit(built, tmp_path, hidden_desktop, str(tmp_path / "scratch"))
    assert code == 0, text
    m = re.search(r"ui_scale_test: OK (\d+) checks", text)
    assert m and int(m.group(1)) >= MIN_UNIT_CHECKS, text
    for part in SECTIONS:
        assert "ui_scale_test: %s: done" % part in text, (part, text)


def test_ui_scale_unit_fails_on_a_failed_check(built, tmp_path, hidden_desktop):
    """The runner's own negative: one check that must fail makes the program exit 1 with no OK line."""
    code, text = run_unit(built, tmp_path, hidden_desktop, str(tmp_path / "scratch"), "--expect-fail")
    assert code == 1 and "FAIL line" in text and "OK " not in text, text


def test_ui_scale_unit_usage(built, tmp_path, hidden_desktop):
    code, text = run_unit(built, tmp_path, hidden_desktop)
    assert code == 2 and "usage" in text and "OK" not in text, text


# ---- the composite on the stand-in --------------------------------------------------------------------------------------
UI_LAYOUT = re.compile(r"fake EXE: UIManager layout (\d+)x(\d+) ortho (\S+) (\S+) (\S+) (\S+) (\S+) (\S+) (\S+) g_Viewport (\d+)x(\d+)")


def layouts(run):
    """Every logged state of the fake UIManager: (w, h, ortho[7], viewport w, h)."""
    out = []
    for ln in run.log_lines("host"):
        m = UI_LAYOUT.search(ln)
        if m:
            g = m.groups()
            out.append((int(g[0]), int(g[1]), tuple(float(x) for x in g[2:9]), int(g[9]), int(g[10])))
    return out


def wait_layout(run, w, h, timeout_s=20.0, after=0):
    t_end = time.time() + timeout_s
    while time.time() < t_end:
        for i, s in enumerate(layouts(run)):
            if i >= after and s[0] == w and s[1] == h:
                return i, s
        time.sleep(0.1)
    raise TimeoutError("UIManager never %dx%d; host log tail: %s; composite: %s" % (
        w, h, shellrun.tail(run.host_log, 8), shellrun.tail(run.composite_log, 12)))


def check_ortho(state):
    w, h, o, vw, vh = state
    n0, n5, n10, n12, n13, n14, n15 = o
    assert abs(n0 - 2.0 / w) < 1e-7 and abs(n5 + 2.0 / h) < 1e-7, state
    assert n10 == -1.0 and n12 == -1.0 and n13 == 1.0 and n14 == 0.0 and n15 == 1.0, state   # m22, m32 kept
    assert (vw, vh) == (w, h), state


def finish(run, seconds=40):
    code = run.host.wait(seconds)
    assert code == 0, (code, shellrun.tail(run.host_log, 10), shellrun.tail(run.composite_log, 10))


def lines_matching(run, pattern, which="composite"):
    rx = re.compile(pattern)
    return [ln for ln in run.log_lines(which) if rx.search(ln)]


def test_scale_written_rewritten_after_resize_and_ended_with_the_grid(run, tmp_path, hidden_desktop):
    grid_off = tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-grid-off-on", str(grid_off), seconds=60)
    # 1920 x 1080 at 200 %: capped to 1080 / 768 = 1.40625 -> 1365 x 768
    i, s = wait_layout(run, 1365, 768, timeout_s=30)
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1365x768 written \(client 1920x1080, scale 1\.406, capped so the layout stays 768 high, camera OK\)")
    # a window resize: the EXE's video mode writes the client size; the composite writes the scale again
    assert desktops.on_desktop(hidden_desktop, _post_key, run.host.pid, VK_F3, timeout=10) == 1
    j, s = wait_layout(run, 1600, 900, after=i + 1)
    j, s = wait_layout(run, 1365, 768, after=j + 1)   # 900 / 768 = 1.171875: 1365.33 -> 1365
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1365x768 written again \(the EXE wrote the client size\) \(client 1600x900, scale 1\.172")
    # the game ends: the map grid goes -> the full size back
    grid_off.write_text("")
    k, s = wait_layout(run, 1600, 900, after=j + 1)
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1600x900 full size back \(the map grid is gone: the game ended\)")
    time.sleep(1.5)
    assert layouts(run)[-1][:2] == (1600, 900), layouts(run)[-3:]   # the front end stays at the full size
    # the next game's map: scaled again
    grid_off.unlink()
    _, s = wait_layout(run, 1365, 768, after=k + 1)
    check_ortho(s)
    assert len(lines_matching(run, r"ui scale: layout 1365x768 written \(")) == 2
    # the clip part found nothing to scale in a fake image (no EXE shader there), and the fake image has no import
    assert lines_matching(run, r"ui clip scale: off: no clip program's create site found \(0 blobs\)")
    assert lines_matching(run, r"ui mouse scale: off: the EXE's PeekMessageW import was not found")
    assert lines_matching(run, r"ui clip scale: layout 1365x768, back buffer 1920x1080: factor 1\.4066 x 1\.406[23]")
    run.host.kill()


def test_mouse_probes_mapped_and_the_repost_left_alone(run, tmp_path):
    grid_off = tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", "--fake-grid-off-on", str(grid_off), seconds=60)
    run.wait_log(r"ui mouse scale: the EXE's PeekMessageW import hooked \(it held [0-9A-Fa-f]+, in test_host\.exe\)", timeout_s=30)
    run.wait_log(r"ui mouse scale: on \(layout 1365x768, client 1920x1080\)", timeout_s=30)
    # the probe Windows "made" at the client centre (960, 540) arrives in layout pixels; the re-post as posted
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    n = len(run.log_lines("host"))
    time.sleep(1.0)
    after = run.log_lines("host")[n:]
    assert not [ln for ln in after if "mouse probe: cursor at" in ln], after   # steady: no flicker between two positions
    assert not lines_matching(run, r"mouse probe: repost at (?!480,270)", which="host")
    assert lines_matching(run, r"mouse probe: repost at 480,270", which="host")
    assert lines_matching(run, r"ui mouse scale: message 0x0200 left as it was: position 480,270, cursor 517,311 \(client\)")
    # the game ends: the full size back and the mapping off; the probe at its own position again
    start = len(run.log_lines("host"))
    grid_off.write_text("")
    run.wait_log(r"ui mouse scale: off \(layout 1920x1080, client 1920x1080\)", timeout_s=15)
    run.wait_log(r"mouse probe: cursor at 960,540", which="host", timeout_s=15, start=start)
    run.host.kill()


def test_mouse_hook_survives_the_game_dll_unload(run, tmp_path, built, host_closer):
    """The crash at Exit to Main Menu (2026-12-05): the hook called the unloaded game DLL's thunk. Here the slot holds a
    module named CvGameCore_Expansion2.dll; it is unloaded while the loop calls through the slot."""
    game = tmp_path / "CvGameCore_Expansion2.dll"
    shutil.copy2(built / "ui_peek_peer.dll", game)
    unload, grid_off = tmp_path / "unload", tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", "--fake-peek-peer", str(game), "--fake-peek-unload-on", str(unload),
                   "--fake-grid-off-on", str(grid_off), seconds=120)
    run.wait_log(r"ui mouse scale: the EXE's PeekMessageW import hooked \(it held [0-9A-Fa-f]+, in CvGameCore_Expansion2\.dll\)", timeout_s=30)
    i, _ = wait_layout(run, 1365, 768, timeout_s=30)
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    unload.write_text("")
    run.wait_log(r"CvGameCore_Expansion2\.dll unloaded at .* \(FreeLibrary 1; still loaded: 0\)", which="host", timeout_s=15)
    run.wait_log(r"ui mouse scale: the module the hook called was unloaded: it calls user32's PeekMessageW now", timeout_s=15)
    j, _ = wait_layout(run, 1920, 1080, after=i + 1)
    run.wait_log(r"ui scale: layout 1920x1080 full size back \(the game DLL was unloaded\)")
    # the map grid is still there (stale) and the camera OK: no scale until a new load
    time.sleep(1.5)
    assert layouts(run)[-1][:2] == (1920, 1080), layouts(run)[-3:]
    grid_off.write_text("")
    run.wait_log(r"fake EXE: map grid not ready", which="host")
    time.sleep(0.5)
    grid_off.unlink()
    wait_layout(run, 1365, 768, after=j + 1)
    # the host ran on through the slot (user32 now) to its normal end (its Esc path: WM_CLOSE, exit 0)
    time.sleep(1.0)
    assert host_closer(run.host.pid) >= 1
    finish(run)


def test_a_client_768_high_or_less_is_not_scaled(run):
    """The game's screens need 768 layout pixels of height: a client of 1280 x 720 keeps its size (no write, no line)."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host("--vsync", "0", "--occluded-sleep", "0", "--borderless", "--size", "1280x720", "--fake-exe", "--fake-ui", seconds=6)
    finish(run)
    assert lines_matching(run, r"camera: status .* -> OK")
    assert not lines_matching(run, r"ui scale:")
    assert layouts(run) and all(s[:2] == (1280, 720) for s in layouts(run)), layouts(run)


def test_off_paths_on_the_real_host_image(run):
    """No fake EXE: the camera is refused (not the game's image), so the scale is off and says why; the clip programs are
    not resolved; the mouse hook goes into this host's own PeekMessageW import (it chains to user32) and stays off without
    a layout; the host's loop runs through it to its normal end."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, seconds=6)
    finish(run)
    assert lines_matching(run, r"ui scale: off: the camera read is REFUSED, so a game on screen cannot be told")
    assert lines_matching(run, r"ui clip scale: off: ")
    assert lines_matching(run, r"(?i)ui mouse scale: the EXE's PeekMessageW import hooked \(it held [0-9A-F]+, in user32\.dll\)")
    assert lines_matching(run, r"ui mouse scale: off \(layout 0x0, client 1920x1080\)")
    assert not lines_matching(run, r"ui scale: layout")


def test_clip_alone_on_a_fake_image(run):
    run.set_ini(ui_clip_scale="1")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", seconds=6)
    finish(run)
    assert lines_matching(run, r"ui clip scale: 0 of 33 clip programs found in the EXE, 0 with a create site")
    assert lines_matching(run, r"ui clip scale: off: no clip program's create site found \(0 blobs\)")
    assert not lines_matching(run, r"ui mouse scale|ui scale:")   # neither key set: no hook, no layout write
    assert all(s[:2] == (1920, 1080) for s in layouts(run)), layouts(run)


def test_shipped_defaults_leave_ui_scaling_off(run):
    run.set_ini(ui_scale="0", ui_clip_scale="0", ui_mouse_scale="0")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", seconds=6)
    finish(run)
    assert not lines_matching(run, r"ui (clip |mouse )?scale"), lines_matching(run, r"ui (clip |mouse )?scale")
    assert all(s[:2] == (1920, 1080) for s in layouts(run)), layouts(run)
    assert lines_matching(run, r"mouse probe: cursor at 960,540", which="host")
    ini = (shellrun.SHELL / "composite" / "shell_composite.ini").read_text(encoding="utf-8")
    for line in ("ui_clip_scale=0", "ui_mouse_scale=0", "ui_scale=0"):
        assert re.search(r"^%s$" % line, ini, re.M), line


@pytest.mark.parametrize("value,used", [("150", "150"), ("401", "400"), ("-5", "0"), ("abc", "0")])
def test_ui_scale_value_clamped(run, value, used):
    run.set_ini(ui_scale=value)
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, seconds=4)
    run.wait_log(r"\bconfig: values used \d+/\d+ .*\bui_scale=", timeout_s=15)
    finish(run)
    vals = " ".join(lines_matching(run, r"config: values used"))
    assert re.search(r"\bui_scale=%s\b" % used, vals), vals


# ---- the wiring ---------------------------------------------------------------------------------------------------------
def test_composite_wires_ui_scale():
    src = (shellrun.SHELL / "composite" / "shell_composite.cpp").read_text(encoding="utf-8")
    assert '#include "ui_scale.h"' in src
    # the moved logic lives in ui_scale.cpp only
    for gone in ("static const UiClipShader kUiClip[]", "static int UiClipScan(", "static BOOL WINAPI UiMousePeek(",
                 "static void UiScaleWrite(", "struct UiClipSave {"):
        assert gone not in src, gone
    # the keys read, clamped and logged
    assert 'get(L"ui_clip_scale", v, MAX_PATH)' in src and 'get(L"ui_mouse_scale", v, MAX_PATH)' in src
    assert 'get(L"ui_scale", v, MAX_PATH)' in src and "std::max(0, std::min(400, _wtoi(v)))" in src
    for key in ("ui_clip_scale", "ui_mouse_scale", "ui_scale"):
        assert 'add("%s", "%%d", ' % key in src, key
    # every draw hook brackets the draw with UiClipPre / UiClipPost, Map and Unmap feed the shadows
    for d in ("D_DrawII", "D_DrawI", "D_Draw", "D_DrawInst"):
        m = re.search(r"static void STDMETHODCALLTYPE %s\(.*" % d, src)
        assert m and "g_uiClipOn && UiClipPre(c, &cs)" in m.group(0) and "if (uc) UiClipPost(c, &cs);" in m.group(0), d
    assert re.search(r"D_Map\(.*UiClipMap\(c, r, s, t, m\)", src) and re.search(r"D_Unmap\(.*UiClipUnmap\(c, r, s\)", src)
    # the guards around the module's calls, and the Present tick (Present and Present1) on the target chain
    for w in ("__try { return UiClip_Pre(c, s); }", "__try { UiClip_Post(c, s); }", "__try { UiClip_Map(c, r, sub, t, m); }",
              "__try { UiClip_Unmap(c, r, sub); }"):
        assert w in src, w
    assert len(re.findall(r"\(UiClipWanted\(\) \|\| UiMouseWanted\(\)\) && .*== g_target\) UiClipTick\(\);", src)) == 2
    assert "UiScaleEnv e = { Log, UiOwnFlag };" in src and "return &t_inComposite;" in src
    build = (shellrun.SHELL / "build.cmd").read_text(encoding="utf-8")
    assert '"%ROOT%composite\\ui_scale.cpp" "%ROOT%composite\\vtable_index.c"' in build
    assert "ui_scale_test.exe" in build and "ui_peek_peer.dll" in build
    lua = shellrun.REPO.parent / "(1) Community Patch" / "Core Files" / "New Lua" / "UIScaleWatch.lua"
    assert lua.exists(), lua   # the re-layout half (the composite has no Lua): test_ui_scale_watch.py


def test_no_build_va_in_ui_scale():
    """D202: no address of the EXE in the module (its objects come from the build table in the composite)."""
    for rel in ("shell/composite/ui_scale.cpp", "shell/composite/ui_scale.h"):
        text = (shellrun.REPO / rel).read_text(encoding="utf-8")
        bad = [m.group(0) for m in re.finditer(r"0x([0-9A-Fa-f]{6,8})\b", text) if 0x400000 <= int(m.group(1), 16) < 0x6900000]
        assert not bad, (rel, bad)
