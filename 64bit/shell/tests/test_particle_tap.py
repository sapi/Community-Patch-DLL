"""Ticket 4788 (E3a, epic 0042, route S stage B): the compositor's particle tap (shell/composite/particle_tap.cpp, the Fork
group of unit_filter.cpp's path 2), on the units' stand-in host unit_filter_host.exe with --fake-exe --fork
(shell/tests/unit_filter_host.cpp: five Fork-like draws recorded per frame, three on the immediate context and two on a
deferred one, plus one draw with a Fork VS and a foreign Fork PS that is no pair; dynamic index, vertex and constant
buffers written each frame with contents that name the frame; the host reads the tap's section after each Present and
checks the newest frame's records and bytes: the "PT" lines). Design and results: research/05-graphics-composition/
effects-server.md section 5.

The key particle_tap is TEST ONLY and 0 by default: off, nothing of the tap runs (no Fork mark, no staging, no section) and
the unit filter's counters and cells are those of a run without the Fork draws' programs known (test_key_off_*).
Run: `python -I -m pytest shell/tests/test_particle_tap.py` with C5_SHELL_BUILD set to a build of shell/build.cmd (plain or
asan) and PYTEST_DISABLE_PLUGIN_AUTOLOAD=1. A missing binary fails (no skip).
"""
import hashlib
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import pytest  # noqa: E402

import shellrun  # noqa: E402
from test_unit_filter import KEYS, host_exe, parse  # noqa: E402

UNITS = 0x1
UNITS_DROPPED = "D" * 6 + "P" * 6
ALL_P = "P" * 12


@pytest.fixture(scope="session")
def ftable(tmp_path_factory, hidden_desktop):
    """The test table: 0..11 the units' shaders, 12..21 the model shaders 14..23, 22..33 the Fork-like shaders 24..35."""
    d = tmp_path_factory.mktemp("ptdump")
    p = shellrun.launch([str(host_exe()), "--dump", str(d), "--log", str(d / "dump.log")], hidden_desktop)
    try:
        assert p.wait(60) == 0, shellrun.tail(d / "dump.log", 10)
    finally:
        p.kill()
        p.close()
    dig = [hashlib.sha256((d / ("shader%02d.bin" % i)).read_bytes()).hexdigest() for i in range(36)]
    assert len(set(dig)) == 36, "the host's 36 shaders must be distinct"
    lines = (["%d %s" % (i, dig[i]) for i in range(12)] + ["%d %s" % (12 + j, dig[14 + j]) for j in range(10)]
             + ["%d %s" % (22 + j, dig[24 + j]) for j in range(12)])
    t = d / "ftable.txt"
    t.write_text("# test table (4788)\n" + "\n".join(lines) + "\n", encoding="utf-8")
    partial = d / "fpartial.txt"   # the Fork part incomplete: refused whole
    partial.write_text("\n".join(lines[:-1]) + "\n", encoding="utf-8")
    noforks = d / "fnone.txt"   # no Fork part: the units' and models' digests only (a table of before 4788)
    noforks.write_text("\n".join(lines[:22]) + "\n", encoding="utf-8")
    return t, partial, noforks


