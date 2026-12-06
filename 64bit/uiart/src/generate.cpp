// generate.cpp - RunGenerator: open the install and write one store per size into <out>.partial, renamed at the end.
// The candidates are enumerated, loaded and hashed (duplicate keys dropped), made at each size on several threads within a memory
// budget, written to the stores as they are made, and accounted for (the coverage check).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include "c5r/gamefs/gamefiles.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "vp64_fonts.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <map>
#include <mutex>
#include <new>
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

std::string Lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	return s;
}

// Candidate cand of name as the game draws it. A tile-tagged file takes the -index.dds beside it (the index candidate from the same
// pack or folder), else the active index. Reads go through lock (the file system is not thread safe).
bool LoadCandidate(const c5r::gamefs::GameFiles& fs, std::mutex& lock, const std::string& name, size_t cand, Rgba& img, std::string& err)
{
	std::vector<uint8_t> b, ib;
	bool haveIndex = false;
	{
		std::lock_guard<std::mutex> g(lock);
		const c5r::Status st = fs.readCandidate(name, cand, b);
		if (!st.ok()) return err = st.str(), false;
		if (Vp64Fonts::BlockTag(b) > 0 && name.size() > 4)
		{
			const std::string idx = name.substr(0, name.size() - 4) + "-index.dds";
			const std::vector<c5r::gamefs::GameFiles::Candidate> cs = fs.candidates(name), is = fs.candidates(idx);
			size_t pick = 0;
			if (cand < cs.size())
			{
				const std::string o = Lower(cs[cand].origin);
				if (o.size() >= name.size() && o.compare(o.size() - name.size(), name.size(), name) == 0)
				{
					const std::string want = o.substr(0, o.size() - name.size()) + idx;
					for (size_t i = 0; i < is.size(); ++i)
						if (Lower(is[i].origin) == want) pick = i;
				}
			}
			haveIndex = !is.empty() && fs.readCandidate(idx, pick, ib).ok();
		}
	}
	return LoadUiTexture(b, haveIndex ? &ib : NULL, img, err);
}

// What one texture's making came to at each size (index order of the sizes).
struct Outcome
{
	std::vector<std::string> how;  // the Made how when made, else the exclusion reason
	std::vector<char> made;
	std::vector<std::string> notes;  // log lines
};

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

const int kMaxSide = 16384;  // D3D11

int KOf(int pct)
{
	return (pct + 99) / 100;
}

// The working memory of one texture of w x h (larger: its larger copy's size, 0 x 0 when none) at every size: the source and its
// bytes, the larger copy twice (straight and premultiplied), per K the K x image with UpscaleCells' largest cell, then the K x copies
// of the check (straight, bytes, premultiplied), and per size the made image with its bytes and the nearest bytes.
size_t Estimate(int w, int h, const std::vector<Cell>& cells, int lw, int lh, const std::vector<int>& sizes)
{
	const size_t px = (size_t)w * h;
	size_t base = px * 20 + (size_t)lw * lh * 32, upscale = 0, made = 0;
	for (int K = 2; K <= 3; ++K)
	{
		bool used = false;
		for (size_t i = 0; i < sizes.size(); ++i) used = used || KOf(sizes[i]) == K;
		if (!used) continue;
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
	}
	for (size_t i = 0; i < sizes.size(); ++i)
	{
		const size_t o = (size_t)UiArtFmt::OutSize((uint32_t)w, sizes[i]) * UiArtFmt::OutSize((uint32_t)h, sizes[i]);
		made = std::max(made, o * 24);
	}
	return base + upscale + made;
}

std::string Mb(size_t n)
{
	return Fmt("%.0f", (double)n / (1024.0 * 1024.0));
}

