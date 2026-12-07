// atlasdb.cpp - the icon atlas and icon font tables (spec 5.2, 5.8): from the game's database, else from the install's and mods'
// XML; plus the rows every mod's .sql inserts (read as text), so that an atlas only an inactive mod adds is known.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "c5r/gamefs/gamefiles.h"
#include "../../deps/sqlite/sqlite3.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <algorithm>
#include <map>
#include <set>

namespace Vp64UiArt
{
namespace
{
// A prepared statement, finalized when it goes out of scope.
struct Stmt
{
	sqlite3_stmt* s = NULL;
	~Stmt() { sqlite3_finalize(s); }
};

std::string Text(sqlite3_stmt* s, int col)
{
	const unsigned char* t = sqlite3_column_text(s, col);
	return t ? std::string((const char*)t) : std::string();
}

bool Query(sqlite3* db, const char* sql, const std::function<void(sqlite3_stmt*)>& row, std::string& err)
{
	Stmt st;
	if (sqlite3_prepare_v2(db, sql, -1, &st.s, NULL) != SQLITE_OK) return err = std::string(sql) + ": " + sqlite3_errmsg(db), false;
	for (;;)
	{
		const int rc = sqlite3_step(st.s);
		if (rc == SQLITE_DONE) return true;
		if (rc != SQLITE_ROW) return err = std::string(sql) + ": " + sqlite3_errmsg(db), false;
		row(st.s);
	}
}

std::string Trim(const std::string& s)
{
	size_t a = 0, b = s.size();
	while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
	while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
	return s.substr(a, b - a);
}

// The text of <tag>...</tag> inside [from, to) of doc, trimmed; "" when absent.
std::string Child(const std::string& doc, size_t from, size_t to, const std::string& tag)
{
	const std::string open = "<" + tag + ">", close = "</" + tag + ">";
	const size_t a = doc.find(open, from);
	if (a == std::string::npos || a >= to) return std::string();
	const size_t b = doc.find(close, a + open.size());
	if (b == std::string::npos || b > to) return std::string();
	return Trim(doc.substr(a + open.size(), b - a - open.size()));
}

// The start of the next <tag> or <tag ...> element at or after from (npos when none); openEnd gets the end of its start tag.
size_t Element(const std::string& doc, size_t from, const std::string& tag, size_t& openEnd)
{
	const std::string start = "<" + tag;
	for (size_t p = doc.find(start, from); p != std::string::npos; p = doc.find(start, p + 1))
	{
		const size_t q = p + start.size();
		if (q >= doc.size()) return std::string::npos;
		const char c = doc[q];
		if (c != '>' && c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/') continue;
		const size_t gt = doc.find('>', q);
		if (gt == std::string::npos) return std::string::npos;
		if (doc[gt - 1] == '/') continue;  // <tag/>: empty
		openEnd = gt + 1;
		return p;
	}
	return std::string::npos;
}

// Calls fn(rowContentStart, rowContentEnd) for every <Row> of every <table> block of doc.
void Rows(const std::string& doc, const std::string& table, const std::function<void(size_t, size_t)>& fn)
{
	size_t from = 0, open = 0;
	while (Element(doc, from, table, open) != std::string::npos)
	{
		const size_t end = doc.find("</" + table + ">", open);
		const size_t blockEnd = end == std::string::npos ? doc.size() : end;
		size_t r = open, rOpen = 0;
		while ((r = Element(doc, r, "Row", rOpen)) != std::string::npos && r < blockEnd)
		{
			const size_t rEnd = doc.find("</Row>", rOpen);
			if (rEnd == std::string::npos || rEnd > blockEnd) break;
			fn(rOpen, rEnd);
			r = rEnd;
		}
		if (end == std::string::npos) return;
		from = end;
	}
}

bool Int(const std::string& s, int& v)
{
	if (s.empty() || s.size() > 9) return false;
	v = 0;
	for (size_t i = 0; i < s.size(); ++i)
	{
		if (s[i] < '0' || s[i] > '9') return false;
		v = v * 10 + (s[i] - '0');
	}
	return true;
}

std::string StripComments(const std::string& s)
{
	std::string o;
	o.reserve(s.size());
	size_t p = 0;
	for (;;)
	{
		const size_t a = s.find("<!--", p);
		if (a == std::string::npos)
		{
			o.append(s, p, std::string::npos);
			return o;
		}
		o.append(s, p, a - p);
		const size_t b = s.find("-->", a + 4);
		if (b == std::string::npos) return o;
		p = b + 3;
	}
}

// ---- the textual SQL reader ----
std::string LowerAscii(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	return s;
}
// An icon font file's key for deduplication: lower case, folder and extension dropped ("SynthIcons" == "synthicons.dds").
std::string FontKey(const std::string& f)
{
	std::string n = LowerAscii(f);
	const size_t slash = n.find_last_of("/\\");
	if (slash != std::string::npos) n = n.substr(slash + 1);
	const size_t dot = n.find_last_of('.');
	if (dot != std::string::npos && dot > 0) n.resize(dot);
	return n;
}

// Every *.sql file under dir (any depth; links are not followed).
void WalkSql(const std::wstring& dir, std::vector<std::wstring>& out)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do
	{
		const std::wstring n = fd.cFileName;
		if (n == L"." || n == L"..") continue;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
		{
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) WalkSql(dir + L"\\" + n, out);
			continue;
		}
		if (n.size() > 4 && _wcsicmp(n.c_str() + n.size() - 4, L".sql") == 0) out.push_back(dir + L"\\" + n);
	} while (FindNextFileW(h, &fd));
	FindClose(h);
}

bool ReadText(const std::wstring& path, std::string& text)
{
	FILE* f = _wfopen(path.c_str(), L"rb");
	if (!f) return false;
	text.clear();
	char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, f)) > 0) text.append(buf, n);
	fclose(f);
	return true;
}

