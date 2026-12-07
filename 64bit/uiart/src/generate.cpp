// generate.cpp - RunGenerator: open the install and write one store per size into <out>.partial, renamed at the end.
// The candidates are enumerated, loaded and hashed (duplicate keys dropped), made at each size on several threads within a memory
// budget, written to the stores as they are made, and accounted for (the coverage check).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include "c5r/gamefs/gamefiles.h"
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>
#include "vp64_fonts.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <thread>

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

// Memory of the textures in flight: a texture waits until its estimate fits the budget, or until nothing else is in flight.
class MemGate
{
public:
	explicit MemGate(size_t budget) : budget_(budget) {}
	void Acquire(size_t n)
	{
		std::unique_lock<std::mutex> l(m_);
		cv_.wait(l, [&] { return inFlight_ == 0 || used_ + n <= budget_; });
		used_ += n;
		++inFlight_;
		maxInFlight_ = std::max(maxInFlight_, inFlight_);
	}
	void Release(size_t n)
	{
		{
			std::lock_guard<std::mutex> l(m_);
			used_ -= n;
			--inFlight_;
		}
		cv_.notify_all();
	}
	int MaxInFlight() const
	{
		std::lock_guard<std::mutex> l(m_);
		return maxInFlight_;
	}

private:
	mutable std::mutex m_;
	std::condition_variable cv_;
	size_t budget_, used_ = 0;
	int inFlight_ = 0, maxInFlight_ = 0;
};
struct GateHold
{
	MemGate& g;
	size_t n;
	GateHold(MemGate& gate, size_t bytes) : g(gate), n(bytes) { g.Acquire(n); }
	~GateHold() { g.Release(n); }
	GateHold(const GateHold&) = delete;
	GateHold& operator=(const GateHold&) = delete;
};

int KOf(int pct)
{
	return (pct + 99) / 100;
}

// The working memory of one texture of w x h (larger: its larger copy's size, 0 x 0 when none) at every size: the source and its
// bytes, the larger copy twice (straight and premultiplied), per K the K x image with UpscaleCells' largest cell, then the K x copies
// of the check (straight, bytes, premultiplied), and per size the made image with its bytes and the nearest bytes. A mipped original
// (mipped) adds its lower levels and the larger copy's (a third of level 0 each), keeps the 2 x image beside the 3 x one (its levels
// below a 3 x top are made from it), and its made chain is a third more.
size_t Estimate(int w, int h, const std::vector<Cell>& cells, int lw, int lh, const std::vector<int>& sizes, bool mipped)
{
	const size_t px = (size_t)w * h;
	size_t base = px * 20 + (size_t)lw * lh * 32, upscale = 0, made = 0, kept = 0, work = 0;
	if (mipped) base += (px + (size_t)lw * lh) * 16 / 3 + 16;
	bool k3 = false;
	for (size_t i = 0; i < sizes.size(); ++i) k3 = k3 || KOf(sizes[i]) == 3;
	for (int K = 2; K <= 3; ++K)
	{
		bool used = false;
		for (size_t i = 0; i < sizes.size(); ++i) used = used || KOf(sizes[i]) == K;
		if (mipped && K == 2 && k3) used = true;
		if (!used) continue;
		if (mipped) kept += px * K * K * 16;
		size_t peak = 0;
		if (cells.empty())
			peak = UpscalePeakBytes(w, h, K);
		else
			for (size_t c = 0; c < cells.size(); ++c)
			{
				const int cw = std::min(cells[c].x + cells[c].w, w) - std::max(cells[c].x, 0);
				const int ch = std::min(cells[c].y + cells[c].h, h) - std::max(cells[c].y, 0);
				if (cw > 0 && ch > 0) peak = std::max(peak, UpscalePeakBytes(cw, ch, K));
			}
		upscale = std::max(upscale, px * K * K * 16 + std::max(peak, px * K * K * 20));
		work = std::max(work, std::max(peak, px * K * K * 20));
	}
	for (size_t i = 0; i < sizes.size(); ++i)
	{
		const size_t o = (size_t)UiArtFmt::OutSize((uint32_t)w, sizes[i]) * UiArtFmt::OutSize((uint32_t)h, sizes[i]);
		made = std::max(made, mipped ? o * 32 + 64 : o * 24);
	}
	return base + (mipped ? kept + work : upscale) + made;
}

std::string Mb(size_t n)
{
	return Fmt("%.0f", (double)n / (1024.0 * 1024.0));
}

