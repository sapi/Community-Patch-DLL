# Plan: the UI scale as a player option (installer choices, in-game control)

Written 2026-12-06 from a request by the owner; the owner's decisions of the same day are in section 10. A plan only:
nothing here is built. It follows
[idea-ui-scaling.md](idea-ui-scaling.md), where the scale works (sections 6-7a), but only through the experimental
`ui_scale` key of `shell_composite.ini`. Marks: [C] checked in this repo's code, [I] inferred.

## 1. What the owner asked for

- The installer offers a fixed list of UI sizes, for example 1.25x, 1.5x, 2x, 2.5x and 3x. The player ticks the ones
  they want. Only those sizes get scaled art: another agent builds that art (ui-art-2x.md, ui-fonts-2x.md). This plan
  does not cover the art.
- In the game, a control lets the player pick one of the sizes they ticked, or off. No other size can be picked.

## 2. What is there today [C]

- **The scale:**
  - `ui_scale` (percent) in `shell_composite.ini`, 0 in the shipped ini. Edited by hand; not in `VP64Options.ini`, so
    not on the installer's page.
  - The compositor caps it so the layout stays at least 768 high (`UiScaleLayout`, `ui_scale.cpp`).
- **Ini re-reads:**
  - The compositor re-reads its ini whenever the file changes (`ControlThread`, `ApplyConfigIfChanged`), so a new value
    reaches the render thread at once.
  - But a change during a game is not applied correctly (`shell_composite.cpp`, `UiScaleApply`/`UiClipTick`):
    - 200 to 150 does nothing until the EXE next writes the client size (`UiScaleDecide` rewrites only after the EXE's
      own write);
    - 200 to 0 stops the whole UI tick (`UiClipWanted`/`UiMouseWanted` both false), so the layout stays small while the
      clip scale and the mouse mapping stop: wrong clipping and clicks off target until the game ends.
- **`VP64Options.ini`:**
  - The patch's one player options file (`docs/OPTIONS.md`, `options/`), read by the proxy and the server at start.
  - Whole-number options and a small text table (`vp64_options.h`, `Type`: `kTypeInt` only).
  - G9 (`CONTRIBUTING.md`): one option, one table row, one `docs/OPTIONS.md` entry.
- **The installer's options page** (`tools/installer/options_schema.py`) is built from the option table:
  - an option from 0 to 1 is a checkbox; any other gets radio buttons from its help's value lines;
  - an option whose help says "needs <Key> = 1" (a checkbox of the same section) sits under it, greyed while it is off.
- **The proxy's Lua bridge** (`proxy/src/proxy_ui_bridge.cpp`): the proxy already installs C functions and globals in
  the EXE's Lua (for example the `VP64UiBridgeTest` table), under `lua_cpcall`.
- **Shared memory:** the proxy and the compositor already share blocks (`shell/common/shell_shared.h`; the proxy writes
  the minimap block that the compositor reads).
- **`UIScaleWatch.lua`** (an InGameUIAddin of the Community Patch) fires ScreenResize when the layout size changes, so
  a new size is laid out without the player doing anything.
- **Where a control could go:**
  - EUI's options screen is in this repo (`UI_bc1/Options/OptionsMenu.xml`/`.lua`, the Interface tab `IFacePanel`;
    `g_isInGame` tells the in-game copy).
  - The stock options screen is a game file, not in the repo.
  - The top-right "additional information" menu takes mod entries through
    `LuaEvents.AdditionalInformationDropdownGatherEntries`, in both the Community Patch's `DiploCorner.lua` (without
    EUI) and EUI's `NotificationPanel.lua`.

## 3. The settings

A new section `[Interface]` in `VP64Options.ini`:

| Key | Values | Installer page | Meaning |
|---|---|---|---|
| `UIScaling` | 0 / 1 | a checkbox, "Scale the interface"; default 1 | the parent: while 0 nothing is scaled and the five below are greyed |
| `UIScale125`, `UIScale150`, `UIScale200`, `UIScale250`, `UIScale300` | 0 / 1 | one checkbox each ("Interface size 1.25x", ...), each "needs UIScaling = 1" | the sizes this install supports (scaled art built for them). Defaults: `UIScale150` and `UIScale200` 1, the other three 0 |
| `UIScale` | 0 = off, 1 = 1.25x, 2 = 1.5x, 3 = 2x, 4 = 2.5x, 5 = 3x | radio buttons, preselected by the installer (below) | the size in use; then set by the in-game control. Table default 0 (a file the patch creates without the installer) |

- **Why an index, not a percent:** the page's radio buttons need value lines that cover min..max exactly once. 0..5
  does that; 0..300 would not.
