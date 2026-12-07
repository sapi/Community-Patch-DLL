# Interface images (not fonts) at 2x: probes and an upscaling spike (2026-12-06)

Status: probes and spike done; the install-time generator `vp64uiart` (64bit/uiart) is built and was run on a real
install (section 6); the compositor's art switch is wired in (section 7). Branch `claude/scale-game-assets-eaab6f` (on top of
`vp64-ui-scaling-idea`). Companion to [ui-fonts-2x.md](ui-fonts-2x.md) (fonts) and [idea-ui-scaling.md](idea-ui-scaling.md)
section 7 (why a dropped-in 2x image breaks layouts). Measured on build 26577625, VP 5.5 with CP, VP and EUI, the turn-91
save of the UI scaling tests, windowed 5114x2120 client, UI at 2x (layout 2557x1060) unless marked.

Rule D83 / G2 governs all of it: no texture, picture or number taken from the game's art is committed or shipped. The
spike, the probe logs, the hash table and the shots stay local (`c5-rc/vp64-work/image-spike`, `.../image-probe`,
`civ5-dev-tools/shots/uiart`).

## 1. How the game draws interface images at 2x today [C: the EXE's dumped UI pixel shaders, disassembled; L]

- **One shader family, two paths.** The UI pixel shader takes the tile size n from a constant (cb0[4].x). With n > 0.5
  (a block-tagged texture) it finds the tile from the index texture's dimensions (cb0[6]), reads the 16-bit tile id at
  the tile centre with `sample_l` at level 0, turns it into atlas texel coordinates in units of n, floors them and adds
  0.5, divides by the atlas size (cb0[7]) and fetches with `sample_l` at level 0: a manual nearest-texel fetch. With
  n = 0 it is a plain `sample` of the texture.
- **Both come out nearest-neighbour at 2x [L].** The tagged path is point by construction; the plain path's sampler
  is evidently point too: an untagged button shows hard nearest-neighbour blocks on screen. So today's 2x UI is blocky,
  not blurred.
- **A higher-resolution tagged atlas cannot work.** Texel positions are computed in units of the n the EXE sets from
  the file's tag, and the stored size is index size x n (idea-ui-scaling.md 7). A 2x atlas with the same tag is
  addressed as if it were 1x; a doubled tag doubles the stored size. Tagged textures must reach the GPU untagged
  before they can be swapped for 2x versions.

## 2. The texture census [L: the composite's CreateTexture2D hook, `[uitex] probe=1` TEST ONLY build]

