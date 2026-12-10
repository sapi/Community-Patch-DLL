# Idea: a resolution-independent (scaled) interface

Written 2026-12-05 from a design conversation with the owner. No ticket number yet, nothing built; Stage 0 (static
analysis) done the same day, section 6; the texture checks in section 7; Stages 1 and 2 (live, Windows) done the same
day, sections 6a and 6b; Stage 3 (the scissor hook) run live the same day, section 6c: it rules the scissor out; section 6d finds the real cause (an offscreen target and its blit) and a side effect of ScreenResize. It
records (1) why moving the UI out of the EXE is not needed for this goal, (2) the design that fits the patch's rules,
(3) what the existing notes already settle, (4) a probe plan in four stages, (5) what Stage 0 needed, (6) its results,
(6a) the Stage 1 results, (6b) the Stage 2 results, (6c) the Stage 3 results, (6d) the cause of the clipping, (7) the checks for later high-resolution textures, (8) the next steps, (9) fractional scales (supersampling, and linear-filtered 2x art) and (10) text at fractional scales. Marks: [C] confirmed by decompile or dump (cited from other notes), [L] verified live (cited), [I] inferred.
Addresses are DX11 VAs at ImageBase 0x400000 of build 4390913 unless stated.

## 1. The goal and why it narrows the problem

