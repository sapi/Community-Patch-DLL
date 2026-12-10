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
import os
import re
import shutil
import struct
import time
from ctypes import wintypes

import pytest

import camblock
import desktops
import shellrun

MIN_UNIT_CHECKS = 300   # 2026-12-06: a lower bound
SECTIONS = ("layout", "state", "load screen", "clip-math", "scan", "objects", "draw", "contexts", "bias second vs", "art linear", "mouse", "unload")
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


_u32.IsIconic.argtypes = [wintypes.HWND]
WM_SYSCOMMAND, SC_MINIMIZE, SC_RESTORE = 0x0112, 0xF020, 0xF120


def _syscommand(pid, sc):
    """WM_SYSCOMMAND sc sent to the visible top-level windows of pid on the calling thread's desktop; their handles."""
    found = []

    def cb(hwnd, _):
        owner = wintypes.DWORD()
        _u32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and _u32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True

    _u32.EnumWindows(_WNDENUM(cb), 0)
    for hwnd in found:
        _u32.PostMessageW(hwnd, WM_SYSCOMMAND, sc, 0)
    return found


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


def desktops_post_f3(run):
    """F3 (the stand-in's resize to 1600 x 900) posted to the host's window on its desktop."""
    return desktops.on_desktop(run.desktop, _post_key, run.host.pid, VK_F3, timeout=10) == 1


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


def test_scale_changed_during_a_game(run):
    """plan-ui-scale-option.md 4.1: the ini's ui_scale changed while a game is on screen (the ini is re-read live). Another
    size -> our layout written again at once (before: nothing until the EXE wrote the client size); off -> the full size
    back at once and the clip factor off (before: the tick stopped and the layout stayed small); on again -> written."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", seconds=60)
    i, s = wait_layout(run, 1365, 768, timeout_s=30)
    run.set_ini(ui_scale="125")
    i, s = wait_layout(run, 1536, 864, after=i + 1)
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1536x864 written again \(the scale or the client changed\) \(client 1920x1080, scale 1\.250, camera OK\)")
    run.wait_log(r"ui clip scale: layout 1536x864, back buffer 1920x1080: factor 1\.2500 x 1\.2500")
    run.set_ini(ui_scale="0")
    i, s = wait_layout(run, 1920, 1080, after=i + 1)
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1920x1080 full size back \(the scale was turned off\)")
    run.wait_log(r"ui clip scale: layout 1920x1080, back buffer 1920x1080: factor 1\.0000 x 1\.0000 \(off\)")
    time.sleep(1.5)
    assert [x[:2] for x in layouts(run)[i:]] == [(1920, 1080)] * len(layouts(run)[i:]), layouts(run)[i:]   # stays full size
    run.set_ini(ui_scale="125")
    _, s = wait_layout(run, 1536, 864, after=i + 1)
    check_ortho(s)
    assert len(lines_matching(run, r"ui scale: layout 1536x864 written \(client")) == 1
    assert not lines_matching(run, r"ui scale: EXCEPTION")
    run.host.kill()


UISCALE_OFFSET = 960   # shell_shared.h VPSHELL_UISCALE_OFFSET (VPShellUiScale, plan-ui-scale-option.md 4.2)


def write_uiscale(sec, seq, pct, index, mask=0x6, changes=0, version=1, closes=0):
    """The proxy's part of VPShellUiScale as proxy_uiscale.cpp writes it: seqP odd, the fields, seqP even. version 2
    (Task 31) carries closes, the load screens the game closed (loadScreenCloses, offset 28); version 1 is an older proxy's."""
    sec.write(UISCALE_OFFSET, struct.pack("<I", seq | 1))
    sec.write(UISCALE_OFFSET + 4, struct.pack("<7I", version, os.getpid(), pct, index, mask, changes, closes))
    sec.write(UISCALE_OFFSET, struct.pack("<I", seq))


