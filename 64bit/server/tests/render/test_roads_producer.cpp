// test_roads_producer.cpp - unit tests of FixRoadLayout's producer in server.exe (ticket 4934, epic 0454; MC #7609 named
// this file). SPDX-License-Identifier: GPL-3.0-or-later
// Built and run by server/tests/extras/run_extras_test.py (clang-cl x64 /W4 /WX, with server/src/extras/*.cpp and the road
// generator). No GPU, no game: synthetic plot tables and tap sets. Every check has a negative counterpart (COMMON 9).
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <memory>
#include <string>
#include <vector>
#include "extras/srv_extra_roads.h"
#include "extras/srv_extras.h"
#include "feed/srv_feed.h"
#include "c5r/bake/grid.h"
#include "render/srv_cut_tap.h"   // the cut overlay (MC #7664)
#include "render/srv_decal_tap.h" // ticket 4934 W1: the reader's change queue under the scene's hold

// srv_cut_tap.cpp's log and clock (srv_render_common.cpp is not linked here)
namespace srvrender {
int64_t Qpc() { return 0; }
int64_t QpcFreq() { return 1; }
double QpcToMs(int64_t) { return 0; }
void RLog(const char*, ...) {}
void RNote(const char*, ...) {}
}  // namespace srvrender

using namespace srvextras;
namespace rx = c5r::extras::roads;

static int g_pass = 0, g_fail = 0;
#define CHECK(x) Check((x), #x, __LINE__)
static void Check(bool ok, const char* what, int line)
{
	if(ok)
		g_pass++;
	else
	{
		g_fail++;
		printf("FAIL line %d: %s\n", line, what);
	}
}

// the registry: srv_render_scene.cpp holds it in server.exe; this program links no scene
static SceneExtrasFactory g_xf = nullptr;
static SceneRoadsFactory g_rf = nullptr;
namespace srvextras {
void RegisterSceneExtrasFactory(SceneExtrasFactory f) { g_xf = f; }
std::unique_ptr<SceneExtras> MakeSceneExtras() { return g_xf ? g_xf() : std::unique_ptr<SceneExtras>(); }
void RegisterSceneRoadsFactory(SceneRoadsFactory f) { g_rf = f; }
std::unique_ptr<SceneRoads> MakeSceneRoads() { return g_rf ? g_rf() : std::unique_ptr<SceneRoads>(); }
}  // namespace srvextras

struct Log
{
	std::vector<std::string> lines;
	static void Fn(void* ctx, const char* line) { static_cast<Log*>(ctx)->lines.push_back(line); }
	int count(const char* s) const
	{
		int n = 0;
		for(const std::string& l : lines)
			n += l.find(s) != std::string::npos ? 1 : 0;
		return n;
	}
};

const uint32_t W = 12, H = 10;

SrvFeed::PlotRecord Blank()
{
	SrvFeed::PlotRecord r;
	memset(&r, 0, sizeof(r));
	r.route = -1;
	r.routeState = -1;
	r.improvement = -1;
	r.resource = -1;
	r.feature = -1;
	r.owner = -1;
	r.improvementState = -1;
	r.fow = 3;   // revealed and visible
	return r;
}

// a table with a road along row 4 from x = 2 to x = 8, and a railroad down from (5,4) to (5,7)
std::vector<SrvFeed::PlotRecord> Table()
{
	std::vector<SrvFeed::PlotRecord> t(W * H, Blank());
	for(uint32_t x = 2; x <= 8; ++x)
	{
		t[4 * W + x].route = 0;
		t[4 * W + x].routeState = 0;
	}
	for(uint32_t y = 5; y <= 7; ++y)
	{
		t[y * W + 5].route = 1;
		t[y * W + 5].routeState = 1;
	}
	return t;
}

struct TableSrc
{
	std::vector<SrvFeed::PlotRecord> rec;
	uint32_t gen = 1, w = W, h = H;
	int reads = 0;
	RoadsTableFn fn()
	{
		return [this](std::vector<SrvFeed::PlotRecord>& out, uint32_t& g, uint32_t& ww, uint32_t& hh) {
			reads++;
			out = rec;
			g = gen;
			ww = w;
			hh = h;
		};
	}
};

const float kWorld[4] = {0.0f, 0.0f, 64.0f * W + 64.0f, 64.0f * H + 256.0f};

// a tap set: one ordinary decal and one route curve (priority 0.7, RoadsandRails texture) across plots (3,2) and (4,2)
std::shared_ptr<c5r::decal::DecalSet> Tap(uint32_t gen, bool withRoute = true)
{
	std::shared_ptr<c5r::decal::DecalSet> s(new c5r::decal::DecalSet());
	s->generation = gen;
	s->loadSeq = 1;
	memcpy(s->worldRect, kWorld, sizeof(kWorld));
	s->textures = {"some_decal.dds", "RoadsandRails_new_D.dds", "RoadsandRails_new_H.dds", "RoadsandRails_new_SREF.dds"};
	auto add = [&](float x0, float y0, float x1, float y1, float prio, uint32_t tex) {
		c5r::decal::Decal d;
		d.rect[0] = x0;
		d.rect[1] = y0;
		d.rect[2] = x1;
		d.rect[3] = y1;
		d.priority = prio;
		d.texture[0] = tex;
		d.firstVertex = (uint32_t)s->vertices.size();
		d.vertexCount = 6;
		d.listOrder = (uint32_t)s->decals.size();
		// a horizontal strip through the rectangle's middle row, half height 2.5 samples: two triangles
		const float mid = 0.5f, hh = 2.5f / (y1 - y0);
		const float pts[6][2] = {{0, mid - hh}, {1, mid - hh}, {1, mid + hh}, {0, mid - hh}, {1, mid + hh}, {0, mid + hh}};
		for(int k = 0; k < 6; ++k)
			s->vertices.push_back(c5r::decal::DecalVertex{c5r::bake::floatToHalf(pts[k][0]), c5r::bake::floatToHalf(pts[k][1]),
			                                              c5r::bake::floatToHalf(pts[k][0]), c5r::bake::floatToHalf(0.35f)});
		s->decals.push_back(d);
	};
	add(100.0f, 300.0f, 140.0f, 340.0f, 0.5f, 0);
	if(withRoute)   // plot (3,2) centre (224, 256), plot (4,2) centre (288, 256): a curve from 224 to 288 along y = 256
		add(224.0f, 236.0f, 288.0f, 276.0f, 0.7f, 1);
	return s;
}

// ticket 4934 W1: the scene's protocol for a tap set: composeReady (threaded: false while the compose of this pair runs on
// the worker), the worker waited for and its result taken (settle -> refresh), then composeDecals gives the pair's set
std::shared_ptr<const c5r::decal::DecalSet> ComposeNow(RoadLayoutProducer& p, const std::shared_ptr<const c5r::decal::DecalSet>& tap,
                                                       int* polls = nullptr)
{
	int n = 0;
	while(!p.composeReady(tap) && n < 100)
	{
		p.settle(10000);
		n++;
	}
	if(polls)
		*polls = n;
	return p.composeDecals(tap);
}

uint32_t RouteCurves(const c5r::decal::DecalSet& s)
{
	uint32_t n = 0;
	for(const c5r::decal::Decal& d : s.decals)
		n += rx::isTapRouteCurve(s, d) ? 1 : 0;
	return n;
}

void TestStyleAndTable()
{
	const rx::LayoutOptions o = ProductRoadStyle();
	CHECK(o.style == rx::Style::Line && o.filletRadius == 22.0f && o.mergeLength == 22.0f);
	CHECK(!(o.style == rx::Style::Spline));   // negative: not the generator's default style
	rx::MapIn m;
	std::vector<SrvFeed::PlotRecord> t = Table();
	CHECK(RoadMapFromTable(t, W, H, false, m) && m.width == W && m.height == H && m.plots.size() == W * H);
	CHECK(m.plots[4 * W + 2].band == rx::kBandRoad && m.plots[6 * W + 5].band == rx::kBandRail && m.plots[0].band == rx::kBandNone);
	// unrevealed plots carry no route (negative: the same plot revealed does)
	t[4 * W + 3].fow = 0;
	CHECK(RoadMapFromTable(t, W, H, false, m) && m.plots[4 * W + 3].band == rx::kBandNone && m.plots[4 * W + 4].band == rx::kBandRoad);
	// a table without any revealed plot (headless): every plot counts
	for(SrvFeed::PlotRecord& r : t)
		r.fow = 0;
	CHECK(RoadMapFromTable(t, W, H, false, m) && m.plots[4 * W + 3].band == rx::kBandRoad);
	// size mismatches refused
	CHECK(!RoadMapFromTable(t, W + 1, H, false, m) && m.plots.empty());
	CHECK(!RoadMapFromTable(t, 0, 0, false, m));
	// pillaged, trade route, under construction
	std::vector<SrvFeed::PlotRecord> u = Table();
	u[4 * W + 2].flags = 4;
	u[4 * W + 3].routeState = 6;
	u[4 * W + 4].routeState = 4;
	CHECK(RoadMapFromTable(u, W, H, true, m) && m.wrapX && m.plots[4 * W + 2].band == rx::kBandRoadPillaged &&
	      m.plots[4 * W + 3].band == rx::kBandRoadTrade && m.plots[4 * W + 4].band == rx::kBandNone);
}

