// vp64_uiart.h - public types and entry points of vp64uiart (the interface art upscaler of the VP64 installer).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>
#include "../../shell/composite/ui_art_format.h"

namespace c5r
{
namespace gamefs
{
class GameFiles;
}
}  // namespace c5r

namespace UiArtCodec
{
struct Api;
}

namespace Vp64UiArt
{
// An image as the generator works on it: row-major, 4 floats per pixel (R, G, B, A), each 0..255 (not clipped while it is processed).
struct Rgba
{
	int w = 0, h = 0;
	std::vector<float> px;
};

struct GenArgs
{
	std::wstring game;     // the game's install folder (read only)
	std::wstring mods;     // optional: a folder of mod files searched first
	std::wstring db;       // optional: a database file
	std::wstring out;      // the folder to create; must not exist, and its parent must
	std::wstring logFile;  // optional: gets the log text when the run ends (best effort; never changes the exit code)
	std::vector<int> sizes;  // percent, each UiArtFmt::IsSize, no repeats
	int threads = 0;         // 0 = all hardware threads
	// Test seam, never set by the CLI: the Nth (0-based) output file write fails as if the disk were full; -1 = never.
	int failAfterWrites = -1;
	// Test seam, never set by the CLI: 1 = one enumerated candidate is dropped from the accounting, so the coverage check fails.
	int dropCandidateForTest = 0;
	// Test seam, never set by the CLI: the memory budget in bytes of the textures worked at once; 0 = half the available physical
	// memory (GlobalMemoryStatusEx). A texture whose estimate alone exceeds the budget still runs, alone.
	size_t memBudgetForTest = 0;
};
// Exit codes of RunGenerator and of vp64uiart.exe.
enum { kExitOk = 0, kExitUsage = 2, kExitMissing = 3, kExitBadInput = 4, kExitOutput = 5 };

// args.cpp. vp64uiart.exe --game <dir> --out <dir> --sizes 150,200 [--mods <dir>] [--db <file>] [--threads N] [--log <file>].
// false with a message in err on anything else (unknown or repeated option, missing value, an empty name, a size not in
// UiArtFmt::kSizes or given twice, a thread count that is not a whole number >= 0, extra arguments, a missing required option).
bool ParseCommandLine(int argc, wchar_t** argv, GenArgs& a, std::string& err);

// bcdecode.cpp. Level 0 of a BC1 (DXGI 70-72), BC2 (73-75) or BC3 (76-78) surface of w x h to R,G,B,A bytes (w * h * 4, the byte
// order of 32-bit art after the EXE's swap), by the D3D rules: 5- and 6-bit endpoints expanded by replicating their top bits; BC1
// has three colours and transparent black when color0 <= color1 (as 16-bit values), BC2 and BC3 always four; the interpolated
// values are rounded to nearest; BC2 alpha is 4 bits times 17; BC3 alpha has 8 steps when alpha0 > alpha1, else 6 steps plus 0 and
// 255. blocks holds ceil(h / 4) rows of ceil(w / 4) blocks (8 bytes BC1, 16 BC2 and BC3), tightly packed; partial blocks at the
// right and bottom edges give only their pixels inside the surface. false for any other format, or w or h of 0.
bool DecodeBc(uint32_t dxgiFormat, const uint8_t* blocks, uint32_t w, uint32_t h, std::vector<uint8_t>& rgba);

// The original texture as the game uploads it: its format and the key the compositor hashes (spec 5.8 fix 2).
struct Original
{
	uint32_t format = 27;  // R8G8B8A8_TYPELESS (32-bit art, also a tagged atlas's untagged copy), or BC1/BC2/BC3_TYPELESS (70, 73, 76)
	uint64_t hash = 0;     // UiArtFmt::HashRows of the upload bytes (27), or UiArtFmt::HashBlocks of level 0's blocks
	uint32_t mips = 1;     // the levels the game uploads: the DDS header's mip count (0 counts as 1); 1 for a tagged atlas (its copy has one)
};
// texload.cpp. The texture as the game draws it, from a DDS file's bytes and, for a tile atlas, its -index.dds bytes (null when
// there is none). Untagged 32-bit A8R8G8B8 maps to R,G,B,A. A "BC00n" tagged atlas is rebuilt through its 16-bit or 8-bit index,
// except a stray tag: a 1 x 1 index naming tile 0 with an atlas larger than one tile is the whole atlas (the game draws it whole).
// A DXT1, DXT3 or DXT5 file is decoded by DecodeBc; its block data must fit the file.
// An untagged file with a header mip count above 1 has that many levels (each floor(previous / 2), at least 1), tightly packed after
// level 0; their data must fit the file and the count must not exceed UiArtFmt::ChainLevels (else "texture: mip data is shorter than
// its header says" or "texture: more mip levels than the chain has"). A tagged atlas is read as one level.
// Anything else (other compressed or DX10 formats, other bit depths, a tagged atlas without an index, a bad tile number, a tagged
// block-compressed file, block data shorter than the header says) is false, with the format or the reason in err.
// orig (optional) gets the format, the key and the mip count. lower (optional) gets levels 1 .. mips - 1 (decoded for BC art), largest
// first; empty for a one-level texture.
bool LoadUiTexture(const std::vector<uint8_t>& dds, const std::vector<uint8_t>* index, Rgba& out, std::string& err, Original* orig = NULL,
                   std::vector<Rgba>* lower = NULL);
// R,G,B,A bytes of the image, each value rounded half to even and clamped to 0..255.
std::vector<uint8_t> UploadBytes(const Rgba& img);
// A plain DDS: 128-byte header, B,G,R,A bytes, no mips, no tile tag.
std::vector<uint8_t> WriteUntaggedA8R8G8B8(const Rgba& img);

// output.cpp. The output folder written as <out>.partial and renamed at Commit. Any failure throws OutputError (exit 5).
struct OutputError : std::runtime_error
{
	explicit OutputError(const std::string& m) : std::runtime_error(m) {}
};
class OutputWriter
{
public:
	// Creates <out>.partial (its parent must exist; neither <out> nor <out>.partial may). failAfterWrites: see GenArgs.
	OutputWriter(const std::wstring& out, int failAfterWrites);
	~OutputWriter();  // removes the partial folder unless Commit succeeded
	OutputWriter(const OutputWriter&) = delete;
	OutputWriter& operator=(const OutputWriter&) = delete;
	// rel: a relative path with '/' or '\' separators (no "..", no drive); parent folders are made. listed: recorded in files.txt.
	void File(const std::string& rel, const std::vector<uint8_t>& bytes, bool listed = true);
	// Writes files.txt (rel<TAB>sha256 per listed file, sorted by rel, '/' separators) and renames <out>.partial to <out>.
	void Commit();
	size_t ListedCount() const;
	// The folder being written (<out>.partial), for tools that mount it while the run is still going.
	std::wstring PartialDir() const;
	// Deletes a file written by File (and its files.txt record), then its folders while they are empty. A name never written: no-op.
	void Remove(const std::string& rel);

private:
	struct Impl;
	Impl* p_;
};

// atlasdb.cpp. The icon atlas and icon font tables (spec 5.2): from the database the game builds after loading mods, else from XML.
struct Cell
{
	int x, y, w, h;
};
struct AtlasInfo
{
	std::string file;  // as the table names it (Filename)
	int iconSize = 0, perRow = 0, perCol = 0;
	std::string atlas;  // the Atlas name: rows of one atlas at other IconSize values are its other sizes
};
struct AtlasTables
{
	std::vector<AtlasInfo> atlases;       // table order
	std::vector<std::string> fontFiles;   // IconFontTextureFile, table order (a base name: <file>.dds, <file>.ggxml)
	// Files to consider with no grid: an atlas row's Filename when its row was not taken (no Atlas name, or its (Atlas, IconSize)
	// already known), and every .dds named by a mod .sql row of an interface image table (ReadAtlasSqlText). May repeat.
	std::vector<std::string> files;
	std::string source;                   // "db" or "xml"
};
// SELECT Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn FROM IconTextureAtlases and SELECT IconFontTextureFile FROM
// IconFontTextures, read only. false with a message in err when the file cannot be opened or either query fails.
bool ReadAtlasDb(const std::wstring& db, AtlasTables& out, std::string& err);
// Every <IconTextureAtlases><Row> and <IconFontTextures><Row> of every .xml file of fs (every candidate, with keepShadowed), in
// name order. Comments are skipped; a row without a Filename (or IconFontTextureFile) is skipped; an atlas row without an Atlas
// name or a whole-number IconSize gives its Filename to files only. source = "xml". Also every .dds named inside an element of an
// interface image table (the tables ReadAtlasSqlText takes .dds literals from) of a GameData file goes to files (Task 20: Enumerate
// reads no GameData XML for names).
void ReadAtlasXml(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, AtlasTables& out);
// Every row of every mod's .sql (spec 5.8 fix 4), read as text, merged into out (MergeAtlasTables): each .sql file under each mod
// root (any depth, path order), each INSERT [OR ...] INTO / REPLACE INTO IconTextureAtlases or IconFontTextures, with a column list
// or positional (the game's column order: Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn; IconFontTexture,
// IconFontTextureFile), each row of its VALUES, or of its SELECT [UNION [ALL] SELECT]... lists (a FROM / WHERE clause is skipped;
// the literal values still make the row). Comments (--, /* */) are skipped; strings are '...' ('' a quote), names may be quoted
// ("", [], ``); a number may be quoted; a value that is not one literal is left out. Skipped: UPDATE of these tables, other
// tables, a row whose value count is not the column count, an atlas row without a Filename; an atlas row without an Atlas name or
// a whole-number IconSize gives its Filename to files only (IconsPerRow / IconsPerColumn that are not whole numbers: 0).
// Also every .dds string literal of an INSERT or UPDATE of an interface image table goes to files: Buildings, GreatWorks,
// GreatWorkSlots, Civilizations, Eras, Victories, MinorCivTraits, MinorCivTraits_Status, LeagueSpecialSessions, LeagueProjects,
// Events, CityEvents (never ArtDefine_*, Yields or Terrains).
void ReadAtlasSqlText(const std::vector<std::wstring>& modRoots, AtlasTables& out);
// Appends the rows of more that into does not have: atlas rows by (Atlas, IconSize), icon font files by name (case and extension
// ignored). A row of more not taken (its key known, or no Atlas name) gives its Filename to into.files; more.files are appended.
// into's source is kept.
void MergeAtlasTables(AtlasTables& into, const AtlasTables& more);

// candidates.cpp. What gets generated (spec 5.2): coverage by enumeration.
// Every subfolder of mods (sorted; none when mods is empty).
std::vector<std::wstring> ModRoots(const std::wstring& mods);
// Every candidate of every name of fs that ends in ext (lower case, e.g. ".xml"), in name order: its path relative to the install
// or to its mod root ('/' separators; used for the FrontEnd rule) and its bytes. A candidate that cannot be read is skipped.
void ForEachGameFile(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, const char* ext,
                     const std::function<void(const std::string& rel, const std::vector<uint8_t>& bytes)>& fn);
// Every [A-Za-z0-9_ .-]+.dds token of text (case-insensitive), lower case, leading spaces trimmed; a token with a space also gives its
// part after the last space. Appended to out.
void DdsNamesIn(const std::string& text, std::vector<std::string>& out);
// The discovery file system: keepShadowed, the Expansion2 UI skin, every mod root as an extra loose root. false with err on failure.
// packageDirs: package folders mounted as if they were in Assets/DLC (GameFiles::Options::extraPackageDirs).
bool OpenDiscovery(c5r::gamefs::GameFiles& fs, const std::wstring& game, const std::vector<std::wstring>& modRoots, std::string& err,
                   const std::vector<std::wstring>& packageDirs = std::vector<std::wstring>());
// What a texture file's DDS header says (for the report): format "" when the header was not read.
struct TexInfo
{
	std::string format;  // "A8R8G8B8", a FourCC ("DXT1"), "DXGI <n>", another mask format's name ("R5G6B5", "A8", "L8")
	int w = 0, h = 0, mips = 0;
};
struct Candidate
{
	std::string name;    // lower case, e.g. "foo.dds"
	size_t candIndex;    // GameFiles::candidates(name)[candIndex]
	std::string origin;  // that candidate's origin
	bool tagged;         // a BC00n tile atlas: its <name>-index.dds is needed to load it
	std::vector<Cell> cells;  // atlas grid cells or icon font glyph rectangles, in table order; empty: the whole image is one cell
	std::string larger;  // the same atlas at the largest IconSize above this one ("" when none)
	int largerSize;      // that IconSize (0 when none)
	TexInfo info;        // its file's header
};
// Reason strings: "map art", "loading screen", "front end only", "font", "8-bit", "1x1", "format <name>" (also every
// block-compressed format but DXT1, DXT3 and DXT5: "format BC4", "format BC7", "format BC1 (DX10)", ...), "format tagged BC"
// (a tile-tagged DXT file). A DXT1/DXT3/DXT5 file with mip levels is made, as 32-bit art with mips is.
struct Exclusion
{
	std::string name, origin, reason;
	TexInfo info;  // its file's header when it was read (a format reason), else empty
};
struct Enumeration
{
	std::vector<Candidate> todo;
	std::vector<Exclusion> excluded;
	size_t seen;  // every (name, candIndex) considered
};
// Names (spec 5.8 fix 4: interface images only): every .dds entry of UITextures.fpk, Expansion1UITextures.fpk and
// Expansion2UITextures.fpk; every .dds token in the interface files of fs (the install and every mod): an XML whose root element is
// <Context> or <StyleSheet>, a Lua in a UI folder or referenced by an interface file (same base name as an interface XML, its
// FileName="...", an include("...") of an interface Lua); never a data XML (GameData, LeaderScene, overlays, art defines, a pack's
// terrain XML: Task 20, candidates.cpp "interface files"); every atlas Filename and
// icon font file and every file of t (no grid; never "front end only"). A mod's file that none of these names is not seen. Lower
// case, -index.dds names dropped, in name order; every candidate of every name is considered. Rules in order: "map art" (sv_* and yieldatlas*, the map is never drawn scaled), "loading
// screen" (loading_*, dom_*), "front end only", "font", then the format rules.
Enumeration Enumerate(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, const AtlasTables& t);

// package.cpp. The package of untagged 1x copies (spec 5.4), VP64_HiDPI_Art/ in the output. Tagged atlases are uploaded by the game as tiles, so
// their logical image is never one texture; the copy is that image, untagged, in a DLC-like package that outranks the base packs.
// Writes VP64_HiDPI_Art/Art/<name> for each candidate of tagged that is the winner of its name in fs (the resolution file system: no
// mod roots, keepShadowed) and that winner is in a pack, then VP64_HiDPI_Art/VP64_HiDPI_Art_0.Civ5Pkg when at least one copy was made
// (none made: nothing is written). Every other candidate of tagged goes to notCopied with "not in the package" (a loose winner, a shadowed
// or mod variant, a name that cannot be a file name), or "not loadable (<why>)" when it is the winner and does not load.
void WritePackage(OutputWriter& w, const c5r::gamefs::GameFiles& fs, const std::vector<Candidate>& tagged, std::vector<Exclusion>& notCopied);
// After WritePackage: remounts the install with the mods (before: the same without the package) and the package under w's partial folder.
// A copy of copied whose name was won by a loose file before is removed again with "loose file wins"; one that the remounted file system
// does not resolve to the copy is removed with "package would not win". Both go to notCopied (the candidate that was the copy). The
// package folder is removed when no copy is left.
void CheckPackage(OutputWriter& w, const c5r::gamefs::GameFiles& before, const std::wstring& game, const std::vector<std::wstring>& modRoots,
                  const std::vector<Candidate>& copied, std::vector<Exclusion>& notCopied);

// upscale.cpp. The constrained upscale at a whole factor K (spec 5.3 step 2). Premultiplied images are in 0..255 units
// (colour = straight colour * alpha / 255). K is 2 or 3; any other K throws std::invalid_argument, as does a size mismatch.
// Colour *= alpha / 255.
void Premultiply(Rgba& img);
// Premultiplied to straight. Where alpha > 0.5, colour = colour * 255 / alpha, clamped to 0..255. Where alpha <= 0.5, the colour
// is copied from the nearest pixel with alpha > 0.5 within the same cell (Euclidean; ties: the earlier pixel in scan order); it
// never crosses into another cell, and a cell without such a pixel is left as it is. Alpha is unchanged. cells are in img's own
// coordinates, clipped to it; overlaps: the later cell wins; empty: the whole image is one cell. Pixels outside every cell are
// only divided (alpha > 0.5) or left.
void Unpremultiply(Rgba& img, const std::vector<Cell>& cells);
// Centre-aligned 2x by directional cubic convolution (two lattice passes give a 1/4-px lattice), edge-padded by 4. Needs w, h >= 1.
Rgba Dcci2x(const Rgba& pm);
// The initial K x estimate: K = 2 is Dcci2x; K = 3 samples the same 1/4-px lattice bilinearly at the output pixel centres.
// Large images are processed in overlapping tiles; the result equals the untiled one.
Rgba UpscaleK(const Rgba& pm, int K);
// Mean of K x K blocks: (w*K, h*K) -> (w, h).
Rgba BoxDown(const Rgba& img, int K);
// Centre-aligned linear interpolation by K with edge clamp: output j samples source (j + 0.5) / K - 0.5.
Rgba LinUp(const Rgba& img, int K);
// Clamps estimate (pmSrc's size times K) to each pixel's source neighbourhood range (per channel min and max of the source pixels
// floor(t) and floor(t) + 1 on each axis, t = (j + 0.5) / K - 0.5, edge clamped), then rounds times
// X = clamp(X + LinUp(pmSrc - BoxDown(X, K), K), lo, hi). exactFinish: then each K x K block still off its source pixel by more
// than 1e-4 gets the exact projection x_j = clamp(x_j + lambda, lo_j, hi_j) with lambda making the block's mean the source value
// (the rounds alone can stall at K = 3 where hard edges meet), so every block's mean is within 1e-4 of its source pixel.
// Colour never exceeds alpha: each colour channel's upper bound at a pixel is min(hi, that pixel's alpha) (alpha is clamped first,
// in the first clamp and every round; the finish solves alpha first, then colour against it, saturating if a block cannot be met).
// The estimate is taken by value and worked on in place: pass a temporary (or std::move) to avoid a copy.
Rgba Constrain(Rgba estimate, const Rgba& pmSrc, int K, int rounds = 80, bool exactFinish = true);
// Premultiplies straight, runs Constrain(UpscaleK(cell)) on each cell separately (each edge-clamped on its own; empty cells: the
// whole image) and writes it back at K x; pixels outside every cell are nearest-replicated; overlaps: the later cell wins.
// The result is premultiplied, (w*K, h*K).
Rgba UpscaleCells(const Rgba& straight, const std::vector<Cell>& cells, int K);
// The peak working memory in bytes of UpscaleCells for one cell of cellW x cellH at K, not counting its output image (w*K x h*K x
// 16 bytes) or its input; for sizing the number of threads. Cells run one after another, so a call's peak is the output plus the
// largest cell's figure.
size_t UpscalePeakBytes(int cellW, int cellH, int K);

// resize.cpp. Per-cell resampling (spec 5.3 steps 1 and 3): a target texel takes only the cell that holds its centre (cells in table
// order, the later one wins; none: the whole image), so nothing is blended across cells.
// A cell edge at x (of an image n wide) at pct: ceil(x * outN / n - 0.5) with outN = UiArtFmt::OutSize(n, pct), the first texel whose
// centre (o + 0.5) * n / outN is at or past x (the same centre mapping as the resamplers), so adjacent cells stay adjacent and a
// texel belongs to the cell that holds its centre; 0 stays 0 and n maps to outN.
int OutEdge(int x, int n, int pct);
// The same edge mapping to any output length: ceil(x * outN / n - 0.5), 0 for x <= 0, outN for x >= n.
int EdgeTo(int x, int n, int outN);
// cells (clipped to w x h) at pct, edge by edge with OutEdge; a cell clipped away becomes 0 x 0. Same length and order as cells.
std::vector<Cell> OutCells(const std::vector<Cell>& cells, int pct, int w, int h);
// cells (clipped to w x h) mapped to an image of outW x outH, edge by edge with EdgeTo (OutCells is this with OutSize of each side).
std::vector<Cell> CellsTo(const std::vector<Cell>& cells, int w, int h, int outW, int outH);
// pm is K x an image of (pm.w / K, pm.h / K) whose cells are srcCells (1x coordinates). Target texel j covers source
// [j * Kw / outW, (j + 1) * Kw / outW) in K x coordinates (Kw = pm.w), clamped to the K-scaled bounds of the cell that holds the
// texel's centre, weighted by exact overlap (both axes). Throws std::invalid_argument when pm is not a whole K x.
Rgba AreaDownCells(const Rgba& pm, const std::vector<Cell>& srcCells, int K, int outW, int outH);
// The game's larger art (premultiplied) shrunk per cell: out cell k from large cell k (same count, else std::invalid_argument).
// Keys a = -0.5, support widened by the ratio, taps clamped to the cell's edges, weights normalised; each channel clamped to
// 0..255 and the colour to <= alpha. Pixels outside every out cell come from the whole image.
Rgba BicubicDownCells(const Rgba& pmLarge, const std::vector<Cell>& largeCells, const std::vector<Cell>& outCells, int outW, int outH);

// produce.cpp. One texture at one size (spec 5.3).
struct Made
{
	std::vector<uint8_t> bytes;  // R,G,B,A, outW x outH (UploadBytes of the made image); from MakeChain every level, largest first
	int outW = 0, outH = 0;
	std::string how;  // "game larger", "upscale", "check failed" or "no gain"; from MakeChain level 0's method ("game" too)
	std::vector<std::string> levelHow;  // MakeChain: each level's method, "game", "game larger", "upscale" or "area"
};
// src: the straight 1x image; cells: its cells (empty: one cell); larger, largerCells: the game's larger copy of the atlas (straight)
// and its cells, or null. The target is UiArtFmt::OutSize of each side.
// - The larger copy when larger->w * 100 >= pct * src.w (and the same for h): used as it is when exactly that size, else
//   BicubicDownCells to the target. It is authored art, so it is not checked against src.
// - Otherwise UpscaleCells at K = ceil(pct / 100) (kxCache: that result, shared between sizes with the same K; null: made here; any
//   other size: std::invalid_argument), then AreaDownCells to the target when pct is not whole. The check, of the synthesis: the
//   K x image's bytes (unpremultiplied per K x cell, as a whole k ships them), premultiplied again (pmK) and shrunk back by
//   AreaDownCells at K, against src premultiplied must be within checkTol in every channel, else false with how "check failed". A
//   fractional output is AreaDownCells of that same pmK and is not checked again (shrinking it back cannot return an edge inside a
//   texel).
// - The made image is unpremultiplied with the output cells (OutCells) before UploadBytes.
// - largerRemainder: the larger copy's layout has a remainder under one cell (spec 5.3 step 6): output pixels outside every output cell
//   are then the nearest source pixel (as the upscale replicates them), not the bicubic of the whole larger image.
// - No gain: false with how "no gain" when the bytes are within 2 of NearestBytes in every premultiplied channel and alpha.
// The caller excludes a false at that size with the reason "<how> at <pct>".
bool MakeSize(const Rgba& src, const std::vector<Cell>& cells, const Rgba* larger, const std::vector<Cell>* largerCells, int pct,
              const Rgba* kxCache, Made& out, double checkTol = 1.0, bool largerRemainder = false);
// The game's own images of one texture (straight): the original's levels and the game's larger copy with its levels.
struct Art
{
	Rgba src;                  // the original's level 0
	std::vector<Cell> cells;   // its cells (empty: one cell)
	std::vector<Rgba> lower;   // the original's levels 1 .. mips - 1 (LoadUiTexture's lower); empty: a one-level original
	bool haveLarger = false;   // the game's larger copy, laid out as src at a larger cell size
	Rgba larger;
	std::vector<Cell> largerCells;  // its cells, in its own coordinates (same count as cells)
	std::vector<Rgba> largerLower;  // its levels 1 ..
	bool largerRemainder = false;   // MakeSize's
};
// The K x images (UpscaleCells(src, cells, K)) by K, made when first needed and kept for later calls on the same Art.
struct KxImages
{
	Rgba byK[4];
};
// Art a at pct (spec 5.8 fix 3). A one-level original: MakeSize (its larger copy used when a.haveLarger), one level. A mipped original:
// the full chain of (outW, outH) to 1x1 (each level floor(previous / 2), at least 1); level (w', h') is
//   1. an image of the game of exactly that size, unchanged: one of the original's levels ("game"), else the larger copy or one of its
//      levels ("game larger");
//   2. else, when w' >= src.w and h' >= src.h: made as any size is (MakeSize's rules at that size: the larger copy when it is at least
//      that size, else the upscale at the smallest K of 2 and 3 that covers it, area-downscaled, with the check);
//   3. else, the area downscale per cell (AreaDownCells at K = 1, cells mapped by CellsTo) of the smallest game image (by pixel count,
//      originals first) at least that size on both sides ("area"); none (a side larger than the original's): as 2.
// A larger copy laid out with a remainder (largerRemainder) is never taken as a whole in 1 or 3: each output cell (CellsTo of cells) comes
// from its own cell of that image (copied when of the same size, else area-downscaled), and pixels outside every cell are the nearest
// pixel of src (spec 5.3 step 6).
// The no-gain test applies to level 0 only; a failed check at any level fails the size (how "check failed"). kx may be null.
bool MakeChain(const Art& a, int pct, KxImages* kx, Made& out, double checkTol = 1.0);
// Nearest replication of w x h R,G,B,A bytes to outW x outH: target j takes source floor((j + 0.5) * w / outW).
std::vector<uint8_t> NearestBytes(const std::vector<uint8_t>& bytes, int w, int h, int outW, int outH);

// store.cpp. The stores (ui-art/<pct>/index.bin and one .uia per image), streamed: each image is written when added.
class StoreWriter
{
public:
	// sizes: the stores to write (each UiArtFmt::IsSize). codec: 1 (the default) writes each file as codec 1 (ui_art_codec.h:
	// the filter, then XPRESS_HUFF) when that is smaller and decodes back to the same bytes, else codec 0; 0 writes every file
	// raw. api: the Cabinet functions to use (a test's own); null loads Cabinet.dll from System32 once per process. Without a
	// compressor every file is codec 0, with one note.
	StoreWriter(OutputWriter& w, const std::vector<int>& sizes, int codec = 1, const UiArtCodec::Api* api = NULL);
	// Writes ui-art/<pct>/<FileName(hash, w, h)> (FileHeader, then the body) at once and keeps only the record. Thread safe.
	// A codec-1 body is decoded in memory and compared with bytes before it is written: a mismatch is a check failure (counted,
	// one note) and the file is written as codec 0.
	// std::invalid_argument for a size not given, a format that is not UiArtFmt::IsArtFormat, a mip count of 0 or above the chain,
	// bytes not the level sum (outW * outH * 4 for one level; the full chain of outW x outH when mips > 1), or outW / outH not
	// OutSize of w / h.
	void Add(int pct, const UiArtFmt::IndexRecord& r, const std::vector<uint8_t>& bytes);
	// Writes each size's index.bin, records sorted by (hash, w, h, format); std::logic_error on a repeated key.
	void Finish();
	size_t Count(int pct) const;
	// per size: files of each codec, and the bytes stored after the headers against the raw levels they hold
	struct Stats
	{
		size_t codec0 = 0, codec1 = 0;
		uint64_t stored = 0, raw = 0;
	};
	Stats StatsOf(int pct) const;
	size_t CheckFailures() const;
	std::vector<std::string> Notes() const;  // one line per check failure, and one when no compressor could be had

private:
	OutputWriter& w_;
	std::vector<int> sizes_;
	std::vector<std::vector<UiArtFmt::IndexRecord> > recs_;  // parallel to sizes_
	std::vector<Stats> stats_;                              // parallel to sizes_
	const UiArtCodec::Api* api_;                            // null: codec 0 only
	size_t checkFailures_;
	std::vector<std::string> notes_;
	mutable std::mutex m_;
};
// The stored image format: DXGI_FORMAT_R8G8B8A8_TYPELESS.
const uint32_t kStoreFormat = 27;

// produce.cpp. Candidate cand of name as the game draws it (reads go through lock: the file system is not thread safe). A tile-tagged
// file takes the -index.dds beside it (same pack or folder), else the active index.
// orig, lower (optional): as LoadUiTexture's.
bool LoadCandidate(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const std::string& name, size_t cand, Rgba& img, std::string& err,
                   Original* orig = NULL, std::vector<Rgba>* lower = NULL);
// What one texture's making came to at each size (parallel to the sizes given).
struct TextureResult
{
	std::vector<std::string> how;  // the Made how when made, else the exclusion reason ("<how> at <pct>", "too large for D3D11")
	std::vector<char> made;
	std::vector<std::vector<std::string> > levels;  // when made: each level's method (Made::levelHow); else empty
	uint32_t mips = 1;                              // the original's mip count (the records')
	std::vector<std::string> notes;  // log lines
};
// Whether the game's larger copy is the same art as the original (Task 28): each of its cells shrunk to the original's (BicubicDownCells,
// premultiplied); the result is the worst cell's share of pixels whose alpha differs from src's by more than kAlphaFlip (clear in one,
// solid in the other), 0..1. The table names a larger copy by atlas, which says nothing of its content: the larger copy of some icon
// atlases is drawn on a background that the smaller sizes do not have, and a 2x made from it drew those icons (the settler's "found a
// city here" marker on the map among them) as large badges. Resampling and authored detail
// change only edges. worstCell (optional) gets the worst cell's index. cells and largerCells: same count, at least one (else
// std::invalid_argument).
const double kAlphaFlip = 128.0;
double LargerMismatch(const Rgba& src, const std::vector<Cell>& cells, const Rgba& larger, const std::vector<Cell>& largerCells,
                      size_t* worstCell = NULL);
// The most LargerMismatch that still counts as the same art (Task 28). The threshold sits in the wide gap between what the pairs of
// the same art and the pairs of different art reach on a real install.
const double kLargerMismatchMax = 0.10;
// Candidate c (w x h, hash and format: its Original) at every size by MakeChain, each made image added to store at once with that key
// and the original's mip count. The game's larger copy is the candidate of c.larger beside c (same pack or folder; decoded too when
// block-compressed), used when it has c's layout at largerSize: exactly (larger = src * largerSize / s), or the table's grid with a
// remainder under one cell on each side of both images (the remainder is outside every cell), and it is the same art (LargerMismatch at
// most kLargerMismatchMax; else a note names the cell); else the upscale. Sizes run grouped by
// K, sharing the K x images. std::runtime_error when c no longer loads at w x h; StoreWriter's errors pass through.
void MakeTexture(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const Candidate& c, int w, int h, uint64_t hash,
                 const std::vector<int>& sizes, StoreWriter& store, TextureResult& out, uint32_t format = kStoreFormat);

// generate.cpp. The whole run of vp64uiart.exe. Returns the exit code; log gets one line per stage (UTF-8, newline-ended) and an
// "error: ..." line on failure. On a non-zero return nothing the run wrote remains.
// With a.logFile, the per-texture report (spec 5.8) is <logFile without its extension>.tsv (<logFile>.tsv when that is the log's own
// name), written as <report>.partial and renamed, on a return of 0 only (any earlier report of that name is removed otherwise). It is
// not in the output folder or files.txt. UTF-8, LF lines: a header line starting with '#', then one line per seen candidate, sorted by
// (name, origin): origin, name, format, w, h, mips (the file's header; "-" when not read), tagged (1, 0, "-" when not read), verdict
// ("made" or "excluded"), reason (empty when made), the upload hash (16 hex digits; "-" when not hashed), then per size the how of
// its image ("upscale", "game larger"), "not made: <why>", or "-" when it was excluded before making. A mipped texture made at a size
// gives instead each level's method, run-length from level 0 with every count ("upscale x1, area x5, game x1"); each size column's
// heading says so ("150: method; mipped: per level from level 0, run-length \"method xN\""). Tabs and line breaks inside a field
// become spaces.
int RunGenerator(const GenArgs& a, std::string& log);
}  // namespace Vp64UiArt