**Goal (the owner's):** redraw the interface so it does not become very small at high resolutions (1440p, 4K).

The first question asked was the broader one: what would it take to move UI rendering from the EXE into the patch,
reversing D80 (only the DLL and the world renderer move), D21/D30 (UI Lua in the EXE's VM) and D132 R3 (UI Lua runs
unmodified). Three levels were considered:

| Level | What moves | Verdict |
|---|---|---|
| 1. Drawing only | The EXE keeps Lua, XML/Controls layout and input; the patch replays the EXE's per-frame 2D draw list (`../02-exe-internals/message-queue-and-fixed-buffers.md` 2) instead of the EXE's UI pass | Possible but expensive: texture handle mapping, fonts, UI shaders, blend and sort order, the leader screen's 3D. Little gain if drawn in the server (lag, no memory win); the draw-list crash is already fixed by D235 |
| 2. UI framework, Lua stays in the EXE | Controls and layout in the patch | Not workable: every `Controls.X:Set*` call would cross IPC synchronously |
| 3. UI Lua VM and framework to the server | Everything UI | Reverses D80/D21/D132; a clean-room Forge-style UI engine, the EXE's Lua API (`UI`, `ContextPtr`, `Events`, `Locale`, `GameInfo`, `OptionsManager`, `PreGame`, `Network`, ...), mod VFS, input inversion, back-channels for saves, menus, audio and leader screens. Close to the pure port the README rules out. Gains: Lua locality (0.24-0.27 s/AI turn, `../03-dll-engine-boundary/proxy-design.md` 6) and the 82-109 MB Lua heap (`../04-memory-investigation/ownership-and-ceiling.md` 6) |

**Narrowed to scaling, none of that is needed.** Scaling is presentation only: the UI keeps running and drawing in
the EXE, unmodified; the patch only changes the size it lays out at and where its pixels land. The server is not
involved; the work is in the proxy and the compositor (`shell/composite/`) on the EXE's own D3D11 device, with no IPC
and no added latency. It is an `[Extras]` visual addition (D169, `CONTRIBUTING-extras.md`): off by default, no game
state, no save change.

## 2. The design: lay out small, draw offscreen, stretch

*Superseded in part 2026-12-05 by Stage 0 (section 6): the UI's own ortho projection is built from the same size, so
the EXE can draw the smaller layout magnified over the full back buffer by itself; steps 2-3 below (offscreen target
and stretch) are kept only as the fallback if Stage 1 shows the UI pass's viewport or scissors use layout pixels.*

Let s be the scale factor (2 at 4K gives the 1920x1080 layout):

1. **Virtual screen size for the UI.** Make the UI believe the screen is W/s x H/s (a data write, allowed by D4),
   without the 3D views, camera or picking seeing a wrong size.
2. **Redirect the UI list.** The compositor already inline-hooks `OMSetRenderTargets` on every deferred context and
   already recognises the UI list (context 0, binds the back buffer, no DSV, last in the frame;
   `insertion-point-and-frame-structure.md` 9.1). While it records, substitute an offscreen target of the virtual
   size; add `RSSetViewports` / `RSSetScissorRects` hooks (none today) to clamp viewport and scissors. Same idea as the
   existing `inlist` mode.
3. **Stretch back.** After the UI list executes, draw the offscreen target over the back buffer, alpha-blended, on the
   immediate context (reuse the world composite's full-screen draw).
4. **Mouse.** UI hit-testing must see virtual coordinates; world picking must stay right (see 3).
5. **World-anchored UI** (flags, banners, yield icons, plot tooltips) must project into virtual space (see 3).
6. **Edges.** Resolution change (a new swap chain: resize the target; adoption already handled); leader screen,
   city view unit preview and other 3D inside the UI list get the virtual resolution and are upscaled (softer);
   load screen and menus.

**Quality.** This is upscaling, not vector independence. Integer factors look like native play at the lower
resolution (crisp text, larger); fractional factors (1.5x at 1440p) are slightly soft. Scaling the draw-list record
floats in place instead would only be sharper if the EXE's font atlases could be rasterised larger; how text records
refer to glyphs is not in the notes [I]. A zero-code preview of the look: the game is DPI-unaware and Windows already
upscales it at 250 % (`../06-tooling-and-workflows/installer-notes.md`, `../08-performance/frame-rate-triage.md`), but
that scales the world too.

## 3. What the notes already settle

From `../02-exe-internals/camera-and-picking.md` and `addresses.md`:

- **Picking is resolution-independent** [C]: the mouse is kept in NDC (GVS+0x760/+0x764) and `UpdateMouseOverHex`
  0x6668F0 unprojects NDC onto a flat plane. If the screen size and the cursor are scaled consistently, NDC is
  unchanged.
- **World anchors project into a viewport global** [C]: `WorldAnchor` 0x522910 uses `D3DXVec3Project` with
  `g_Viewport` 0x2DD1FB8, whose W/H come from `[[0x2DD1D1C]+0x644/+0x648]`, giving back-buffer pixels.
- `0x2DD1D1C` is the renderer/UI object: +0x644/+0x648 back-buffer size, +0x6F0 the 1 MB draw-list object [C].
- `UIManager:GetScreenSizeVal()` returned the client size (2554x1411, 1914x1051) [L]
  (`../06-tooling-and-workflows/human-input-testing.md`); EUI scales its unit panel with the client.

**Central question:** is `+0x644/+0x648` the single "screen size" for UI layout, anchors and the cursor-to-NDC
conversion, while the 3D pass takes its real D3D11 viewport from the swap chain or target? If yes, one data write
covers layout, anchors and picking, and only the redirect (2.2-2.3) remains.

## 4. Probe plan

Stages 1-3 on a claimed pool instance with a Tiny save copy, hidden, through the harness (runbook 3.1, 3.5, 3.6), under
the safety rules of `../06-tooling-and-workflows/README.md`. The `server/evidence/...` scripts named below are the
project's private evidence scripts, not part of the public export (`../README.md`, "What is not exported"); the
runtime equivalents are short to rewrite. Stages 1-2 can run on the stock route (32-bit DLL with the
Lua channel, no proxy): they test EXE behaviour only.

**Stage 0, static (Ghidra, about half a day, no game).** Behaviour and addresses only, no decompiler output committed
(D83).
1. Every writer (swap-chain creation, `WM_SIZE`, the resolution-change path) and every reader of `+0x644/+0x648`,
   classed UI / 3D / both: `GetScreenSizeVal`'s Lua C function, anchors, layout, cursor -> NDC, anything in 3D.
2. Where the 3D pass's real `RSSetViewports` values come from.
3. How the mouse reaches the UI (window procedure -> UI input manager): pixel hit-testing against Control rectangles,
   and where GVS+0x760 is computed.
4. The UI renderer's ortho projection / viewport and which size it reads.

**Stage 1, does the UI re-lay out (about 1 h live).** Read `GetScreenSizeVal()` and `+0x644/+0x648`; write half
values (a small writer in the style of `server/evidence/0552/mm_cells.py`, from a one-shot
`Events.LocalMachineAppUpdate` handler, never from inside a channel call: safety rule 8); trigger re-layout (UI reload,
`Events.SystemUpdateUI`, or the EXE's own resize notification from Stage 0); shots each step. Expected: UI in the top
left quarter at normal pixel size; whether the world is untouched or squashed answers Stage 0 item 2 live.

**Stage 2, anchors and picking (about 1 h live, same session).** `UI.LookAt` a unit/city (revealed plot:
`server/evidence/0683/look_near.lua`) and compare flag vs model positions (crop method of runbook 4.21); posted
`WM_MOUSEMOVE` vs `UI.GetMouseOverHex()` before and after (the method of issue 3008); posted moves/clicks at the
virtual position of a UI button with a Lua counter. Decides the cursor mapping: scale everything at the window
procedure (the focus guard already hooks `user32`), or nothing.

**Stage 3, the redirect (about a day: compositor change + live run).** `RSSetViewports`/`RSSetScissorRects` hooks
recorded into the list tags (the `.trace` then shows the UI list's viewport); an experimental `ui_redirect=1`;
stand-in first (`shell/standin/test_host.cpp --game`, a test beside `shell/tests/test_tagged.py`), then live with the
Stage 1 write. Pass: HUD full-size and crisp at an integer factor, flags on units, hover and clicks right, world
unchanged, `missed_ins`/`ins_wrong` as before, frame cost within noise (`measure_tagged.py` method); check the leader
screen, city screen and tech tree. A RenderDoc capture of one stock frame first (runbook 4.7, small save) shows what
the UI list holds and sets.

**Decision points.**

| Result | Means | Next |
|---|---|---|
| One field drives UI, anchors and mouse; 3D viewport from the swap chain | Best case | Build: size write + redirect + resize handling, an `[Extras]` key |
| 3D also reads the field | The size lie breaks the world | Redirect the UI-only readers, or answer the size read per caller |
| Anchors use back-buffer size, layout something else | Flags misplaced | Correct the anchor projection (a UI-only viewport) |
| UI ignores the change until restart | No live re-layout | Apply the size before the UI contexts load (early proxy timing) |
| Redirect breaks something in the UI list | Pipeline-state surprises | Read the RenderDoc capture |

Deliverables: this note updated with the readers table and live results; screenshots in Visual Checks; runbook entries
(rule 32); an `exebuild/` pattern for every address the feature uses; if go, a proposal in the
`CONTRIBUTING-extras.md` shape (key such as `[Extras] UiScale = 1|2|auto`, default off, picture tests). Rough total
about two days; Stages 0-2 are cheap and can stop the idea before compositor code exists.

## 5. What Stage 0 needs (status 2026-12-05: done, section 6)

- **A copy of `CivilizationV_DX11.exe`**, outside the repository (D83: nothing of the game is committed). The notes and
  `exebuild/patterns.txt` are not enough to enumerate readers.
- **Build caveat.** The notes' addresses are for 4390913 (PE TimeDateStamp 0x546CD0A8). Steam has served 26577625
  since 2026-11-19, whose address table is local only (D202); on that build the addresses are re-found from the
  repository's patterns first. A kept 4390913 copy is faster.
- **Ghidra, run headless** with a post script that decompiles chosen functions and lists their references (runbook,
  the headless Ghidra entries). Output stays outside the repository (D83, rule G2).
- **Stages 1-3 need the game running**: live harness runs, and `shell\build.cmd` for the compositor.

## 6. Stage 0 results (2026-12-05) [C: Ghidra 12.2 of build 26577625]

Done against a copy of build 26577625 (PE TimeDateStamp 0x6AF3837D) kept outside the repository. That build's VAs are local only (D202) and are not given here; functions are named by behaviour. VAs of
4390913 are given where the notes already had them. Ties to the notes: the repository patterns for the WorldAnchor
projection site (4390913 `0x522B70`, giving `g_Viewport` `0x2DD1FB8` as its operand) and the UpdateViews head
(`0x51DF70`) each match exactly once; the UIManager object pointer (`0x2DD1D1C`) was found through the Lua function
`UIManager::GetScreenSizeVal`, which reads +0x644/+0x648 through it. No decompiler output is committed
(D83).

**Writers of `+0x644/+0x648`.** Two: the UIManager constructor, and one UIManager function that applies the video
mode. That function takes the size from the window's client rectangle (`GetClientRect`, or the requested mode), passes
the same width and height to the renderer's reset (which releases and recreates the swap chain), then rebuilds the UI
projection and `g_Viewport` from the fields, and ends by posting an engine event [I: probably the re-layout
notice]. Nothing writes the fields per frame.

**Readers, classed** (all [C]):

| Reader | Class | What it does with the size |
|---|---|---|
| UI projection rebuild (inside the video-mode function, and a second copy used by a centred overlay draw) | UI draw | `D3DXMatrixOrthoOffCenterRH(&UIManager+0x5F4, 0, W, H, 0, 0, far)`: maps layout pixels to clip space |
| UI frame render | UI draw | copies the 64-byte `+0x5F4` matrix into constant-buffer slot 0 each frame |
| `g_Viewport` rebuild | anchors | copies W/H into `g_Viewport`, which only the WorldAnchor projection uses, so flags, banners and yield icons project into layout pixels |
| Window-message handler, `WM_MOUSEMOVE` | mouse | stores the cursor in pixels (`+0x654/+0x658`, from `lParam`), normalised `x·2/W − 1`, `1 − y·2/H` (`+0x66C/+0x670`) and normalised deltas (`+0x674/+0x678`) |
| UpdateViews area | picking | copies `+0x66C/+0x670` into GVS+0x760/+0x764, the NDC that `UpdateMouseOverHex` unprojects |
| Lua `UIManager::GetScreenSizeVal` / `GetMousePos` | Lua | return `+0x644/+0x648` / `+0x654/+0x658` |
| `LuaContext` creation; XML size parser (`"full"`); Controls with full-width/height flags; child layout with screen extents (4 variants); tooltip clamp | UI layout | size the root, full-size controls and tooltip placement |
| renderer, 3D passes, camera | none | no reader found: the renderer keeps its own size from the reset call [I: the D3D11 viewport the UI pass sets is not traced statically] |

The mouse reaches the UI only through window messages: `GetCursorPos` is not imported.

**What this means for the design.**

1. **The central question in 3 is answered yes.** `+0x644/+0x648` is the single screen size for UI layout, the UI
   projection, world anchors and the cursor-to-NDC conversion, and no 3D reader uses it.
2. **The offscreen redirect (2.2, 2.3, Stage 3) is probably not needed.** The UI projection maps `0..W` onto the
   full clip space. If the fields hold W/s × H/s and the projection is rebuilt from them, the EXE itself draws the
   layout magnified over the full back buffer, rasterised at full resolution: sharper than stretching a texture, with
   only textures and glyph atlases magnified by the sampler. Provided [I] the UI pass's D3D11 viewport stays
   full-size (it comes from the renderer, not from these fields) and the UI's scissor rectangles (scroll panels and
   other clipped controls) do not use layout pixels. Both are checked live in Stage 1.
3. **Mouse.** Divide the `lParam` of mouse messages by s before the EXE sees them, by subclassing the window in the
   proxy (a `user32` call, no code bytes). The stored pixel position and the NDC then agree, picking stays correct
   (the NDC is unchanged) and hit-testing works in layout pixels. `WM_MOUSEWHEEL` carries screen coordinates and needs
   the same treatment if the UI reads them [I].
4. **Feature outline.** After each run of the video-mode function: write W/s and H/s, rebuild `+0x5F4` with the same
   ortho call, rebuild `g_Viewport`, and trigger re-layout. Contexts created later read the scaled size by
   themselves. Data writes plus one call to the EXE's own D3DX import, within D4 and D136's precedent.

**Open for Stage 1** (*answered 2026-12-05 in 6a: trigger ScreenResize, viewport full-size, scissors in layout
pixels, text crisp at s = 2; the leader screen and the 4390913 VAs are still open*): the re-layout trigger (the event the video-mode function posts, `Events.SystemUpdateUI`, or a
UI reload); the UI pass's viewport and scissor use (an `RSSetViewports`/`RSSetScissorRects` trace in the compositor, or
just pictures); text quality at s = 2; the leader screen and other 3D inside the UI; the 4390913 VAs of the new
functions, if build 4390913 is to be supported (from a 4390913 copy through `tools/exebuild/gen_table.py`).

## 6a. Stage 1 results (2026-12-05) [L: build 26577625, VP64 0.1b5h3, Windows 11]

**Setup.** Run on a contributor's machine that has no harness, instance pool or private evidence scripts, so the
method in section 4 was replaced:
- The game was started by hand from the Steam install with the installed VP64 patch, windowed at 2554x1560. A new
  Duel game was used, at turn 0.
- No game file or save was changed.
- A throwaway client outside the repository did the work through the proxy's own Lua channel (`proxy_luaexec.cpp`;
  `<cache>\luaexec.enabled` was created for the run and removed afterwards). It also read and wrote the EXE's memory
  from outside (`ReadProcessMemory` / `WriteProcessMemory`) and took screenshots of the window.
- Addresses came from two repository patterns, each matching once on this build: `uid_read_uimanager` (the UIManager
  pointer) and `cam_worldanchor_site` (`g_Viewport`).
- **The EXE is relocated at run time** (ASLR: it was not at its preferred ImageBase 0x400000), so every VA has to be
  rebased on the module's real base. The proxy already does this; a by-hand tool must too.
- Instead of calling D3DX, the ortho matrix was computed with the `D3DXMatrixOrthoOffCenterRH` formula, keeping
  `m22` and `m32` from the live matrix (far = 10).

**Readings at the real size** (all as Stage 0 predicted):
- `+0x644/+0x648` = 2554x1560, the window's client size; `GetScreenSizeVal()` gives the same.
- `+0x5F4` is exactly `OrthoOffCenterRH(0, W, H, 0, 0, 10)`.
- `g_Viewport` = (0, 0, 2554, 1560, 0, 1).
- `+0x654/+0x658` holds floats, not integers.

**Steps and results** (each with a screenshot, kept outside the repository, D83):

| Step | Result |
|---|---|
| s = 2: write 1277x780, the matching matrix and `g_Viewport`; no trigger | The existing layout was at once drawn twice as large over the full back buffer, so the right and bottom HUD fell off screen. Text and edges were crisp because the UI is rasterised at full resolution. The world did not change. World-anchored UI (yield icons, unit flags, the goody and barbarian markers) stayed on its hexes at twice its size. `GetScreenSizeVal()` returned 1277, 780 |
| `Events.SystemUpdateUI(SystemUpdateUIType.ScreenResize)`, from a one-shot `LocalMachineAppUpdate` handler | **Live re-layout.** The whole HUD (top panel, unit panel, minimap, notifications, advisor buttons) moved into place for 1277x780 and filled the screen at 2x. **The trigger is ScreenResize: no UI reload and no restart is needed** |
| Tech tree opened (`BUTTONPOPUP_TECH_TREE`) at s = 2 | *Corrected by 6c: the clip is not a D3D scissor (the EXE sets no scissor rectangles); the cause is open.* ~~**Scissor rectangles are in layout pixels.**~~ The scroll panel's contents were clipped to the top-left 1277x780 real pixels, while the frame and the dimmed background drew at full size. The unit panel's small unit list (the box above the unit name) was empty for the same reason: its clip rectangle lands in the wrong place |
| s = 1.5 (1703x1040) + ScreenResize | Re-laid out correctly. Glyphs were slightly uneven, as expected for a fractional factor (section 2, Quality) |
| Original values written back + ScreenResize | Back to normal, unit list included |

The FPS readout in the top-right corner kept its native size at every factor: something outside the UI layout draws it.
Not checked: the mouse. While scaled, the NDC written at `WM_MOUSEMOVE` is off by the factor because nothing divides
`lParam` yet; that is Stage 2.

**What this decides.**
1. Section 6's design holds live. One data write and ScreenResize re-lay out the HUD at a larger size, drawn sharply by
   the EXE. Anchors are right with no further work, and the 3D is unaffected.
2. *(Corrected by 6c: the clipping below is not done with D3D scissor rectangles; the hook proposed here was built and
   changes nothing.)* **The full offscreen redirect (section 2.2-2.3) is still not needed, but scissors must be scaled.** The UI pass's
   viewport is full-size; its scissor rectangles are not. The smallest fix is a `RSSetScissorRects` hook on the UI list
   that multiplies each rectangle by s (rounding outwards). The compositor already hooks the UI list's
   `OMSetRenderTargets` on the deferred contexts, so this is a D3D11 method hook in our own module, not an EXE code
   byte. A route with no hook would need to find where the EXE builds the rectangle, which is static work for later.
3. Next comes Stage 2 (the mouse), then the scissor hook.

## 6b. Stage 2 results (2026-12-05) [L: same setup and session as 6a]

**Method.** The mouse was not scaled by a window subclass, because that needs code inside the game. Instead the client
posted `WM_MOUSEMOVE`, `WM_LBUTTONDOWN` and `WM_LBUTTONUP` to the game window with coordinates already divided by s.
That is exactly what a subclass would hand on to the EXE. Earlier HI work showed that posted moves drive both hex
picking and UI hover (`../06-tooling-and-workflows/human-input-testing.md` 2). Results were read through the Lua
channel and from the UIManager's mouse fields. The real cursor has to stay off the game window during a probe: one
reading picked up a real move and was repeated.

| Check | Result |
|---|---|
| Picking: five points across the map, posted at real size (s = 1), then at s = 2 divided by 2, then at s = 2 undivided as a control | Divided: **5 of 5 points gave the same NDC (to four decimals) and the same hex** (`UI.GetMouseOverHex()`) as at the real size. Undivided: NDC up to ±2 and wrong hexes, as expected. After restoring, the s = 1 readings were identical again, so the camera had not moved |
| Picking against the picture: post at the drawn settler's position, divided by 2 | Hex 13,26, the settler's plot (from `Players[...]:Units()`) |
| World anchors | At s = 2 the unit flags, barbarian and goody markers and yield icons sit on their models and hexes, as in 6a |
| UI hover, hover search in layout coordinates (`Controls.X:HasMouseOver()`) | TopPanel gold: x 222-270 at y 13, drawn at real ~447-546. ActionInfoPanel end-turn button: x 948-1260, y 544-576, drawn at real ~1888-2527 and ~1092-1160. Civilopedia button: x 1202-1226, drawn at real ~2405-2455. **Hit rectangles are in layout pixels and line up with the 2x drawing**, for left-, right- and bottom-anchored controls |
| UI click at a layout position | A click on the Civilopedia button opened the Civilopedia, drawn at 2x. Its article panel was cut by the same scissor problem as in 6a. A second click on its close button closed it |
| Tooltips | A plot tooltip was placed next to the cursor's drawn position, so tooltip placement works in layout pixels too |
| Do the scaled values survive other events? | They survived a minimise and restore of the window, and the game being in the background throughout both stages. A window resize was not tried, because it risks crashing the game: Stage 0 shows that it runs the video-mode function, which rewrites the fields from the client rectangle, so the feature must apply the scale again after every run of that function |

Not checked: `WM_MOUSEWHEEL`, which carries screen coordinates; wheel zoom does not depend on where the cursor is,
but whether a scroll panel's wheel hit test reads that position is open. Also not checked: the cursor image (the EXE
does not move it; Windows draws the real cursor where the hardware puts it, which is the real pixel, so it stays right
on screen); drags; and `WM_LBUTTONDBLCLK`.