// A token of SQL text: a word (a keyword or a name, unquoted or in "", [] or ``), a string literal ('' is a quote), a number, or
// one punctuation character. Comments (-- to the end of the line, /* */) and white space separate tokens.
struct Tok
{
	enum Kind { kWord, kString, kNumber, kPunct } kind;
	std::string text;  // a word or a string without its quotes; a punctuation character
};
bool WordChar(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80;
}
std::vector<Tok> Tokens(const std::string& s)
{
	std::vector<Tok> v;
	const size_t n = s.size();
	size_t i = (n >= 3 && s.compare(0, 3, "\xEF\xBB\xBF") == 0) ? 3 : 0;  // a UTF-8 byte order mark
	while (i < n)
	{
		const char c = s[i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v')
		{
			++i;
			continue;
		}
		if (c == '-' && i + 1 < n && s[i + 1] == '-')
		{
			const size_t e = s.find('\n', i);
			i = e == std::string::npos ? n : e + 1;
			continue;
		}
		if (c == '/' && i + 1 < n && s[i + 1] == '*')
		{
			const size_t e = s.find("*/", i + 2);
			i = e == std::string::npos ? n : e + 2;
			continue;
		}
		Tok t;
		if (c == '\'' || c == '"' || c == '[' || c == '`')
		{
			const char close = c == '[' ? ']' : c;
			t.kind = c == '\'' ? Tok::kString : Tok::kWord;
			size_t j = i + 1;
			for (;;)
			{
				if (j >= n) break;
				if (s[j] == close)
				{
					if (close != ']' && j + 1 < n && s[j + 1] == close)  // a doubled quote is one quote
					{
						t.text.push_back(close);
						j += 2;
						continue;
					}
					++j;
					break;
				}
				t.text.push_back(s[j++]);
			}
			i = j;
		}
		else if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9'))
		{
			t.kind = Tok::kNumber;
			size_t j = i;
			while (j < n && (WordChar(s[j]) || s[j] == '.')) ++j;
			t.text = s.substr(i, j - i);
			i = j;
		}
		else if (WordChar(c))
		{
			t.kind = Tok::kWord;
			size_t j = i;
			while (j < n && WordChar(s[j])) ++j;
			t.text = s.substr(i, j - i);
			i = j;
		}
		else
		{
			t.kind = Tok::kPunct;
			t.text = std::string(1, c);
			++i;
		}
		v.push_back(t);
	}
	return v;
}
bool IsWord(const std::vector<Tok>& v, size_t i, const char* w)
{
	return i < v.size() && v[i].kind == Tok::kWord && LowerAscii(v[i].text) == w;
}
bool IsPunct(const std::vector<Tok>& v, size_t i, char c)
{
	return i < v.size() && v[i].kind == Tok::kPunct && v[i].text.size() == 1 && v[i].text[0] == c;
}

// The game's column order (the positional form).
const char* const kAtlasCols[] = {"atlas", "iconsize", "filename", "iconsperrow", "iconspercolumn"};
const char* const kFontCols[] = {"iconfonttexture", "iconfonttexturefile"};

// The interface tables whose rows name an image by its file (review M1). Every .dds string literal of an INSERT or UPDATE of one
// of them is a candidate name. Chosen from the game database's schema: the tables with a .dds column other than the atlas table:
// Buildings.WonderSplashImage, GreatWorks.Image, GreatWorkSlots.FilledIcon and EmptyIcon, Civilizations.MapImage and
// DawnOfManImage, Eras.EraSplashImage, Victories.VictoryBackground, MinorCivTraits.TraitIcon, TraitTitleIcon and BackgroundImage,
// MinorCivTraits_Status.StatusIcon, PositiveStatusMeter and NegativeStatusMeter, LeagueSpecialSessions.SessionSplashImage,
// LeagueProjects.ProjectSplashImage, Events.EventArt, CityEvents.CityEventArt. Left out: every ArtDefine_* table (3D and Strategic
// View art), Yields.ImageTexture (the map's yield icons), Terrains.Button (the World Builder's).
const char* const kImageTables[] = {"buildings",      "greatworks",          "greatworkslots",        "civilizations",
                                    "eras",           "victories",           "minorcivtraits",        "minorcivtraits_status",
                                    "leaguespecialsessions", "leagueprojects", "events",              "cityevents"};
bool ImageTable(const std::string& lowerName)
{
	for (size_t i = 0; i < sizeof kImageTables / sizeof kImageTables[0]; ++i)
		if (lowerName == kImageTables[i]) return true;
	return false;
}
void AddFile(AtlasTables& t, const std::string& f)
{
	const std::string n = Trim(f);
	if (!n.empty()) t.files.push_back(n);
}

// Every .dds named inside an interface image table's element of a GameData XML text (comments stripped) goes to files (Task 20):
// <Civilizations><Row><MapImage>x.dds</MapImage></Row></Civilizations>, <Civilizations><Update><Set MapImage="x.dds"/></Update>
// ... Rule 2 of Enumerate no longer reads GameData XML (it is data), so these images (Dawn of Man, splash, era, great work art)
// come from here, as their SQL rows do. A .dds in any other table (ArtDefine_*, Yields, Units, ...) is not taken.
void ImageTableNames(const std::string& doc, AtlasTables& t)
{
	const std::string lo = LowerAscii(doc);
	if (lo.find("<gamedata") == std::string::npos) return;
	for (size_t k = 0; k < sizeof kImageTables / sizeof kImageTables[0]; ++k)
	{
		const std::string tag = kImageTables[k];
		size_t from = 0, openEnd = 0;
		while (Element(lo, from, tag, openEnd) != std::string::npos)
		{
			const size_t close = lo.find("</" + tag, openEnd);
			const size_t end = close == std::string::npos ? lo.size() : close;
			std::vector<std::string> names;
			DdsNamesIn(doc.substr(openEnd, end - openEnd), names);
			for (size_t i = 0; i < names.size(); ++i) AddFile(t, names[i]);
			from = end;
		}
	}
}

// One row's values by column (lower case). A value that is not a single literal (an expression) is left out. An atlas row needs a
// Filename and a whole-number IconSize; one without an Atlas name gives its Filename as a name only (no grid).
void TakeRow(const std::map<std::string, std::string>& row, bool atlas, AtlasTables& t)
{
	const std::map<std::string, std::string>::const_iterator end = row.end();
	if (atlas)
	{
		AtlasInfo r;
		std::map<std::string, std::string>::const_iterator it = row.find("filename");
		if (it == end || (r.file = Trim(it->second)).empty()) return;
		it = row.find("atlas");
		if (it == end || (r.atlas = Trim(it->second)).empty()) return AddFile(t, r.file);
		it = row.find("iconsize");
		if (it == end || !Int(Trim(it->second), r.iconSize)) return AddFile(t, r.file);
		it = row.find("iconsperrow");
		if (it == end || !Int(Trim(it->second), r.perRow)) r.perRow = 0;
		it = row.find("iconspercolumn");
		if (it == end || !Int(Trim(it->second), r.perCol)) r.perCol = 0;
		t.atlases.push_back(r);
	}
	else
	{
		const std::map<std::string, std::string>::const_iterator it = row.find("iconfonttexturefile");
		if (it != end && !Trim(it->second).empty()) t.fontFiles.push_back(Trim(it->second));
	}
}

// The values of one row from token j: a VALUES row (ended by ')' at depth 0; j after it) or a SELECT list (ended at depth 0 by ';',
// UNION, FROM, WHERE, GROUP, ORDER or LIMIT, or the end of the text; j at the end). single[k]: value k is one literal ("AS <alias>"
// after it is ignored). false: the row is cut off (a ';' inside it, or the end of the text inside a VALUES row).
bool RowValues(const std::vector<Tok>& v, size_t& j, bool select, std::vector<std::string>& vals, std::vector<char>& single)
{
	vals.assign(1, std::string());
	single.assign(1, 1);
	int depth = 0;
	size_t count = 0;
	for (; j < v.size(); ++j)
	{
		if (depth == 0)
		{
			if (!select && IsPunct(v, j, ')'))
			{
				++j;
				return true;
			}
			if (select && (IsPunct(v, j, ';') || IsWord(v, j, "union") || IsWord(v, j, "from") || IsWord(v, j, "where") ||
			               IsWord(v, j, "group") || IsWord(v, j, "order") || IsWord(v, j, "limit")))
				return true;
			if (IsPunct(v, j, ','))
			{
				vals.push_back(std::string());
				single.push_back(1);
				count = 0;
				continue;
			}
			if (select && IsWord(v, j, "as"))
			{
				++j;  // and its alias
				continue;
			}
		}
		if (IsPunct(v, j, ';')) return false;
		if (IsPunct(v, j, '(')) ++depth;
		if (IsPunct(v, j, ')')) --depth;
		const bool null = v[j].kind == Tok::kWord && LowerAscii(v[j].text) == "null";
		// a literal is a string, a number or NULL; a bare word is a column or a function, and more than one token an expression
		if (++count > 1 || (v[j].kind != Tok::kString && v[j].kind != Tok::kNumber && !null)) single.back() = 0;
		vals.back() = null ? std::string() : v[j].text;
	}
	return select;
}

// Every INSERT [OR ...] INTO / REPLACE INTO IconTextureAtlases or IconFontTextures [(columns)] of text, in order, with VALUES (...),
// (...) or SELECT <values> [UNION [ALL] SELECT <values>]... (a FROM or WHERE clause after a SELECT list is skipped; its literal
// values are still a row). Every .dds string literal of an INSERT or UPDATE of an interface image table (kImageTables) goes to
// files. Other statements are skipped; a row whose value count is not the column count is skipped.
void ParseSqlInserts(const std::string& text, AtlasTables& t)
{
	const std::vector<Tok> v = Tokens(text);
	size_t i = 0;
	while (i < v.size())
	{
		size_t j = i;
		const bool update = IsWord(v, j, "update");
		if (!(update || IsWord(v, j, "insert") || IsWord(v, j, "replace")))
		{
			++i;
			continue;
		}
		++j;
		if (IsWord(v, j, "or")) j += 2;
		if (!update)
		{
			if (!IsWord(v, j, "into"))
			{
				++i;
				continue;
			}
			++j;
		}
		if (j + 2 < v.size() && v[j].kind == Tok::kWord && IsPunct(v, j + 1, '.')) j += 2;  // schema.table
		if (j >= v.size() || v[j].kind != Tok::kWord)
		{
			++i;
			continue;
		}
		const std::string table = LowerAscii(v[j].text);
		if (ImageTable(table))
		{
			for (++j; j < v.size() && !IsPunct(v, j, ';'); ++j)
				if (v[j].kind == Tok::kString)
				{
					const std::string lo = LowerAscii(Trim(v[j].text));
					if (lo.size() > 4 && lo.compare(lo.size() - 4, 4, ".dds") == 0) AddFile(t, v[j].text);
				}
			i = j;
			continue;
		}
		const bool atlas = !update && table == "icontextureatlases", font = !update && table == "iconfonttextures";
		if (!atlas && !font)
		{
			++i;
			continue;
		}
		++j;
		std::vector<std::string> cols;
		if (IsPunct(v, j, '('))
		{
			++j;
			while (j < v.size() && !IsPunct(v, j, ')'))
			{
				if (v[j].kind == Tok::kWord || v[j].kind == Tok::kString) cols.push_back(LowerAscii(v[j].text));
				++j;
			}
			++j;
		}
		else if (atlas)
			cols.assign(kAtlasCols, kAtlasCols + 5);
		else
			cols.assign(kFontCols, kFontCols + 2);
		const bool values = IsWord(v, j, "values"), select = IsWord(v, j, "select");
		if (!values && !select)
		{
			i = j;
			continue;
		}
		++j;
		for (;;)
		{
			if (values)
			{
				if (!IsPunct(v, j, '(')) break;
				++j;
			}
			std::vector<std::string> vals;
			std::vector<char> single;
			if (!RowValues(v, j, select, vals, single)) break;
			if (vals.size() == cols.size())
			{
				std::map<std::string, std::string> row;
				for (size_t k = 0; k < cols.size(); ++k)
					if (single[k]) row[cols[k]] = vals[k];
				TakeRow(row, atlas, t);
			}
			if (values)
			{
				if (!IsPunct(v, j, ',')) break;
				++j;
				continue;
			}
			// a SELECT: past a FROM / WHERE ... clause to the next UNION at depth 0 or the end of the statement
			int depth = 0;
			while (j < v.size() && !IsPunct(v, j, ';') && !(depth == 0 && IsWord(v, j, "union")))
			{
				if (IsPunct(v, j, '(')) ++depth;
				if (IsPunct(v, j, ')')) --depth;
				++j;
			}
			if (!IsWord(v, j, "union")) break;
			++j;
			if (IsWord(v, j, "all")) ++j;
			if (!IsWord(v, j, "select")) break;
			++j;
		}
		i = std::max(j, i + 1);
	}
}
}  // namespace

