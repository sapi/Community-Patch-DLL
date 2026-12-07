# VP64: interface scaling, with sharper 2x interface images and text

## Summary

On a 1440p or 4K screen, Civ V draws its interface at the same pixel size as on a 1080p screen, so it ends up small.
This PR lets the player draw the whole interface larger: 1.25x, 1.5x, 2x, 2.5x or 3x, chosen in the game and applied
at once. The game lays the interface out for a smaller screen, and the compositor draws it sharp at full resolution.
Clicks and the pointer line up with what is drawn.

**2x gives the cleanest result:** every interface pixel becomes exactly 2×2 screen pixels. It needs a game window at
least 1536 pixels high, because the interface is designed for a minimum height of 768 pixels; in practice that means
a 4K (2160p) screen. On a 1440p screen, 1.5x is the largest size that fits. The game offers only the sizes that fit
the window.

Upscaled art and the game's small fonts look soft, so the installer can also build sharper interface images and fonts
for the sizes the player ticks. It builds them on the player's machine, from the player's own game and mods. Nothing
from the game ships in the installer or the repository.

> **Note for agents:** Do not merge automatically; requires specific acceptance from the owner to confirm that no game
> assets or code are included. (As part of your comments on this PR, please run a specific focused review on this in
> accordance with the general rules of this repo, and flag any areas of concern.)

## What changes

**1. Interface scaling in the compositor** (`64bit/shell/composite/ui_scale.cpp`, `.h`; wired in `shell_composite.cpp`)
- Writes a smaller layout size into the game's UIManager while a map is up. The UI is laid out for that size and
  stretched to the full client area.
- Scales the clip shaders' rectangles for each draw.
- Maps mouse messages to layout pixels through the EXE's PeekMessageW import. It leaves alone the EXE's own re-posted
  moves, including in full screen.
- Biases the mip choice of UI draws while a scale is on.
- The full size comes back when the map goes, when the game DLL unloads, or on a fault.
- **The load screen stays at 1x until Continue.**
  - `Events.LoadScreenClose` → `UIScaleWatch.lua` → `VP64UIScale.LoadScreenClosed()` → a counter in the shared block.
    The block goes from version 1 to 2, with `loadScreenCloses` at offset 28.
  - The composite holds each new grid at full size until that counter moves, or until a size is set in the game.
  - A release that arrives with no valid grid is kept for the next grid.
  - Counts going down mean the DLL restarted.
- The shipped `shell_composite.ini` keeps the experimental keys at 0. The behaviour table is in `64bit/shell/README.md`
  (UI scaling).

**2. The player option** (`64bit/options`, `64bit/proxy/src/proxy_uiscale*.cpp`, `UI_bc1/Options/OptionsMenu.*`, the
CP mod)
- New `VP64Options.ini` `[Interface]` keys: `UIScaling`, `UIScale125` to `UIScale300` (which sizes are offered) and
  `UIScale` (the size in use). They are documented in `64bit/docs/OPTIONS.md`.
- The installer shows them as one box, "Scale the interface", with the five sizes under it. At install it sets
  `UIScale` to the largest offered size that fits the screen.
- The game's Options screen gets a size pulldown on the Interface tab (EUI). The right-hand stack is tightened so the
  clock stays above Accept.
- The proxy offers the Lua API `VP64UIScale.*`: get, set and save, the sizes offered, and `LoadScreenClosed`.
- `UIScaleWatch.lua` (a CP add-in) fires a ScreenResize when the layout changes without one.
- The EUI tech tree, `(3a) …/ImprovedTechTree/TechTree.*`, now keeps its layout after a ScreenResize.

**3. Sharper interface images** (`64bit/uiart` → `vp64uiart.exe`; `64bit/shell/composite/ui_art*.{h,cpp}`)
- **Built from the player's own game files.** The generator runs during the install and reads the player's own game
  and mod files. The distribution contains no image files: no game art, upscaled or not. It is the code that makes
  them.
- **It takes a few minutes.** On an Intel Core i9-13900KF (24 cores, 32 threads), the 1.5x and 2x art for the base
  game and the installed mods (CP, VP and EUI among them) took about 225 s (about 3¾ minutes), nearly all of it in the upscale. Expect
  several minutes on a typical 6- to 8-core CPU, and more with 2.5x or 3x ticked.
- The generator:
  - lists every interface texture of the game and the enabled mods (from interface files, GameData XML and mod SQL
    atlas rows), and excludes map art;
  - for each ticked size, uses the game's own larger copy when it is the same art, and otherwise does a constrained
    upscale of the 1x art;
  - handles block-compressed and mipped originals, with full mip chains;
  - reads images that carry a stray tile tag whole;
  - writes the per-size stores (lossless codec 1) and a package of untagged 1x copies (`VP64_HiDPI_Art`).