def test_scale_held_while_the_load_screen_is_up(run, tmp_path):
    """Task 31 (live run 3): the load screen lays itself out at the size it finds when it opens; the scale was written as
    soon as the map camera came up under it, and drew it at 2x (its Continue button off screen). With a version 2 block the
    layout stays at the full size on a new grid until the proxy's count of closed load screens moves (UIScaleWatch.lua on
    Events.LoadScreenClose), then is written. Both entry paths: the first load (the grid and the camera already there when
    the block comes) and a load from inside a game (the grid goes and comes back). Fails on 711d67486 (written at once)."""
    grid_off = tmp_path / "grid_off"
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-grid-off-on", str(grid_off), seconds=60)
    time.sleep(2.0)   # the compositor maps the section at most once a second
    sec = camblock.Section(run.section)
    try:
        # the first load: the grid valid and the camera OK, the load screen up (no close yet) -> held, the full size kept
        write_uiscale(sec, 2, 200, 3, version=2, closes=0)
        run.wait_log(r"ui scale: the proxy's size 200 % \(UIScale 3, offered mask 0x6, 0 changes from the game, 0 load screens closed\)")
        run.wait_log(r"ui scale: layout 1920x1080 held at the full size while the load screen of grid seq \d+ is up: the scale is "
                     r"written once the game closes it \(client 1920x1080, camera OK\)", timeout_s=20)
        time.sleep(2.0)
        assert layouts(run) and all(x[:2] == (1920, 1080) for x in layouts(run)), layouts(run)
        assert not lines_matching(run, r"ui scale: layout \d+x\d+ written")
        assert len(lines_matching(run, r"ui scale: layout 1920x1080 held")) == 1   # logged once
        # Continue: the proxy counts the close -> written
        n = len(layouts(run))
        write_uiscale(sec, 4, 200, 3, version=2, closes=1)
        i, s = wait_layout(run, 1365, 768, after=n)
        check_ortho(s)
        run.wait_log(r"ui scale: the game closed the load screen of grid seq \d+: the scale is written now")
        run.wait_log(r"ui scale: layout 1365x768 written \(client 1920x1080, scale 1\.406, capped so the layout stays 768 high, camera OK\)")
        # a load from inside the game: the grid goes (the full size back) and comes back under the load screen -> held
        grid_off.write_text("")
        i, s = wait_layout(run, 1920, 1080, after=i + 1)
        run.wait_log(r"ui scale: layout 1920x1080 full size back \(the map grid is gone: the game ended\)")
        time.sleep(0.5)
        grid_off.unlink()
        run.wait_log(r"fake EXE: map grid ready again", which="host")
        time.sleep(2.0)
        assert all(x[:2] == (1920, 1080) for x in layouts(run)[i:]), layouts(run)[i:]   # never drawn scaled
        assert len(lines_matching(run, r"ui scale: layout 1920x1080 held")) == 2
        assert len(lines_matching(run, r"ui scale: layout 1365x768 written \(")) == 1
        # the in-game size change is not held: the layout ours after the close, another size written at once
        write_uiscale(sec, 6, 200, 3, version=2, closes=2)
        i, s = wait_layout(run, 1365, 768, after=i + 1)
        check_ortho(s)
        assert len(lines_matching(run, r"ui scale: layout 1365x768 written \(")) == 2
        write_uiscale(sec, 8, 125, 1, changes=1, version=2, closes=2)
        i, s = wait_layout(run, 1536, 864, after=i + 1)
        run.wait_log(r"ui scale: layout 1536x864 written again \(the scale or the client changed\)")
        assert not lines_matching(run, r"ui scale: EXCEPTION")
    finally:
        sec.close()
    run.host.kill()


