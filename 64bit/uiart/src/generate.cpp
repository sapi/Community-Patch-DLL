// generate.cpp - RunGenerator: open the install and write one store per size into <out>.partial, renamed at the end.
// The candidates are enumerated and accounted for (the coverage check); every store is still empty: later tasks fill in the upscaling
// and the package.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include "c5r/gamefs/gamefiles.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <exception>
#include <map>
#include <new>

namespace Vp64UiArt
{
namespace
{
// An input or output problem: the exit code and one line naming it.
struct Fail
{
	int code;
	std::string msg;
	Fail(int c, const std::string& m) : code(c), msg(m) {}
};

double Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void Line(std::string& log, const std::string& s)
{
	log += s;
	log += "\n";
}
std::string Fmt(const char* f, double a)
{
	char b[64];
	snprintf(b, sizeof b, f, a);
	return b;
}

std::vector<uint8_t> EmptyIndex(int pct)
{
	UiArtFmt::IndexHeader h;
	memset(&h, 0, sizeof h);
	memcpy(h.magic, UiArtFmt::kIndexMagic, 8);
	h.version = UiArtFmt::kVersion;
	h.pct = (uint32_t)pct;
	h.count = 0;
	std::vector<uint8_t> b(sizeof h);
	memcpy(&b[0], &h, sizeof h);
	return b;
}

int Run(const GenArgs& a, std::string& log)
{
	const double t0 = Now();
	if (a.game.empty() || a.out.empty() || a.threads < 0 || a.sizes.empty()) return kExitUsage;
	for (size_t i = 0; i < a.sizes.size(); ++i)
		if (!UiArtFmt::IsSize(a.sizes[i])) return kExitUsage;

	// 1. the install and every mod (discovery: every candidate of every name)
	std::wstring game = a.game;
	while (game.size() > 1 && (game[game.size() - 1] == L'\\' || game[game.size() - 1] == L'/')) game.erase(game.size() - 1);
	if (!a.mods.empty())
	{
		const DWORD at = GetFileAttributesW(a.mods.c_str());
		if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY))
			throw Fail(kExitMissing, "the mods folder cannot be found: " + c5r::gamefs::toUtf8(a.mods));
	}
	const std::vector<std::wstring> modRoots = ModRoots(a.mods);
	c5r::gamefs::GameFiles files;
	std::string err;
	if (!OpenDiscovery(files, game, modRoots, err)) throw Fail(kExitMissing, "the game install cannot be opened: " + err);
	Line(log, "opened the install and " + std::to_string(modRoots.size()) + " mod folders: " + std::to_string(files.fileCount()) +
	              " names in " + Fmt("%.1f", Now() - t0) + " s");

	// 2. the icon atlas and icon font tables
	AtlasTables tables;
	if (!a.db.empty() && GetFileAttributesW(a.db.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		if (!ReadAtlasDb(a.db, tables, err)) throw Fail(kExitBadInput, err);
		Line(log, "atlas tables: from the database (" + std::to_string(tables.atlases.size()) + " atlas rows, " +
		              std::to_string(tables.fontFiles.size()) + " icon fonts)");
	}
	else
	{
		ReadAtlasXml(files, modRoots, tables);
		Line(log, "atlas tables: from XML (no database)");
		Line(log, "  " + std::to_string(tables.atlases.size()) + " atlas rows, " + std::to_string(tables.fontFiles.size()) + " icon fonts");
	}

	// 3. the candidates, and the coverage check: each is to be made or excluded with a reason
	Enumeration en = Enumerate(files, modRoots, tables);
	if (a.dropCandidateForTest == 1)
	{
		if (!en.todo.empty())
			en.todo.pop_back();
		else if (!en.excluded.empty())
			en.excluded.pop_back();
	}
	Line(log, "candidates: " + std::to_string(en.seen) + " seen, " + std::to_string(en.todo.size()) + " to make, " +
	              std::to_string(en.excluded.size()) + " excluded");
	std::map<std::string, size_t> reasons;
	for (size_t i = 0; i < en.excluded.size(); ++i) ++reasons[en.excluded[i].reason];
	for (std::map<std::string, size_t>::const_iterator it = reasons.begin(); it != reasons.end(); ++it)
		Line(log, "  excluded, " + it->first + ": " + std::to_string(it->second));
	const size_t accounted = en.todo.size() + en.excluded.size();
	if (accounted != en.seen)
		throw Fail(kExitBadInput, "coverage: " + std::to_string(en.seen > accounted ? en.seen - accounted : accounted - en.seen) +
		                              " candidates unaccounted");

	// 4. the output
	try
	{
		OutputWriter w(a.out, a.failAfterWrites);
		for (size_t i = 0; i < a.sizes.size(); ++i)
			w.File("ui-art/" + std::to_string(a.sizes[i]) + "/index.bin", EmptyIndex(a.sizes[i]));
		w.Commit();
		Line(log, "wrote " + std::to_string(w.ListedCount()) + " files and files.txt; total " + Fmt("%.1f", Now() - t0) + " s");
	}
	catch (const OutputError& e)
	{
		throw Fail(kExitOutput, e.what());
	}
	return kExitOk;
}

int RunCore(const GenArgs& a, std::string& log)
{
	log.clear();
	try
	{
		return Run(a, log);
	}
	catch (const Fail& f)
	{
		Line(log, "error: " + f.msg);
		return f.code;
	}
	catch (const std::bad_alloc&)
	{
		Line(log, "error: out of memory");
		return kExitBadInput;
	}
	catch (const std::exception& e)
	{
		Line(log, std::string("error: ") + e.what());
		return kExitBadInput;
	}
}
}  // namespace

int RunGenerator(const GenArgs& a, std::string& log)
{
	const int rc = RunCore(a, log);
	if (!a.logFile.empty())
	{
		// best effort: the exit code and the output are already settled
		FILE* f = _wfopen(a.logFile.c_str(), L"wb");
		if (f)
		{
			fwrite(log.data(), 1, log.size(), f);
			fclose(f);
		}
	}
	return rc;
}
}  // namespace Vp64UiArt
