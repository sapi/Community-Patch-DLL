// unitfeed_fixture.cpp - synthetic scene bundles (format version 5) with the unit feed's records, for unitfeed's tests
// (epic 0375, issue 4457). Written 2026-11-16 for this repository (GPL-3.0-or-later). Every byte this file writes is
// synthetic (D83); the units_db member is the database file named on the command line, copied at run time.
//
//   unitfeed_fixture.exe VARIANT DIR DB   writes the bundle DIR (absent or empty); exit 0 written, 1 failed, 2 usage
//
// Format version 5 (issue 0440; issue 0448 brought the fixture to it): render_units is 1, so the bundle carries the
// units_db member units/gen0000000001.db (DB copied whole, as the recorder copies the database the unit scene opened) and
// the recorder's note kUnitsNoHistoryNote in place of units_history.bin: the controller starts at the span's first frame
// (unitfeed's default --anim-from), so no frame was drawn from the controller before the span ("none recorded", the
// recorder's own words for an empty history).
//
// Variants (the type indices are rows of the catalogue database F:/c5-64bit-work/0327/db/Civ5DebugDatabase.db: Units 83
// UNIT_WARRIOR, 78 UNIT_SPEARMAN; Civilizations 14 ROME, 8 GREECE; PlayerColors 77 ROME, 71 GREECE; Eras 0 ANCIENT):
//   good          loop 1: two creations and a visibility with blend 0.5 s (drainMs 1000), PLOTS, PLAYERS copy, UNITS
//                 first copy; frame 100 (loop 1, nowMs 1200: the fade at 0.4); loop 2: a move with its path and a combat
//                 (PATHS, COMBATS, PLAYERS batch row), UNITS diff; frame 101 (nowMs 1400); loop 3: a plot-state event
//                 only (no unit kind: the scene takes no copy); loop 4: the removal of (1, 1002), UNITS diff; frame 102
//                 (nowMs 1600)
//   nounits       good without any UNITS record (a recording without the scene's copies)
//   extracopy     good plus a UNITS copy after loop 3's drain, which the scene does not take (out of step)
//   missingcopy   good without loop 2's UNITS copy (the scene takes a copy the recording does not hold: out of step)
//   noclock       good with loop 1's drainMs -1
//   toomany       one frame with 4,097 units of player 0 (the .c5units writer's limit is 4,096)
//   aiturn        issue 4774: 0477's recorded AI turn's barbarian fights (two attacks of player 63 on the human's unit
//                 (0, 1046), event ids 54 and 55, barriers), the defender's two SetDamage behind them, then 600 frames
//                 (20 s at 30 per second) for the fights to play
//   aiturnforest  ticket 5052 (T): aiturn with one fog table read after loop 1's PLOTS (caller 3, every plot plains,
//                 revealed and visible), the defender's plot 3 a forest (feature 5, LEAVES)
//   aiturnplains  the same read with no forest (every plot plains, DIRT)
//   nukelong      issue 4729: special's nuke alone (missile 2005, infantry member 3006, a city member) with the frame
//                 clock of c5h-b r1 at its opening (start frame 4.44 s, first advance 6.08 s) and 30 per second after
//                 it: the missile's run, combat ready and attack fall in one frame
//   nuker1        the same with r1's whole recorded frame clock of that fight (frames 142-196 of
//                 F:/c5-64bit-work/0042/w20/anim-r1, 54 frames in 21.07 s), then 30 per second
//   cityshot      ticket 5062 (W107): player 0's city 5 (plot 0) strikes the barbarian Warrior (63, 1045) on plot 3 (a
//                 forest in one fog table read), kind 28 with a[3] = 1 (the attacking city's plot + 1), then 600 frames
//   cityshotnoplot  the same with a[3] = 0 (a recording made before 5062: the attacking city's plot not known)
//   walkembark-out0, walkembark-out1, walkembark-in0, walkembark-in1
//                 ticket 5182: a human Warrior's walk with an embark (out: land to water) or a disembark (in: water to
//                 land), HiddenEmbarks 0 / 1, as recorded live on a test copy (server/evidence/0042/5182/, the block
//                 "5182 RECORDED" below, written by gen5182.py from the capture): the DLL's one call (kind 12 with the
//                 hops so far, kind 21 on the last of them, kind 12 with the rest; 17.7.5's order) in the EXE frame of the
//                 DLL's UnitSetXY, then every kind-6 position and arrival record the proxy's bridge read in its EXE
//                 frame, one bundle frame per EXE frame on the recorded clock; the map is a window of the live map with
//                 its plot centres (hexToWorld fitted to the EXE's HexToWorld of the walk's plots), so the positions are
//                 the recorded floats unchanged; scene.json says render_units_positions exe (mode exe)
#include "srv_scene_bundle.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "vp64_options.h"

// server.exe's SrvOptions() for the render units this program links (every option at its default)
static Vp64Opt::Options g_fixtureOptions;
const Vp64Opt::Options& SrvOptions() { return g_fixtureOptions; }

namespace sb = srvrender::scenebundle;

static SrvFeed::Event Ev(uint32_t seq, uint16_t kind, int plot, int a0, int a1, int a2 = 0, int a3 = 0)
{
	SrvFeed::Event e = {};
	e.seq = seq;
	e.kind = kind;
	e.plot = plot;
	e.turn = 3;
	e.a[0] = a0;
	e.a[1] = a1;
	e.a[2] = a2;
	e.a[3] = a3;
	return e;
}
static SrvFeed::UnitRecord Unit(int owner, int id, int type, int plot, uint32_t seq, uint8_t flags = SrvFeed::kUnitFlagVisible)
{
	SrvFeed::UnitRecord u;
	memset(&u, 0, sizeof(u));
	u.owner = (int8_t)owner;
	u.domain = 2;   // DOMAIN_LAND
	u.facing = 1;
	u.flags = flags;
	u.id = id;
	u.unitType = type;
	u.plot = plot;
	u.damage = 0;
	u.maxHP = 100;
	u.artStyle = -1;
	u.era = 0;
	u.seq = seq;
	return u;
}
static SrvFeed::PlayerRecord Player(int player, int colour, int civ)
{
	SrvFeed::PlayerRecord p;
	memset(&p, 0, sizeof(p));
	p.player = (int8_t)player;
	p.team = (int8_t)player;
	p.alive = 1;
	p.colour = colour;
	p.civilization = civ;
	p.era = 0;
	p.artStyle = 3;
	p.changeGen = 1;
	p.activeTeam = 0;
	return p;
}
static float Bits(int32_t v)
{
	float f;
	memcpy(&f, &v, 4);
	return f;
}
static int32_t FloatBits(float f)
{
	int32_t v;
	memcpy(&v, &f, 4);
	return v;
}

struct Builder
{
	std::vector<uint8_t> feed;
	sb::FeedEncoder enc;
	std::vector<sb::FrameRecord> frames;
	bool ok = true;
	int mapW = 2, mapH = 3;   // ticket 5182: the walk-embark variants' window of the live map (every other variant 2 x 3)
	void put(const std::vector<uint8_t>& r) { feed.insert(feed.end(), r.begin(), r.end()); }
	void drain(uint64_t loop, SrvFeed::Batch b, double drainMs)
	{
		std::vector<uint8_t> r;
		b.width = mapW;
		b.height = mapH;
		b.snapshotGen = 1;
		const c5r::Status st = enc.addDrain(loop, 100 + (int64_t)frames.size(), b, &r, drainMs);
		if(!st.ok())
		{
			printf("fixture: %s\n", st.str().c_str());
			ok = false;
		}
		put(r);
	}
	void units(uint64_t loop, uint32_t caller, const std::vector<SrvFeed::UnitRecord>& t)
	{
		std::vector<uint8_t> r;
		const c5r::Status st = enc.addUnits(loop, caller, 1, t, &r);
		if(!st.ok())
		{
			printf("fixture: %s\n", st.str().c_str());
			ok = false;
		}
		put(r);
	}
	void players(uint64_t loop, const std::vector<SrvFeed::PlayerRecord>& rows)
	{
		std::vector<uint8_t> r;
		if(!enc.addPlayers(loop, rows, &r).ok())
			ok = false;
		put(r);
	}
	void plots(uint64_t loop)
	{
		std::vector<SrvFeed::PlotRecord> t((size_t)(mapW * mapH));
		for(SrvFeed::PlotRecord& p : t)
		{
			memset(&p, 0, sizeof(p));
			p.terrain = 1;
			p.plotType = 2;
			p.feature = -1;
			p.route = -1;
			p.resource = -1;
			p.improvement = -1;
			p.owner = -1;
			p.improvementState = -1;
			p.routeState = -1;
		}
		std::vector<uint8_t> r;
		enc.addPlots(loop, 1, 1, mapW, mapH, t, &r);
		put(r);
	}
	// ticket 5052 (T): a fog scene's table read (PLOTS of caller 3, kPlotsFog: FowScene::readTable's copy), every plot
	// plains (terrain 1, EffectTypeTag DIRT), revealed and visible (fow 3); plot `forest` (if >= 0) with feature 5
	// (FEATURE_FOREST, EffectTypeTag LEAVES, in the catalogue database)
	void fogPlots(uint64_t loop, int forest)
	{
		std::vector<SrvFeed::PlotRecord> t(6);
		for(size_t i = 0; i < t.size(); ++i)
		{
			SrvFeed::PlotRecord& p = t[i];
			memset(&p, 0, sizeof(p));
			p.terrain = 1;
			p.plotType = 2;
			p.feature = (int8_t)((int)i == forest ? 5 : -1);
			p.route = -1;
			p.resource = -1;
			p.improvement = -1;
			p.owner = -1;
			p.fow = 3;
			p.improvementState = -1;
			p.routeState = -1;
		}
		std::vector<uint8_t> r;
		enc.addPlots(loop, 3, 1, 2, 3, t, &r);
		put(r);
	}
	void frame(uint64_t loop, double nowMs)
	{
		sb::FrameRecord f;
		memset(&f, 0, sizeof(f));
		f.frameId = 100 + (int64_t)frames.size();
		f.loopIter = loop;
		f.nowMs = nowMs;
		f.width = 8;
		f.height = 4;
		frames.push_back(f);
	}
};

