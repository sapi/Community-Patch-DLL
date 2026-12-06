"""UI scaling (research/05-graphics-composition/idea-ui-scaling.md): EUI's tech tree after a ScreenResize,
`(3a) VP - EUI Compatibility Files/ImprovedTechTree/TechTree.lua` and `.xml` (commit "Keep EUI's tech tree layout intact
after a screen resize"). With the UI scaled, UIScaleWatch.lua fires ScreenResize, which re-anchors every control: without
the fix the icons of one-row tech boxes moved up over the tech name and the scroll bar covered the Close button.

The production code is run, not a copy: the two chunks the fix added are cut out of TechTree.lua by their first and last
lines and run in Lua 5.1 (lupa) with stand-in controls and events (the rest of the file needs the game). Checks:
- LayoutSmallButtonStack: two rows (B6 shown) offset -22, one row (B6 hidden, or no B6) -3, each followed by
  CalculateSize then ReprocessAnchoring; a button without the stack is left alone;
- the full refresh calls it (RefreshDisplayOfSpecificTech, under g_NeedsFullRefresh) and it is defined before;
- the XML: one Stack with ID SmallButtonStack in the StuffBox, Offset 0,-22, B1..B10 with B6 the first of the second row;
- the scroll bar: the real UIScaleWatch.lua fires a ScreenResize, the engine's re-layout puts the scroll bar back to the
  panel's width after the event, and on the next frame the fix sets it to the panel's width - 150, recalculates the
  panel once and removes its frame handler; two ScreenResizes before that frame fit it once; another SystemUpdateUI type
  does nothing;
- the file compiles as Lua 5.1.
Not `python -I` (lupa may be in the user site).
"""
import re
import xml.etree.ElementTree as ET

import lupa.lua51 as lupa51  # no importorskip: a missing lupa is a failure

import shellrun

EUI = shellrun.REPO.parent / "(3a) VP - EUI Compatibility Files" / "ImprovedTechTree"
LUA = EUI / "TechTree.lua"
XML = EUI / "TechTree.xml"
WATCH = shellrun.REPO.parent / "(1) Community Patch" / "Core Files" / "New Lua" / "UIScaleWatch.lua"


def chunk(first, last):
    """The production lines from the one starting with `first` to the next line equal to `last` (inclusive)."""
    lines = LUA.read_text(encoding="utf-8").replace("\r\n", "\n").split("\n")
    starts = [i for i, ln in enumerate(lines) if ln.startswith(first)]
    assert len(starts) == 1, (first, starts)
    end = next(i for i in range(starts[0] + 1, len(lines)) if lines[i] == last)
    return "\n".join(lines[starts[0]:end + 1])


STUBS = r"""
calls = {}
local function rec(s) table.insert(calls, s) end
local function event()
    local e = { handlers = {} }
    e.Add = function(f) table.insert(e.handlers, f) end
    e.Remove = function(f) for i = #e.handlers, 1, -1 do if e.handlers[i] == f then table.remove(e.handlers, i) end end end
    -- dispatch over a copy: a handler added during dispatch first runs at the next call, as one removed still runs now
    setmetatable(e, { __call = function(self, ...) local hs = {} for i, h in ipairs(self.handlers) do hs[i] = h end
                                                   for _, h in ipairs(hs) do h(...) end end })
    return e
end
SystemUpdateUIType = { ScreenResize = 7, Other = 1 }
W, H = 3840, 2160
UIManager = { GetScreenSizeVal = function(self) return W, H end }
Events = { SystemUpdateUI = event(), LocalMachineAppUpdate = event() }
-- the engine's re-layout of a ScreenResize: after the event's handlers, every control re-anchored (the scroll bar back
-- to the panel's full width)
local dispatch = getmetatable(Events.SystemUpdateUI).__call
setmetatable(Events.SystemUpdateUI, { __call = function(self, t, ...)
    dispatch(self, t, ...)
    if t == SystemUpdateUIType.ScreenResize then Controls.TechTreeScrollBar:SetSizeX(Controls.TechTreeScrollPanel:GetSizeX()); rec("engine re-layout") end
end })
local function control(name, x)
    local c = { name = name, x = x or 0, hidden = false }
    function c:SetSizeX(v) self.x = v; rec(self.name .. ":SetSizeX " .. v) end
    function c:GetSizeX() return self.x end
    function c:SetOffsetY(v) rec(self.name .. ":SetOffsetY " .. v) end
    function c:CalculateSize() rec(self.name .. ":CalculateSize") end
    function c:CalculateInternalSize() rec(self.name .. ":CalculateInternalSize") end
    function c:ReprocessAnchoring() rec(self.name .. ":ReprocessAnchoring") end
    function c:IsHidden() return self.hidden end
    return c
end
Controls = { TechTreeScrollPanel = control("panel", 1800), TechTreeScrollBar = control("bar", 1800) }
function button(withStack, b6)   -- b6: nil (no B6), true (shown) or false (hidden)
    local b = {}
    if withStack then b.SmallButtonStack = control("stack") end
    if b6 ~= nil then b.B6 = control("B6"); b.B6.hidden = not b6 end
    return b
end
function frames(n) for i = 1, n do Events.LocalMachineAppUpdate() end end
function resize() Events.SystemUpdateUI(SystemUpdateUIType.ScreenResize) end
function nFrameHandlers() return #Events.LocalMachineAppUpdate.handlers end
function clear() for i = #calls, 1, -1 do calls[i] = nil end end
print = function() end   -- the watch's one line
"""