The probe logged every `CreateTexture2D` (size, format, usage, FNV-1a 64 of level 0's rows) and the log was joined
with the same hash of every DDS in the three UI packs, `Assets/UI`, `Assets/DLC` and the MODS folder.

- **Every UI texture checked arrives through the hooked call, with its pixels, after the composite has loaded:** the
  in-game textures are created during the game load (8-19 s after the composite's start in run 1), not inherited from
  the front end. Usage DEFAULT, one level.
- **Formats:** 32-bit art arrives as `R8G8B8A8_TYPELESS` (27) with the DDS's B,G,R,A bytes swapped to R,G,B,A by the
  EXE; tagged atlases the same; index textures as `R16_UNORM` (56) or `R8_UNORM` (61) for small indexes; compressed
  art as BC1/BC2/BC3 typeless (70/73/76).
- **Scope of one session (load plus every screen of `survey.py`, the city screen and the Civilopedia):** several
  hundred distinct UI textures, tagged and plain. All of them at 2x in RGBA would cost a large share of video memory.
  The largest are full-panel or full-screen art (atlases, loading images, the Dawn of Man picture, popup backgrounds),
  which a scope rule should leave out or treat apart.

## 3. Swapping textures on the GPU at creation [L: runs 2 and 3]

| Test | Texture | Result |
|---|---|---|
| solid magenta, same size | a plain top-bar button texture | the top-bar menu button is a solid square of the right size and place |
| solid magenta, same size | a tagged minimap frame texture | the frame area is magenta: a tagged atlas can be replaced at its own size |
| solid magenta, same size | a tagged icon font texture | applied (log), but the top bar's inline icons did not change: VP draws them from another atlas |
| 2x, two levels: level 0 doubled with a one-pixel checker, level 1 the original with green raised | two plain button textures | at UI 2x the checker shows one screen pixel wide, the buttons keep their size and place: **the EXE keeps the logical size, the GPU texture's real size is not read** |
| the same, UI scaling off | same | no green tint: level 1 is not used at 1x, presumably because the EXE's view covers the one level it parsed [I] |

So a swap at creation gives 2x art with no layout risk (a missed swap is today's picture), but only for textures that
reach the GPU untagged, and it should be made only when the UI is scaled (the composite knows `ui_scale` before the
game loads its textures), since the half-size level is not reached.

## 4. Upscaling methods [O: the offline spike, 8 samples, metrics in its README]

Samples: unit portraits and tech icons (each with the game's larger file), unit actions, icon-font glyphs, a button
strip, nine-patch button art, the city health bar, white unit-flag cutouts.

- **The game's own larger icons are the same art at 2x:** the larger files' cells shrunk to the smaller size match the
  smaller files' cells closely, with no outliers. They hold real detail outside the 1x
  neighbourhood's range that no interpolator can make, so they win wherever they exist. A bicubic downscale matches the
  small files slightly better than an area average.
- **Constrained classical upscale (chosen for the rest):** directional cubic convolution on premultiplied RGBA, then
  back-projection against the 2x2 box (corrections spread bilinearly: replicating them left 2x2 blocks on diagonals),
  then each pixel clamped to its source neighbourhood, per atlas cell. Shrinks back to the original closely, no pixel
  outside the source range (no halos or ringing), sharpest of the faithful methods, and the closest of the methods tried
  to the game's real 2x art (ahead of Lanczos, then nearest). Starting from Lanczos instead of the directional step is
  close behind and twice as fast; the directional step shows on diagonals and round rims.
- **Rejected:** Lanczos-3 alone (rings: an echo stripe inside the health bar, many pixels out of range); the fonts'
  alpha rebuild applied to cutouts (hard black rims around soft shadows and font icons, thin strokes broken into dots,
  much of the nine-patch glow out of range); bilinear (soft, and a pale fringe on straight alpha).
- **Cost:** about 17 s per output megapixel in numpy for the chosen method (80 back-projection rounds dominate);
  the whole interface set would take the better part of an hour in numpy. A native version is expected to be 50-100x
  faster [I until measured].

## 5. What follows for the route

- R1 (swap on the GPU) is shown to work for plain textures, with no layout risk. Tagged textures, much of the
  in-game set, also need an untagged copy of the game's own 1x file under the same name in a package folder, as the
  fonts already do (the EXE takes untagged replacements by name, ui-fonts-2x.md 4); the swap then replaces that copy.
- R2 (package folder of 2x files plus seeding the EXE's texture cache with logical sizes) was not probed; R1 makes it
  unnecessary unless the swap has a cost not yet seen.
- Open: the order of the package against EUI's and VP's own files of the same name (copy only names whose winning file
  is a base pack); fractional scales (1.25-1.75) draw level 0 point-sampled; memory per scope rule; where VP's own
  font icons live; the front end, never scaled, needs nothing.

## 6. The generator on a real install [L: 2026-12-06, `vp64uiart --sizes 150,200`, release build]

The game (Steam, build as above) with 8 mod folders (CP, VP, EUI compatibility files, Squads, Modpack Maker, More Unique
Components, Ingame Editor, Quick Turns) and the game's debug database for the atlas tables; 32 hardware threads, half the
available memory as the budget (about 9.3 GB). Read only; the output and its log stay local
(`c5-rc/vp64-work/uiart-run`). Counts, sizes and times only.

- **Exit 0 in 102 s** (wall clock, cold file cache): open 0.5 s, atlas tables under 0.1 s, candidates 21.2 s (reading
  every .xml and .lua for .dds names; 0.9 s with a warm cache), package 4.6 s, load and hash 0.5 s, making both sizes
  75.5 s, the indexes and files.txt under 0.1 s. Peak memory 5.9 GB
  (working set). With `--threads 7` (warm cache): 98 s, making 91 s, peak 2.6 GB: one large atlas sets the floor of the
  making stage, so more threads gain little.
- **Deterministic:** `--threads 7` gives a byte-identical files.txt (every file's SHA-256) to the default 32.
- **Coverage:** about half the candidates were made; most of the rest were excluded as block-compressed (not yet
  made then) or as not in the package, with smaller groups for loading screens, fonts, duplicates (those with
  different cell metadata logged), front-end-only art, no gain at 150, unsupported formats, loose files that win,
  8-bit and 1x1 textures.
- **Per size:** at both sizes most textures came from the upscale and the rest from the game's larger copy. **No
  "check failed" at either size.** Some larger copies named by the tables were not used: block-compressed ones (not
  read then) and atlases with no larger file beside them.
- **Package:** the untagged copies were written; the tagged candidates not copied are not in the package (a loose or
  mod winner, or a shadowed variant) or lose to a loose file.
- **Disk:** the stores and the package fitted the spec's estimate, a little above it with these mods.

### Compression: kept raw

XPRESS_HUFF (Windows Compression API, buffer mode) over each image's payload:

- **Ratio:** both stores came out well over half smaller; compressing store 200 takes 7 s on one thread. The first
  condition (at least 40 % smaller) holds.
- **Decompression, one thread, data in memory:** the whole store 200 in 3.13 s. This is an upper bound for any
  in-game set; scaled to the session census of section 2, the turn-91 set would take about 1.0 s. The switch loads
  the art of every recorded texture before it publishes the new size, so this time adds to it: more than the 0.5 s
  allowed. The second condition fails.
- **Decision: codec 0 (raw) stays.** Codec 1 remains reserved in the format (`ParseFileHeader` rejects it). It would be
  worth revisiting if the switch decoded on worker threads or loaded art lazily at first bind; the disk saving at 200
  would be large.

## 7. The switch in the compositor: no store, and how the UI binds its textures [L: 2026-12-07]

The art switch (`shell/composite/ui_art.h`) is wired into `shell_composite.dll`: CreateTexture2D and the writes
(UpdateSubresource, CopyResource, CopySubresourceRegion, Map) are shared with the model tap, CreateShaderResourceView and
PSSetShaderResources are its own hooks, and the Present tick picks the size from the applied scale. Its hooks are on
only while `ui_art=1` and a store under `<game folder>\VP64\ui-art` was loaded when the compositor started. The turn-91
save as in section 2 (CP, VP, EUI, 5114x2120, `ui_scale=200`), driven by civ5-dev-tools `c5auto.py` and `survey.py`.

- **No store, no change.** Without the folder the log says `ui art: no store, off` and the switch's hooks stay
  disabled (`hooks: ... models=1 uiart=0`). The survey's screens against two runs of the previous build: the UI is
  unchanged on every screen; the only pixels that moved between launches are the animated forests and water, which
  also differ between any two launches.
- **How the UI binds its textures** (a TEST ONLY trace build, not committed, with no store installed: every view of a
  texture that would qualify, i.e. 32-bit with initial data, default or immutable, one level, not a target; one load
  and one survey pass, about 15,000 frames):

| | Count |
|---|---|
| PSSetShaderResources binds of those views, immediate context | 14,996 (about one a frame) |
| the same on deferred contexts | 4,060,272 |
| VS, GS, HS, DS or CS SetShaderResources binds of those views | 0 (of 1.66 million VS calls and about 15,000 each for the others) |
| command lists executed / holding such a bind | 1,119,666 / 15,252 |
| command lists executed in more than one frame (any list) | 0 |
| draws with such a view bound, immediate / deferred | 29,992 / 4,158,833 |
| of them, a view bound in an earlier frame | 0 / 0 |

So the UI binds its art only through PSSetShaderResources, almost all of it on deferred contexts recorded and executed
within the frame, and no list is replayed: substitution at bind, with the immediate context's rebind at a switch, covers
every view the game uses (the gate of the plan's Task 3 holds).

Turning `ui_art` to 0 while the game runs puts the game's own textures back at the next Present and frees the art and
every record (`ui art: off at run time`); its hooks may go off with it, so a texture written meanwhile would be unseen.
Back at 1, the art follows textures created from then on, i.e. after the next load (`ui art: on again`).

## 8. Block-compressed and mipped originals, the log, the map-draw audit [O: ui_art_test on WARP, synthetic stores; 2026-12-07]

The switch now takes the originals the root-cause run found it refusing (design 5.8 fixes 2 and 3): block-compressed icon
atlases (BC1/BC2/BC3_TYPELESS) and mipped frame, scrollbar and slider art.

- **Qualifying:** an original's format (27, 70, 73, 76), any mip count, initial data for every level; only level 0 is
  hashed (block rows for BC). The record's mip count must equal the texture's: a mismatch is a miss. Textures seen first at
  a bind are read back the same way (level 0 into a 1-level staging texture of the same format).
- **The substitute** is always `R8G8B8A8_TYPELESS` with every level of its file (the output size's whole chain for a mipped
  original). Each view is mapped when recorded: `BCn_UNORM` to `R8G8B8A8_UNORM`, `BCn_UNORM_SRGB` to `R8G8B8A8_UNORM_SRGB`,
  R8G8B8A8 view formats unchanged, and a whole-chain view (MostDetailedMip 0, MipLevels -1 or the original's count) to the
  substitute's whole chain. A view of part of the chain, or of any other format, keeps the original: counted and logged once
  per texture (`... gets no substitute ...`).
- **Log:** `ui art: size 200%: N textures switched in M ms, K not in the store, F failed` at every switch (and `ui art: off:
  art released for N textures in M ms`); the game-end line separates textures recorded during the game (since the previous game end, or the session's start:
  front end, load and play), with the session's total beside it, from those alive, and
  counts views without a substitute and the audit's textures.
- **The map-draw audit** (fix 4): with `ui_art_misses=1`, each draw hook asks ui_scale's UI-draw test (the mip bias's:
  the vertex shader learned from a clip program's draw, `UiBias_IsUiDraw`). At a draw it does not count as UI, every
  substitute in pixel-shader slots 0-15 is logged once per hash: `ui art: non-ui draw <hash> <w>x<h>`; that texture belongs
  in the generator's name rule. Nothing is logged until a UI vertex shader is known. With `ui_art_misses=0` a draw costs
  one test of a flag. The live check is Task 19.

## 9. The coverage fixes on the real install [L: 2026-12-07, Task 19, branch at b153bcbb2]

The same install and mods as section 6; save at turn 91 with CP, VP and EUI; client 5114x2120; the game restarted for each
of 1x, 1.5x and 2x, OFF and ON (`ui_art_misses=1`). The output, logs and pictures stay local (`c5-rc/vp64-work/t19`).
Counts, sizes and times only.

- **Generator:** exit 0 in 216 s (making 207 s), peak 6.3 GB working set. Most candidates were made; the exclusions
  now include map art. No "block-compressed" exclusion is left: block-compressed originals, mipped ones among them, are
  made.
- **Per size:** as in section 6, most textures from the upscale and the rest from the game's larger copy; the mipped
  textures' levels come from the area downscale, the game's own levels, the larger copy and the upscale.
- **Report against log:** the `.tsv`'s rows, verdicts, reasons and per-size top-level methods add up to the log's
  counts exactly. The `.tsv` gives one method per size (the top level's), not the method of each level that 5.8 names;
  the level counts are in the log only.
- **Disk:** the stores grew to several times their size in section 6. The full RGBA chains of the mipped and BC
  originals (some of them large decals that should not be candidates at all) make most of the growth.
- **Switch:** both stores load. At load, 2x switched 582 textures in 563 ms (3 not in the store: no
  gain at 200), 1.5x 585 in 307 ms. The second switch after an in-game reload took 168 ms and 110 ms. 0 failed, 0 views
  without a substitute, 0 loads stopped.
- **Game end** (after an in-game reload): 718 textures recorded during the game, 157 alive; at the first bind 184
  checked, 20 recorded, 58 refused by description, 0 queue full. Binds substituted: 4.36 M at 2x, 4.95 M at 1.5x, 0 at 1x
  (0 switches).
- **Owner's list, all enhanced at 1.5x and 2x:** the base icon font (top bar tourism and trade-route icons, every inline
  icon of the city screen's left panel), the unit and process atlases (the tech tree's unlock icons), and the mipped
  frames and scrollbars.
- **Misses:** about 1,045 per ON session, against 1 in the comparison before. Accepting BC and mipped formats makes the
  3D textures qualify; almost all of them are no candidate at all. One is a candidate with no gain at 150. The miss list
  no longer singles out interface textures.
- **Map-draw audit:** 22 textures across the 2x and 1.5x sessions. 12 are interface art (`grid9*` frames,
  `scrollbar*`, `productionpanelmeter`) drawn in the city screen with a vertex shader the UI-draw test has not learned:
  false positives of the test, not map art. 10 are map art the name rule missed: river and flood-plain decals and a
  hex-contour overlay. They are candidates because rule 2 reads `.dds` names from every XML, not only interface XML
  (`Assets/Overlays/Highlights.xml`, VP's `farm_types.xml`).
- **Cost:** frame rate 120 fps (the display's refresh, v-synced) OFF and ON on the HUD, tech tree and city screen at
  2x, worst frame 15-17 ms in both; process CPU time over 10 s is within run-to-run noise. A bind-hook cost below the
  8.3 ms frame budget does not show here.
- **Memory at 2x:** GPU dedicated memory 1,715 MB OFF, 2,778 MB ON (+1,063 MB; +665 MB at 1.5x, +95 MB at 1x). Process
  memory unchanged (working set about 1.2 GB, private 1.5 GB both ways). Spec 6 estimated about 600 MB at 2x.
- **1x identity:** the opaque top-bar segments differ by 0 px; the tech tree's unlock icons match; the remaining
  differences are in translucent panels over the moving world, as between two OFF launches.

## 10. After Tasks 20-22 [L: 2026-12-07, branch at 5ca1ca614]

The same install, save, mods, client size and method as section 9, run again after Task 20 (names from interface files
only, per-level methods), Task 21 (a second rule to learn UI vertex shaders, misses only at UI draws) and Task 22 (store
codec 1). Counts, sizes and times only.

- **Generator:** exit 0 in 227 s (making 219 s), peak 5.9 GB working set. Fewer candidates are seen than in section 9,
  and fewer of them are map art.
- **What Task 20 removed:** the map decals, the overlay textures and the mods' Strategic View unit flags made last time
  are no longer seen. No decal-pack row, and no `hex_contour*`, `riverbank*`, `floodplains*` or `crops_*` name, is
  left. Nothing new is made. The owner's list (the base icon font, the unit and process atlases, the frame and
  scrollbar art) is still made.
- **Per size:** as in section 9. The `.tsv` now gives each mipped texture's levels as runs (for example `upscale x1,
  area x5, game x1`); the level sums equal the log's.
- **Stores (codec 1):** every file is codec 1, 0 codec 0, 0 check failures. The stores are several times smaller than
  the raw ones of section 9.
- **Switch:** both stores load, no codec error and no "needs Windows 8" line. At load, 2x switched 475 textures
  in 1,447 ms (decode 1,105 ms), 1.5x 478 in 885 ms (decode 662 ms); after an in-game reload, 51 in 265 ms (decode 205)
  and 51 in 166 ms (decode 128). Section 9's raw stores took 563 ms and 307 ms at load: decoding makes the switch about
  2.6 to 2.9 times longer, and is about three quarters of it.
- **Game end:** 603 recorded, 42 alive; at the first bind 184 or 185 checked, 10 recorded, 58 refused; art in use before
  the last switch 42 textures (4 BC, 4 mipped); 0 failed, 0 views without a substitute. Binds substituted: 4.39 M at 2x,
  4.20 M at 1.5x, 0 at 1x.
- **UI vertex shaders:** 4 learned at 1.5x and 2x (3 from clip programs, 1 by the new rule), 1 UI context, no cap
  reached. At 1x none is learned (no clip program draws), so nothing is listed or audited there.
- **Map-draw audit:** 12 lines at 2x and 10 at 1.5x, all interface art; no map art any more. 11 are the `grid9*` frames
  and `scrollbar*`: they are drawn through the third clip-learned shader with 2 vertex-shader constant buffers bound,
  0.5 to 0.9 s before that shader is learned from its clip program, so the new rule (no constant buffer) does not catch
  them. The 12th is `productionpanelmeter`: its own vertex shader, 2 constant buffers bound, on the UI context, never
  learned.
- **Misses:** 2 per session (1,045 in section 9), neither a candidate: two textures first drawn on the reload's loading
  screen. "Not in a store" stays about 1,040.
- **Memory at 2x:** GPU dedicated 1,715 MB OFF, 2,588 MB ON (+873 MB; +545 MB at 1.5x, +95 MB at 1x), against +1,063 MB
  in section 9. Process peak over the session: private 1,687 MB ON against 1,560 MB OFF, virtual 2,343 MB against 2,256
  MB; current sizes unchanged (about 1.5 GB private, 2.2 GB virtual).
- **Cost and looks:** 120 fps (v-sync) OFF and ON. The owner's items are enhanced at 1.5x and 2x as before; map rivers
  look the same OFF and ON.

## 11. Which draws are the UI's: the unclipped twins [C: the EXE's shaders, build 26577625 (and 4390913); 2026-12-07, Task 23]

Section 10's audit lines come from a false premise. Task 21 learned a UI vertex shader from "a draw on the UI context with
no vertex-shader constant buffer", after `idea-ui-scaling.md` 6c test 2 (one pass-through program with no constant buffer).
The game's shaders say otherwise. All 1,417 of them are DXBC blobs in the EXE (380 VS, 1,034 PS, as `asset-pipeline.md`
counted). Read with `D3DDisassemble` (local only, D83: nothing copied here but sizes and FNV-1a hashes):

- **The UI's vertex shaders read constant buffers.** The vertex shader beside clip program 01864711 (FNV 6499b208, 904 B)
  declares CB0[21] and CB1[4]. It picks each sprite's rectangles from CB0 through a `BLENDINDICES` index and projects with
  CB1 rows 0-3. Its 3D sibling (13dac2d8) uses CB1[15]. The vertex shaders beside 88345e21 (353de3e2 family) read CB0[6] and
  CB1[4]. The grid9 frames' and meter's "2 vertex-shader constant buffers" are these, not stale bindings.
- **The UI effect builds every pixel program twice.** Each clip program has an unclipped twin: the same program without its
  four-discard rectangle test and its `SV_POSITION` input. 30 of the 33 pairs have identical instructions once the eight
  clip instructions are removed. The other 3 (the a0d6b4e7 family) differ only in where the compiler put an early
  `ret`/`else`. Each twin is 252 to 276 bytes smaller, sits just before its clip program in the same block of the EXE (the
  vertex shaders, then the twins, then the clip programs), stores its handle beside the clip program's (6717b304 at
  `0x2C72974`, 01864711 at `0x2C72978`), and is unique in the EXE.

| Clip family (3 compiles) | Unclipped twin family | Inputs (no `SV_POSITION`) |
|---|---|---|
| 88345e21 99fb1368 28adbac4 | 65bbc6f1 c94662f7 b99eb48a | TEXCOORD0, TEXCOORD1.zw, COLOR0 |
| a0d6b4e7 59278836 22cd70e8 | 83de66e9 9aeda2e3 2fb1d08d | the same |
| 29d944e1 70647a1e 7b042a76 | 7179b078 611b7035 55df0f6b | the same |
| 1f213e91 ef944ce6 3fc2c57f | 2bd98928 a1289424 9cf9e1e2 | the same |
| 01864711 09fa0850 dedf868e | 6717b304 a3136043 831e5f8c | TEXCOORD0, TEXCOORD2.zw, COLOR0 |
| d911101e 79f6565c 16772a18 | d51d13bd fb545dda f2a7e38d | TEXCOORD0, COLOR0 |
| b20d012b 58627078 892dd411 | b932866b 0dc150ca b5cba1b1 | the same |
| 32a5a5be 467ffd5f 5d03fbbd | 7f4cb32f 754bed1b fd0cf7f7 | the same |
| a99393a1 89ff58d2 bb22dbe7 | b8968ce1 21545624 baf387b7 | the same |
| 45c661ad f790e98f c23e4a61 | 6defd431 b321d097 85830a31 | the same |
| 4458ac86 fa138dec 41e5e40b | 7fdc8baf f6a2d98e ead2598f | the same |

- **The grid9 frames' pixel shader is 6717b304's object.** Their vertex shader was later learned from 01864711, so it is
  one of the two vertex shaders whose outputs feed that program (6499b208, 13dac2d8). Of the EXE's 1,034 pixel shaders, the
  only ones with textured inputs that link to those outputs are the 01864711 family and the 6717b304 family. The others
  read no input, or `TEXCOORD0` alone: generic depth or solid-colour programs. productionpanelmeter's vertex shader sits
  0xA80 bytes before the one learned from 88345e21, which points to the same block's vertex shaders and twins. This is
  inferred [I]: the next live run checks it.
- **Linkage alone is not enough.** The pixel shaders that link only to vertex shaders able to feed a clip program include a
  block that is not UI (7b5562ba, 106db98d: a radial falloff and a gamma-corrected `t7` sample, beside vertex shader
  45859ba7). So the test is the twin by hash, not "links to a UI vertex shader".
- **Found as the clip programs are.** The create-site scan (`UiClipScan`, re-run in Python on the EXE images) finds all 33
  twin blobs and all 33 create sites in both builds. The same scan finds 29 of the 33 clip programs' sites (none for
  89ff58d2, bb22dbe7, 45c661ad, f790e98f), so the twins of those four families are known even where their clip programs are
  not.

**The fix (Task 23).** `ui_scale.cpp` knows the twins (`kUiTwin`, index for index with `kUiClip`) and resolves their objects
with the clip programs'. A draw whose pixel shader is a twin is treated as a clip program's draw: its vertex shader is learned
(UI on every context) and its context becomes a UI context. The test runs only on the path that already reads the pixel
shader (vertex shader not learned yet): 33 more pointer comparisons. A 3D or map draw never uses a twin, so it is never
accepted. Rule (b) is kept for the constant-free pass-throughs. The clip-and-twin list now holds 16 vertex shaders (it held
8): the UI block has 10 vertex-shader families, each compiled 3 times, and a device uses one compile of each.

**What the next live run should show** (`ui_art_misses=1`, 1.5x and 2x):
- "33 of 33 unclipped twins ... found in the EXE, 33 with a create site", then "N unclipped twin objects found".
- "learned from UI program PS 6717b304 (the unclipped twin of clip program 01864711)" at or before the first grid9 draw.
- 0 `non-ui draw` lines for `grid9*`, `scrollbar*` and `productionpanelmeter`. If productionpanelmeter is still listed, its
  line now names the pixel shader's program (or none). A none means it is not a twin, and its pixel shader's bytecode is
  needed next.
- No more than 16 vertex shaders learned from programs, and no "held" line.

## 12. A larger copy that is not the same art [O: the generator on a real install; L: Task 28, 2026-12-07]

Played at 2x, the Found City marker on the map (the settler's recommendation) was far too large and looked stretched.
The atlas table pairs files by atlas name and icon size alone, and section 4's rule
("the game's own larger icons are the same art at 2x") took the table's largest file of the atlas, shrunk per cell, as
the 2x art. For some icon atlases that is wrong: the largest file is drawn on a background that the smaller sizes do
not have, so it is not the same art. The 2x texture was that other art, so the icon came out as a large badge where the
game shows a small glyph.

**The check (Task 28, `LargerMismatch` in `produce.cpp`).** Before a larger copy is used, it is shrunk to the 1x cells
(premultiplied, the same bicubic shrink as the check after making) and compared with the 1x on alpha only: the share of
each cell's pixels whose alpha differs by more than half the range (clear in one, solid in the other). The worst cell
decides. Above 10 % the larger copy is not used, the texture is upscaled from the 1x instead, and the log says so
("larger copy X of Y not used: not the same art (NN % of cell K changes from clear to solid or back, more than 10 %)").

**Calibration on the real install** (base game, expansions, DLC and the 8 mod folders): the threshold sits in a wide
gap between what the pairs that are the same art reach and what the pairs of different art reach. A colour-based
measure (mean difference over the cell) left only a narrow gap and was dropped.

The run on the real install after the fix: the larger copies of different art are refused, and every other larger
copy is used as before.