static std::vector<uint8_t> Heightfield()
{
	c5r::heightfield::HeightGrid g;
	g.mapW = 2;
	g.mapH = 3 + 4;          // the map's rows plus the 4 margin rows of a tap (placement refuses mapH <= 4)
	g.samplesX = 128;
	g.samplesY = 7 * 64;
	g.wrapX = false;
	g.ox = 0;
	g.oy = 0;
	g.waterZ = 10.0f;
	g.mapSeed = 7;
	g.hexToWorld[0] = 1;
	g.hexToWorld[5] = 1;
	g.h.assign((size_t)g.samplesX * g.samplesY, 1000);
	std::vector<uint8_t> out;
	c5r::heightfield::writeTap(g, out);
	return out;
}

// ---- ticket 5182: the recorded walk embarks ---------------------------------------------------------------------------
// One record of a case: in EXE frame `frame` (counted from the case's first frame), kind 0 a kind-6 position, 1 a kind-6
// arrival (the bridge's UnitMoveQueueChanged(false) record with the unit's last position), 2 the DLL's call (the batch of
// kind 12 / 21 / 12; x, y, z unused), 3 the EXE's model swap (SerialEventUnitDestroyed; for the runner, not in the feed).
struct Rec5182
{
	int frame;
	int kind;
	float x, y, z;
};
struct Case5182
{
	const char* name;
	int mapW, mapH;          // the window of the live map (the window's plot (x, y) = the live plot (x + ox, y + oy), oy even)
	float m[6];              // hexToWorld [0], [4], [12], [1], [5], [13] of the window (sx = sy = 1, ox = oy = 0)
	int start;               // the unit's plot before the walk (window plot index y * mapW + x)
	int embarkedAtStart;     // 1: the case starts embarked (in)
	int hops[8], nHops;      // the first kind 12's path (the hops so far; the last one is the embark plot)
	int embark;              // kind 21's a[2]: 1 embark (out), 0 disembark (in)
	int rest[8], nRest;      // the second kind 12's path
	int nFrames;             // EXE frames of the case
	const double* frameMs;   // the EXE frame clock (ms, os.clock), nFrames values
	const Rec5182* recs;
	int nRecs;
};
// BEGIN 5182 RECORDED (written by server/evidence/0042/5182/gen5182.py from the capture; do not edit by hand)
static const double kMs5182_out0[] = {137073.0000, 137106.0000, 137139.0000, 137172.0000, 137240.0000, 137272.0000, 137304.0000, 137338.0000, 137372.0000, 137405.0000, 137438.0000, 137471.0000, 137505.0000, 137538.0000, 137571.0000, 137605.0000, 137638.0000, 137671.0000, 137704.0000, 137738.0000, 137772.0000, 137804.0000, 137838.0000, 137871.0000, 137904.0000, 137938.0000, 137971.0000, 138005.0000, 138038.0000, 138071.0000, 138105.0000, 138138.0000, 138171.0000, 138204.0000, 138238.0000, 138271.0000, 138305.0000, 138338.0000, 138371.0000, 138405.0000, 138438.0000, 138471.0000, 138505.0000, 138538.0000, 138571.0000, 138605.0000, 138638.0000, 138671.0000, 138704.0000, 138738.0000, 138771.0000, 138805.0000, 138838.0000, 138871.0000, 138904.0000, 138938.0000, 138971.0000, 139005.0000, 139038.0000, 139071.0000, 139104.0000, 139138.0000, 139171.0000, 139205.0000, 139238.0000, 139271.0000, 139305.0000, 139359.0000, 139388.0000, 139417.0000, 139446.0000, 139475.0000, 139504.0000, 139538.0000, 139571.0000, 139605.0000, 139638.0000, 139671.0000, 139704.0000, 139738.0000, 139771.0000, 139805.0000, 139838.0000, 139871.0000, 139905.0000, 139938.0000, 139971.0000, 140004.0000, 140038.0000, 140072.0000, 140104.0000, 140138.0000, 140171.0000, 140205.0000, 140238.0000, 140271.0000, 140304.0000, 140338.0000, 140371.0000, 140404.0000, 140438.0000, 140471.0000, 140504.0000, 140537.0000, 140570.0000, 140603.0000, 140636.0000, 140669.0000, 140702.0000, 140735.0000, 140768.0000, 140801.0000, 140834.0000, 140867.0000, 140900.0000, 140933.0000, 140966.0000, 140999.0000, 141032.0000, 141065.0000, 141098.0000, 141131.0000, 141164.0000, 141197.0000, 141230.0000, 141263.0000, 141296.0000, 141329.0000, 141362.0000, 141395.0000, 141428.0000, 141461.0000};
static const Rec5182 kRec5182_out0[] = {{3, 2, 0.0f, 0.0f, 0.0f}, {4, 0, -1088.00342f, -166.242188f, 12.000001f}, {5, 0, -1083.94727f, -166.242188f, 12.000001f}, {6, 0, -1079.58594f, -166.242096f, 12.000001f}, {7, 0, -1075.28638f, -166.242096f, 12.000001f}, {8, 0, -1071.83008f, -166.241974f, 12.000001f}, {9, 0, -1067.80994f, -166.241898f, 12.000001f}, {10, 0, -1063.698f, -166.241882f, 12.000001f}, {11, 0, -1059.66089f, -166.241791f, 12.000001f}, {12, 0, -1055.60547f, -166.241699f, 12.000001f}, {13, 0, -1051.63525f, -166.24173f, 12.000001f}, {14, 0, -1047.34705f, -166.241638f, 12.000001f}, {15, 0, -1043.49854f, -166.241577f, 12.000001f}, {16, 0, -1039.47607f, -166.241608f, 12.000001f}, {17, 0, -1035.38989f, -166.241455f, 12.000001f}, {18, 0, -1031.36292f, -166.241455f, 12.000001f}, {19, 0, -1027.28418f, -166.24144f, 12.000001f}, {20, 0, -1023.22363f, -166.241348f, 12.000001f}, {21, 0, -1019.21851f, -166.241272f, 12.000001f}, {22, 0, -1015.11719f, -166.241241f, 12.000001f}, {23, 0, -1011.13318f, -166.24118f, 12.000001f}, {24, 0, -1007.09607f, -166.24118f, 12.000001f}, {25, 0, -1002.97449f, -166.24115f, 12.000001f}, {26, 0, -998.981079f, -166.241028f, 12.000001f}, {27, 0, -994.921265f, -166.240967f, 12.000001f}, {28, 0, -990.838623f, -166.240967f, 12.000001f}, {29, 0, -986.783691f, -166.240906f, 12.000001f}, {30, 0, -982.760559f, -166.24086f, 12.000001f}, {31, 0, -978.716187f, -166.240814f, 12.000001f}, {32, 0, -974.709473f, -166.240784f, 12.000001f}, {33, 0, -970.678101f, -166.240723f, 12.000001f}, {34, 0, -966.624878f, -166.240692f, 12.000001f}, {35, 0, -962.573181f, -166.240616f, 12.000001f}, {36, 0, -958.417847f, -166.240601f, 12.000001f}, {37, 0, -954.464233f, -166.24054f, 12.000001f}, {38, 0, -950.414795f, -166.240494f, 12.000001f}, {39, 0, -946.432739f, -166.240417f, 12.000001f}, {40, 0, -942.367554f, -166.240417f, 12.000001f}, {41, 0, -938.300659f, -166.240341f, 12.000001f}, {42, 0, -934.201599f, -166.240295f, 12.000001f}, {43, 0, -930.226685f, -166.240265f, 12.000001f}, {44, 0, -926.100342f, -166.240204f, 12.000001f}, {45, 0, -922.143433f, -166.240173f, 12.000001f}, {46, 0, -918.074219f, -166.240128f, 12.000001f}, {47, 0, -914.025269f, -166.240082f, 12.000001f}, {48, 0, -909.971985f, -166.240021f, 12.000001f}, {49, 0, -905.927063f, -166.23996f, 12.000001f}, {50, 0, -902.018188f, -166.23996f, 12.000001f}, {51, 0, -898.680298f, -166.239868f, 12.000001f}, {52, 0, -896.320801f, -166.239868f, 12.000001f}, {53, 0, -896.00769f, -166.239868f, 12.000001f}, {54, 0, -896.00769f, -166.239868f, 12.000001f}, {55, 0, -896.00769f, -166.239868f, 12.000001f}, {56, 0, -896.00769f, -166.239868f, 12.000001f}, {57, 0, -896.00769f, -166.239868f, 12.000001f}, {58, 0, -896.00769f, -166.239868f, 12.000001f}, {59, 0, -896.00769f, -166.239868f, 12.000001f}, {60, 0, -896.00769f, -166.239868f, 12.000001f}, {61, 0, -896.00769f, -166.239868f, 12.000001f}, {62, 0, -896.00769f, -166.239868f, 12.000001f}, {63, 0, -896.00769f, -166.239868f, 12.000001f}, {64, 0, -896.00769f, -166.239868f, 12.000001f}, {65, 0, -896.00769f, -166.239868f, 12.000001f}, {66, 3, 0.0f, 0.0f, 0.0f}, {66, 1, -896.00769f, -166.239868f, 12.000001f}, {66, 0, -896.00769f, -166.239868f, 12.000001f}, {73, 0, -896.00769f, -166.239868f, 12.000001f}, {74, 0, -893.044434f, -166.239807f, 12.000001f}, {75, 0, -890.032837f, -166.239792f, 12.000001f}, {76, 0, -886.916504f, -166.239746f, 11.999217f}, {77, 0, -884.030396f, -166.239685f, 11.983531f}, {78, 0, -881.072205f, -166.239655f, 11.9090204f}, {79, 0, -878.082031f, -166.239624f, 11.7796087f}, {80, 0, -875.124695f, -166.239594f, 11.5992165f}, {81, 0, -872.094727f, -166.239563f, 11.356864f}, {82, 0, -869.148193f, -166.239502f, 11.0611773f}, {83, 0, -866.119507f, -166.239471f, 10.7090206f}, {84, 0, -863.128723f, -166.239441f, 10.1167316f}, {85, 0, -860.127808f, -166.23938f, 10.1167316f}, {86, 0, -857.167664f, -166.239349f, 10.1167316f}, {87, 0, -854.155884f, -166.239319f, 10.1167316f}, {88, 0, -851.182007f, -166.239258f, 10.1167316f}, {89, 0, -848.185791f, -166.239227f, 10.1167316f}, {90, 0, -845.236267f, -166.239197f, 10.1167316f}, {91, 0, -842.223816f, -166.239136f, 10.1167316f}, {92, 0, -839.245605f, -166.23912f, 10.1167316f}, {93, 0, -836.351685f, -166.239075f, 10.1167316f}, {94, 0, -833.935791f, -166.239044f, 10.1167316f}, {95, 0, -832.22876f, -166.239014f, 10.1167316f}, {96, 0, -832.009033f, -166.239014f, 10.1167316f}, {97, 0, -832.009033f, -166.239014f, 10.1167316f}, {98, 0, -832.009033f, -166.239014f, 10.1167316f}, {99, 0, -832.009033f, -166.239014f, 10.1167316f}, {100, 0, -832.009033f, -166.239014f, 10.1167316f}, {101, 1, -832.009033f, -166.239014f, 10.1167316f}, {101, 0, -832.009033f, -166.239014f, 10.1167316f}};
static const Case5182 kCase5182_out0 = {"out0", 7, 3, {63.9985971f, 31.9999935f, -1184.00204f, 0.0008014f, 55.4256144f, -221.668617f}, 8, 0, {9, 10, 11}, 3, 1, {12}, 1, 132, kMs5182_out0, kRec5182_out0, (int)(sizeof(kRec5182_out0) / sizeof(kRec5182_out0[0]))};
static const double kMs5182_out1[] = {168268.0000, 168301.0000, 168334.0000, 168367.0000, 168434.0000, 168466.0000, 168500.0000, 168533.0000, 168566.0000, 168599.0000, 168633.0000, 168666.0000, 168699.0000, 168732.0000, 168766.0000, 168800.0000, 168833.0000, 168866.0000, 168899.0000, 168933.0000, 168966.0000, 168999.0000, 169033.0000, 169066.0000, 169099.0000, 169133.0000, 169166.0000, 169199.0000, 169232.0000, 169266.0000, 169299.0000, 169333.0000, 169366.0000, 169400.0000, 169433.0000, 169466.0000, 169499.0000, 169532.0000, 169566.0000, 169599.0000, 169633.0000, 169666.0000, 169699.0000, 169733.0000, 169766.0000, 169800.0000, 169833.0000, 169866.0000, 169899.0000, 169933.0000, 169966.0000, 170000.0000, 170032.0000, 170066.0000, 170100.0000, 170132.0000, 170166.0000, 170199.0000, 170233.0000, 170266.0000, 170299.0000, 170333.0000, 170366.0000, 170399.0000, 170433.0000, 170466.0000, 170500.0000, 170536.0000, 170568.8000, 170601.6000, 170634.4000, 170667.2000, 170700.0000, 170733.0000, 170766.0000, 170799.0000, 170833.0000, 170866.0000, 170899.0000, 170933.0000, 170966.0000, 170999.0000, 171033.0000, 171066.0000, 171099.0000, 171133.0000, 171166.0000, 171200.0000, 171233.0000, 171266.0000, 171299.0000, 171333.0000, 171366.0000, 171400.0000, 171433.0000, 171466.0000, 171499.0000, 171533.0000, 171566.0000, 171600.0000, 171633.0000, 171666.0000, 171699.0000, 171732.0000, 171765.0000, 171798.0000, 171831.0000, 171864.0000, 171897.0000, 171930.0000, 171963.0000, 171996.0000, 172029.0000, 172062.0000, 172095.0000, 172128.0000, 172161.0000, 172194.0000, 172227.0000, 172260.0000, 172293.0000, 172326.0000, 172359.0000, 172392.0000, 172425.0000, 172458.0000, 172491.0000, 172524.0000, 172557.0000, 172590.0000, 172623.0000, 172656.0000};
static const Rec5182 kRec5182_out1[] = {{3, 2, 0.0f, 0.0f, 0.0f}, {4, 0, 895.957275f, 166.334229f, 18.8925514f}, {5, 0, 900.357666f, 166.340759f, 17.0933361f}, {6, 0, 904.991394f, 166.388672f, 15.293335f}, {7, 0, 909.465332f, 166.511749f, 14.4933338f}, {8, 0, 913.401855f, 166.709534f, 15.0933352f}, {9, 0, 917.565247f, 167.035812f, 15.6925507f}, {10, 0, 921.71283f, 167.506012f, 16.0933361f}, {11, 0, 925.740356f, 168.126068f, 17.6933346f}, {12, 0, 929.767151f, 168.931793f, 17.292551f}, {13, 0, 933.59137f, 169.891983f, 15.292551f}, {14, 0, 937.331604f, 171.036789f, 15.0917664f}, {15, 0, 940.927124f, 172.349518f, 14.8800001f}, {16, 0, 944.507935f, 173.883499f, 15.0752945f}, {17, 0, 947.936523f, 175.582779f, 14.872942f}, {18, 0, 951.290405f, 177.480499f, 13.0823536f}, {19, 0, 954.463745f, 179.505127f, 12.4862757f}, {20, 0, 957.609741f, 181.745941f, 12.4831381f}, {21, 0, 960.648987f, 184.142548f, 12.2815695f}, {22, 0, 963.584106f, 186.682709f, 12.4627457f}, {23, 0, 966.465332f, 189.397766f, 12.6274519f}, {24, 0, 969.237366f, 192.222122f, 12.7749023f}, {25, 0, 971.912964f, 195.147507f, 12.5858831f}, {26, 0, 974.543335f, 198.212891f, 12.0737257f}, {27, 0, 977.138977f, 201.419495f, 12.062746f}, {28, 0, 979.642578f, 204.67836f, 12.0533342f}, {29, 0, 982.098999f, 208.027664f, 12.0533342f}, {30, 0, 984.528259f, 211.479218f, 12.04706f}, {31, 0, 986.920105f, 215.003204f, 12.0376482f}, {32, 0, 989.286865f, 218.602341f, 12.0376482f}, {33, 0, 991.605835f, 222.225357f, 12.0376482f}, {34, 0, 993.87616f, 225.854126f, 12.0376482f}, {35, 0, 996.168945f, 229.589264f, 12.0376482f}, {36, 0, 998.422119f, 233.317932f, 12.0376482f}, {37, 0, 1000.64404f, 237.041382f, 12.0376482f}, {38, 0, 1002.88159f, 240.828354f, 12.0376482f}, {39, 0, 1005.08899f, 244.592422f, 12.031374f}, {40, 0, 1007.34644f, 248.463608f, 12.0266676f}, {41, 0, 1009.53406f, 252.230087f, 12.031374f}, {42, 0, 1011.72418f, 256.010925f, 12.0376482f}, {43, 0, 1013.99274f, 259.933624f, 12.0376482f}, {44, 0, 1016.14526f, 263.659424f, 12.0376482f}, {45, 0, 1018.34979f, 267.476654f, 12.0376482f}, {46, 0, 1020.5246f, 271.243256f, 12.0376482f}, {47, 0, 1022.37848f, 274.454376f, 12.0376482f}, {48, 0, 1023.67731f, 276.704041f, 12.0376482f}, {49, 0, 1023.95581f, 277.186401f, 12.0376482f}, {50, 0, 1023.95581f, 277.186401f, 12.0376482f}, {51, 0, 1023.95581f, 277.186401f, 12.0376482f}, {52, 0, 1023.95581f, 277.186401f, 12.0376482f}, {53, 0, 1023.95581f, 277.186401f, 12.0376482f}, {54, 0, 1023.95581f, 277.186401f, 12.0376482f}, {55, 0, 1023.95581f, 277.186401f, 12.0376482f}, {56, 0, 1023.95581f, 277.186401f, 12.0376482f}, {57, 0, 1023.95581f, 277.186401f, 12.0376482f}, {58, 0, 1023.95581f, 277.186401f, 12.0376482f}, {59, 0, 1023.95581f, 277.186401f, 12.0376482f}, {60, 0, 1023.95581f, 277.186401f, 12.0376482f}, {61, 0, 1023.95581f, 277.186401f, 12.0376482f}, {62, 0, 1023.95581f, 277.186401f, 12.0376482f}, {63, 0, 1023.95581f, 277.186401f, 12.0376482f}, {64, 0, 1023.95581f, 277.186401f, 12.0376482f}, {65, 0, 1023.95581f, 277.186401f, 12.0376482f}, {66, 3, 0.0f, 0.0f, 0.0f}, {66, 1, 1023.95581f, 277.186401f, 12.0376482f}, {66, 0, 1023.95581f, 277.186401f, 12.0376482f}, {73, 0, 1023.95581f, 277.186401f, 12.0376482f}, {74, 0, 1025.47095f, 279.810608f, 12.0376482f}, {75, 0, 1026.97583f, 282.417175f, 12.0376482f}, {76, 0, 1028.50488f, 285.065552f, 12.0376482f}, {77, 0, 1029.93347f, 287.5401f, 12.0376482f}, {78, 0, 1031.42725f, 290.127441f, 12.0376482f}, {79, 0, 1032.91174f, 292.698547f, 12.0172558f}, {80, 0, 1034.41101f, 295.29541f, 11.8705893f}, {81, 0, 1035.91724f, 297.903931f, 11.6556873f}, {82, 0, 1037.40894f, 300.487793f, 11.2862759f}, {83, 0, 1038.90649f, 303.081421f, 10.8752947f}, {84, 0, 1040.39941f, 305.66748f, 10.1458836f}, {85, 0, 1041.87988f, 308.23175f, 10.1167316f}, {86, 0, 1043.3811f, 310.832153f, 10.1167316f}, {87, 0, 1044.86804f, 313.407471f, 10.1167316f}, {88, 0, 1046.37622f, 316.019714f, 10.1167316f}, {89, 0, 1047.88232f, 318.628235f, 10.1167316f}, {90, 0, 1049.36743f, 321.200745f, 10.1167316f}, {91, 0, 1050.84009f, 323.751221f, 10.1167316f}, {92, 0, 1052.3374f, 326.344666f, 10.1167316f}, {93, 0, 1053.79578f, 328.870636f, 10.1167316f}, {94, 0, 1055.01453f, 330.981476f, 10.1167316f}, {95, 0, 1055.86182f, 332.449158f, 10.1167316f}, {96, 0, 1055.95581f, 332.611938f, 10.1167316f}, {97, 0, 1055.95581f, 332.611938f, 10.1167316f}, {98, 0, 1055.95581f, 332.611938f, 10.1167316f}, {99, 0, 1055.95581f, 332.611938f, 10.1167316f}, {100, 0, 1055.95581f, 332.611938f, 10.1167316f}, {101, 1, 1055.95581f, 332.611938f, 10.1167316f}, {101, 0, 1055.95581f, 332.611938f, 10.1167316f}};
static const Case5182 kCase5182_out1 = {"out1", 6, 6, {63.9986094f, 31.9999933f, 799.958666f, 0.00080819845f, 55.4256263f, 110.907902f}, 7, 0, {8, 15, 21}, 3, 1, {28}, 1, 132, kMs5182_out1, kRec5182_out1, (int)(sizeof(kRec5182_out1) / sizeof(kRec5182_out1[0]))};
static const double kMs5182_in0[] = {190940.0000, 190973.0000, 191006.0000, 191039.0000, 191105.0000, 191138.0000, 191171.0000, 191205.0000, 191238.0000, 191271.0000, 191305.0000, 191338.0000, 191371.0000, 191404.0000, 191438.0000, 191471.0000, 191504.0000, 191538.0000, 191571.0000, 191604.0000, 191638.0000, 191671.0000, 191705.0000, 191738.0000, 191771.0000, 191804.0000, 191838.0000, 191871.0000, 191904.0000, 191938.0000, 191971.0000, 192005.0000, 192038.0000, 192071.0000, 192104.0000, 192137.4000, 192170.8000, 192204.2000, 192237.6000, 192271.0000, 192305.0000, 192338.0000, 192371.0000, 192405.0000, 192438.0000, 192471.0000, 192505.0000, 192538.0000, 192571.0000, 192604.0000, 192638.0000, 192671.0000, 192705.0000, 192738.0000, 192771.0000, 192805.0000, 192838.0000, 192871.0000, 192904.0000, 192938.0000, 192971.0000, 193004.0000, 193038.0000, 193071.0000, 193104.0000, 193138.0000, 193171.0000, 193205.0000, 193238.0000, 193271.0000, 193304.0000, 193338.0000, 193371.0000, 193404.0000, 193438.0000, 193471.0000, 193504.0000, 193538.0000, 193571.0000, 193604.0000, 193637.0000, 193670.0000, 193703.0000, 193736.0000, 193769.0000, 193802.0000, 193835.0000, 193868.0000, 193901.0000, 193934.0000, 193967.0000, 194000.0000, 194033.0000, 194066.0000, 194099.0000, 194132.0000, 194165.0000, 194198.0000, 194231.0000, 194264.0000, 194297.0000, 194330.0000, 194363.0000, 194396.0000, 194429.0000, 194462.0000, 194495.0000, 194528.0000, 194561.0000};
static const Rec5182 kRec5182_in0[] = {{3, 2, 0.0f, 0.0f, 0.0f}, {4, 0, -800.009033f, -110.813293f, 10.1167316f}, {5, 0, -801.452148f, -113.312958f, 10.1167316f}, {6, 0, -802.887085f, -115.798187f, 10.1167316f}, {7, 0, -804.327759f, -118.293526f, 10.1167316f}, {8, 0, -805.749756f, -120.756546f, 10.1167316f}, {9, 0, -807.197266f, -123.263779f, 10.1167316f}, {10, 0, -808.620117f, -125.728088f, 10.1167316f}, {11, 0, -810.040649f, -128.188599f, 10.1167316f}, {12, 0, -811.486816f, -130.693451f, 10.1167316f}, {13, 0, -812.912354f, -133.16243f, 10.1167316f}, {14, 0, -814.356934f, -135.664612f, 10.1167316f}, {15, 0, -815.791504f, -138.149353f, 10.1167316f}, {16, 0, -817.226318f, -140.634659f, 10.1167316f}, {17, 0, -818.671875f, -143.138367f, 10.1167316f}, {18, 0, -820.089233f, -145.593262f, 10.1167316f}, {19, 0, -821.542358f, -148.110107f, 10.1167316f}, {20, 0, -822.986694f, -150.611816f, 10.1167316f}, {21, 0, -824.397522f, -153.05542f, 10.1167316f}, {22, 0, -825.845215f, -155.562988f, 10.1167316f}, {23, 0, -827.300781f, -158.084015f, 10.1167316f}, {24, 0, -828.732544f, -160.563965f, 10.1167316f}, {25, 0, -830.12854f, -162.981995f, 10.1167316f}, {26, 0, -831.215332f, -164.864349f, 10.1167316f}, {27, 0, -831.987061f, -166.200867f, 10.1167316f}, {28, 0, -832.009033f, -166.239014f, 10.1167316f}, {29, 0, -832.009033f, -166.239014f, 10.1167316f}, {30, 0, -832.009033f, -166.239014f, 10.1167316f}, {31, 0, -832.009033f, -166.239014f, 10.1167316f}, {32, 0, -832.009033f, -166.239014f, 10.1167316f}, {33, 3, 0.0f, 0.0f, 0.0f}, {33, 1, -832.009033f, -166.239014f, 10.1167316f}, {33, 0, -832.009033f, -166.239014f, 10.1167316f}, {40, 0, -832.009033f, -166.239014f, 10.1167316f}, {41, 0, -833.483093f, -168.792175f, 10.1167316f}, {42, 0, -834.947327f, -171.328247f, 10.1167316f}, {43, 0, -836.472351f, -173.969727f, 10.1167316f}, {44, 0, -837.872314f, -176.394562f, 10.1167316f}, {45, 0, -839.344482f, -178.944214f, 10.1167316f}, {46, 0, -840.80658f, -181.476776f, 10.1167316f}, {47, 0, -842.260254f, -183.994659f, 10.1167316f}, {48, 0, -843.720581f, -186.523956f, 10.5913734f}, {49, 0, -845.174561f, -189.042236f, 11.0831385f}, {50, 0, -846.640442f, -191.581482f, 11.4305887f}, {51, 0, -848.088257f, -194.08905f, 11.7239218f}, {52, 0, -849.562927f, -196.643204f, 11.8941183f}, {53, 0, -851.017578f, -199.162689f, 11.9764709f}, {54, 0, -852.504456f, -201.73822f, 12.000001f}, {55, 0, -853.961182f, -204.261139f, 12.000001f}, {56, 0, -855.404663f, -206.761383f, 12.000001f}, {57, 0, -856.877258f, -209.312027f, 12.000001f}, {58, 0, -858.313965f, -211.800476f, 12.000001f}, {59, 0, -859.788086f, -214.353745f, 12.000001f}, {60, 0, -861.237549f, -216.86438f, 12.000001f}, {61, 0, -862.566772f, -219.166611f, 12.000001f}, {62, 0, -863.564575f, -220.894791f, 12.000001f}, {63, 0, -864.009033f, -221.664612f, 12.000001f}, {64, 0, -864.009033f, -221.664612f, 12.000001f}, {65, 0, -864.009033f, -221.664612f, 12.000001f}, {66, 0, -864.009033f, -221.664612f, 12.000001f}, {67, 0, -864.009033f, -221.664612f, 12.000001f}, {68, 0, -864.009033f, -221.664612f, 12.000001f}, {69, 0, -864.009033f, -221.664612f, 12.000001f}, {70, 0, -864.009033f, -221.664612f, 12.000001f}, {71, 0, -864.009033f, -221.664612f, 12.000001f}, {72, 0, -864.009033f, -221.664612f, 12.000001f}, {73, 0, -864.009033f, -221.664612f, 12.000001f}, {74, 0, -864.009033f, -221.664612f, 12.000001f}, {75, 0, -864.009033f, -221.664612f, 12.000001f}, {76, 0, -864.009033f, -221.664612f, 12.000001f}, {77, 0, -864.009033f, -221.664612f, 12.000001f}, {78, 1, -864.009033f, -221.664612f, 12.000001f}, {78, 0, -864.009033f, -221.664612f, 12.000001f}};
static const Case5182 kCase5182_in0 = {"in0", 4, 6, {63.9986045f, 32.0000051f, -928.009077f, 0.000828297204f, 55.4256344f, -332.515876f}, 18, 1, {13}, 1, 0, {9}, 1, 109, kMs5182_in0, kRec5182_in0, (int)(sizeof(kRec5182_in0) / sizeof(kRec5182_in0[0]))};
static const double kMs5182_in1[] = {197268.0000, 197301.0000, 197334.0000, 197367.0000, 197432.0000, 197466.0000, 197499.0000, 197533.0000, 197566.0000, 197599.0000, 197633.0000, 197666.0000, 197699.0000, 197732.0000, 197766.0000, 197799.0000, 197833.0000, 197866.0000, 197899.0000, 197933.0000, 197966.0000, 197999.0000, 198033.0000, 198066.0000, 198100.0000, 198132.0000, 198166.0000, 198199.0000, 198233.0000, 198266.0000, 198299.0000, 198333.0000, 198366.0000, 198399.0000, 198433.0000, 198466.0000, 198499.0000, 198533.0000, 198566.0000, 198600.0000, 198632.0000, 198666.0000, 198699.0000, 198732.0000, 198766.0000, 198800.0000, 198833.0000, 198867.0000, 198900.2000, 198933.4000, 198966.6000, 198999.8000, 199033.0000, 199066.0000, 199099.0000, 199133.0000, 199166.0000, 199200.0000, 199233.0000, 199266.0000, 199299.0000, 199332.0000, 199366.0000, 199399.0000, 199433.0000, 199466.0000, 199500.0000, 199533.0000, 199566.0000, 199599.0000, 199633.0000, 199666.0000, 199699.0000, 199732.0000, 199766.0000, 199799.0000, 199833.0000, 199866.0000, 199899.0000, 199932.0000, 199967.0000, 199999.0000, 200032.0000, 200066.0000, 200099.0000, 200132.0000, 200166.0000, 200200.0000, 200232.0000, 200266.0000, 200299.0000, 200333.0000, 200366.0000, 200399.0000, 200432.0000, 200465.0000, 200498.0000, 200531.0000, 200564.0000, 200597.0000, 200630.0000, 200663.0000, 200696.0000, 200729.0000, 200762.0000, 200795.0000, 200828.0000, 200861.0000, 200894.0000, 200927.0000, 200960.0000, 200993.0000, 201026.0000, 201059.0000, 201092.0000, 201125.0000, 201158.0000, 201191.0000, 201224.0000, 201257.0000, 201290.0000, 201323.0000};
static const Rec5182 kRec5182_in1[] = {{3, 2, 0.0f, 0.0f, 0.0f}, {4, 0, 1215.95166f, 277.188843f, 10.1167316f}, {5, 0, 1212.07935f, 277.185699f, 10.1167316f}, {6, 0, 1208.19739f, 277.164703f, 10.1167316f}, {7, 0, 1204.28003f, 277.107483f, 10.1167316f}, {8, 0, 1200.46484f, 277.000366f, 10.1167316f}, {9, 0, 1196.65527f, 276.826141f, 10.1167316f}, {10, 0, 1192.93408f, 276.575287f, 10.1167316f}, {11, 0, 1189.22144f, 276.229279f, 10.1167316f}, {12, 0, 1185.57446f, 275.779907f, 10.1167316f}, {13, 0, 1181.97302f, 275.21286f, 10.1167316f}, {14, 0, 1178.49146f, 274.531525f, 10.1167316f}, {15, 0, 1175.05688f, 273.713989f, 10.1167316f}, {16, 0, 1171.73743f, 272.769531f, 10.1167316f}, {17, 0, 1168.42517f, 271.657715f, 10.1167316f}, {18, 0, 1165.24194f, 270.411591f, 10.1167316f}, {19, 0, 1162.17651f, 269.029083f, 10.1167316f}, {20, 0, 1159.10059f, 267.442902f, 10.1167316f}, {21, 0, 1156.21729f, 265.756836f, 10.1167316f}, {22, 0, 1153.41064f, 263.913116f, 10.1167316f}, {23, 0, 1150.66504f, 261.898743f, 10.1167316f}, {24, 0, 1147.99341f, 259.721893f, 10.1167316f}, {25, 0, 1145.4021f, 257.390747f, 10.1167316f}, {26, 0, 1142.93848f, 254.960373f, 10.1167316f}, {27, 0, 1140.52588f, 252.366272f, 10.1167316f}, {28, 0, 1138.22644f, 249.688721f, 10.1167316f}, {29, 0, 1135.95251f, 246.837982f, 10.1167316f}, {30, 0, 1133.72034f, 243.841507f, 10.1167316f}, {31, 0, 1131.59534f, 240.809326f, 10.1167316f}, {32, 0, 1129.50208f, 237.658203f, 10.1167316f}, {33, 0, 1127.4751f, 234.464294f, 10.1167316f}, {34, 0, 1125.45056f, 231.152557f, 10.1167316f}, {35, 0, 1123.48547f, 227.844757f, 10.1167316f}, {36, 0, 1121.7428f, 224.857269f, 10.1167316f}, {37, 0, 1120.44556f, 222.615295f, 10.1167316f}, {38, 0, 1119.95313f, 221.762451f, 10.1167316f}, {39, 0, 1119.95313f, 221.762451f, 10.1167316f}, {40, 0, 1119.95313f, 221.762451f, 10.1167316f}, {41, 0, 1119.95313f, 221.762451f, 10.1167316f}, {42, 0, 1119.95313f, 221.762451f, 10.1167316f}, {43, 0, 1119.95313f, 221.762451f, 10.1167316f}, {44, 0, 1119.95313f, 221.762451f, 10.1167316f}, {45, 0, 1119.95313f, 221.762451f, 10.1167316f}, {46, 3, 0.0f, 0.0f, 0.0f}, {46, 1, 1119.95313f, 221.762451f, 10.1167316f}, {46, 0, 1119.95313f, 221.762451f, 10.1167316f}, {53, 0, 1119.95313f, 221.762451f, 10.1167316f}, {54, 0, 1116.96936f, 221.76239f, 10.1167316f}, {55, 0, 1114.10071f, 221.76239f, 10.1167316f}, {56, 0, 1110.91699f, 221.762344f, 10.1167316f}, {57, 0, 1108.21582f, 221.762314f, 10.1167316f}, {58, 0, 1105.36499f, 221.762283f, 10.1167316f}, {59, 0, 1102.39258f, 221.762238f, 10.1167316f}, {60, 0, 1099.50012f, 221.762207f, 10.1167316f}, {61, 0, 1096.56213f, 221.762207f, 10.1167316f}, {62, 0, 1093.68604f, 221.762146f, 10.1167316f}, {63, 0, 1090.7334f, 221.762115f, 10.1167316f}, {64, 0, 1087.79492f, 221.762085f, 10.1167316f}, {65, 0, 1084.88513f, 221.762054f, 10.1167316f}, {66, 0, 1081.96777f, 221.762024f, 10.1167316f}, {67, 0, 1079.06104f, 221.761963f, 10.1167316f}, {68, 0, 1076.10425f, 221.761963f, 10.4980402f}, {69, 0, 1073.17297f, 221.761932f, 12.0737257f}, {70, 0, 1070.25684f, 221.761902f, 13.3937254f}, {71, 0, 1067.35718f, 221.761841f, 15.023531f}, {72, 0, 1064.41064f, 221.76181f, 16.9466686f}, {73, 0, 1061.50977f, 221.76178f, 18.1851006f}, {74, 0, 1058.87549f, 221.761749f, 19.2823544f}, {75, 0, 1056.82703f, 221.761749f, 19.293335f}, {76, 0, 1055.95459f, 221.761719f, 19.2368641f}, {77, 0, 1055.95459f, 221.761719f, 19.2368641f}, {78, 0, 1055.95459f, 221.761719f, 19.2368641f}, {79, 0, 1055.95459f, 221.761719f, 19.2368641f}, {80, 0, 1055.95459f, 221.761719f, 19.2368641f}, {81, 0, 1055.95459f, 221.761719f, 19.2368641f}, {82, 0, 1055.95459f, 221.761719f, 19.2368641f}, {83, 0, 1055.95459f, 221.761719f, 19.2368641f}, {84, 0, 1055.95459f, 221.761719f, 19.2368641f}, {85, 0, 1055.95459f, 221.761719f, 19.2368641f}, {86, 0, 1055.95459f, 221.761719f, 19.2368641f}, {87, 0, 1055.95459f, 221.761719f, 19.2368641f}, {88, 0, 1055.95459f, 221.761719f, 19.2368641f}, {89, 0, 1055.95459f, 221.761719f, 19.2368641f}, {90, 0, 1055.95459f, 221.761719f, 19.2368641f}, {91, 1, 1055.95459f, 221.761719f, 19.2368641f}, {91, 0, 1055.95459f, 221.761719f, 19.2368641f}};
static const Case5182 kCase5182_in1 = {"in1", 5, 5, {63.998535f, 32.0f, 991.954592f, 0.000786611115f, 55.4256049f, 110.910409f}, 18, 1, {17, 12}, 2, 0, {11}, 1, 122, kMs5182_in1, kRec5182_in1, (int)(sizeof(kRec5182_in1) / sizeof(kRec5182_in1[0]))};
static const Case5182* const kCases5182[] = {&kCase5182_out0, &kCase5182_out1, &kCase5182_in0, &kCase5182_in1};
// END 5182 RECORDED