class Pt:
    def __init__(self, run, table):
        self.run = run
        self.table = table
        self.code = None
        run.set_ini(**KEYS)

    def go(self, *args, tap=None, table=None, seconds=90, expect_code=0):
        e = {"VPSHELL_LOG": str(self.run.composite_log), "VPSHELL_SECTION": self.run.section,
             "VPSHELL_UNIT_FILTER_TABLE": str(table or self.table)}
        if tap is not None:
            e["VPSHELL_PARTICLE_TAP"] = str(tap)
        cmd = [str(host_exe()), "--dll", str(self.run.dll), "--log", str(self.run.host_log), "--section", self.run.section, *args]
        p = shellrun.launch(cmd, self.run.desktop, env=e)
        self.code = p.wait(seconds)
        if self.code is None:
            p.kill()
        p.close()
        assert self.code == expect_code, (self.code, shellrun.tail(self.run.host_log, 12), shellrun.tail(self.run.composite_log, 12))
        return self

    def lines(self):
        return self.run.log_lines("composite")

    def pt(self):
        out = []
        for ln in self.run.log_lines("host"):
            m = re.search(r"\] PT (\d+) (.*)$", ln)
            if m:
                d = {"f": int(m.group(1)), "raw": m.group(2)}
                for k, v in re.findall(r"\b([a-z]+)=(\S+)", m.group(2).split(" check=")[0]):
                    d[k] = int(v) if re.fullmatch(r"-?\d+", v) else v
                d["check"] = m.group(2).split(" check=")[1] if " check=" in m.group(2) else None
                out.append(d)
        return out

    def uframes(self):
        out = []
        for ln in self.run.log_lines("host"):
            m = re.search(r"\] F (\d+) imm=(\w+) def=(\w+) latched=(\d+) .* fstate=0x([0-9A-F]+)", ln)
            if m:
                out.append(dict(f=int(m.group(1)), imm=m.group(2), def_=m.group(3), latched=int(m.group(4)), fstate=int(m.group(5), 16)))
        return out

    def utotals(self):
        t = [ln for ln in self.lines() if "unitfilter totals:" in ln and " progs " in ln]
        assert t, "no 'unitfilter totals:' line; composite log tail: %s" % shellrun.tail(self.run.composite_log, 12)
        return parse(t[-1])

    def ptotals(self):
        t = [ln for ln in self.lines() if "particletap totals:" in ln and "elapsed_ms=" in ln]
        assert t, "no 'particletap totals:' line; composite log tail: %s" % shellrun.tail(self.run.composite_log, 12)
        return {k: (int(v) if re.fullmatch(r"-?\d+", v) else v) for k, v in re.findall(r"\b([a-z_]+)=(\S+)", t[-1])}


@pytest.fixture
def pt(tmp_path, hidden_desktop, built, request, ftable):
    r = shellrun.Run(tmp_path / "run", hidden_desktop, "pt" + request.node.name[-18:].replace("[", "_").replace("]", ""))
    p = Pt(r, ftable[0])
    yield p
    r.stop()


def test_tap_records_every_fork_draw_with_its_bytes(pt):
    """Key on: path 2 resolves the twelve Fork programs as a group of its own; every Fork pair draw of a frame is recorded in
    execution order (the deferred ones at their ExecuteCommandList) with the bytes its index range, its quads' vertex range
    and its cb1 held as the draw read them, published two frames late; the draw with no Fork pair is counted, not recorded."""
    pt.go("--frames", "12", "--fake-exe", "--fork", "--word", "0:1", tap=1)
    lines = pt.lines()
    assert any("particle_tap: path 2: 12 of 12 Fork programs resolved" in ln for ln in lines), shellrun.tail(pt.run.composite_log, 20)
    assert any("unit_filter: path 2: 12 of 12 programs resolved" in ln for ln in lines)
    assert any("particle_tap: particle_tap=1 - TEST ONLY" in ln for ln in lines)
    assert not any("particle_tap: LOUD" in ln for ln in lines), [ln for ln in lines if "particle_tap: LOUD" in ln]
    fr = pt.pt()
    assert len(fr) == 12, fr
    good = [x for x in fr if x.get("check") == "ok" and x.get("new") == 1 and x.get("nobytes") == 0]
    # the staging is created at the Present after the first Fork draw; from then on every frame is whole
    assert len(good) >= 8 and all(x["f"] >= 2 for x in good), fr
    late = [x for x in fr if x["f"] >= 4]
    assert all(x.get("check") == "ok" and x.get("new") == 1 and x["nd"] == 5 and x["imm"] == 3 and x["def"] == 2
               and x["nobytes"] == 0 and x["notpair"] == 1 and x["hf"] == x["f"] - 2 for x in late), late
    # the units are dropped as without the tap
    assert all(x["imm"] == UNITS_DROPPED and x["def_"] == UNITS_DROPPED for x in pt.uframes() if x["f"] >= 1), pt.uframes()
    t = pt.ptotals()
    assert t["state"] == "on" and t["stale"] == 0 and t["vtx_outside"] == 0 and t["mismatch"] == 0 and t["map_fail"] == 0, t
    assert t["not_pair"] >= 10 and t["deferred"] >= 20 and t["published"] >= 9 and t["truncated"] == 0, t