class Tree:
    def __init__(self, watch=False):
        self.rt = lupa51.LuaRuntime(unpack_returned_tuples=True)
        self.rt.execute(STUBS)
        if watch:
            self.rt.execute(WATCH.read_text(encoding="utf-8"))
        self.rt.execute(chunk("local function LayoutSmallButtonStack(", "end") + "\nLayout = LayoutSmallButtonStack\n")
        self.rt.execute(chunk("local function OnScreenResizeDone()", "end )"))
        self.g = self.rt.globals()

    def calls(self):
        return list(self.g.calls.values())

    def clear(self):
        self.g.clear()


def test_small_button_stack_laid_out_for_its_rows():
    t = Tree()
    for b6, off in ((True, -22), (False, -3), (None, -3)):
        t.clear()
        t.g.Layout(t.g.button(True, b6))
        assert t.calls() == ["stack:SetOffsetY %d" % off, "stack:CalculateSize", "stack:ReprocessAnchoring"], (b6, t.calls())
    t.clear()
    t.g.Layout(t.g.button(False, True))   # a button without the stack: nothing, no error
    assert t.calls() == []


def test_the_full_refresh_lays_the_stack_out():
    text = LUA.read_text(encoding="utf-8").replace("\r\n", "\n")
    d, r = text.index("local function LayoutSmallButtonStack("), text.index("local function RefreshDisplayOfSpecificTech(")
    assert d < r   # a local function: defined before its caller
    body = text[r:text.index("\nend\n", r)]
    assert re.search(r"\n\tif g_NeedsFullRefresh then\n\t\tLayoutSmallButtonStack\( thisTechButton \)\n\tend\n", body), \
        "RefreshDisplayOfSpecificTech must call LayoutSmallButtonStack under g_NeedsFullRefresh"


def test_the_xml_names_the_small_button_stack():
    root = ET.parse(XML).getroot()
    stacks = [e for e in root.iter("Stack") if e.get("ID") == "SmallButtonStack"]
    assert len(stacks) == 1, len(stacks)
    st = stacks[0]
    assert st.get("Offset") == "0,-22" and st.get("WrapWidth") == "200" and st.get("Padding") == "-7"
    assert [c.get("ID") for c in st] == ["B%d" % i for i in range(1, 11)]
    # 45-pixel buttons overlapping by 7 in a 200-wide wrap: 5 to a row, so B6 starts the second row
    assert all(c.get("Size") == "45,45" for c in st) and (200 + 7) // (45 - 7) == 5
    boxes = [g for g in root.iter("Grid") if g.get("ID") == "StuffBox"]
    assert len(boxes) == 1 and st in list(boxes[0]), "the stack must be the StuffBox's own child"


def test_the_scroll_bar_fitted_on_the_frame_after_the_watchs_screen_resize():
    t = Tree(watch=True)
    base = t.g.nFrameHandlers()
    t.g.frames(3)
    t.g.W, t.g.H = 1920, 1080          # the composite's layout write
    t.g.frames(9)
    assert "engine re-layout" not in t.calls()
    t.clear()
    t.g.frames(1)                      # the watch fires ScreenResize; the engine re-lays out after its handlers
    assert t.calls() == ["bar:SetSizeX 1800", "engine re-layout"], t.calls()
    assert t.g.nFrameHandlers() == base + 1
    t.clear()
    t.g.frames(1)                      # the next frame: the fit, once
    assert t.calls() == ["bar:SetSizeX 1650", "panel:CalculateInternalSize"], t.calls()
    assert t.g.nFrameHandlers() == base and t.g.Controls.TechTreeScrollBar.x == 1650
    t.clear()
    t.g.frames(50)
    assert t.calls() == []


def test_two_screen_resizes_before_the_frame_fit_once():
    t = Tree()
    base = t.g.nFrameHandlers()
    t.g.resize()
    t.g.resize()
    assert t.g.nFrameHandlers() == base + 1
    t.clear()
    t.g.frames(3)
    assert t.calls() == ["bar:SetSizeX 1650", "panel:CalculateInternalSize"], t.calls()
    assert t.g.nFrameHandlers() == base


def test_other_ui_updates_do_nothing():
    t = Tree()
    base = t.g.nFrameHandlers()
    t.g.Events.SystemUpdateUI(t.g.SystemUpdateUIType.Other)
    t.g.frames(3)
    assert t.calls() == [] and t.g.nFrameHandlers() == base


def test_the_tech_tree_compiles_as_lua_51():
    lupa51.LuaRuntime().execute("return function() %s end" % LUA.read_text(encoding="utf-8"))