static const Case5182* Find5182(const std::string& v)
{
	for(const Case5182* c : kCases5182)
		if(c && v == std::string("walkembark-") + c->name)
			return c;
	return nullptr;
}

// The case's height field: its window of the live map (mapH + 4 margin rows as Heightfield()), flat, sx = sy = 1 and the
// fitted hexToWorld, so cu::plotCentre gives the EXE's HexToWorld centre of every plot of the walk
static std::vector<uint8_t> Heightfield5182(const Case5182& c)
{
	c5r::heightfield::HeightGrid g;
	g.mapW = (uint32_t)c.mapW;
	g.mapH = (uint32_t)c.mapH + 4;
	g.samplesX = g.mapW * 64;
	g.samplesY = g.mapH * 64;
	g.wrapX = false;
	g.sx = 1.0f;
	g.sy = 1.0f;
	g.ox = 0;
	g.oy = 0;
	g.waterZ = 10.0f;
	g.mapSeed = 7;
	g.hexToWorld[0] = c.m[0];
	g.hexToWorld[4] = c.m[1];
	g.hexToWorld[12] = c.m[2];
	g.hexToWorld[1] = c.m[3];
	g.hexToWorld[5] = c.m[4];
	g.hexToWorld[13] = c.m[5];
	g.hexToWorld[10] = 1;
	g.hexToWorld[15] = 1;
	g.h.assign((size_t)g.samplesX * g.samplesY, 1000);
	std::vector<uint8_t> out;
	c5r::heightfield::writeTap(g, out);
	return out;
}