def test_texture_session_keys_tell_equal_textures_apart(pt):
    """4788 a3 (VPPTAP_VERSION 2): t0's session key. The host's draws bind two t0 objects equal in size, format, mips and
    content (A, C, E the first; B, F the second): each object gets its own key at its first use, (tap frame << 8) | order
    among that frame's new textures, the same key in every later frame; no t1, key 0. The 1s lines count the keys given
    (tex_keys 2), and no reuse or full table."""
    pt.go("--frames", "12", "--fake-exe", "--fork", "--word", "0:1", tap=1)
    fr = pt.pt()
    assert len(fr) == 12, fr
    late = [x for x in fr if x["f"] >= 4]
    assert all(x.get("check") == "ok" for x in late), late
    ka, kb = late[-1]["ka"], late[-1]["kb"]
    # both are first used in the first tap frame with Fork records (record 0's frame in the first published frame with
    # records), A (first texture) before B (second texture) on the immediate context: orders 1 and 2 of that frame
    first = min(x["rf"] for x in fr if x.get("nd", 0) > 0)
    assert first >= 1 and (ka, kb) == ((first << 8) | 1, (first << 8) | 2), (first, hex(ka), hex(kb))
    assert all((x["ka"], x["kb"]) == (ka, kb) for x in late), late
    t = pt.ptotals()
    assert t["state"] == "on" and t["tex_keys"] == 2 and t["key_reuse"] == 0 and t["key_full"] == 0, t
    one = [ln for ln in pt.lines() if "particletap 1s:" in ln]
    assert one and all(" key_reuse=" in ln and " tex_keys=" in ln for ln in one), one[:2]


def test_quad_run_shifted_by_two_vertices_is_copied_whole(pt):
    """4788 a3 (J1, 2026-12-06: 1,073 live Fork draws whose quad run began 2 vertices after startIndex / 6 * 4): the host's
    draw C has its quads 2 vertices later; the tap copies one quad more on each side (first = startIndex / 6 * 4 - 4, at
    least 0; count + 8, clamped to the buffer), so every index of C falls inside the copied range: no VTX_OUTSIDE, and the
    reader's check of C's range, vertex bytes and indices passes in every frame."""
    pt.go("--frames", "10", "--fake-exe", "--fork", "--word", "0:1", tap=1)
    late = [x for x in pt.pt() if x["f"] >= 4]
    assert late and all(x.get("check") == "ok" and x["nd"] == 5 for x in late), late
    t = pt.ptotals()
    assert t["state"] == "on" and t["vtx_outside"] == 0 and t["recorded"] >= 40, t


def test_key_off_nothing_of_the_tap_runs(pt):
    """Key off (the default): no Fork program is resolved or marked, no section, no particletap line; the Fork draws pass
    unrecognised (counted only as draws of their entry), and the units' cells and counters are those of the same run's
    programs: every unit program counted as with the tap's group absent."""
    pt.go("--frames", "8", "--fake-exe", "--fork", "--word", "0:1")
    lines = pt.lines()
    assert not any("particle_tap:" in ln or "particletap " in ln for ln in lines), [ln for ln in lines if "particle_tap:" in ln or "particletap " in ln]
    fr = pt.pt()
    assert len(fr) == 8 and all(x["raw"] == "section=none" for x in fr), fr
    assert all(x["imm"] == UNITS_DROPPED and x["def_"] == UNITS_DROPPED for x in pt.uframes() if x["f"] >= 1), pt.uframes()
    t = pt.utotals()
    assert t["path2"] == "resolved", t
    assert len(t["progs"]) == 12 and all(v["resolved"] == 1 for v in t["progs"].values()), t["progs"]
    return t