bool SameCells(const std::vector<Cell>& a, const std::vector<Cell>& b)
{
	if (a.size() != b.size()) return false;
	for (size_t i = 0; i < a.size(); ++i)
		if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].w != b[i].w || a[i].h != b[i].h) return false;
	return true;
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

	// 4. each candidate loaded and hashed (the upload bytes the compositor hashes); the same key twice keeps the first
	const double t4 = Now();
	std::mutex fsLock;
	const int hw = (int)std::thread::hardware_concurrency();
	const int threads = a.threads > 0 ? a.threads : std::max(hw, 1);
	struct Key
	{
		bool ok = false;
		int w = 0, h = 0;
		uint64_t hash = 0;
		std::string err;
	};
	std::vector<Key> keys(en.todo.size());
	Vp64Fonts::ParallelRun((int)en.todo.size(), threads, [&](int i) {
		const Candidate& c = en.todo[(size_t)i];
		Key& k = keys[(size_t)i];
		Rgba img;
		if (!LoadCandidate(files, fsLock, c.name, c.candIndex, img, k.err)) return;
		const std::vector<uint8_t> b = UploadBytes(img);
		k.hash = UiArtFmt::HashRows(b.data(), (uint32_t)img.w * 4, (uint32_t)img.w, (uint32_t)img.h);
		k.w = img.w;
		k.h = img.h;
		k.ok = true;
	});
	std::vector<size_t> kept;  // indexes into en.todo
	std::vector<Exclusion> excluded = en.excluded;
	{
		std::map<std::pair<uint64_t, std::pair<int, int> >, size_t> first;
		for (size_t i = 0; i < en.todo.size(); ++i)
		{
			const Candidate& c = en.todo[i];
			if (!keys[i].ok)
			{
				excluded.push_back(Exclusion{c.name, c.origin, "not loadable (" + keys[i].err + ")"});
				continue;
			}
			const std::pair<uint64_t, std::pair<int, int> > key(keys[i].hash, std::make_pair(keys[i].w, keys[i].h));
			const std::map<std::pair<uint64_t, std::pair<int, int> >, size_t>::const_iterator it = first.find(key);
			if (it == first.end())
			{
				first[key] = i;
				kept.push_back(i);
				continue;
			}
			const Candidate& k = en.todo[it->second];
			if (!SameCells(k.cells, c.cells) || k.larger != c.larger || k.largerSize != c.largerSize)
				Line(log, "duplicate with different cell metadata (its made images can differ): kept " + k.origin + ", dropped " + c.origin);
			excluded.push_back(Exclusion{c.name, c.origin, "duplicate"});
		}
	}
	Line(log, "loaded and hashed " + std::to_string(en.todo.size()) + " textures: " + std::to_string(kept.size()) + " distinct, in " +
	              Fmt("%.1f", Now() - t4) + " s");

	// 5. each texture at each size, written as it is made; the textures worked at once stay within the memory budget
	const double t5 = Now();
	std::vector<int> order = a.sizes;  // by K, so one K x image serves every size of its K
	std::stable_sort(order.begin(), order.end(), [](int x, int y) { return KOf(x) < KOf(y); });
	std::vector<size_t> cost(kept.size());
	size_t largest = 0;
	for (size_t i = 0; i < kept.size(); ++i)
	{
		const Candidate& c = en.todo[kept[i]];
		const Key& k = keys[kept[i]];
		int lw = 0, lh = 0;
		if (!c.larger.empty() && c.largerSize > 0 && !c.cells.empty() && c.cells[0].w > 0)
			lw = (int)((int64_t)k.w * c.largerSize / c.cells[0].w), lh = (int)((int64_t)k.h * c.largerSize / c.cells[0].w);
		cost[i] = Estimate(k.w, k.h, c.cells, lw, lh, a.sizes);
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
	std::vector<Outcome> outcomes(kept.size());
	MemGate gate(budget);
	int maxInFlight = 0;
	try
	{
		OutputWriter w(a.out, a.failAfterWrites);
		StoreWriter store(w, a.sizes);
		Vp64Fonts::ParallelRun((int)kept.size(), effective, [&](int i) {
			const Candidate& c = en.todo[kept[(size_t)i]];
			const Key& key = keys[kept[(size_t)i]];
			Outcome& oc = outcomes[(size_t)i];
			oc.how.assign(a.sizes.size(), std::string());
			oc.made.assign(a.sizes.size(), 0);
			GateHold hold(gate, cost[(size_t)i]);
			Rgba src;
			std::string err;
			if (!LoadCandidate(files, fsLock, c.name, c.candIndex, src, err) || src.w != key.w || src.h != key.h)
				throw Fail(kExitBadInput, c.origin + ": changed while the generator ran (" + err + ")");
			// the game's larger copy, when it has this atlas's layout at largerSize
			Rgba larger;
			std::vector<Cell> largerCells;
			bool haveLarger = false;
			if (!c.larger.empty() && c.largerSize > 0 && !c.cells.empty() && c.cells[0].w > 0)
			{
				const int s = c.cells[0].w, L = c.largerSize;
				std::string lerr;
				if (!LoadCandidate(files, fsLock, c.larger, 0, larger, lerr))
					oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + lerr);
				else if ((int64_t)larger.w * s != (int64_t)src.w * L || (int64_t)larger.h * s != (int64_t)src.h * L)
					oc.notes.push_back("larger copy " + c.larger + " of " + c.origin + " not used: " + std::to_string(larger.w) + "x" +
					                   std::to_string(larger.h) + " is not " + std::to_string(L) + "/" + std::to_string(s) + " of " +
					                   std::to_string(src.w) + "x" + std::to_string(src.h));
				else
				{
					haveLarger = true;
					for (size_t k = 0; k < c.cells.size(); ++k)
						largerCells.push_back(Cell{(int)((int64_t)c.cells[k].x * L / s), (int)((int64_t)c.cells[k].y * L / s),
						                           (int)((int64_t)c.cells[k].w * L / s), (int)((int64_t)c.cells[k].h * L / s)});
				}
				if (!haveLarger) larger = Rgba();
			}
			Rgba kx;
			int kxK = 0;
			for (size_t o = 0; o < order.size(); ++o)
			{
				const int pct = order[o];
				const size_t si = (size_t)(std::find(a.sizes.begin(), a.sizes.end(), pct) - a.sizes.begin());
				const int K = KOf(pct);
				if (K != kxK) kx = Rgba(), kxK = 0;
				if ((int64_t)UiArtFmt::OutSize((uint32_t)src.w, pct) > kMaxSide || (int64_t)UiArtFmt::OutSize((uint32_t)src.h, pct) > kMaxSide)
				{
					oc.how[si] = "too large for D3D11";
					continue;
				}
				const bool fromLarger =
				    haveLarger && (int64_t)larger.w * 100 >= (int64_t)pct * src.w && (int64_t)larger.h * 100 >= (int64_t)pct * src.h;
				if (!fromLarger && kxK == 0)
				{
					kx = UpscaleCells(src, c.cells, K);
					kxK = K;
				}
				Made m;
				if (!MakeSize(src, c.cells, haveLarger ? &larger : NULL, haveLarger ? &largerCells : NULL, pct, fromLarger ? NULL : &kx, m))
				{
					oc.how[si] = m.how + " at " + std::to_string(pct);
					continue;
				}
				UiArtFmt::IndexRecord r;
				memset(&r, 0, sizeof r);
				r.hash = key.hash;
				r.w = (uint32_t)src.w;
				r.h = (uint32_t)src.h;
				r.format = kStoreFormat;
				r.outW = (uint32_t)m.outW;
				r.outH = (uint32_t)m.outH;
				store.Add(pct, r, m.bytes);
				oc.how[si] = m.how;
				oc.made[si] = 1;
			}
		});
		maxInFlight = gate.MaxInFlight();
		store.Finish();

		// 6. the accounting, in index order: a texture made at any size is made; one made at none is excluded with its first reason
		std::map<std::pair<int, std::string>, size_t> madeHow, notMade;
		size_t made = 0;
		for (size_t i = 0; i < kept.size(); ++i)
		{
			const Outcome& oc = outcomes[i];
			for (size_t n = 0; n < oc.notes.size(); ++n) Line(log, oc.notes[n]);
			bool any = false;
			for (size_t si = 0; si < a.sizes.size(); ++si)
			{
				++(oc.made[si] ? madeHow : notMade)[std::make_pair(a.sizes[si], oc.how[si])];
				any = any || oc.made[si];
			}
			if (any)
				++made;
			else
			{
				const Candidate& c = en.todo[kept[i]];
				excluded.push_back(Exclusion{c.name, c.origin, oc.how.empty() ? std::string("no size") : oc.how[0]});
			}
		}
		Line(log, "made " + std::to_string(made) + " textures in " + Fmt("%.1f", Now() - t5) + " s, at most " + std::to_string(maxInFlight) +
		              " textures at once");
		for (std::map<std::pair<int, std::string>, size_t>::const_iterator it = madeHow.begin(); it != madeHow.end(); ++it)
			Line(log, "  at " + std::to_string(it->first.first) + ": made, " + it->first.second + ": " + std::to_string(it->second));
		for (std::map<std::pair<int, std::string>, size_t>::const_iterator it = notMade.begin(); it != notMade.end(); ++it)
			Line(log, "  at " + std::to_string(it->first.first) + ": not made, " + it->first.second + ": " + std::to_string(it->second));
		for (size_t si = 0; si < a.sizes.size(); ++si)
			Line(log, "  store " + std::to_string(a.sizes[si]) + ": " + std::to_string(store.Count(a.sizes[si])) + " images");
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