// The process's peak working set and peak committed memory so far, for the log.
std::string PeakMemory()
{
	PROCESS_MEMORY_COUNTERS pmc;
	memset(&pmc, 0, sizeof pmc);
	pmc.cb = sizeof pmc;
	if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return "unknown";
	return Mb(pmc.PeakWorkingSetSize) + " MB working set, " + Mb(pmc.PeakPagefileUsage) + " MB committed";
}

bool SameCells(const std::vector<Cell>& a, const std::vector<Cell>& b)
{
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].w != b[i].w || a[i].h != b[i].h) return false;
	return true;
}

// One line of the per-texture report (spec 5.8).
struct ReportRow
{
	std::string origin, name;
	TexInfo info;
	int tagged = -1;  // -1: not known (the header was not read as a texture to make)
	std::string verdict, reason;
	bool hashed = false;
	uint64_t hash = 0;
	std::vector<std::string> perSize;  // empty: excluded before making
};
typedef std::map<std::pair<std::string, std::string>, ReportRow> Report;  // by (name, origin)

std::string Field(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] == '\t' || s[i] == '\r' || s[i] == '\n') s[i] = ' ';
	return s;
}
// A mipped texture's level methods, run-length from level 0, every run with its count: "upscale x1, area x5, game x1" (spec 5.8).
std::string LevelRuns(const std::vector<std::string>& levels)
{
	std::string s;
	for (size_t i = 0; i < levels.size();)
	{
		size_t j = i;
		while (j < levels.size() && levels[j] == levels[i]) ++j;
		s += (s.empty() ? "" : ", ") + levels[i] + " x" + std::to_string(j - i);
		i = j;
	}
	return s;
}
std::string ReportText(const Report& rep, const std::vector<int>& sizes)
{
	std::string t = "#origin\tname\tformat\tw\th\tmips\ttagged\tverdict\treason\thash";
	// each size column: the method; for a mipped texture made at that size, each level's method from level 0, run-length (Task 20)
	for (size_t i = 0; i < sizes.size(); ++i)
		t += "\t" + std::to_string(sizes[i]) + ": method; mipped: per level from level 0, run-length \"method xN\"";
	t += "\n";
	for (Report::const_iterator it = rep.begin(); it != rep.end(); ++it)
	{
		const ReportRow& r = it->second;
		const bool read = !r.info.format.empty();
		char hash[32];
		snprintf(hash, sizeof hash, "%016llx", (unsigned long long)r.hash);
		t += Field(r.origin) + "\t" + Field(r.name) + "\t" + (read ? Field(r.info.format) : "-") + "\t" +
		     (read ? std::to_string(r.info.w) : "-") + "\t" + (read ? std::to_string(r.info.h) : "-") + "\t" +
		     (read ? std::to_string(r.info.mips) : "-") + "\t" + (r.tagged < 0 ? "-" : std::to_string(r.tagged)) + "\t" + r.verdict + "\t" +
		     Field(r.reason) + "\t" + (r.hashed ? std::string(hash) : "-");
		for (size_t i = 0; i < sizes.size(); ++i) t += "\t" + (i < r.perSize.size() ? Field(r.perSize[i]) : std::string("-"));
		t += "\n";
	}
	return t;
}

