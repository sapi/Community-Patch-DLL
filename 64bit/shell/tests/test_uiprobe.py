"""Ticket 5224: the composite's interface probe (TEST ONLY, trigger file shell_composite.uiprobe).

The probe logs, for each of the next N Presents, the mean colour, luma spread and a hash of a few back-buffer rectangles
(the frame as presented, after composition, with the host's interface), with the frame index and the QPC at the Present,
so a capture taken from outside (PrintWindow) can be paired with the presents around it. Checked on test_host.exe:
- one line per frame, frame indexes consecutive, QPC rising, the top bar's colour (46, 51, 71) with no spread, the hash
  the same on every frame, then "done" with the count;
- a negative x (from the right edge) and a rectangle wider than the frame are clipped, one outside the frame dropped;
- without the trigger file the log has no uiprobe line (the product path is unchanged).
Own code (GPL-3.0-or-later).
"""
import re

import shellrun

UP = re.compile(r"uiprobe f=(\d+) qpc=(\d+)((?: r\d+=\d+,\d+,\d+/\d+/[0-9a-f]{16})+)")
RECT = re.compile(r" r(\d+)=(\d+),(\d+),(\d+)/(\d+)/([0-9a-f]{16})")


def _rows(lines):
    out = []
    for ln in lines:
        m = UP.search(ln)
        if m:
            rects = {int(r[0]): ((int(r[1]), int(r[2]), int(r[3])), int(r[4]), r[5]) for r in RECT.findall(m.group(3))}
            out.append((int(m.group(1)), int(m.group(2)), rects))
    return out


def _start(run):
    run.set_ini(mode="composite", insert="clear", trace_frames="0")
    run.start_server("--rate", "60", seconds=20)
    run.start_host("--vsync", "0", "--load", "after", seconds=8)
    run.wait_log(r" stats ", timeout_s=10)


def test_uiprobe_logs_every_frame(run):
    _start(run)
    # rect 0: the top bar (y < 36, x < 800 is the bar's colour); rect 1: from 300 px left of the right edge, 1 px high,
    # 10000 wide (clipped to 300); rect 2: outside the 1280 x 720 frame (dropped)
    run.trigger("shell_composite.uiprobe", "[uiprobe]\nframes=40\nrects=0,0,800,8;-300,0,10000,1;5000,5000,10,10\nstep=2\n")
    run.wait_log(r"uiprobe: done, \d+ frames logged", timeout_s=10)
    assert run.host.wait(20) == 0, shellrun.tail(run.host_log, 10)
    lines = run.log_lines()
    start = [ln for ln in lines if "uiprobe: start" in ln]
    assert len(start) == 1, start
    assert "rects=0,0,800,8;980,0,300,1 " in start[0], start[0]
    assert any("rect 2 outside the 1280x720 back buffer, dropped" in ln for ln in lines)
    rows = _rows(lines)
    assert len(rows) == 40, len(rows)
    frames = [r[0] for r in rows]
    assert frames == list(range(frames[0], frames[0] + 40)), frames
    qpcs = [r[1] for r in rows]
    assert all(b > a for a, b in zip(qpcs, qpcs[1:]))
    for _, _, rects in rows:
        (rgb, sd, h) = rects[0]
        assert all(abs(c - e) <= 2 for c, e in zip(rgb, (46, 51, 71))), rgb
        assert sd <= 5, sd
        assert set(rects) == {0, 1}
    assert len({r[2][0][2] for r in rows}) == 1, "the top bar's hash changed between frames"
    done = [ln for ln in lines if "uiprobe: done" in ln]
    assert done and "40 frames logged" in done[0], done


def test_no_trigger_no_probe(run):
    _start(run)
    assert run.host.wait(20) == 0, shellrun.tail(run.host_log, 10)
    assert not [ln for ln in run.log_lines() if "uiprobe" in ln]