def test_load_screen_hold_survives_a_dll_reload_and_yields_to_a_size_change(run, tmp_path):
    """Task 31 fix round 1 (review): a missed close never leaves the scale off for a game, and a game DLL reload neither
    releases the hold early nor loses the next close. The block's counts going back to 0 (a new proxy) are no close; a size
    set in the game (changes moving on) releases the hold; a close that comes while no grid is valid (multiplayer and
    hotseat close the load screen by themselves) is kept for the next grid."""
    grid_off = tmp_path / "grid_off"
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-grid-off-on", str(grid_off), seconds=60)
    time.sleep(2.0)   # the compositor maps the section at most once a second
    sec = camblock.Section(run.section)

    def grid_away_and_back(between=None):
        n, start = len(layouts(run)), len(run.log_lines("composite"))
        grid_off.write_text("")
        run.wait_log(r"ui scale: layout 1920x1080 full size back \(the map grid is gone: the game ended\)", start=start)
        if between:
            between()
        time.sleep(0.5)
        grid_off.unlink()
        return n

    try:
        # a game already on when the composite reads its first version 2 block (1 close since the proxy started): written
        write_uiscale(sec, 2, 200, 3, version=2, closes=1)
        i, s = wait_layout(run, 1365, 768, timeout_s=30)
        assert not lines_matching(run, r"ui scale: layout 1920x1080 held")
        # exit to the main menu: the grid goes and the game DLL is reloaded: the new proxy publishes 0 closes again
        grid_away_and_back(lambda: (write_uiscale(sec, 4, 200, 3, version=2, closes=0),
                                    run.wait_log(r"ui scale: the proxy's counts started again \(0 load screens closed, 0 changes "
                                                 r"from the game; a game DLL reload\): no close")))
        # the next load: held (the reset released nothing), and stays so
        run.wait_log(r"ui scale: layout 1920x1080 held at the full size while the load screen of grid seq \d+ is up", timeout_s=20)
        n = len(layouts(run))
        time.sleep(2.0)
        assert all(x[:2] == (1920, 1080) for x in layouts(run)[n:]), layouts(run)[n:]
        # its close was missed; the player sets the size in the game's Options: written at once
        write_uiscale(sec, 6, 200, 3, changes=1, version=2, closes=0)
        i, s = wait_layout(run, 1365, 768, after=n)
        run.wait_log(r"ui scale: the size was set in the game \(the load screen is not up\) of grid seq \d+: the scale is written now")
        # a load whose close comes while no grid is valid: kept, the next grid not held
        held = len(lines_matching(run, r"ui scale: layout 1920x1080 held"))
        n = grid_away_and_back(lambda: write_uiscale(sec, 8, 200, 3, changes=1, version=2, closes=1))
        i, s = wait_layout(run, 1365, 768, after=n + 1)
        assert len(lines_matching(run, r"ui scale: layout 1920x1080 held")) == held
        assert not lines_matching(run, r"ui scale: EXCEPTION")
    finally:
        sec.close()
    run.host.kill()


def read_uiscale_composite(sec):
    """The compositor's part: clientW, clientH, appliedPct, compositePid, ticks."""
    return struct.unpack("<5I", sec.read(UISCALE_OFFSET + 32, 20))


def test_the_proxys_block_sets_the_size_and_the_ini_overrides_it(run):
    """plan-ui-scale-option.md 4.2: the size wanted comes from the proxy's VPShellUiScale block (here written by the test, as
    the proxy does); shell_composite.ini's ui_scale, when not 0, wins; a torn block is not taken; the compositor writes the
    client size and the applied scale back."""
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", seconds=60)
    time.sleep(2.0)   # the compositor maps the section at most once a second
    sec = camblock.Section(run.section)
    try:
        assert not lines_matching(run, r"ui scale: layout")   # nothing before the block
        write_uiscale(sec, 2, 200, 3)
        i, s = wait_layout(run, 1365, 768, timeout_s=30)
        check_ortho(s)
        run.wait_log(r"ui scale: the proxy's size 200 % \(UIScale 3, offered mask 0x6, 0 changes from the game, block version 1: no "
                     r"load screen count\)$")
        run.wait_log(r"ui scale: layout 1365x768 written \(client 1920x1080, scale 1\.406, capped")
        t_end = time.time() + 10
        while time.time() < t_end and read_uiscale_composite(sec)[2] != 140:
            time.sleep(0.1)
        cw, ch, applied, cpid, ticks = read_uiscale_composite(sec)
        assert (cw, ch, applied) == (1920, 1080, 140) and cpid == run.host.pid, read_uiscale_composite(sec)
        time.sleep(0.5)
        assert read_uiscale_composite(sec)[4] > ticks   # written at every Present
        # the game's control: another size
        write_uiscale(sec, 4, 125, 1, changes=1)
        i, s = wait_layout(run, 1536, 864, after=i + 1)
        run.wait_log(r"ui scale: layout 1536x864 written again \(the scale or the client changed\)")
        # the developer override wins, and gives the block back when it is 0 again
        run.set_ini(ui_scale="150")
        i, s = wait_layout(run, 1365, 768, after=i + 1)
        run.wait_log(r"ui scale: the size wanted is now 150 % \(ui_scale in shell_composite\.ini\)")
        run.set_ini(ui_scale="0")
        i, s = wait_layout(run, 1536, 864, after=i + 1)
        run.wait_log(r"ui scale: the size wanted is now 125 % \(the proxy's block\)")
        # off from the game: the full size back
        write_uiscale(sec, 6, 0, 0, changes=2)
        i, s = wait_layout(run, 1920, 1080, after=i + 1)
        run.wait_log(r"ui scale: layout 1920x1080 full size back \(the scale was turned off\)")
        t_end = time.time() + 10
        while time.time() < t_end and read_uiscale_composite(sec)[2] != 0:
            time.sleep(0.1)
        assert read_uiscale_composite(sec)[2] == 0
        # a block being written (seqP odd) is not taken
        sec.write(UISCALE_OFFSET, struct.pack("<I", 7))
        sec.write(UISCALE_OFFSET + 12, struct.pack("<I", 200))
        time.sleep(1.5)
        assert [x[:2] for x in layouts(run)[i:]] == [(1920, 1080)] * len(layouts(run)[i:]), layouts(run)[i:]
        assert not lines_matching(run, r"ui scale: EXCEPTION")
    finally:
        sec.close()
    run.host.kill()


