"""UI scale option (research/05-graphics-composition/plan-ui-scale-option.md stage 5): the in-game controls that call the
proxy's VP64UIScale table (proxy/src/proxy_uiscale_lua.cpp).

- C: `(1) Community Patch/Core Files/New UI/UIScalePanel.lua` / `.xml`, an InGameUIAddin that adds an "Interface Size"
  entry to the "additional information" menu and opens a small panel. The whole file is run in Lua 5.1 (lupa) with
  stand-in controls, events and a stand-in VP64UIScale.
- A: EUI's Options screen, `UI_bc1/Options/OptionsMenu.lua` / `.xml`, a pulldown in the Interface tab. The chunk the
  change added is cut out of the file by its first and last lines and run the same way (the rest needs the game).

Checks: without VP64UIScale (or with no size offered) no entry and no pulldown; only Off and the offered sizes listed,
smallest first; the size in force marked; a size that does not fit greyed with the height it needs; a pick calls Set and
shows a refusal or an unsaved change; Esc and Close; a ScreenResize while open refreshes; the front end hides A; the XML
has the controls the Lua names; the text keys exist; the Community Patch's modinfo lists the files with their md5 and the
add-in. Not `python -I` (lupa may be in the user site).
"""
import hashlib
import re
import xml.etree.ElementTree as ET

import lupa.lua51 as lupa51  # no importorskip: a missing lupa is a failure

import shellrun

ROOT = shellrun.REPO.parent
CP = ROOT / "(1) Community Patch"
PANEL_LUA = CP / "Core Files" / "New UI" / "UIScalePanel.lua"
PANEL_XML = CP / "Core Files" / "New UI" / "UIScalePanel.xml"
TEXT = CP / "Database Changes" / "Text" / "en_US" / "UI" / "CoreNewUIText.xml"
MODINFO = CP / "(1) Community Patch (v 152).modinfo"
EUI_LUA = ROOT / "UI_bc1" / "Options" / "OptionsMenu.lua"
EUI_XML = ROOT / "UI_bc1" / "Options" / "OptionsMenu.xml"

STUBS = r"""
calls = {}
local function rec(s) table.insert(calls, s) end
function clear() for i = #calls, 1, -1 do calls[i] = nil end end
local function event()
    local e = { handlers = {} }
    e.Add = function(f) table.insert(e.handlers, f) end
    setmetatable(e, { __call = function(self, ...) for _, h in ipairs(self.handlers) do h(...) end end })
    return e
end
function include() end
Mouse = { eLClick = 1 }
KeyEvents = { KeyDown = 256 }
Keys = { VK_ESCAPE = 27, VK_RETURN = 13 }
SystemUpdateUIType = { ScreenResize = 7, Other = 1 }
Events = { SystemUpdateUI = event() }
refreshes = 0
LuaEvents = { AdditionalInformationDropdownGatherEntries = event(),
              RequestRefreshAdditionalInformationDropdownEntries = function() refreshes = refreshes + 1 end }
Locale = { ConvertTextKey = function(key, ...)
    local a = { ... }
    for i = 1, #a do a[i] = tostring(a[i]) end
    return #a > 0 and (key .. "(" .. table.concat(a, ",") .. ")") or key
end }
string_format, table_insert = string.format, table.insert

function control(name)
    local c = { name = name, hidden = false, disabled = false }
    function c:SetHide(v) self.hidden = v end
    function c:IsHidden() return self.hidden end
    function c:SetText(v) self.text = v end
    function c:LocalizeAndSetText(v) self.text = v end
    function c:SetDisabled(v) self.disabled = v end
    function c:SetToolTipString(v) self.tip = v end
    function c:SetVoid1(v) self.void1 = v end
    function c:RegisterCallback(m, f) self.click = f end
    function c:CalculateSize() end
    function c:ReprocessAnchoring() end
    return c
end

-- InstanceManager (the game's InstanceManager.lua): one table of controls per instance
InstanceManager = {}
function InstanceManager:new(name, root, parent)
    local m = { list = {} }
    function m:ResetInstances() self.list = {} end
    function m:GetInstance()
        local i = { SizeButton = control("SizeButton"), SizeName = control("SizeName"), SelectedFrame = control("SelectedFrame") }
        table.insert(self.list, i)
        return i
    end
    return m
end

-- A PullDown: entries built from the InstanceOne instance
function pulldown(name)
    local p = control(name)
    p.entries = {}
    p.button = control(name .. ".Button")
    function p:ClearEntries() self.entries = {} end
    function p:BuildEntry(inst, t) t.Button = control("entry"); table.insert(self.entries, t) end
    function p:CalculateInternals() rec(name .. ":CalculateInternals") end
    function p:GetButton() return self.button end
    function p:RegisterSelectionCallback(f) self.select = f end
    return p
end

ContextPtr = { SetInputHandler = function(self, f) input = f end }

-- the proxy's table, driven by the test
function scale(choices, current)
    local s = { choices = choices, current = current, sets = {}, answer = nil }
    s.GetChoices = function()
        local t = {}
        for i, c in ipairs(s.choices) do t[i] = { index = c.index, percent = c.percent, fits = c.fits } end
        return t
    end
    s.Get = function() return s.current end
    s.Set = function(i)
        table.insert(s.sets, i)
        if s.answer then return s.answer[1], s.answer[2] end
        s.current = i
        return true
    end
    return s
end
TWO = { { index = 2, percent = 150, fits = true }, { index = 3, percent = 200, fits = false } }
"""


