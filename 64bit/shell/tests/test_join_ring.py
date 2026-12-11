"""Issue 3306 (epic 3300, item 1): the ring hand-over end to end on the stand-in - server.exe's render host (3301, the same
render objects server.exe links, in server/tests/render's render_host_test.exe) with render_handover=ring against the
composite's ring source (3304, handover=ring) inside test_host.exe, lockstep and depth on, FENCE and CPU. Wave 1 tested
each half only against 3302's stand-ins (ring_producer.exe / ring_consumer.exe).

Builds: C5_SHELL_BUILD (shell\\build.cmd: test_host.exe, shell_composite.dll) and C5_RENDER_TEST_BUILD
(server/tests/render/build_render_tests.py: render_host_test.exe). The EXE is read for its terrain shaders only
(C5R_EXE, read-only, as test_terrain_scene.py). Every process runs on the session's hidden desktop (rule 14).
Negative cases check the outputs and the exit codes after the failure. Skipped counts as failed (conftest.py).
"""
import os
import re
import time
from pathlib import Path

import pytest

import shellrun
from test_lockstep import (EXACT, EXE_TAPS_OFF, HOST, INI, INI_EXACT, LsRun, check_bound, check_misses_justified,
                           decode_shot, exact_counts, hung_lines, qpc_freq, release_setting, uv_rows)

# Ticket 0627: the taps that read the real EXE are off on the stand-in (0490's EXE_TAPS_OFF, as in test_lockstep).
# This file's own synth tap stays on. Without it, water_tap (1 by default since 3608) refused the fake EXE with a
# DISABLED line, LsRun.finish() refused that line, and four cases here were red. 0490's run left out this file.
JR_TAPS = dict(EXE_TAPS_OFF, tap="1")

EXE = release_setting("C5R_EXE", "render_exe")   # ticket 4713: else the setting render_exe (tools/release/settings.py)
MAGENTA = (255, 0, 255)   # render_fallback=constant 0xFFFF00FF: the synthetic tap has no bake caches


@pytest.fixture
def rhost():
    d = os.environ.get("C5_RENDER_TEST_BUILD")
    p = Path(d) / "render_host_test.exe" if d else None
    if not p or not p.exists():
        pytest.fail("C5_RENDER_TEST_BUILD must name the bin folder of server/tests/render/build_render_tests.py")
    if not EXE.exists():
        pytest.fail("C5R_EXE %s missing (CivilizationV_DX11.exe, read-only)" % EXE)
    return p


@pytest.fixture
def jrun(tmp_path, hidden_desktop, built, request, host_closer):
    r = LsRun(tmp_path / "run", hidden_desktop, request.node.name[:24].replace("[", "_").replace("]", ""))
    # ticket 0632: LsRun ends its host through close_fn (conftest's host_closer, 0494), as test_lockstep's lrun sets it;
    # without it close_host raised "'NoneType' object is not callable" and the host's exit code stayed None
    r.close_fn = host_closer
    yield r
    r.stop()


def start_render_host(run, rhost, seconds=30, **keys):
    """render_host_test.exe with the server.cfg keys of a live run (render_handover=ring by default)."""
    cfg = {"render_section": run.section, "render_texture": run.texname, "render_exe": str(EXE),
           "render_log": str(run.dir / "render.log"), "render_handover": "ring", "render_fallback": "constant",
           "render_constant_rgba": "0xFFFF00FF"}
    cfg.update({k: str(v) for k, v in keys.items()})
    p = run.dir / "server.cfg"
    p.write_text("".join("%s=%s\n" % (k, v) for k, v in cfg.items() if v is not None), encoding="utf-8")
    out = run.dir / "render_host.out"
    proc = shellrun.launch([str(rhost), "--config", str(p), "--seconds", str(seconds), "--run-dir", str(run.dir),
                            "--game-dir", str(run.dir)], run.desktop, console=True, out_path=out)
    run.server = proc
    run.server_log = run.dir / "render.log"
    return proc, out


def render_summary(out: Path):
    s = out.read_text(errors="replace")
    m = re.search(r"result: render: (.*)", s)
    assert m, s[-2000:]
    d = {"text": m.group(1), "state": re.search(r"state (\w+)", m.group(1)).group(1)}
    for k, v in re.findall(r"([a-z ]+?) (-?\d+)(?:,|$| )", m.group(1)):
        d[k.strip()] = int(v)
    return d


def shot_image(run):
    """shellrun.Run.shot, then read the BMP; the DLL may still hold the file open (PermissionError seen 2026-11-13)."""
    p = run.shot()
    for _ in range(40):
        try:
            return shellrun.Image(p)
        except PermissionError:
            time.sleep(0.1)
    return shellrun.Image(p)