void TestSpanText()
{
	rx::MapIn m;
	CHECK(RoadMapFromTable(Table(), W, H, true, m));
	m.plots[4 * W + 8].city = 1;
	const std::string s = RoadSpanText(m);
	CHECK(s.compare(0, 4, "rl1 ") == 0 && s.find(" 56:1:1") != std::string::npos && s.find(" 56:1:0") == std::string::npos &&
	      s.find(" 50:1:0") != std::string::npos);
	rx::MapIn back;
	std::string why;
	CHECK(ParseRoadSpanText(s, back, why) && back.width == W && back.height == H && back.wrapX);
	bool same = back.plots.size() == m.plots.size();
	for(size_t i = 0; same && i < m.plots.size(); ++i)
		same = back.plots[i].band == m.plots[i].band && back.plots[i].city == m.plots[i].city;
	CHECK(same && back.plots[4 * W + 8].city == 1);
	CHECK(RoadSpanText(back) == s);
	// refusals
	CHECK(!ParseRoadSpanText("fv1 12 10 0 0", back, why) && back.plots.empty());
	CHECK(!ParseRoadSpanText("rl1 12 10 0 1 5:7:0", back, why));     // band 7
	CHECK(!ParseRoadSpanText("rl1 12 10 0 2 6:1:0 5:1:0", back, why)); // out of order
	CHECK(!ParseRoadSpanText("rl1 12 10 0 1 120:1:0", back, why));   // outside the map
	CHECK(!ParseRoadSpanText("rl1 12 10 0 2 5:1:0", back, why));     // fewer than N
	CHECK(!ParseRoadSpanText("rl1 12 10 0 1 5:1:0 6:1:0", back, why)); // more than N
	CHECK(!ParseRoadSpanText("rl1 12 10 2 0", back, why));           // wrap 2
	CHECK(ParseRoadSpanText("rl1 12 10 0 0", back, why) && back.plots.size() == W * H);   // control: an empty layout
}

void TestPlotAt()
{
	float cx, cy;
	rx::plotCentre(5, 3, cx, cy);
	CHECK(PlotAtSample(cx, cy, W, H) == (int32_t)(3 * W + 5));
	CHECK(PlotAtSample(cx + 20.0f, cy, W, H) == (int32_t)(3 * W + 5));
	CHECK(PlotAtSample(cx + 40.0f, cy, W, H) == (int32_t)(3 * W + 6));   // negative: past the edge, the neighbour
	CHECK(PlotAtSample(-500.0f, cy, W, H) == -1);
}

void TestProducer(bool threaded)
{
	Log log;
	TableSrc src;
	src.rec = Table();
	RoadLayoutProducer p;
	p.setLog(&Log::Fn, &log);
	SceneRoadsOptions o;
	o.threaded = threaded;
	p.setOptions(o);
	p.setTable(src.fn());
	std::shared_ptr<c5r::decal::DecalSet> tap = Tap(5);
	// before any world: nothing
	CHECK(!p.refresh() && !p.haveDecals());
	CHECK(p.composeDecals(tap) == tap);   // the tap's set as it is before the first production
	p.setWorld(kWorld, 1, false, 0.0f, 0.0f);
	CHECK(src.reads == 1 && p.loads == 1);
	CHECK(p.settle(10000));
	CHECK(p.haveDecals() && p.productions == 1 && p.lastRoutePlots == 10);
	CHECK(log.count("roadlayout: 10 route plots") == 1);
	// compose: the tap's route curve dropped, ours added, the other decal kept
	int polls = -1;
	std::shared_ptr<const c5r::decal::DecalSet> out = ComposeNow(p, tap, &polls);
	CHECK(out && out != tap && out->decals.size() == 1 + p.decals().decals.size() && RouteCurves(*out) == p.decals().decals.size());
	CHECK(out->decals[0].priority == 0.5f && RouteCurves(*tap) == 1);
	// ticket 4934 W1: threaded, the compose ran on the worker (one wait), not threaded at once (no wait)
	CHECK(threaded ? polls == 1 && p.composeJobs == 1 && p.composeTaken == 1 : polls == 0 && p.composeJobs == 0);
	CHECK(log.count("road decals added") == 1);
	// cached: the same set again gives the same pointer (negative: a new tap set gives another)
	const int64_t cached0 = p.composeCached;
	CHECK(p.composeDecals(tap) == out && p.composeCached == cached0 + 1);
	std::shared_ptr<c5r::decal::DecalSet> tap2 = Tap(6);
	if(threaded)
	{   // the newest finished set until the worker's compose of tap2 is in, and not ready meanwhile
		CHECK(p.composeDecals(tap2) == out && !p.composeReady(tap2));
		CHECK(ComposeNow(p, tap2) != out && p.composeTaken == 2 && p.composeHolds >= 1);
	}
	else
		CHECK(p.composeDecals(tap2) != out && p.composeReady(tap2));
	// the first production is a change: our decals and the tap's route curves they replace (the newest tap set's)
	std::vector<RoadsChange> ch;
	CHECK(p.takeDecalChanges(ch) && ch.size() == 1 && ch[0].generation == kRoadDecalGenBase + 1 &&
	      ch[0].rects.size() == p.decals().decals.size() + 1);
	CHECK(!p.takeDecalChanges(ch) && ch.size() == 1);   // taken once
	ch.clear();
	// a route added: the batch re-reads, the production changes some decals, the change lies in the roads' band
	src.rec[4 * W + 9].route = 0;
	src.rec[4 * W + 9].routeState = 0;
	SrvFeed::Batch b;
	b.snapshotGen = src.gen;
	b.width = W;
	b.height = H;
	b.changedPlots.push_back(4 * W + 9);
	CHECK(p.onBatch(b));
	CHECK(p.settle(10000) && p.productions == 2);
	CHECK(p.takeDecalChanges(ch) && ch.size() == 1 && ch[0].generation == kRoadDecalGenBase + 2 && !ch[0].rects.empty() &&
	      !ch[0].areaTiles.empty() && ch[0].rects.size() < p.decals().decals.size());
	CHECK(!p.takeDecalChanges(ch) && ch.size() == 1);   // taken once
	// a batch that changes no band: no production (negative of the above)
	src.rec[0].feature = 5;
	CHECK(!p.onBatch(b));
	CHECK(p.settle(10000) && p.productions == 2 && !p.takeDecalChanges(ch));
	// railroad to road on one plot: a change
	src.rec[6 * W + 5].route = 0;
	src.rec[6 * W + 5].routeState = 0;
	CHECK(p.onBatch(b) && p.settle(10000) && p.productions == 3 && p.takeDecalChanges(ch) && ch.back().generation == kRoadDecalGenBase + 3);
	// E6: the table taken away in the middle: the roads in force stay, nothing produced
	const size_t nDecals = p.decals().decals.size();
	src.rec.clear();
	src.w = src.h = 0;
	CHECK(!p.onBatch(b));
	CHECK(p.settle(10000) && p.haveDecals() && p.decals().decals.size() == nDecals && p.productions == 3);
	// a table of the wrong size: LOUD, counted, the roads in force stay
	src.rec = Table();
	src.rec.pop_back();
	src.w = W;
	src.h = H;
	CHECK(!p.onBatch(b) && p.tableErrors == 1 && log.count("LOUD: roadlayout: the plot table holds") == 1 && p.haveDecals());
	// the footprint: our road's cells carry bit 0x02, a far plot none
	std::shared_ptr<const c5r::forest::CutSource> fp = p.footprint();
	CHECK(fp != nullptr && p.cutVersion() > 0);
	if(fp)
	{
		float cx, cy;
		rx::plotCentre(4, 4, cx, cy);
		CHECK(fp->bitsAt(cx, cy * rx::kIsoY) == rx::kRoadFootprintBit);
		rx::plotCentre(9, 8, cx, cy);
		CHECK(fp->bitsAt(cx, cy * rx::kIsoY) == 0);
	}
	// the span state, and a new load drops everything
	std::string st, why;
	CHECK(p.spanState(st, why) && st.compare(0, 4, "rl1 ") == 0);
	p.setWorld(kWorld, 2, false, 0.0f, 0.0f);
	CHECK(!p.haveDecals() && p.loads == 2 && p.footprint() == nullptr && p.stockClear() == nullptr);
	CHECK(!p.spanState(st, why) && st.empty());
	char line[1024];
	p.totalsLine(line, sizeof(line));
	CHECK(strstr(line, "roadlayout totals:") == line && strstr(line, "productions=3") != nullptr);
}

// ---- ticket 4934 W1 (extras.md X3.9a): the compose on the producer's worker ----

