// args.cpp - the command line of vp64uiart.exe.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
std::string Narrow(const std::wstring& w)
{
	std::string s;
	for (size_t i = 0; i < w.size(); ++i) s.push_back(w[i] < 128 ? (char)w[i] : '?');
	return s;
}

// A whole number of 1 to 4 digits, no sign.
bool Number(const std::wstring& v, int& n)
{
	if (v.empty() || v.size() > 4) return false;
	n = 0;
	for (size_t c = 0; c < v.size(); ++c)
	{
		if (v[c] < L'0' || v[c] > L'9') return false;
		n = n * 10 + (v[c] - L'0');
	}
	return true;
}

bool Sizes(const std::wstring& v, std::vector<int>& out, std::string& err)
{
	size_t pos = 0;
	for (;;)
	{
		const size_t comma = v.find(L',', pos);
		const std::wstring tok = v.substr(pos, comma == std::wstring::npos ? std::wstring::npos : comma - pos);
		int n = 0;
		if (!Number(tok, n) || !UiArtFmt::IsSize(n))
			return err = "--sizes takes a comma-separated list of 125, 150, 200, 250, 300; not \"" + Narrow(tok) + "\"", false;
		if (std::find(out.begin(), out.end(), n) != out.end()) return err = "--sizes names " + std::to_string(n) + " twice", false;
		out.push_back(n);
		if (comma == std::wstring::npos) return true;
		pos = comma + 1;
	}
}
}  // namespace

bool ParseCommandLine(int argc, wchar_t** argv, GenArgs& a, std::string& err)
{
	static const wchar_t* const kNames[] = {L"--game", L"--out", L"--sizes", L"--mods", L"--db", L"--threads", L"--log"};
	bool seen[7] = {};
	GenArgs r;
	for (int i = 1; i < argc; ++i)
	{
		const std::wstring k = argv[i];
		int which = -1;
		for (int j = 0; j < 7; ++j)
			if (k == kNames[j]) which = j;
		if (which < 0) return err = "unknown argument: " + Narrow(k), false;
		if (i + 1 >= argc) return err = Narrow(k) + " needs a value", false;
		const std::wstring v = argv[++i];
		if (seen[which]) return err = Narrow(k) + " given twice", false;
		seen[which] = true;
		switch (which)
		{
		case 2:
			if (!Sizes(v, r.sizes, err)) return false;
			break;
		case 5:
			if (!Number(v, r.threads)) return err = "--threads needs a whole number from 0 to 9999", false;
			break;
		default:
		{
			if (v.empty()) return err = Narrow(k) + " needs a non-empty name", false;
			std::wstring& dst = which == 0 ? r.game : which == 1 ? r.out : which == 3 ? r.mods : which == 4 ? r.db : r.logFile;
			dst = v;
		}
		}
	}
	if (!seen[0] || !seen[1] || !seen[2]) return err = "--game, --out and --sizes are required", false;
	a = r;
	return true;
}
}  // namespace Vp64UiArt
