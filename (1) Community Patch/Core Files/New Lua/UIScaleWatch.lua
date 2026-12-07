-- UIScaleWatch: re-lays out the UI when the screen size the UI reports changes without a ScreenResize.
--
-- VP64's compositor (64bit/shell/composite, ini key ui_scale) scales the interface by writing a smaller layout size
-- into the engine (64bit/research/05-graphics-composition/idea-ui-scaling.md). The engine re-lays out its screens only
-- on ScreenResize, and the compositor has no Lua, so this add-in fires it once the reported size has differed from the
-- size of the last ScreenResize for a few frames. Without VP64 it does nothing: the engine's own size changes come with
-- their own ScreenResize, which is recorded here before the wait runs out.
--
-- It also tells VP64 when the game closes its load screen (Events.LoadScreenClose). The load screen lays itself out once,
-- at the size it finds, so VP64 keeps a new game's interface at the full size until then and scales it after (the proxy's
-- VP64UIScale.LoadScreenClosed). Without VP64, or with a VP64 that has no such function, nothing is done.

local WAIT_FRAMES = 10

local laidW, laidH = UIManager:GetScreenSizeVal()
local waited = 0

Events.SystemUpdateUI.Add(function(eType)
	if eType == SystemUpdateUIType.ScreenResize then
		laidW, laidH = UIManager:GetScreenSizeVal()
		waited = 0
	end
end)

Events.LocalMachineAppUpdate.Add(function()
	local w, h = UIManager:GetScreenSizeVal()
	if w == laidW and h == laidH then
		waited = 0
		return
	end
	waited = waited + 1
	if waited >= WAIT_FRAMES then
		waited = 0
		laidW, laidH = w, h
		print(string.format("UIScaleWatch: screen size now %dx%d without a ScreenResize; firing one", w, h))
		Events.SystemUpdateUI(SystemUpdateUIType.ScreenResize)
	end
end)

if VP64UIScale and VP64UIScale.LoadScreenClosed then
	Events.LoadScreenClose.Add(function()
		VP64UIScale.LoadScreenClosed()
	end)
end
