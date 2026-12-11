// test_particle_divert.cpp - tests of the server's particle divert (server/src/effects/srv_particle_divert.cpp; epic
// 0042, ticket 4790 stage 2; research/05-graphics-composition/effects-server.md 5.13.1): the plot of a world point,
// the fog sight for FOWMask, and the divert's records (start / move / stop / owner end, route S, observe, the lasting
// cap, hidden starts, mixed VisEffects); since 5376 also the model divert's OwnerEnd (srv_model_divert.h). Built by
// run_particle_divert_test.py. No game files.
// Hand-written for this repository. SPDX-License-Identifier: GPL-3.0-or-later
#include "effects/srv_particle_divert.h"
#include "effects/srv_model_divert.h"   // 5376: the model divert's OwnerEnd
#include "c5r/units/placement.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

using namespace srveffects;
using c5r::effects::PlotSight;

static int g_pass = 0, g_fail = 0;
#define CHECK(c)                                                                                                         \
	do                                                                                                                   \
	{                                                                                                                    \
		if(c)                                                                                                            \
			++g_pass;                                                                                                    \
		else                                                                                                             \
		{                                                                                                                \
			++g_fail;                                                                                                    \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                          \
		}                                                                                                                \
	} while(0)

static const uint32_t kW = 8, kH = 6;   // the DLL's map; the grid has 4 margin rows

// A grid with the textbook placement (fow.h nominalPlacement's values): M_h2w rows (64, 0), (32, 64), 0, (32, 128).
static c5r::heightfield::HeightGrid grid(bool wrap)
{
	c5r::heightfield::HeightGrid g;
	g.mapW = kW;
	g.mapH = kH + 4;
	g.samplesX = g.mapW * 64;
	g.samplesY = g.mapH * 64;
	g.wrapX = wrap;
	g.ox = 32.0f * g.mapW * g.sx;
	g.oy = 32.0f * g.mapH * g.sy;
	g.hexToWorld[0] = 64;
	g.hexToWorld[4] = 32;
	g.hexToWorld[5] = 64;
	g.hexToWorld[12] = 32;
	g.hexToWorld[13] = 128;
	g.hexToWorld[15] = 1;
	g.h.assign((size_t)g.samplesX * g.samplesY, 0);
	return g;
}

static void testPlotAtWorld()
{
	const c5r::heightfield::HeightGrid g = grid(true);
	int ok = 0, n = 0;
	float x00 = 0, y00 = 0, x10 = 0, y10 = 0;
	CHECK(c5r::units::plotCentre(g, 0, 0, x00, y00).ok());
	CHECK(c5r::units::plotCentre(g, 1, 0, x10, y10).ok());
	const float period = (x10 - x00) * kW;
	for(uint32_t y = 0; y < kH; ++y)
		for(uint32_t x = 0; x < kW; ++x)
		{
			float cx = 0, cy = 0;
			if(!c5r::units::plotCentre(g, (int32_t)x, (int32_t)y, cx, cy).ok())
				continue;
			const float offs[4][2] = {{0, 0}, {20, 0}, {-20, 10}, {5, -25}};   // inside the hexagon (inradius 32)
			for(const auto& o : offs)
			{
				int32_t px = -1, py = -1;
				++n;
				if(PlotAtWorld(g, kW, kH, true, cx + o[0], cy + o[1], px, py) && px == (int32_t)x && py == (int32_t)y)
					++ok;
			}
			int32_t px = -1, py = -1;   // one map over, both ways (wrap)
			++n;
			if(PlotAtWorld(g, kW, kH, true, cx + period, cy, px, py) && px == (int32_t)x && py == (int32_t)y)
				++ok;
			++n;
			if(PlotAtWorld(g, kW, kH, true, cx - 2 * period, cy, px, py) && px == (int32_t)x && py == (int32_t)y)
				++ok;
		}
	printf("PlotAtWorld: %d of %d points\n", ok, n);
	CHECK(n == (int)(kW * kH * 6) && ok == n);
	// the seam between the last and the first column of a wrapping map: half a column past the last centre is column 0's
	float lx = 0, ly = 0;
	CHECK(c5r::units::plotCentre(g, kW - 1, 0, lx, ly).ok());
	int32_t px = -1, py = -1;
	CHECK(PlotAtWorld(g, kW, kH, true, lx + (x10 - x00) * 0.9f, ly, px, py) && px == 0 && py == 0);
	// a map that does not wrap: off the map is no plot
	CHECK(!PlotAtWorld(g, kW, kH, false, lx + (x10 - x00) * 3, ly, px, py));
	CHECK(!PlotAtWorld(g, kW, kH, false, x00, y00 - 500, px, py));
	CHECK(!PlotAtWorld(g, 0, kH, true, x00, y00, px, py));
	CHECK(!PlotAtWorld(g, kW, kH, true, NAN, y00, px, py));
	c5r::heightfield::HeightGrid empty;
	CHECK(!PlotAtWorld(empty, kW, kH, true, x00, y00, px, py));
}

