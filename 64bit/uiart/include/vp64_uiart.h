// vp64_uiart.h - public types and entry points of vp64uiart (the interface art upscaler of the VP64 installer).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace c5r
{
namespace gamefs
{
class GameFiles;
}
}  // namespace c5r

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
};
// Exit codes of RunGenerator and of vp64uiart.exe.
enum { kExitOk = 0, kExitUsage = 2, kExitMissing = 3, kExitBadInput = 4, kExitOutput = 5 };

// args.cpp. vp64uiart.exe --game <dir> --out <dir> --sizes 150,200 [--mods <dir>] [--db <file>] [--threads N] [--log <file>].
// false with a message in err on anything else (unknown or repeated option, missing value, an empty name, a size not in
// UiArtFmt::kSizes or given twice, a thread count that is not a whole number >= 0, extra arguments, a missing required option).
bool ParseCommandLine(int argc, wchar_t** argv, GenArgs& a, std::string& err);

// texload.cpp. The texture as the game draws it, from a DDS file's bytes and, for a tile atlas, its -index.dds bytes (null when
// there is none). Untagged 32-bit A8R8G8B8 maps to R,G,B,A. A "BC00n" tagged atlas is rebuilt through its 16-bit or 8-bit index.
// Anything else (compressed, other bit depths, a tagged atlas without an index, a bad tile number) is false, with the format
// or the reason in err.
bool LoadUiTexture(const std::vector<uint8_t>& dds, const std::vector<uint8_t>* index, Rgba& out, std::string& err);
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
	std::string source;                   // "db" or "xml"
};
// SELECT Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn FROM IconTextureAtlases and SELECT IconFontTextureFile FROM
// IconFontTextures, read only. false with a message in err when the file cannot be opened or either query fails.
bool ReadAtlasDb(const std::wstring& db, AtlasTables& out, std::string& err);
// Every <IconTextureAtlases><Row> and <IconFontTextures><Row> of every .xml file of fs (every candidate, with keepShadowed), in
// name order. Comments are skipped; a row without a Filename (or IconFontTextureFile) is skipped. source = "xml".
void ReadAtlasXml(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, AtlasTables& out);

// candidates.cpp. What gets generated (spec 5.2): coverage by enumeration.
// Every subfolder of mods (sorted; none when mods is empty).
std::vector<std::wstring> ModRoots(const std::wstring& mods);
// Every candidate of every name of fs that ends in ext (lower case, e.g. ".xml"), in name order: its path relative to the install
// or to its mod root ('/' separators; used for the FrontEnd rule) and its bytes. A candidate that cannot be read is skipped.
void ForEachGameFile(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, const char* ext,
                     const std::function<void(const std::string& rel, const std::vector<uint8_t>& bytes)>& fn);
// The discovery file system: keepShadowed, the Expansion2 UI skin, every mod root as an extra loose root. false with err on failure.
bool OpenDiscovery(c5r::gamefs::GameFiles& fs, const std::wstring& game, const std::vector<std::wstring>& modRoots, std::string& err);
struct Candidate
{
	std::string name;    // lower case, e.g. "foo.dds"
	size_t candIndex;    // GameFiles::candidates(name)[candIndex]
	std::string origin;  // that candidate's origin
	bool tagged;         // a BC00n tile atlas: its <name>-index.dds is needed to load it
	std::vector<Cell> cells;  // atlas grid cells or icon font glyph rectangles, in table order; empty: the whole image is one cell
	std::string larger;  // the same atlas at the largest IconSize above this one ("" when none)
	int largerSize;      // that IconSize (0 when none)
};
// Reason strings: "front end only", "loading screen", "font", "block-compressed", "8-bit", "1x1", "format <name>".
struct Exclusion
{
	std::string name, origin, reason;
};
struct Enumeration
{
	std::vector<Candidate> todo;
	std::vector<Exclusion> excluded;
	size_t seen;  // every (name, candIndex) considered
};
// Names: every .dds entry of UITextures.fpk, Expansion1UITextures.fpk and Expansion2UITextures.fpk; every .dds token in the .xml and
// .lua files of fs; every atlas Filename and icon font file of t; every .dds file under the mod roots. Lower case, -index.dds names
// dropped, in name order; every candidate of every name is considered.
Enumeration Enumerate(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, const AtlasTables& t);

// generate.cpp. The whole run of vp64uiart.exe. Returns the exit code; log gets one line per stage (UTF-8, newline-ended) and an
// "error: ..." line on failure. On a non-zero return nothing the run wrote remains.
int RunGenerator(const GenArgs& a, std::string& log);
}  // namespace Vp64UiArt