// a kind-6 record as the feed carries it (srv_remote.h UiRec::ToEvent): flags 6, plot = the player, turn 1 arrival / 0
// position, a[0] = the unit, a[1..3] = x, y, z (float bits)
static SrvFeed::Event Pos5182(uint32_t seq, int player, int id, const Rec5182& r)
{
	SrvFeed::Event e = {};
	e.seq = seq;
	e.kind = SrvFeed::kUiMirror;
	e.flags = 6;
	e.plot = player;
	e.turn = r.kind == 1 ? 1 : 0;
	e.a[0] = id;
	e.a[1] = FloatBits(r.x);
	e.a[2] = FloatBits(r.y);
	e.a[3] = FloatBits(r.z);
	return e;
}

// Builds the case's feed and frames into B: loop 1 the creation (PLOTS, PLAYERS, UNITS first copy) and a frame; then one
// loop and one frame per recorded EXE frame: that frame's records (the DLL's batch with its UNITS copy, the kind-6
// records in the recorded order) before the frame.
static void Build5182(Builder& B, const Case5182& c)
{
	const int kWarrior = 83, kId = 1101, kOwner = 0;
	B.mapW = c.mapW;
	B.mapH = c.mapH;
	const uint8_t fl0 = (uint8_t)(SrvFeed::kUnitFlagVisible | (c.embarkedAtStart ? SrvFeed::kUnitFlagEmbarked : 0));
	const uint8_t fl1 = (uint8_t)(SrvFeed::kUnitFlagVisible | (c.embark ? SrvFeed::kUnitFlagEmbarked : 0));
	const int dest = c.nRest > 0 ? c.rest[c.nRest - 1] : c.hops[c.nHops - 1];
	uint32_t seq = 1;
	SrvFeed::Batch b1;
	b1.unitTableGen = 1;
	b1.events.push_back(Ev(seq, SrvFeed::kUnitCreated, c.start, kOwner, kId, kWarrior));
	B.drain(1, b1, c.frameMs[0] - 100.0);
	B.plots(1);
	B.players(1, {Player(0, 77, 14)});
	std::vector<SrvFeed::UnitRecord> t1 = {Unit(kOwner, kId, kWarrior, c.start, seq, fl0)};
	B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
	B.frame(1, c.frameMs[0] - 50.0);
	++seq;
	for(int k = 0; k < c.nFrames; ++k)
	{
		// one drain per frame: the frame's records in the recorded order (the DLL's call comes before the EXE shows the walk)
		const uint64_t loop = (uint64_t)k + 2;
		SrvFeed::Batch b;
		b.unitTableGen = 1;
		bool call = false;
		for(int i = 0; i < c.nRecs; ++i)
		{
			const Rec5182& r = c.recs[i];
			if(r.frame != k)
				continue;
			if(r.kind == 2)
			{
				// the DLL's one call (17.7.5 [C]): the hops so far, the embark on the last of them, the rest
				call = true;
				if(c.nHops > 0)
				{
					SrvFeed::PathEntry pe = {seq, (uint32_t)b.pathPlots.size(), (uint32_t)c.nHops};
					b.pathPlots.insert(b.pathPlots.end(), c.hops, c.hops + c.nHops);
					b.paths.push_back(pe);
					b.events.push_back(Ev(seq, SrvFeed::kUnitMoved, c.hops[c.nHops - 1], kOwner, kId, (int)b.paths.size() - 1, c.nHops));
					++seq;
				}
				const int embPlot = c.nHops > 0 ? c.hops[c.nHops - 1] : c.start;
				b.events.push_back(Ev(seq, SrvFeed::kUnitEmbark, embPlot, kOwner, kId, c.embark, 0));
				++seq;
				if(c.nRest > 0)
				{
					SrvFeed::PathEntry pe = {seq, (uint32_t)b.pathPlots.size(), (uint32_t)c.nRest};
					b.pathPlots.insert(b.pathPlots.end(), c.rest, c.rest + c.nRest);
					b.paths.push_back(pe);
					b.events.push_back(Ev(seq, SrvFeed::kUnitMoved, dest, kOwner, kId, (int)b.paths.size() - 1, c.nRest));
					++seq;
				}
			}
			else if(r.kind == 0 || r.kind == 1)
				b.events.push_back(Pos5182(seq++, kOwner, kId, r));
		}
		if(!b.events.empty())
			B.drain(loop, b, c.frameMs[k]);
		if(call)   // the scene's copy of the table after a batch with unit kinds: the unit at the walk's end, its bit after the call
			B.units(loop, srvunits::rec::kUnitsLaterCopy, {Unit(kOwner, kId, kWarrior, dest, seq - 1, fl1)});
		B.frame(loop, c.frameMs[k]);
	}
}