def wait_exit(proc, timeout=60):
    code = proc.wait(timeout)
    assert code is not None, "still running"
    return code


@pytest.mark.parametrize("sync", ["fence", "cpu"])
def test_server_ring_to_composite_ring(jrun, rhost, sync):
    """The joined path: the composite publishes at the fake UpdateViews and taps its synthetic field; the render host
    (event pacing) draws the terrain into ring slots; the composite takes them (lockstep, exact in most frames, every
    miss justified, every wait within deadline + 0.5 ms) and writes depth. On screen: the server's terrain (the constant
    fallback colour) where the field is in view."""
    jrun.set_ini(**dict(INI, **JR_TAPS, tap_test="synth", depth_write="1", handover="ring", ring_sync=sync))
    srv, out = start_render_host(jrun, rhost, seconds=30, render_sync=sync)
    jrun.start_host(*HOST, seconds=10)
    time.sleep(6.0)
    shot = shot_image(jrun)
    lines = jrun.finish()
    assert wait_exit(srv) == 0, out.read_text(errors="replace")[-2000:]
    rl = jrun.server_log.read_text(errors="replace")
    assert "pacing: the composite publishes: woken by <base>.Cam" in rl, rl[-2000:]
    assert re.search(r"terrain: state \S+ -> OK", rl), rl[-2000:]
    s = render_summary(out)
    assert s["state"] == "STOPPED" and "handover ring" in s["text"], s
    assert s["published"] > 300 and s["exceptions"] == 0 and s["draw errors"] == 0 and s["sink errors"] == 0, s
    # the composite: the ring source opened, frames drawn exactly from their own camera (machine load: a floor only)
    assert any("ring source open" in ln for ln in lines), lines[-20:]
    rows = uv_rows(jrun.rows())
    drawn = [x for x in rows if x["taken_f"] > 0]
    assert len(drawn) > 300, len(drawn)
    tail = drawn[-600:]
    # under ASan the cpu-sync server (GPU wait before READY, instrumented draw) misses every bound on a loaded machine
    # (2026-11-13: 0 of 600 exact, every miss justified): there only the rule is checked, as test_lockstep.py does
    exact = check_misses_justified(tail, share=0.0 if os.environ.get("C5_ASAN_LOG_DIR") else 0.5)
    assert all(x["slot"] >= 0 for x in exact)
    check_bound(rows, qpc_freq(jrun))
    assert sum(x["depth"] for x in tail) >= 0.5 * len(tail), "depth written in too few frames"   # also an older frame's
    ls = jrun.ls_lines()
    assert max(d.get("ring_gen", 0) for d in ls) >= 1
    if sync == "fence":
        assert sum(d.get("ring_fence_waits", 0) for d in ls) > 100, ls[-1]
    # ticket 0875: the run-long line names the sync and its reason; a configured mode is no fallback, and nothing is LOUD
    tot = [ln for ln in lines if "pacing totals: " in ln]
    assert tot and re.search(r" ring_sync=%s ring_sync_why=%s ring_cpu_fallbacks=0 " % (sync, "none" if sync == "fence"
                                                                                          else "config"), tot[-1]), tot[-1:]
    assert not [ln for ln in lines if "LOUD: ring sync" in ln] and "LOUD: ring sync" not in rl
    # the picture: the server's terrain in the composited back buffer
    frac = shellrun.fraction(shot.region(0, 0, shot.w, shot.h, step=8), lambda c: c == MAGENTA)
    assert frac > 0.05, frac


def test_server_ring_composite_v3_no_frames(jrun, rhost):
    """Negative: the server hands over by ring, the composite expects version 3 (handover=v3): no keyed-mutex texture
    ever appears, so the composite draws nothing from the server, logs the unknown frame ids, gives up waiting and goes
    on (host exit 0, no DISABLED); the server stays READY and stops in order (exit 0)."""
    jrun.set_ini(**dict(INI, **JR_TAPS, tap_test="synth", depth_write="1", handover="v3"))
    srv, out = start_render_host(jrun, rhost, seconds=20)
    jrun.start_host(*HOST, seconds=6)
    jrun.finish()
    assert wait_exit(srv) == 0
    rows = uv_rows(jrun.rows(), skip=0)
    assert rows and not any(x["kind"] == EXACT for x in rows), [x for x in rows if x["kind"] == EXACT][:2]
    assert sum(1 for x in rows if x["wait_off"]) > 0.5 * len(rows), "the composite did not give up waiting"
    s = render_summary(out)
    assert s["state"] == "STOPPED" and s["exceptions"] == 0, s