**What this decides.** Section 6 point 3 holds live. Dividing the client coordinates of mouse messages by s before the
EXE sees them makes UI hit-testing, tooltips, hex picking and clicks all correct. No change to picking or to the
anchors is needed. A window subclass in the proxy that does this, for every message carrying client coordinates in
`lParam` (`WM_MOUSEMOVE`, the button messages and double-clicks), is the whole mouse part of the feature.

## 6c. Stage 3 results (2026-12-05) [L: same setup as 6a, a new session; build 26577625]

**Setup.** A local build of the compositor with a new ini key `ui_scissor_scale` (default 0). With it on, the compositor
hooks `RSSetScissorRects` and, while the back buffer is bound without a depth view (the UI pass), multiplies the
rectangles by back buffer / layout size, read once per Present from the UIManager (`uid_uimanager`, +0x644/+0x648).
A trace build also logged every distinct scissor rectangle and viewport (`RSSetViewports`, trace only) with its
context and bind while the factor was not 1. The EXE tables for build 26577625 were generated on this machine first
(the compositor refuses a build without a complete table). The installed `shell_composite.dll`, its ini and its
manifest were backed up by SHA-256 and the manifest rewritten for the test DLL (`proxy/tools/shell_manifest.py`); the
originals are put back afterwards. Stand-in checks first: the shipped ini still equals the built-in defaults, and with
the key on the hook installs on both vtable variants and the host exits 0.

| Check | Result |
|---|---|
| s = 2 (1277x780) + ScreenResize, as in 6a | The compositor read the layout and logged a factor of 2.0 x 2.0. Back at s = 1 it logged 1.0 (off) |
| Tech tree at s = 2, scaling on | **Unchanged: still clipped to the top-left 1277x780 real pixels**, although every `RSSetScissorRects` call of the UI pass was passed on scaled (3,600 in 30 s) |
| Trace: what the EXE sets | **The only scissor call in the whole process is `RSSetScissorRects(0, NULL)`** on the immediate context with the back buffer bound, about once a frame: it never sets a rectangle, on any context. The UI pass's viewport is the full 2554x1560. The other viewports seen are offscreen passes (minimap-sized, shadow-map-sized) |

**What this decides.**
1. The clipping of 6a is **not** done with D3D scissor rectangles, and not with the viewport. Scaling them cannot fix
   it; the `ui_scissor_scale` hook is not needed in this form.
2. The clip edge is still exactly the layout size in real pixels (1277x780 at s = 2): a clip region given in layout
   pixels that is not passed through the UI's ortho projection. Candidates, by what the trace leaves possible [I]:
   clipping of the quads on the CPU against a rectangle derived from a real-pixel size, a stencil mask drawn with a
   different transform, or a render-to-texture of the scroll panel's contents. A frame capture of the tech tree at
   s = 2 (the draws of the scroll panel and their state) tells these apart; a draw-level trace in the compositor
   (stencil state, render targets and vertex extents of the UI list's draws) is the in-repo alternative.
3. Nothing else changes: the layout, the mouse (6b) and the anchors still work; only clipped controls (scroll panels,
   the unit list, the Civilopedia article) are wrong at s != 1.

**Test 2: the UI pass's shaders and constants** (same day, a second trace build). With the trace armed (a trigger
file), each draw in the UI pass logged its VS/PS pair and every float of its bound constant buffers, once per distinct
combination, at s = 2 and at s = 1, with the tech tree open. The bindings were read from the context at the draw
(`VSGetConstantBuffers`/`PSGetConstantBuffers`), since they may predate the hooks, and the VS bytecode came from the
EXE's own shader table (`uf_vs_bc`).

| Check | Result |
|---|---|
| Shaders of the UI list (the deferred context that binds the back buffer) | **One VS/PS pair for every UI draw** (VS handle 51, 332 B; PS handle 191), at both factors |
| Constant buffers | **None bound** in VS or PS slots 0-3 |
| The VS, disassembled (local only) | Two inputs, two `mov`s, no constant buffer: a pass-through. **The UI's vertices arrive in clip space**, already projected |

**What test 2 decides.**
1. The pixel-shader clip of point 2 is ruled out: with no constants, the PS has no clip rectangle to compare against.
2. The UI is projected **on the CPU** (the draw-list job applies the ortho matrix of `+0x5F4` while it builds the
   vertices), so the clipping is on the CPU too. Point 2's argument above ("anything before the projection comes out
   right") holds only if the clip goes through the same projection. Here it does not: the geometry goes through the
   rewritten `+0x5F4`, while the clip rectangle reaches clip space through a projection or a screen size that is still
   the back buffer's (2554x1560). That is exactly a clip at the layout size in real pixels [I].
3. Next: find that second size or matrix. Live, with no decompile: scan the process's data for the real size as
   float or int pairs and for an ortho matrix of the real size (2/2554, -2/1560) outside `+0x5F4`, then write the layout
   values into each candidate with the tech tree open at s = 2 and watch the clip (data writes, put back after). Statically:
   the draw-list job's clipping of a record against its clip rectangle (Stage 0 noted a second copy of the UI
   projection, used by a centred overlay draw: a first candidate). Whichever it is, the fix is then one more data
   write beside `+0x644/+0x648` and `+0x5F4`, with no D3D hook.

## 6d. The cause of the clipping: an offscreen target and its blit (2026-12-05) [L: same setup as 6a, original compositor]

**Method.** No new build. With the layout at s = 1, every committed writable page of the process was scanned for the
real size (2554x1560) as int, float and double pairs, as half and inverse sizes, and as an ortho matrix (2/W at m00,
-2/H at m11). That gave 1,322 hits. After s = 2, ScreenResize and opening the tech tree, 399 still held the real size;
the rest had followed the layout (mostly per-control rectangles). Layout values were then written into groups of the
399, held, with the tech tree open, a screenshot taken, and the originals written back (bisection). The tech-tree popup
event is a toggle: a second one closes the tree. VAs local (D202).

| Candidates written (held, tree open) | Result |
|---|---|
| Five heap copies of the real-size UI ortho matrix (same form as `+0x5F4`), a heap (1/W, 1/H), an EXE float (W, H) pair in a viewport-shaped struct, an EXE (W/2, H/2) | No change, also when held across a close and reopen of the tree and across ScreenResize. Nothing in the clip path reads them |
| 64 heap viewport-shaped structs (0, 0, W, H, 0, 1) and all 161 unchanged heap float pairs | No change; most are rewritten every frame from the real size |
| The seven EXE int (W, H) pairs, one at a time | Two act, within the frame: **(a) an EXE global int pair, the size of an offscreen render target**: the tree box shows the whole tree, at 1x, and the popup's dimming goes; **(b) another EXE int pair**: a half-size copy of the whole dimmed frame appears in the box (it looks like the screen-grab texture behind popups) |
| All 186 unchanged heap int pairs | The tree box is drawn over the whole screen, magnified again: the blit quad's size is among them |
| (a) plus the heap pairs, bisected | **One heap int pair, at `+0x11C` of an object an EXE global points to, together with (a) fixes the tree**: complete and filling the screen at 2x. The object looks like a surface description ((0, 0, W, H), (0, 0, W, H), (W, H), 1.0f). Both values hold after one write. The unit panel's unit list (6a) is fixed too |
| The same two values, with the tree closed | **The 3D world is drawn wrong**: magnified, about its top-left quarter, while unit flags and yield icons stay on their hexes. (a) alone leaves the world right, so the object at `+0x11C` is shared with the path that puts the 3D scene on screen [I: with `ServerRenderer = 1`; whether this is the EXE's scene blit or the compositor's insertion is not separated] |

**What this decides.**
1. **The clip is neither a scissor nor a CPU clip: it is a render-to-texture.** Popups such as the tech tree (and the
   unit list) are drawn into an offscreen target whose size is the real screen size, magnified correctly by `+0x5F4`.
   The target is then put on the screen by a blit whose quad is placed in pixels from a separate stored size (the
   object at `+0x11C`), sampling the target 1:1. With a layout of W/s the quad is W/s real pixels: the top-left 1/s of
   the target, the right size, cut off. The earlier traces fit: no scissor, no constants, no viewport at the layout
   size.
2. **A data-write fix exists for the UI** (two int pairs set to the layout size), but it is not yet usable: the blit
   size is shared with the 3D scene's path, which then breaks. The target at the layout size also makes popups 1x
   upscaled 2x (softer than the rest of the UI). A seam near x ≈ 2180 in the tree and the header bar ending there are
   not explained.
3. Next: separate the two users of the blit size. Options: find the scene's own blit and give it its own size; set the
   blit size only around the popup layer (a frame-timed write is fragile; a hook on the blit is code); or fix the
   popup path at the D3D level in the compositor (the blit's draw is known now: an offscreen target sampled into the
   back buffer by a quad), scaling that one quad. Static work on the blit function would decide between them.

**ScreenResize damages the tech tree (2026-12-05, two fresh loads) [L].** The tree's icons (each tech box's row of
small buttons) were found over the tech names in the shots above. Re-tested from fresh loads, with no trial writes:

| Steps (fresh load each time) | Tech tree |
|---|---|
| Opened at s = 1, nothing changed | Correct: icons in the row below each name |
| s = 2 + ScreenResize, then the tree | Icons over the names, in every box with **one** row of icons (Pottery, Trapping, The Wheel, Fishing, Theology, Steel and so on); boxes with two rows (Sailing, Writing, Philosophy, Currency, Education, Guilds and so on) stay right |
| Back to s = 1 + ScreenResize | **Still broken**, and the Close button's label is gone: the damage lasts until a reload |
| Second fresh load: ScreenResize at s = 1 (no size change), then the tree | **The same damage** |

So **the ScreenResize event itself** breaks the tree, whatever the size: not the scaling, the scan or the trial writes.
The tree's Lua (EUI's `TechTree.lua`, CP's `TechButtonInclude.lua`) has no resize handler; the likely cause is that the
engine re-anchors every control from the XML on ScreenResize and so undoes what the Lua set when it built the buttons
[I]. Stage 1 counted ScreenResize as the re-layout trigger (6a); this is its cost. Options: a narrower trigger, or the
affected Lua screens rebuilt after it (for the tech tree, re-running its button setup), with a check of other
Lua-built screens (city screen, leader screen, Civilopedia, EUI panels).

**A narrower trigger (2026-12-05, a fresh load) [L].** What ScreenResize does was rebuilt by hand from the Lua channel,
one piece at a time, at s = 2 with the size fields written and no ScreenResize:

