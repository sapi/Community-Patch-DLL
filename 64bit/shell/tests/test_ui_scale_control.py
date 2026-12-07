"""UI scale option (research/05-graphics-composition/plan-ui-scale-option.md stage 5): the in-game controls that call the
proxy's VP64UIScale table (proxy/src/proxy_uiscale_lua.cpp).

- A: EUI's Options screen, `UI_bc1/Options/OptionsMenu.lua` / `.xml`, a pulldown in the Interface tab. The chunk the
  change added is cut out of the file by its first and last lines and run in Lua 5.1 (lupa) with stand-in controls and
  a stand-in VP64UIScale (the rest needs the game).
- C, a panel opened from the top-right "additional information" menu, was built and then dropped (the owner,
  2026-12-06: the Options screen is enough).

Checks: without VP64UIScale (or with no size offered) no pulldown; only Off and the offered sizes listed, smallest first;
the size in force marked; a size that does not fit greyed with the height it needs; a pick calls Set and shows a refusal
or an unsaved change; the front end hides it; the XML has the pulldown in the Interface tab; the text keys exist; the
Community Patch's modinfo lists the text file with its md5. Not `python -I` (lupa may be in the user site).
"""
import hashlib
import re
import xml.etree.ElementTree as ET

import lupa.lua51 as lupa51  # no importorskip: a missing lupa is a failure

import shellrun

ROOT = shellrun.REPO.parent
CP = ROOT / "(1) Community Patch"
TEXT = CP / "Database Changes" / "Text" / "en_US" / "UI" / "CoreNewUIText.xml"
MODINFO = CP / "(1) Community Patch (v 152).modinfo"
EUI_LUA = ROOT / "UI_bc1" / "Options" / "OptionsMenu.lua"
EUI_XML = ROOT / "UI_bc1" / "Options" / "OptionsMenu.xml"

STUBS = r"""
calls = {}
local function rec(s) table.insert(calls, s) end
function clear() for i = #calls, 1, -1 do calls[i] = nil end end
Mouse = { eLClick = 1 }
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


def test_eui_interface_tab_keeps_the_clock_above_accept():
    """Task 31 (live run 3): the pulldown went into the right-hand stack of the Interface tab and pushed its last item, EUI's
    ClockCheckbox ("12:34"), under the Accept button. Measured live in game (Task 31 report): with the stack's padding of 8
    the pulldown and its gap push the clock 19 layout pixels past Accept's top; the same stack with a padding of 5 ends
    above Accept (by about as much as the stock stack did), and in the front end, where the pulldown is hidden, higher
    still. The layout is in layout pixels, so it is the same at 1x, 1.5x and 2x. The pulldown stays where it was."""
    root = ET.parse(EUI_XML).getroot()
    panel = next(e for e in root.iter("Container") if e.get("ID") == "IFacePanel")
    stacks = [st for st in panel.findall("Stack") if any(c.get("ID") == "VP64UIScalePull" for c in st)]
    assert len(stacks) == 1
    stack = stacks[0]
    assert stack.get("Padding") == "5", stack.attrib
    assert stack.get("Offset") == "110,50" and stack.get("Anchor") == "R,T", stack.attrib   # where EUI put it
    ids = [c.get("ID") for c in stack]
    assert ids.index("BindMousePull") + 1 == ids.index("VP64UIScalePull")
    assert any(c.get("ID") == "ClockCheckbox" for c in stack[-1].iter("CheckBox")), "the clock is still the last item"


# ---- text and the mod's file list -----------------------------------------------------------------------------------
def test_the_text_keys_exist():
    root = ET.parse(TEXT).getroot()
    tags = {r.get("Tag"): r.findtext("Text") for r in root.iter("Row")}
    used = set(re.findall(r"TXT_KEY_VP64_\w+", eui_chunk() + EUI_XML.read_text(encoding="utf-8")))
    assert used and used <= set(tags), used - set(tags)
    assert "{1_Rows}" in tags["TXT_KEY_VP64_UISCALE_TOO_TALL_TT"] and "{1_Reason}" in tags["TXT_KEY_VP64_UISCALE_REFUSED"]


def test_the_modinfo_lists_the_text_and_no_panel():
    text = MODINFO.read_text(encoding="utf-8")
    rel = TEXT.relative_to(CP).as_posix()
    md5 = hashlib.md5(TEXT.read_bytes()).hexdigest().upper()
    assert '<File md5="%s" import="0">%s</File>' % (md5, rel) in text, rel
    assert "UIScalePanel" not in text   # the dropped panel (C) left nothing behind


def test_the_files_compile_as_lua_51():
    lupa51.LuaRuntime().execute("return function() %s end" % EUI_LUA.read_text(encoding="utf-8"))