bool ReadAtlasDb(const std::wstring& db, AtlasTables& out, std::string& err)
{
	err.clear();
	AtlasTables t;
	t.source = "db";
	sqlite3* h = NULL;
	const std::string path = c5r::gamefs::toUtf8(db);
	if (sqlite3_open_v2(path.c_str(), &h, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK)
	{
		err = "the database " + path + " cannot be opened: " + (h ? sqlite3_errmsg(h) : "out of memory");
		sqlite3_close(h);
		return false;
	}
	bool ok = Query(h, "SELECT Atlas, IconSize, Filename, IconsPerRow, IconsPerColumn FROM IconTextureAtlases",
	                [&](sqlite3_stmt* s) {
		                AtlasInfo a;
		                a.atlas = Text(s, 0);
		                a.iconSize = sqlite3_column_int(s, 1);
		                a.file = Text(s, 2);
		                a.perRow = sqlite3_column_int(s, 3);
		                a.perCol = sqlite3_column_int(s, 4);
		                if (!a.file.empty()) t.atlases.push_back(a);
	                },
	                err) &&
	          Query(h, "SELECT IconFontTextureFile FROM IconFontTextures",
	                [&](sqlite3_stmt* s) {
		                const std::string f = Text(s, 0);
		                if (!f.empty()) t.fontFiles.push_back(f);
	                },
	                err);
	sqlite3_close(h);
	if (!ok) return false;
	out = t;
	return true;
}

void ReadAtlasXml(const c5r::gamefs::GameFiles& fs, const std::vector<std::wstring>& modRoots, AtlasTables& out)
{
	AtlasTables t;
	t.source = "xml";
	ForEachGameFile(fs, modRoots, ".xml", [&](const std::string&, const std::vector<uint8_t>& bytes) {
		const std::string doc = StripComments(std::string(bytes.begin(), bytes.end()));
		if (doc.find("<IconTextureAtlases") != std::string::npos)
			Rows(doc, "IconTextureAtlases", [&](size_t a, size_t b) {
				AtlasInfo r;
				r.atlas = Child(doc, a, b, "Atlas");
				r.file = Child(doc, a, b, "Filename");
				if (r.file.empty()) return;
				if (r.atlas.empty() || !Int(Child(doc, a, b, "IconSize"), r.iconSize)) return AddFile(t, r.file);  // a name, no grid
				if (!Int(Child(doc, a, b, "IconsPerRow"), r.perRow)) r.perRow = 0;
				if (!Int(Child(doc, a, b, "IconsPerColumn"), r.perCol)) r.perCol = 0;
				t.atlases.push_back(r);
			});
		if (doc.find("<IconFontTextures") != std::string::npos)
			Rows(doc, "IconFontTextures", [&](size_t a, size_t b) {
				const std::string f = Child(doc, a, b, "IconFontTextureFile");
				if (!f.empty()) t.fontFiles.push_back(f);
			});
		ImageTableNames(doc, t);
	});
	out = t;
}

void MergeAtlasTables(AtlasTables& into, const AtlasTables& more)
{
	std::set<std::pair<std::string, int> > have;
	for (size_t i = 0; i < into.atlases.size(); ++i) have.insert(std::make_pair(into.atlases[i].atlas, into.atlases[i].iconSize));
	for (size_t i = 0; i < more.atlases.size(); ++i)
	{
		const AtlasInfo& r = more.atlases[i];
		if (!r.atlas.empty() && have.insert(std::make_pair(r.atlas, r.iconSize)).second)
			into.atlases.push_back(r);
		else
			AddFile(into, r.file);  // review M4: its grid is not taken, its file is still generated
	}
	into.files.insert(into.files.end(), more.files.begin(), more.files.end());
	std::set<std::string> fonts;
	for (size_t i = 0; i < into.fontFiles.size(); ++i) fonts.insert(FontKey(into.fontFiles[i]));
	for (size_t i = 0; i < more.fontFiles.size(); ++i)
		if (fonts.insert(FontKey(more.fontFiles[i])).second) into.fontFiles.push_back(more.fontFiles[i]);
}

void ReadAtlasSqlText(const std::vector<std::wstring>& modRoots, AtlasTables& out)
{
	std::vector<std::wstring> files;
	for (size_t i = 0; i < modRoots.size(); ++i) WalkSql(modRoots[i], files);
	std::sort(files.begin(), files.end());
	AtlasTables t;
	for (size_t i = 0; i < files.size(); ++i)
	{
		std::string text;
		if (ReadText(files[i], text)) ParseSqlInserts(text, t);
	}
	MergeAtlasTables(out, t);
}
}  // namespace Vp64UiArt
