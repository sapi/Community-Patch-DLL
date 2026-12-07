"""UI scaling (research/05-graphics-composition/idea-ui-scaling.md, section 6): screens that size themselves from
UIManager:GetScreenSizeVal() at load redo that sizing on the frame after a SystemUpdateUI ScreenResize (UIScaleWatch.lua
fires one once the scaled layout size is written; a window resize or a scale change from the Options does the same).

As in test_eui_techtree_resize.py, the production code is run, not a copy: the chunks are cut out of the Lua files by
their first and last lines and run in Lua 5.1 (lupa) with stand-in controls and events, the engine's re-layout running
after the event's handlers. Checks:
- ChoosePantheonPopup: loaded at 2160 high the scroll panel is its XML height + 1140 (and the bottom panel likewise);
  after a ScreenResize to 1080 nothing changes until the next frame, which sets XML + 60, once; back to 2160 it is
  + 1140 again (from the XML size, not cumulative); two ScreenResizes before a frame fit once; another SystemUpdateUI
  type does nothing; the frame handler removes itself;
- EUI's CityView ((3a) and UI_bc1): the left stack height follows the new screen height, and the selection list is
  resized to it on the next frame when the city screen is shown (only the cached height when hidden);
- the three new CP overrides of the Expansion2 popups and the two VP trade popups fit like the pantheon popup;
- every changed or new Lua file compiles as Lua 5.1, and its modinfo md5 (CP, VP, (3a)) is the file's.
Not `python -I` (lupa may be in the user site).
"""
import hashlib
import re
import xml.etree.ElementTree as ET

import pytest

import lupa.lua51 as lupa51  # no importorskip: a missing lupa is a failure

import shellrun

ROOT = shellrun.REPO.parent
CP = ROOT / "(1) Community Patch"
VP = ROOT / "(2) Vox Populi"
EUI = ROOT / "(3a) VP - EUI Compatibility Files"

CHANGED = [
    CP / "Core Files/Overrides/ChoosePantheonPopup.lua",
    CP / "Core Files/Overrides/ChooseAdmiralNewPort.lua",
    CP / "Core Files/Overrides/ChooseArchaeologyPopup.lua",
    CP / "Core Files/Overrides/ChooseIdeologyPopup.lua",
    CP / "Core Files/Overrides/LeagueOverview.lua",
    CP / "Core Files/Overrides/MPList.lua",
    CP / "Core Files/Overrides/MPTurnPanel.lua",
    CP / "Core Files/New UI/WorkerPlanner.lua",
    CP / "LUA/CityView.lua",
    CP / "LUA/DiploList.lua",
    CP / "LUA/NotificationPanel.lua",
    CP / "LUA/ProductionPopup.lua",
    VP / "Core Files/Overrides/ChooseInternationalTradeRoutePopup.lua",
    VP / "Core Files/Overrides/ChooseTradeUnitNewHome.lua",
    VP / "Core Files/Overrides/CivilopediaScreen.lua",
    VP / "Core Files/Overrides/LeagueOverview.lua",
    VP / "LUA/DiploList.lua",
    VP / "LUA/NotificationPanel.lua",
    EUI / "LUA/CityView.lua",
    EUI / "LUA/NotificationPanel.lua",
    EUI / "LUA/UnitPanel.lua",
    EUI / "ImprovedTopPanel/TopPanel.lua",
    ROOT / "UI_bc1/CityView/CityView.lua",
    ROOT / "UI_bc1/NotificationPanel/NotificationPanel.lua",
    ROOT / "UI_bc1/UnitPanel/UnitPanel.lua",
    ROOT / "UI_bc1/TopPanel/TopPanel.lua",
]
NEW_XML = [CP / "Core Files/Overrides" / (n + ".xml") for n in
           ("ChooseAdmiralNewPort", "ChooseArchaeologyPopup", "ChooseIdeologyPopup")]
MODINFO = {
    CP: CP / "(1) Community Patch (v 152).modinfo",
    VP: VP / "(2) Vox Populi (v 17).modinfo",
    EUI: EUI / "(3a) VP - EUI Compatibility Files (v 1).modinfo",
}


