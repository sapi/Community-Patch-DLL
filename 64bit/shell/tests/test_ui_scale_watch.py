"""UI scaling (research/05-graphics-composition/idea-ui-scaling.md): the re-layout half, the Community Patch in-game UI add-in
`(1) Community Patch/Core Files/New Lua/UIScaleWatch.lua`. The composite writes a smaller layout size into the engine but
has no Lua; the add-in fires ScreenResize once the size the UI reports has differed from the size of the last
ScreenResize for 10 frames.

The add-in runs in Lua 5.1 (lupa, the project's Lua test dependency since issue 0146: a missing lupa is a failure, not a
skip) with stand-ins for UIManager:GetScreenSizeVal, Events.SystemUpdateUI (an event that is also callable, as the
game's) and Events.LocalMachineAppUpdate (one call per frame). Checks: nothing fired while the size stays; one ScreenResize
after exactly 10 frames of a new size, then quiet; the engine's own ScreenResize within those frames (a real resize) means
none from the add-in; a size that goes back before the 10th frame fires nothing; a second change while waiting fires once
with the size of that frame; its own ScreenResize records the size (no loop); Task 31: each Events.LoadScreenClose is
reported to VP64's proxy (VP64UIScale.LoadScreenClosed, which the composite waits for before it scales a new game), and
nothing breaks without VP64 or with an older proxy that has no such function; and the mod registers the file (an
InGameUIAddin entry point, the modinfo's MD5 of the file, the project's two entries).
Not `python -I` (lupa may be in the user site).
"""
import hashlib
import re
from pathlib import Path

import lupa.lua51 as lupa51  # no importorskip: a missing lupa is a failure
import pytest

import shellrun

CP = shellrun.REPO.parent / "(1) Community Patch"
LUA = CP / "Core Files" / "New Lua" / "UIScaleWatch.lua"
SCREEN_RESIZE = 7   # any number: the add-in compares against SystemUpdateUIType.ScreenResize

STUBS = """
W, H = 3840, 2160
fired, printed = {}, {}
local function event()
    local e = { handlers = {} }
    e.Add = function(f) table.insert(e.handlers, f) end
    setmetatable(e, { __call = function(self, ...) for _, h in ipairs(self.handlers) do h(...) end end })
    return e
end
SystemUpdateUIType = { ScreenResize = %d, Other = 1 }
UIManager = { GetScreenSizeVal = function(self) return W, H end }
Events = { SystemUpdateUI = event(), LocalMachineAppUpdate = event(), LoadScreenClose = event() }
closes = 0
if VP64 == "new" then VP64UIScale = { LoadScreenClosed = function() closes = closes + 1 return closes end } end
if VP64 == "old" then VP64UIScale = { Get = function() return 3 end } end
Events.SystemUpdateUI.Add(function(t) if t == SystemUpdateUIType.ScreenResize then table.insert(fired, W .. "x" .. H) end end)
print = function(s) table.insert(printed, s) end
function frames(n) for i = 1, n do Events.LocalMachineAppUpdate() end end
function engineResize() Events.SystemUpdateUI(SystemUpdateUIType.ScreenResize) end
""" % SCREEN_RESIZE


class Watch:
    def __init__(self, vp64=None):
        self.rt = lupa51.LuaRuntime(unpack_returned_tuples=True)
        self.rt.globals().VP64 = vp64
        self.rt.execute(STUBS)
        self.rt.execute(LUA.read_text(encoding="utf-8"))
        self.g = self.rt.globals()

    def size(self, w, h):
        self.g.W, self.g.H = w, h

    def frames(self, n):
        self.g.frames(n)

    def fired(self):
        return list(self.g.fired.values())

    def printed(self):
        return list(self.g.printed.values())


def test_quiet_while_the_size_stays():
    w = Watch()
    w.frames(500)
    assert w.fired() == [] and w.printed() == []


def test_one_screen_resize_after_ten_frames_of_a_new_size():
    w = Watch()
    w.frames(3)
    w.size(1920, 1080)   # the composite's write
    w.frames(9)
    assert w.fired() == []
    w.frames(1)
    assert w.fired() == ["1920x1080"]
    assert w.printed() == ["UIScaleWatch: screen size now 1920x1080 without a ScreenResize; firing one"]
    w.frames(300)
    assert w.fired() == ["1920x1080"]   # its own ScreenResize recorded the size: no second one
    w.size(3840, 2160)                  # the full size back (the end of a game)
    w.frames(10)
    assert w.fired() == ["1920x1080", "3840x2160"]