static void testPlotSight()
{
	const c5r::heightfield::HeightGrid g = grid(true);
	std::vector<uint8_t> st(kW * kH, 2);   // unexplored
	st[1 * kW + 2] = 0;                     // (2, 1) visible
	st[1 * kW + 3] = 1;                     // (3, 1) seen
	float p[3] = {0, 0, 0};
	CHECK(c5r::units::plotCentre(g, 2, 1, p[0], p[1]).ok());
	CHECK(PlotSightAt(&g, st.data(), st.size(), kW, kH, true, p) == PlotSight::Visible);
	CHECK(c5r::units::plotCentre(g, 3, 1, p[0], p[1]).ok());
	CHECK(PlotSightAt(&g, st.data(), st.size(), kW, kH, true, p) == PlotSight::Seen);
	CHECK(c5r::units::plotCentre(g, 4, 1, p[0], p[1]).ok());
	CHECK(PlotSightAt(&g, st.data(), st.size(), kW, kH, true, p) == PlotSight::Unexplored);
	// fog not known: Visible (no grid, no table, a table of another size)
	CHECK(PlotSightAt(nullptr, st.data(), st.size(), kW, kH, true, p) == PlotSight::Visible);
	CHECK(PlotSightAt(&g, nullptr, 0, kW, kH, true, p) == PlotSight::Visible);
	CHECK(PlotSightAt(&g, st.data(), st.size() - 1, kW, kH, true, p) == PlotSight::Visible);
	// off a map that does not wrap: Unexplored
	p[1] -= 1000;
	CHECK(PlotSightAt(&g, st.data(), st.size(), kW, kH, false, p) == PlotSight::Unexplored);
}

// ---------------------------------------------------------------------------------------------- the divert
struct Next : TriggerSink
{
	uint32_t nextName = 1;
	std::vector<VPTrigRecord> recs;
	uint32_t name(uint32_t, const std::string&) override { return nextName++; }
	bool record(const VPTrigRecord& r) override
	{
		recs.push_back(r);
		return true;
	}
};

struct Target : ParticleTarget
{
	struct Inst
	{
		std::string effect;
		float age = 0, end = 0;
		bool lasting = false;
		PlotSight sight = PlotSight::Visible;
	};
	std::map<uint32_t, Inst> live;
	std::vector<std::string> log;
	bool hideUnexplored = true;   // the FOWMask 2 rule: an unexplored start is not made
	void particleStart(const c5r::effects::ParticleEffectStart& s) override
	{
		log.push_back("start " + s.effect + (s.lasting ? " lasting" : " oneshot"));
		auto it = live.find(s.handle);
		if(it != live.end())
		{
			it->second.end = it->second.age + s.duration;
			return;
		}
		if(hideUnexplored && s.sight == PlotSight::Unexplored)
			return;
		Inst in;
		in.effect = s.effect;
		in.end = s.duration;
		in.lasting = s.lasting;
		in.sight = s.sight;
		live[s.handle] = in;
	}
	void particleMove(uint32_t h, const c5r::effects::M4&, PlotSight sight) override
	{
		log.push_back("move " + std::to_string(h));
		auto it = live.find(h);
		if(it != live.end())
			it->second.sight = sight;
	}
	void particleStop(uint32_t h) override
	{
		log.push_back("stop " + std::to_string(h));
		live.erase(h);
	}
	bool ageOf(uint32_t h, float& age) const override
	{
		auto it = live.find(h);
		if(it == live.end())
			return false;
		age = it->second.age;
		return true;
	}
	void tick(float dt)
	{
		for(auto it = live.begin(); it != live.end();)
		{
			it->second.age += dt;
			if(!it->second.lasting && it->second.age > it->second.end)
				it = live.erase(it);
			else
				++it;
		}
	}
};