def test_client_size_kept_while_minimised(run):
    """Task 32 (the final review): the compositor writes the client size into the block every 15th Present; a minimised
    window has a 0 x 0 client, which the proxy's Fits takes as unknown (every size fits). While minimised the last good
    size is kept; restored, it is written again."""
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", seconds=60)
    time.sleep(2.0)   # the compositor maps the section at most once a second
    sec = camblock.Section(run.section)
    try:
        write_uiscale(sec, 2, 0, 0)
        t_end = time.time() + 10
        while time.time() < t_end and read_uiscale_composite(sec)[:2] != (1920, 1080):
            time.sleep(0.1)
        assert read_uiscale_composite(sec)[:2] == (1920, 1080), read_uiscale_composite(sec)
        hwnds = desktops.on_desktop(run.desktop, _syscommand, run.host.pid, SC_MINIMIZE, timeout=10)
        assert len(hwnds) == 1, hwnds
        t_end = time.time() + 10
        while time.time() < t_end and not _u32.IsIconic(hwnds[0]):
            time.sleep(0.1)
        assert _u32.IsIconic(hwnds[0])
        ticks = read_uiscale_composite(sec)[4]
        seen = set()
        t_end = time.time() + 2.0
        while time.time() < t_end:
            seen.add(read_uiscale_composite(sec)[:2])
            time.sleep(0.02)
        assert read_uiscale_composite(sec)[4] > ticks + 30, "no Presents while minimised"
        assert seen == {(1920, 1080)}, seen
        desktops.on_desktop(run.desktop, _syscommand, run.host.pid, SC_RESTORE, timeout=10)
        t_end = time.time() + 10
        while time.time() < t_end and _u32.IsIconic(hwnds[0]):
            time.sleep(0.1)
        time.sleep(1.0)
        assert read_uiscale_composite(sec)[:2] == (1920, 1080), read_uiscale_composite(sec)
    finally:
        sec.close()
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