def runtime():
    rt = lupa51.LuaRuntime(unpack_returned_tuples=True)
    rt.execute(STUBS)
    return rt


def lua_list(t):
    return [t[i] for i in range(1, len(t) + 1)]


def make(choices="TWO", current=3, has_table=True):
    """The panel with a global accessor of its InstanceManager's list (the file's g_sizes is local)."""
    rt = runtime()
    g = rt.globals()
    rt.execute('Controls = { SizeStack = control("SizeStack"), Status = control("Status"), '
               'MainPanel = control("MainPanel"), CloseButton = control("CloseButton") }')
    if has_table:
        g.VP64UIScale = rt.eval("scale")(rt.eval(choices) if isinstance(choices, str) else rt.table(), current)
    # every InstanceManager made by the file is kept, so the test can read the listed sizes
    rt.execute("local new = InstanceManager.new; managers = {}; "
               "function InstanceManager:new(...) local m = new(self, ...); table.insert(managers, m); return m end; "
               "__sizes = function() return managers[1].list end")
    rt.execute(PANEL_LUA.read_text(encoding="utf-8"))

    class P:
        pass
    p = P()
    p.rt, p.g = rt, g
    p.entries = lambda: (lambda e: (g.LuaEvents.AdditionalInformationDropdownGatherEntries(e), lua_list(e))[1])(rt.table())
    return p


def sizes(p):
    return [(i.SizeName.text, i.SelectedFrame.hidden is False, i.SizeButton.disabled, i.SizeButton.tip)
            for i in lua_list(p.rt.eval("__sizes")())]


def test_panel_without_vp64_has_no_entry():
    p = make(has_table=False)
    assert p.entries() == [] and p.g.refreshes == 0 and p.g.Controls.MainPanel.hidden is True


def test_panel_with_no_size_offered_has_no_entry():
    p = make(choices=None)
    assert p.entries() == [] and p.g.refreshes == 0


def test_panel_lists_off_and_the_offered_sizes():
    p = make()
    assert p.g.refreshes == 1
    es = p.entries()
    assert len(es) == 1 and es[0].text == "TXT_KEY_VP64_UISCALE_TITLE"
    assert p.g.Controls.MainPanel.hidden is True
    es[0].call()
    assert p.g.Controls.MainPanel.hidden is False
    assert sizes(p) == [("TXT_KEY_VP64_UISCALE_OFF", False, False, None),
                        ("1.5x", False, False, None),
                        ("2x", True, True, "TXT_KEY_VP64_UISCALE_TOO_TALL_TT(1536)")]
    assert p.g.Controls.Status.text == ""


def test_panel_size_text():
    p = make(choices="{ { index = 1, percent = 125, fits = true }, { index = 4, percent = 250, fits = true }, "
                     "{ index = 5, percent = 300, fits = true } }", current=0)
    p.entries()[0].call()
    assert [s[0] for s in sizes(p)] == ["TXT_KEY_VP64_UISCALE_OFF", "1.25x", "2.5x", "3x"]
    assert [s[1] for s in sizes(p)] == [True, False, False, False]