// every field of a set, field by field (FNV-1a)
uint64_t SetHash(const c5r::decal::DecalSet& s)
{
	uint64_t h = 1469598103934665603ull;
	auto bytes = [&h](const void* p, size_t n) {
		const uint8_t* c = (const uint8_t*)p;
		for(size_t i = 0; i < n; ++i)
		{
			h ^= c[i];
			h *= 1099511628211ull;
		}
	};
	auto u32v = [&](const std::vector<uint32_t>& v) {
		const uint64_t n = v.size();
		bytes(&n, 8);
		if(n)
			bytes(v.data(), v.size() * 4);
	};
	bytes(&s.generation, 4);
	bytes(&s.loadSeq, 4);
	bytes(s.worldRect, 16);
	for(const std::string& t : s.textures)
		bytes(t.c_str(), t.size() + 1);
	for(const c5r::decal::Decal& d : s.decals)
	{
		bytes(d.rect, 16);
		bytes(&d.priority, 4);
		bytes(&d.pass, 4);
		bytes(d.texture, 12);
		bytes(&d.firstVertex, 4);
		bytes(&d.vertexCount, 4);
		bytes(&d.listOrder, 4);
		bytes(&d.hash, 8);
	}
	if(!s.vertices.empty())
		bytes(s.vertices.data(), s.vertices.size() * sizeof(c5r::decal::DecalVertex));
	u32v(s.grid.start);
	u32v(s.grid.items);
	bytes(&s.areaTilesX, 4);
	bytes(&s.areaTilesY, 4);
	if(!s.areaChanged.empty())
		bytes(s.areaChanged.data(), s.areaChanged.size());
	u32v(s.walk.cell);
	u32v(s.walk.rank);
	u32v(s.walk.cellStart);
	u32v(s.walk.cellItems);
	u32v(s.walk.large);
	return h;
}

// a producer with the test table's roads in force (production taken)
std::unique_ptr<RoadLayoutProducer> MadeProducer(TableSrc& src, bool threaded, Log* log, double holdMs = 500.0)
{
	std::unique_ptr<RoadLayoutProducer> p(new RoadLayoutProducer());
	if(log)
		p->setLog(&Log::Fn, log);
	SceneRoadsOptions o;
	o.threaded = threaded;
	o.composeHoldMs = holdMs;
	p->setOptions(o);
	p->setTable(src.fn());
	p->setWorld(kWorld, 1, false, 0.0f, 0.0f);
	CHECK(p->settle(10000) && p->haveDecals());
	return p;
}

void TestComposeOnWorker()
{
	// 1. threaded and not give byte-identical sets for the same inputs (three tap sets: with a route curve, another
	// generation, none); negative: another tap set gives another hash
	{
		TableSrc a, b;
		a.rec = Table();
		b.rec = Table();
		std::unique_ptr<RoadLayoutProducer> pu = MadeProducer(a, false, nullptr), pt = MadeProducer(b, true, nullptr);
		const std::shared_ptr<const c5r::decal::DecalSet> taps[3] = {Tap(21), Tap(22), Tap(23, false)};
		uint64_t hu[3] = {0, 0, 0}, ht[3] = {1, 1, 1};
		for(int k = 0; k < 3; ++k)
		{
			const std::shared_ptr<const c5r::decal::DecalSet> su = ComposeNow(*pu, taps[k]), st = ComposeNow(*pt, taps[k]);
			CHECK(su && st && su != taps[k] && st != taps[k] && su != st);
			hu[k] = su ? SetHash(*su) : 0;
			ht[k] = st ? SetHash(*st) : 1;
			CHECK(hu[k] == ht[k]);
		}
		CHECK(hu[0] != hu[1] && hu[0] != hu[2] && hu[1] != hu[2]);
		CHECK(pt->composeTaken == 3 && pt->composeErrors == 0 && pu->composeJobs == 0 && pu->composeTaken == 0);
		// 2. the cache kept: the same pair again queues nothing and gives the same pointer
		const int64_t jobs = pt->composeJobs;
		const std::shared_ptr<const c5r::decal::DecalSet> again = pt->composeDecals(taps[2]);
		CHECK(pt->composeReady(taps[2]) && pt->composeDecals(taps[2]) == again && pt->composeJobs == jobs);
		CHECK(!pt->composeReady(taps[0]) && pt->composeJobs == jobs + 1);   // negative: an older tap set is not cached
	}
	// 3. stale results dropped: tap A asked, then tap B before A's result is taken; only B's set goes in force
	{
		TableSrc a;
		a.rec = Table();
		Log log;
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, &log);
		const std::shared_ptr<const c5r::decal::DecalSet> tA = Tap(31), tB = Tap(32);
		CHECK(!p->composeReady(tA));
		CHECK(!p->composeReady(tB));
		CHECK(p->settle(10000));
		CHECK(p->composeReady(tB) && p->composeDecals(tB)->generation == 32);
		CHECK(p->composeTaken == 1 && p->composeStale + p->staleResults >= 1);
		CHECK(!p->composeReady(tA));   // A was never put in force
		CHECK(p->settle(10000) && p->composeReady(tA) && p->composeDecals(tA)->generation == 31 && p->composeTaken == 2);
		// a production while a compose is on the worker: the result of the old road version is dropped, the new one composed
		const std::shared_ptr<const c5r::decal::DecalSet> tC = Tap(33);
		CHECK(!p->composeReady(tC));
		a.rec[4 * W + 9].route = 0;
		a.rec[4 * W + 9].routeState = 0;
		SrvFeed::Batch b;
		b.snapshotGen = a.gen;
		b.width = W;
		b.height = H;
		b.changedPlots.push_back(4 * W + 9);
		const int64_t stale0 = p->composeStale, taken0 = p->composeTaken;
		CHECK(p->onBatch(b) && p->settle(10000) && p->productions == 2);
		CHECK(p->composeStale == stale0 + 1 && p->composeTaken == taken0);   // composed with the old roads: dropped
		CHECK(!p->composeReady(tC));                                         // the new pair queued
		int polls = -1;
		const std::shared_ptr<const c5r::decal::DecalSet> sC = ComposeNow(*p, tC, &polls);
		CHECK(polls == 1 && sC && sC->decals.size() == 1 + p->decals().decals.size() && p->composeTaken == taken0 + 1);
		// the hold is counted: holds, polls (refresh() calls) and ms; the arrival line names them
		CHECK(p->composeHolds >= 3 && p->holdPollsMax >= 1 && log.count("; the changes held ") >= 1);
	}
	// 4. the bound: composeHoldMs 0 composes on the calling thread at the first wait (LOUD), the same set; the worker's later
	// result is dropped (already composed)
	{
		TableSrc a, b;
		a.rec = Table();
		b.rec = Table();
		Log log;
		std::unique_ptr<RoadLayoutProducer> pf = MadeProducer(a, true, &log, 0.0), pu = MadeProducer(b, false, nullptr);
		const std::shared_ptr<const c5r::decal::DecalSet> t = Tap(41);
		CHECK(pf->composeReady(t) && pf->composeFallbacks == 1);
		CHECK(log.count("LOUD: roadlayout: the compose of tap set generation 41") == 1 && log.count("on the render thread after a hold") == 1);
		const std::shared_ptr<const c5r::decal::DecalSet> sf = pf->composeDecals(t), su = ComposeNow(*pu, t);
		CHECK(sf && su && sf != t && SetHash(*sf) == SetHash(*su));
		const int64_t stale0 = pf->composeStale;
		CHECK(pf->settle(10000) && pf->composeStale == stale0 + 1 && pf->composeDecals(t) == sf && pf->composeTaken == 0);
		// negative: the default bound (500 ms) does not fall back at once
		TableSrc c;
		c.rec = Table();
		std::unique_ptr<RoadLayoutProducer> pd = MadeProducer(c, true, nullptr);
		CHECK(!pd->composeReady(t) && pd->composeFallbacks == 0);
	}
	// 5. a compose that fails on the worker: LOUD, the tap's set as it is (as on the render thread), and ready, so the scene
	// goes on; not composed again for the same pair; negative: unthreaded fails the same way
	{
		TableSrc a, b;
		a.rec = Table();
		b.rec = Table();
		Log log;
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, &log), pu = MadeProducer(b, false, nullptr);
		std::shared_ptr<c5r::decal::DecalSet> bad = Tap(51);
		const float narrowWorld[4] = {0.0f, 0.0f, 150.0f, 350.0f};   // our roads' rectangles lie outside this world
		memcpy(bad->worldRect, narrowWorld, sizeof(narrowWorld));
		const std::shared_ptr<const c5r::decal::DecalSet> cbad = bad;
		CHECK(!p->composeReady(cbad));
		CHECK(p->settle(10000) && p->composeReady(cbad) && p->composeDecals(cbad) == cbad && p->composeErrors == 1);
		CHECK(log.count("LOUD: roadlayout: the road decals were not joined to the tap's set (generation 51, on the worker") == 1);
		const int64_t jobs = p->composeJobs;
		CHECK(p->composeReady(cbad) && p->composeJobs == jobs);
		CHECK(ComposeNow(*pu, cbad) == cbad && pu->composeErrors == 1);
	}
	// 6. a shutdown with a compose queued or running: the destructor joins the worker; no use after free (ASan run), no hang
	{
		TableSrc a;
		a.rec = Table();
		for(int k = 0; k < 20; ++k)
		{
			std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, nullptr);
			std::shared_ptr<const c5r::decal::DecalSet> t = Tap(60 + (uint32_t)k);
			CHECK(!p->composeReady(t));
			t.reset();     // the job holds the tap set
			p.reset();     // destroyed with the job queued, running or done
		}
		CHECK(true);
	}
}

