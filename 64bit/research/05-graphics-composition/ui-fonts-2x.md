# Interface fonts at 2x, generated on the player's machine (2026-12-06)

Status: spike done, live-tested; the product generator and its installer step are being built (branch
`claude/vp64-hidpi-fonts`, on top of `vp64-ui-scaling-idea`). Companion to [idea-ui-scaling.md](idea-ui-scaling.md)
section 7, which asked whether higher-resolution textures could follow the UI scaling.

**The problem.** With UI scaling (idea-ui-scaling.md section 6) the interface is laid out at client / s and drawn at
full resolution, so every glyph texture is magnified s times by the sampler. Text is the most visible part, and it
comes out blurry. Fonts are pre-rendered textures, not vectors, so sharper text needs new textures.

**The answer, in short.** The glyphs can be rebuilt at 2x from the game's own 24-point glyph bitmaps alone: no font
file, no network, no machine learning. The rebuilt textures are placed in a mod-style package folder, which the game
loads with the `.ggxml` files unchanged. A second mip level holding the game's own 1x texture keeps the picture
identical when the UI is not scaled. Everything below was measured on build 26577625, VP 5.5 (VP64 0.1b7 era), on
the turn-91 save used for the UI scaling tests, windowed at 5120x2160 (client 5114x2120).

Rule D83 / G2 governs all of it: no texture, glyph or picture of the game, and nothing derived from them, is
committed or shipped. The generator reads the player's install and writes only into the player's install.

## 1. How the game stores its interface fonts [C: this repository's spike reading the install, no EXE study]

- **Six fonts,** `Assets/UI/Fonts/Tw Cent MT/TwCenMT{14,16,18,20,22,24}.ggxml`. Each declares a texture `width` and
  `height`, five texture layers and one glyph record per character (texture rectangle `u`, `v`, `width`, `height`,
  origin `originx`, `originy`, advances `a`, `b`, `c`). The `toolonly/metainfo` element records the point size and the
  tool the textures were made with. The typeface, Tw Cen MT, is a Monotype font that is not freely licensed and is not
  on every machine.
- **Five layers per font:** plain, Base, Stroke, Shadow, Soft. The texture file names come from the `.ggxml` `src`
  attributes, and a name may contain a space.
- **The textures live in `Resource/DX9/UITextures.fpk`** (an `FPK_` pack: a count, then name, sizes and offset per
  entry) and are **block-tagged**: the DDS carries `BC00n` at offset 0x74 and is a deduplicated n x n tile atlas, with
  a companion `<name>-index.dds` (16-bit, one entry per tile, row-major) that rebuilds the logical texture. The font
  textures are single-channel 8-bit (A8) tile atlases of this kind. idea-ui-scaling.md section 7 says what the EXE
  does with the tag (stored size = index size x n).