def test_mouse_the_exes_full_screen_repost_left_alone(run):
    """Task 27 (found live, full screen at 2x): the EXE re-posts the position it last read (layout pixels) about every
    0.4 s through its PostMessageA import, and a posted mouse message gets its lParam as pt; with the client at the screen
    origin that matched input Windows made, so the re-post was mapped again and the game's mouse halved at each one
    (live: 140,56 70,28 35,14 ... 0,0): the hover and its tooltip lost after a second. The fake EXE re-posts what it read
    through its own PostMessageA slot; the position must stay where the cursor probe put it."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", "--fake-peek-fs-repost", seconds=60)
    run.wait_log(r"ui mouse scale: the EXE's PostMessageA import hooked \(it held [0-9A-Fa-f]+\): its own mouse posts are left as they were",
                 timeout_s=30)
    run.wait_log(r"ui mouse scale: on \(layout 1365x768, client 1920x1080\)", timeout_s=30)
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    run.wait_log(r"mouse probe: fs-repost at 682,384", which="host", timeout_s=15)
    time.sleep(2.5)   # the cursor probe has stopped (1.5 s): about 12 re-posts of what was read
    moved = lines_matching(run, r"mouse probe: fs-repost at (?!682,384\b)", which="host")
    assert not moved, moved
    run.wait_log(r"ui mouse scale: message 0x0200 left as it was: posted by the EXE at 682,384", timeout_s=5)
    run.host.kill()


def test_mouse_mapping_off_when_the_scale_is_turned_off(run):
    """The scale turned off during a game (the game's control, or the ini): the full size back and the mouse mapping off
    with it. Before: the turn-off made the mapping unwanted on the same tick the full size came back, so its tick never ran
    again and the mapping stayed on with the old factor - clicks at 1x landed at half the position (found live)."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", seconds=60)
    run.wait_log(r"ui mouse scale: on \(layout 1365x768, client 1920x1080\)", timeout_s=30)
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    start = len(run.log_lines("host"))
    run.set_ini(ui_scale="0")
    run.wait_log(r"ui scale: layout 1920x1080 full size back \(the scale was turned off\)", timeout_s=15)
    run.wait_log(r"ui mouse scale: off \(layout 1920x1080, client 1920x1080\)", timeout_s=15)
    run.wait_log(r"mouse probe: cursor at 960,540", which="host", timeout_s=15, start=start)
    run.set_ini(ui_scale="200")   # and on again: mapped again
    start = len(run.log_lines("host"))
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15, start=start)
    assert len(lines_matching(run, r"ui mouse scale: on \(layout 1365x768")) == 2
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


def test_size_set_after_an_exit_with_the_scale_off_is_written(run, tmp_path, built, host_closer):
    """Task 32 (the final review): game 1 at 2x (the mouse hook and the loader notification installed), turned off in it;
    the exit to the main menu (the game DLL unloaded, the grid gone and back) with the scale off; then 2x picked in game 2:
    written. Before, the unload tracking ran only while the scale was on, so game 2 first saw the unload and waited all
    game for the grid to go."""
    game = tmp_path / "CvGameCore_Expansion2.dll"
    shutil.copy2(built / "ui_peek_peer.dll", game)
    unload, grid_off = tmp_path / "unload", tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", "--fake-peek-peer", str(game), "--fake-peek-unload-on", str(unload),
                   "--fake-grid-off-on", str(grid_off), seconds=120)
    run.wait_log(r"ui mouse scale: the EXE's PeekMessageW import hooked \(it held [0-9A-Fa-f]+, in CvGameCore_Expansion2\.dll\)", timeout_s=30)
    i, _ = wait_layout(run, 1365, 768, timeout_s=30)
    # turned off in game 1
    run.set_ini(ui_scale="0")
    i, _ = wait_layout(run, 1920, 1080, after=i + 1)
    run.wait_log(r"ui scale: layout 1920x1080 full size back \(the scale was turned off\)")
    # the exit with the scale off: the game DLL unloaded, the grid gone, a new game's grid
    unload.write_text("")
    run.wait_log(r"CvGameCore_Expansion2\.dll unloaded at .* \(FreeLibrary 1; still loaded: 0\)", which="host", timeout_s=15)
    time.sleep(0.5)
    grid_off.write_text("")
    run.wait_log(r"fake EXE: map grid not ready", which="host")
    time.sleep(0.5)
    grid_off.unlink()
    run.wait_log(r"fake EXE: map grid ready again", which="host")
    time.sleep(0.5)
    # 2x picked in game 2: written
    run.set_ini(ui_scale="200")
    wait_layout(run, 1365, 768, after=i + 1)
    assert len(lines_matching(run, r"ui scale: layout 1365x768 written \(client")) == 2
    assert not lines_matching(run, r"ui scale: EXCEPTION")
    time.sleep(1.0)
    assert host_closer(run.host.pid) >= 1
    finish(run)


PROBE = re.compile(r"fake EXE: clip probe \((immediate|deferred)\): clip draw saw (\S+) (\S+) (\S+) (\S+), other draw saw (\S+) (\S+) (\S+) (\S+), "
                   r"buffer after the draws (.*)$")