int Run(const GenArgs& a, std::string& log, std::string& reportText)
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

	const double t1 = Now();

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
	// spec 5.8 fix 4: the rows every mod's .sql inserts, enabled or not (the database describes only the last configuration played),
	// and, beside a database, the rows of every XML file too (an inactive mod's XML)
	{
		const size_t rows = tables.atlases.size(), fonts = tables.fontFiles.size(), named = tables.files.size();
		ReadAtlasSqlText(modRoots, tables);
		Line(log, "atlas rows from mod SQL: " + std::to_string(tables.atlases.size() - rows) + " added, " +
		              std::to_string(tables.fontFiles.size() - fonts) + " icon fonts added, " +
		              std::to_string(tables.files.size() - named) + " files named without a grid");
		if (tables.source == "db")
		{
			const size_t rows2 = tables.atlases.size(), fonts2 = tables.fontFiles.size();
			AtlasTables xml;
			ReadAtlasXml(files, modRoots, xml);
			MergeAtlasTables(tables, xml);
			Line(log, "atlas rows of the XML files beside the database: " + std::to_string(tables.atlases.size() - rows2) + " added, " +
			              std::to_string(tables.fontFiles.size() - fonts2) + " icon fonts added");
		}
	}

	const double t2 = Now();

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
	// the report's rows, one per seen candidate; the verdicts are filled in at the end
	Report report;
	for (size_t i = 0; i < en.todo.size(); ++i)
	{
		ReportRow& r = report[std::make_pair(en.todo[i].name, en.todo[i].origin)];
		r.name = en.todo[i].name;
		r.origin = en.todo[i].origin;
		r.info = en.todo[i].info;
		r.tagged = en.todo[i].tagged ? 1 : 0;
	}
	for (size_t i = 0; i < en.excluded.size(); ++i)
	{
		ReportRow& r = report[std::make_pair(en.excluded[i].name, en.excluded[i].origin)];
		r.name = en.excluded[i].name;
		r.origin = en.excluded[i].origin;
		r.info = en.excluded[i].info;
	}

	const double t3 = Now();

	// 3b. the package of untagged copies, decided before any size is produced: a tagged candidate that is not the one copied is excluded
	// here, so it never gets a store record (the copy's upload hash is the key of the tagged atlas's art)
	std::unique_ptr<OutputWriter> out;
	try
	{
		out.reset(new OutputWriter(a.out, a.failAfterWrites));
	}
	catch (const OutputError& e)
	{
		throw Fail(kExitOutput, e.what());
	}
	OutputWriter& w = *out;
	{
		std::vector<Candidate> tagged;
		for (size_t i = 0; i < en.todo.size(); ++i)
			if (en.todo[i].tagged) tagged.push_back(en.todo[i]);
		std::vector<Exclusion> notCopied;
		if (!tagged.empty())
		{
			try
			{
				c5r::gamefs::GameFiles resolution;  // what the game resolves with no mods: the pack winners the copies are made from
				if (!OpenDiscovery(resolution, game, std::vector<std::wstring>(), err))
					throw Fail(kExitMissing, "the game install cannot be opened: " + err);
				WritePackage(w, resolution, tagged, notCopied);
				std::vector<Candidate> copied;
				for (size_t i = 0; i < tagged.size(); ++i)
				{
					bool no = false;
					for (size_t k = 0; k < notCopied.size() && !no; ++k) no = notCopied[k].name == tagged[i].name && notCopied[k].origin == tagged[i].origin;
					if (!no) copied.push_back(tagged[i]);
				}
				if (!copied.empty()) CheckPackage(w, files, game, modRoots, copied, notCopied);
				Line(log, "package: " + std::to_string(tagged.size() - notCopied.size()) + " copies, " + std::to_string(notCopied.size()) +
				              " tagged candidates not copied");
			}
			catch (const OutputError& e)
			{
				throw Fail(kExitOutput, e.what());
			}
		}
		else
			Line(log, "package: 0 copies, 0 tagged candidates not copied");
		std::set<std::pair<std::string, std::string> > drop;
		for (size_t i = 0; i < notCopied.size(); ++i) drop.insert(std::make_pair(notCopied[i].name, notCopied[i].origin));
		std::vector<Candidate> keep;
		for (size_t i = 0; i < en.todo.size(); ++i)
			if (!en.todo[i].tagged || !drop.count(std::make_pair(en.todo[i].name, en.todo[i].origin))) keep.push_back(en.todo[i]);
		en.todo.swap(keep);
		en.excluded.insert(en.excluded.end(), notCopied.begin(), notCopied.end());
		if (en.todo.size() + en.excluded.size() != en.seen) throw Fail(kExitBadInput, "coverage: the package decision lost a candidate");
	}

	// 4. each candidate loaded and hashed (the upload bytes the compositor hashes); the same key (hash, size, format) twice keeps the first
	const double t4 = Now();
	std::mutex fsLock;
	const int hw = (int)std::thread::hardware_concurrency();
	const int threads = a.threads > 0 ? a.threads : std::max(hw, 1);
	struct Key
	{
		bool ok = false;
		int w = 0, h = 0;
		uint32_t format = kStoreFormat;
		uint32_t mips = 1;
		uint64_t hash = 0;
		std::string err;
	};
	std::vector<Key> keys(en.todo.size());
	Vp64Fonts::ParallelRun((int)en.todo.size(), threads, [&](int i) {
		const Candidate& c = en.todo[(size_t)i];
		Key& k = keys[(size_t)i];
		Rgba img;
		Original orig;
		if (!LoadCandidate(files, fsLock, c.name, c.candIndex, img, k.err, &orig)) return;
		k.hash = orig.hash;  // the upload rows of 32-bit art, or level 0's blocks of BC art
		k.format = orig.format;
		k.mips = orig.mips;
		k.w = img.w;
		k.h = img.h;
		k.ok = true;
	});
	std::vector<size_t> kept;  // indexes into en.todo
	std::vector<Exclusion> excluded = en.excluded;
	{
		typedef std::pair<std::pair<uint64_t, uint32_t>, std::pair<int, int> > KeyOf;
		std::map<KeyOf, size_t> first;
		for (size_t i = 0; i < en.todo.size(); ++i)
		{
			const Candidate& c = en.todo[i];
			if (!keys[i].ok)
			{
				excluded.push_back(Exclusion{c.name, c.origin, "not loadable (" + keys[i].err + ")", TexInfo()});
				continue;
			}
			const KeyOf key(std::make_pair(keys[i].hash, keys[i].format), std::make_pair(keys[i].w, keys[i].h));
			const std::map<KeyOf, size_t>::const_iterator it = first.find(key);
			if (it == first.end())
			{
				first[key] = i;
				kept.push_back(i);
				continue;
			}
			const Candidate& k = en.todo[it->second];
			if (!SameCells(k.cells, c.cells) || k.larger != c.larger || k.largerSize != c.largerSize)
				Line(log, "duplicate with different cell metadata (its made images can differ): kept " + k.origin + ", dropped " + c.origin);
			if (keys[it->second].mips != keys[i].mips)
				Line(log, "duplicate with a different mip count (" + std::to_string(keys[it->second].mips) + " kept, " + std::to_string(keys[i].mips) +
				              " dropped): kept " + k.origin + ", dropped " + c.origin);
			excluded.push_back(Exclusion{c.name, c.origin, "duplicate", TexInfo()});
		}
	}
	Line(log, "loaded and hashed " + std::to_string(en.todo.size()) + " textures: " + std::to_string(kept.size()) + " distinct, in " +
	              Fmt("%.1f", Now() - t4) + " s");

	// 5. each texture at each size, written as it is made; the textures worked at once stay within the memory budget
	const double t5 = Now();
	std::vector<size_t> cost(kept.size());
	size_t largest = 0;
	for (size_t i = 0; i < kept.size(); ++i)
	{
		const Candidate& c = en.todo[kept[i]];
		const Key& k = keys[kept[i]];
		int lw = 0, lh = 0;
		if (!c.larger.empty() && c.largerSize > 0 && !c.cells.empty() && c.cells[0].w > 0)
			lw = (int)((int64_t)k.w * c.largerSize / c.cells[0].w), lh = (int)((int64_t)k.h * c.largerSize / c.cells[0].w);
		cost[i] = Estimate(k.w, k.h, c.cells, lw, lh, a.sizes, k.mips > 1);
		largest = std::max(largest, cost[i]);
	}
	size_t budget = a.memBudgetForTest;
	if (budget)
		Line(log, "memory budget: " + std::to_string(budget) + " bytes (set for a test)");
	else
	{
		MEMORYSTATUSEX ms;
		ms.dwLength = sizeof ms;
		budget = GlobalMemoryStatusEx(&ms) ? (size_t)(ms.ullAvailPhys / 2) : (size_t)1 << 30;
		Line(log, "memory budget: " + Mb(budget) + " MB (half the available memory)");
	}
	const int effective = std::max(1, std::min(threads, (int)kept.size()));
	Line(log, "threads: " + std::to_string(effective) + " (asked " + std::to_string(a.threads) + ", hardware " + std::to_string(hw) +
	              "); largest texture estimate " + Mb(largest) + " MB");
	std::vector<TextureResult> outcomes(kept.size());
	MemGate gate(budget);
	int maxInFlight = 0;
	try
	{
		StoreWriter store(w, a.sizes);
		Vp64Fonts::ParallelRun((int)kept.size(), effective, [&](int i) {
			const size_t t = kept[(size_t)i];
			GateHold hold(gate, cost[(size_t)i]);
			MakeTexture(files, fsLock, en.todo[t], keys[t].w, keys[t].h, keys[t].hash, a.sizes, store, outcomes[(size_t)i],
			            keys[t].format);
		});
		maxInFlight = gate.MaxInFlight();
		const double t6 = Now();
		store.Finish();

		// 6. the accounting, in index order: a texture made at any size is made; one made at none is excluded with its first reason
		std::map<std::pair<int, std::string>, size_t> madeHow, notMade, levelHow;
		std::map<int, size_t> mippedMade;
		size_t made = 0;
		for (size_t i = 0; i < kept.size(); ++i)
		{
			const TextureResult& oc = outcomes[i];
			for (size_t n = 0; n < oc.notes.size(); ++n) Line(log, oc.notes[n]);
			bool any = false;
			for (size_t si = 0; si < a.sizes.size(); ++si)
			{
				++(oc.made[si] ? madeHow : notMade)[std::make_pair(a.sizes[si], oc.how[si])];
				any = any || oc.made[si];
				if (oc.made[si] && oc.mips > 1)
				{
					++mippedMade[a.sizes[si]];
					for (size_t l = 0; l < oc.levels[si].size(); ++l) ++levelHow[std::make_pair(a.sizes[si], oc.levels[si][l])];
				}
			}
			if (any)
				++made;
			else
			{
				const Candidate& c = en.todo[kept[i]];
				excluded.push_back(Exclusion{c.name, c.origin, oc.how.empty() ? std::string("no size") : oc.how[0], TexInfo()});
			}
		}
		Line(log, "made " + std::to_string(made) + " textures in " + Fmt("%.1f", Now() - t5) + " s, at most " + std::to_string(maxInFlight) +
		              " textures at once");
		for (std::map<std::pair<int, std::string>, size_t>::const_iterator it = madeHow.begin(); it != madeHow.end(); ++it)
			Line(log, "  at " + std::to_string(it->first.first) + ": made, " + it->first.second + ": " + std::to_string(it->second));
		for (std::map<std::pair<int, std::string>, size_t>::const_iterator it = notMade.begin(); it != notMade.end(); ++it)
			Line(log, "  at " + std::to_string(it->first.first) + ": not made, " + it->first.second + ": " + std::to_string(it->second));
		// the mipped textures made at each size and the method of their levels (spec 5.8 fix 3)
		for (size_t si = 0; si < a.sizes.size(); ++si)
		{
			const int pct = a.sizes[si];
			std::string l = "  at " + std::to_string(pct) + ": mipped made: " + std::to_string(mippedMade[pct]) + ", levels:";
			const char* methods[4] = {"area", "game", "game larger", "upscale"};
			for (int m = 0; m < 4; ++m) l += std::string(m ? ", " : " ") + methods[m] + " " + std::to_string(levelHow[std::make_pair(pct, std::string(methods[m]))]);
			Line(log, l);
		}
		// each store on disk (Task 22): the files of each codec, the bytes stored against the raw levels they hold, and the checks
		for (size_t si = 0; si < a.sizes.size(); ++si)
		{
			const StoreWriter::Stats st = store.StatsOf(a.sizes[si]);
			Line(log, "  store " + std::to_string(a.sizes[si]) + ": " + std::to_string(store.Count(a.sizes[si])) + " images; codec 1: " +
			              std::to_string(st.codec1) + ", codec 0: " + std::to_string(st.codec0) + "; stored " + Mb(st.stored) + " MB of " +
			              Mb(st.raw) + " MB raw (" + Fmt("%.2f", st.stored ? (double)st.raw / (double)st.stored : 0.0) + "x)");
		}
		const std::vector<std::string> storeNotes = store.Notes();
		for (size_t i = 0; i < storeNotes.size(); ++i) Line(log, "  " + storeNotes[i]);
		Line(log, "store check failures: " + std::to_string(store.CheckFailures()));
		std::map<std::string, size_t> why;
		for (size_t i = 0; i < excluded.size(); ++i) ++why[excluded[i].reason];
		Line(log, "coverage: " + std::to_string(en.seen) + " seen, " + std::to_string(made) + " made, " + std::to_string(excluded.size()) +
		              " excluded");
		for (std::map<std::string, size_t>::const_iterator it = why.begin(); it != why.end(); ++it)
			Line(log, "  excluded, " + it->first + ": " + std::to_string(it->second));
		if (made + excluded.size() != en.seen)
			throw Fail(kExitBadInput, "coverage: " + std::to_string(en.seen > made + excluded.size() ? en.seen - made - excluded.size()
			                                                                                           : made + excluded.size() - en.seen) +
			                              " candidates unaccounted after making");

		// the report: hashes, each size's how, the verdicts as counted above
		for (size_t i = 0; i < en.todo.size(); ++i)
			if (keys[i].ok)
			{
				ReportRow& r = report[std::make_pair(en.todo[i].name, en.todo[i].origin)];
				r.hashed = true;
				r.hash = keys[i].hash;
			}
		for (size_t i = 0; i < kept.size(); ++i)
		{
			const Candidate& c = en.todo[kept[i]];
			ReportRow& r = report[std::make_pair(c.name, c.origin)];
			r.verdict = "made";
			for (size_t si = 0; si < a.sizes.size(); ++si)
			{
				const TextureResult& oc = outcomes[i];
				const std::string how = si < oc.how.size() ? oc.how[si] : std::string("no size");
				const bool madeHere = si < oc.made.size() && oc.made[si];
				if (madeHere && oc.mips > 1 && si < oc.levels.size() && !oc.levels[si].empty())
					r.perSize.push_back(LevelRuns(oc.levels[si]));  // each level's method (spec 5.8)
				else
					r.perSize.push_back(madeHere ? how : "not made: " + how);
			}
		}
		for (size_t i = 0; i < excluded.size(); ++i)
		{
			ReportRow& r = report[std::make_pair(excluded[i].name, excluded[i].origin)];
			r.verdict = "excluded";
			r.reason = excluded[i].reason;
		}
		reportText = ReportText(report, a.sizes);
		if (report.size() != en.seen)  // two candidates with the same name and origin: not expected
			Line(log, "report: " + std::to_string(report.size()) + " rows for " + std::to_string(en.seen) + " seen candidates");

		w.Commit();
		const double t7 = Now();
		Line(log, "wrote " + std::to_string(w.ListedCount()) + " files and files.txt; total " + Fmt("%.1f", t7 - t0) + " s");
		Line(log, "stage times: open " + Fmt("%.1f", t1 - t0) + " s, tables " + Fmt("%.1f", t2 - t1) + " s, candidates " + Fmt("%.1f", t3 - t2) +
		              " s, package " + Fmt("%.1f", t4 - t3) + " s, load and hash " + Fmt("%.1f", t5 - t4) + " s, make " + Fmt("%.1f", t6 - t5) +
		              " s, index and files.txt " + Fmt("%.1f", t7 - t6) + " s");
		Line(log, "peak memory: " + PeakMemory());
	}
	catch (const OutputError& e)
	{
		throw Fail(kExitOutput, e.what());
	}
	return kExitOk;
}