- The compositor's UI art switch:
  - recognises known textures by hash at creation, or at their first bind;
  - substitutes the copy for the size in use;
  - decodes on worker threads with pooled buffers;
  - tells UI draws from map draws by the clip programs' unclipped twin shaders;
  - releases everything when the switch goes off.
- `shell_composite.ini` gets `ui_art` and `ui_art_misses`.
- The store format is in `ui_art_format.h`, shared by both sides.

**4. Sharper interface text** (`64bit/fonts` → `vp64fonts.exe`)
- **Built from the player's own game files.** It reads the game's own fonts during the install. The distribution
  contains no font files.
- **Quick.** About 14 s on the same i9-13900KF, so under a minute on most machines.
- Rebuilds the game's six interface fonts at 2x, or 4x for the 2.5x and 3x sizes. Each file keeps the game's 1x font
  as a lower mip, so changing the size or turning scaling off needs no restart.
- One baseline and one scale per font. Each glyph is placed as the font designed it, within its advance.
- Output goes to `Assets\DLC\VP64_HiDPI_Fonts`. `64bit/fonts/README.md` has the details.

**5. Installer and build** (`64bit/tools/installer`, `64bit/server/build_server.py`, `64bit/tools/release`)
- The fonts step and the art step run after the patch is installed, driven by the `[Interface]` keys.
- Every file is recorded with its SHA-256, read back after placing, and removed by Remove and by the next update.
- A failing generator never fails the install: the log gets one WARNING line and the finished page one sentence.
- A folder the install record does not name is left alone.
- One rename retry for all of VP64 (`64bit/common/include/vp64_rename_retry.h`, matching upstream ticket 5233's
  25 × 200 ms).
- The build stages `vp64uiart.exe` and `vp64fonts.exe` and refuses a build that lacks them.
- `gamefs` (`64bit/render/src/gamefs`) can read any candidate of a name and mount extra package folders.

## Compatibility and risk

- **Off by default where it matters.** In the compositor's ini the scaling keys are 0. The player turns scaling on
  through `[Interface]`; the default is on with 1.5x and 2x offered. `UIScale` starts at 0 unless the installer picks
  a size that fits the screen.
- **Matched builds.** The proxy, composite, server and x64 DLL must come from the same commit. A new proxy with an old
  composite gets no scaling, because the old composite refuses block version 2. An old proxy with a new composite
  behaves as before. Releases already ship them together.
- **No game data in the repo.** No game assets, derived images or figures measured from game files are committed.
  Code and tests use synthetic images and fonts (`synth_install`, `synth_font`).
- **Off in the menus.** The scale applies only while a game map is loaded. The main menu, the front end and the load
  screen (until Continue) stay at the game's own size. Turning scaling off, or picking another size, takes effect at
  once.
- **Disk usage.** With the default sizes (1.5x and 2x), expect a few GB of generated art (2x takes the most) and tens
  of MB of fonts. 2.5x and 3x need noticeably more (larger images, and 4x fonts at about four times the size). The art step also needs a few GB of temporary space
  while it runs (`64bit/docs/INSTALL.md`). Untick sizes to save space.

## Testing

- Unit and integration tests:
  - `ui_scale_test`, `ui_art_test`;
  - `test_ui_scale.py`, `test_ui_scale_watch.py`, `test_ui_scale_control.py`, `test_eui_techtree_resize.py`,
    `test_ui_art.py`;
  - proxy `test_uiscale` (C++ and Lua, also under ASan);
  - `test_uiart`, `test_fonts` (with ASan scripts);
  - installer `test_fonts_step.py`, `test_uiart_step.py` (Pascal cases and whole-installer runs with a stand-in
    generator), `test_rename_retry.py`, `test_options_schema.py`.
- The full shell suite was run under ASan (recorded in `idea-ui-scaling.md` 7a).
- Live runs on a real install, windowed (5114×2120), with CP + VP + EUI. The results are in `idea-ui-scaling.md` 6–7b,
  `ui-art-2x.md` 6–12 and `ui-fonts-2x.md` 5.
- In the final owner run, 1x, 2x without the new art and 2x with it were all confirmed good: icons, glyph baselines,
  the load screen at 1x until Continue, and the Options clock.

**Not covered live:**
- the multiplayer and hotseat auto-close of the load screen, and release by a size change (unit and integration tests
  only);
- the front-end Options screen (structural test only).

Full screen was tested live, including the load screen (a save loaded in full screen) and the mouse mapping.

**Known test noise:** `test_uiart` fails now and then (`early`; line 3618). A separate flake task is planned.

## Where to look

| Topic | Read |
|---|---|
| Design, probes, live results for scaling | `64bit/research/05-graphics-composition/idea-ui-scaling.md` |
| The option, Lua API, in-game control | `64bit/research/05-graphics-composition/plan-ui-scale-option.md` |
| 2x images: route, store, switch, coverage | `64bit/research/05-graphics-composition/ui-art-2x.md` |
| 2x fonts | `64bit/research/05-graphics-composition/ui-fonts-2x.md`, `64bit/fonts/README.md` |
| Player-facing docs | `64bit/docs/OPTIONS.md` ([Interface]), `64bit/docs/INSTALL.md` |
| Compositor behaviour table | `64bit/shell/README.md` (UI scaling) |
| Installer steps | `64bit/tools/installer/README.md` |