// ---- a minimal decal tap image (C5DT v1, the file form: no hash, no changed block) for the reader's queue ----
template <class T>
static void Wr(std::vector<uint8_t>& b, size_t off, T v)
{
	memcpy(b.data() + off, &v, sizeof v);
}
static std::vector<uint8_t> TapImage(const c5r::decal::DecalSet& s)
{
	const size_t nd = s.decals.size(), nn = s.textures.size(), nv = s.vertices.size();
	auto al = [](size_t v) { return (v + 15) & ~(size_t)15; };
	const size_t doff = 112, noff = al(doff + 48 * nd), voff = al(noff + 200 * nn), end = al(voff + 8 * nv);
	std::vector<uint8_t> b(end, 0);
	Wr<uint32_t>(b, 0, 0x54443543u);
	Wr<uint32_t>(b, 4, 1);
	Wr<uint32_t>(b, 8, 112);
	Wr<uint32_t>(b, 12, 48);
	Wr<uint32_t>(b, 16, s.generation);
	Wr<uint32_t>(b, 20, s.loadSeq);
	Wr<uint32_t>(b, 24, (uint32_t)nd);
	Wr<uint32_t>(b, 28, (uint32_t)nn);
	Wr<uint32_t>(b, 32, (uint32_t)nv);
	Wr<uint32_t>(b, 40, (uint32_t)doff);
	Wr<uint32_t>(b, 44, (uint32_t)noff);
	Wr<uint32_t>(b, 48, (uint32_t)voff);
	Wr<uint32_t>(b, 52, (uint32_t)end);
	for(int k = 0; k < 4; ++k)
		Wr<float>(b, 56 + 4 * k, s.worldRect[k]);
	Wr<uint64_t>(b, 72, (uint64_t)b.size());
	for(size_t i = 0; i < nd; ++i)
	{
		const c5r::decal::Decal& d = s.decals[i];
		const size_t o = doff + 48 * i;
		for(int k = 0; k < 4; ++k)
			Wr<float>(b, o + 4 * k, d.rect[k]);
		Wr<float>(b, o + 16, d.priority);
		Wr<uint32_t>(b, o + 20, d.pass & 1u);
		for(int k = 0; k < 3; ++k)
			Wr<uint32_t>(b, o + 24 + 4 * k, d.texture[k]);
		Wr<uint32_t>(b, o + 36, d.firstVertex);
		Wr<uint32_t>(b, o + 40, d.vertexCount / 3);
		Wr<uint32_t>(b, o + 44, d.listOrder);
	}
	for(size_t i = 0; i < nn; ++i)
	{
		Wr<uint32_t>(b, noff + 200 * i, (uint32_t)(0x40000000u + i));
		memcpy(b.data() + noff + 200 * i + 8, s.textures[i].data(), (std::min)(s.textures[i].size(), (size_t)191));
	}
	if(nv)
		memcpy(b.data() + voff, s.vertices.data(), 8 * nv);
	return b;
}

// The scene's guard (RoadsHoldTap, as Scene::decalPoll uses it) over a real DecalTapReader: while the roads' compose of the
// reader's set is on the worker the changes stay in the reader's queue; once it is in (or failed, or the bound passed) the
// next poll drains them. The queue's bound under a long hold: past 256 generations one change of every tile.
void TestHoldWithReader()
{
	// (a) the normal case: held, then drained on the poll after the compose is in
	{
		TableSrc a;
		a.rec = Table();
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, nullptr);
		srvrender::DecalTapReader reader(0);
		const std::vector<uint8_t> img = TapImage(*Tap(70));
		CHECK(reader.loadImage(img.data(), img.size()).ok());
		std::vector<srvrender::DecalChange> ch;
		CHECK(RoadsHoldTap(p.get(), reader.current()));   // held: nothing drained this poll
		CHECK(p->settle(10000));                          // the worker's compose in (refresh takes it)
		CHECK(!RoadsHoldTap(p.get(), reader.current()) && reader.drainChanges(ch) && ch.size() == 1 && !ch[0].all);
		CHECK(p->composeDecals(reader.current())->generation == 70 && p->composeTaken == 1);
		// negative: no producer, or the unthreaded one, never holds
		CHECK(!RoadsHoldTap(nullptr, reader.current()));
		TableSrc b;
		b.rec = Table();
		std::unique_ptr<RoadLayoutProducer> pu = MadeProducer(b, false, nullptr);
		CHECK(!RoadsHoldTap(pu.get(), reader.current()));
	}
	// (b) a compose that fails on the worker: the next poll drains (the tap's set as it is goes in, as on the render thread)
	{
		TableSrc a;
		a.rec = Table();
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, nullptr);
		srvrender::DecalTapReader reader(0);
		std::shared_ptr<c5r::decal::DecalSet> bad = Tap(71);
		// a set the reader takes but composeRoadSet refuses: no list order left for our roads after the tap's last one
		bad->decals[0].listOrder = 0xFFFFFFFEu;
		const std::vector<uint8_t> img = TapImage(*bad);
		CHECK(reader.loadImage(img.data(), img.size()).ok());
		CHECK(RoadsHoldTap(p.get(), reader.current()));
		CHECK(p->settle(10000));
		std::vector<srvrender::DecalChange> ch;
		CHECK(!RoadsHoldTap(p.get(), reader.current()) && reader.drainChanges(ch) && ch.size() == 1 && p->composeErrors == 1);
		CHECK(p->composeDecals(reader.current()) == reader.current());
	}
	// (c) a result dropped as stale (a newer set came while it ran): the hold goes on for the newer set, then drains both
	{
		TableSrc a;
		a.rec = Table();
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, nullptr);
		srvrender::DecalTapReader reader(0);
		std::vector<uint8_t> img = TapImage(*Tap(72));
		CHECK(reader.loadImage(img.data(), img.size()).ok());
		CHECK(RoadsHoldTap(p.get(), reader.current()));
		img = TapImage(*Tap(73));
		CHECK(reader.loadImage(img.data(), img.size()).ok());
		CHECK(RoadsHoldTap(p.get(), reader.current()));   // the newer set queued
		CHECK(p->settle(10000));
		std::vector<srvrender::DecalChange> ch;
		CHECK(!RoadsHoldTap(p.get(), reader.current()) && reader.drainChanges(ch) && ch.size() == 2);
		CHECK(p->composeDecals(reader.current())->generation == 73 && p->composeStale + p->staleResults >= 1);
	}
	// (d) the reader's queue reaches its bound while a compose is pending (no poll takes the worker's result: 300 sets):
	// the queue collapses into changes of every tile, nothing is lost; the next poll after the compose drains them
	{
		TableSrc a;
		a.rec = Table();
		std::unique_ptr<RoadLayoutProducer> p = MadeProducer(a, true, nullptr, 600000.0);
		srvrender::DecalTapReader reader(0);
		bool heldAll = true;
		for(uint32_t g = 1; g <= 300; ++g)
		{
			const std::vector<uint8_t> img = TapImage(*Tap(100 + g));
			CHECK(reader.loadImage(img.data(), img.size()).ok());
			heldAll = heldAll && RoadsHoldTap(p.get(), reader.current());
		}
		CHECK(heldAll && p->composeFallbacks == 0);
		CHECK(p->settle(10000));
		std::vector<srvrender::DecalChange> ch;
		CHECK(!RoadsHoldTap(p.get(), reader.current()) && reader.drainChanges(ch));
		CHECK(ch.size() == 300 - 256 && !ch.empty() && ch[0].all && reader.counters().changeOverflow == 1);
		CHECK(p->composeDecals(reader.current())->generation == 400);
	}
}

void TestDeterminism()
{
	TableSrc a, b;
	a.rec = Table();
	b.rec = Table();
	RoadLayoutProducer pa, pb;
	SceneRoadsOptions o;
	o.threaded = false;
	pa.setOptions(o);
	pb.setOptions(o);
	pa.setTable(a.fn());
	pb.setTable(b.fn());
	pa.setWorld(kWorld, 1, false, 0, 0);
	pb.setWorld(kWorld, 7, false, 0, 0);
	CHECK(pa.settle(5000) && pb.settle(5000));
	bool same = pa.decals().decals.size() == pb.decals().decals.size() && pa.decals().vertices.size() == pb.decals().vertices.size();
	for(size_t i = 0; same && i < pa.decals().decals.size(); ++i)
		same = rx::contentHash(pa.decals().decals[i], pa.decals().textures, pa.decals().vertices) ==
		       rx::contentHash(pb.decals().decals[i], pb.decals().textures, pb.decals().vertices);
	CHECK(same && !pa.decals().decals.empty());
	// another layout: another result (negative)
	b.rec[4 * W + 9].route = 0;
	b.rec[4 * W + 9].routeState = 0;
	pb.setWorld(kWorld, 8, false, 0, 0);
	CHECK(pb.settle(5000) && pb.decals().decals.size() != pa.decals().decals.size());
}