def chunk(path, first, last):
    """The production lines from the one starting with `first` to the next line equal to `last` (inclusive)."""
    lines = path.read_text(encoding="utf-8").replace("\r\n", "\n").split("\n")
    starts = [i for i, ln in enumerate(lines) if ln.startswith(first)]
    assert len(starts) == 1, (path.name, first, starts)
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
-- the engine's re-layout of a ScreenResize: after the event's handlers (sizes set from Lua stay as they are)
local dispatch = getmetatable(Events.SystemUpdateUI).__call
setmetatable(Events.SystemUpdateUI, { __call = function(self, t, ...)
    dispatch(self, t, ...)
    if t == SystemUpdateUIType.ScreenResize then rec("engine re-layout") end
end })
-- a stand-in control: sizes and offsets kept, the setters recorded, any other method recorded and ignored
function control(name, x, y)
    local c = { name = name, x = x or 0, y = y or 0, ox = 0, oy = 0, hidden = false }
    function c:SetSizeY(v) self.y = v; rec(self.name .. ":SetSizeY " .. v) end
    function c:SetSizeX(v) self.x = v; rec(self.name .. ":SetSizeX " .. v) end
    function c:SetSizeVal(a, b) self.x, self.y = a, b; rec(self.name .. ":SetSizeVal " .. a .. "," .. b) end
    function c:GetSizeY() return self.y end
    function c:GetSizeX() return self.x end
    function c:GetSizeVal() return self.x, self.y end
    function c:GetOffsetY() return self.oy end
    function c:IsHidden() return self.hidden end
    function c:SetHide(v) self.hidden = v end
    return setmetatable(c, { __index = function(t, k) return function(self) rec(t.name .. ":" .. k) end end })