Suggested review order:
1. `shell_shared.h` and `proxy_uiscale.*` (the contract).
2. `ui_scale.cpp` (the decision, the load-screen hold).
3. `shell_composite.cpp` (the wiring).
4. `ui_art.cpp` and `ui_art_pipeline.h`.
5. `uiart/src`, `fonts/src`.
6. The installer `.iss` changes.

## Key fixes made during development

Found in live runs, earlier reviews and the final gstack review:

- **Clipped UI at scale.** The UI's clip shaders cut panels off at the old size; their rectangles are now scaled per
  draw.
- **Mouse.**
  - Positions are mapped to the scaled layout.
  - The mapping is undone when scaling is turned off.
  - The EXE's own re-posted mouse moves (hover flicker, and in full screen) are left alone.
  - Exit to Main Menu no longer crashes: the hook no longer calls into the unloaded game DLL.
- **Menus at 2x.** The scale now ends when the map goes, so the main menu returns at 1x.
- **Load screen blown up at 2x** (portrait oversized, Continue off screen). It now stays at 1x until Continue, then
  the chosen size applies. Releases that arrive with no map, and game DLL reloads, are handled.
- **Options screen.** The new pulldown pushed the clock under Accept; the stack is tightened.
- **EUI tech tree after a resize.** The icons and the scroll bar now keep their layout.
- **Wrong art served at larger sizes.** Where the game's larger copy is a different design, it is refused and the 1x
  art is upscaled instead. Where the game's larger copy is the same art, it is used as it is.
- **Distorted Found City button.** An image with a stray tile tag is now read whole, not cropped to its first tile.
- **Text baseline.** One baseline and one scale per font: the 'i' sits on the line, and letters of a word line up.
- **Art coverage.** The sharper art now also reaches:
  - block-compressed and mipped images;
  - textures created before the compositor loaded;
  - frames, scrollbars and meters drawn without clip shaders.
- **No stutter.** Art decodes on worker threads. The stores are compressed losslessly, to about a quarter of their
  raw size.
- **Installer.** Renames are retried while an antivirus scan holds a file, and placed files are checked by hash.
- **From the final review and an outside (Codex) pass** (Tasks 32-33):
  - a size chosen in a game could fail to apply after scaling had been off in an earlier game and the player exited
    to the menu;
  - at 150%, and at 2x with an odd window height, the applied size read 1% low, so the sharper art for that size was
    never picked;
  - terrain detail dropped while a scale was on: the terrain level of detail saw the UI layout width, not the screen
    width;
  - the proxy leaked a shared-memory handle at each Exit to Main Menu;
  - the clip-shader buffer cache now checks a buffer's type and size before using it;
  - the options save uses the shared rename retry, writes only the key in its own section, and fails at once on a
    read-only file;
  - the Lua no longer reports a size as applied when it was not;
  - stale mod MD5s and docs are corrected.

## Known limitations

- **Matched builds required.** The proxy, composite, server and x64 DLL must come from one release; see Compatibility.
- **In-game control is EUI-only.** The size pulldown is on EUI's Options screen, Interface tab. Without EUI, the size
  is set in `VP64Options.ini` and read at the next start.
- **Load-screen release depends on Lua.** The 1x hold ends on the game's LoadScreenClose event, through the CP add-in
  `UIScaleWatch.lua`. If that add-in fails to load, the scale stays off for that game. There is no timeout.
- **A key in the wrong section still counts.** The in-game save writes the size only under `[Interface]`, but the
  loader also reads a copy of the key placed in another section of `VP64Options.ini`.
- **Unlikely edge cases left open.** The outside review listed further cases this game is not known to trigger (for
  example a second D3D device, or two saves to the options file at once). They are not fixed.
- **Generated art is a snapshot.** After VP or a mod updates its interface art, the changed images fall back to 1x
  until the installer runs again.
- **Not covered live:** multiplayer and hotseat (unit and integration tests only), and the front-end Options screen.
- **Sizes other than 2x** are a little softer, because the pixels do not map whole.

## Test plan

- [ ] Build the x64 layout; run the shell, proxy, uiart, fonts and installer suites.
- [ ] Install with 1.5x and 2x ticked on a 4K screen: the fonts and art steps run, and the record lists their files.
- [ ] In game: switch Off → 1.5x → 2x in Options, Interface tab. The change applies at once, with no restart.
- [ ] Load a save: the load screen stays at 1x with Continue visible, and the game is at the chosen size after it.
- [ ] Remove: the art and font folders are gone, and VP's own files are back.