// the restored span input (the offline player): no table read, the same decals as the live production
void TestRestore()
{
	TableSrc a;
	a.rec = Table();
	RoadLayoutProducer live, played;
	SceneRoadsOptions o;
	o.threaded = false;
	live.setOptions(o);
	played.setOptions(o);
	live.setTable(a.fn());
	live.setWorld(kWorld, 1, false, 0, 0);
	CHECK(live.settle(5000));
	std::string st, why;
	CHECK(live.spanState(st, why));
	TableSrc other;   // the player's table would differ; a restored input never reads it
	other.rec = std::vector<SrvFeed::PlotRecord>(W * H, Blank());
	played.setTable(other.fn());
	CHECK(played.restoreSpanInput(st, why));
	played.setWorld(kWorld, 1, false, 0, 0);
	CHECK(other.reads == 0 && played.settle(5000) && played.decals().decals.size() == live.decals().decals.size());
	RoadLayoutProducer bad;
	CHECK(!bad.restoreSpanInput("rl1 nonsense", why) && !why.empty());
}

// MC #7664 option (A): the EXE's route cells cleared only on bare plots; the named risk (a model's tree-cut surface on a
// route plot with an improvement or a city) is kept
void TestStockClear()
{
	std::vector<SrvFeed::PlotRecord> t(W * H, Blank());
	std::shared_ptr<c5r::decal::DecalSet> tap = Tap(3);
	StockRouteClear c;
	CHECK(c.build(*tap, t, W, H, 3.75f).ok());
	CHECK(c.routeCurves == 1 && c.cellsCleared > 0 && c.cellsKept == 0 && c.plotsCleared == 2);
	float cx, cy;
	rx::plotCentre(3, 2, cx, cy);   // (224, 256)
	const float px = cx + 16.0f, py = cy * rx::kIsoY;
	CHECK(c.bitsAt(px, py) == rx::kRoadFootprintBit);
	CHECK(c.bitsAt(px, (cy + 30.0f) * rx::kIsoY) == 0);   // off the band: nothing
	// the band is about the EXE's: cells up to ~3.75 iso samples past the strip's 2.5-sample half height, not 10 past it
	CHECK(c.bitsAt(px, (cy + 5.0f) * rx::kIsoY) == rx::kRoadFootprintBit && c.bitsAt(px, (cy + 12.0f) * rx::kIsoY) == 0);
	const uint64_t allBare = c.cellsCleared;
	// the risk test: plot (3,2) carries an improvement (its model's tree-cut surface stays cut), plot (4,2) a city
	t[2 * W + 3].improvement = 7;
	t[2 * W + 4].flags = 16;
	StockRouteClear k;
	CHECK(k.build(*tap, t, W, H, 3.75f).ok());
	CHECK(k.cellsCleared == 0 && k.cellsKept == allBare && k.plotsKept == 2 && k.bitsAt(px, py) == 0);
	// only the improvement: half of the band stays
	t[2 * W + 4].flags = 0;
	StockRouteClear h;
	CHECK(h.build(*tap, t, W, H, 3.75f).ok() && h.cellsCleared > 0 && h.cellsKept > 0 && h.cellsCleared + h.cellsKept == allBare);
	rx::plotCentre(4, 2, cx, cy);
	CHECK(h.bitsAt(cx - 16.0f, cy * rx::kIsoY) == rx::kRoadFootprintBit && h.bitsAt(px, py) == 0);
	// no route curve in the set: nothing to clear (negative)
	StockRouteClear n;
	CHECK(n.build(*Tap(4, false), t, W, H, 3.75f).ok() && n.routeCurves == 0 && n.cellsCleared == 0);
	// refusals
	StockRouteClear r;
	CHECK(!r.build(*tap, t, W + 1, H, 3.75f).ok() && !r.build(*tap, t, W, H, 40.0f).ok());
}

// the producer publishes the clear mask of each new tap set once it has roads in force
void TestProducerClear()
{
	TableSrc a;
	a.rec = Table();
	Log log;
	RoadLayoutProducer p;
	p.setLog(&Log::Fn, &log);
	SceneRoadsOptions o;
	o.threaded = false;
	p.setOptions(o);
	p.setTable(a.fn());
	p.setWorld(kWorld, 1, false, 0, 0);
	std::shared_ptr<c5r::decal::DecalSet> tap = Tap(9);
	p.composeDecals(tap);
	CHECK(p.stockClear() == nullptr);   // before the first production: stock's lanes stay
	CHECK(p.settle(5000));
	const uint64_t v0 = p.cutVersion();
	p.composeDecals(tap);
	CHECK(p.stockClear() != nullptr && p.clearBuilds == 1 && p.cutVersion() > v0);
	CHECK(log.count("the EXE's route cells to clear") == 1);
	p.composeDecals(tap);
	CHECK(p.clearBuilds == 1);   // the same set: not built again
	p.composeDecals(Tap(10));
	CHECK(p.clearBuilds == 2);
	// threaded: the mask is built on the worker and put in force by refresh() (never inside composeDecals)
	TableSrc b;
	b.rec = Table();
	RoadLayoutProducer q;
	SceneRoadsOptions qo;
	qo.threaded = true;
	q.setOptions(qo);
	q.setTable(b.fn());
	q.setWorld(kWorld, 1, false, 0, 0);
	CHECK(q.settle(5000));
	q.composeDecals(Tap(12));
	CHECK(q.stockClear() == nullptr && q.clearBuilds == 0);   // not yet: queued on the worker
	CHECK(q.settle(5000) && q.stockClear() != nullptr && q.clearBuilds == 1);
}

// MC #7664 (A) in the forest's cut source: a CutTapReader without a control block (its own grid empty) shows the overlay's
// bits; the clear source takes bits out of the EXE's grid only (never out of the overlays)
void TestCutOverlay()
{
	using srvrender::CutOverlaySlot;
	TableSrc a;
	a.rec = Table();
	RoadLayoutProducer p;
	SceneRoadsOptions o;
	o.threaded = false;
	p.setOptions(o);
	p.setTable(a.fn());
	p.setWorld(kWorld, 1, false, 0, 0);
	CHECK(p.settle(5000));
	std::shared_ptr<c5r::decal::DecalSet> tap = Tap(11);
	p.composeDecals(tap);
	float cx, cy;
	rx::plotCentre(4, 4, cx, cy);
	const float rx_ = cx, ry = cy * rx::kIsoY;   // on our road
	rx::plotCentre(3, 2, cx, cy);
	const float sx = cx + 16.0f, sy = cy * rx::kIsoY;   // on the tap's route curve (bare plot)
	srvrender::CutTapReader reader(0xFFFFFFF0u, L"Local\\VPShellCutTap.test4934.none");
	CHECK(reader.bitsAt(rx_, ry) == 0 && !CutOverlaySlot().roadsActive());
	const uint64_t g0 = reader.generation();
	CutOverlaySlot().setRoads(p.footprint(), p.stockClear());
	CHECK(CutOverlaySlot().roadsActive() && reader.generation() > g0);
	CHECK(reader.bitsAt(rx_, ry) == rx::kRoadFootprintBit);   // our road cuts
	CHECK(CutOverlaySlot().clearAt(sx, sy) == rx::kRoadFootprintBit && reader.bitsAt(sx, sy) == 0);   // nothing to clear in an empty grid
	CHECK(CutOverlaySlot().clearAt(rx_, ry) == 0);   // negative: no tap curve under our road here
	CutOverlaySlot().setRoads(nullptr, nullptr);
	CHECK(reader.bitsAt(rx_, ry) == 0 && !CutOverlaySlot().roadsActive());
}

// ticket 0808: the bridge placer. A bridge-like mesh (11.6 x 3.7, half floats, stride 20) turned `deg` about z.
std::vector<uint8_t> BridgeVb(float deg)
{
	const float a = deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
	std::vector<uint8_t> b;
	for(int i = 0; i <= 10; ++i)
		for(int j = 0; j <= 2; ++j)
		{
			const float x = -5.8f + 1.16f * (float)i, y = -1.85f + 1.85f * (float)j;
			const float p[3] = {x * c - y * s, x * s + y * c, 12.5f};
			uint8_t v[20] = {};
			for(int q = 0; q < 3; ++q)
			{
				const uint16_t h = c5r::bake::floatToHalf(p[q]);
				memcpy(v + 2 * q, &h, 2);
			}
			b.insert(b.end(), v, v + 20);
		}
	return b;
}

