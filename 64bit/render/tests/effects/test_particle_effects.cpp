// render/tests/effects/test_particle_effects.cpp - ticket 4790 (E5, epic 0042 route S stage B): the particle VisEffects
// the server runs (c5r/effects/particle_effects.h): which effects are taken, their placement, the instance rules,
// the FOWMask test and the draw items. Synthetic emitter blocks; no value of 5265's fit table or of 4788's records
// (MC #33852). The install part resolves every particle-only VisEffect of C5R_GAME_DIR and runs each 1 s; without the
// variable it is skipped, which fails the run.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "c5models/effect_xml.h"
#include "c5r/effects/particle_effects.h"
#include "c5r/effects/projectile_model.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/units/art.h"
#include "testkit.h"

using namespace c5r::effects;
using c5r::Err;

namespace {

bool approx(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
const float kDt = 1.0f / 30.0f;
// A check the rest of the test needs (an instance that must exist): fails and ends the test.
#define REQUIRE(c) do { if (!(c)) { CHECK(c); return; } } while (0)

// A plain emitter block (as test_particles.cpp's): white, opaque, life 1 s, size 10, rate 30 a second, cap 100.
std::vector<uint8_t> plainBlock() {
    std::vector<uint8_t> b(1488, 0);
    auto f = [&](uint32_t off, float v) { std::memcpy(&b[off], &v, 4); };
    auto u = [&](uint32_t off, uint32_t v) { std::memcpy(&b[off], &v, 4); };
    u(0x100, 1488);
    u(0x104, 272);
    for (int k = 0; k < 4; ++k)
        for (int c = 0; c < 4; ++c) f(psbf::kColourKeys + 16 * k + 4 * c, 1.0f);
    f(psbf::kColourT1, 0.3f);
    f(psbf::kColourT2, 0.6f);
    f(psbf::kLifeMin, 1.0f);
    f(psbf::kLifeMax, 1.0f);
    for (int a = 0; a < 3; ++a) {
        f(psbf::kSizeMin + 4 * a, 10.0f);
        f(psbf::kSizeMax + 4 * a, 10.0f);
        f(psbf::kSizeRow + 4 * a, 1.0f);
    }
    f(psbf::kSizeMidT, 0.5f);
    for (int c = 0; c < 4; ++c) f(psbf::kColour1 + 4 * c, 1.0f);
    f(psbf::kCap, 100.0f);
    f(psbf::kTimeScale, 1.0f);
    f(psbf::kRate, 30.0f);
    f(psbf::kRingMin, 1.0f);
    f(psbf::kRingMax, 1.0f);
    u(psbf::kFrameCount, 1);
    u(psbf::kShape, 8);   // a point
    return b;
}

ParticleEffectArt plainArt(const std::string& name, int emitters = 1, int fowMask = 2, float duration = 0) {
    ParticleEffectArt a;
    a.effect = name;
    a.fowMask = fowMask;
    a.duration = duration;
    for (int i = 0; i < emitters; ++i) {
        ParticleEmitterArt e;
        e.psb = "test.psb";
        e.name = "e" + std::to_string(i);
        const std::vector<uint8_t> b = plainBlock();
        CHECK_OK(decodeEmitter(b.data(), b.size(), e.params));
        e.style.textures = {"smoke.dds"};
        a.emitters.push_back(e);
    }
    return a;
}

M4 at(float x, float y, float z) {
    M4 m;
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    return m;
}

ParticleEffectStart startOf(uint32_t handle, const std::string& effect, float duration = 0, bool lasting = true) {
    ParticleEffectStart s;
    s.handle = handle;
    s.effect = effect;
    s.world = at(100, 200, 0);
    s.duration = duration;
    s.lasting = lasting;
    return s;
}

}  // namespace

// ---------------------------------------------------------------------------------------------- routing
C5R_TEST(particle_only_rule) {
    c5m::VisEffectDef def;
    c5m::ParticleDef pd;
    c5m::ModelDef md;
    c5m::ResolvedEffect r;
    r.def = &def;
    CHECK(!isParticleOnlyEffect(r));   // nothing in it
    c5m::ResolvedFxParticle p;
    p.def = &pd;
    r.particles.push_back(p);
    CHECK(isParticleOnlyEffect(r));
    c5m::ResolvedFxModel m;
    m.def = &md;
    r.models.push_back(m);
    CHECK(!isParticleOnlyEffect(r));   // particle and model: not stage 1's (#34280 Q3)
    r.models.clear();
    c5m::ResolvedFxChild c;
    r.children.push_back(c);
    CHECK(!isParticleOnlyEffect(r));   // children stay stage A
    r.children.clear();
    def.sounds.push_back("AS3D_SOUND");
    CHECK(!isParticleOnlyEffect(r));   // sounds stay with the EXE's audio (D211)
    def.sounds.clear();
    r.def = nullptr;
    CHECK(!isParticleOnlyEffect(r));   // no definition
}

C5R_TEST(placement_is_local_then_record) {
    M4 local;
    local.m[0] = 2;   // scale x by 2
    local.m[13] = 5;  // then up the file's y by 5
    M4 rec;           // a quarter turn about z (x -> y), then (100, 0, 0)
    rec.m[0] = 0;
    rec.m[1] = 1;
    rec.m[4] = -1;
    rec.m[5] = 0;
    rec.m[12] = 100;
    // W288 (2026-12-07, effects-server.md 5.13.1 "The third look's causes"): stock's ONE placement scale goes into the
    // system's matrix and into the emitters' +0x330 alike [C, 5.11's read of 0x903A00], so the record's scale scales
    // lengths as well as sizes. This replaces W276's rule [I] that the record's scale was the system scale only.
    // W290 (5361, 2026-12-08, [C]: 0x903A00 puts the scaling matrix BEFORE the definition's matrix x the record, and the
    // definition's matrix is the Rotation then the Translation): the record's scale scales local's linear part only,
    // not its translation (W288's "and its translation, as 4789's particles_tool" was [I]; the tread capture's 17.4
    // also found the Transform's translation unscaled). (2, 0, 0) x 3 + (0, 5, 0) = (6, 5, 0) -> turned (-5, 6, 0) -> +100.
    const Placement pl = particlePlacement(local, rec, 3.0f);
    const V3 p = transformPoint(V3{1, 0, 0}, pl.world);
    CHECK(approx(p.x, 95) && approx(p.y, 6) && approx(p.z, 0));
    CHECK(approx(pl.systemScale, 3) && approx(pl.gravity.z, 1) && approx(pl.rateMult, 1));
    // the VisEffect's Transform Scale is a factor of the system scale (sizes, gravity): stage 3's size check, 5.13.1
    const Placement ps = particlePlacement(local, rec, 3.0f, 1.7f);
    CHECK(approx(ps.systemScale, 5.1f, 1e-4f));
    const V3 p2 = transformPoint(V3{1, 0, 0}, ps.world);   // positions as before: the Transform is in `local`
    CHECK(approx(p2.x, 95) && approx(p2.y, 6));
    // a record scale of 1 leaves the matrix as local x record
    const Placement p1 = particlePlacement(local, rec, 1.0f);
    const V3 q = transformPoint(V3{1, 0, 0}, p1.world);
    CHECK(approx(q.x, 95) && approx(q.y, 2));
}

// W288 (the third live look, 2026-12-07): the record's scale (the figure's member Scale live, about 0.13) moved the
// particles at full speed from a full-size spawn while their sizes shrank, so a cannon's plume became a thin haze. Two
// instances of one art, the same seed, record scale 1 and 0.5: every particle's offset from the emitter and its size
// at 0.2 s are halved alike.
C5R_TEST(record_scale_moves_and_sizes_alike) {
    ParticleEffectSet set;
    ParticleEffectArt a = plainArt("MOVING");
    a.emitters[0].params.speedMin = a.emitters[0].params.speedMax = 20.0f;   // along the point shape's +y
    CHECK_OK(set.addArt(a));
    ParticleEffectStart s1 = startOf(1, "MOVING");
    s1.seed = 5;
    ParticleEffectStart s2 = startOf(2, "MOVING");
    s2.seed = 5;
    s2.scale = 0.5f;
    CHECK(set.start(s1) == ParticleEffectSet::Result::Started);
    CHECK(set.start(s2) == ParticleEffectSet::Result::Started);
    for (int i = 0; i < 6; ++i) set.tick(kDt);
    REQUIRE(set.instances().count(1) && set.instances().count(2));
    const auto& d1 = set.instances().at(1).emitters[0]->draws();
    const auto& d2 = set.instances().at(2).emitters[0]->draws();
    REQUIRE(!d1.empty() && d1.size() == d2.size());
    float far1 = 0;
    for (size_t i = 0; i < d1.size(); ++i) {
        const V3 o1{d1[i].pos.x - 100, d1[i].pos.y - 200, d1[i].pos.z};
        const V3 o2{d2[i].pos.x - 100, d2[i].pos.y - 200, d2[i].pos.z};
        far1 = std::max(far1, std::sqrt(o1.x * o1.x + o1.y * o1.y + o1.z * o1.z));
        CHECK(approx(o2.x, 0.5f * o1.x, 1e-3f) && approx(o2.y, 0.5f * o1.y, 1e-3f) && approx(o2.z, 0.5f * o1.z, 1e-3f));
        CHECK(approx(d2[i].size[0], 0.5f * d1[i].size[0], 1e-3f));
    }
    CHECK(far1 > 1.0f);   // the particles did move
}

// ---------------------------------------------------------------------------------------------- 5361: the local frame
namespace {
V3 meanPos(const std::vector<ParticleDraw>& d) {
    V3 m{0, 0, 0};
    for (const ParticleDraw& q : d) m = V3{m.x + q.pos.x, m.y + q.pos.y, m.z + q.pos.z};
    const float n = d.empty() ? 1.0f : static_cast<float>(d.size());
    return V3{m.x / n, m.y / n, m.z / n};
}
// the unit direction of an instance's particles' mean motion between its first tick and `ticks` later
V3 motionOf(ParticleEffectSet& set, uint32_t h, int ticks, size_t emitter = 0) {
    set.tick(kDt);
    if (!set.instances().count(h) || set.instances().at(h).emitters.size() <= emitter) return V3{0, 0, 0};
    const V3 a = meanPos(set.instances().at(h).emitters[emitter]->draws());
    for (int i = 0; i < ticks; ++i) set.tick(kDt);
    const V3 b = meanPos(set.instances().at(h).emitters[emitter]->draws());
    const V3 d{b.x - a.x, b.y - a.y, b.z - a.z};
    const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    return l > 1e-6f ? V3{d.x / l, d.y / l, d.z / l} : V3{0, 0, 0};
}
float dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
// the fourth live look's cannon record, squared up: x -> +y (world), y -> -x, z up (effects-server.md 5.13.1)
M4 cannonRecord(float x, float y, float z) {
    M4 m = at(x, y, z);
    m.m[0] = 0;
    m.m[1] = 1;
    m.m[4] = -1;
    m.m[5] = 0;
    return m;
}
}  // namespace

// Ticket 5361 (the fourth and fifth live looks: the cannon's smoke rose up the screen instead of running along the
// barrel). Stock [C, effects-server.md 5.13.1 "Ticket 5361"]: an emitter's world = its block's own matrix x S x the
// VisEffect's matrix x the record; the VisEffect's Rotation is about z, then x, then y. A cannon-smoke-like art: a
// point emitter (file +y) whose matrix turns file y to +x, the Transform Rotation z = -90 and Translation (0, -8.5, 0.2):
// at an identity record its particles run along world -y, starting 8.5 units down y at any record scale; under the
// cannon's record (x -> +y) along +x, the barrel.
C5R_TEST(local_frame_as_stock_cannon_smoke) {
    ParticleEffectArt a = plainArt("SMOKE_LIKE");
    EmitterParams& p = a.emitters[0].params;
    const float m[16] = {0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) p.matrix[i] = m[i];
    p.rate = 0;
    p.burst = 10;
    p.cap = 10;
    p.lifeMin = p.lifeMax = 10.0f;
    p.speedMin = p.speedMax = 60.0f;
    p.gravity = 0;
    c5m::VisEffectDef def;
    def.has_transform = true;
    def.scale = 1;
    def.translation = c5m::FxVec3{0, -8.5f, 0.2f};
    def.rotation_deg = c5m::FxVec3{0, 0, -90};
    a.local = effectLocal(def);
    ParticleEffectSet set;
    CHECK_OK(set.addArt(a));
    ParticleEffectStart s = startOf(1, "SMOKE_LIKE");
    s.seed = 3;
    s.scale = 0.12f;   // the cannon's member Scale
    CHECK(set.start(s) == ParticleEffectSet::Result::Started);
    set.tick(kDt);
    REQUIRE(set.instances().count(1) && !set.instances().at(1).emitters[0]->draws().empty());
    const V3 first = meanPos(set.instances().at(1).emitters[0]->draws());
    // the Translation is not scaled by the record's scale: about 8.5 down y (plus the first tick's flight, -y)
    if (!(first.y < 200 - 8.4f && first.y > 200 - 12.0f && approx(first.x, 100, 0.5f)))
        std::printf("  first tick mean (%g %g %g), want x 100, y 188..191.6\n", first.x, first.y, first.z);
    CHECK(first.y < 200 - 8.4f && first.y > 200 - 12.0f && approx(first.x, 100, 0.5f));
    const V3 d0 = motionOf(set, 1, 3);
    if (!(dot(d0, V3{0, -1, 0}) > 0.99f)) std::printf("  identity record: motion (%g %g %g), want -y\n", d0.x, d0.y, d0.z);
    CHECK(dot(d0, V3{0, -1, 0}) > 0.99f);
    ParticleEffectStart c = startOf(2, "SMOKE_LIKE");
    c.seed = 3;
    c.scale = 0.12f;
    c.world = cannonRecord(1000, -445, 20);
    CHECK(set.start(c) == ParticleEffectSet::Result::Started);
    const V3 d1 = motionOf(set, 2, 3);
    if (!(dot(d1, V3{1, 0, 0}) > 0.99f)) std::printf("  cannon record: motion (%g %g %g), want +x\n", d1.x, d1.y, d1.z);
    CHECK(dot(d1, V3{1, 0, 0}) > 0.99f);
    // the draw's emitter axes are the emitter's (its matrix x the placement): its y axis is the motion
    std::vector<DrawItem> items;
    set.collect(items);
    bool seen = false;
    for (const DrawItem& it : items)
        if (it.draws == &set.instances().at(2).emitters[0]->draws()) {
            seen = true;
            CHECK(dot(it.emitter.y, V3{1, 0, 0}) > 0.99f && dot(it.emitter.z, V3{0, 0, 1}) > 0.99f);
        }
    CHECK(seen);
}

// 5374 (effects-server.md, "Ticket 5374") [C]: a chained emitter (flag 0x200) is placed at its stored world x its matrix x
// the placement, so its draw axes are the world the emitter holds, not its matrix x the placement: with a quarter turn A
// about z (x -> +y, y -> -x), the start gives A x A (y -> -y) and one move A x A x A (y -> +x).
C5R_TEST(chained_emitter_draw_axes_follow_its_world) {
    ParticleEffectArt a = plainArt("CHAINED");
    EmitterParams& p = a.emitters[0].params;
    const float m[16] = {0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int i = 0; i < 16; ++i) p.matrix[i] = m[i];
    p.flags |= kMatrixChained;
    ParticleEffectSet set;
    CHECK_OK(set.addArt(a));
    CHECK(set.start(startOf(1, "CHAINED")) == ParticleEffectSet::Result::Started);
    auto axesY = [&](const char* what, const V3& want) {
        set.tick(kDt);
        std::vector<DrawItem> items;
        set.collect(items);
        bool seen = false;
        for (const DrawItem& it : items)
            if (it.draws == &set.instances().at(1).emitters[0]->draws()) {
                seen = true;
                if (!(dot(it.emitter.y, want) > 0.99f && dot(it.emitter.z, V3{0, 0, 1}) > 0.99f))
                    std::printf("  %s: emitter y axis (%g %g %g), want (%g %g %g)\n", what, it.emitter.y.x,
                                it.emitter.y.y, it.emitter.y.z, want.x, want.y, want.z);
                CHECK(dot(it.emitter.y, want) > 0.99f && dot(it.emitter.z, V3{0, 0, 1}) > 0.99f);
            }
        CHECK(seen);
    };
    axesY("start", V3{0, -1, 0});
    CHECK(set.move(1, at(100, 200, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    axesY("one move", V3{1, 0, 0});
}

// The install's gun smokes as the read's rule places them (each block's matrix and the Transform; an identity record):
// CANNON_SMOKE and BOAT_CANNON_SMOKE_SM along world -y, DESTROYER_CANNON_SMOKE_SM along +y, CANNON_IGNITE up. 4788's
// sweep found stock's particles so (5.13.1 "Ticket 5361"); before 5361 the first three ran along +x, -z and +z.
C5R_TEST(install_gun_smokes_leave_as_stock) {
    c5r::gamefs::GameFiles gf;
    CHECK_OK(gf.open(c5r::gamefs::fromUtf8(c5r::test::gameDir())));
    c5r::units::GameFilesProvider files(gf);
    c5m::EffectLibrary lib;
    std::string err;
    REQUIRE(loadInstallEffects(gf, files, lib, err));
    struct Case { const char* effect; V3 want; };
    const Case cases[] = {{"ART_DEF_VEFFECT_CANNON_SMOKE", V3{0, -1, 0}},
                          {"ART_DEF_VEFFECT_BOAT_CANNON_SMOKE_SM", V3{0, -1, 0}},
                          {"ART_DEF_VEFFECT_DESTROYER_CANNON_SMOKE_SM", V3{0, 1, 0}},
                          {"ART_DEF_VEFFECT_CANNON_IGNITE", V3{0, 0, 1}}};
    uint32_t h = 1;
    for (const Case& c : cases) {
        ParticleEffectArt a;
        std::string w;
        if (!resolveParticleEffect(lib, files, c.effect, a, &w, false)) {
            std::printf("  %s: %s\n", c.effect, w.c_str());
            CHECK(false);
            continue;
        }
        ParticleEffectSet set;
        CHECK_OK(set.addArt(a));
        ParticleEffectStart s = startOf(h, c.effect, 1.0f, true);
        s.seed = 11;
        REQUIRE(set.start(s) == ParticleEffectSet::Result::Started);
        // the fastest emitter's early motion (0.033 to 0.1 s: before drag and gravity turn it)
        float best = -2;
        V3 bestDir{0, 0, 0};
        for (size_t e = 0; e < a.emitters.size(); ++e) {
            ParticleEffectSet one;
            CHECK_OK(one.addArt(a));
            REQUIRE(one.start(s) == ParticleEffectSet::Result::Started);
            const V3 d = motionOf(one, h, 2, e);
            const float c1 = dot(d, c.want);
            if (c1 > best) { best = c1; bestDir = d; }
        }
        std::printf("  %s: best emitter motion (%.2f %.2f %.2f), cos to the read's axis %.3f\n", c.effect, bestDir.x,
                    bestDir.y, bestDir.z, best);
        CHECK(best > 0.9f);
        ++h;
    }
}

// W288 (the third live look: BLUNT_HIT_MD, 0.010 s, never drew): a one-shot whose duration ends inside the first tick
// still emits for its own share of that tick. Rate 300 a second for 0.010 s: 3 births in the first 1/30 s tick (not 10,
// the whole tick; not 0, stopped before it); a burst of 5: 5. The instance then lives until its particles die.
C5R_TEST(one_shot_shorter_than_a_tick_births) {
    ParticleEffectSet set;
    ParticleEffectArt r = plainArt("RATE");
    r.emitters[0].params.rate = 300.0f;
    ParticleEffectArt b = plainArt("BURST");
    b.emitters[0].params.rate = 0.0f;
    b.emitters[0].params.burst = 5;
    CHECK_OK(set.addArt(r));
    CHECK_OK(set.addArt(b));
    CHECK(set.start(startOf(1, "RATE", 0.010f, false)) == ParticleEffectSet::Result::Started);
    CHECK(set.start(startOf(2, "BURST", 0.010f, false)) == ParticleEffectSet::Result::Started);
    set.tick(kDt);
    REQUIRE(set.instances().count(1) && set.instances().count(2));
    CHECK(set.instances().at(1).emitters[0]->live() == 3);
    CHECK(set.instances().at(2).emitters[0]->live() == 5);
    CHECK(set.instances().at(1).stopping && set.instances().at(2).stopping);
    std::vector<DrawItem> items;
    set.collect(items);
    CHECK(items.size() == 2);
    int ticks = 1;
    for (; ticks < 120 && !set.instances().empty(); ++ticks) set.tick(kDt);
    CHECK(set.instances().empty() && ticks > 25 && ticks < 40);   // about 1 s of life
}

// W289 (the fourth live look, 2026-12-07, 5.13.1: FIRE_QTIP and ARTILLERY_DUST_TRAIL_SM, lasting, 'end: a stop at age
// 0.000', frames 0): a stop that comes before an instance's first tick takes effect after that tick. The first 1/30 s
// tick emits as if no stop had come (rate 300 / s: 10 births; a burst of 5: 5; particles held below their life: born,
// drawn once), the next tick takes the stop (no birth, held particles die), and the instance drops once its particles
// die. A stop after the first tick is not deferred.
C5R_TEST(stop_before_first_tick_emits) {
    ParticleEffectSet set;
    ParticleEffectArt r = plainArt("RATE");
    r.emitters[0].params.rate = 300.0f;
    ParticleEffectArt b = plainArt("BURST");
    b.emitters[0].params.rate = 0.0f;
    b.emitters[0].params.burst = 5;
    ParticleEffectArt h = plainArt("HELD");
    h.emitters[0].params.rate = 300.0f;
    h.emitters[0].params.flags |= kAgeHold;
    CHECK_OK(set.addArt(r));
    CHECK_OK(set.addArt(b));
    CHECK_OK(set.addArt(h));
    CHECK(set.start(startOf(1, "RATE", 0.1f, true)) == ParticleEffectSet::Result::Started);
    CHECK(set.start(startOf(2, "BURST", 0.1f, true)) == ParticleEffectSet::Result::Started);
    CHECK(set.start(startOf(3, "HELD", 0.1f, true)) == ParticleEffectSet::Result::Started);
    CHECK(set.stop(1) == ParticleEffectSet::Result::Stopped);
    CHECK(set.stop(2) == ParticleEffectSet::Result::Stopped);
    CHECK(set.stop(3) == ParticleEffectSet::Result::Stopped);
    CHECK(set.stop(3) == ParticleEffectSet::Result::Stopped);   // a second stop changes nothing
    CHECK(set.counters().stopped == 4 && set.counters().stopsDeferred == 3);
    set.tick(kDt);
    REQUIRE(set.instances().count(1) && set.instances().count(2) && set.instances().count(3));
    CHECK(set.instances().at(1).emitters[0]->live() == 10);
    CHECK(set.instances().at(2).emitters[0]->live() == 5);
    CHECK(set.instances().at(3).emitters[0]->live() == 10);
    std::vector<DrawItem> items;
    set.collect(items);
    CHECK(items.size() == 3);   // each drawn after its first tick
    set.tick(kDt);              // the stop now: no birth, the held particles die with it
    REQUIRE(set.instances().count(1) && set.instances().count(2));
    CHECK(set.instances().at(1).stopping && !set.instances().at(1).emitters[0]->emitting());
    CHECK(set.instances().at(1).emitters[0]->live() == 10);
    CHECK(set.instances().at(2).emitters[0]->live() == 5);
    CHECK(!set.instances().count(3));   // held, killed at the stop: dropped
    int ticks = 2;
    for (; ticks < 120 && !set.instances().empty(); ++ticks) set.tick(kDt);
    CHECK(set.instances().empty() && ticks > 25 && ticks < 40);   // about 1 s of life
    // a stop after the first tick takes effect at once (as before)
    CHECK(set.start(startOf(4, "RATE", 0.1f, true)) == ParticleEffectSet::Result::Started);
    set.tick(kDt);
    REQUIRE(set.instances().count(4));
    CHECK(set.stop(4) == ParticleEffectSet::Result::Stopped);
    CHECK(set.instances().at(4).stopping && !set.instances().at(4).emitters[0]->emitting());
    CHECK(set.counters().stopsDeferred == 3);
    // a re-post after a deferred stop takes the stop back: it emits on
    CHECK(set.start(startOf(5, "RATE", 0.1f, true)) == ParticleEffectSet::Result::Started);
    CHECK(set.stop(5) == ParticleEffectSet::Result::Stopped);
    CHECK(set.start(startOf(5, "RATE", 0.1f, true)) == ParticleEffectSet::Result::Extended);
    for (int i = 0; i < 3; ++i) set.tick(kDt);
    REQUIRE(set.instances().count(5));
    CHECK(!set.instances().at(5).stopping && set.instances().at(5).emitters[0]->emitting());
    CHECK(set.instances().at(5).emitters[0]->live() == 30);
}

// An art's VisEffect Scale reaches the particles' size: size keys 10 x Scale 1.7 x the size row 1.
C5R_TEST(art_scale_sizes_the_particles) {
    ParticleEffectSet set;
    ParticleEffectArt a = plainArt("SCALED");
    a.visScale = 1.7f;
    CHECK_OK(set.addArt(a));
    CHECK_OK(set.addArt(plainArt("PLAIN")));
    CHECK(set.start(startOf(1, "SCALED")) == ParticleEffectSet::Result::Started);
    CHECK(set.start(startOf(2, "PLAIN")) == ParticleEffectSet::Result::Started);
    for (int i = 0; i < 3; ++i) set.tick(kDt);
    std::vector<DrawItem> items;
    set.collect(items);
    REQUIRE(items.size() == 2 && items[0].draws && items[1].draws && !items[0].draws->empty() &&
            !items[1].draws->empty());
    // live_ is a map by handle: 1 (SCALED) first
    CHECK(approx((*items[0].draws)[0].size[0], 17.0f, 1e-3f));
    CHECK(approx((*items[1].draws)[0].size[0], 10.0f, 1e-3f));
}

// ---------------------------------------------------------------------------------------------- the art
C5R_TEST(art_rules) {
    ParticleEffectSet set;
    CHECK_ERR(set.addArt(ParticleEffectArt()), Err::BadLayout);   // no name, no emitter
    ParticleEffectArt empty = plainArt("EMPTY", 0);
    CHECK_ERR(set.addArt(empty), Err::BadLayout);
    CHECK_OK(set.addArt(plainArt("SMOKE")));
    CHECK(set.art("SMOKE") && set.art("SMOKE")->emitters.size() == 1);
    CHECK(set.art("FIRE") == nullptr);
    CHECK(set.start(startOf(1, "SMOKE")) == ParticleEffectSet::Result::Started);
    CHECK_ERR(set.addArt(plainArt("SMOKE", 2)), Err::Unsupported);   // in use: kept
    CHECK(set.art("SMOKE") && set.art("SMOKE")->emitters.size() == 1);
    CHECK_OK(set.addArt(plainArt("FIRE", 2)));
    CHECK(set.start(startOf(2, "NONE")) == ParticleEffectSet::Result::NoArt);
    CHECK(set.counters().noArt == 1 && set.instances().size() == 1);
}

// ---------------------------------------------------------------------------------------------- instance rules
C5R_TEST(start_repost_move_stop_drop) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(plainArt("SMOKE", 2)));
    ParticleEffectStart s = startOf(7, "SMOKE", 0.5f, false);
    CHECK(set.start(s) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(7) && set.instances().at(7).emitters.size() == 2);
    const ParticleInstance& in = set.instances().at(7);
    CHECK(in.emitters.size() == 2 && approx(in.age, 0) && approx(in.end, 0.5f) && !in.lasting && in.shown);
    CHECK(in.emitters[0]->emitting() && in.emitters[1]->emitting());
    for (int i = 0; i < 6; ++i) set.tick(kDt);   // 0.2 s
    CHECK(in.emitters[0]->live() > 0);
    // a re-post extends the end to age + duration and takes the new matrix
    s.world = at(300, 0, 0);
    CHECK(set.start(s) == ParticleEffectSet::Result::Extended);
    CHECK(approx(set.instances().at(7).end, 0.7f, 1e-3f) && approx(set.instances().at(7).world.m[12], 300));
    CHECK(set.move(7, at(310, 0, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    CHECK(set.move(99, at(0, 0, 0), PlotSight::Visible) == ParticleEffectSet::Result::Unknown);
    CHECK(set.stop(99) == ParticleEffectSet::Result::Unknown);
    // past the end: emission stops, particles live out their life, then the instance is dropped
    size_t dropped = 0;
    int ticks = 0;
    for (; ticks < 120 && set.instances().count(7); ++ticks) {
        dropped += set.tick(kDt);
        if (set.instances().count(7) && set.instances().at(7).age > 0.75f) CHECK(set.instances().at(7).stopping);
    }
    CHECK(dropped == 1 && !set.instances().count(7));
    CHECK(ticks > 20 && ticks < 60);   // about 0.7 s of emission + 1 s of life
    const ParticleSetCounters& c = set.counters();
    CHECK(c.started == 1 && c.extended == 1 && c.moved == 1 && c.dropped == 1 && c.unknown == 2);
    // a lasting effect emits until its stop
    ParticleEffectStart l = startOf(8, "SMOKE", 0.1f, true);
    CHECK(set.start(l) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(8) && !set.instances().at(8).emitters.empty());
    for (int i = 0; i < 60; ++i) set.tick(kDt);
    CHECK(set.instances().at(8).emitters[0]->emitting());
    CHECK(set.stop(8) == ParticleEffectSet::Result::Stopped);
    CHECK(!set.instances().at(8).emitters[0]->emitting() && set.instances().at(8).stopping);
    CHECK(set.stop(8) == ParticleEffectSet::Result::Stopped);   // a second stop changes nothing
    for (int i = 0; i < 60 && set.instances().count(8); ++i) set.tick(kDt);
    CHECK(!set.instances().count(8));
}

C5R_TEST(tick_refusals_and_redraws) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(plainArt("SMOKE")));
    CHECK(set.start(startOf(1, "SMOKE")) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(1) && !set.instances().at(1).emitters.empty());
    set.tick(kDt);
    const float age = set.instances().at(1).age;
    const size_t live = set.instances().at(1).emitters[0]->live();
    CHECK(set.tick(std::nanf("")) == 0 && set.tick(-1.0f) == 0 && set.tick(INFINITY) == 0);
    CHECK(approx(set.instances().at(1).age, age) && set.instances().at(1).emitters[0]->live() == live);
    set.tick(0.0f);   // a redraw: no time passes
    CHECK(approx(set.instances().at(1).age, age) && set.instances().at(1).emitters[0]->live() == live);
}

// ---------------------------------------------------------------------------------------------- fog of war
C5R_TEST(fow_mask_at_start_and_move) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(plainArt("VIS", 1, 2)));    // visible only (the default)
    CHECK_OK(set.addArt(plainArt("REV", 1, 1)));    // revealed only
    ParticleEffectStart s = startOf(1, "VIS");
    s.sight = PlotSight::Seen;
    CHECK(set.start(s) == ParticleEffectSet::Result::Hidden);   // the EXE does not make it (index -1)
    CHECK(!set.instances().count(1) && set.counters().notMade == 1);
    s.sight = PlotSight::Visible;
    CHECK(set.start(s) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(1) && !set.instances().at(1).emitters.empty());
    ParticleEffectStart r = startOf(2, "REV");
    r.sight = PlotSight::Seen;
    CHECK(set.start(r) == ParticleEffectSet::Result::Started);
    for (int i = 0; i < 5; ++i) set.tick(kDt);
    std::vector<DrawItem> items;
    set.collect(items);
    CHECK(items.size() == 2);
    // a move onto a plot the mask hides: not drawn, still simulated
    CHECK(set.move(1, at(0, 0, 0), PlotSight::Unexplored) == ParticleEffectSet::Result::Moved);
    CHECK(!set.instances().at(1).shown);
    const size_t live = set.instances().at(1).emitters[0]->live();
    set.tick(kDt);
    CHECK(set.instances().at(1).emitters[0]->live() >= live);
    set.collect(items);
    CHECK(items.size() == 1);
    CHECK(set.move(1, at(0, 0, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    set.collect(items);
    CHECK(items.size() == 2);
    // the fog off: no test
    set.setFog(false);
    ParticleEffectStart u = startOf(3, "VIS");
    u.sight = PlotSight::Unexplored;
    CHECK(set.start(u) == ParticleEffectSet::Result::Started);
    CHECK(set.move(1, at(0, 0, 0), PlotSight::Unexplored) == ParticleEffectSet::Result::Moved);
    CHECK(set.instances().at(1).shown);
}

// ---------------------------------------------------------------------------------------------- draw items
C5R_TEST(collect_items_and_wrap_copies) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(plainArt("SMOKE", 2)));
    CHECK(set.start(startOf(1, "SMOKE")) == ParticleEffectSet::Result::Started);
    std::vector<DrawItem> items;
    set.collect(items);
    CHECK(items.empty());   // nothing born yet
    for (int i = 0; i < 3; ++i) set.tick(kDt);
    set.collect(items);
    REQUIRE(items.size() == 2 && set.art("SMOKE"));
    for (size_t i = 0; i < items.size(); ++i) {
        CHECK(items[i].draws && !items[i].draws->empty() && items[i].style);
        CHECK(items[i].style == &set.art("SMOKE")->emitters[i].style);
        CHECK(items[i].frameCount == 1 && items[i].serial == i);
        CHECK(approx(items[i].emitter.y.y, 1) && approx(items[i].emitter.x.x, 1) && approx(items[i].emitter.z.z, 1));
        CHECK(approx(items[i].offset.x, 0));
        CHECK(approx((*items[i].draws)[0].pos.x, 100, 1e-2f) && approx((*items[i].draws)[0].pos.y, 200, 1e-2f));
    }
    set.collect(items, {-4096.0f, 0.0f, 4096.0f});
    REQUIRE(items.size() == 6);
    CHECK(approx(items[0].offset.x, -4096) && approx(items[1].offset.x, -4096) && approx(items[2].offset.x, 0));
    CHECK(approx(items[5].offset.x, 4096) && items[5].serial == 5);
    // the record's rotation turns the emitter's up
    ParticleEffectStart t = startOf(2, "SMOKE");
    t.world.m[0] = 0;
    t.world.m[1] = 1;
    t.world.m[4] = -1;
    t.world.m[5] = 0;
    CHECK(set.start(t) == ParticleEffectSet::Result::Started);
    for (int i = 0; i < 3; ++i) set.tick(kDt);
    set.collect(items);
    REQUIRE(items.size() == 4);
    // the record's quarter turn about z: x -> (0, 1, 0), y -> (-1, 0, 0), z stays (the placed axes, 5.14.1's 0x40)
    CHECK(approx(items[2].emitter.y.x, -1) && approx(items[2].emitter.y.y, 0));
    CHECK(approx(items[2].emitter.x.y, 1) && approx(items[2].emitter.x.x, 0) && approx(items[2].emitter.z.z, 1));
}

// ---------------------------------------------------------------------------------------------- install
// Every particle-only VisEffect of the install resolves and runs 1 s in a set; counts only (D83).
C5R_TEST(install_particle_only_effects_run) {
    c5r::gamefs::GameFiles gf;
    CHECK_OK(gf.open(c5r::gamefs::fromUtf8(c5r::test::gameDir())));
    c5r::units::GameFilesProvider files(gf);
    c5m::EffectLibrary lib;
    std::string err;
    CHECK(loadInstallEffects(gf, files, lib, err));
    size_t names = 0, particleOnly = 0, resolved = 0, emitters = 0, refusedBlocks = 0, ran = 0, items = 0, scaled = 0;
    size_t scaleAgrees = 0;
    std::map<std::string, size_t> why;
    ParticleEffectSet set;
    uint32_t handle = 1;
    for (const std::string& n : lib.names(c5m::FxKind::VisEffect)) {
        ++names;
        c5m::ResolvedEffect r;
        c5m::FxSubstitutions subs;
        subs.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
        if (!lib.resolve(files, n, subs, r, nullptr) || !isParticleOnlyEffect(r)) continue;
        ++particleOnly;
        ParticleEffectArt a;
        std::string w;
        if (!resolveParticleEffect(lib, files, n, a, &w)) {
            ++why[w.substr(0, w.find(':'))];
            continue;
        }
        ++resolved;
        const float want = r.def->has_transform ? r.def->scale : 1.0f;
        scaled += want != 1.0f;
        scaleAgrees += a.visScale == want;
        emitters += a.emitters.size();
        refusedBlocks += a.refused.size();
        CHECK_OK(set.addArt(a));
        ParticleEffectStart s = startOf(handle++, n, 1.0f, true);
        if (set.start(s) != ParticleEffectSet::Result::Started) continue;
        ++ran;
    }
    for (int i = 0; i < 30; ++i) set.tick(kDt);
    std::vector<DrawItem> out;
    set.collect(out);
    items = out.size();
    std::printf("install: %zu VisEffects, %zu particle-only, %zu resolved (%zu emitters, %zu blocks refused), %zu ran,"
                " %zu draw items after 1 s\n", names, particleOnly, resolved, emitters, refusedBlocks, ran, items);
    for (auto& k : why) std::printf("  not resolved: %s x %zu\n", k.first.c_str(), k.second);
    std::printf("install: %zu resolved VisEffects with a Transform Scale other than 1; the art carries it in %zu of %zu\n",
                scaled, scaleAgrees, resolved);
    CHECK(particleOnly > 0 && resolved == particleOnly && ran == resolved);
    CHECK(scaled > 0 && scaleAgrees == resolved);
    CHECK(refusedBlocks == 0);
    CHECK(items > 0);
    // stage 2: the divert's table is exactly these VisEffects, each with the duration its art carries
    std::vector<std::string> mixed;
    const std::map<std::string, float> table = particleOnlyEffects(lib, files, &mixed);
    std::printf("install: particleOnlyEffects %zu, particle and model (stage A) %zu\n", table.size(), mixed.size());
    CHECK(table.size() == particleOnly);
    size_t mixedInTable = 0;
    for (const std::string& m : mixed) mixedInTable += table.count(m);
    CHECK(mixedInTable == 0);
    size_t durationsEqual = 0;
    for (const auto& kv : table) {
        const ParticleEffectArt* a = set.art(kv.first);
        if (a && kv.second >= 0 && kv.second == a->duration) ++durationsEqual;
    }
    CHECK(durationsEqual == table.size());
}

C5R_TEST_MAIN