int main(int argc, char** argv)
{
	if(argc != 4)
	{
		printf("usage: unitfeed_fixture.exe good|nounits|extracopy|missingcopy|noclock|toomany|aiturn|aiturnforest|aiturnplains|special|nukelong|nuker1|cityshot|cityshotnoplot|walkembark-out0|walkembark-out1|walkembark-in0|walkembark-in1 DIR DB\n");
		return 2;
	}
	const std::string v = argv[1];
	const Case5182* emb = Find5182(v);   // ticket 5182
	if(!emb && v != "good" && v != "nounits" && v != "extracopy" && v != "missingcopy" && v != "noclock" && v != "toomany" && v != "aiturn" &&
	   v != "aiturnforest" && v != "aiturnplains" && v != "special" && v != "nukelong" && v != "nuker1" && v != "cityshot" &&
	   v != "cityshotnoplot")
	{
		printf("usage: unknown variant %s\n", v.c_str());
		return 2;
	}
	const bool copies = v != "nounits";
	Builder B;
	B.feed.clear();
	sb::EncodeStreamHead(sb::MemberKind::Feed, &B.feed);
	const int kWarrior = 83, kSpearman = 78;
	if(emb)
		Build5182(B, *emb);
	else if(v == "toomany")
	{
		SrvFeed::Batch b;
		b.unitTableGen = 1;
		std::vector<SrvFeed::UnitRecord> t;
		for(uint32_t k = 0; k < 4097; ++k)
		{
			b.events.push_back(Ev(k + 1, SrvFeed::kUnitCreated, (int)(k % 6), 0, 1001 + (int)k, kWarrior));
			t.push_back(Unit(0, 1001 + (int)k, kWarrior, (int)(k % 6), k + 1));
		}
		B.drain(1, b, 1000);
		B.plots(1);
		B.players(1, {Player(0, 77, 14)});
		B.units(1, srvunits::rec::kUnitsFirstCopy, t);
		B.frame(1, 1200);
	}
	else if(v == "aiturn" || v == "aiturnforest" || v == "aiturnplains")
	{
		// Issue 4774: the shape of 0477's recorded AI turn (server/evidence/0477/logs/aiturn-stock-ai1.log, events 123-128:
		// two barbarian attacks on one human unit while the human watched, event ids 54 and 55, the defender's damage 27
		// then 43, the attackers' 0): every fight a barrier (kCombatGameRead set, kCombatActiveTurn clear). The unit types
		// and the owners' art are this fixture's (a spearman defends, warriors attack; player 63 drawn with Greece's row).
		SrvFeed::Batch b1;
		b1.unitTableGen = 1;
		b1.events.push_back(Ev(1, SrvFeed::kUnitCreated, 3, 0, 1046, kSpearman));
		b1.events.push_back(Ev(2, SrvFeed::kUnitCreated, 2, 63, 1045, kWarrior));
		b1.events.push_back(Ev(3, SrvFeed::kUnitCreated, 5, 63, 1049, kWarrior));
		B.drain(1, b1, 1000.0);
		B.plots(1);
		if(v != "aiturn")   // ticket 5052 (T)
			B.fogPlots(1, v == "aiturnforest" ? 3 : -1);
		std::vector<SrvFeed::UnitRecord> t1 = {Unit(0, 1046, kSpearman, 3, 1), Unit(63, 1045, kWarrior, 2, 2), Unit(63, 1049, kWarrior, 5, 3)};
		B.players(1, {Player(0, 77, 14), Player(63, 71, 8)});
		B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
		B.frame(1, 1200);
		SrvFeed::Batch b2;
		b2.unitTableGen = 1;
		const uint16_t flags = SrvFeed::kCombatVisualize | SrvFeed::kCombatGameRead | SrvFeed::kCombatReturnedKnown |
		                       SrvFeed::kCombatDefenderRetaliates;
		const struct { uint32_t seq; int attacker; uint32_t eventId; int finalD, prevD; } fights[2] = {{4, 1045, 54, 27, 0}, {6, 1049, 55, 43, 27}};
		for(const auto& fi : fights)
		{
			b2.events.push_back(Ev(fi.seq, SrvFeed::kUnitCombat, 3, 63, fi.attacker, (int)b2.combats.size(), 0));
			SrvFeed::CombatRecord c;
			memset(&c, 0, sizeof(c));
			c.seq = fi.seq;
			c.kind = SrvFeed::kUnitCombat;
			c.flags = flags;
			c.plot = 3;
			c.attackerOwner = 63;
			c.attackerUnit = fi.attacker;
			c.attackerCity = -1;
			c.defenderOwner = 0;
			c.defenderUnit = 1046;
			c.defenderCity = -1;
			c.finalDamage[0] = 0;
			c.finalDamage[1] = fi.finalD;
			c.returned = fi.eventId;
			b2.combats.push_back(c);
			b2.events.push_back(Ev(fi.seq + 1, SrvFeed::kUnitSetDamage, 3, 0, 1046, fi.finalD, fi.prevD));
		}
		B.drain(2, b2, 1300);
		std::vector<SrvFeed::UnitRecord> t2 = t1;
		t2[0].damage = 43;
		t2[0].seq = 7;
		B.units(2, srvunits::rec::kUnitsLaterCopy, t2);
		for(int k = 0; k < 600; ++k)   // 20 s of frames at 30 per second
			B.frame(2, 1400 + k * (1000.0 / 30.0));
	}
	else if(v == "cityshot" || v == "cityshotnoplot")
	{
		// Ticket 5062 (W107): a city's own ranged strike in the shape the feed writes (srv_remote_feed.cpp OnCombat for
		// GameplayCityCombat, the DLL's GenerateRangedCombatInfo(CvCity&): the city is the attacker, no damage member, the
		// record's plot the target's, retaliate clear, ranged): player 0's city id 5 on plot 0 strikes the barbarian Warrior
		// (63, 1045) on plot 3 (a forest in the fog table read), 30 damage, no kill. cityshot: kind 28's a[3] = plot 0 + 1
		// (the attacking city's plot, 5062); cityshotnoplot: a[3] = 0 (a recording before 5062). Then 600 frames.
		SrvFeed::Batch b1;
		b1.unitTableGen = 1;
		b1.events.push_back(Ev(1, SrvFeed::kUnitCreated, 3, 63, 1045, kWarrior));
		B.drain(1, b1, 1000.0);
		B.plots(1);
		B.fogPlots(1, 3);
		std::vector<SrvFeed::UnitRecord> t1 = {Unit(63, 1045, kWarrior, 3, 1)};
		B.players(1, {Player(0, 77, 14), Player(63, 71, 8)});
		B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
		B.frame(1, 1200);
		SrvFeed::Batch b2;
		b2.unitTableGen = 1;
		const uint16_t flags = SrvFeed::kCombatVisualize | SrvFeed::kCombatGameRead | SrvFeed::kCombatReturnedKnown |
		                       SrvFeed::kCombatRanged;
		b2.events.push_back(Ev(2, SrvFeed::kCityCombat, 3, 0, 5, 0, v == "cityshot" ? 0 + 1 : 0));
		SrvFeed::CombatRecord c;
		memset(&c, 0, sizeof(c));
		c.seq = 2;
		c.kind = SrvFeed::kCityCombat;
		c.flags = flags;
		c.plot = 3;
		c.attackerOwner = 0;
		c.attackerUnit = -1;
		c.attackerCity = 5;
		c.defenderOwner = 63;
		c.defenderUnit = 1045;
		c.defenderCity = -1;
		c.finalDamage[0] = 0;
		c.finalDamage[1] = 30;
		c.returned = 56;
		b2.combats.push_back(c);
		b2.events.push_back(Ev(3, SrvFeed::kUnitSetDamage, 3, 63, 1045, 30, 0));
		B.drain(2, b2, 1300);
		std::vector<SrvFeed::UnitRecord> t2 = t1;
		t2[0].damage = 30;
		t2[0].seq = 3;
		B.units(2, srvunits::rec::kUnitsLaterCopy, t2);
		for(int k = 0; k < 600; ++k)   // 20 s of frames at 30 per second
			B.frame(2, 1400 + k * (1000.0 / 30.0));
	}
	else if(v == "special")
	{
		// Issue 4726: 4777's special fights through the server's adapter, the records in the shape the feed writes since
		// 4726 (catalogue rows: Units 34 UNIT_BOMBER, 16 UNIT_SUBMARINE, 36 UNIT_FIGHTER, 44 UNIT_INFANTRY, 24
		// UNIT_NUCLEAR_MISSILE). Each fight has its own units (none waits for another but the nuke, a barrier):
		//   seq 10 (event id 70) stock bomber on a submarine (0477's series-stock-sub: retaliate set, the damage not known)
		//   seq 12 (event id 71) the same with 0477's fix (retaliate clear, kCombatDamageKnown: the attacker's damage 0)
		//   seq 14 (event id 72) a bomber on infantry intercepted by a fighter (the interceptor's member, 40 dealt; the
		//                        strike aborted: both finals 0)
		//   seq 16 (event id 73) a nuclear missile on plot 4: no defender, one unit damage member (infantry, killed) and a
		//                        city member
		// then 1500 frames (50 s at 30 per second) for the fights to play.
		const int kBomber = 34, kSub = 16, kFighter = 36, kInfantry = 44, kMissile = 24;
		struct U { int owner, id, type, plot, domain; };
		const U us[] = {{0, 2001, kBomber, 0, 1}, {1, 3001, kSub, 1, 0}, {0, 2002, kBomber, 0, 1}, {1, 3002, kSub, 1, 0},
		                {0, 2003, kBomber, 2, 1}, {1, 3003, kInfantry, 3, 2}, {1, 3004, kFighter, 3, 1},
		                {0, 2005, kMissile, 2, 1}, {1, 3006, kInfantry, 4, 2}};
		SrvFeed::Batch b1;
		b1.unitTableGen = 1;
		std::vector<SrvFeed::UnitRecord> t1;
		uint32_t seq = 1;
		for(const U& u : us)
		{
			b1.events.push_back(Ev(seq, SrvFeed::kUnitCreated, u.plot, u.owner, u.id, u.type));
			SrvFeed::UnitRecord r = Unit(u.owner, u.id, u.type, u.plot, seq);
			r.domain = (int8_t)u.domain;
			t1.push_back(r);
			++seq;
		}
		B.drain(1, b1, 1000.0);
		B.plots(1);
		B.players(1, {Player(0, 77, 14), Player(1, 71, 8)});
		B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
		B.frame(1, 1200);
		SrvFeed::Batch b2;
		b2.unitTableGen = 1;
		const uint16_t base = SrvFeed::kCombatVisualize | SrvFeed::kCombatReturnedKnown | SrvFeed::kCombatBombing |
		                      SrvFeed::kCombatRanged;
		auto combat = [&](uint32_t s, int ai, int dob, int di, int plot, uint16_t flags, uint32_t id, int fa, int fd) {
			b2.events.push_back(Ev(s, SrvFeed::kUnitCombat, plot, 0, ai, (int)b2.combats.size(), 0));
			SrvFeed::CombatRecord c;
			memset(&c, 0, sizeof(c));
			c.seq = s;
			c.kind = SrvFeed::kUnitCombat;
			c.flags = flags;
			c.plot = plot;
			c.attackerOwner = 0;
			c.attackerUnit = ai;
			c.attackerCity = -1;
			c.defenderOwner = dob;
			c.defenderUnit = di;
			c.defenderCity = -1;
			c.finalDamage[0] = fa;
			c.finalDamage[1] = fd;
			c.returned = id;
			c.firstMember = (uint32_t)b2.combatMembers.size();
			b2.combats.push_back(c);
			return &b2.combats.back();
		};
		auto member = [&](SrvFeed::CombatRecord* c, int player, int id, uint16_t fl, int dmg, int fin, int maxHp) {
			SrvFeed::CombatMember m;
			memset(&m, 0, sizeof(m));
			m.player = player;
			m.id = id;
			m.flags = fl;
			m.damage = (int16_t)dmg;
			m.finalDamage = (int16_t)fin;
			m.maxHP = (int16_t)maxHp;
			m.x = m.y = -1;
			b2.combatMembers.push_back(m);
			c->nMembers++;
		};
		combat(10, 2001, 1, 3001, 1, base | SrvFeed::kCombatDefenderRetaliates, 70, 0, 30);
		b2.events.push_back(Ev(11, SrvFeed::kUnitSetDamage, 1, 1, 3001, 30, 0));
		SrvFeed::CombatRecord* fix = combat(12, 2002, 1, 3002, 1, base | SrvFeed::kCombatDamageKnown, 71, 0, 30);
		fix->reserved = SrvFeed::CombatDamageWords(0, 30);
		b2.events.push_back(Ev(13, SrvFeed::kUnitSetDamage, 1, 1, 3002, 30, 0));
		SrvFeed::CombatRecord* ic =
		    combat(14, 2003, 1, 3003, 3, base | SrvFeed::kCombatDamageKnown | SrvFeed::kCombatInterceptorMember, 72, 0, 0);
		ic->reserved = SrvFeed::CombatDamageWords(0, 0);
		member(ic, 1, 3004, SrvFeed::kCombatMemberInterceptor, 40, 0, 100);
		SrvFeed::CombatRecord* nk = combat(16, 2005, -1, -1, 4, base, 73, 0, 0);
		nk->nuclearLevel = 1;
		member(nk, 1, 3006, 0, 100, 100, 100);
		member(nk, 1, 4, 1, 80, 80, 300);
		b2.events.push_back(Ev(17, SrvFeed::kUnitSetDamage, 4, 1, 3006, 100, 0));
		B.drain(2, b2, 1300);
		std::vector<SrvFeed::UnitRecord> t2 = t1;
		t2[1].damage = 30;
		t2[1].seq = 11;
		t2[3].damage = 30;
		t2[3].seq = 13;
		t2[8].damage = 100;
		t2[8].seq = 17;
		B.units(2, srvunits::rec::kUnitsLaterCopy, t2);
		for(int k = 0; k < 1500; ++k)
			B.frame(2, 1400 + k * (1000.0 / 30.0));
	}
	else if(v == "nukelong" || v == "nuker1")
	{
		// Issue 4729: the nuke of special (seq 16, event id 73) alone, on r1's frame clock (header)
		const int kInfantry = 44, kMissile = 24;
		SrvFeed::Batch b1;
		b1.unitTableGen = 1;
		std::vector<SrvFeed::UnitRecord> t1;
		b1.events.push_back(Ev(1, SrvFeed::kUnitCreated, 2, 0, 2005, kMissile));
		t1.push_back(Unit(0, 2005, kMissile, 2, 1));
		t1.back().domain = 1;
		b1.events.push_back(Ev(2, SrvFeed::kUnitCreated, 4, 1, 3006, kInfantry));
		t1.push_back(Unit(1, 3006, kInfantry, 4, 2));
		t1.back().domain = 2;
		B.drain(1, b1, 1000.0);
		B.plots(1);
		B.players(1, {Player(0, 77, 14), Player(1, 71, 8)});
		B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
		B.frame(1, 1200);
		SrvFeed::Batch b2;
		b2.unitTableGen = 1;
		b2.events.push_back(Ev(16, SrvFeed::kUnitCombat, 4, 0, 2005, 0, 0));
		SrvFeed::CombatRecord c;
		memset(&c, 0, sizeof(c));
		c.seq = 16;
		c.kind = SrvFeed::kUnitCombat;
		c.flags = SrvFeed::kCombatVisualize | SrvFeed::kCombatReturnedKnown | SrvFeed::kCombatBombing | SrvFeed::kCombatRanged;
		c.plot = 4;
		c.attackerOwner = 0;
		c.attackerUnit = 2005;
		c.attackerCity = -1;
		c.defenderOwner = -1;
		c.defenderUnit = -1;
		c.defenderCity = -1;
		c.returned = 73;
		c.nuclearLevel = 1;
		c.firstMember = 0;
		c.nMembers = 2;
		b2.combats.push_back(c);
		SrvFeed::CombatMember m;
		memset(&m, 0, sizeof(m));
		m.player = 1;
		m.id = 3006;
		m.damage = 100;
		m.finalDamage = 100;
		m.maxHP = 100;
		m.x = m.y = -1;
		b2.combatMembers.push_back(m);
		m.id = 4;
		m.flags = 1;
		m.damage = 80;
		m.finalDamage = 80;
		m.maxHP = 300;
		b2.combatMembers.push_back(m);
		b2.events.push_back(Ev(17, SrvFeed::kUnitSetDamage, 4, 1, 3006, 100, 0));
		B.drain(2, b2, 1300);
		std::vector<SrvFeed::UnitRecord> t2 = t1;
		t2[1].damage = 100;
		t2[1].seq = 17;
		B.units(2, srvunits::rec::kUnitsLaterCopy, t2);
		// r1's server frames (the record's dt, ms): 142 the fight's start, 143 its first advance, ... 196 the limit
		static const double kR1[] = {4443.0, 6080.2, 5243.0, 2805.7, 955.7, 10.4, 6.9,  9.7,  9.4,  11.8, 3.7,  120.3, 11.6, 3.6,
		                             9.3,    7.3,    6.3,    7.7,    7.9,   6.9,  6.4,  6.7,  6.5,  10.8, 10.9, 10.7,  8.1,  9.6,
		                             16.6,   5.5,    27.4,   31.2,   33.8,  31.5, 2.6,  32.0, 32.7, 32.8, 33.4, 33.7,  33.1, 33.5,
		                             33.3,   33.6,   32.8,   33.6,   33.8,  33.9, 32.4, 33.9, 32.6, 33.5, 32.9, 33.0,  4899.8};
		const size_t n = v == "nuker1" ? sizeof(kR1) / sizeof(kR1[0]) : 2;   // nukelong: the start and the 6.08 s advance
		double t = 1400;
		B.frame(2, t);   // the combat is added
		for(size_t k = 0; k < n; ++k)
			B.frame(2, t += kR1[k]);
		for(int k = 0; k < 1200; ++k)   // 40 s at 30 per second
			B.frame(2, t += 1000.0 / 30.0);
	}
	else
	{
		// loop 1
		SrvFeed::Batch b1;
		b1.unitTableGen = 1;
		b1.events.push_back(Ev(1, SrvFeed::kUnitCreated, 0, 0, 1001, kWarrior));
		b1.events.push_back(Ev(2, SrvFeed::kUnitCreated, 5, 1, 1002, kSpearman));
		b1.events.push_back(Ev(3, SrvFeed::kUnitVisibility, 5, 1, 1002, 1, FloatBits(0.5f)));
		B.drain(1, b1, v == "noclock" ? -1.0 : 1000.0);
		B.plots(1);
		std::vector<SrvFeed::UnitRecord> t1 = {Unit(0, 1001, kWarrior, 0, 1), Unit(1, 1002, kSpearman, 5, 3)};
		if(copies)
		{
			B.players(1, {Player(0, 77, 14), Player(1, 71, 8)});
			B.units(1, srvunits::rec::kUnitsFirstCopy, t1);
		}
		B.frame(1, 1200);
		// loop 2: a move (path 0 -> 1 -> 3) and a combat
		SrvFeed::Batch b2;
		b2.unitTableGen = 1;
		b2.events.push_back(Ev(4, SrvFeed::kUnitMoved, 3, 0, 1001, 0, 3));
		b2.pathPlots = {0, 1, 3};
		b2.paths = {{4, 0, 3}};
		b2.events.push_back(Ev(5, SrvFeed::kUnitCombat, 5, 0, 1001, 0, 0));
		SrvFeed::CombatRecord c;
		memset(&c, 0, sizeof(c));
		c.seq = 5;
		c.kind = SrvFeed::kUnitCombat;
		c.flags = SrvFeed::kCombatVisualize | SrvFeed::kCombatGameRead;
		c.plot = 5;
		c.attackerOwner = 0;
		c.attackerUnit = 1001;
		c.attackerCity = -1;
		c.defenderOwner = 1;
		c.defenderUnit = 1002;
		c.defenderCity = -1;
		c.finalDamage[1] = 40;
		c.nMembers = 1;
		b2.combats = {c};
		SrvFeed::CombatMember m;
		memset(&m, 0, sizeof(m));
		m.player = 1;
		m.id = 1002;
		m.damage = 40;
		m.finalDamage = 40;
		m.maxHP = 100;
		m.x = 1;
		m.y = 2;
		b2.combatMembers = {m};
		b2.players = {Player(1, 71, 8)};
		B.drain(2, b2, 1300);
		std::vector<SrvFeed::UnitRecord> t2 = {Unit(0, 1001, kWarrior, 3, 5), Unit(1, 1002, kSpearman, 5, 5)};
		t2[1].damage = 40;
		if(copies && v != "missingcopy")
			B.units(2, srvunits::rec::kUnitsLaterCopy, t2);
		B.frame(2, 1400);
		// loop 3: no unit kind (the scene takes no copy)
		SrvFeed::Batch b3;
		b3.unitTableGen = 1;
		b3.events.push_back(Ev(6, SrvFeed::kPlotState, 2, -1, -1, -1, -1));
		b3.changedPlots = {2};
		B.drain(3, b3, 1450);
		if(v == "extracopy")
			B.units(3, srvunits::rec::kUnitsLaterCopy, t2);
		// loop 4: the removal of (1, 1002)
		SrvFeed::Batch b4;
		b4.unitTableGen = 1;
		b4.events.push_back(Ev(7, SrvFeed::kUnitDestroyed, 5, 1, 1002));
		B.drain(4, b4, 1500);
		if(copies)
			B.units(4, srvunits::rec::kUnitsLaterCopy, {t2[0]});
		B.frame(4, 1600);
	}
	if(!B.ok)
		return 1;
	// the units_db member (format version 5): the database file, whole, under the generation 1 the scene opened
	std::vector<uint8_t> db;
	if(FILE* f = _wfopen(sb::Widen(argv[3]).c_str(), L"rb"))
	{
		uint8_t buf[65536];
		size_t n;
		while((n = fread(buf, 1, sizeof(buf), f)) > 0)
			db.insert(db.end(), buf, buf + n);
		fclose(f);
	}
	else
	{
		printf("fixture: cannot read the database %s\n", argv[3]);
		return 1;
	}
	sb::Writer w;
	c5r::Status st = w.open(sb::Widen(argv[2]));
	std::vector<uint8_t> hf = emb ? Heightfield5182(*emb) : Heightfield();
	if(st.ok())
		st = w.addMember("heightfield/load0001.c5hf", sb::MemberKind::Heightfield, hf.data(), hf.size());
	if(st.ok())
		st = w.addMember(sb::UnitsDbPath(1), sb::MemberKind::UnitsDb, db.data(), db.size());
	if(st.ok())
		st = w.appendStart("feed.bin", sb::MemberKind::Feed);
	if(st.ok())
		st = w.append("feed.bin", B.feed.data() + 16, B.feed.size() - 16);
	if(st.ok())
		st = w.appendStart("frames.bin", sb::MemberKind::Frames);
	if(st.ok())
		st = w.appendStart("cameras.bin", sb::MemberKind::CameraBlocks);
	for(size_t k = 0; st.ok() && k < B.frames.size(); ++k)
	{
		VPShellCamera cam;
		memset(&cam, 0, sizeof(cam));
		cam.status = 1;
		cam.frameStamp = B.frames[k].frameId;
		cam.numViews = 1;
		for(int i = 0; i < 16; ++i)
		{
			cam.view[0][i] = i % 5 == 0 ? 1.0f : 0.0f;
			cam.proj[i] = i % 5 == 0 ? 1.0f : 0.0f;
		}
		cam.proj[0] = Bits(0x7FC00000);   // not finite: the cull is off, every listed unit is in wrap copy 0
		cam.vpW = cam.bbW = 8;
		cam.vpH = cam.bbH = 4;
		st = w.append("frames.bin", &B.frames[k], sizeof(B.frames[k]));
		if(st.ok())
			st = w.append("cameras.bin", &cam, sizeof(cam));
	}
	sb::Manifest m;
	m.bundleId = "SYNTH-4457-" + v + "_20261116-000000_test";
	m.created = "2026-11-16T00:00:00-05:00";
	m.recorderKeys["render_test_record"] = "C:/c5-64bit-work/0375/4457/synthetic";
	m.serverExeSha256 = std::string(64, 'a');
	m.repoCommit = "synthetic";
	m.buildConfig = "release";
	m.saveName = "SYNTH-4457";
	m.saveSha256 = std::string(64, 'd');
	m.mapW = (uint32_t)B.mapW;
	m.mapH = (uint32_t)B.mapH;
	m.turn = 3;
	m.loadSeq = 1;
	m.vt = "absent";
	m.install = "C:/nowhere";
	m.machine = "test";
	m.renderConfig["render_units"] = "1";
	if(emb)   // ticket 5182: the live server's position source (mode exe)
		m.renderConfig["render_units_positions"] = "exe";
	m.firstFrameId = 100;
	m.frameCount = (uint32_t)B.frames.size();
	m.versionNotes.push_back(emb ? "synthetic: ticket 5182's recorded walk embark in issue 4457's unitfeed fixture (" + v + ")"
	                             : "synthetic: issue 4457's unitfeed fixture (" + v + ")");
	m.versionNotes.push_back(std::string(sb::kUnitsNoHistoryNote) + ": none recorded");   // the controller starts at frame 100
	for(const char* n : sb::kCounterNames)
		m.counters[n] = 0;
	if(st.ok())
		st = w.finish(m);
	if(!st.ok())
	{
		printf("fixture: %s\n", st.str().c_str());
		return 1;
	}
	printf("fixture: %s written to %s (%zu frames, feed %zu bytes)\n", v.c_str(), argv[2], B.frames.size(), B.feed.size());
	return 0;
}