void TestBridgePlacer()
{
	CHECK(GetBridgePlacer() == nullptr);
	const float ox = 10.0f, oy = 40.0f;
	const std::vector<uint8_t> vb = BridgeVb(40.0f);
	float cx, cy;
	rx::plotCentre(3, 4, cx, cy);   // our road runs along row 4: the edge (3,4)-(4,4), its middle at (cx + 32, cy * kIsoY) iso
	float rows[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, cx + 32.0f - ox + 1.5f, cy * rx::kIsoY - oy + 1.0f, 0, 1};
	{
		Log log;
		TableSrc src;
		src.rec = Table();
		RoadLayoutProducer p;
		p.setLog(&Log::Fn, &log);
		SceneRoadsOptions o;
		o.threaded = false;
		p.setOptions(o);
		p.setTable(src.fn());
		p.setWorld(kWorld, 1, false, ox, oy);
		CHECK(GetBridgePlacer() == nullptr);   // none before the load's first production
		CHECK(p.settle(10000) && p.productions == 1);
		std::shared_ptr<const BridgePlacer> pl = GetBridgePlacer();
		CHECK(pl != nullptr && pl == p.bridgePlacer() && pl->generation() == 1 && p.bridgePlacers == 1);
		CHECK(log.count("roadlayout: bridges: placer 1 in force") == 1);
		if(pl)
		{
			const BridgePlaceResult r = pl->place(rows, vb.data(), vb.size(), 20);
			CHECK(r.move == BridgeMove::Move && !r.fitFailed && fabsf(r.turnDeg + 40.0f) < 0.5f && r.edgeKey == (4u * W + 3) * 6 + 1);
			// the mesh's centre lands on the edge's middle in the world (iso - (ox, oy))
			CHECK(fabsf(r.rows[12] - (cx + 32.0f - ox)) < 0.05f && fabsf(r.rows[13] - (cy * rx::kIsoY - oy)) < 0.05f && r.rows[14] == 0);
			// negative: the edge (3,4)-(3,5) has no road of ours: dropped; a mesh with no long axis: kept, fit failed
			float up[16];
			memcpy(up, rows, sizeof(up));
			up[12] = cx + 16.0f - ox;
			up[13] = cy * rx::kIsoY + 27.7f - oy;
			CHECK(pl->place(up, vb.data(), vb.size(), 20).move == BridgeMove::Drop);
			const std::vector<uint8_t> dot(20 * 3, 0);
			const BridgePlaceResult f = pl->place(rows, dot.data(), dot.size(), 20);
			CHECK(f.fitFailed && f.move == BridgeMove::Keep && memcmp(f.rows, rows, sizeof(rows)) == 0);
		}
		// a batch that changes the bands: a new placer (generation 2)
		src.rec[4 * W + 9].route = 0;
		src.rec[4 * W + 9].routeState = 0;
		SrvFeed::Batch b;
		b.snapshotGen = src.gen;
		b.width = W;
		b.height = H;
		b.changedPlots.push_back(4 * W + 9);
		CHECK(p.onBatch(b) && p.settle(10000) && p.productions == 2);
		CHECK(GetBridgePlacer() != nullptr && GetBridgePlacer()->generation() == 2);
		// the field's frame moves within the load: republished in the new frame
		p.setWorld(kWorld, 1, false, ox + 64.0f, oy);
		CHECK(GetBridgePlacer() != nullptr && GetBridgePlacer()->generation() == 3 && p.bridgePlacer()->ox() == ox + 64.0f);
		// a new load: withdrawn until its first production
		p.setWorld(kWorld, 2, false, ox, oy);
		CHECK(GetBridgePlacer() == nullptr && p.bridgePlacer() == nullptr);
		CHECK(p.settle(10000) && GetBridgePlacer() != nullptr);
	}
	CHECK(GetBridgePlacer() == nullptr);   // the producer's destructor withdrew its placer
	// RoadLayout 0: no producer, no placer (the model layer draws the bridges as tapped)
	{
		RoadLayoutProducer q;
		CHECK(GetBridgePlacer() == nullptr && q.bridgePlacer() == nullptr);
	}
	CHECK(IsBridgeTexture("bridges_diff.dds") && IsBridgeTexture("Bridges_Diff.DDS") && !IsBridgeTexture("bridges_sref.dds") &&
	      !IsBridgeTexture("great_wall_diff.dds") && !IsBridgeTexture(""));
}

// Ticket 0892 (D328): FixPillageAtOnce for our layout. 1 (the default): a pillage and a repair change the plot's band at
// once; 0: the band keeps the pillaged state the load's first read saw until a new load; a plot whose route goes and comes
// back is made afresh. The choice is read from RoadLayoutChoiceSlot() when the producer is made.
static rx::Band BandAt(const RoadLayoutProducer& p, uint32_t x, uint32_t y) { return (rx::Band)p.input().plots[y * W + x].band; }

void TestPillageLatch()
{
	const RoadLayoutChoice saved = RoadLayoutChoiceSlot();
	SceneRoadsOptions o;
	o.threaded = false;
	SrvFeed::Batch b;
	b.width = W;
	b.height = H;
	b.changedPlots.push_back(4 * W + 4);
	for(int atOnce = 1; atOnce >= 0; --atOnce)
	{
		RoadLayoutChoiceSlot() = saved;
		RoadLayoutChoiceSlot().pillageAtOnce = atOnce;
		Log log;
		TableSrc src;
		src.rec = Table();
		src.rec[4 * W + 7].routeState = 2;   // (7,4) pillaged in the save
		RoadLayoutProducer p;
		p.setLog(&Log::Fn, &log);
		p.setOptions(o);
		p.setTable(src.fn());
		CHECK(p.choice().pillageAtOnce == atOnce);
		CHECK((RoadLayoutChoiceText(p.choice()).find("FixPillageAtOnce 0") != std::string::npos) == (atOnce == 0));
		p.setWorld(kWorld, 1, false, 0.0f, 0.0f);
		CHECK(p.settle(5000) && p.productions == 1);
		CHECK(BandAt(p, 4, 4) == rx::kBandRoad && BandAt(p, 7, 4) == rx::kBandRoadPillaged);   // the load's state either way
		// pillage (4,4) and the railroad (5,6) (the pillaged bit), repair (7,4)
		src.rec[4 * W + 4].routeState = 2;
		src.rec[6 * W + 5].flags |= 4;
		src.rec[4 * W + 7].routeState = 0;
		b.snapshotGen = src.gen;
		const bool changed = p.onBatch(b);
		CHECK(changed == (atOnce == 1));   // off: every band held, so nothing to produce (negative of on)
		CHECK(p.settle(5000) && p.productions == (atOnce ? 2 : 1));
		if(atOnce)
		{
			CHECK(BandAt(p, 4, 4) == rx::kBandRoadPillaged && BandAt(p, 5, 6) == rx::kBandRailPillaged &&
			      BandAt(p, 7, 4) == rx::kBandRoad);
			CHECK(p.pillageHeld == 0);
		}
		else
		{
			CHECK(BandAt(p, 4, 4) == rx::kBandRoad && BandAt(p, 5, 6) == rx::kBandRail && BandAt(p, 7, 4) == rx::kBandRoadPillaged);
			CHECK(p.pillageHeld == 3);
			// another change still reads through: (8,4) road to railroad, its pillaged state unchanged
			src.rec[4 * W + 8].route = 1;
			src.rec[4 * W + 8].routeState = 1;
			CHECK(p.onBatch(b) && p.settle(5000) && p.productions == 2 && BandAt(p, 8, 4) == rx::kBandRail);
			CHECK(log.count("held at the load's pillaged state (FixPillageAtOnce 0)") == 1);
			// the route of (4,4) removed and built again pillaged: made afresh, so drawn pillaged
			src.rec[4 * W + 4].route = -1;
			src.rec[4 * W + 4].routeState = 8;
			CHECK(p.onBatch(b) && p.settle(5000) && BandAt(p, 4, 4) == rx::kBandNone);
			src.rec[4 * W + 4].route = 0;
			src.rec[4 * W + 4].routeState = 2;
			CHECK(p.onBatch(b) && p.settle(5000) && BandAt(p, 4, 4) == rx::kBandRoadPillaged);
			// a new load: every plot as the table has it now
			p.setWorld(kWorld, 2, false, 0.0f, 0.0f);
			CHECK(p.settle(5000));
			CHECK(BandAt(p, 5, 6) == rx::kBandRailPillaged && BandAt(p, 7, 4) == rx::kBandRoad && p.pillageHeld == 0);
		}
	}
	RoadLayoutChoiceSlot() = saved;
}