static VPTrigRecord rec(uint8_t kind, uint32_t handle, uint32_t name, uint32_t flags = 0, uint32_t owner = 0,
                        uint32_t fightSeq = 0)
{
	VPTrigRecord r;
	memset(&r, 0, sizeof(r));
	r.kind = kind;
	r.handle = handle;
	r.name = name;
	r.flags = flags;
	r.owner = owner;
	r.fightSeq = fightSeq;
	r.scale = 1;
	r.orient[3] = 1;
	return r;
}

static void testDivertBasics()
{
	Next next;
	Target t;
	ParticleDivert d(next, nullptr, false, t);
	const uint32_t smoke = d.name(VPTRIG_NAME_EFFECT, "ART_DEF_VEFFECT_SMOKE");
	const uint32_t mixed = d.name(VPTRIG_NAME_EFFECT, "ART_DEF_VEFFECT_MIXED");
	const uint32_t other = d.name(VPTRIG_NAME_EFFECT, "ART_DEF_VEFFECT_OTHER");
	// no table yet: everything goes on
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 1, smoke)) && next.recs.size() == 1 && t.live.empty());
	d.setEffects({{"ART_DEF_VEFFECT_SMOKE", 2.0f}});
	d.setMixed({"ART_DEF_VEFFECT_MIXED"});
	CHECK(d.any());
	next.recs.clear();
	// a one-shot start, its move and stop: taken, not passed on
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 2, smoke)));
	CHECK(d.record(rec(VPTRIG_EFFECT_MOVE, 2, smoke)));
	CHECK(d.record(rec(VPTRIG_EFFECT_STOP, 2, smoke)));
	CHECK(next.recs.empty());
	CHECK(t.log.size() == 3 && t.log[0] == "start ART_DEF_VEFFECT_SMOKE oneshot" && t.log[1] == "move 2" && t.log[2] == "stop 2");
	CHECK(d.counters().diverted == 1 && d.counters().moved == 1 && d.counters().stopped == 1);
	// FOLLOWS and LOOP are lasting
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 3, smoke, VPTRIG_FLAG_FOLLOWS_OWNER)));
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 4, smoke, VPTRIG_FLAG_LOOP)));
	CHECK(t.live.count(3) && t.live[3].lasting && t.live.count(4) && t.live[4].lasting);
	// other and mixed VisEffects go on; mixed ones are counted
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 5, other)));
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 6, mixed)));
	CHECK(next.recs.size() == 2 && d.counters().mixedStageA == 1);
	// their moves and stops go on too (not owned)
	CHECK(d.record(rec(VPTRIG_EFFECT_MOVE, 5, other)) && d.record(rec(VPTRIG_EFFECT_STOP, 6, mixed)));
	CHECK(next.recs.size() == 4);
	// a record without a handle, a sound: on
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 0, smoke)));
	CHECK(next.recs.size() == 5);
}

