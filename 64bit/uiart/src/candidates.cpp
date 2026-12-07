// candidates.cpp - what gets generated (spec 5.2): every interface texture the install and the mods declare, each candidate of each
// name either to make or excluded with a reason.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "vp64_fonts.h"
#include "c5r/gamefs/gamefiles.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <set>

namespace Vp64UiArt
{
namespace
{
using c5r::gamefs::GameFiles;

std::string Lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	return s;
}
bool EndsWith(const std::string& s, const char* tail)
{
	const size_t n = strlen(tail);
	return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
bool StartsWith(const std::string& s, const char* head)
{
	return s.compare(0, strlen(head), head) == 0;
}
std::string Slashes(std::string s)
{
	std::replace(s.begin(), s.end(), '\\', '/');
	return s;
}
// The bare file name of a path or a pack entry.
std::string Bare(const std::string& s)
{
	const size_t p = s.find_last_of("/\\");
	return p == std::string::npos ? s : s.substr(p + 1);
}
// A table's file name as a .dds name: lower case, ".dds" added when it has no extension of that name.
std::string DdsName(const std::string& file)
{
	std::string n = Lower(Bare(file));
	if (!EndsWith(n, ".dds")) n += ".dds";
	return n;
}
// "SynthIcons" or "SynthIcons.dds" -> "synthicons"
std::string BaseName(const std::string& file)
{
	std::string n = Lower(Bare(file));
	const size_t dot = n.find_last_of('.');
	if (dot != std::string::npos && dot > 0) n.resize(dot);
	return n;
}

// The pack file name of a pack candidate's origin ("Resource/DX9/UITextures.fpk:x.dds" -> "uitextures.fpk"), "" when loose.
std::string PackOf(const std::string& origin)
{
	const std::string lo = Lower(origin);
	const size_t p = lo.rfind(".fpk:");
	if (p == std::string::npos) return std::string();
	return Bare(lo.substr(0, p + 4));
}

bool HasSegment(const std::string& rel, const char* seg)
{
	const std::string lo = Lower(Slashes(rel));
	size_t a = 0;
	for (;;)
	{
		const size_t b = lo.find('/', a);
		if (lo.compare(a, b == std::string::npos ? std::string::npos : b - a, seg) == 0) return true;
		if (b == std::string::npos) return false;
		a = b + 1;
	}
}

bool NameChar(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == ' ' || c == '.' || c == '-';
}
// Every [A-Za-z0-9_ .\-]+\.dds token of text (case-insensitive), lower case, leading spaces trimmed; a token with a space also gives
// its part after the last space (a name after prose in a comment).
void DdsTokens(const std::string& text, std::vector<std::string>& out)
{
	size_t i = 0;
	while (i < text.size())
	{
		if (!NameChar(text[i]))
		{
			++i;
			continue;
		}
		size_t j = i;
		while (j < text.size() && NameChar(text[j])) ++j;
		const std::string run = Lower(text.substr(i, j - i));
		const size_t at = run.rfind(".dds");
		if (at != std::string::npos && at > 0)
		{
			std::string tok = run.substr(0, at + 4);
			const size_t lead = tok.find_first_not_of(' ');
			tok = tok.substr(lead);
			if (tok.size() > 4) out.push_back(tok);
			const size_t sp = tok.find_last_of(' ');
			if (sp != std::string::npos && tok.size() - sp - 1 > 4) out.push_back(tok.substr(sp + 1));
		}
		i = j;
	}
}

// ---- interface files (spec 5.8 fix 4; Task 20) ----
// Rule 2 takes .dds names only from interface files. Taking them from every .xml and .lua (Task 14) let map art in, as the live run
// on the real install showed (Task 19): Assets/Overlays/Highlights.xml (root <Highlights>) names a hex overlay, VP's
// farm_types.xml (root <FarmTypes>) crop decals, a terrain XML inside a pack the river and flood-plain decals. A survey of the
// install, EUI, VPUI and the VP mods found these XML roots among the .xml files naming a .dds: Context, GameData, LeaderScene,
// StyleSheet (Assets/UI/Styles*.xml: the control styles), Highlights, UnitArtInfos, FarmTypes; and every Lua naming a .dds sits
// in a UI folder or beside a Context of its own name. So:
// - an XML file is interface when its root element is <Context> (a UI context: the game's, EUI's, a mod's) or <StyleSheet>. Its
//   folder does not count: VPUI keeps Highlights.xml (map art) beside its contexts. Every other root is data and names nothing:
//   GameData (its image tables are read as table rows instead, ReadAtlasXml), LeaderScene (the leader fallback images: the
//   leader-scene renderer draws them), art defines, Highlights / overlays, terrain and feature definitions, a pack's XML.
// - a Lua file is interface when a folder of its path (below the install or the mod folder) is a UI folder (UiFolder), or an
//   interface file references it: its base name is that of an interface XML (the game loads Foo.lua with the Context Foo.xml), a
//   FileName="..." of one (a LuaContext), or an include("...") of an interface Lua (followed until nothing new is found).

// The lower-case name of the root element of an XML text; "" when there is none. Skips a BOM, <?...?>, <!-- --> and <!...>.
std::string XmlRoot(const std::string& t)
{
	size_t i = t.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
	for (;;)
	{
		i = t.find('<', i);
		if (i == std::string::npos || i + 1 >= t.size()) return std::string();
		if (t.compare(i, 4, "<!--") == 0)
		{
			const size_t e = t.find("-->", i + 4);
			if (e == std::string::npos) return std::string();
			i = e + 3;
			continue;
		}
		if (t[i + 1] == '?' || t[i + 1] == '!')
		{
			i += 2;
			continue;
		}
		size_t j = i + 1;
		while (j < t.size() && t[j] != ' ' && (NameChar(t[j]) || t[j] == ':')) ++j;
		return Lower(t.substr(i + 1, j - i - 1));
	}
}
bool InterfaceXmlRoot(const std::string& root)
{
	return root == "context" || root == "stylesheet";
}
// A folder of rel (not its file name) is a UI folder: one of its words (split at anything not a letter or digit) is "ui", or ends
// in "ui" after letters (UI, "New UI", UI_bc1, VPUI, InGameUI). Lower-case compare.
bool UiFolder(const std::string& rel)
{
	const std::string lo = Lower(Slashes(rel));
	const size_t end = lo.find_last_of('/');
	if (end == std::string::npos) return false;
	std::string word;
	for (size_t k = 0; k <= end; ++k)
	{
		const char c = lo[k];
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			word.push_back(c);
		else
		{
			if (word == "ui" || (word.size() > 2 && EndsWith(word, "ui"))) return true;
			word.clear();
		}
	}
	return false;
}
// "Assets/UI/InGame/Foo.lua", "Foo", "foo.LUA" -> "foo" (no folder, no .lua / .xml extension, lower case)
std::string ScriptBase(const std::string& s)
{
	std::string n = Lower(Bare(Slashes(s)));
	const size_t colon = n.find_last_of(':');  // a pack entry: "x.fpk:foo.lua"
	if (colon != std::string::npos) n = n.substr(colon + 1);
	if (EndsWith(n, ".lua") || EndsWith(n, ".xml")) n.resize(n.size() - 4);
	return n;
}
// The quoted string after each key of text, as ScriptBase names: include("X") / include 'X' (attr false), FileName="X" (attr true).
// key is lower case; text is compared without case.
void QuotedAfter(const std::string& text, const char* key, bool attr, std::vector<std::string>& out)
{
	const std::string lo = Lower(text), k = key;
	for (size_t p = lo.find(k); p != std::string::npos; p = lo.find(k, p + 1))
	{
		if (p > 0 && ((lo[p - 1] >= 'a' && lo[p - 1] <= 'z') || (lo[p - 1] >= '0' && lo[p - 1] <= '9') || lo[p - 1] == '_'))
			continue;  // the end of a longer word
		size_t q = p + k.size();
		while (q < lo.size() && (lo[q] == ' ' || lo[q] == '\t')) ++q;
		if (attr)
		{
			if (q >= lo.size() || lo[q] != '=') continue;
			++q;
			while (q < lo.size() && (lo[q] == ' ' || lo[q] == '\t')) ++q;
		}
		else if (q < lo.size() && lo[q] == '(')
		{
			++q;
			while (q < lo.size() && (lo[q] == ' ' || lo[q] == '\t')) ++q;
		}
		if (q >= lo.size() || (lo[q] != '"' && lo[q] != '\'')) continue;
		const size_t e = lo.find(lo[q], q + 1);
		if (e == std::string::npos || e - q - 1 > 260) continue;
		const std::string v = ScriptBase(text.substr(q + 1, e - q - 1));
		if (!v.empty()) out.push_back(v);
	}
}

// ParseGgxml from bytes (it reads a file): through a temporary file.
bool ParseGgxmlBytes(const std::vector<uint8_t>& bytes, Vp64Fonts::Font& f, std::string& err)
{
	wchar_t dir[MAX_PATH + 1], path[MAX_PATH + 1];
	const DWORD n = GetTempPathW(MAX_PATH + 1, dir);
	if (n == 0 || n > MAX_PATH || !GetTempFileNameW(dir, L"vua", 0, path)) return err = "no temporary file for a .ggxml", false;
	FILE* fp = _wfopen(path, L"wb");
	bool ok = fp != NULL;
	if (fp)
	{
		ok = (bytes.empty() || fwrite(&bytes[0], 1, bytes.size(), fp) == bytes.size());
		ok = fclose(fp) == 0 && ok;
	}
	ok = ok ? Vp64Fonts::ParseGgxml(path, f, err) : (err = "cannot write a temporary .ggxml", false);
	DeleteFileW(path);
	return ok;
}
bool ReadGgxml(const GameFiles& fs, const std::string& name, Vp64Fonts::Font& f)
{
	std::vector<uint8_t> b;
	std::string err;
	return fs.readCandidate(name, 0, b).ok() && ParseGgxmlBytes(b, f, err);
}

uint32_t U32(const std::vector<uint8_t>& d, size_t p)
{
	return (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
}

// The name of an uncompressed format by its bit count, flags and masks; "" for 32-bit A8R8G8B8 (the masks LoadUiTexture takes).
std::string MaskFormat(uint32_t bits, uint32_t flags, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
	struct F
	{
		uint32_t bits, r, g, b, a;
		const char* name;
	};
	static const F kRgb[] = {
	    {32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000, ""},
	    {32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0, "X8R8G8B8"},
	    {32, 0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000, "A8B8G8R8"},
	    {32, 0x000000FF, 0x0000FF00, 0x00FF0000, 0, "X8B8G8R8"},
	    {32, 0x3FF00000, 0x000FFC00, 0x000003FF, 0xC0000000, "A2R10G10B10"},
	    {32, 0x000003FF, 0x000FFC00, 0x3FF00000, 0xC0000000, "A2B10G10R10"},
	    {32, 0x0000FFFF, 0xFFFF0000, 0, 0, "G16R16"},
	    {24, 0xFF0000, 0x00FF00, 0x0000FF, 0, "R8G8B8"},
	    {16, 0xF800, 0x07E0, 0x001F, 0, "R5G6B5"},
	    {16, 0x7C00, 0x03E0, 0x001F, 0x8000, "A1R5G5B5"},
	    {16, 0x7C00, 0x03E0, 0x001F, 0, "X1R5G5B5"},
	    {16, 0x0F00, 0x00F0, 0x000F, 0xF000, "A4R4G4B4"},
	    {16, 0x0F00, 0x00F0, 0x000F, 0, "X4R4G4B4"},
	    {16, 0x00E0, 0x001C, 0x0003, 0xFF00, "A8R3G3B2"},
	};
	if (flags & 0x40)  // DDPF_RGB
		for (size_t i = 0; i < sizeof kRgb / sizeof kRgb[0]; ++i)
			if (kRgb[i].bits == bits && kRgb[i].r == r && kRgb[i].g == g && kRgb[i].b == b && kRgb[i].a == a) return kRgb[i].name;
	if (flags & 0x20000)  // DDPF_LUMINANCE
	{
		if (bits == 16 && r == 0xFFFF) return "L16";
		if (bits == 16 && r == 0x00FF && a == 0xFF00) return "A8L8";
		if (bits == 16 && r == 0x00FF) return "L8 in 16 bits";
	}
	if (flags & 0x80000 && bits == 16) return "V8U8";  // DDPF_BUMPDUDV
	if (bits == 8 && (flags & 0x2) && a == 0xFF) return "A8";        // DDPF_ALPHA
	if (bits == 8 && (flags & 0x20000) && r == 0xFF) return "L8";    // DDPF_LUMINANCE
	return std::to_string(bits) + "-bit (pixel format flags " + std::to_string(flags) + ")";
}

// What the DDS header of d says, for the report; format "" when d is no DDS file.
TexInfo HeaderInfo(const std::vector<uint8_t>& d)
{
	TexInfo t;
	if (d.size() < 128 || d[0] != 'D' || d[1] != 'D' || d[2] != 'S' || d[3] != ' ') return t;
	t.h = (int)U32(d, 12);
	t.w = (int)U32(d, 16);
	t.mips = (U32(d, 8) & 0x20000) && U32(d, 28) > 1 ? (int)U32(d, 28) : 1;  // DDSD_MIPMAPCOUNT
	const uint32_t flags = U32(d, 80);
	if (flags & 0x4)  // DDPF_FOURCC
	{
		std::string cc;
		for (size_t i = 0; i < 4; ++i) cc.push_back((char)d[84 + i]);
		bool printable = true;
		for (size_t i = 0; i < 4; ++i) printable = printable && cc[i] >= 32 && cc[i] < 127;
		if (cc == "DX10")
			t.format = d.size() >= 148 ? "DXGI " + std::to_string(U32(d, 128)) : "DX10";
		else
			t.format = printable ? cc : "D3DFMT " + std::to_string(U32(d, 84));
		return t;
	}
	t.format = MaskFormat(U32(d, 88), flags, U32(d, 92), U32(d, 96), U32(d, 100), U32(d, 104));
	if (t.format.empty()) t.format = "A8R8G8B8";
	return t;
}

// Map art (spec 5.8 fix 4): the Strategic View's sv_* and the map yield icons yieldatlas*. name is lower case.
bool MapArt(const std::string& name)
{
	return StartsWith(name, "sv_") || StartsWith(name, "yieldatlas");
}

// The exclusion reason of a texture's bytes by its format, "" when it is to be made. tagged: a BC00n tile atlas.
std::string FormatReason(const std::vector<uint8_t>& d, bool& tagged)
{
	tagged = false;
	if (d.size() < 128 || d[0] != 'D' || d[1] != 'D' || d[2] != 'S' || d[3] != ' ') return "format unreadable (not a DDS file)";
	const uint32_t h = U32(d, 12), w = U32(d, 16), flags = U32(d, 80), bits = U32(d, 88);
	if (flags & 0x4)  // DDPF_FOURCC
	{
		std::string cc;
		for (size_t i = 0; i < 4; ++i) cc.push_back((char)d[84 + i]);
		// DXT1, DXT3 and DXT5 are decoded and made as 32-bit art (spec 5.8 fix 2); every other block-compressed format is excluded
		if (cc == "DXT1" || cc == "DXT3" || cc == "DXT5")
		{
			if (Vp64Fonts::BlockTag(d) != 0) return "format tagged BC";
			if (w == 0 || h == 0) return "format unreadable (no size)";
			if (w == 1 && h == 1) return "1x1";
			return std::string();
		}
		if (cc == "ATI1" || cc == "BC4U" || cc == "BC4S") return "format BC4";
		if (cc == "ATI2" || cc == "BC5U" || cc == "BC5S") return "format BC5";
		if (cc == "DX10")
		{
			if (d.size() < 148) return "format unreadable (short DX10 header)";
			const uint32_t f = U32(d, 128);
			if (f >= 70 && f <= 78) return "format BC" + std::to_string((f - 70) / 3 + 1) + " (DX10)";
			if (f >= 79 && f <= 81) return "format BC4";
			if (f >= 82 && f <= 84) return "format BC5";
			if (f >= 94 && f <= 96) return "format BC6H";
			if (f >= 97 && f <= 99) return "format BC7";
			return "format DXGI " + std::to_string(f);
		}
		bool printable = true;
		for (size_t i = 0; i < 4; ++i) printable = printable && cc[i] >= 32 && cc[i] < 127;
		return printable ? "format " + cc : "format D3DFMT " + std::to_string(U32(d, 84));
	}
	if (w == 0 || h == 0) return "format unreadable (no size)";
	if (bits == 8) return "8-bit";
	if (w == 1 && h == 1) return "1x1";
	const std::string f = MaskFormat(bits, flags, U32(d, 92), U32(d, 96), U32(d, 100), U32(d, 104));
	if (!f.empty()) return "format " + f;
	if ((uint64_t)w * h * 4 > d.size() - 128) return "format unreadable (data shorter than the header says)";
	tagged = Vp64Fonts::BlockTag(d) != 0;
	return std::string();
}

// What the tables say about a .dds name.
struct TableUse
{
	std::vector<Cell> cells;
	std::string larger;
	int largerSize = 0;
	bool iconFont = false;
};
}  // namespace

void DdsNamesIn(const std::string& text, std::vector<std::string>& out)
{
	DdsTokens(text, out);
}

void ForEachGameFile(const GameFiles& fs, const std::vector<std::wstring>& modRoots, const char* ext,
                     const std::function<void(const std::string& rel, const std::vector<uint8_t>& bytes)>& fn)
{
	std::vector<std::string> roots;
	for (size_t i = 0; i < modRoots.size(); ++i)
	{
		std::string r = Lower(Slashes(c5r::gamefs::toUtf8(modRoots[i])));
		while (!r.empty() && r[r.size() - 1] == '/') r.erase(r.size() - 1);
		roots.push_back(r + "/");
	}
	const std::vector<std::string> names = fs.names();
	for (size_t n = 0; n < names.size(); ++n)
	{
		if (!EndsWith(names[n], ext)) continue;
		const std::vector<GameFiles::Candidate> cs = fs.candidates(names[n]);
		for (size_t i = 0; i < cs.size(); ++i)
		{
			std::vector<uint8_t> b;
			if (!fs.readCandidate(names[n], i, b).ok()) continue;
			std::string rel = Slashes(cs[i].origin);
			const std::string lo = Lower(rel);
			for (size_t r = 0; r < roots.size(); ++r)
				if (lo.compare(0, roots[r].size(), roots[r]) == 0)
				{
					rel = rel.substr(roots[r].size());
					break;
				}
			fn(rel, b);
		}
	}
}

std::vector<std::wstring> ModRoots(const std::wstring& mods)
{
	std::vector<std::wstring> v;
	if (mods.empty()) return v;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((mods + L"\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return v;
	do
	{
		const std::wstring n = fd.cFileName;
		if (n == L"." || n == L".." || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		v.push_back(mods + L"\\" + n);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
	std::sort(v.begin(), v.end());
	return v;
}

bool OpenDiscovery(GameFiles& fs, const std::wstring& game, const std::vector<std::wstring>& modRoots, std::string& err,
                   const std::vector<std::wstring>& packageDirs)
{
	GameFiles::Options o;
	o.keepShadowed = true;
	o.skinSet = "Expansion2";  // VP needs Brave New World
	o.extraLooseRoots = modRoots;
	o.extraPackageDirs = packageDirs;
	const c5r::Status st = fs.open(game, o);
	if (!st.ok()) return err = st.str(), false;
	return true;
}

Enumeration Enumerate(const GameFiles& fs, const std::vector<std::wstring>& modRoots, const AtlasTables& t)
{
	struct Refs
	{
		bool frontEnd = false, inGame = false;
	};
	std::map<std::string, Refs> names;  // every candidate name, in order

	// 1. the three UI packs
	const std::vector<std::string> all = fs.names();
	for (size_t n = 0; n < all.size(); ++n)
	{
		if (!EndsWith(all[n], ".dds")) continue;
		const std::vector<GameFiles::Candidate> cs = fs.candidates(all[n]);
		for (size_t i = 0; i < cs.size(); ++i)
		{
			const std::string pack = cs[i].fromPak ? PackOf(cs[i].origin) : std::string();
			if (pack == "uitextures.fpk" || pack == "expansion1uitextures.fpk" || pack == "expansion2uitextures.fpk")
			{
				names[Lower(Bare(all[n]))];
				break;
			}
		}
	}
	// 2. the .dds names in interface XML and Lua only (see "interface files" above; data XML names nothing)
	const auto take = [&](const std::vector<std::string>& toks, bool fe) {
		for (size_t i = 0; i < toks.size(); ++i)
		{
			Refs& r = names[toks[i]];
			(fe ? r.frontEnd : r.inGame) = true;
		}
	};
	std::set<std::string> luaRefs;  // base names of the Lua files interface files reference
	ForEachGameFile(fs, modRoots, ".xml", [&](const std::string& rel, const std::vector<uint8_t>& bytes) {
		const std::string text(bytes.begin(), bytes.end());
		if (!InterfaceXmlRoot(XmlRoot(text))) return;
		std::vector<std::string> toks, refs;
		DdsTokens(text, toks);
		take(toks, HasSegment(rel, "frontend"));
		luaRefs.insert(ScriptBase(rel));
		QuotedAfter(text, "filename", true, refs);
		luaRefs.insert(refs.begin(), refs.end());
	});
	struct LuaFile
	{
		std::string base;
		bool ui, fe, done;
		std::vector<std::string> toks, includes;
	};
	std::vector<LuaFile> luas;
	ForEachGameFile(fs, modRoots, ".lua", [&](const std::string& rel, const std::vector<uint8_t>& bytes) {
		const std::string text(bytes.begin(), bytes.end());
		LuaFile f;
		f.base = ScriptBase(rel);
		f.ui = UiFolder(rel);
		f.fe = HasSegment(rel, "frontend");
		f.done = false;
		DdsTokens(text, f.toks);
		QuotedAfter(text, "include", false, f.includes);
		if (!f.toks.empty() || !f.includes.empty()) luas.push_back(f);
	});
	for (bool more = true; more;)  // until no interface Lua is found: an include can make another file interface
	{
		more = false;
		for (size_t i = 0; i < luas.size(); ++i)
		{
			LuaFile& f = luas[i];
			if (f.done || !(f.ui || luaRefs.count(f.base))) continue;
			f.done = more = true;
			take(f.toks, f.fe);
			luaRefs.insert(f.includes.begin(), f.includes.end());
		}
	}
	// 3. the tables: atlas grid cells and the larger size, icon font glyph rectangles
	std::map<std::string, TableUse> table;
	for (size_t i = 0; i < t.atlases.size(); ++i)
	{
		const AtlasInfo& a = t.atlases[i];
		const std::string name = DdsName(a.file);
		names[name];
		if (table.count(name)) continue;  // the first row of a file gives its cells
		TableUse& u = table[name];
		for (int r = 0; r < a.perCol; ++r)
			for (int c = 0; c < a.perRow; ++c)
			{
				const Cell cell = {c * a.iconSize, r * a.iconSize, a.iconSize, a.iconSize};
				u.cells.push_back(cell);
			}
		for (size_t j = 0; j < t.atlases.size(); ++j)
			if (t.atlases[j].atlas == a.atlas && t.atlases[j].iconSize > a.iconSize && t.atlases[j].iconSize > u.largerSize)
			{
				u.largerSize = t.atlases[j].iconSize;
				u.larger = DdsName(t.atlases[j].file);
			}
	}
	std::set<std::string> iconFontGg;
	for (size_t i = 0; i < t.fontFiles.size(); ++i)
	{
		const std::string base = BaseName(t.fontFiles[i]);
		const std::string name = base + ".dds";
		iconFontGg.insert(base + ".ggxml");
		names[name];
		if (table.count(name)) continue;
		TableUse& u = table[name];
		u.iconFont = true;
		Vp64Fonts::Font f;
		if (ReadGgxml(fs, base + ".ggxml", f))
			for (size_t g = 0; g < f.glyphs.size(); ++g)
			{
				const Cell cell = {f.glyphs[g].u, f.glyphs[g].v, f.glyphs[g].width, f.glyphs[g].height};
				u.cells.push_back(cell);
			}
	}
	// the glyph fonts' textures (the fonts branch makes those)
	std::set<std::string> fontTex;
	for (size_t n = 0; n < all.size(); ++n)
	{
		if (!EndsWith(all[n], ".ggxml") || iconFontGg.count(all[n])) continue;
		Vp64Fonts::Font f;
		if (!ReadGgxml(fs, all[n], f)) continue;
		for (size_t i = 0; i < f.textures.size(); ++i) fontTex.insert(DdsName(f.textures[i].second));
	}
	// files with no grid (an atlas row not taken, an interface table's image named in a mod's SQL): in game
	for (size_t i = 0; i < t.files.size(); ++i) names[DdsName(t.files[i])].inGame = true;
	// (no folder scan: a mod's file that nothing above names, such as a 3D model's texture, is not an interface image; spec 5.8 fix 4)

	// every candidate of every name
	Enumeration e;
	e.seen = 0;
	for (std::map<std::string, Refs>::const_iterator it = names.begin(); it != names.end(); ++it)
	{
		const std::string& name = it->first;
		if (EndsWith(name, "-index.dds")) continue;  // travels with its atlas
		const std::map<std::string, TableUse>::const_iterator tu = table.find(name);
		const std::vector<GameFiles::Candidate> cs = fs.candidates(name);
		for (size_t i = 0; i < cs.size(); ++i)
		{
			++e.seen;
			std::string reason;
			bool tagged = false;
			TexInfo info;
			if (MapArt(name))  // first: no later format rule may make map art
				reason = "map art";
			else if (StartsWith(name, "loading_") || StartsWith(name, "dom_"))
				reason = "loading screen";
			else if (it->second.frontEnd && !it->second.inGame && tu == table.end())
				reason = "front end only";
			else if (fontTex.count(name) && !(tu != table.end() && tu->second.iconFont))
				reason = "font";
			else
			{
				std::vector<uint8_t> b;
				const c5r::Status st = fs.readCandidate(name, i, b);
				reason = st.ok() ? FormatReason(b, tagged) : "format unreadable (" + st.str() + ")";
				if (st.ok()) info = HeaderInfo(b);
			}
			if (!reason.empty())
			{
				Exclusion x;
				x.name = name;
				x.origin = cs[i].origin;
				x.reason = reason;
				x.info = info;
				e.excluded.push_back(x);
				continue;
			}
			Candidate c;
			c.name = name;
			c.candIndex = i;
			c.origin = cs[i].origin;
			c.tagged = tagged;
			c.largerSize = 0;
			c.info = info;
			if (tu != table.end())
			{
				c.cells = tu->second.cells;
				c.larger = tu->second.larger;
				c.largerSize = tu->second.largerSize;
			}
			e.todo.push_back(c);
		}
	}
	return e;
}
}  // namespace Vp64UiArt