// Ticket 0979: the rubble silhouettes. loadRubbleFrom reads the route albedo through the given reader (on the worker when
// threaded); productions wait for it, so the first one already has them; a failed read is LOUD and the stamps keep the
// keep-outs alone. The albedo here is a synthetic DXT3 (a clear 512 x 256 texture with an opaque rectangle inside the
// railroad's rubble box): no game file (D83).
static std::vector<uint8_t> SyntheticAlbedo()
{
	const uint32_t tw = 512, th = 256;
	std::vector<uint8_t> b(128, 0);
	auto put = [&b](size_t off, uint32_t v) { memcpy(b.data() + off, &v, 4); };
	memcpy(b.data(), "DDS ", 4);
	put(4, 124);
	put(12, th);
	put(16, tw);
	put(76, 32);
	put(80, 4);
	memcpy(b.data() + 84, "DXT3", 4);
	for(uint32_t by = 0; by < th / 4; ++by)
		for(uint32_t bx = 0; bx < tw / 4; ++bx)
		{
			uint8_t blk[16] = {0};
			for(int i = 0; i < 16; ++i)
			{
				const uint32_t x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
				if(x >= 200 && x < 260 && y >= 152 && y < 188)
					blk[i / 2] |= (uint8_t)(15 << (4 * (i & 1)));
			}
			b.insert(b.end(), blk, blk + 16);
		}
	return b;
}

struct RubbleCount
{
	int tris = 0, outside = 0;
};
static RubbleCount RailRubble(const RoadLayoutProducer& p, uint32_t plot, const rx::RubbleSilhouette& sh)
{
	RubbleCount c;
	const rx::RubbleLook* rb = rx::rubbleLook(rx::kBandRailPillaged);
	const rx::RoadDecals& r = p.decals();
	for(size_t k = 0; k < r.decals.size(); ++k)
	{
		if(r.owner[k] != plot)
			continue;
		const c5r::decal::Decal& d = r.decals[k];
		for(uint32_t v = d.firstVertex; v + 2 < d.firstVertex + d.vertexCount; v += 3)
		{
			float uc = 0, vc = 0;
			for(uint32_t e = 0; e < 3; ++e)
			{
				uc += c5r::bake::halfToFloat(r.vertices[v + e].u) / 3;
				vc += c5r::bake::halfToFloat(r.vertices[v + e].v) / 3;
			}
			if(!(uc > rb->u0 && uc < rb->u1 && vc > rb->v0 && vc < rb->v1))
				continue;
			c.tris++;
			c.outside += sh.filled(uc, vc) ? 0 : 1;
		}
	}
	return c;
}

void TestRubbleSilhouette(bool threaded)
{
	const std::vector<uint8_t> dds = SyntheticAlbedo();
	rx::RubbleSilhouettes ref;
	CHECK(rx::rubbleSilhouettesFromDds(dds.data(), dds.size(), ref).ok());
	SceneRoadsOptions o;
	o.threaded = threaded;
	const uint32_t plot = 6 * W + 5;   // the railroad's middle plot, pillaged
	RubbleCount with, without;
	for(int ok = 1; ok >= 0; --ok)
	{
		Log log;
		TableSrc src;
		src.rec = Table();
		src.rec[plot].flags |= 4;
		RoadLayoutProducer p;
		p.setLog(&Log::Fn, &log);
		p.setOptions(o);
		p.setTable(src.fn());
		int reads = 0;
		std::string asked;
		p.loadRubbleFrom([&](const char* name, std::vector<uint8_t>& bytes, std::string& origin, std::string& why) -> bool {
			reads++;
			asked = name;
			if(!ok)
				return why = "test: no such file", false;
			bytes = dds;
			origin = "test";
			return true;
		});
		CHECK(p.rubblePending() == threaded);   // not threaded: read at once
		p.setWorld(kWorld, 1, false, 0.0f, 0.0f);
		CHECK(p.settle(5000));
		CHECK(!p.rubblePending() && reads == 1 && asked == rx::kRouteTextures[0]);
		CHECK(p.productions == 1);   // the first production waited for the read (none made without it)
		CHECK(p.rubbleLoads == 1 && p.rubbleErrors == (ok ? 0 : 1));
		CHECK((p.style().rubble != nullptr) == (ok == 1));
		CHECK(log.count("roadlayout: rubble silhouettes from test") == ok);
		CHECK(log.count("LOUD: roadlayout: no rubble silhouettes") == 1 - ok);
		char tl[1024];
		p.totalsLine(tl, sizeof(tl));
		CHECK(strstr(tl, ok ? "rubble_silhouettes=1 rubble_reads=1 rubble_err=0" : "rubble_silhouettes=0 rubble_reads=1 rubble_err=1") != nullptr);
		(ok ? with : without) = RailRubble(p, plot, ref.band[1]);
		// a null reader: nothing pending, nothing read
		RoadLayoutProducer q;
		q.setOptions(o);
		q.loadRubbleFrom(nullptr);
		CHECK(!q.rubblePending() && q.rubbleLoads == 0);
	}
	// with the silhouette every rubble triangle lies inside it; without it (the failed read) the stamp covers clear texels
	CHECK(with.tris > 0 && with.outside == 0);
	CHECK(without.tris > 0 && without.outside > 0);
}

void TestFactory()
{
	std::unique_ptr<SceneRoads> r = MakeSceneRoadsImpl();
	CHECK(r != nullptr);
	CHECK(g_rf != nullptr && MakeSceneRoads() != nullptr);   // srv_extras.cpp's registrar ran at start-up
}

// ---- ticket 4936: RoadClearance's footprints through the slot ----

// a rigid post: a box of half sizes hw x hh (z 0..10) whose origin stands at iso (x, y) (world = iso with ox = oy = 0)
ClearancePost BoxPost(float x, float y, float hw, float hh, uint32_t file)
{
	std::shared_ptr<ClearancePoints> pts = std::make_shared<ClearancePoints>();
	for(int k = 0; k < 8; ++k)
	{
		pts->xyz.push_back((k & 1) ? hw : -hw);
		pts->xyz.push_back((k & 2) ? hh : -hh);
		pts->xyz.push_back((k & 4) ? 10.0f : 0.0f);
	}
	ClearancePost p;
	p.pts = pts;
	p.rows = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, 0, 1};
	p.file = file;
	p.kind = kClearImprovement;
	return p;
}

// a skinned post (an animal): one bone, translated to iso (x, y)
ClearancePost AnimalPost(float x, float y, uint32_t file)
{
	std::shared_ptr<ClearancePoints> pts = std::make_shared<ClearancePoints>();
	for(int k = 0; k < 4; ++k)
	{
		pts->xyz.push_back((k & 1) ? 2.0f : -2.0f);
		pts->xyz.push_back((k & 2) ? 1.5f : -1.5f);
		pts->xyz.push_back(0.0f);
		pts->bone.push_back(0);
	}
	ClearancePost p;
	p.pts = pts;
	p.rows.assign(384, 0.0f);
	for(int b = 0; b < 32; ++b)
	{   // every bone the same 3 x 4 transform: identity with the translation in w
		p.rows[12 * b + 0] = 1;
		p.rows[12 * b + 3] = x;
		p.rows[12 * b + 5] = 1;
		p.rows[12 * b + 7] = y;
		p.rows[12 * b + 10] = 1;
	}
	p.file = file;
	p.kind = kClearResource;
	return p;
}

void IsoCentre(int x, int y, float& ix, float& iy)
{
	rx::plotCentre(x, y, ix, iy);
	iy *= rx::kIsoY;
}

size_t PostOne(const ClearancePost& p)
{
	uint64_t epoch = 0;
	ClearanceArmed(epoch);
	std::vector<ClearancePost> v(1, p);
	return PostClearance(v, epoch);
}

