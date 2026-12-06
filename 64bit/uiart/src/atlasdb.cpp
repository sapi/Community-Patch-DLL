// atlasdb.cpp - the icon atlas and icon font tables (spec 5.2): from the game's database, else from the install's and mods' XML.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "c5r/gamefs/gamefiles.h"
#include "../../deps/sqlite/sqlite3.h"
#include <stdlib.h>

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
				if (r.file.empty() || !Int(Child(doc, a, b, "IconSize"), r.iconSize)) return;
				if (!Int(Child(doc, a, b, "IconsPerRow"), r.perRow)) r.perRow = 0;
				if (!Int(Child(doc, a, b, "IconsPerColumn"), r.perCol)) r.perCol = 0;
				t.atlases.push_back(r);
			});
		if (doc.find("<IconFontTextures") != std::string::npos)
			Rows(doc, "IconFontTextures", [&](size_t a, size_t b) {
				const std::string f = Child(doc, a, b, "IconFontTextureFile");
				if (!f.empty()) t.fontFiles.push_back(f);
			});
	});
	out = t;
}
}  // namespace Vp64UiArt