- **The installer's own rules:**
  - The parent and the five checkboxes fit the page as it is ("needs UIScaling = 1" is the existing greying).
  - **The starting size:** `install.iss` preselects `UIScale` as the largest ticked size that fits the display the
    installer runs on (768 x size at most the monitor's height; the monitor of the installer's window, through
    `MonitorFromWindow`/`GetMonitorInfo`). With the default ticks: 2x on a 2160-high (4K) monitor, 1.5x on a 1440-high
    one, off on 1080 (neither 1.5x nor 2x fits; 1.25x would, but it is not ticked by default).
  - It is worked out again whenever the ticks change, until the player picks a radio button themselves; then their pick
    stays (refused if it names an unticked size or `UIScaling` is 0).
  - A file that already sets `UIScale` (an update) keeps its value if that size is still ticked.
  - The monitor's height, not the game window's: in a window the client area is a little smaller, so a size that only
    just fits the monitor may be capped in the game (section 4.3). That case is logged.
  - The page cannot tie `UIScale` to the ticked sizes by itself. Either `install.iss` refuses Next when `UIScale` names an
    unticked size, or the patch treats such a value as off and logs it. Do both: the runtime rule is needed anyway for
    a hand-edited file.
- **The runtime rule (one function in `options/`, used by everyone):** the size in force is `UIScale` if `UIScaling`
  is 1 and that size is ticked, else off (logged once: "options: UIScale = 3 (2x) is not one of the supported sizes; the UI is not scaled").
- **The compositor's `ui_scale`** stays as a developer override. When it is not 0 it wins, and the log says so.
- **`docs/OPTIONS.md`:** an `[Interface]` entry that says the size can be changed in the game and takes effect at once
  (the file's general rule says "at the next start").

## 4. The compositor (live changes and the value's source)

1. **Live changes** (needed by everything after). A change of the size during a game:
   - **To another size:** the layout is written again at the new size. `UIScaleWatch.lua` sees the new size and fires
     ScreenResize. The clip factor and the mouse mapping follow the layout they read.
   - **To off:** the full size is written back first. The UI tick keeps running until then and stops after.
   - **From off to a size during a game:** written on the next tick (the map camera is up).
   - A new state in `UiScaleDecide` (UISA_RESCALE when the layout is the one written and the target size changed),
     tested in `ui_scale_test.cpp`'s `state` section.
2. **The value's source:** the compositor gets the size in force from the proxy, not from its own ini.
   - The proxy publishes the percent in a small shared block, a new `VPShellUiScale` (or a field in an existing block
     the proxy writes), with a sequence number. It publishes at start, from `VP64Options.ini`, and at each change from
     the game.
   - The compositor reads the block each tick.
   - Without the proxy (the front end before a game, or the stock DLL) the block says 0 and nothing is scaled. Today
     the scale ends at the front end anyway.
3. **The 768 cap stays.** A size above the cap for the current window is not offered by the control (section 6). If
   the window is made smaller later, the compositor caps as today and logs it.

| Size | Lowest client height it needs (768 x size) | 1080p | 1440p | 2160p (4K) | 2880p (5K) |
|---|---|---|---|---|---|
| 1.25x | 960 | yes | yes | yes | yes |
| 1.5x | 1152 | no (cap 1.41) | yes | yes | yes |
| 2x | 1536 | no | no (cap 1.88) | yes | yes |
| 2.5x | 1920 | no | no | yes | yes |
| 3x | 2304 | no | no | no (cap 2.81) | yes |

A window's client area is smaller than the screen (title bar, taskbar). For example a 2160-high screen in a window
leaves about 2100, still enough for 2.5x.

## 5. The proxy: the Lua functions and the save

- **The Lua table:** a global table `VP64UIScale`, installed with the bridge's existing mechanism in the EXE's UI Lua:
  - `GetChoices()`: for each ticked size, `{ index, percent, fits }`. `fits` is false when the current client height
    is below 768 x size.
  - `Get()`: the index in force.
  - `Set(index)`: true, or false and a reason. It refuses a size that is not ticked or does not fit.
- **What `Set` does:**
  - publishes the percent to the compositor's block (section 4.2);
  - writes `UIScale = <index>` into `VP64Options.ini` in place, keeping every other line and comment. That is a new
    `Vp64Opt::SetValue` in `options/` with its own tests, because nothing writes one key today.
- **Without VP64** (the stock DLL, or `mode=off`) the table does not exist, and the control hides itself.
- **To check first:** how the bridge's globals reach each UI context (one Lua state with an environment per context,
  or one state per context). `VP64UiBridgeTest` shows that one global works; the control's own context must see it.