end
Controls = setmetatable({}, { __index = function(t, k) local c = control(k) rawset(t, k, c) return c end })
ContextPtr = { hidden = false }
function ContextPtr:IsHidden() return self.hidden end
math_max, math_min = math.max, math.min
function frames(n) for i = 1, n do Events.LocalMachineAppUpdate() end end
function resize(w, h) W, H = w, h; Events.SystemUpdateUI(SystemUpdateUIType.ScreenResize) end
function nFrameHandlers() return #Events.LocalMachineAppUpdate.handlers end
function clear() for i = #calls, 1, -1 do calls[i] = nil end end
"""


class Screen:
    def __init__(self, setup, code):
        self.rt = lupa51.LuaRuntime(unpack_returned_tuples=True)
        self.rt.execute(STUBS)
        self.rt.execute(setup)
        self.rt.execute(code)
        self.g = self.rt.globals()

    def calls(self):
        return list(self.g.calls.values())

    def clear(self):
        self.g.clear()

    def resize(self, h):
        self.g.resize(self.g.W, h)


def xml_size_y(xml, ID):
    found = [e for e in ET.parse(xml).getroot().iter() if e.get("ID") == ID]
    assert len(found) == 1, (xml.name, ID)
    return int(found[0].get("Size").split(",")[1])


# ---------------------------------------------------------------------------------------------- ChoosePantheonPopup
PANTHEON = CP / "Core Files/Overrides/ChoosePantheonPopup.lua"
PANTHEON_XML = PANTHEON.with_suffix(".xml")


def pantheon():
    sp, bp = xml_size_y(PANTHEON_XML, "ItemScrollPanel"), xml_size_y(PANTHEON_XML, "BottomPanel")
    setup = 'Controls.ItemScrollPanel = control("panel", 418, %d); Controls.BottomPanel = control("bottom", 510, %d)' % (sp, bp)
    return Screen(setup, chunk(PANTHEON, "-- Resize the UI to fit the screen", "end);"))


def test_pantheon_xml_sizes():
    assert xml_size_y(PANTHEON_XML, "ItemScrollPanel") == 822 and xml_size_y(PANTHEON_XML, "BottomPanel") == 963


def test_pantheon_fitted_at_load_then_on_the_frame_after_a_screen_resize():
    s = pantheon()
    panel, bottom = s.g.Controls.ItemScrollPanel, s.g.Controls.BottomPanel
    assert (panel.y, bottom.y) == (822 + 1140, 963 + 1140)          # load at 2160: unchanged behaviour
    base = s.g.nFrameHandlers()
    s.clear()
    s.resize(1080)
    assert s.calls() == ["engine re-layout"] and (panel.y, bottom.y) == (822 + 1140, 963 + 1140)
    assert s.g.nFrameHandlers() == base + 1
    s.clear()
    s.g.frames(1)                                                    # the next frame: the fit, once
    assert s.calls() == ["panel:SetSizeY 882", "panel:CalculateInternalSize", "panel:ReprocessAnchoring",
                         "bottom:SetSizeY 1023", "bottom:ReprocessAnchoring"], s.calls()
    assert s.g.nFrameHandlers() == base
    s.clear()
    s.g.frames(20)
    assert s.calls() == []
    s.resize(2160)
    s.g.frames(1)
    assert (panel.y, bottom.y) == (822 + 1140, 963 + 1140)          # from the XML size, not cumulative


def test_pantheon_two_resizes_before_a_frame_fit_once():
    s = pantheon()
    base = s.g.nFrameHandlers()
    s.resize(1440)
    s.resize(1080)
    assert s.g.nFrameHandlers() == base + 1
    s.clear()
    s.g.frames(3)
    assert [c for c in s.calls() if "SetSizeY" in c] == ["panel:SetSizeY 882", "bottom:SetSizeY 1023"], s.calls()
    assert s.g.nFrameHandlers() == base


def test_pantheon_other_ui_updates_do_nothing():
    s = pantheon()
    base = s.g.nFrameHandlers()
    s.clear()
    s.g.H = 1080
    s.g.Events.SystemUpdateUI(s.g.SystemUpdateUIType.Other)
    s.g.frames(3)
    assert s.calls() == [] and s.g.nFrameHandlers() == base


# ------------------------------------------------------------ the popups sized like ChooseTradeUnitNewHome (SetSizeVal)
POPUPS = [
    (CP / "Core Files/Overrides/ChooseAdmiralNewPort.lua", CP / "Core Files/Overrides/ChooseAdmiralNewPort.xml"),
    (CP / "Core Files/Overrides/ChooseArchaeologyPopup.lua", CP / "Core Files/Overrides/ChooseArchaeologyPopup.xml"),
    (CP / "Core Files/Overrides/ChooseIdeologyPopup.lua", CP / "Core Files/Overrides/ChooseIdeologyPopup.xml"),
    (VP / "Core Files/Overrides/ChooseInternationalTradeRoutePopup.lua",
     VP / "Core Files/Overrides/ChooseInternationalTradeRoutePopup.xml"),
    (VP / "Core Files/Overrides/ChooseTradeUnitNewHome.lua", VP / "Core Files/Overrides/ChooseTradeUnitNewHome.xml"),
]


@pytest.mark.parametrize("lua,xml", POPUPS, ids=[p[0].stem for p in POPUPS])
def test_popup_fitted_on_the_frame_after_a_screen_resize(lua, xml):
    sp, bp = xml_size_y(xml, "ItemScrollPanel"), xml_size_y(xml, "BottomPanel")
    s = Screen('Controls.ItemScrollPanel = control("panel", 400, %d); Controls.BottomPanel = control("bottom", 500, %d)'
               % (sp, bp), chunk(lua, "-- Original UI designed at 1050px", "end);"))
    panel, bottom = s.g.Controls.ItemScrollPanel, s.g.Controls.BottomPanel
    assert (panel.x, panel.y, bottom.x, bottom.y) == (400, sp + 1140, 500, bp + 1140)
    s.resize(1080)
    assert (panel.y, bottom.y) == (sp + 1140, bp + 1140)
    s.g.frames(1)
    assert (panel.x, panel.y, bottom.x, bottom.y) == (400, sp + 60, 500, bp + 60)
    s.resize(2160)
    s.g.frames(2)
    assert (panel.y, bottom.y) == (sp + 1140, bp + 1140)


# ----------------------------------------------------------------------------------------------------- EUI CityView
EUI_CITYVIEWS = [EUI / "LUA/CityView.lua", ROOT / "UI_bc1/CityView/CityView.lua"]


def cityview(path, hidden):
    setup = """