PROBE_RECT = {"immediate": (100.0, 500.0, 50.0, 300.0), "deferred": (120.0, 520.0, 60.0, 320.0)}


def probes(run, start=0):
    """Every logged clip probe from host log line `start` on: (context, clip draw's rect, other draw's rect, buffer note)."""
    out = []
    for ln in run.log_lines("host")[start:]:
        m = PROBE.search(ln)
        if m:
            g = m.groups()
            out.append((g[0], tuple(float(x) for x in g[1:5]), tuple(float(x) for x in g[5:9]), g[9]))
    return out


def wait_probe(run, ctx, want, start=0, timeout_s=20.0):
    """The first probe of ctx from line `start` whose clip draw saw `want` (within 1e-3), else TimeoutError."""
    t_end = time.time() + timeout_s
    while time.time() < t_end:
        for p in probes(run, start):
            if p[0] == ctx and all(abs(a - b) < 1e-3 for a, b in zip(p[1], want)):
                return p
        time.sleep(0.1)
    raise TimeoutError("no %s probe saw %s; probes: %s; composite: %s" % (ctx, want, probes(run)[-6:], shellrun.tail(run.composite_log, 12)))


def test_clip_draws_scaled_through_the_composites_own_hooks(run, tmp_path):
    """The composite's clip path end to end on the stand-in (Codex's review, 2026-12-06): the scan finds a program in the
    fake image (a synthetic container of kUiClip[9]'s size and FNV-1a, its create site and handle), the object read from
    the build's uf_ps_obj table once it is there (not at the first try), the draw hooks scale register 6 for that program's
    draws on the immediate and on a deferred context (the probe shader writes what it read), another program on the same
    buffer reads the host's bytes, the buffer holds the host's bytes after the draws, and the end of a game ends it."""
    obj_on, grid_off = tmp_path / "obj", tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-ui-clip", "--fake-ui-clip-obj-on", str(obj_on),
                   "--fake-grid-off-on", str(grid_off), seconds=90)
    run.wait_log(r"ui clip scale: 1 of 33 clip programs found in the EXE, 1 with a create site", timeout_s=30)
    run.wait_log(r"ui clip scale: off: no clip program has an object yet \(1 create sites\)", timeout_s=30)
    i, _ = wait_layout(run, 1365, 768, timeout_s=30)
    # no object yet: every draw reads the host's rectangle
    for ctx, rect in PROBE_RECT.items():
        p = wait_probe(run, ctx, rect)
        assert p[2] == rect and p[3] == "the host's bytes", p
    start = len(run.log_lines("host"))
    obj_on.write_text("")
    run.wait_log(r"fake EXE: the clip program's object \(PSClipProbe [0-9A-Fa-f]+\) published", which="host", timeout_s=15)
    run.wait_log(r"ui clip scale: 1 clip shader objects found", timeout_s=15)
    fx, fy = 1920.0 / 1365.0, 1080.0 / 768.0   # the back buffer's viewport over the layout
    for ctx, (l, r, t, b) in PROBE_RECT.items():
        p = wait_probe(run, ctx, (l * fx, r * fx, t * fy, b * fy), start=start)
        assert p[2] == PROBE_RECT[ctx], p                 # another program on the same buffer: the host's rectangle
        assert p[3] == "the host's bytes", p              # restored after the clip draw
    assert not [x for x in probes(run) if x[3] != "the host's bytes"], probes(run)
    # the game ends: the full size back, the clip draws as the host wrote them again
    start = len(run.log_lines("host"))
    grid_off.write_text("")
    wait_layout(run, 1920, 1080, after=i + 1)
    for ctx, rect in PROBE_RECT.items():
        wait_probe(run, ctx, rect, start=start)
    run.host.kill()


MIP = re.compile(r"fake EXE: mip probe \((immediate|deferred)\): level (\d+)(.*)$")


def mips(run, start=0):
    """Every logged mip probe from host log line `start` on: (context, level, note)."""
    out = []
    for ln in run.log_lines("host")[start:]:
        m = MIP.search(ln)
        if m:
            out.append((m.group(1), int(m.group(2)), m.group(3)))
    return out


