// ggxml.cpp - the small XML subset of the game's .ggxml font descriptions. SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <string.h>

namespace Vp64Fonts
{
namespace
{
typedef std::vector<std::pair<std::string, std::string> > Attrs;

void AppendUtf8(std::string& s, unsigned long cp)
{
	if (cp < 0x80)
		s += (char)cp;
	else if (cp < 0x800)
		s += (char)(0xC0 | (cp >> 6)), s += (char)(0x80 | (cp & 0x3F));
	else if (cp < 0x10000)
		s += (char)(0xE0 | (cp >> 12)), s += (char)(0x80 | ((cp >> 6) & 0x3F)), s += (char)(0x80 | (cp & 0x3F));
	else
		s += (char)(0xF0 | (cp >> 18)), s += (char)(0x80 | ((cp >> 12) & 0x3F)), s += (char)(0x80 | ((cp >> 6) & 0x3F)),
			s += (char)(0x80 | (cp & 0x3F));
}

bool Decode(const std::string& raw, std::string& out, std::string& err)
{
	out.clear();
	for (size_t i = 0; i < raw.size(); ++i)
	{
		if (raw[i] != '&')
		{
			out += raw[i];
			continue;
		}
		const size_t semi = raw.find(';', i);
		if (semi == std::string::npos || semi - i > 12)
		{
			err = "an entity has no ending ';'";
			return false;
		}
		const std::string e = raw.substr(i + 1, semi - i - 1);
		if (e == "amp") out += '&';
		else if (e == "lt") out += '<';
		else if (e == "gt") out += '>';
		else if (e == "quot") out += '"';
		else if (e == "apos") out += '\'';
		else if (e.size() >= 2 && e[0] == '#')
		{
			const bool hex = e[1] == 'x';
			const std::string digits = e.substr(hex ? 2 : 1);
			if (digits.empty())
			{
				err = "an empty numeric entity";
				return false;
			}
			unsigned long cp = 0;
			for (size_t k = 0; k < digits.size(); ++k)
			{
				const char c = digits[k];
				int dv = -1;
				if (c >= '0' && c <= '9') dv = c - '0';
				else if (hex && c >= 'a' && c <= 'f') dv = c - 'a' + 10;
				else if (hex && c >= 'A' && c <= 'F') dv = c - 'A' + 10;
				if (dv < 0)
				{
					err = "a bad numeric entity";
					return false;
				}
				cp = cp * (hex ? 16 : 10) + (unsigned long)dv;
				if (cp > 0x10FFFF)
				{
					err = "a numeric entity beyond U+10FFFF";
					return false;
				}
			}
			AppendUtf8(out, cp);
		}
		else
		{
			err = "unknown entity '&" + e + ";'";
			return false;
		}
		i = semi;
	}
	return true;
}

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool IsNameChar(char c) { return !IsSpace(c) && c != '=' && c != '>' && c != '/' && c != '<' && c != '"' && c != '\'' && c != '\0'; }

const std::string* Find(const Attrs& a, const char* key)
{
	for (size_t i = a.size(); i-- > 0;)  // the last duplicate wins
		if (a[i].first == key) return &a[i].second;
	return NULL;
}

bool ToInt(const std::string& s, int& v)
{
	size_t b = 0, e = s.size();
	while (b < e && IsSpace(s[b])) ++b;
	while (e > b && IsSpace(s[e - 1])) --e;
	if (b == e) return false;
	const std::string t = s.substr(b, e - b);
	char* end = NULL;
	const long long x = _strtoi64(t.c_str(), &end, 10);
	if (*end != 0 || x < INT_MIN || x > INT_MAX) return false;
	// strtoll accepts leading whitespace-free signs and digits only here; reject "0x" forms by the end check above.
	v = (int)x;
	return true;
}

bool ToDouble(const std::string& s, double& v)
{
	const char* p = s.c_str();
	char* end = NULL;
	const double x = strtod(p, &end);
	if (end == p) return false;
	while (IsSpace(*end)) ++end;
	if (*end != 0 || !(x > -1e9 && x < 1e9)) return false;
	v = x;
	return true;
}

// A required integer attribute (or an optional one when def is given).
bool IntAttr(const Attrs& a, const char* key, bool required, int& v, std::string& err)
{
	const std::string* s = Find(a, key);
	if (!s)
	{
		if (required)
		{
			err = std::string("a <glyph> has no '") + key + "' attribute";
			return false;
		}
		return true;
	}
	if (!ToInt(*s, v))
	{
		err = std::string("attribute '") + key + "' is not a whole number";
		return false;
	}
	return true;
}
}  // namespace

bool ParseGgxml(const std::wstring& path, Font& out, std::string& err)
{
	out = Font();
	FILE* f = _wfopen(path.c_str(), L"rb");
	if (!f)
	{
		err = "cannot open the .ggxml file";
		return false;
	}
	std::string d;
	char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.append(buf, n);
	const bool readErr = ferror(f) != 0;
	fclose(f);
	if (readErr)
	{
		err = "cannot read the .ggxml file";
		return false;
	}
	size_t p = 0;
	if (d.size() >= 3 && (unsigned char)d[0] == 0xEF && (unsigned char)d[1] == 0xBB && (unsigned char)d[2] == 0xBF) p = 3;
	Font font;
	std::vector<std::string> stack;
	bool sawTextures = false, haveRoot = false, rootClosed = false;
	while (true)
	{
		const size_t lt = d.find('<', p);
		if (lt == std::string::npos) break;
		p = lt;
		if (d.compare(p, 4, "<!--") == 0)
		{
			const size_t e = d.find("-->", p + 4);
			if (e == std::string::npos)
			{
				err = "truncated: a comment is not closed";
				return false;
			}
			p = e + 3;
			continue;
		}
		if (d.compare(p, 9, "<![CDATA[") == 0)
		{
			const size_t e = d.find("]]>", p + 9);
			if (e == std::string::npos)
			{
				err = "truncated: a CDATA section is not closed";
				return false;
			}
			p = e + 3;
			continue;
		}
		if (d.compare(p, 2, "<?") == 0)
		{
			const size_t e = d.find("?>", p + 2);
			if (e == std::string::npos)
			{
				err = "truncated: a declaration is not closed";
				return false;
			}
			p = e + 2;
			continue;
		}
		if (d.compare(p, 2, "<!") == 0)  // DOCTYPE and the like
		{
			const size_t e = d.find('>', p + 2);
			if (e == std::string::npos)
			{
				err = "truncated: a declaration is not closed";
				return false;
			}
			p = e + 1;
			continue;
		}
		++p;
		if (p < d.size() && d[p] == '/')  // end tag
		{
			++p;
			size_t q = p;
			while (q < d.size() && IsNameChar(d[q])) ++q;
			const std::string name = d.substr(p, q - p);
			while (q < d.size() && IsSpace(d[q])) ++q;
			if (q >= d.size())
			{
				err = "truncated: an end tag is not closed";
				return false;
			}
			if (d[q] != '>')
			{
				err = "malformed end tag </" + name + ">";
				return false;
			}
			if (stack.empty() || stack.back() != name)
			{
				err = "end tag </" + name + "> does not match the open element";
				return false;
			}
			stack.pop_back();
			if (stack.empty()) rootClosed = true;
			p = q + 1;
			continue;
		}
		size_t q = p;
		while (q < d.size() && IsNameChar(d[q])) ++q;
		const std::string name = d.substr(p, q - p);
		if (name.empty())
		{
			err = q >= d.size() ? "truncated: a tag has no name" : "a tag has no name";
			return false;
		}
		Attrs attrs;
		bool selfClose = false, closed = false;
		while (q < d.size())
		{
			while (q < d.size() && IsSpace(d[q])) ++q;
			if (q >= d.size()) break;
			if (d[q] == '>')
			{
				++q;
				closed = true;
				break;
			}
			if (d[q] == '/')
			{
				if (q + 1 < d.size() && d[q + 1] == '>')
				{
					selfClose = closed = true;
					q += 2;
					break;
				}
				if (q + 1 >= d.size()) break;
				err = "a stray '/' inside <" + name + ">";
				return false;
			}
			size_t k = q;
			while (k < d.size() && IsNameChar(d[k])) ++k;
			if (k == q)
			{
				err = "malformed attribute in <" + name + ">";
				return false;
			}
			const std::string key = d.substr(q, k - q);
			q = k;
			while (q < d.size() && IsSpace(d[q])) ++q;
			if (q >= d.size()) break;
			if (d[q] != '=')
			{
				err = "attribute '" + key + "' has no value";
				return false;
			}
			++q;
			while (q < d.size() && IsSpace(d[q])) ++q;
			if (q >= d.size()) break;
			const char quote = d[q];
			if (quote != '"' && quote != '\'')
			{
				err = "attribute '" + key + "' is not quoted";
				return false;
			}
			const size_t e = d.find(quote, q + 1);
			if (e == std::string::npos) break;  // truncated inside a value
			std::string val;
			if (!Decode(d.substr(q + 1, e - q - 1), val, err)) return false;
			attrs.push_back(std::make_pair(key, val));
			q = e + 1;
		}
		if (!closed)
		{
			err = "truncated: <" + name + "> is not closed";
			return false;
		}
		p = q;
		if (stack.empty() && haveRoot)
		{
			err = "more than one root element";
			return false;
		}
		const std::string parent = stack.empty() ? std::string() : stack.back();
		if (name == "textures")
		{
			sawTextures = true;
			const std::string* w = Find(attrs, "width");
			const std::string* h = Find(attrs, "height");
			if (!w || !h)
			{
				err = "<textures> has no width/height";
				return false;
			}
			if (!ToInt(*w, font.texW) || !ToInt(*h, font.texH) || font.texW <= 0 || font.texH <= 0)
			{
				err = "<textures> width/height is not a positive whole number";
				return false;
			}
		}
		else if (name == "texture" && parent == "textures")
		{
			const std::string* nm = Find(attrs, "name");
			const std::string* src = Find(attrs, "src");
			if (!src)
			{
				err = "a <texture> has no src";
				return false;
			}
			font.textures.push_back(std::make_pair(nm ? *nm : std::string(), *src));
		}
		else if (name == "glyph" && parent == "glyphs")
		{
			Glyph g;
			if (!IntAttr(attrs, "ch", true, g.ch, err) || !IntAttr(attrs, "u", true, g.u, err) ||
				!IntAttr(attrs, "v", true, g.v, err) || !IntAttr(attrs, "width", true, g.width, err) ||
				!IntAttr(attrs, "height", true, g.height, err) || !IntAttr(attrs, "a", false, g.a, err) ||
				!IntAttr(attrs, "b", false, g.b, err) || !IntAttr(attrs, "c", false, g.c, err) ||
				!IntAttr(attrs, "originx", false, g.originx, err) || !IntAttr(attrs, "originy", false, g.originy, err))
				return false;
			font.glyphs.push_back(g);
		}
		else if (name == "metainfo" && parent == "toolonly")
		{
			const std::string* pt = Find(attrs, "pt");
			if (pt && !ToDouble(*pt, font.pt))
			{
				err = "metainfo pt is not a number";
				return false;
			}
		}
		haveRoot = true;
		if (!selfClose) stack.push_back(name);
		else if (stack.empty()) rootClosed = true;
	}
	if (!stack.empty())
	{
		err = "truncated: <" + stack.back() + "> is never closed";
		return false;
	}
	if (!haveRoot || !rootClosed)
	{
		err = "no root element";
		return false;
	}
	if (font.glyphs.empty())
	{
		err = "no <glyph> records inside <glyphs>";
		return false;
	}
	if (!sawTextures)
	{
		err = "no <textures> element (width/height missing)";
		return false;
	}
	out = font;
	return true;
}
}  // namespace Vp64Fonts