| Step | Result |
|---|---|
| `ReprocessAnchoring()` on `/InGame/TopPanel` and `/InGame/WorldView` | No change. Every context keeps its old size (2554x1560) while `UIManager:GetScreenSizeVal()` reads 1277x780: re-anchoring needs the size first |
| `SetSizeVal(W, H)` then `ReprocessAnchoring()` on TopPanel, WorldView and WorldView's 17 child contexts (CP's `Overrides/WorldView.xml`) | The top bar, advisor and diplomacy buttons, minimap and notifications re-laid out at 2x. The unit panel stayed off screen |
| In the unit panel's own Lua state: every control in `Controls` whose width or height equals the old screen size gets the new one (`Size="Full"` is resolved once, not by re-anchoring), then the context is resized and re-anchored | **The whole HUD re-laid out at 2x, as with ScreenResize**, and the tech tree untouched. But the tree, not re-laid out, then draws its content off screen (its context is still 2554x1560 in layout pixels) |
| The same on the tech tree's context | The tree re-laid out, **and its one-row icon boxes broken again**, as after ScreenResize |
| `Events.SystemUpdateUI(ReloadUI)` (the stock language-change reload), at s = 2 | **The game crashed** (a Windows crash dump at that moment; the compositor log just stops). Not analysed; untried at s = 1; whether VP64, EUI or the scaled state causes it is open |

**What this decides.** A narrower trigger exists for the HUD (resize the chosen contexts, re-resolve their `Full` sizes,
re-anchor), but it cannot avoid the damage: every screen needs laying out at the new size, and re-anchoring the tech
tree breaks it whatever starts it. The cause is in the tree's XML: each tech box's icon row is a wrapping `Stack`
(offset -22) whose buttons are anchored `L,C`, so re-anchoring re-centres them on a stack size the Lua never
recalculated; two-row boxes escape because the Lua resizes them (`SetSizeY(102)`, `StuffBox:SetSizeY(76)`). EUI's
tree has no resize handler, and its button table is a local the channel cannot reach (no `debug` library). So the
fix belongs in the screens, not in the trigger: **keep ScreenResize and give the screens that break a handler for it**
(for the tree: `CalculateSize()` and `ReprocessAnchoring()` on each button's icon stack after the resize). Those files
are in this repository (`(3a) VP - EUI Compatibility Files/ImprovedTechTree/`, CP's `TechButtonInclude.lua`). The
other Lua-built screens still need the same check.

**The tech tree fixed (2026-12-05) [L].** Two changes in EUI's tree (`ImprovedTechTree/TechTree.lua` and `.xml`):
1. *The icon rows.* The look players know is a stale layout: each icon stack keeps the two-row height it had when the
   instance was built with all ten buttons shown (2 x 45 - 7 = 83), so a single row sits 19 lower than an accurate
   layout puts it ((83 - 45) / 2), which is exactly the shift seen after a re-anchor. The stack now has an ID
   (`SmallButtonStack`), and after each full refresh `LayoutSmallButtonStack` gives it its real layout: Y offset -22
   for two rows (as before), -3 for one row (-22 + 19, the same place as before), then `CalculateSize()` and
   `ReprocessAnchoring()`. With an accurate layout there is nothing for a later re-anchor to move.
2. *The Close button.* The Lua narrows the scroll bar to the panel width - 150 at load to leave room for the button;
   a re-anchor resets it to the full width, over the button. A `SystemUpdateUI` handler fits it again on the next
   frame after a ScreenResize (the width follows the screen, so this one needs a handler).

Checked from fresh loads with the two files installed in the Steam instance's mod (originals backed up by SHA-256 and
put back after): one-row and two-row boxes and the Close button are pixel-identical to the unmodified game on a fresh
load, after a ScreenResize at s = 1, and after s = 2 and back; at s = 2 the names, icons, Close button and scroll bar
are right at 2x (the content is still cut off by the blit size of the section above). No Lua errors.

**Which other screens ScreenResize damages (2026-12-05, a turn-91 save with four cities) [L].** Before any resize, the
HUD and 15 screens were opened from the Lua channel and photographed twice (to measure animation noise): tech tree,
social policies, economic, military and diplomatic overviews, notification log, victory progress, demographics,
religion, culture and trade-route overviews, World Congress, espionage, the Civilopedia and the capital's city
screen. After one ScreenResize at s = 1 they were photographed again, and only the pixels that were stable between
the two first shots but changed after the resize were counted and mapped.

| Screen | After the resize |
|---|---|
| Tech tree (unmodified EUI files) | **Changed: every icon row** (127,000 px, all on the tech boxes) |
| HUD (top bar, unit panel and list, minimap), city screen side columns, Civilopedia, the 12 other popups | No change on any panel; the counted pixels (about 25,000 per popup) are the animated world behind them |
| The unit panel's unit list (the portraits above the unit name), checked on its own | Identical before and after a ScreenResize at s = 1, and after s = 2 and back. **At s = 2 it is empty**: that is the offscreen target and blit size of the section above, not ScreenResize, and it stays broken until that is fixed |

So among the screens reachable this way, **only the tech tree is damaged**, which fits the cause: the other screens
fill their controls each time they open, while the tree builds its icon rows once, at load, from a stale layout. The
per-file fix above is enough for now; a general mechanism is not needed for these screens. Not covered: the leader
and trade screens, the production and choose-* popups, the game menu and options, and screens that read
`UIManager:GetScreenSizeVal()` once at load (a separate risk, which shows only with a real size change, not at s = 1;
66 Lua files in the game and installed mods read it).

**The blit size: a first D3D-level attempt (2026-12-05, the turn-91 save) [L].** A compositor build (ini key
`ui_blit_scale`, not committed) scaled the viewport by s for each UI-pass draw whose pixel-shader texture 0 is a render
target, so the quad would be magnified without writing the shared blit size. What it showed:

| Step | Result |
|---|---|
| The target-size write before ScreenResize | ScreenResize resets it to the back buffer's size: write it after the re-layout |
| Which render targets the UI pass samples | One only: 2554x1560, 16-bit float (format 10), on the UI's deferred context. Writing the target size does not reallocate it; it only sets the viewport the popup layer is drawn with (at 1x, into the top-left W/s x H/s) |
| Target size written after the resize, tech tree open, old DLL | The box shows the whole tree at 1x, **and the HUD and dimming only inside the box**: while a popup is open, the whole UI is drawn into the target and blitted as one image; the 3D world outside is bright and at its normal scale |
| Viewport x s on draws sampling that target, target size written | **With the tree open: the whole UI right at 2x** (tree complete, dimmed HUD behind, unit list populated; a little soft, 1x upscaled). **With no popup: the HUD right, unit list populated, but the 3D world magnified** (about its top-left quarter), as with the blit-size write |

**What this decides.** Two different draws sample the same target in the UI pass: the 3D world's, which covers the
screen with texture coordinates 0..1, and the popup layer's, whose quad and texture coordinates are of the layout's
size (W/s pixels, coordinates up to (W/s)/W). Scaling every draw of that target magnifies the world. The fix has to
pick out the popup layer's draw, and the crisp version would scale both its position (viewport x s) and its texture
coordinates (x s, by a replacement pixel shader for that draw) without any target-size write, so the UI stays at 2x
in the target. What tells the two draws apart is not known yet: their vertex data (the UI's vertices are CPU-built in
a dynamic buffer), their order, or their state. A frame capture of one popup frame at s = 2 (RenderDoc; not installed
on this machine), a compositor trace of those draws' vertices, or the blit function statically would answer it.

**A draw trace of the target (2026-12-05, the turn-91 save, three trace builds) [L].** With `ui_blit_scale=2` (trace
only), armed by a trigger file, at s = 1 and s = 2, with and without the tech tree open and with and without the
target-size write:
- Only **two draws ever sample the 2554x1560 target**, the same in every phase: the 1:1 copy to the back buffer (draw
  #3 of the UI's command list; a 6-index quad from static buffers, opaque, viewport 2554x1560) and a copy into a
  2048x2048 single-channel target (a luminance or downsample step). Neither changes when a popup opens. So the
  clipped popup is not a separate composite of that target, and the "blit size" is not a draw that samples it.
- Draws **into** the 2554x1560 targets without a depth view are world overlays and screen-space passes (terrain-sized
  batches; 6-vertex quads with small single-channel textures). One group of those passes uses a viewport that follows
  the written target size (1277x780 when written, 2554x1560 otherwise), which fits what the writes did to the world.
- The back buffer receives only the copy and a 4-vertex immediate draw (an overlay such as the FPS counter). **The
  UI's own draws were not seen**: they go to a target of another size, which none of these filters covered.

So the mechanism behind the clip is still open. The next step is to find the UI's target: a trace of all targets
(any size), or one RenderDoc capture of a popup frame at s = 2, which shows every pass at once and costs one run
instead of one per filter.

**The clip, from RenderDoc captures (2026-12-05) [L + C: RenderDoc 1.47 captures of an unmodded game, shader
disassembly local].** The modded game crashes under RenderDoc when the mod DLLs load (twice; no dump), so the capture
used a base-game game (no mods, `steam_appid.txt` beside the EXE for the run, `ServerRenderer = 0`; all undone
after), at s = 1, s = 2 (layout written, no re-layout: there is no Lua channel without the mods) and s = 2 with the
target size written. What the captures show:
- **The UI is drawn into the 2554x1560 16-bit float scene target** (about 800 draws on one deferred context, no depth
  view), which one final draw copies 1:1 to the back buffer. The in-process traces missed it: the back buffer's view is
  multisampled, and the UI's target is not the back buffer.
- The UI pass's **viewport is the EXE's stored target size**: 2554x1560, or 1277x780 when that is written. The UI's
  constants are identical in both captures.
- **The clip is in the pixel shader.** Clipped controls use a variant of the UI pixel shader that reads `SV_Position`
  and discards every pixel outside a rectangle from its constant buffer (`cb0[6]` = left, right, top, bottom); the
  unclipped variant is the same shader without that input and test. The rectangle comes in **layout pixels**, the
  position in **viewport pixels**: at s = 2 a full-screen scroll panel (0..1277, 0..780) keeps only the top-left quarter
  of the screen. Writing the target size un-clipped it only because the viewport became 1277x780 (the UI drawn at 1x);
  restoring the full viewport in the compositor (a build of `ui_blit_scale` that did that) brought the clip back. The
  shaders (two pixel, two vertex) are blobs embedded in the EXE.

**What this decides (replaces the conclusions above about the target and blit sizes).** Neither stored size is the
fix, and no viewport change is: the fix is to **multiply the clip rectangle `cb0[6]` by s** in the constants of the
clipping pixel shader (for example at the `Unmap` of its constant buffer, while it is still mapped), with everything
else drawn as the EXE draws it (2x, sharp, the 3D world untouched). What is left is identifying that shader at run time:
it is created from an EXE blob before the compositor loads, so the way the unit filter identifies its shaders fits (the
create site, the handle it stores, `uf_ps_obj[handle]`), with a new catalogue symbol and the tables of both builds.

**`ui_clip_scale`: the clip scaled live (2026-12-05, the turn-91 save, three builds) [L].** A compositor ini key
`ui_clip_scale` (default 0; needs the Map/Unmap hooks of `hook_models`) reads the layout size from the UIManager each
frame and, while it is smaller than the back buffer, scales the clip rectangle by back buffer / layout for the clip
shaders' own draws. What the three builds showed:
- **Scaling in place at `Unmap` garbles text.** The clip shader's constant buffer is shared with other UI shaders,
  which keep other data at the same offset. Checking which shader is bound at `Unmap` still lost labels, because the
  EXE writes a buffer once and draws several shaders from it.
- **Per draw, with a copy of the EXE's bytes, works.** The build keeps a copy of the bytes the EXE last wrote to each
  clip buffer (taken at `Unmap`). Each clip draw gets those bytes back with only the rectangle scaled, and the next
  draw sees the EXE's bytes again. Panels, icons and the unit list are then right; text inside clipped controls
  was still missing beyond 1277x780.
- **Clipped text has its own clip shader.** Clipped text uses PS d911101e, the text shader with the same test against
  `cb0[3]`. A scan of the EXE's pixel shaders found **11 programs with this four-discard clip** (three compiles each,
  for the feature levels): registers 6 (88345e21 and three others), 21 (01864711), 3 (d911101e and two others) and 2
  (three). The build finds them by content rather than by catalogue symbol: each blob by size and FNV-1a, its create
  site by the `push` of the blob, the handle by the first 16-bit store after that site's call (the store between push
  and call is the previous program's), then `uf_ps_obj[handle]` confirmed as a pixel shader. That finds 29 of the 33
  blobs' create sites in both builds (all but the 45c661ad program), with the same handles the catalogue symbols gave.
- **Result at s = 2 [L, screenshots]:** the tech tree (every name, the turn counts, the era header), the Civilopedia
  (list and article), the city screen (production, buildings, wonders, great people, specialists), social policies and
  the economic overview are all complete and sharp at 2x, and the HUD and unit list are full. No exception was logged.
  About 35,000 clip draws were scaled per second with a popup open, and two constant buffers were seen.

**What this decides.** The clip is solved at the D3D level without touching the EXE: with `ui_clip_scale`, the layout
write and ScreenResize (with EUI's tech tree fix), every screen surveyed draws correctly at 2x. What is left for a
usable 2x UI is input: at s = 2 clicks land at the layout position (the mouse is not scaled, 6b), so the game cannot
be used until the divided mouse coordinates of Stage 2 are part of the same build.

**A second resolution, with the viewport as the frame (2026-12-05, the turn-91 save, a 1920x1080 client) [L].** The
first builds scaled by back buffer / layout, which holds only while the UI pass's viewport (the EXE's stored target
size, the frame `SV_Position` is in) equals the back buffer. The build now reads each clip draw's viewport and maps
the rectangle from layout pixels into it (origin + layout x viewport / layout, per axis), and logs when the viewport
is not the back buffer. In a 1920x1080 window the viewport was 1920x1080 at (0, 0), the same as the back buffer. What
the screenshots showed:
- **s = 1.5 (layout 1280x720):** clipping and text right on every screen surveyed (tech tree, Civilopedia, city
  screen, policies). But the tallest popups do not fit a 720-high layout: the tech tree's era header, Close button and
  scroll bar, and the policies screen's bottom row, are cut at the screen edges. That is the screens' own fixed sizes
  (EUI's tree panel is 705 high and centred, and the game's screens assume at least 768); a native 1280x720 screen
  would do the same.
- **s = 1.25 (layout 1536x864):** everything fits and is complete, both era headers included.

**What this decides.** Nothing in the clip code depends on one resolution, and fractional factors work. The usable
factors for a given screen are bounded by the layout, not the clip: s should keep the layout at least 768 high
(1080 / 768 = 1.4 at most for a 1080-high screen), so a later product setting should cap s at screen height / 768 or
offer steps that respect it.

**`ui_mouse_scale`: the mouse in the same build (2026-12-05, the turn-91 save, 2554x1560 at s = 2, three builds) [L].**
A second ini key (default 0) maps the mouse messages' coordinates by layout / client per axis while the layout is
smaller than the client area. It was tested by hand: hover, clicks, map drag, the right-button path preview, the wheel
and scroll-bar drags. What the three builds showed:
- **A window subclass is not enough.** With the mapping in a subclassed window procedure, clicks worked, but hover
  flickered between two controls several times a second (in the city screen a building's hover jumped to a unit
  above it), and map drags and the path preview jumped: two positions alternated.
- **Hooking the EXE's `PeekMessageW` import gave the same.** Mapping each queued message as the EXE's loop takes it
  (`lParam`, and `pt` too), so the loop and the window procedure see the same value, did not change it. The EXE reads
  the mouse only through messages: no module in the process imports or names `GetCursorPos`, `GetMessagePos` or raw
  input, its only `SetWindowsHookExA` calls install `WH_KEYBOARD_LL`, and its `GetCursorInfo` is resolved by name in
  OpenSSL-style entropy gathering, not used for the mouse.
- **The cause: a synthetic `WM_MOUSEMOVE` about every 0.4 s at a stored position.** It carries the game's own last
  position, not the cursor, so mapping it again halved an already-mapped value (the jump upwards). Stage 2 never saw
  this because its posted moves needed no mapping. The build now maps only messages Windows made from the cursor
  (`lParam` equal to `pt` in client coordinates, or to `pt` itself for the wheel) and passes the others on unchanged.
  In 30 s of use, about 2,400 messages were mapped and about 100 synthetic moves passed on.
- **Result:** hover, tooltips, clicks, map drag, the path preview, the wheel and scroll-bar drags all follow the
  cursor at 2x. No exception was logged.

**What this decides.** With `ui_clip_scale`, `ui_mouse_scale`, the layout write and ScreenResize (with EUI's tech tree
fix), the game can be used at 2x. What is still missing for a feature is the part done by the local tools: writing
the layout size, the ortho matrix and `g_Viewport`, firing ScreenResize, and doing both again after every run of the
video-mode function (a window resize or a mode change rewrites the fields).

**`ui_scale`: the layout write and the re-layout without local tools (2026-12-05, the turn-91 save) [L].** A third ini
key, `ui_scale` (percent; 200 = 2x; 0 = off), makes the compositor do what `stage1.py` and the Lua channel did:
- **The write.** The Present tick writes `+0x644/+0x648`, the ortho matrix at `+0x5F4` and `g_Viewport` (catalogue
  symbols `uid_uimanager`, `cam_viewport`) once the map camera reads `VPCAM_OK`, again whenever the EXE has written the
  client size back, and writes the full size back when the game ends. s is capped so the layout stays at least 768
  high. `ui_clip_scale` and `ui_mouse_scale` act as if set.
- **The re-layout.** The compositor has no Lua, and the proxy's Lua runner would mean a proxy build paired with the
  server. Instead a small in-game add-in in the Community Patch, `Core Files/New Lua/UIScaleWatch.lua`, fires
  `Events.SystemUpdateUI(ScreenResize)` when `UIManager:GetScreenSizeVal()` has differed for 10 frames from the size of
  the last ScreenResize. The engine's own size changes come with their own ScreenResize, so it is inert without VP64.
- **Result:** the UI scaled to 2x by itself on load, at 2554x1560 and at 5114x2120, with clicks and hover right.
- **The end of a game.** The camera status stays `VPCAM_OK` in the front end, and the EXE unloads the game DLL (the
  proxy) only once the main menu is already up (its show handler runs `Modding.ActivateDLC()`), so neither marks the
  end in time: two builds that used them left the main menu at 2x. The game is now taken to be on while the camera
  block's map grid is valid (`gridValid`, the cut tap's `NO_GRID`): it goes as the game ends, while frames are still
  presented, and the full size is written back then. With that, the main menu came back at normal size [L, VP64 0.1b7].