def test_panel_pick_calls_set_and_shows_the_answer():
    p = make()
    p.entries()[0].call()
    lua_list(p.rt.eval("__sizes")())[1].SizeButton.click()   # 1.5x
    s = p.g.VP64UIScale
    assert lua_list(s.sets) == [2] and s.current == 2
    assert [x[1] for x in sizes(p)] == [False, True, False] and p.g.Controls.Status.text == ""
    s.answer = p.rt.eval("{ false, 'the size was not chosen at the install' }")
    lua_list(p.rt.eval("__sizes")())[0].SizeButton.click()   # Off, refused
    assert lua_list(s.sets) == [2, 0] and s.current == 2
    assert p.g.Controls.Status.text == "TXT_KEY_VP64_UISCALE_REFUSED(the size was not chosen at the install)"
    s.answer = p.rt.eval("{ true, 'the options file could not be written' }")
    lua_list(p.rt.eval("__sizes")())[0].SizeButton.click()
    assert p.g.Controls.Status.text == "TXT_KEY_VP64_UISCALE_NOT_SAVED(the options file could not be written)"
    p.entries()[0].call()   # opened again: the note is gone
    assert p.g.Controls.Status.text == ""


def test_panel_escape_and_close():
    p = make()
    g = p.g
    assert g.input(g.KeyEvents.KeyDown, g.Keys.VK_ESCAPE) is False   # hidden: not ours
    p.entries()[0].call()
    assert g.input(g.KeyEvents.KeyDown, g.Keys.VK_RETURN) is False and g.Controls.MainPanel.hidden is False
    assert g.input(g.KeyEvents.KeyDown, g.Keys.VK_ESCAPE) is True and g.Controls.MainPanel.hidden is True
    p.entries()[0].call()
    g.Controls.CloseButton.click()
    assert g.Controls.MainPanel.hidden is True


def test_panel_refreshes_on_a_screen_resize_while_open():
    p = make()
    g = p.g
    g.Events.SystemUpdateUI(g.SystemUpdateUIType.ScreenResize)   # closed: nothing
    assert sizes(p) == []
    p.entries()[0].call()
    g.VP64UIScale.choices[2].fits = True                          # the window grew
    g.Events.SystemUpdateUI(g.SystemUpdateUIType.Other)
    assert sizes(p)[2][2] is True
    g.Events.SystemUpdateUI(g.SystemUpdateUIType.ScreenResize)
    assert sizes(p)[2] == ("2x", True, False, None)


def test_panel_xml_has_the_controls_the_lua_names():
    root = ET.parse(PANEL_XML).getroot()
    assert root.tag == "Context"
    ids = {e.get("ID") for e in root.iter() if e.get("ID")}
    assert {"MainPanel", "SizeStack", "Status", "CloseButton", "SizeButton", "SizeName", "SelectedFrame"} <= ids
    inst = [e for e in root.iter("Instance") if e.get("Name") == "SizeInstance"]
    assert len(inst) == 1 and {e.get("ID") for e in inst[0].iter() if e.get("ID")} == {"SizeButton", "SelectedFrame", "SizeName"}
    assert next(root.iter("Box")).get("ID") == "MainPanel" and next(root.iter("Box")).get("Hidden") == "1"


# ---- A: EUI's Options screen ----------------------------------------------------------------------------------------
def eui_chunk():
    lines = EUI_LUA.read_text(encoding="utf-8").replace("\r\n", "\n").split("\n")
    s = [i for i, ln in enumerate(lines) if ln == "local VP64UIScale = VP64UIScale"]
    assert len(s) == 1
    e = next(i for i in range(s[0], len(lines)) if lines[i] == "end )")
    return "\n".join(lines[s[0]:e + 1])


def eui(in_game=True, choices="TWO", current=3, has_table=True):
    rt = runtime()
    g = rt.globals()
    g.g_isInGame = in_game
    rt.execute('Controls = { VP64UIScalePull = pulldown("pull") }')
    if has_table:
        g.VP64UIScale = rt.eval("scale")(rt.eval(choices) if choices else rt.table(), current)
    rt.execute(eui_chunk() + "\nRefresh = VP64UIScaleRefresh\n")
    return rt, g


def entries(g):
    return [(t.Button.text, t.Button.void1, t.Button.disabled, t.Button.tip) for t in lua_list(g.Controls.VP64UIScalePull.entries)]