static void testOwnerEndAndCap()
{
	Next next;
	Target t;
	ParticleDivert d(next, nullptr, false, t);
	const uint32_t smoke = d.name(VPTRIG_NAME_EFFECT, "S");
	d.setEffects({{"S", 1.0f}});
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 1, smoke, VPTRIG_FLAG_LOOP, 77)));      // fight 77's loop
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 2, smoke, 0, 77)));                     // fight 77's one-shot
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 3, smoke, VPTRIG_FLAG_LOOP, 78)));      // fight 78's loop
	CHECK(d.record(rec(VPTRIG_EFFECT_START, 4, smoke, VPTRIG_FLAG_FOLLOWS_OWNER))); // a unit-owned prop
	// OwnerEnd of 77: passed on, and 77's loop stopped (its one-shot runs out). 5375: a fight's own end is figure -1 and
	// instance 0 (VPTrigIsFightEnd, R7); the record had figure 0, which the shell's player counts as bad and acts on not.
	VPTrigRecord fightEnd = rec(VPTRIG_OWNER_END, 0, 0, 0, 77);
	fightEnd.figure = -1;
	CHECK(d.record(fightEnd));
	CHECK(next.recs.size() == 1 && next.recs[0].kind == VPTRIG_OWNER_END);
	CHECK(!t.live.count(1) && t.live.count(2) && t.live.count(3) && d.counters().ownerStops == 1);
	// the 25 s cap: fight 78's loop from its start; the prop from its last record
	for(int i = 0; i < 20; ++i)
	{
		t.tick(1.0f);
		d.watchdog(1.0f);
	}
	CHECK(d.record(rec(VPTRIG_EFFECT_MOVE, 4, smoke)));   // the prop's record at 20 s
	for(int i = 0; i < 6; ++i)
	{
		t.tick(1.0f);
		d.watchdog(1.0f);
	}
	CHECK(!t.live.count(3) && t.live.count(4) && d.counters().capped == 1);
	for(int i = 0; i < 20; ++i)
	{
		t.tick(1.0f);
		d.watchdog(1.0f);
	}
	CHECK(!t.live.count(4) && d.counters().capped == 2);
	// a dropped one-shot is forgotten: its late stop goes on
	next.recs.clear();
	CHECK(d.record(rec(VPTRIG_EFFECT_STOP, 2, smoke)));
	CHECK(next.recs.size() == 1);
}

// 5375 (effects-server.md 5.16): a clip instance's end stops only that clip instance's lasting effects, as the shell's
// player does (proxy_effect_player.cpp EndOwned with clip): five horsemen of one fight each start a dust trail per run
// loop, and one figure's clip end must not cut the other figures' trails. A fight's end stops the fight's lasting ones;
// an OwnerEnd of another reason stops nothing (the shell counts it bad).
static VPTrigRecord clipRec(uint8_t kind, uint32_t handle, uint32_t name, uint32_t owner, int32_t figure,
                            uint64_t instance)
{
	VPTrigRecord r = rec(kind, handle, name, kind == VPTRIG_EFFECT_START ? VPTRIG_FLAG_FOLLOWS_OWNER : 0, owner);
	r.player = 1;
	r.unit = 9;
	r.figure = figure;
	r.instance = instance;
	if(kind == VPTRIG_OWNER_END)
		r.reason = VPTRIG_END_CLIP_ENDED;
	return r;
}