void TestClearance(bool threaded)
{
	uint64_t epoch = 0;
	CHECK(!ClearanceArmed(epoch));   // no producer with the rule: nothing is wanted
	{
		RoadLayoutProducer off;   // RoadLayout without the rule: never armed (negative)
		CHECK(!ClearanceArmed(epoch) && PostOne(BoxPost(0, 0, 1, 1, 1)) == 0);
	}
	const RoadLayoutChoice keep = RoadLayoutChoiceSlot();
	RoadLayoutChoiceSlot().clearance = 1;
	{
		Log log;
		TableSrc src;
		src.rec = Table();
		RoadLayoutProducer p;
		RoadLayoutChoiceSlot() = keep;   // the producer read the choice when made
		CHECK(p.clearanceOn() && ClearanceArmed(epoch));
		p.setLog(&Log::Fn, &log);
		SceneRoadsOptions o;
		o.threaded = threaded;
		p.setOptions(o);
		p.setTable(src.fn());
		p.setWorld(kWorld, 1, false, 0.0f, 0.0f);
		CHECK(log.count("RoadClearance 1 (pass points kept off") == 1);
		CHECK(p.settle(10000) && p.productions == 1 && p.lastClearance.plots == 0);
		CHECK(log.count("no model tap frame") == 0);   // not before clearNoTapMs (30 s by default)
		CHECK(log.count("roadlayout: clearance: 0 route plots") == 0);   // no line while the rule did nothing
		p.clearNoTapMs = 0;
		p.refresh();
		CHECK(log.count("no model tap frame") == 1);   // the one line without the model tap
		p.refresh();
		CHECK(log.count("no model tap frame") == 1);   // once
		std::vector<RoadsChange> ch;
		p.takeDecalChanges(ch);
		// a farm building at the centre of road plot (3,4): taken, a footprint, the roads laid out again, the pass point moved
		float cx, cy;
		IsoCentre(3, 4, cx, cy);
		CHECK(PostOne(BoxPost(cx, cy, 5.0f, 4.0f, 7)) == 1);
		CHECK(p.settle(10000));
		CHECK(p.clearPosts == 1 && p.clearanceTable() && p.clearanceTable()->hulls() == 1 && p.productions == 2);
		CHECK(p.lastClearance.plots == 1 && p.lastClearance.hit == 1 && p.lastClearance.moved == 1 && p.lastClearance.unresolved == 0);
		CHECK(log.count("roadlayout: clearance: 1 model footprints") == 1 && log.count("1 pass points moved") == 1);
		CHECK(p.decals().movedPlots == std::vector<uint32_t>(1, 4 * W + 3));
		CHECK(p.takeDecalChanges(ch) && !ch.empty());
		// the same model again, and a model on a plot without a route and away from one: kept, no production (negative)
		CHECK(PostOne(BoxPost(cx, cy, 5.0f, 4.0f, 7)) == 1);
		float fx, fy;
		IsoCentre(10, 0, fx, fy);
		CHECK(PostOne(BoxPost(fx, fy, 3.0f, 3.0f, 8)) == 1);
		CHECK(p.settle(10000) && p.clearanceTable()->hulls() == 2 && p.productions == 2);
		// bad posts: rows of the wrong size, off the map, no points: counted, nothing kept
		ClearancePost bad = BoxPost(cx, cy, 1, 1, 9);
		bad.rows.resize(12);
		CHECK(PostOne(bad) == 1);
		CHECK(PostOne(BoxPost(-900.0f, cy, 1, 1, 9)) == 1);
		bad = BoxPost(cx, cy, 1, 1, 9);
		bad.pts.reset();
		CHECK(PostOne(bad) == 1);
		CHECK(p.settle(10000) && p.clearBadPosts == 3 && p.clearanceTable()->hulls() == 2);
		// an animal on the railroad plot (5,6) seen in three poses: one footprint (the hull of the poses)
		float ax, ay;
		IsoCentre(5, 6, ax, ay);
		for(int k = 0; k < 3; ++k)
			CHECK(PostOne(AnimalPost(ax + 2.0f * k, ay, 11)) == 1);
		CHECK(p.settle(10000) && p.clearanceTable()->hulls() == 3);
		uint32_t h0 = 0, h1 = 0;
		CHECK(p.clearanceTable()->hullsOf(6 * W + 5, h0, h1) && h1 - h0 == 1);
		CHECK(p.productions == 3 && p.decals().movedPlots.size() == 2);   // the railroad keeps off the animal too
		CHECK(p.lastClearance.memoHits >= 1 && p.lastClearance.memoHits < p.lastClearance.plots);   // (3,4) from the memo, (5,6) searched
		// the live smoke of 2026-12-01: an animal's later poses (past kSkinnedPoses) change nothing, so no re-lay
		const int64_t relays = p.clearRelays;
		CHECK(PostOne(AnimalPost(ax + 6.0f, ay, 11)) == 1);   // the 4th pose: joined
		CHECK(p.settle(10000) && p.clearRelays == relays + 1);
		for(int k = 0; k < 3; ++k)
			CHECK(PostOne(AnimalPost(ax - 6.0f - 3.0f * k, ay + 2.0f, 11)) == 1);   // 5th-7th: ignored
		CHECK(p.settle(10000) && p.clearRelays == relays + 1);
		CHECK(log.count("re-lays since the last line") >= 1);
		// the feed: the improvement on (3,4) goes: its footprint is dropped, the layer posts afresh (a new epoch), the roads
		// are laid out again with the pass point back in the centre
		uint64_t before = 0;
		const int64_t prodDrop = p.productions;
		ClearanceArmed(before);
		src.rec[4 * W + 3].improvement = 4;
		src.gen++;
		SrvFeed::Batch b;
		b.snapshotGen = src.gen;
		b.width = W;
		b.height = H;
		p.onBatch(b);
		CHECK(p.settle(10000));
		uint64_t after = 0;
		CHECK(ClearanceArmed(after) && after != before);
		CHECK(p.clearDropPlots == 1 && !p.clearanceTable()->hullsOf(4 * W + 3, h0, h1) && p.clearanceTable()->hulls() == 2);
		CHECK(p.productions == prodDrop + 1 && p.decals().movedPlots == std::vector<uint32_t>(1, 6 * W + 5));
		// a post of the old epoch is not taken
		std::vector<ClearancePost> old(1, BoxPost(cx, cy, 5.0f, 4.0f, 7));
		CHECK(PostClearance(old, before) == 0);
		// city blocks on road plot (7,4): kept as a city footprint, never a reason to move (no production changes anything)
		float kx, ky;
		IsoCentre(7, 4, kx, ky);
		ClearancePost city = BoxPost(kx, ky, 6.0f, 6.0f, 12);
		city.kind = kClearCity;
		CHECK(PostOne(city) == 1);
		const int64_t prodBefore = p.productions;
		CHECK(p.settle(10000) && p.clearanceTable()->hulls() == 3 && p.clearanceTable()->hullsOf(4 * W + 7, h0, h1) &&
		      p.clearanceTable()->hullKind[h0] == rx::kHullCity);
		CHECK(p.productions == prodBefore && p.decals().movedPlots == std::vector<uint32_t>(1, 6 * W + 5));
		// a new load: a new epoch, the table dropped, the store starts afresh
		p.setWorld(kWorld, 2, false, 0.0f, 0.0f);
		CHECK(!p.clearanceTable());
		CHECK(PostOne(BoxPost(cx, cy, 5.0f, 4.0f, 7)) == 1);
		CHECK(p.settle(10000) && p.clearanceTable() && p.clearanceTable()->hulls() == 1 && p.decals().movedPlots.size() == 1);
		char tl[2048];
		p.totalsLine(tl, sizeof(tl));
		CHECK(strstr(tl, " clear_posts=") != nullptr && strstr(tl, " clear_moved=1") != nullptr);
	}
	CHECK(!ClearanceArmed(epoch));   // the producer went: disarmed
	CHECK(PostOne(BoxPost(0, 0, 1, 1, 1)) == 0);
	{   // the totals line without the rule is as before (negative)
		RoadLayoutProducer q;
		char tl[2048];
		q.totalsLine(tl, sizeof(tl));
		CHECK(strstr(tl, "clear_posts") == nullptr);
	}
	// a wrapped map: a model whose origin lies just west of x = 0 belongs to a plot of the map, its hull moved with it
	{
		uint32_t plot = 0;
		float anchor[2];
		std::vector<float> hull;
		float x0, y0;
		IsoCentre(0, 4, x0, y0);
		const ClearancePost w = BoxPost(-3.0f, y0, 2.0f, 2.0f, 1);
		CHECK(RoadLayoutProducer::FootprintOfPost(w, W, H, true, 0.0f, 0.0f, plot, anchor, hull));
		CHECK(plot / W == 4 && (plot % W == 0 || plot % W == W - 1) && anchor[0] > 0.0f && anchor[0] < 64.0f * W);
		bool inRange = true;
		for(size_t i = 0; i < hull.size(); i += 2)
			inRange = inRange && hull[i] > 64.0f * W - 10.0f;
		CHECK(inRange);
		// not wrapped: just west of x = 0 is plot (0, 4) itself, far west is off the map
		CHECK(RoadLayoutProducer::FootprintOfPost(w, W, H, false, 0.0f, 0.0f, plot, anchor, hull) && plot == 4 * W);
		CHECK(!RoadLayoutProducer::FootprintOfPost(BoxPost(-200.0f, y0, 2.0f, 2.0f, 1), W, H, false, 0.0f, 0.0f, plot, anchor, hull));
		// the field's frame: iso = world + (ox, oy)
		IsoCentre(3, 4, x0, y0);
		CHECK(RoadLayoutProducer::FootprintOfPost(BoxPost(x0 - 100.0f, y0 - 50.0f, 2.0f, 2.0f, 1), W, H, false, 100.0f, 50.0f, plot, anchor,
		                                          hull) && plot == 4 * W + 3);
	}
}

int main()
{
	TestStyleAndTable();
	TestSpanText();
	TestPlotAt();
	TestProducer(false);
	TestProducer(true);
	TestComposeOnWorker();   // ticket 4934 W1
	TestHoldWithReader();    // ticket 4934 W1
	TestDeterminism();
	TestRestore();
	TestStockClear();
	TestProducerClear();
	TestCutOverlay();
	TestBridgePlacer();
	TestPillageLatch();
	TestRubbleSilhouette(false);
	TestRubbleSilhouette(true);
	TestClearance(false);   // ticket 4936
	TestClearance(true);
	TestFactory();
#ifdef EXTRAS_TEST_INJECT_FAIL
	CHECK(false);
#endif
	printf("test_roads_producer: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