def test_server_ring_killed_composite_goes_on(jrun, rhost):
    """Negative: the render host is killed while the composite takes ring frames (fence sync): the composite keeps
    drawing the last frame or none, never waits past its bound, gives up waiting, and the host ends normally (exit 0)."""
    jrun.set_ini(**dict(INI, **JR_TAPS, tap_test="synth", depth_write="1", handover="ring", ring_sync="fence"))
    srv, out = start_render_host(jrun, rhost, seconds=30)
    jrun.start_host(*HOST, seconds=9)
    time.sleep(4.0)
    srv.kill()
    jrun.finish()
    rows = uv_rows(jrun.rows())
    exact_before = [x for x in rows if x["kind"] == EXACT]
    assert len(exact_before) > 100, len(exact_before)
    check_bound(rows, qpc_freq(jrun))
    tail = rows[-200:]
    assert tail and not any(x["kind"] == EXACT for x in tail), "exact frames after the server was killed"
    assert sum(1 for x in tail if x["wait_off"]) > 100, "no give-up after the server was killed"


# ---------------------------------------------------------------------------------------------------------------
# Ticket 5167 (K55, fork #40): a frame whose CPU-sync GPU wait passes its limit. The ring runs CPU sync (a driver that
# refuses the shared fence: VMware SVGA 3D); render_test_cpu_wait_* (TEST ONLY, srv_render_host.cpp) stands in for the
# slow GPU, so no slow GPU is needed. The 200th wait: well after the composite publishes at UpdateViews (the start-up's
# frames are not waited for).
CPU_WAIT_AT = 200
GPU_WAIT_FAILED = "ring sink: GPU wait for frame %d failed"


def cpu_wait_run(jrun, rhost, mode, **keys):
    """The joined path with ring_sync=cpu, lockstep in `mode` (exact: lockstep_hung_ms=3000, the hung route logged by
    hung_sink_test), the render host with the test key; returns the composite's lines, the server's log, the frame the
    key hit and the render summary."""
    ini = dict(INI_EXACT if mode == "exact" else INI, **JR_TAPS, tap_test="synth", depth_write="1", handover="ring",
               ring_sync="cpu", hung_sink_test="1")
    if mode == "exact":
        ini["lockstep_hung_ms"] = "3000"
    jrun.set_ini(**ini)
    srv, out = start_render_host(jrun, rhost, seconds=22, render_sync="cpu", **keys)
    jrun.start_host(*HOST, seconds=12)
    lines = jrun.finish()
    assert wait_exit(srv) == 0, out.read_text(errors="replace")[-2000:]
    rl = jrun.server_log.read_text(errors="replace")
    m = re.search(r"ring sink: TEST: render_test_cpu_wait at frame (\d+)", rl)
    assert m, rl[-2000:]
    return lines, rl, int(m.group(1)), render_summary(out)


def frame_row(jrun, f):
    rows = [x for x in uv_rows(jrun.rows(), skip=0) if x["pub_f"] == f]
    assert len(rows) == 1, (f, rows)
    return rows[0]


def test_cpu_wait_timeout_redraws_the_frame(jrun, rhost):
    """K55 (fork #40): the sink's CPU-sync wait reports its timeout at frame F (render_test_cpu_wait_fail_at), so the sink
    abandons F. Before the fix the scene had already marked F drawn and never drew it again: the exact wait for F ran into
    lockstep_hung_ms (one LOUD hung line, hung_ends 1: the game ended in a live run). Fixed: the host marks the scene
    dirty, the same camera is drawn again and published, the composite takes F exactly, no hung end."""
    lines, rl, f, s = cpu_wait_run(jrun, rhost, "exact", render_test_cpu_wait_fail_at=CPU_WAIT_AT)
    assert (GPU_WAIT_FAILED % f) in rl, rl[-2000:]
    assert not hung_lines(lines), hung_lines(lines)
    ls, n = exact_counts(jrun)
    assert n["hung_ends"] == 0 and n["dead_ends"] == 0, n
    redraw = [ln for ln in rl.splitlines() if "host: frame %d was not published" % f in ln]
    assert len(redraw) == 1 and "drawn again" in redraw[0], redraw
    assert re.search(r"host: frame %d published after 1 unpublished attempt" % f, rl), rl[-2000:]
    row = frame_row(jrun, f)
    assert row["kind"] == EXACT and row["taken_f"] == f and row["wait0_qpc"], row
    assert s["sink errors"] == 1 and s["not published"] == 1 and s["exceptions"] == 0 and s["state"] == "STOPPED", s


