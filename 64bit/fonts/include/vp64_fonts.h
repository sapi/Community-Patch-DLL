// vp64_fonts.h - public types and entry points of vp64fonts (the 2x interface font generator of the VP64 installer).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// VP64's one rename retry (VP64_RENAME_RETRIES, VP64_RENAME_WAIT_MS; the installer uses the same two): relative to this
// file, so every build of the fonts sources finds it without an include-path flag
#include "../../common/include/vp64_rename_retry.h"
#include <stdint.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Vp64Fonts
{
// A grey image, row-major, one float per pixel in 0..255 (not clipped while it is being processed).
struct Image
{
	int w = 0, h = 0;
	std::vector<float> px;
	Image() {}
	Image(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * (size_t)h_, 0.0f) {}
	float& at(int x, int y) { return px[(size_t)y * (size_t)w + (size_t)x]; }
	const float& at(int x, int y) const { return px[(size_t)y * (size_t)w + (size_t)x]; }
};

// The entries of a UI pack (.fpk), keyed by lower-cased entry name.
using Pack = std::map<std::string, std::vector<uint8_t>>;

// fpk.cpp. Layout: u32 version, "FPK_", u16 0, u32 count; per entry u32 name length, name (padded to 4), u32 a, u32 b,
// u32 size, u32 offset. false with a message in err when the file is missing or not in that form.
bool ReadFpk(const std::wstring& path, Pack& out, std::string& err);

// dds.cpp.
// The little-endian u32 at d[p..p+3] (the caller checks the bounds), and its write; shared by fonts/ and uiart/.
uint32_t U32(const std::vector<uint8_t>& d, size_t p);
void PutU32(std::vector<uint8_t>& d, size_t p, uint32_t v);
// A float pixel as a byte: rounded half to even (the default rounding mode), clipped to 0..255, NaN 0.
uint8_t Q(float v);
// n from the "BC0nn" block tag at offset 0x74 of a DDS file, 0 when there is none.
int BlockTag(const std::vector<uint8_t>& dds);
// The texture as the game sees it: an untagged DDS is its plain 8 or 16 bit surface; a block-tagged one is rebuilt from
// its atlas tiles gathered by the 16-bit <name minus .dds>-index.dds, row-major, tiles per row = atlas width / n.
bool LoadTexture(const Pack& pack, const std::string& name, Image& out, std::string& err);
// An untagged A8 DDS with every level of levels (the caller's, each normally half the one before): origHeader's first 128 bytes
// (padded when shorter) with height/width of levels[0], pitch 0, flags |= 0x20000, mip count levels.size(), caps |= 0x400008,
// bytes 0x74-0x7B zero; then every level in order, each rounded half-to-even and clipped to 0..255 (Q).
std::vector<uint8_t> WriteA8Levels(const std::vector<uint8_t>& origHeader, const std::vector<const Image*>& levels);
// imageops.cpp.
// scipy ndimage.zoom(order=3, mode='grid-constant', grid_mode=True): output pixel centres map to the input by (i+0.5)/U-0.5;
// cubic B-spline with prefilter (pole sqrt(3)-2) on the input padded by 12 zeros, zero outside. Output is (w*U) x (h*U).
Image ZoomCubic(const Image& src, int U);
// In place, separable, kernel radius int(4*sigma+0.5), truncate 4. Edge::Zero = scipy mode='constant'; Edge::Reflect = scipy
// mode='reflect' (half-sample symmetric, repeated for kernels wider than the image).
enum class Edge { Zero, Reflect };
void Gaussian(Image& img, double sigma, Edge edge = Edge::Zero);
// Euclidean distance of every pixel to the nearest non-zero pixel of ink (scipy distance_transform_edt(ink == 0)); with no
// ink at all every value is 1e9.
std::vector<float> DistanceToInk(const std::vector<uint8_t>& ink, int w, int h);
// Bilinear sample at (x, y) in pixel-index space (pixel i is at coordinate i); a point outside [0, n-1] gives 0 (scipy map_coordinates order=1,
// mode='constant'), no blending toward 0 in the half-pixel band outside.
float SampleBilinear(const Image& img, double x, double y);
// Mean of each k x k block; trailing partial blocks are dropped (output is (w/k) x (h/k)).
Image BoxDown(const Image& img, int k);
// The image moved right by dx and down by dy as scipy shift(order=1, mode='constant'): a source point outside [0, n-1] gives 0,
// inside it interpolates real pixels only (no blending toward 0 across the border).
Image ShiftBilinear(const Image& img, double dx, double dy);

// ggxml.cpp. One record of <glyphs>: ch = character code, (u, v, width, height) = rectangle in the texture, a/b/c = advances
// (left bearing, ink width, right bearing), (originx, originy) = offset of the cell from the pen position on the baseline.
struct Glyph
{
	int ch = 0, u = 0, v = 0, width = 0, height = 0, a = 0, b = 0, c = 0, originx = 0, originy = 0;
};
struct Font
{
	double pt = 0;  // toolonly/metainfo pt (0 when absent)
	int texW = 0, texH = 0;  // <textures width height>
	std::vector<std::pair<std::string, std::string> > textures;  // <texture name src>; name "" is the plain layer
	std::vector<Glyph> glyphs;
};
// The subset of .ggxml the game's fonts use: <textures width height> with <texture name src>, <glyphs> with <glyph .../>,
// <toolonly><metainfo pt/>. Attributes in any order, '...' or "..." quoting, the five named entities and numeric entities in
// values; comments, the XML declaration and unknown elements are skipped. false with a message in err otherwise (missing
// file, missing textures width/height, a malformed or truncated document, a bad number).
bool ParseGgxml(const std::wstring& path, Font& out, std::string& err);

// effects.cpp. The layer formulas of the game's glyph textures (coverage 0..255, float, not clipped to integers).
// alpha-over of two coverages: top + under * (1 - top / 255). Sizes must match (an empty image is returned when they do not).
Image Over(const Image& top, const Image& under);
// Over(base, base shifted right/down by off px (bilinear, zeros enter) times op).
Image Shadow(const Image& base, double off, double op);
// Over(base, clip(Gaussian(base, sigma, zero edge) * gain, 0, 255)).
Image Soft(const Image& base, double sigma, double gain);
// The coverage grown by r px: cubic upsample x8, ink where >= 127.5, distance to ink <= r * 8, box-averaged back to 1x (0 or 255
// at 1/8 px steps). Works on the bounding box of the ink plus ceil(r) + 1 px, which gives the same result as the whole image.
Image Stroke(const Image& cov, double r);
// Stroke done in square tiles of the image, each with a margin of ceil(r) + 25 px (every pixel sees all the ink within r, and the
// zoom's prefilter tail from beyond the margin is far below float precision), on up to `threads` threads (0 = hardware concurrency,
// at most 8 at once). The same pixels as Stroke in bounded memory: Stroke of a whole 4x texture would need gigabytes. The result
// does not depend on threads.
Image StrokeTiled(const Image& cov, double r, int threads);

// outline.cpp. The glyph outlines rebuilt from the bitmaps of the 24 pt font (the spike's BitmapOutline). Per source glyph: its cell
// +- 6 px, cubic upsample x12, Gaussian sigma 0.35 source px, ink where >= 128 (a binary mask in source box coordinates). A target
// cell samples that mask through the scale (source pt / target pt) * (sx, sy) and a shift (dx, dy): x from box centre to box centre,
// y from baseline to baseline. With band, the digits and capitals (0-9, A-P, R-Z) share one top and bottom: the height of the flat
// glyphs (1 2 4 5 7 E F H I L T Z, median) scaled to the target and snapped to a whole texture pixel, anything past the band
// squeezed back to within 2 % of it; their dy is ignored. Prepare() (also run by the constructor) builds every mask; afterwards
// Sample and Cell are const, allocate nothing shared and may run on any number of threads.
// The prepared source of the outlines: every 24 pt glyph's mask, which does not depend on the target font. Build it once per run
// and share it between the Outlines of all target fonts (std::shared_ptr<const SourceMasks>). Immutable after the constructor.
struct SourceMasks
{
	struct Mask
	{
		int w = 0, h = 0;
		std::vector<uint8_t> ink;
		Glyph src;
		bool hasInk = false;
		double top = 0, bottom = 0;
	};
	SourceMasks(const Font& src24, const Image& base24);
	Font src;
	std::map<int, Mask> masks;
	double flatHeight = 0;  // the flat glyphs' median height in source px (0 when none of them has ink)
};

class Outline
{
public:
	// Builds its own SourceMasks (about a second for the synthetic font).
	Outline(const Font& src24, const Image& base24, const Font& target, bool band);
	// Shares a prepared source.
	Outline(std::shared_ptr<const SourceMasks> source, const Font& target, bool band);
	const SourceMasks& Source() const { return *sm_; }
	// Ink 0..255 at the points xs[0..nx) (columns) x ys[0..ny) (rows), given in target 1x box coordinates of glyph g (the cell
	// of the target font; the origin is its top left corner), written row-major to out[ny * nx]. K = texture px per 1x px (only
	// where the band's height is snapped to whole texture pixels). A glyph the source lacks, or with no width, gives zeros.
	void Sample(const Glyph& g, const double* xs, int nx, const double* ys, int ny, double sx, double sy, double dx, double dy,
	            double K, float* out) const;
	// The Kx cell of g with a 4 px margin: Sample at K x 4 points per 1x px (the band snapped at K), box-averaged by 4. (h + 8) * K
	// rows, (w + 8) * K columns. K = 2 is the fit's and the 2x texture's, K = 4 the 4x level's.
	Image Cell(const Glyph& g, double sx, double sy, double dx, double dy, int K = 2) const;
	// Source ink top and bottom of a glyph in source box y (1x px, down), false when the glyph has no mask or no ink.
	bool Extent(int ch, double& top, double& bottom) const;
	// The flat glyphs' median height in source px (0 when band is off or none of them exists).
	double FlatHeight() const { return band_ ? sm_->flatHeight : 0.0; }

private:
	std::shared_ptr<const SourceMasks> sm_;
	double pt_;
	bool band_;
};

// fit.cpp. The registration of one target font against the game's 1x Base layer: scale (sx, sy) and a per-glyph x shift. There is
// no per-glyph y shift (Task 29): the outline maps baseline to baseline, so every glyph keeps the place on the font's one baseline
// that its 24 pt outline gives it, at the font's one scale. The 1x bitmaps put each glyph on whole pixels by hinting, which may move
// a glyph's ink up or down from its design place, and a y shift fitted to that put the 2x glyphs on different baselines.
struct FitResult
{
	double sx = 1, sy = 1;
	std::map<int, std::pair<double, double> > shift;  // by character code, every glyph with width != 0 (dx, dy in 1x px; dy is 0)
	double medianRmse = 0, p90Rmse = 0;                // per-glyph rmse of the scored glyphs (width >= 3, 33 <= ch < 127)
};
// Runs fn(i) for i in [0, n) on up to `threads` threads (0 = hardware concurrency), i split by stride. An exception from fn is carried
// to the caller (the lowest thread's, after every thread has finished) instead of ending the program.
void ParallelRun(int n, int threads, const std::function<void(int)>& fn);
// The pinned search (scale subset = every 4th scored glyph; coarse x shifts -1..1 step 0.25, y shift 0; scale grid 0.86..1.14 step
// 0.04 with every 2nd coarse shift; fine = best +-0.03 step 0.01 with all coarse shifts; per glyph best coarse x then +-0.1875 step
// 0.0625, y shift 0; error = mean squared difference of the 2x cell box-averaged to 1x vs the 1x Base cell +- 4 px). Work is split by
// index over `threads` threads (0 = hardware concurrency) and summed in index order, so the result is the same for every thread count.
FitResult FitFont(const Outline& outline, const Font& target, const Image& base1x, int threads);
// The Kx Base texture (K * texW x K * texH): every glyph's Cell at K and its fitted shift, max-merged at (K (v - 4), K (u - 4)).
Image RenderBase(const Outline& outline, const Font& target, const FitResult& fit, int K);
// RenderBase at K = 2.
Image RenderBase2x(const Outline& outline, const Font& target, const FitResult& fit);

// placement.cpp. Where each glyph's ink sits across its advance (Task 28). The game's 1x bitmaps put every glyph on whole pixels,
// so a glyph's ink may sit up to half a pixel off its design place within its advance; the fit copies that, and at 1x the soft
// fringe hides it, but the sharp 2x glyph shows it (a narrow letter can look shifted inside its word). The
// design place is the same in every size once scaled by the point size, so the mean over the six fonts averages the rounding out:
// a glyph centred in its advance by design comes out centred, any other keeps its design bearing.
// InkOffset: the ink's centroid across (coverage-weighted column mean over g's rectangle in img, K img px per 1x px) minus the
// centre of the advance (pen to pen + a + b + c, the rectangle at originx from the pen), in 1x px. false when the rectangle has no ink.
// body > 0 (Task 29): of a glyph that rises above the x-height box (originy > body) and reaches down to the baseline (height >= originy),
// only the rows from body px above the baseline down count: its body, without the dot of an 'i' or 'j', an accent, or the part of an
// ascender above the x-height. The 24 pt bitmaps the 2x glyphs are rebuilt from may put a dot off its stem by their own hinting, and
// the whole ink's centroid then puts the stem off its design place. Glyphs within the box, or wholly above the baseline (quotes, '^'),
// count all their rows. body 0 = all rows.
bool InkOffset(const Glyph& g, const Image& img, int K, double& off, int body = 0);
// The height of the font's x-height box: originy of its 'x' (the last one with width), 0 when it has none.
int XHeightRows(const Font& f);
// Per character with ink in at least one font: the mean over those fonts of InkOffset (K = 1, body = XHeightRows of the font) / pt, in
// 1x px per point. fonts[i] is measured in base1x[i]; a repeated character counts its last glyph, as the fit does.
std::map<int, double> DesignOffsets(const std::vector<const Font*>& fonts, const std::vector<const Image*>& base1x);
struct Placement
{
	int moved = 0;          // glyphs whose x shift changed by more than 1/64 px
	double largest = 0;     // the largest change, 1x px
	int clamped = 0;        // glyphs held short of their design place at the sides of their advance
};
// Changes fit.shift[ch].first of every glyph of target with a design entry so that its 2x ink (Outline::Cell at K = 2; its body as
// InkOffset counts it, body = XHeightRows(target)) sits at design[ch] * target.pt from the centre of its advance. The game draws a
// glyph past its rectangle (its stroke, shadow and glow layers reach outside it), so the bound is the advance (Task 29): a move stops
// (in 1/64 px steps) where it would add more than 1 % of the glyph's ink to what lies outside its advance (pen to pen + a + b + c,
// where it would overlap a neighbour) or outside its cell (counted as held). A glyph without an advance is bounded by its rectangle.
// Glyphs without an entry, or without ink, keep their shift. The result does not depend on threads (0 = hardware concurrency).
Placement PlaceByDesign(const Outline& outline, const Font& target, const std::map<int, double>& design, FitResult& fit, int threads = 1);

// The effect parameters of one font (the shadow offset is fixed, not fitted).
struct Effects
{
	double shadowOp, softSigma, softGain, strokeR;
};
// Fits the layer formulas to the game's 1x layers of one font (grids: shadow opacity 0.30..0.70 step 0.05; soft sigma 1.0..3.0
// step 0.25 x gain 0.75..2.5 step 0.25, then +-0.2 step 0.05 around the best; stroke r 1.0..2.5 step 0.1). Each is the grid
// value with the least rms difference over the pixels where either image is non-zero. The images must be the same size.
Effects FitEffects(const Image& base1x, const Image& stroke1x, const Image& shadow1x, const Image& soft1x);

// sha256.cpp. Lower-case hex SHA-256 of n bytes (FIPS 180-4).
std::string Sha256Hex(const uint8_t* data, size_t n);

// generate.cpp. The whole run of vp64fonts.exe.
struct GenArgs
{
	std::wstring game;  // the game's install folder (read only)
	std::wstring out;   // the folder to create; must not exist, and its parent must
	int threads = 0;    // 0 = all hardware threads
	// 2: every texture 2x + the game's 1x. 4: 4x + the same 2x + the game's 1x (for UI scales above 2). Anything else is a usage error.
	int scale = 2;
	// A file that gets the whole log text (UTF-8, as RunGenerator returns it) when the run ends, success or failure; empty = none. It is
	// not part of <out> and is never shipped (it may name files and sizes of the player's install). A log that cannot be written is
	// ignored: it never changes the exit code. A usage error is never logged to the file (it goes to stderr only).
	std::wstring logFile;
	// Test seam, never set by the CLI: the Nth (0-based) output file write fails as if the disk were full; -1 = never.
	int failAfterWrites = -1;
};
// Exit codes of RunGenerator and of vp64fonts.exe.
enum { kExitOk = 0, kExitUsage = 2, kExitMissing = 3, kExitBadInput = 4, kExitOutput = 5 };
// Reads the pack and the six .ggxml of the install, fits every font once and renders it at 2x (and 4x for scale 4), and writes the package into <out>.partial,
// then renames it to <out> (so <out> holds all of it or nothing). Returns the exit code; log gets one text line per stage and font
// (UTF-8, newline-ended), and an "error: ..." line on failure. On a non-zero return nothing the run wrote remains.
int RunGenerator(const GenArgs& a, std::string& log);
// Renames the folder (or file) from to to (MoveFileEx, no replace). A refused rename is tried again up to tries times,
// waitMs apart, with one line per retry in log ("cannot rename yet (error N: text), retry i of tries in waitMs ms"):
// an antivirus scan of a file just written holds it for a moment, and Windows refuses to rename a folder while a file
// in it is open without FILE_SHARE_DELETE. false after the last try, lastErr the last GetLastError. tries and waitMs
// default to VP64's one rename retry (common/include/vp64_rename_retry.h, the installer's too); the generator uses the
// defaults, only the unit tests of this function pass smaller numbers.
bool RenameWithRetry(const std::wstring& from, const std::wstring& to, std::string& log, unsigned long& lastErr,
                     int tries = VP64_RENAME_RETRIES, int waitMs = VP64_RENAME_WAIT_MS);
// vp64fonts.exe --game <dir> --out <dir> [--scale 2|4] [--threads N] [--log <file>]: false with a message in err on anything else (unknown or
// repeated option, missing value, a scale other than 2 or 4, a thread count that is not a whole number >= 0, extra arguments, an empty
// folder name).
bool ParseCommandLine(int argc, wchar_t** argv, GenArgs& a, std::string& err);
}  // namespace Vp64Fonts
