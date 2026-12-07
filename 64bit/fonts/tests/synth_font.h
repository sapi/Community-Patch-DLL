// synth_font.h - a synthetic Civilization V font install for the tests of vp64fonts. Nothing here is derived from the game.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shape model. One vector description of 63 glyphs (space, 0-9, A-Z, a-z) in design units of a 24 pt font: x right from the
// pen position, y UP from the baseline, cap height 17, x-height 12, descenders to -5; stems are 2.4 units thick. A glyph is an
// ordered list of operations: add a box, an elliptical ring (outer radii rx, ry; thickness t; t >= r gives a filled ellipse),
// or a thick segment (distance <= t/2 from it), and cut (remove) the same shapes from what the glyphs has so far. Glyph '9' has
// a hook that descends 1.5 units below the baseline, 'g' 'j' 'p' 'q' 'y' descend to -5, 'Q' has a tail below the baseline.
// The font of size pt is the same description scaled by pt / 24 in both directions about the pen position and baseline, so the
// 24 pt font is the source of the others (a rebuilt outline from 24 pt, scaled by pt/24, reproduces the others up to the
// 1 px cell rounding). A pixel's value is its coverage by 8 x 8 point samples, 0..255, rounded.
//   cell      : x from floor(minx*s) - 1 to ceil(maxx*s) + 1, y from ceil(maxy*s) + 1 down to floor(miny*s) - 1 (s = pt/24)
//   originx   : cell left edge relative to the pen position (px); originy: cell top edge above the baseline (px)
//   a, b, c   : originx, cell width, round(advance*s) - a - b (as FreeType's left bearing, ink width, right bearing)
// Cells are packed left to right, top to bottom into the declared 512 x 512 texture with 6 px gutters.
//
// Install layout (as the game's): <root>\Resource\DX9\UITextures.fpk and <root>\Assets\UI\Fonts\Tw Cent MT\TwCenMT{14..24}.ggxml.
// The .ggxml has the format's skeleton: <glyphgen> with <textures>, <styles>, <glyphs> (+ metrics attributes),
// <imports>, <toolonly> (<metainfo>, <glyphsets>). Per font five textures in the order plain, Base, Shadow, Stroke, Soft: names
// "", "TwCenMT<pt>Base" ... (role = name suffix; one name holds a space), src = name + ".dds". Every texture is block-tagged "BC004": a deduplicated 4 x 4 tile atlas (256 px wide)
// plus a 16 bit "<name>-index.dds". Stroke, Shadow and Soft are made from Base by Stroke/Shadow/Soft of vp64_fonts.h with the
// parameters in SynthFont::fx (fixed synthetic values), rounded to whole numbers like the stored textures.
#pragma once
#include "vp64_fonts.h"
#include <map>

struct SynthOptions
{
	bool drop9 = false;         // the '9' of every font is moved down a row in its cell (the cell is one row taller)
	bool breakTexSize = false;  // TwCenMT24.ggxml declares 256 x 256 while its textures are 512 x 512
	bool glyphOutside = false;  // in TwCenMT24.ggxml the rectangle of 'A' reaches past the right edge of the texture
	int missingFont = 0;        // that point size (14..24) gets no .ggxml file
	double nudgeI = 0;          // the 'i' of the 16 pt font is drawn this many px right in its cell (as a whole-pixel rounding may)
};
struct SynthEffectParams
{
	double shadowOp, softSigma, softGain, strokeR;  // shadow offset is 1 px
};
struct SynthFont
{
	int pt = 0;
	Vp64Fonts::Font font;     // as written to the .ggxml (parsed back it is equal)
	std::wstring ggxmlPath;
	SynthEffectParams fx = {0, 0, 0, 0};
	Vp64Fonts::Image base, stroke, shadow, soft;  // the generated 1x layers (whole numbers 0..255), 512 x 512
	std::map<std::string, Vp64Fonts::Image> bySrc;  // src -> layer image (plain is the same as base)
};
struct SynthInstall
{
	bool ok = false;
	std::string err;
	std::wstring root, fpkPath, fontDir;
	std::vector<SynthFont> fonts;  // 14, 16, ... 24 (all six, also one whose .ggxml is withheld by missingFont)
	const SynthFont* Find(int pt) const;
};
// Creates root (and parents) and writes the install into it.
SynthInstall MakeSynthInstall(const std::wstring& root, const SynthOptions& opt = SynthOptions());

// The base layer of a font drawn into the cells of `cells` (its glyph rectangles, originx/originy and texW/texH) from the same
// vector description at scale (cells.pt / 24) * sx horizontally and * sy vertically about the pen position and baseline, each
// glyph moved right/down by shifts[ch] = (dx, dy) px when listed. With sx = sy = 1 and no shifts it reproduces SynthFont::base
// (pass drop9 as in the options). This is the hook for tests of the registration fit: a "game" font whose glyphs are slightly
// scaled and shifted versus the 24 pt source.
Vp64Fonts::Image RenderSynthGlyphs(const Vp64Fonts::Font& cells, double sx, double sy,
                                   const std::map<int, std::pair<double, double> >* shifts, bool drop9);
// Writes the files of a pack (name -> bytes) in the game's FPK_ layout. Exposed for tests of other layouts.
bool WriteSynthPack(const std::wstring& path, const std::vector<std::pair<std::string, std::vector<uint8_t> > >& entries);
// Creates a folder and its parents; true when it exists afterwards.
bool MakeDirs(const std::wstring& dir);