def test_key_off_counters_equal_a_run_without_fork_draws(tmp_path, hidden_desktop, built, ftable):
    """The same host and composite, key off: the unit filter's per-program counters and cells with the Fork-like draws equal
    those of a run without them, but for the draw entries the Fork draws add (5 DrawIndexedInstanced and 1 DrawIndexed a frame)."""
    res = []
    for i, extra in enumerate(([], ["--fork"])):
        r = shellrun.Run(tmp_path / ("run%d" % i), hidden_desktop, "ptoff%d" % i)
        try:
            p = Pt(r, ftable[0])
            p.go("--frames", "8", "--fake-exe", "--word", "0:1", *extra)
            res.append((p.utotals(), [(x["f"], x["imm"], x["def_"]) for x in p.uframes()]))
        finally:
            r.stop()
    (a, ca), (b, cb) = res
    assert ca == cb, (ca, cb)
    for name in a["progs"]:
        pa, pb = a["progs"][name], b["progs"][name]
        assert (pa["created"], pa["marked"], pa["resolved"], pa["refused"]) == (pb["created"], pb["marked"], pb["resolved"], pb["refused"])
    assert set(a["progs"]) == set(b["progs"])
    for k in ("dropped", "passed_set", "mismatch", "untracked"):
        if k in a:
            assert a[k] == b[k] or k == "untracked", (k, a[k], b[k])


def test_fork_path2_refusal_turns_off_the_tap_alone(pt):
    pt.go("--frames", "8", "--fake-exe", "--fake-bad", "fblob", "--fork", "--word", "0:1", tap=1)
    lines = pt.lines()
    ref = [ln for ln in lines if "particle_tap: LOUD: path 2 REFUSED" in ln]
    assert len(ref) == 1 and "70ed01e8" in ref[0], ref
    assert sum("particle_tap: LOUD: the particle tap is OFF" in ln for ln in lines) == 1
    assert any("unit_filter: path 2: 12 of 12 programs resolved" in ln for ln in lines)
    assert all(x["raw"] == "section=none" for x in pt.pt()), pt.pt()
    assert all(x["imm"] == UNITS_DROPPED and x["def_"] == UNITS_DROPPED for x in pt.uframes() if x["f"] >= 1), pt.uframes()
    assert pt.ptotals()["state"] == "off"


def test_partial_fork_test_table_refused(pt, ftable):
    pt.go("--frames", "4", "--fake-exe", "--fork", "--word", "0:1", tap=1, table=ftable[1])
    assert any("TEST TABLE" in ln and "REFUSED" in ln and "give all of 22..33" in ln for ln in pt.lines())
    assert all(x["imm"] == ALL_P for x in pt.uframes()), pt.uframes()


def test_table_without_the_fork_part_keeps_both_filters(pt, ftable):
    """A test table of before 4788 (no Fork part) loads as before (the units drop); with the key on, the Fork programs keep
    the real digests, which the host's shaders do not have: the tap's path 2 refuses alone."""
    pt.go("--frames", "6", "--fake-exe", "--fork", "--word", "0:1", tap=1, table=ftable[2])
    lines = pt.lines()
    assert not any("TEST TABLE" in ln and "REFUSED" in ln for ln in lines), [ln for ln in lines if "TEST TABLE" in ln]
    assert any("TEST TABLE" in ln and "(and the 10 model programs')" in ln and "Fork" not in ln for ln in lines)
    assert any("particle_tap: LOUD: path 2 REFUSED" in ln for ln in lines)
    assert all(x["imm"] == UNITS_DROPPED and x["def_"] == UNITS_DROPPED for x in pt.uframes() if x["f"] >= 1), pt.uframes()