- **A crash it caused, fixed.** The proxy's FixSmoothWheel (ticket 0755) already holds the EXE's `PeekMessageW` import
  slot, so `ui_mouse_scale`'s hook chained to the proxy's thunk and, after the proxy unloaded at Exit to Main Menu,
  called into the unloaded image. The same loader notification now switches the hook to user32 when that happens.
- **Not caused by this [L, a control run with the original files, no scaling code]:** a crash at Exit to Main Menu
  (an access violation returning into the unloaded proxy at the instruction after FixSmoothWheel's thunk calls the
  previous `PeekMessageW`: the unload happens while the thunk is on the stack), at the first or second exit, and
  combat hanging for 22 s until route S disarms (`combat hold: ... never started by the server`). Both happen
  without UI scaling. On VP64 0.1b7 (installed later the same day) both remain: the crash is at the same place in the
  new proxy (after `PeekThunk`'s call to the previous `PeekMessageW`), and one ranged attack on the turn-91 save still
  disarms route S while other attacks animate. Because of the crash, the rescale on a second load after Exit to Main
  Menu is not yet confirmed (the first load's scale and a second game in a fresh process both work).

## 7. Higher-resolution textures later: static checks (2026-12-05) [C: Ghidra of build 26577625 unless marked]

Question: with the scaling of section 6 (the UI drawn at full resolution from a smaller layout), can textures be
replaced by 2x versions without breaking layouts? Two checks, by behaviour (VAs local, D202):

**Images (Image, Grid/nine-patch and the other sprite-based controls).** `UIManager::GetTexture(name)` returns a
cached texture object (cache by name, with a reference count). At load it stores the texture's width and height as
integers in the object, from the EXE's own DDS header parse (the EXE does not load textures through D3DX: only
`D3DX11SaveTextureToMemory` is imported). Every texture coordinate is computed from those stored values: the sprite
update divides the control's pixel `TextureOffset` and `TextureSize` by them, the grid layout does the same, and
`SetTextureAndResize` sizes the control from them. The GPU texture's real size is not read on these paths; sampling
uses the resulting normalised coordinates. The EXE already has a case where the stored size is not the GPU texture's
size: a file carrying a block tag with a factor n gets a companion index texture and a stored size of the companion's
dimensions times n [C; what the scheme is for: I].

So a dropped-in 2x file breaks layouts (its stored size doubles: offsets land in the wrong place and self-sized
controls double), **unless the stored size is the logical one**. Ways to get that:

| Route | How | Rules |
|---|---|---|
| A. Seed the cache (recommended to probe) [I] | The proxy calls the EXE's own `GetTexture` for each replaced name early on the main thread, writes the logical width and height into the returned object, and keeps a reference. Every later request for that name returns the cached object, so texture coordinates come out right when each control sets its texture. Re-seed for each new front-end Lua state (the proxy already sees them) | Data writes plus a call of an EXE function by address, the precedent of D136. No code bytes |
| B. Hook the load | Adjust the size inside `GetTexture` after the parse | Code bytes: only under `[Extras] FullExeOptimizations` (D228), and the patch must work without it |
| C. Assets and XML only | Give `TextureOffset`/`TextureSize` in the 2x texture's pixels in every XML, Lua call and icon-atlas row, keeping control `Size` logical | No patch code, but edits across VP, EUI and every UI mod |

To verify for A: that the cache is not flushed while the proxy holds its reference (and when it is flushed:
re-seed); that nothing else reads the stored size (no other reader found on the image paths checked: Image, Grid,
SetTextureAndResize); skip the block-tagged textures.

**Fonts.** `.ggxml` fonts are pre-rendered glyph textures plus metrics. The loader requires the texture `width` and
`height` to be declared in the `.ggxml` (it refuses the font with an error otherwise), and the glyph parser computes each
glyph's texture coordinates once, at load, as its pixel rectangle divided by those declared values; glyph quad sizes
come from the `.ggxml` metrics. The font texture's real size is not read there. So **a 2x font texture with the
unchanged `.ggxml` works**: no patch code, an asset swap through the mod file system [L, 2026-12-06: all the font
textures at 2x in a package folder, `ui-fonts-2x.md`; replaces "[I until a live test with one 2x font texture]"].

**Unchanged by this:** scaling first (sections 2 and 6), textures as a later extra; D83 still rules out shipping game
art or upscales of it (original art, a separate pack, or 2x versions generated on the player's machine); 2x textures
cost four times their memory, so replace selectively and measure. *Corrected 2026-12-05: this said "in the 32-bit
EXE". Texture pixel data lives in VRAM, not in the EXE's address space: a scan of all 2,640 MB committed found 0.1 MB of
DDS-form data, and the GPU counters gave 1,368 MB dedicated and 62 MB shared system RAM for the whole stock game, world
and UI together (`../04-memory-investigation/ownership-and-ceiling.md` 7). There is no UI-only figure; it can be
measured by summing the stored size and format of every object in the UIManager's texture cache in a live game, or by
summing the UI `.dds` files of the install.*

## 7a. Tests (2026-12-06) [C: this repository's tests; no game run]

The UI scaling logic moved out of `shell_composite.cpp` into `shell/composite/ui_scale.cpp` / `ui_scale.h` unchanged,
except for one fix below, so that it can be tested without the game. The composite keeps the parts that need its own
state: the build table, the camera's view of a game, the Present tick, the log and the SEH guards. Tests, as
CONTRIBUTING.md 5 asks (a failing test for each fix, negative cases, an ASan run):

- `shell/tests/ui_scale_test.cpp` (a unit program; `test_ui_scale.py` starts it on the hidden desktop). It covers:
  - the layout and its 768-high cap, the projection and the data write;
  - the scale's state over game sequences: the first write on the map camera, kept through the Strategic View, written
    again after the EXE's own write, the full size back when the map grid goes, a game DLL unload and the wait for a new
    load, the front end never scaled;
  - the clip factor and each draw's viewport transform;
  - the clip scan on a synthetic PE image with test blobs (no EXE bytes);
  - the programs' objects;
  - the per-draw constant buffer on a WARP device;
  - the mouse mapping through a scripted PeekMessageW;
  - the hook chained to a real DLL (`ui_peek_peer.dll`), then that DLL unloaded.
- `test_host.exe` gained `--fake-ui` (a UIManager written as the EXE's video mode writes it), `--fake-grid-off-on`
  (the end of a game), and `--fake-peek` / `--fake-peek-peer` / `--fake-peek-unload-on` (the fake image's own
  PeekMessageW import, with a stand-in for the proxy's thunk in it, unloaded on request). `test_ui_scale.py` runs the
  composite with them:
  - 1920x1080 at 200 % gives 1365x768, with the projection and g_Viewport;
  - a window resize gives 1600x900, then 1365x768 "written again";
  - the grid going brings the full size back, and the next grid scales again;
  - the mouse probe at the client centre arrives at 682,384 and stays there, while the re-posted probe is left alone;
  - the game DLL stand-in unloaded: the hook goes to user32, the host runs on to a normal exit, and the scale waits for
    a new load;
  - the refusals and the shipped defaults (all off).
- `shell/tests/test_ui_scale_watch.py`: `UIScaleWatch.lua` in Lua 5.1 (lupa), plus its modinfo and civ5proj entries.
- **Each fixed bug put back makes the unit test fail** (a local mutation script, not committed). The bugs put back:
  - no rechain (it crashes, as at Exit to Main Menu);
  - no lParam == pt filter;
  - the handle searched from the push;
  - the `push 0` match;
  - the scale kept without a grid;
  - an unload not ending the scale;
  - no viewport origin;
  - no restore after the draw;
  - no 768 cap.
- Runs: `test_ui_scale.py` 16 of 16 in the plain build (three runs in a row, 15 tests then) and under ASan (no report).
  `test_ui_scale_watch.py` 8 of 8; three bugs put into the Lua file are caught too. The full `shell/tests` suite on the
  branch before this change: 483 passed. Every failure was either environmental or upstream's own:
  - environmental: other builds' outputs not set, unexported evidence and tools, the harness module, numpy and lupa
    not installed then;
  - upstream's own: `test_landmark_box`'s wiring check fails on upstream master too.
- The full `shell/tests` suite under ASan (`build.cmd asan` of commit ccb9a39a5, run through `tools/memcap.py`, numpy
  and lupa installed): 608 passed, 67 failed, 37 errors, 11 skipped, and **no ASan report**. Every failure and error
  is one the plain build also has, all of the kinds above. None is in `test_ui_scale.py` or `test_ui_scale_watch.py`.
  Correction: `test_landmark_box`'s golden-EXE check does not fail for want of the local tables or golden copies (both
  are on this PC, outside the repository): it fails at `from tools.harness import exe_build`, the harness module that
  is not exported. With a local stand-in for that module (`golden_install` and `EXE_NAME` only, not committed) and
  `C5_EXE_TABLES` set, it passes, and so does `test_exe_tables_shell_b`. Re-running the 23 files with failures that way
  under ASan gave no ASan report; 11 files that had failed to collect now ran, and their failures name reader programs
  that are not built (`C5_WATER_READER`, `C5_ICE_READER`, `C5_SHADOW_READER`, `C5_OVERLAY_READER`) or tool scripts
  that are not exported (`bake_reader.py`, `bake_coverage.py`).
- **A latent fix found while moving the scan:** a program whose blob is absent from the image has blob address 0, and the
  old match `blobVa[k] == v` took any `push 0` followed by a call and a store as that program's create site. That
  handle could name any pixel shader, which would then have its register 2, 3, 6 or 21 rewritten as a clip rectangle on
  every draw. It never fired: both builds hold all 33 blobs ("33 of 33 clip programs found" in every live log). A blob
  must now have been found before its address is matched.
- **A second opinion on the coverage (2026-12-06):** Codex (codex-cli 0.174, read-only sandbox) reviewed the tests of
  this branch's UI scaling commits only. It named six material gaps; each held up against the code, and each now has a
  test:
  1. the composite's own clip path was never run: the unit program calls the helpers directly and the stand-in image
     had no clip program. `test_host --fake-ui-clip` lays one into the fake image: a synthetic container (`DXBC`, the
     size, zeros and five bytes chosen so that its FNV-1a is a table entry's; no shader code, nothing of the EXE), its
     create site and handle in two sections, and the build's `uf_ps_obj` table, whose slot gets a probe shader once a
     file appears. The probe writes the register it read into a float target, on the immediate context and on a
     deferred one. `test_clip_draws_scaled_through_the_composites_own_hooks` checks: off until the object is there;
     then scaled for the probe's draw only; another program on the buffer, and the buffer afterwards, as the host
     wrote them; unscaled again when the map grid goes;
  2. EUI's tech tree fix had no test: `test_eui_techtree_resize.py` runs the two production chunks of `TechTree.lua`
     in lupa, with the real `UIScaleWatch.lua` and an engine stand-in that re-lays out after the event. It also checks
     the XML stack;
  3. the layout-write exception was not run: `--fake-ui-readonly` puts the UIManager on a read-only page. That gives
     one exception line, the scale off, g_Viewport untouched, and the host running on;
  4. the Strategic View was only a unit-test boolean: `--fake-strategic-on` keeps the scale and the mouse, and a
     resize under NOT_MAP is scaled again;
  5. the clip shadows across contexts: the unit program's `contexts` section writes one buffer on two deferred
     contexts, and each draw gets its own context's bytes;
  6. `ui_mouse_scale=1` on its own: `--fake-ui-layout` leaves a smaller layout, and the probe is mapped to it.

  Each gap put back as a bug (12 bugs, a local script, not committed) makes its new test fail. The bugs:
  - the clip never switched on;
  - no restore in the Draw hook;
  - no shadow from the Unmap hook;
  - the exception not ending the scale;
  - NOT_MAP not a game view;
  - `ui_mouse_scale` ignored;
  - shadows per buffer only;
  - the XML ID gone;
  - the row offsets swapped;
  - the fit in the event itself;
  - the frame handler never removed;
  - the full refresh not laying the stack out.

  Runs: the three UI test files 35 of 35 in the plain build (the unit program 775 checks). The full `shell/tests`
  suite under ASan with the stand-in module and `C5_EXE_TABLES`: 764 passed, 177 failed, 28 errors, 11 skipped, no ASan
  report. No failure is new against the earlier ASan runs, and none is in the UI scaling tests.

  Judged not material by Codex and left: more mouse message kinds, more `UIScaleWatch.lua` cases, the import slot's
  protection failure and a Windows without loader notifications, and the 8-shadow and 4-open-map limits.
- Not tested: an exception in a clip hook (it needs an object freed in the middle of a draw), an import slot that is not
  writable, a Windows without LdrRegisterDllNotification, and the shadow and open-map limits. These are in the error
  table of `shell/README.md`.

## 7b. Live run of the tested build (2026-12-06) [L: build 26577625, VP64 0.1b7, Windows 11, 5114x2120 windowed]

The setup:
- The build of 7a's commit, with `ui_scale=200`, `UIScaleWatch.lua` and the EUI tech-tree fix installed over a clean
  VP64 0.1b7, then put back by SHA-256.
- Driven unattended: launch, load, posted keys, real clicks (SendInput, so the cursor moves and the messages carry its
  position), and the composite's own frame dumps. The driver was rebuilt from `../06-tooling-and-workflows/` and is
  kept outside this repository.
- The save: William_0091 (turn 91), with CP, VP and EUI.

| Check | Result |
|---|---|
| load | `layout 2557x1060 written (... camera OK)`; UIScaleWatch fired one ScreenResize; 33 of 33 clip blobs, 29 with a create site, 29 objects; the PeekMessageW hook on top of the proxy's thunk; clip draws scaled |
| window resize from outside (SetWindowPos, also with WM_ENTERSIZEMOVE / WM_EXITSIZEMOVE posted) | the game does not run its video-mode function: no ResizeBuffers, the layout untouched, the 5114x2120 frame squeezed into 2560x1440. **The same with `ui_scale=0`** (the UI then still reports 5114x2120), so this is the game's own behaviour (as `insertion-point-and-frame-structure.md` already said: "the game stretches") |
| Alt+Enter (real input) | nothing happens |
| Options > Video Options in game | "Video options may not be changed while in game." |
| Strategic View (F10) | camera NOT_MAP, the scale kept, the UI correct |
| F1-F9 (Civilopedia, economic, military, diplomacy, social policies, tech tree, notification log, victory progress, demographics), the game menu, Game / Interface options | drawn correctly at 2x, clipping right |
| leader screen (Dido, from the diplomacy overview) | the 3D scene fills the height (pillarboxed at 16:9 as the scenes are), dialog and buttons correct |
| real clicks (menu items, tabs, Cancel, Exit, Yes) | each landed on its control; `27 messages mapped, 74 left as they were (last 30 s)` (the 74: the EXE's own re-posted moves) |
| a real double-click | passed through the hook; the log does not count double-clicks apart |
| Exit to Main Menu | `layout 5114x2120 full size back (the map grid is gone: the game ended)`, clip and mouse off; then the pre-existing crash at the proxy's unload (CvGameCore_Expansion2.dll unloaded, offset 0x101E79, as in the control runs of 2026-12-05 without this feature) |

So a window resize, a full-screen toggle or a resolution change cannot happen while a game is on screen. The video-mode
function then runs only in the front end, where nothing is scaled. The "written again" path is there for an EXE write
that this run could not cause (7a tests it on the stand-in).

Not run:
- a second game in the same process, blocked by that crash;
- `ReloadUI`, because the game has no in-game language option, so only a tool or a mod can call it;
- the non-EUI tech tree, because EUI is installed in the game's own `Assets/DLC/UI_bc1`, so a run without it needs
  the install changed.

### 7b.1 Second live round: soak, other scales, minimise, full screen (2026-12-06) [L: same setup as 7b]

Four launches of the same build, each with the files put back by SHA-256 afterwards:

| Run | Result |
|---|---|
| 25 turns at 2x (turns 91 to 116, ended by the driver, AI leader screens refused) | every turn ended; no EXCEPTION or DISABLED line; EXE private memory 1,533-1,577 MB throughout; clip draws scaled about 425,000-535,000 per 30 s with 2 constant buffers; the research popups, the "Greatest Builders" popup, notifications, turn banners and the ranged-attack preview drawn right; the layout written once and never again |
| `ui_scale=150` at 5114x2120 | `layout 3409x1413 written (... scale 1.500 ...)`, clip factor 1.5001 x 1.5004; map, tech tree and menu right; a real click on OPTIONS opened it |
| `ui_scale=200` in a 1920x1080 window | client 1914x1040; `layout 1413x768 written (... scale 1.354, capped so the layout stays 768 high ...)`; map, tech tree and menu right; the hovered menu item highlighted under the real cursor, and a real click landed |
| minimise and restore (windowed, ShowWindow) | `ui mouse scale: off (... client 0x0)` while minimised, `on` after; the layout kept; a real click on a popup's Continue landed |
| exclusive full screen (`FullScreen = 1`, 5120x2160; the swap chain made with windowed 0) | `layout 2560x1080 written`; a real Alt+Tab, and a minimise and restore of the window, made no ResizeBuffers call and no layout write; the UI right afterwards |

So on this machine no in-game event ran the video-mode function, not even in exclusive full screen. The
"written again" path is still tested only on the stand-in (7a).

A side effect of the soak: the game keeps the newest 25 autosaves, and the run's turns replaced the older ones in the
user's autosave folder. Later runs should keep their autosaves apart (the driver now copies them before a run and puts
them back after).

### 7b.2 Full screen: the EXE's re-posted move mapped again (Task 27, 2026-12-07) [L, VP64 build b80b528b1]

The owner played by hand in full screen at 2x and found three problems. Hover tooltips went after about a second. The
game's mouse jumped towards the top left, further at each hover. The Options menu's Interface Size did not take. The
windowed live rounds (7b, 7b.1) could not show any of them:
- **The cause.** The EXE re-posts the position it last read as a `WM_MOUSEMOVE` through its `PostMessageA` import,
  about every 0.4 s (6b). That position is in layout pixels. Windows gives a posted mouse message its `lParam` as `pt`
  (measured: posted at 3749,245, peeked with pt 3749,245 while the cursor was at 3752,282). In a window the client
  origin is not the screen's, so the re-post's position does not match `ScreenToClient(pt)`, and the hook left it alone
  (the 74 per 30 s above). In full screen the client is at the screen origin, the two match, and the hook mapped the
  re-post again. A diagnostic build logged the chain with the cursor at rest: the EXE posted 140,56 and read 70,28,
  then posted that, then 35,14, 17,7, 8,3, 4,1, 2,0, 1,0 and 0,0. In the owner's session every 30 s line said
  `0 left as they were`. The windowed runs said about 75. The OS cursor never moved: no `SetCursorPos`, `ClipCursor` or
  `SendInput` call came from the process. Only the game's position moved. After the first halving the hover lost its
  control, so the tooltip closed. The pulldown's entries could not stay hovered either: the proxy logged no
  `the game set UIScale` line in any of the owner's sessions.
- **The fix.** The hook also takes the EXE's `PostMessageA` import slot (`UiMouse_InstallPost`, with the same
  loader-notification guard as `PeekMessageW`). Each mouse message the EXE posts to the game window is recorded before
  it is posted. The `PeekMessageW` hook leaves a recorded message as it was, and takes the record when the message
  leaves the queue (`PM_REMOVE`; the EXE peeks with `PM_NOREMOVE` first). A record expires after 5 s, and at most 64
  are kept. The 30 s line now says how many of the messages left unmapped were posted by the EXE.
- **Result (full screen, 5120x2160, 2x, UI art on, one run).** With the real cursor held on the top panel's gold,
  `HasMouseOver()` stayed true for 9.6 s, and the gold tooltip was still up at 4 s. The 30 s lines read `about 75 left as
  they were (... of those, 75 posted by the EXE)`. Real clicks opened Options, then the Interface tab, then the
  pulldown. Picking 1.5x logged `the game set UIScale 2 (150 %)` (proxy), then `layout 3413x1440 written again` and
  `ui art: size 150%: 580 textures switched` (composite).
- **Tests:** `ui_scale_test` section `posted`, and the stand-in's `--fake-peek-fs-repost` (test_ui_scale.py
  `test_mouse_the_exes_full_screen_repost_left_alone`). Both fail with the record check turned off.
- **A pitfall for live mouse tests on this PC:** the desktop is scaled and the game is DPI-aware. A helper that moves
  the real cursor must call `SetProcessDPIAware`, or its coordinates are 1.5x off.

## 8. Next steps (2026-12-05)

On a Windows machine with the game: a claimed pool instance or a test copy where there is one. *Stages 1 and 2 ran
on a contributor's own Steam install, with their consent, without changing any game file or save (6a).*

1. ~~Stage 1~~ done (section 6a): it passes, re-layout comes from ScreenResize, and scissors are in layout pixels.
2. ~~Stage 2~~ done (section 6b): with divided mouse coordinates, picking, anchors, hover, clicks and tooltips are all
   right, and the scaled values survive a minimise. Still open: `WM_MOUSEWHEEL`, drags, and a live check that a window
   resize or a windowed/full-screen toggle rewrites the fields (expected from Stage 0).
3. ~~Scissors~~ tried (section 6c): the EXE sets no scissor rectangles, and test 2 (6c) found no GPU clip at all.
   **Cause found and fixed (6d):** the clip is a pixel-shader test against a rectangle in layout pixels, and
   `ui_clip_scale` scales it for all 11 clip programs. The tech tree, Civilopedia, city screen, policies and economic
   overview draw correctly at 2x. The mouse is mapped in the same build (`ui_mouse_scale`, 6d), so s = 2 can be used.
   ~~The layout write and ScreenResize in the compositor~~ done (6d: `ui_scale`, with `UIScaleWatch.lua` for the
   re-layout and the end of a game by the map grid; tested in 7a). Live (7b, 7b.1): the leader screen, the Strategic View,
   the overviews, a 25-turn soak, 150 %, the 768-high cap and exclusive full screen pass; a resize or mode change does
   not happen in game. Still open: a second game after Exit to Main
   Menu (blocked by the proxy's exit crash) and the non-EUI tech tree.
3a. **ScreenResize side effect (6d):** the event itself misplaced icons in the tech tree until a reload. A narrower
   trigger does not help (the tree must be re-laid out too); `ReloadUI` crashed the game. **Fixed in EUI's tech tree
   (6d): stable icon-stack layout and a scroll-bar fit after ScreenResize.** Next: survey the other Lua-built screens
   (city screen, leader screen, Civilopedia, EUI panels) after a ScreenResize. The redirect of section 2 remains the fallback, since it makes every layout-pixel clip right at once.
   Then test the tech tree, the unit list and other scroll panels, the leader screen and the city screen.
4. **Texture memory:** sum width x height x format of every object in the UIManager's texture cache in a live game
   (exact), or the UI `.dds` files of the install (upper bound); record it in `../04-memory-investigation/`.
5. **Fonts:** one 2x font texture with its unchanged `.ggxml`, through a mod, as the live test of section 7.
6. The 4390913 VAs of the new functions, if that build is to be supported (`tools/exebuild/gen_table.py` with a 4390913
   copy).

## 9. Fractional scales: supersampling, and linear-filtered 2x art (2026-12-10) [O: a simulation; C: this repository's tests]

**The question (the owner's).** 1.5x looks soft. Would drawing the UI at a whole multiple and shrinking it on the GPU
(as macOS does for its scaled Retina modes) be sharper?

**Not with the art we have.** The UI is not drawn small and stretched: the projection (section 6) rasterises every quad
at full resolution, so only the textures are resampled. A simulation of text at s = 1.5 (D3D11 pixel centres, glyphs at
whole and half-pixel offsets, each method scored by RMSE on 0-255 against the outline area-sampled per screen pixel; a
scratch script, not committed) gave:

| Method | RMSE | spread over offsets |
|---|---|---|
| direct, 1x glyphs, bilinear (stock) | 23.6 | 0.9 |
| direct, 2x glyphs, bilinear (the 2x fonts with `ui_mip_bias`) | 6.6 | 0.6 |
| direct, 2x glyphs blending toward their 1x mip (no bias) | 12.8 | 0.9 |
| macOS style: a 2x-layout target, 2x art 1:1, shrunk 3/4 (area / Lanczos) | 7.5 / 5.8 | 0.8 / 0.3 |
| supersampled at 3x layout with the 2x glyphs, then 2:1 | 9.3 | 0.5 |
| supersampled at 3x layout with 4x glyphs, then 2:1 | 2.5 | 0.5 |
| direct, 1.5x art, point (the art switch's 150 store) | 22.1 | **36.7** |
| direct, 1.5x art, linear | 10.4 | 17.6 |
| direct, 2x art, linear | 6.6 | 0.6 |

A 2x texture drawn 1:1 and shrunk with one bilinear tap is the same arithmetic as sampling it directly at 1.5x, so the
macOS route only matches what the projection already does; supersampling with the 2x art filters twice and is worse,
and wins only with 4x art at four times the pixels (and an offscreen UI target, premultiplied blending, the popup
dimming's back-buffer read). The fonts are already near the best possible. **The art is not:** the 150 store is
point-sampled, so a quad at an odd layout coordinate lands on a half pixel and its art is drawn half a pixel off
(crisp, but uneven, with possible one-pixel seams in nine-patches), and the 150 art is itself an upscale of 1x.

**The prototype: `ui_art_linear`** (`[composite]`, 0 shipped, experimental). At a scale between whole sizes the art
switch takes the smallest built whole size above it (`UiArtPickPctWhole`: 200 at 125, 150 and 175), and each UI draw's
pixel-shader slots 0-3 that hold a substitute (`UiArt_SubstituteMask`) sample through a copy of their sampler with point
minification and magnification made linear, the mip filter and `ui_mip_bias` kept (the mip bias's copies, keyed by
sampler and filter). The UI's shaders pair texture n with sampler n (the RenderDoc captures' UI pixel shaders: t0/s0 the
tagged path's index texture, read with `sample_l` at texel centres, t1/s1 the atlas or the plain texture), and a
substitute is never an index texture, so the tagged path keeps its point sampler. Anisotropic and already-linear
samplers are left alone. Without the art, its store or the draw hooks, the store is picked as before, so 2x art is never
drawn point-sampled at 1.5x. Tested offline (ui_art_test `pick`, `held`; ui_scale_test `art linear`).

**Live A/B (2026-12-10) [L: build 26577625, CP + VP + EUI, the turn-91 save, 5114x2120 windowed, UIScale = 2 (1.5x,
layout 3409x1413)].** A full install of vp64-ui-scaling 41c88d16d with this composite (proxy, helper and server pack as
the manual-play set, the 150 and 200 art stores, the art package and the 2x fonts), all through civ5-dev-tools
gameinstall and restored after. Side A `ui_art_linear=0`, side B `=1` set while the game ran; the HUD, city screen,
tech tree and policies were captured from the presented frame on each side (pictures local only).
- **The switch:** at B the art went from the 150 store to the 200 store (583 textures, 5 not in the store, 0 failed,
  0.7 s) and the point samplers of the art slots got linear copies (`filter 0x0 -> 0x14 for UI art`); about 1.6 to 2.3
  million UI draws per 30 s sampled art through them. No exception; 120 fps (v-sync) on both sides.
- **What it looks like:** side A's frames show the uneven point sampling the simulation predicts: staircase steps of
  alternating width on the city banner's gold curve and its arrow, and outlines of varying thickness (the red cost
  pill's border thicker on one stretch, a step in its bottom edge). Side B draws the same curves and borders evenly, of
  one thickness, slightly softer. Building and tech icons are close to identical, B a little smoother at the rim.
  Text is unchanged (the fonts are not art substitutes).
- **The atlas fringe risk:** not seen on the tech tree's packed small icons or the city screen's icons.

So for 1.25x-1.75x, `ui_art_linear` with the 2x store is the better default than the 150 store point-sampled; it also
makes the 150 store unnecessary at those sizes when a 200 store is built (installer disk). Not covered: the other
fractional sizes (1.25x, 1.75x) live, a non-EUI run, and screens beyond the four surveyed.

## 10. Text at fractional scales: a font at the scale, drawn texel-aligned (2026-12-10) [O: a simulation checked against a live frame; C: the shaders of the RenderDoc capture]

`ui_art_linear` does not touch text: in the A/B of section 9 the text pixels are identical (the fonts are their own 2x
package). Text is what looks soft at 1.5x today, so this section asks where its softness comes from and what removes
it. *Superseded by 10.1 (the live prototype): the EXE samples fonts with a point filter, not bilinear, so the
"resampling blur" below does not occur in the game and the snap changes nothing visible.*

**The model, checked live.** The font spike's draw model (`gpu_sim`: glyph quads at whole layout pixels times s, D3D11
pixel centres, bilinear; here with snap modes) drawing `Turn: 91` with today's 2x texture matches the live 1.5x top bar
with a normalised correlation of 0.954 (TwCenMT16; the other sizes 0.11 to 0.43; the other pen phase 0.880), on the Base
layer alone.

**Where the softness comes from.** Glyph metrics are whole layout pixels (`u v width height originx a b c` in the
`.ggxml`), so at 1.5x every glyph starts on a whole or a half pixel. But the pen phase is the smaller part: the outline
sampled per screen pixel without snapping (the "ideal" of `ui-fonts-2x.md` 6) is nearly as crisp as with it. The larger
part is the **resampling**: a 2x texture minified to 0.75 through a bilinear filter adds a blur of about a texel on top
of the coverage the texture already holds. A texture made at the scale itself removes that resampling, but only if each
screen pixel centre lands on a texel centre; drawn as today (half pixels, and for 14 pt half texels too) it is the
worst option, because every sample then averages two texels.

Simulated at 1.5x, two lines (`10 Turns until a New Citizen is Born`, `+19 125 63% (24/19)  Turn: 91  600 BC`), both pen
phases (fuzz: the share of inked pixels that are 15-85 % covered, lower is crisper; acutance: mean squared gradient per
unit of ink, higher is crisper; rmse against the outline at the same placement):

| 1.5x, TwCenMT16 (TwCenMT20) | fuzz | acutance | rmse |
|---|---|---|---|
| today: 2x font, quads on half pixels | 0.54 (0.44) | 159 (144) | 29.7 (15.9) |
| 2x font, every quad corner rounded to a pixel | 0.53 (0.45) | 161 (150) | 31.5 (14.2) |
| 2x font, quad moved whole to a pixel (size kept) | 0.50 (0.43) | 174 (153) | 32.8 (13.3) |
| 1.5x font, quads on half pixels | 0.65 (0.57) | 139 (125) | 30.8 (28.1) |
| 1.5x font, every quad corner rounded | 0.58 (0.50) | 153 (139) | 21.5 (18.8) |
| **1.5x font, quad moved whole onto the texel grid** | **0.42 (0.40)** | **204 (169)** | **0** |
| the outline per pixel, not snapped | 0.45 (0.41) | 194 (167) | 0 |
| Tw Cen MT through FreeType, hinted, whole-pixel pens (25 px; 29 px) | 0.40 (0.41) | 199 (176) | - |

The bold row is exactly the outline at whole pixels (rmse 0): each pixel is one texel, holding the outline's coverage of
that pixel. It is as crisp as Windows' own hinted rendering of the font at that size (FreeType here, only as a yardstick
from the installed `TCM_____.TTF`; nothing ships from it) and 22 % (16 pt) / 10 % (20 pt) less fuzzy, 28 % / 17 % sharper
than today. Rounding each corner (what `ui-fonts-2x.md` 6 tried as "snapped quads") changes the glyph's size by up to a
pixel and resamples again, so it barely helps; that is why that study found snapping useless. Moving the whole quad is
what helps. What is left after it: stems one or two pixels wide by where the outline's edges fall (no hinting); the
generator could grid-fit vertical stems at the scale as it already fits the capitals' band (not tried).

**How the game could draw it.** The UI vertex shaders of the capture (`vs_1187`, `vs_1275`; `vs_1283` is the
world-anchored one) all compute the position as `v0 * cb0[i].xy + cb0[i].zw` through the projection in CB1 and the texture
coordinate as `v1 * cb0[j].xy + cb0[j].zw`. For a quad drawn at one texel per pixel, pixel position P and texel position T
grow together, so `d = P - T` is the same at all four corners; moving each vertex by `round(d) - d` moves the whole quad
onto the texel grid without changing its size, from per-vertex data alone. That is a twin of the UI vertex shader
with four more instructions and a small constant buffer (viewport size, the bound texture's size, an on switch). The
compositor already hooks `CreateVertexShader` and `VSSetShader` and compiles shaders at run time with the system's
`d3dcompiler_47` (`fow_models.cpp`), and its art switch knows at each draw whether a substitute is bound
(`UiArt_SubstituteMask`).

Font textures at the scale: `vp64fonts` draws from the fitted outline at any K (the spike's `render_tex.base` is the same
recipe); 512 x s is a whole number at 1.25, 1.5 and 1.75. They cannot go in the font package (its mip levels must halve
from 2x), but they can go in the art store as substitutes of the 2x package's textures, picked by the applied scale like
the art. Only text would be snapped: separate glyph quads have no shared edges, while nine-patch pieces moved by
different amounts could open one-pixel seams, so art stays on `ui_art_linear`.

**A prototype would need to settle [I until then]:** which UI vertex shader draws text and whether its texture
coordinates are normalised (one draw in RenderDoc, or a log of the bound shader at font draws); the generator at K = 1.25,
1.5, 1.75 and its store layout; the twin shader and its switch per draw; then the live A/B on the same screens, including
the 14 pt sizes whose glyph rectangles start on odd pixels (half texels at 1.5x, handled by the same rule) and text in
scrolled or clipped panels.

### 10.1 The prototype, live (2026-12-10) [O: live frames at 1.5x, turn-91 save, full install; model fits]

**Built** (branch `claude/ui-art-linear`, never committed, removed after this test; a local copy of the patch is in the
git-ignored `64bit/build/removed/`): `vp64fonts --scale 1.5` (one 768 x 768 level per texture, drawn from
the fitted outline at K = 1.5, `RenderBaseAt`; 1062 font checks pass); `composite/ui_text.cpp`, ini `ui_text_snap` (0
shipped): at each draw with an A8 2D view in pixel-shader slots 0-3, a generated pass-through geometry shader for the bound
vertex shader's output signature (bytecode read from the EXE's renderer tables, `UnitFilter_VsBytecode`) moves each
triangle drawn one texel per pixel by `floor(e + 0.375) - e`; values 2-4 are diagnostics (passing / failing triangles drawn
6 px right; every triangle moved). ui_text_test (WARP): 32 checks. The test installed the 1.5x fonts in place of the 2x
package (same file names), the rest as the manual-play set (`c5-rc/vp64-work/textsnap/install.sh`), everything restored.

**It engages as designed.** The log: two vertex shader signatures draw text (`TEXCOORD0, COLOR0, SV_POSITION` and the
same with `TEXCOORD1`), both got a geometry shader, none refused; 154 font draws in 30 s, the font in slot 0, the viewport
the full client. Diagnostic 2 moves every glyph of the top bar, diagnostic 3 none: all text is drawn one texel per pixel.

**But the game samples fonts with a point filter.** Rendering `Turn: 91` from the real textures under four models and
correlating with the live crops:

| live frame | best model (NCC) | runner-up |
|---|---|---|
| today: 2x font | 2x, point (0.973) | 2x, bilinear (0.951) |
| 1.5x font, snap on | 1.5x, point (0.9986) | 1.5x, point, other phase (0.976) |
| 1.5x font, snap off | 1.5x, point (0.993) | 1.5x, point, other phase (0.982) |

The model of section 10 (bilinear, 0.954) was the wrong one. With a point filter a draw at one texel per pixel takes one
texel per pixel at any phase; the snap only decides which neighbour wins at an exact half (11 % of text pixels differ
between snap on and off), never a blend. And today's 2x font is not blurred by resampling: it is point-decimated, every
pixel one texel of the 2x texture.

**Measured** on the live frames (the text's brightest channel, normalised to background and ink; fuzz and acutance as
above):

| region | today, 2x font | 1.5x font, snap off | 1.5x font, snap on |
|---|---|---|---|
| `Turn: 91  600 BC` (top bar) | 0.39 / 206 | 0.53 / 174 | 0.53 / 174 |
| `+19 125 63%` (top bar) | 0.42 / 135 | 0.50 / 112 | 0.50 / 112 |
| `10 Turns until a New Citizen is Born` (city) | 0.40 / 164 | 0.50 / 148 | 0.50 / 149 |
| Gold ... Culture labels (city) | 0.64 / 64 | 0.66 / 58 | 0.66 / 58 |
| State Treasury / Forge (city, right) | 0.56 / 103 | 0.59 / 93 | 0.59 / 93 |

The 1.5x font is the antialiased outline at the final size, so it has more partly covered edge pixels than a point
decimation of the 2x one, whose edges are harder but whose stems vary by a pixel (aliasing rather than blur). At native
size the two are hard to tell apart (`c5-rc/vp64-work/textsnap/cmp/AB-*.png`). Today's live text already measures about
as crisp as hinted FreeType at that size (0.40).

**Verdict: no.** Neither a font at the scale nor the snap makes text crisper than today; the snap is inert under the
game's point filter. The prototype (`ui_text_snap`, the generator's `--scale`, the renderer-table bytecode lookup) was
removed from the branch. What looks soft
at 1.5x is the glyph itself (a thin face, unhinted, antialiased at about 25 px), not how it is sampled: levers left are in
the generator (grid-fitting stems at the scale, a coverage gamma) and would need their own look before any work.

Sources: the design conversation of 2026-12-05; `insertion-point-and-frame-structure.md` 9; `overlay-system.md` 1;
`hooks-overlays-and-ceg.md` 2-4; `../02-exe-internals/camera-and-picking.md` 4-5; `../02-exe-internals/addresses.md`;
`../02-exe-internals/message-queue-and-fixed-buffers.md` 2; `../03-dll-engine-boundary/proxy-design.md` 6, 24;
`../03-dll-engine-boundary/upstream-13406-product.md` 4-5; `../04-memory-investigation/ownership-and-ceiling.md` 6;
`../07-architecture-decisions/ownership-end-product.md`, `decision-digest.md`, `port-comparison.md`;
`../06-tooling-and-workflows/runbook.md` 3.5, 3.6, 4.7, 4.21; `../02-exe-internals/camera-and-picking.md` 13 (written from
section 6); `../04-memory-investigation/ownership-and-ceiling.md` 7.