def wait_mip(run, ctx, level, start=0, timeout_s=20.0):
    t_end = time.time() + timeout_s
    while time.time() < t_end:
        for p in mips(run, start):
            if p[0] == ctx and p[1] == level:
                return p
        time.sleep(0.1)
    raise TimeoutError("no %s mip probe at level %d; probes: %s; composite: %s" % (ctx, level, mips(run)[-6:], shellrun.tail(run.composite_log, 12)))


def test_mip_bias_on_the_ui_draws_while_a_scale_is_in_force(run, tmp_path):
    """plan-ui-scale-option.md 7 (the owner, 2026-12-06): while a scale is in force, the UI's draws sample through copies
    of their samplers with ui_mip_bias (-0.49 shipped), so 2x and 4x art gives its finer level at scales between. On the
    stand-in: the host's PSMipProbe (another UI program on the clip program's vertex shader) samples a texture whose
    level n holds n at a level of detail of 0.6 through a point-mip sampler: level 1 as drawn, level 0 biased. The vertex
    shader is learned from the clip program's draws; the host's own sampler is back after each draw; the game's end
    turns it off (the copy released) and level 1 comes back, on the immediate and a deferred context."""
    obj_on, grid_off = tmp_path / "obj", tmp_path / "grid_off"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-ui-clip", "--fake-ui-clip-obj-on", str(obj_on),
                   "--fake-grid-off-on", str(grid_off), seconds=90)
    i, _ = wait_layout(run, 1365, 768, timeout_s=30)
    run.wait_log(r"ui mip bias: -0\.49 on the UI's samplers \(scale 140 %\)", timeout_s=15)
    # the clip program's object not published yet: no UI vertex shader known, so drawn as the host drew it
    for ctx in ("immediate", "deferred"):
        wait_mip(run, ctx, 1)
    time.sleep(1.0)
    assert not lines_matching(run, r"ui mip bias: UI vertex shader"), "learned before any clip program was known"
    assert {p[1] for p in mips(run)} == {1}, mips(run)
    start = len(run.log_lines("host"))
    obj_on.write_text("")
    run.wait_log(r"ui mip bias: UI vertex shader [0-9A-Fa-f]+ learned from clip program PS 1f213e91 \(1 known\)", timeout_s=15)
    run.wait_log(r"ui mip bias: sampler copy 1 made \(filter 0x14, mip LOD bias 0\.00 -> -0\.49\)", timeout_s=15)
    for ctx in ("immediate", "deferred"):
        wait_mip(run, ctx, 0, start=start)
    run.wait_log(r"ui mip bias: \d+ UI draws with biased samplers \(last 30 s\); 1 UI vertex shaders, 1 sampler copies", timeout_s=40)
    # the game ends: off, the copy released, as drawn again
    start = len(run.log_lines("host"))
    grid_off.write_text("")
    wait_layout(run, 1920, 1080, after=i + 1)
    run.wait_log(r"ui mip bias: off \(no scale in force; 1 sampler copies released\)", timeout_s=15)
    for ctx in ("immediate", "deferred"):
        wait_mip(run, ctx, 1, start=start)
    assert not [p for p in mips(run) if p[2]], mips(run)   # the host's sampler put back after every draw
    assert len(lines_matching(run, r"ui mip bias: sampler copy \d+ made")) == 1
    run.host.kill()


def test_mip_bias_zero_leaves_the_ui_draws_alone(run, tmp_path):
    """ui_mip_bias=0 with a scale in force: no copy, no bias, the UI drawn as the host drew it."""
    run.set_ini(ui_scale="200", ui_mip_bias="0")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-ui-clip", seconds=60)
    wait_layout(run, 1365, 768, timeout_s=30)
    run.wait_log(r"ui clip scale: 1 clip shader objects found", timeout_s=15)
    for ctx in ("immediate", "deferred"):
        wait_mip(run, ctx, 1)
    time.sleep(1.5)
    assert {p[1] for p in mips(run)} == {1}, mips(run)
    assert not lines_matching(run, r"ui mip bias"), lines_matching(run, r"ui mip bias")
    run.host.kill()