@pytest.mark.parametrize("mode", ["exact", "bounded"])
def test_cpu_wait_slow_gpu_under_lockstep(jrun, rhost, mode):
    """K55 part 2: frame F's GPU takes 2.5 s (render_test_cpu_wait_slow_at, slow_ms 2500), past the CPU wait's 2 s limit.
    exact: the wait runs to the camera's deadline (publish + lockstep_hung_ms = 3 s), so F is published, not abandoned: no
    failed wait, no sink error, F taken exactly after a wait of about 2.5 s, no hung end. bounded (the composite waits at
    most the bound): the 2 s limit stays: one failed wait, one sink error, and the camera drawn again (part 1)."""
    lines, rl, f, s = cpu_wait_run(jrun, rhost, mode, render_test_cpu_wait_slow_at=CPU_WAIT_AT,
                                   render_test_cpu_wait_slow_ms=2500)
    if mode == "exact":
        assert (GPU_WAIT_FAILED % f) not in rl and s["sink errors"] == 0, (s, rl[-2000:])
        assert not hung_lines(lines), hung_lines(lines)
        ls, n = exact_counts(jrun)
        assert n["hung_ends"] == 0 and n["dead_ends"] == 0, n
        row = frame_row(jrun, f)
        assert row["kind"] == EXACT and row["taken_f"] == f and row["wait0_qpc"], row
        waited = (row["wait1_qpc"] - row["wait0_qpc"]) * 1000.0 / qpc_freq(jrun)
        assert 2300.0 <= waited <= 2990.0, waited
    else:
        assert rl.count(GPU_WAIT_FAILED % f) == 1 and s["sink errors"] == 1, (s, rl[-2000:])
        assert "host: frame %d was not published" % f in rl, rl[-2000:]
    assert s["exceptions"] == 0 and s["state"] == "STOPPED", s


# ---------------------------------------------------------------------------------------------------------------
# Ticket 5235 (K60, fork #53): Proton Experimental's DXVK declares the device lost when one GPU submission runs over 5 s;
# from then on no query of the device completes and GetDeviceRemovedReason answers DXGI_ERROR_DEVICE_RESET. The CPU-sync
# wait read the removed reason only after its deadline (30 s live, here lockstep_hung_ms = 3 s), so each lost device cost
# the whole deadline. render_test_cpu_wait_lost_at (TEST ONLY) stands in for DXVK's lost device on the first device only.
DEVICE_RESET = "0x887A0007"


def test_cpu_wait_on_a_removed_device_ends_at_once(jrun, rhost):
    """K60: at the sink's 200th CPU-sync wait the device counts as removed and its GPU never finishes. Fixed: the wait reads
    the removed reason while it spins and ends within 1 s (main: at the frame's deadline, about 3 s), its line and the host's
    lost-device line name DXGI_ERROR_DEVICE_RESET, the host rebuilds once (a working device) and stops in order."""
    ini = dict(INI_EXACT, **JR_TAPS, tap_test="synth", depth_write="1", handover="ring", ring_sync="cpu", hung_sink_test="1",
               lockstep_hung_ms="3000")
    jrun.set_ini(**ini)
    srv, out = start_render_host(jrun, rhost, seconds=22, render_sync="cpu", render_test_cpu_wait_lost_at=CPU_WAIT_AT)
    jrun.start_host(*HOST, seconds=12)
    jrun.finish()
    assert wait_exit(srv) == 0, out.read_text(errors="replace")[-2000:]
    rl = jrun.server_log.read_text(errors="replace")
    m = re.search(r"ring sink: TEST: render_test_cpu_wait_lost at frame (\d+)", rl)
    assert m, rl[-2000:]
    f = int(m.group(1))
    failed = [ln for ln in rl.splitlines() if (GPU_WAIT_FAILED % f) in ln]
    assert len(failed) == 1, (failed, rl[-2000:])
    ms = re.search(r" after (\d+) ms", failed[0])
    assert ms and int(ms.group(1)) < 1000, failed[0]
    assert "removed" in failed[0] and DEVICE_RESET in failed[0], failed[0]
    lost = [ln for ln in rl.splitlines() if "LOUD: device lost (" in ln]
    assert len(lost) == 1 and DEVICE_RESET in lost[0], lost
    assert "rebuild: device and renderer created again (rebuild 1)" in rl, rl[-2000:]
    s = render_summary(out)
    assert s["lost devices"] == 1 and s["rebuilds"] == 1, s
    assert s["exceptions"] == 0 and s["state"] == "STOPPED", s