## 6. The in-game control: where it can go

| | Where | Reaches | For | Against |
|---|---|---|---|---|
| A | EUI's Options screen, Interface tab: a pulldown "Interface size" | EUI players, in the game (and the front end's copy, greyed there) | where a player looks for it; the file is in this repo (`UI_bc1/Options`) | EUI only |
| B | The stock Options screen (no EUI), Interface tab | non-EUI players | the same place for them | the screen is a game file: shipping a changed copy is ruled out (D83). The alternative, an add-in that inserts its controls into that screen at run time (`LookUpControl`, `BuildInstanceForControl`), is fragile |
| C | An entry in the top-right "additional information" menu, opening a small VP64 panel | both, in the game | the menu already takes mod entries in both UIs; the panel is VP64's own (an InGameUIAddin of the Community Patch, as `UIScaleWatch.lua`) | one more panel; not where options usually are |
| D | The Esc game menu: a button for a VP64 panel | both | always there | `GameMenu` is a game file (same problem as B) |
| E | A keyboard shortcut cycling the ticked sizes | both | no UI to build | not discoverable; key clashes; still needs a confirmation on screen |
| F | No in-game control: the installer page and the file only | both | no UI work | a change needs the installer or Notepad, and a restart |

**Decided (the owner, 2026-12-06): A only.** (First A and C together; C was built, then dropped the same day: "there
is no need for the interface size button in the top right panel. The standard options menu is fine.")
- A is where EUI players look.
- It calls the `VP64UIScale` functions and shows only the ticked sizes. A size that does not fit the window shows
  greyed, with a tooltip naming the height it needs.
- Without EUI there is no in-game control: the size is the installer's choice (or `UIScale` in `VP64Options.ini`).
- The main menu needs nothing: the scale is in force only in a game.

## 7. The contract with the art work (to agree with the art sessions)

- **Which sizes:** the keys of section 3, read through the one runtime rule. The art step builds art for the ticked
  sizes only.
- **The size drawn is always a ticked size:** the control offers only sizes that fit, so the compositor's cap does not
  produce an in-between size, unless the window is made smaller during a game.
- **A change during a game changes the art in the game too** (the owner, 2026-12-06: not at the next start). Today
  the art is swapped when a texture is created (ui-art-2x.md 3), so textures already created would keep their art.
  The art side needs a live swap. To agree:
  - **The signal:** the compositor's `VPShellUiScale` block (section 4.2), its percent and sequence number. The art side
    acts when the sequence changes, in the same process (the compositor's own hooks), so no new channel.
  - **What "done" means:** every UI texture the EXE holds shows the new size's art (or the original art for off) within
    a few frames of the layout change, with no restart and no reload. The layout and the art may change a frame or two
    apart, never longer.
  - **How:** the art side's choice. For example, keep the textures it created and replace their contents (same logical
    size, so the EXE's layout is not touched; ui-art-2x.md 3 shows the EXE does not read the texture's real size), or
    keep one texture per ticked size and redirect the views.
  - **Memory:** art for every ticked size loaded at once, or only the size in force with a load on change (a short
    stall on change is acceptable; a hitch every frame is not). The art side measures it.
  - **The ticked sizes are the only ones built,** so a live swap never needs art that is not on disk.
  - **Off:** the original art back, live, too.
- **Agreed with the art sessions (2026-12-06):**
  - **The images** ("Scaling other game assets"): the compositor keeps the game's textures and substitutes the size's
    view in a PSSetShaderResources hook (a texture's size is fixed at creation). It follows the scale actually applied,
    `UiScale_AppliedPct()` in `ui_scale.h` (stage 1), and uses the largest built size below a capped one. The block needs
    only the percent and a sequence number.
  - **The fonts** ("Civ 5 UI asset upscaling approach"): outside the live swap. Each font DDS carries a mip chain (2x+1x,
    or 4x+2x+1x when 2.5x or 3x is ticked), built at install for the ticked sizes; the GPU's mip selection follows the
    layout in the same frame. They come from a DLC package, not the compositor, and need nothing from the block. The
    fonts' installer step reads the `[Interface]` keys; they get no page of their own.

## 8. Tests

- **`options/tests`:** the six keys, their defaults and limits, the runtime rule (unticked size means off), and
  `SetValue`: one key changed; comments, order and unknown lines kept; a missing key added in its section; a missing
  file created.
- **`tools/installer/tests`:** the schema gives five checkboxes and a radio group of six under `[Interface]`, plus the
  greying if the parent is added. The `install.iss` check, if made, refuses an unticked size.
- **Compositor (stand-in host and `ui_scale_test`):**
  - live 200 to 150, 150 to 0 and 0 to 150 during a game; the full size back on 0, with the clip and mouse ticks
    running until then;
  - the developer override wins;
  - the block missing or 0 means off.
- **Proxy (`proxy/tests/ui_bridge` style, stock Lua 5.1):**
  - `GetChoices` follows the ticked keys and the client height;
  - `Set` refuses a size that is unticked or does not fit;
  - `Set` publishes and saves;
  - without the bridge, no table.
- **The control (lupa, as `test_eui_techtree_resize.py`):** run the production chunks:
  - only the ticked sizes are listed;
  - one that does not fit is greyed;
  - a pick calls `Set`;
  - without `VP64UIScale` the control is hidden;
  - the XML has the pulldown in `IFacePanel`.
- **Live (c5auto):**
  - install with two sizes ticked;
  - in a game, change between them and off from the control;
  - check the log's layout lines, a real click after each change, and that the choice survives a restart.

## 9. Stages

Each stage gets its own commit, with tests.

1. The compositor's live changes (section 4.1). Useful alone: today's hand edit of `ui_scale` then works during a game.
2. The `[Interface]` keys, the runtime rule, `docs/OPTIONS.md` and the installer page (plus the `install.iss` check).
3. The proxy publishes the size in force; the compositor reads it (section 4.2); `ui_scale` becomes the override.
4. The proxy's `VP64UIScale` table and `Vp64Opt::SetValue` (section 5).
5. The control: A (C was built, then dropped; section 6).
6. The live run and the notes (idea-ui-scaling.md, `shell/README.md` error table, `docs/OPTIONS.md`).

Stages 1 and 2 do not depend on each other. Stage 3 needs both; 4 needs 3; 5 needs 4. The art's live swap (section 7) is
the art sessions' work. It needs only stage 3's block, so it can start once that block's layout is agreed. Stage 6
checks the layout and the art together.

**Built (2026-12-06):**

| Stage | Where | Tests |
|---|---|---|
| 1 | `shell/composite/ui_scale.cpp` (UISA_RESCALE, turned off and on again, `UiScale_AppliedPct`), `shell_composite.cpp` | `ui_scale_test` 796 checks; `test_ui_scale.py::test_scale_changed_during_a_game` |
| 2 | `options/` (ids 62-68 since the 2026-12-21 merge of upstream, which took 60-61; always after the upstream branch's ids, `UIScaleInForce`, `SetValueInFile`), `docs/OPTIONS.md`, `tools/installer/patch64.iss` (the preselect and the check) | `test_options` 1659 checks (x64, x86, ASan); `test_options_schema.py` 34. `patch64.iss` compiled with Inno Setup 6.2.2 (stub payload, the real option schema) and run with `/P64PAGETEST`: 2x preselected on a 2160-high monitor, a file's own `UIScale` kept, an unticked size refused, unticking 2x moves the preselect to 1.5x |
| 3 | `shell/common/shell_shared.h` `VPShellUiScale` (offset 960), `proxy/src/proxy_uiscale.cpp` (published from `BeforeUpdate`), the compositor's `UiScaleBlockTick` | `test_ui_scale.py::test_the_proxys_block_sets_the_size_and_the_ini_overrides_it`; `proxy/tests/uiscale` 41 checks (clang-cl -m32 and ASan) |
| 4 | `proxy/src/proxy_uiscale_lua.cpp`, set in `proxy_lua.cpp`'s RegisterScriptLibraries hook after the Exe table | `proxy/tests/uiscale/uiscale_lua_test.cpp` 19 checks against stock Lua 5.1.4 (clang-cl -m32 and ASan) |
| 5 | A: `UI_bc1/Options/OptionsMenu.lua`/`.xml` (`VP64UIScalePull` in `IFacePanel`), texts in `CoreNewUIText.xml` | `shell/tests/test_ui_scale_control.py` 8 (lupa) |
| 6 | the live run below; the mouse fix in `shell_composite.cpp` (`g_uiMouseLive`) | `test_ui_scale.py::test_mouse_mapping_off_when_the_scale_is_turned_off` (fails without the fix) |
| 7 | the UI mip bias (below): `composite/ui_scale.cpp` `UiBias_*`, the draw hooks and the tick in `shell_composite.cpp`, ini `ui_mip_bias` (-0.49) | `ui_scale_test` `bias` (WARP: level 1 as drawn, 0 biased); `test_ui_scale.py::test_mip_bias_*` (stand-in, immediate and deferred) |

**The UI mip bias (2026-12-06; the owner: "Yes, build it", relayed by the fonts session).** The UI samples its art with
the EXE's samplers, which pick the nearest mip level. With 2x and 4x fonts and art in place, a scale between the levels
rounds to the coarser one: the fonts session saw 1.25x with the 2x+1x font chain look almost like stock, and the 4x
chain at 2.5x draw the same pixels as the 2x chain. While a scale is in force
(`UiScale_AppliedPct() != 0`) each UI draw now samples through cached copies of its pixel-shader samplers (slots 0-3)
with `ui_mip_bias` (-0.49) added: the finer level unless the coarser one is nearly exact. The copies are released on
the tick the scale goes off; with no scale in force nothing changes.
- A UI draw is one whose vertex shader is a UI vertex shader. There are no hashes of the UI's other programs, so the
  vertex shaders are learned at run time from the clip programs' draws (kUiClip): the UI's clipped and unclipped
  programs share them (idea-ui-scaling.md 6d). The map's draws use their own vertex shaders and are never touched.
- Live (the fonts session, 2026-12-06; the turn-91 save, 5114 x 2120, this DLL with a fresh manifest, the font
  packages installed; top-bar pixel differences):

  | Scale, fonts | Result |
  |---|---|
  | 1.25x, 2x+1x chain | differs from stock (almost nothing without the bias): the 2x level drawn, sharp |
  | 2x, 2x+1x chain | as without the bias (the usual map-edge column) |
  | 2.5x, 4x+2x+1x chain | differs from the unbiased run (which drew the 2x level): the 4x level drawn |
  | off (`ui_scale=0`), 4x chain | identical to stock but the edge column; no bias line |

  The text pass shares a vertex shader with a clip program (learned from PS 88345e21). By the first 30-s summary: 3 UI
  vertex shaders, 4 sampler copies (filters 0x0 and 0x15 among them), about 1.5 to 1.65 million biased UI draws per
  30 s. Icons without mips are unchanged, as expected.

- Section 5's "to check first" is answered by proxy-design.md 24.2: the engine copies the DLL's globals from the
  registration state into each UI context when the context is made, so the table set in RegisterScriptLibraries (as the
  Exe table) reaches the control's context.
- A is hidden in the front end (not greyed): the scale is only in force in a game, and the Community Patch's texts are
  not loaded there.
- `Set` saves with `Vp64Opt::SetValueInFile` (the plan's `SetValue`): the key's line replaced in place, comments and
  order kept, the file's encoding and line ends kept, written through a temporary file.

**The live run (stage 6, 2026-12-06, c5auto on a 5120 x 2160 screen, client 5114 x 2120, the turn-91 save, CP + VP +
EUI; `VP64Options.ini` with 1.5x and 2x ticked):**
- Round 1 found two bugs:
  - After Off, clicks at 1x landed at half their position. The turn-off made the mouse mapping unwanted on the same
    tick that wrote the full size back, so its tick never ran again and the mapping stayed on with the 2x factor.
    Fixed: the mapping's tick runs while the mapping is on (`g_uiMouseLive`), so the next tick turns it off.
  - Panel C's five lines of help ran over its first size. It was fixed, then C was dropped.
- Round 2, with the fix, all with real clicks:
  - The Options pulldown (Interface tab) lists Off, 1.5x and 2x, with its tooltip.
  - Off to 2x: the layout 2557 x 1060 is written, the mouse mapping goes on, `UIScale = 3` is saved, and the pulldown
    then works at 2x.
  - 2x to Off: the full size comes back, the log says `ui mouse scale: off`, `UIScale = 0` is saved, and the next click
    at 1x lands.
  - Off to 1.5x: the layout is 3409 x 1413 and `UIScale = 2` is saved.
  - Restart: the proxy boots with 200 % from the file, and the 2x layout is written when the map shows.
- Not checked live: refusing a size that does not fit. The tests cover it (`uiscale_lua_test`, the lupa test).

## 10. The owner's decisions (2026-12-06)

1. **The list:** 1.25x, 1.5x, 2x, 2.5x, 3x. 1.5x and 2x ticked by default.
2. **The parent checkbox:** yes, "Scale the interface" (`UIScaling`) over the five sizes.
3. **Where the control goes:** A (EUI's Options, Interface tab). C (the "additional information" menu's VP64 panel) was
   chosen too, built, and dropped the same day: the Options screen is enough.
4. **The art after a change during a game:** it changes in the game too, not at the next start. Agree it with the art
   sessions (section 7).
5. **The starting size:** the installer preselects the largest ticked size that fits the display it runs on (2x on a 4K
   monitor with the default ticks; section 3).