def test_the_engines_own_resize_means_none_from_the_addin():
    w = Watch()
    w.size(2560, 1440)
    w.frames(4)
    w.g.engineResize()   # a real window resize comes with its own ScreenResize
    w.frames(50)
    assert w.fired() == ["2560x1440"] and w.printed() == []   # only the engine's


def test_a_size_that_goes_back_fires_nothing():
    w = Watch()
    w.size(1920, 1080)
    w.frames(9)
    w.size(3840, 2160)
    w.frames(1)
    w.size(1920, 1080)
    w.frames(9)
    assert w.fired() == []
    w.frames(1)
    assert w.fired() == ["1920x1080"]


def test_a_second_change_while_waiting_fires_once_with_the_size_then():
    w = Watch()
    w.size(1920, 1080)
    w.frames(5)
    w.size(1365, 768)    # the EXE's video mode wrote another client size and the composite scaled it
    w.frames(5)
    assert w.fired() == ["1365x768"]
    w.frames(100)
    assert w.fired() == ["1365x768"]


def test_other_ui_updates_are_not_a_resize():
    w = Watch()
    w.size(1920, 1080)
    w.frames(5)
    w.g.Events.SystemUpdateUI(1)   # another SystemUpdateUI type
    w.frames(5)
    assert w.fired() == ["1920x1080"]   # the add-in's own, on time


def test_each_load_screen_close_is_reported_to_vp64():
    """Task 31: the composite holds a new game's layout at the full size until the game closes its load screen (the load
    screen laid itself out at the full size); the add-in passes Events.LoadScreenClose on through the proxy's table."""
    w = Watch("new")
    w.frames(20)
    assert w.g.closes == 0
    w.g.Events.LoadScreenClose()
    assert w.g.closes == 1
    w.g.Events.LoadScreenClose()
    assert w.g.closes == 2 and w.fired() == []   # no ScreenResize of its own for it


def test_no_vp64_or_an_older_proxy_ignores_the_close():
    for vp64 in (None, "old"):
        w = Watch(vp64)
        w.g.Events.LoadScreenClose()   # no error
        w.size(1920, 1080)
        w.frames(10)
        assert w.fired() == ["1920x1080"] and w.g.closes == 0, vp64


def test_the_mod_registers_the_addin():
    data = LUA.read_bytes()
    assert b"\r\n" in data and data.count(b"\n") == data.count(b"\r\n"), "CRLF like the mod's other Lua files"
    md5 = hashlib.md5(data).hexdigest().upper()
    modinfo = next(CP.glob("(1) Community Patch (v *).modinfo"))
    mi = modinfo.read_text(encoding="utf-8-sig")
    assert re.search(r'<File md5="%s" import="0">Core Files/New Lua/UIScaleWatch\.lua</File>' % md5, mi), (md5, modinfo.name)
    assert re.search(r'<EntryPoint type="InGameUIAddin" file="Core Files/New Lua/UIScaleWatch\.lua">\s*<Name>UIScaleWatch</Name>', mi)
    proj = (CP / "Community Patch.civ5proj").read_text(encoding="utf-8-sig")
    assert re.search(r"<Type>InGameUIAddin</Type>\s*<Name>UIScaleWatch</Name>\s*<Description>UIScaleWatch</Description>\s*"
                     r"<FileName>Core Files/New Lua/UIScaleWatch\.lua</FileName>", proj)
    assert re.search(r'<Content Include="Core Files\\New Lua\\UIScaleWatch\.lua">\s*<SubType>Lua</SubType>\s*<ImportIntoVFS>False</ImportIntoVFS>', proj)


def test_the_watch_runs_in_plain_lua_51():
    """No function the game's Lua lacks (Lua 5.1: no goto, no integer division, no utf8)."""
    text = LUA.read_text(encoding="utf-8")
    assert not re.search(r"\bgoto\b|//|\butf8\.|\btable\.unpack\b", text.split("\n", 7)[-1])
    lupa51.LuaRuntime().execute("return function() %s end" % text)   # compiles as Lua 5.1
