-------------------------------------------------
-- UIScalePanel: the interface size, chosen in a game (VP64).
--
-- VP64 scales the interface for high-resolution screens (64bit/research/05-graphics-composition/plan-ui-scale-option.md).
-- The sizes offered are the ones the player ticked when installing VP64 (VP64Options.ini [Interface]); the proxy answers
-- them through its Lua table VP64UIScale (GetChoices, Get, Set). A choice changes the interface at once and is saved
-- for the next start. This add-in puts an "Interface Size" entry in the top-right "additional information" menu (both
-- UIs) that opens a small panel listing Off and the offered sizes; a size that does not fit the game window is greyed,
-- with a tooltip naming the screen height it needs. Without VP64 (no VP64UIScale) or with no size offered there is no
-- entry and the panel never shows. EUI's Options screen (Interface tab) has the same choice as a pulldown.
-------------------------------------------------
include("InstanceManager")

local Scale = VP64UIScale   -- the proxy's table (nil without VP64)
local MIN_ROWS = 768         -- the layout the game needs: a size fits when 768 x size <= the window's height
local L = Locale.ConvertTextKey

local g_sizes = InstanceManager:new("SizeInstance", "SizeButton", Controls.SizeStack)
local g_status = ""

-- "1.25x", "1.5x", "2x"
local function SizeText(percent)
	local s = string.format("%.2f", percent / 100)
	s = s:gsub("0+$", "")
	s = s:gsub("%.$", "")
	return s .. "x"
end

-- Off first, then the offered sizes, smallest first.
local function Choices()
	local t = { { index = 0, percent = 0, fits = true } }
	for _, c in ipairs(Scale.GetChoices()) do
		table.insert(t, c)
	end
	return t
end

local Refresh

local function Pick(index)
	local ok, why = Scale.Set(index)
	if not ok then
		g_status = L("TXT_KEY_VP64_UISCALE_REFUSED", why or "")
	elseif why then
		g_status = L("TXT_KEY_VP64_UISCALE_NOT_SAVED", why)
	else
		g_status = ""
	end
	Refresh()
end

Refresh = function()
	g_sizes:ResetInstances()
	local current = Scale.Get()
	for _, c in ipairs(Choices()) do
		local inst = g_sizes:GetInstance()
		inst.SizeName:SetText(c.index == 0 and L("TXT_KEY_VP64_UISCALE_OFF") or SizeText(c.percent))
		inst.SelectedFrame:SetHide(c.index ~= current)
		inst.SizeButton:SetDisabled(not c.fits)
		if c.fits then
			inst.SizeButton:SetToolTipString(nil)
		else
			inst.SizeButton:SetToolTipString(L("TXT_KEY_VP64_UISCALE_TOO_TALL_TT", math.ceil(MIN_ROWS * c.percent / 100)))
		end
		local index = c.index
		inst.SizeButton:RegisterCallback(Mouse.eLClick, function() Pick(index) end)
	end
	Controls.SizeStack:CalculateSize()
	Controls.SizeStack:ReprocessAnchoring()
	Controls.Status:SetText(g_status)
end

local function Open()
	g_status = ""
	Refresh()
	Controls.MainPanel:SetHide(false)
end

local function Close()
	Controls.MainPanel:SetHide(true)
end

Controls.CloseButton:RegisterCallback(Mouse.eLClick, Close)

ContextPtr:SetInputHandler(function(uiMsg, wParam)
	if uiMsg == KeyEvents.KeyDown and wParam == Keys.VK_ESCAPE and not Controls.MainPanel:IsHidden() then
		Close()
		return true
	end
	return false
end)

-- The window's height can change while the panel is open (a resize, or the size just chosen): greyed sizes follow.
Events.SystemUpdateUI.Add(function(eType)
	if eType == SystemUpdateUIType.ScreenResize and not Controls.MainPanel:IsHidden() then
		Refresh()
	end
end)

Controls.MainPanel:SetHide(true)
if Scale and #Scale.GetChoices() > 0 then
	LuaEvents.AdditionalInformationDropdownGatherEntries.Add(function(entries)
		table.insert(entries, { text = L("TXT_KEY_VP64_UISCALE_TITLE"), call = Open })
	end)
	LuaEvents.RequestRefreshAdditionalInformationDropdownEntries()
end