static void testClipEndStopsOnlyItsInstance()
{
	Next next;
	Target t;
	ParticleDivert d(next, nullptr, false, t);
	const uint32_t dust = d.name(VPTRIG_NAME_EFFECT, "DUST");
	d.setEffects({{"DUST", 0.1f}});
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 11, dust, 77, 0, 500)));   // figure 0's run loop, clip instance 500
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 12, dust, 77, 1, 501)));   // figure 1's, instance 501
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 13, dust, 77, 0, 502)));   // figure 0 again, a second clip (502)
	CHECK(t.live.count(11) && t.live.count(12) && t.live.count(13));
	// figure 0's clip 500 ends: only handle 11 stops
	next.recs.clear();
	CHECK(d.record(clipRec(VPTRIG_OWNER_END, 0, 0, 77, 0, 500)));           // passed on to the section as before
	CHECK(next.recs.size() == 1);
	CHECK(!t.live.count(11) && t.live.count(12) && t.live.count(13));
	CHECK(d.counters().ownerStops == 1);
	// an OwnerEnd that is neither a clip's nor the fight's: nothing stops
	VPTrigRecord odd = clipRec(VPTRIG_OWNER_END, 0, 0, 77, 1, 501);
	odd.reason = VPTRIG_END_NATURAL;
	CHECK(d.record(odd));
	CHECK(t.live.count(12) && t.live.count(13) && d.counters().ownerStops == 1);
	// another fight's end: nothing of 77 stops
	VPTrigRecord other = clipRec(VPTRIG_OWNER_END, 0, 0, 78, -1, 0);
	other.reason = VPTRIG_END_NATURAL;
	CHECK(d.record(other));
	CHECK(t.live.count(12) && t.live.count(13));
	// fight 77's own end: both remaining lasting trails stop
	VPTrigRecord end = clipRec(VPTRIG_OWNER_END, 0, 0, 77, -1, 0);
	end.reason = VPTRIG_END_NATURAL;
	CHECK(d.record(end));
	CHECK(!t.live.count(12) && !t.live.count(13) && d.counters().ownerStops == 3);
}

// 5376 (effects-server.md 5.16): the model divert (4791's ModelDivert, srv_model_divert.h; render_model_effects, TEST
// ONLY) ends as the particle divert does since 5375 and as the shell's player does: a clip instance's end stops only that
// clip instance's lasting model effects; a fight's end the fight's; any other OwnerEnd nothing. Before, the divert
// refused every record with handle 0, so no OwnerEnd (handle 0, as the emitter writes it) stopped anything, and its
// OwnerEnd code (any OwnerEnd of the fight: all its lasting ones) never ran.
static void testModelDivertClipEnd()
{
	Next next;
	ModelDivert d(next, nullptr, false);
	const uint32_t fx = d.name(VPTRIG_NAME_EFFECT, "FX");
	d.setEffects({{"FX", 1.0f}});
	// alive as the set has it: a stop ends `lasting` and sets end to the age; the instance is dropped at the next tick
	auto alive = [&d](uint32_t h) {
		auto it = d.set.instances().find(h);
		return it != d.set.instances().end() && (it->second.lasting || it->second.end > it->second.age);
	};
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 21, fx, 77, 0, 600)));   // figure 0's lasting effect, clip instance 600
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 22, fx, 77, 1, 601)));   // figure 1's, instance 601
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 23, fx, 77, 0, 602)));   // figure 0 again, a second clip (602)
	CHECK(next.recs.empty() && d.diverted == 3 && d.set.instances().size() == 3);
	// figure 0's clip 600 ends: passed on to the section, and only handle 21 stops
	CHECK(d.record(clipRec(VPTRIG_OWNER_END, 0, 0, 77, 0, 600)));
	CHECK(next.recs.size() == 1 && next.recs[0].kind == VPTRIG_OWNER_END);
	CHECK(!alive(21) && alive(22) && alive(23));
	// an OwnerEnd that is neither a clip's nor the fight's: nothing stops
	VPTrigRecord odd = clipRec(VPTRIG_OWNER_END, 0, 0, 77, 1, 601);
	odd.reason = VPTRIG_END_NATURAL;
	d.record(odd);
	CHECK(alive(22) && alive(23));
	// another fight's end: nothing of 77 stops
	VPTrigRecord other = clipRec(VPTRIG_OWNER_END, 0, 0, 78, -1, 0);
	other.reason = VPTRIG_END_NATURAL;
	d.record(other);
	CHECK(alive(22) && alive(23));
	// a unit-owned (non-fight) owner: its lasting prop (owner 0, seq 0) and its OwnerEnd with handle 0 (a "fight end",
	// figure -1): nothing stops, neither the prop nor fight 77's
	CHECK(d.record(clipRec(VPTRIG_EFFECT_START, 24, fx, 0, -1, 0)));
	CHECK(alive(24));
	VPTrigRecord unitEnd = clipRec(VPTRIG_OWNER_END, 0, 0, 0, -1, 0);
	unitEnd.reason = VPTRIG_END_NATURAL;
	CHECK(unitEnd.handle == 0);
	d.record(unitEnd);
	CHECK(alive(22) && alive(23) && alive(24));
	// fight 77's own end: both remaining lasting effects of 77 stop, the unit-owned prop stays; every OwnerEnd went on
	VPTrigRecord end = clipRec(VPTRIG_OWNER_END, 0, 0, 77, -1, 0);
	end.reason = VPTRIG_END_NATURAL;
	d.record(end);
	CHECK(!alive(22) && !alive(23) && alive(24));
	d.set.tick(0.0f);   // the stopped ones are dropped at the next tick, the prop stays
	CHECK(d.set.instances().size() == 1 && alive(24) && next.recs.size() == 5);
}