int RunCore(const GenArgs& a, std::string& log, std::string& reportText)
{
	log.clear();
	try
	{
		return Run(a, log, reportText);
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

// The report's path: <log without its extension>.tsv, or <log>.tsv when the log itself ends in .tsv.
std::wstring ReportPath(const std::wstring& logFile)
{
	const size_t slash = logFile.find_last_of(L"\\/");
	const size_t dot = logFile.find_last_of(L'.');
	std::wstring stem = (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash + 1)) ? logFile.substr(0, dot) : logFile;
	if (_wcsicmp((stem + L".tsv").c_str(), logFile.c_str()) == 0) stem = logFile;
	return stem + L".tsv";
}

// Writes text to path through <path>.partial and a rename; false (nothing left behind) on any failure.
bool WriteReplacing(const std::wstring& path, const std::string& text)
{
	const std::wstring part = path + L".partial";
	FILE* f = _wfopen(part.c_str(), L"wb");
	if (!f) return false;
	bool ok = text.empty() || fwrite(text.data(), 1, text.size(), f) == text.size();
	ok = fclose(f) == 0 && ok;
	ok = ok && MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	if (!ok) DeleteFileW(part.c_str());
	return ok;
}
}  // namespace

int RunGenerator(const GenArgs& a, std::string& log)
{
	std::string reportText;
	const int rc = RunCore(a, log, reportText);
	if (!a.logFile.empty())
	{
		// the per-texture report (best effort, like the log): this run's, or none
		const std::wstring rp = ReportPath(a.logFile);
		DeleteFileW((rp + L".partial").c_str());
		if (rc == kExitOk)
		{
			const size_t rows = (size_t)std::count(reportText.begin(), reportText.end(), '\n');
			if (WriteReplacing(rp, reportText))
				Line(log, "report: " + c5r::gamefs::toUtf8(rp) + " (" + std::to_string(rows > 0 ? rows - 1 : 0) + " candidates)");
			else
				Line(log, "report: cannot write " + c5r::gamefs::toUtf8(rp));
		}
		else
			DeleteFileW(rp.c_str());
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