def test_a_layout_write_fault_turns_the_scale_off(run):
    """A UIManager the composite can read but not write (its page read-only): one exception line, the scale off for the
    rest of the run, nothing half written (the layout first: g_Viewport untouched), and the host goes on to its end."""
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-ui-readonly", seconds=8)
    finish(run)
    assert lines_matching(run, r"fake EXE: the UIManager's page is read-only", which="host")
    assert lines_matching(run, r"camera: status .* -> OK")
    exc = lines_matching(run, r"ui scale: EXCEPTION 0x[0-9A-F]{8} writing the layout - scale off")
    assert len(exc) == 1 and "0xC0000005" in exc[0], exc
    assert not lines_matching(run, r"ui scale: layout")
    assert layouts(run) and all(s[0:2] == (1920, 1080) and s[3:5] == (1920, 1080) for s in layouts(run)), layouts(run)
    assert len(lines_matching(run, r"^.*1s: frames \d+", which="host")) >= 6   # Presents went on after it


def test_strategic_view_keeps_the_scale_and_the_mouse(run, tmp_path):
    """The camera NOT_MAP (the Strategic View) with the grid still there: the layout stays scaled and the mouse mapped, and
    the EXE's own write (a resize) is scaled again while the camera says NOT_MAP."""
    strategic = tmp_path / "strategic"
    run.set_ini(ui_scale="200")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-peek", "--fake-strategic-on", str(strategic), seconds=60)
    i, _ = wait_layout(run, 1365, 768, timeout_s=30)
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    strategic.write_text("")
    run.wait_log(r"fake EXE: strategic view ON", which="host", timeout_s=15)
    run.wait_log(r"camera: status \S+ -> NOT_MAP", timeout_s=15)
    time.sleep(1.5)
    assert layouts(run)[-1][:2] == (1365, 768), layouts(run)[-3:]
    assert not lines_matching(run, r"ui mouse scale: off|full size back")
    assert desktops_post_f3(run)
    j, _ = wait_layout(run, 1600, 900, after=i + 1)
    _, s = wait_layout(run, 1365, 768, after=j + 1)
    check_ortho(s)
    run.wait_log(r"ui scale: layout 1365x768 written again \(the EXE wrote the client size\) \(client 1600x900, scale 1\.172.*camera NOT_MAP\)")
    assert not lines_matching(run, r"ui mouse scale: off")
    run.host.kill()


def test_mouse_scale_alone_maps_to_the_layout_it_finds(run):
    """ui_mouse_scale=1 without ui_scale: the layout another writer left (1365 x 768 in a 1920 x 1080 client) maps the
    probe; the composite writes no layout and resolves no clip program."""
    run.set_ini(ui_mouse_scale="1")
    run.start_server("--rate", "60", seconds=150)
    run.start_host(*HOST, "--fake-exe", "--fake-ui", "--fake-ui-layout", "1365x768", "--fake-peek", seconds=8)
    run.wait_log(r"ui mouse scale: on \(layout 1365x768, client 1920x1080\)", timeout_s=30)
    run.wait_log(r"mouse probe: cursor at 682,384", which="host", timeout_s=15)
    run.wait_log(r"mouse probe: repost at 480,270", which="host", timeout_s=15)
    finish(run)
    # no layout write and no clip program looked for (the shared tick only logs the factor it would use)
    assert not lines_matching(run, r"ui scale:|clip programs found|clip shader objects|ui clip scale: off")
    assert layouts(run) and all(s[:2] == (1365, 768) for s in layouts(run)), layouts(run)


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
    assert not lines_matching(run, r"ui ((clip |mouse )?scale|mip bias|art linear)"), lines_matching(run, r"ui ((clip |mouse )?scale|mip bias|art linear)")
    assert all(s[:2] == (1920, 1080) for s in layouts(run)), layouts(run)
    assert lines_matching(run, r"mouse probe: cursor at 960,540", which="host")
    ini = (shellrun.SHELL / "composite" / "shell_composite.ini").read_text(encoding="utf-8")
    for line in ("ui_clip_scale=0", "ui_mouse_scale=0", "ui_scale=0", "ui_mip_bias=-0.49", "ui_art_linear=0"):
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
    # (D_Map's body spans lines since the UI art switch shares the hook)
    assert re.search(r"D_Map\(.*?UiClipMap\(c, r, s, t, m\)", src, re.S) and re.search(r"D_Unmap\(.*UiClipUnmap\(c, r, s\)", src)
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