static void testHiddenStart()
{
	const c5r::heightfield::HeightGrid g = grid(true);
	std::vector<uint8_t> st(kW * kH, 2);   // every plot unexplored
	Next next;
	Target t;
	ParticleDivert d(next, nullptr, false, t);
	const uint32_t smoke = d.name(VPTRIG_NAME_EFFECT, "S");
	d.setEffects({{"S", 2.0f}});
	d.setFog(&g, st.data(), st.size(), kW, kH, true);
	VPTrigRecord r = rec(VPTRIG_EFFECT_START, 9, smoke);
	CHECK(c5r::units::plotCentre(g, 1, 1, r.pos[0], r.pos[1]).ok());
	CHECK(d.record(r));                       // taken although hidden (the EXE makes none either)
	CHECK(t.live.empty() && next.recs.empty());
	r.kind = VPTRIG_EFFECT_MOVE;
	CHECK(d.record(r));                       // its move is still taken
	CHECK(next.recs.empty());
	for(int i = 0; i < 4; ++i)                // a one-shot of 2 s: forgotten after 3 s
	{
		t.tick(1.0f);
		d.watchdog(1.0f);
	}
	CHECK(d.record(r));
	CHECK(next.recs.size() == 1);
	// the sight of a visible plot reaches the target
	st[1 * kW + 1] = 0;
	r.kind = VPTRIG_EFFECT_START;
	r.handle = 10;
	CHECK(d.record(r));
	CHECK(t.live.count(10) && t.live[10].sight == PlotSight::Visible);
}

static void testObserveAndRouteS()
{
	{
		Next next;
		Target t;
		ParticleDivert d(next, nullptr, true, t);   // offline: everything goes on, instances kept
		const uint32_t smoke = d.name(VPTRIG_NAME_EFFECT, "S");
		d.setEffects({{"S", 1.0f}});
		CHECK(d.record(rec(VPTRIG_EFFECT_START, 1, smoke)));
		CHECK(next.recs.size() == 1 && t.live.count(1) && d.counters().diverted == 1);
	}
	{
		std::vector<unsigned char> buf(VPTRIG_SECTION_BYTES, 0);
		SectionSink sec;
		sec.attach(buf.data());
		sec.setRequireRouteS(true);   // no answer from the shell: route S not taken
		Target t;
		ParticleDivert d(sec, &sec, false, t);
		const uint32_t smoke = d.name(VPTRIG_NAME_EFFECT, "S");
		d.setEffects({{"S", 1.0f}});
		d.record(rec(VPTRIG_EFFECT_START, 1, smoke));
		CHECK(t.live.empty() && d.counters().diverted == 0 && d.counters().notTaken == 1);
	}
}

int main(int argc, char** argv)
{
	(void)argc;
	(void)argv;
	testPlotAtWorld();
	testPlotSight();
	testDivertBasics();
	testOwnerEndAndCap();
	testClipEndStopsOnlyItsInstance();
	testModelDivertClipEnd();
	testHiddenStart();
	testObserveAndRouteS();
#ifdef PDIVERT_TEST_INJECT_FAIL
	static volatile bool injected = false;
	CHECK(injected);
	printf("FAIL injected\n");
#endif
	printf("test_particle_divert: %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