def test_eui_pulldown_hidden_in_the_front_end_and_without_vp64():
    for kw in (dict(in_game=False), dict(has_table=False), dict(choices=None)):
        rt, g = eui(**kw)
        g.Refresh()
        assert g.Controls.VP64UIScalePull.hidden is True and entries(g) == [], kw


def test_eui_pulldown_lists_off_and_the_offered_sizes():
    rt, g = eui()
    g.Refresh()
    pull = g.Controls.VP64UIScalePull
    assert pull.hidden is False
    assert entries(g) == [("TXT_KEY_VP64_UISCALE_OFF", 0, False, None), ("1.5x", 2, False, None),
                          ("2x", 3, True, "TXT_KEY_VP64_UISCALE_TOO_TALL_TT(1536)")]
    assert pull.button.text == "2x" and pull.button.tip == "TXT_KEY_VP64_UISCALE_HELP"


def test_eui_pick_calls_set_and_shows_the_answer():
    rt, g = eui()
    g.Refresh()
    pull, s = g.Controls.VP64UIScalePull, g.VP64UIScale
    pull.select(2)
    assert lua_list(s.sets) == [2] and pull.button.text == "1.5x" and pull.button.tip == "TXT_KEY_VP64_UISCALE_HELP"
    assert len(entries(g)) == 3   # rebuilt, not appended
    s.answer = rt.eval("{ false, 'no such size' }")
    pull.select(0)
    assert pull.button.text == "1.5x" and pull.button.tip == "TXT_KEY_VP64_UISCALE_REFUSED(no such size)"
    s.answer = rt.eval("{ true, 'not saved' }")
    pull.select(0)
    assert pull.button.tip == "TXT_KEY_VP64_UISCALE_NOT_SAVED(not saved)"


def test_eui_show_handler_refreshes_the_pulldown():
    text = EUI_LUA.read_text(encoding="utf-8").replace("\r\n", "\n")
    assert re.search(r"\n\t\t\tUpdateOptionsDisplay\(\);\n\t\t\tVP64UIScaleRefresh\(\);\n", text)
    assert text.index("local function VP64UIScaleRefresh(") < text.index("ContextPtr:SetShowHideHandler(")


def test_eui_xml_has_the_pulldown_in_the_interface_tab():
    root = ET.parse(EUI_XML).getroot()
    panels = [e for e in root.iter("Container") if e.get("ID") == "IFacePanel"]
    assert len(panels) == 1
    pulls = [e for e in panels[0].iter("PullDown") if e.get("ID") == "VP64UIScalePull"]
    assert len(pulls) == 1 and pulls[0].get("Hidden") == "1" and pulls[0].get("Style") == "GenericPullDown"


# ---- text and the mod's file list -----------------------------------------------------------------------------------
def test_the_text_keys_exist():
    root = ET.parse(TEXT).getroot()
    tags = {r.get("Tag"): r.findtext("Text") for r in root.iter("Row")}
    used = set(re.findall(r"TXT_KEY_VP64_\w+", PANEL_LUA.read_text(encoding="utf-8") + PANEL_XML.read_text(encoding="utf-8") +
                          eui_chunk() + EUI_XML.read_text(encoding="utf-8")))
    assert used and used <= set(tags), used - set(tags)
    assert "{1_Rows}" in tags["TXT_KEY_VP64_UISCALE_TOO_TALL_TT"] and "{1_Reason}" in tags["TXT_KEY_VP64_UISCALE_REFUSED"]


def test_the_modinfo_lists_the_panel():
    text = MODINFO.read_text(encoding="utf-8")
    for f in (PANEL_LUA, PANEL_XML, TEXT):
        rel = f.relative_to(CP).as_posix()
        md5 = hashlib.md5(f.read_bytes()).hexdigest().upper()
        assert '<File md5="%s" import="0">%s</File>' % (md5, rel) in text, rel
    assert '<EntryPoint type="InGameUIAddin" file="Core Files/New UI/UIScalePanel.xml">' in text


def test_the_files_compile_as_lua_51():
    lupa51.LuaRuntime().execute("return function() %s end" % PANEL_LUA.read_text(encoding="utf-8"))
    lupa51.LuaRuntime().execute("return function() %s end" % EUI_LUA.read_text(encoding="utf-8"))