- **The effect layers follow from the Base layer** (fitted on the game's own 1x layers):
  - Shadow = Base over a shifted copy at a fitted opacity.
  - Soft = Base over a Gaussian of Base times a gain; sigma and gain are fitted per font at install.
  - Stroke = an outline offset of r px around the ink, r fitted per font at install, computed as a distance
    transform of a bicubically upsampled Base (what is left over is the old renderer's own rounding).
  - The fitted values themselves are not recorded here (G2 / D83): the installer measures them again each time.

## 2. Ways of making 2x glyphs, and how they scored [C: spike]

The score: render the glyph at 2x, shrink it back by a 2 x 2 box average, and compare with the game's own 1x glyph
(per-glyph rmse of 255, median and 90th percentile over the printable ASCII glyphs). Each candidate gets a global x and
y scale and a per-glyph sub-pixel shift, fitted to minimise that error. Low is better; it favours anything that
inherits the game's own hinted shapes.

The candidates were Tw Cen MT from the TTF (FreeType, unhinted, fitted embolden), two free look-alikes under the OFL
(Jost and League Spartan, best weight) and the rebuild from the 24 pt bitmaps. The rebuild scored best at every size it
could be compared at, the TTF came close behind, and the look-alikes were clearly worse. The scores themselves are
not recorded here (G2 / D83).

- **The TTF** gives clean shapes but needs a font file the player may not have and that cannot be shipped; the 2008
  renderer's hinting also changed some sizes and strokes, which the TTF does not reproduce.
- **The free look-alikes** had to be scaled down well below their nominal size to fit Tw Cen MT's boxes. Both lose
  clearly: they are different typefaces.
- **The rebuild (chosen):** each 24 pt glyph cell is upsampled 12x (cubic), smoothed lightly (Gaussian sigma 0.35
  source px), and thresholded at 128 into a high-resolution ink mask. A target cell at any size samples that mask,
  4 x 4 supersampled and area-averaged. Alignment: box centre to box centre in x, baseline to baseline in y, because
  the old renderer rounded side bearings differently per size (the same glyph's side bearing changes between sizes; aligning
  pen to pen dropped the left stems of some narrow glyphs). It needs only the game's files, and it beats the TTF at every
  size it can be compared at. 24 pt at 2x is its own source upsampled, which works but adds no detail.

## 3. Digits and capitals in one band [C: spike; L: section 5]

The game's own bitmaps do not put every digit on one baseline and one height. At 1x that is barely visible; at 2x,
sharp, some digits look larger than the ones beside them. The per-glyph vertical fit added jitter of its own.

The rebuild therefore puts digits and capitals (except `Q`, which keeps its tail) in one band: they share the
baseline (the per-glyph vertical shift is ignored for them), the flat height (median of `1 2 4 5 7 E F H I L T Z`)
is scaled to a whole texture pixel, and a glyph past the band is squeezed back to within 2 % of it. Shorter glyphs
(the pointed `A`, `M`, `4`) keep their shape; lowercase and punctuation are untouched. The digits then line up. The
shrunk-back score moves away from the game's shapes on purpose.

### 3a. Each glyph placed across its box as the font designed it [C: the generator on a real install; L: Task 28, 2026-12-07]

Played at 2x, some letters looked shifted inside their words. The game draws only each glyph's rectangle, and the 1x
rectangles are tight around the 1x ink. The per-glyph fit (scale and shift against the 1x Base) therefore copies
whatever sub-pixel placement the 1x hinting gave each size, and a sharp 2x glyph shows it. Averaged over the six sizes
(in units of the point size), that placement comes out close to the font's design, because each size's rounding
differs.

The rebuild now does for horizontal placement what section 3 does for heights (`PlaceByDesign`, `src/placement.cpp`):

- **The design offset** of each character is the mean, over the six fonts, of its ink offset divided by the point size
  (`DesignOffsets`). A glyph centred in the font's design stays centred; one with a bearing keeps the same bearing in
  proportion to its size.
- **Each 2x glyph is moved** (its fit's horizontal shift) so that its ink sits at design offset x point size, measured
  on the rendered 2x cell.
- **The rectangle is kept.** A move stops where it would push more than 1 % of the glyph's ink outside its rectangle;
  such a glyph is moved as far as allowed and counted as held. The `.ggxml` is unchanged.

The log's "placed by design" line gives, per font, how many glyphs moved, the largest move and how many were held.
Vertical placement is unchanged and still follows the per-glyph fit.

## 4. Getting the textures into the game [L unless marked]

- **A package folder, as EUI and VPUI install:** `Assets/DLC/<folder>/` with one `.Civ5Pkg` per UI skin (BaseGame,
  Expansion1Primary, Expansion2Primary at priorities 050, 150 and 250, each naming a `Fonts` directory) and the
  textures under the game's own file names. The game loads them in place of the pack's.
- **The `.ggxml` stays as it is.** Glyph texture coordinates are computed from the declared size, so a texture of
  twice that size lines up with no other change (the [I] of idea-ui-scaling.md section 7, now confirmed).
- **File form:** an untagged A8 DDS: the original header with height and width set, pitch 0, the 0x74-0x7B tag bytes
  zeroed. The EXE's own DDS parser takes it.
- **A 1x mip level keeps the unscaled picture identical.** Each DDS carries two levels (`DDSD_MIPMAPCOUNT`,
  `DDSCAPS_COMPLEX | DDSCAPS_MIPMAP`, mip count 2): level 0 the rebuilt 2x texture, level 1 the game's own 1x texture
  byte for byte (rebuilt from atlas and index). The EXE uploads the chain and the UI sampler picks the level, so the
  package can stay installed with scaling off.
- **Not the compositor's `CreateTexture2D` hook** [I]: the EXE uploads the tagged atlas and its index, not a logical
  texture, so swapping texture data there would fight the tile scheme. The package route needs no patch code at run
  time.
- **Not a switch per session** [I]: the EXE scans `Assets/DLC` at startup, before the proxy loads, so the package
  cannot follow `ui_scale` from one session to the next. Catching the font file opens instead (an import-slot hook)
  would depend on fonts loading after the proxy does, which was not checked. The mip level makes it unnecessary.

## 5. Live results (2026-12-06, the turn-91 save, top bar compared pixel by pixel)

- **Rebuilt 2x package, UI at 2x,** against the original font at UI 2x: the text visibly sharper; see below.
- **Banded package, UI at 2x,** against the unbanded package: digits in one line.
- **With the 1x mip level, scaling off,** against the original font at 1x: the same picture (the only differences in
  one column at the bar's right edge, over the map); without the mip level (control) the text differs clearly.
- **With the 1x mip level, UI at 2x,** against the same package without it: the same picture but that edge column.

At UI 2x (layout 2557 x 1060, scale 2.000 in the compositor log) the rebuilt text is in the right place, at the right
size, with sharp edges where the original is a blur; outlined text (city banners) and tooltips too. Inline icons in
text (font icons) are separate textures and stay soft. Not checked live: the front-end menus themselves (in game at
1x is the same sampling case), fractional scales, every screen.

## 6. Fractional scales (1.25 to 1.75) [C: simulation, `gpu_sim` of the spike; I for the game]

The scaling scales the UI's projection, so glyph quads sit at whole layout pixels times s; at s = 1.5 half the glyphs
land on half pixels, which bilinear sampling softens ("glyphs slightly uneven" in idea-ui-scaling.md 6d). A
simulation of the draw (D3D11 pixel centres, bilinear, no mips; exact against the textures at 1x and 2x) compared
each option with the outline sampled directly per screen pixel: today's 1x texture, a texture made at s, the 2x
texture, and a texture made at s with its quads snapped to whole pixels. The 2x texture came out closest at every
scale tried (1.25, 1.33, 1.5 and 1.75), today's 1x texture furthest.

One 2x set covers 1.25-2x; snapping quads (an engine change) does not help. *Qualified 2026-12-10 (idea-ui-scaling.md 10): the snap tried here rounds each quad corner, which resizes the glyph and resamples again; moving the whole quad onto the texel grid of a texture made at s gives the outline at whole pixels exactly, crisper than the 2x texture (fuzz 0.42 against 0.54 at 16 pt) in a bilinear model. Built and tried live the same day: the game samples fonts with a point filter, the snap changes nothing visible, and the 1.5x font measures softer than the point-sampled 2x one (fuzz 0.50-0.53 against 0.39-0.42). The original finding stands.* With the mip level the sampler may blend
toward level 1 at fractional scales [I: depends on the sampler's mip filter, not measured]. Above 2x the same reasoning
points to a texture at ceil(s). Below 1.25x not studied. For 2.5x and 3x the generator's `--scale 4` writes a 4x + 2x +
1x chain (mip levels must halve, so 4x rather than 3x; level 1 is the 2x texture of `--scale 2` byte for byte) [C:
`fonts/` tests; I: the game at those scales, not run live].

## 7. Cost [C: spike, Python with numpy, one thread, 32-thread desktop, 2026-12-06]

One size (20 pt): read the pack and rebuild its textures 0.1 s; build the outline masks 1.1 s; fit the scale and
register every glyph 75.6 s; draw the 2x texture from the fit 0.1 s; the stroke, shadow and glow layers 8.6 s;
total 85.8 s. All six sizes: about 9 min, or about 1 min without the fit search. A native version is expected to take
seconds to a minute [I until measured]; it must be benchmarked on a slower machine too.

**Saving the fit was considered and rejected (project owner, 2026-12-06).** The fit (two scales per size, a shift
per glyph, a few blur and outline sizes) is measured from the game's textures. Its numbers cannot
rebuild a glyph without the player's bitmaps, but they are derived from the game's files, which G2 / D83 exclude,
and the only exception so far (D263, the EXE address tables) is a named maintainers' decision. Decision: ship none of
it, save nothing on the player's machine, and run the search at every install.

## 8. What did not work, or is not needed

- Pen-to-pen alignment of rebuilt glyphs (left stems lost; section 2).
- Free look-alike fonts (section 2).
- A texture made at the fractional scale itself, or snapping quads (section 6).
- In the live tests: a test install whose post-install step rewrote `shell_composite.sha256` was not undone by
  restoring the composite's files, so the next launch refused the original composite (the manifest still named the
  test DLL) and VP64 ended the game (exit code 3, `composite-refused`). Install the manifest as a tracked file of the
  install, and check it (`shell_manifest.py check`) after every restore.

## 9. Open

- The product generator and its installer step (in progress): the font search at install, the package with the mip
  level, its removal with the patch.
- The front-end menus and fractional scales, live.
- Font icons and other UI images (idea-ui-scaling.md section 7: images need their stored size kept logical).