ContextPtr.hidden = %s
Controls.CityInfoBG = control("info", 300, 386); Controls.CityInfoBG.oy = 160
Controls.QueueStack = control("queue", 300, 76)
Controls.SelectionStacks = control("stacks", 300, 5000)
""" % ("true" if hidden else "false")
    code = "\n".join([
        chunk(path, "local g_screenHeight, g_leftStackHeigth", "FitToScreen()"),
        chunk(path, "local function ResizeProdQueue()", "end"),
        chunk(path, "local function ResizeRightStack()", "end"),
        chunk(path, "local function OnScreenResizeDone()", "end )"),
        "function leftStackHeight() return g_leftStackHeigth end",
        "function screenHeight() return g_screenHeight end",
        "Resize = ResizeProdQueue",
    ])
    return Screen(setup, code)


@pytest.mark.parametrize("path", EUI_CITYVIEWS, ids=["3a", "UI_bc1"])
def test_eui_cityview_left_stack_follows_the_screen_height(path):
    s = cityview(path, hidden=False)
    assert s.g.screenHeight() == 2160 and s.g.leftStackHeight() == 2160 - 40 - 160 - 386
    s.g.Resize()
    sel = s.g.Controls.SelectionScrollPanel
    assert sel.y == 2160 - 40 - 160 - 386 - 76                       # the room above the info box, less the queue
    s.resize(1080)
    assert s.g.leftStackHeight() == 2160 - 40 - 160 - 386 and sel.y == 2160 - 40 - 160 - 386 - 76
    s.g.frames(1)
    assert s.g.screenHeight() == 1080 and s.g.leftStackHeight() == 1080 - 40 - 160 - 386
    assert sel.y == 1080 - 40 - 160 - 386 - 76, sel.y                 # resized on the next frame, shown
    assert s.g.Controls.RightScrollPanel.y == min(1080 - 38, 85)      # the right stack too (empty here)


@pytest.mark.parametrize("path", EUI_CITYVIEWS, ids=["3a", "UI_bc1"])
def test_eui_cityview_hidden_only_caches_the_height(path):
    s = cityview(path, hidden=True)
    s.resize(1080)
    s.clear()
    s.g.frames(1)
    assert s.g.leftStackHeight() == 1080 - 40 - 160 - 386
    assert not [c for c in s.calls() if "SetSizeY" in c], s.calls()  # laid out when the city screen next shows


# ---------------------------------------------------------------------------------------------- compile and modinfo
@pytest.mark.parametrize("path", CHANGED, ids=[str(p.relative_to(ROOT)) for p in CHANGED])
def test_the_changed_files_compile_as_lua_51(path):
    rt = lupa51.LuaRuntime()
    err = rt.eval("function(s, n) local f, e = loadstring(s, n) return e end")(path.read_text(encoding="utf-8"), path.name)
    assert err is None, err


@pytest.mark.parametrize("path", [p for p in CHANGED + NEW_XML if p.is_relative_to(CP) or p.is_relative_to(VP)
                                  or p.is_relative_to(EUI)], ids=lambda p: str(p.relative_to(ROOT)))
def test_the_modinfo_md5_is_the_files(path):
    mod = next(m for m in MODINFO if path.is_relative_to(m))
    rel = path.relative_to(mod).as_posix()
    md5 = hashlib.md5(path.read_bytes()).hexdigest().upper()
    mi = MODINFO[mod].read_text(encoding="utf-8-sig")
    assert re.search(r'<File md5="%s" import="[01]">%s</File>' % (md5, re.escape(rel)), mi), (rel, md5)


def test_the_new_overrides_are_imported():
    mi = MODINFO[CP].read_text(encoding="utf-8-sig")
    for n in ("ChooseAdmiralNewPort", "ChooseArchaeologyPopup", "ChooseIdeologyPopup"):
        for ext in ("lua", "xml"):
            assert len(re.findall(r'import="1">Core Files/Overrides/%s\.%s</File>' % (n, ext), mi)) == 1, (n, ext)
