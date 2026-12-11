// render/tests/effects/test_particle_trail.cpp - ticket 5375 (epic 0042, route S stage B): a steady emitter on a moving
// instance births more per second than at rest, by Fork's distance emission (effects-server.md 5.11.6 [C] for the term,
// 5.16 for the constant the set uses [I, fitted on 4794's stage A captures]). Synthetic emitter blocks; nothing of the
// game's files. Own code, GPL-3.0-or-later.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "c5r/effects/particle_effects.h"
#include "testkit.h"

using namespace c5r::effects;

namespace {

const float kDt = 1.0f / 60.0f;
// The set's distance emission (particle_effects.cpp kDistanceEmission): births per world unit moved, times the rate and
// the time scale (effects-server.md 5.16). The test states the value so that a change to it is a visible decision.
const float kK = 0.018f;
#define REQUIRE(c) do { if (!(c)) { CHECK(c); return; } } while (0)

// A steady emitter: rate 80 a second, life 10 s (nothing dies in the test), cap 10,000, a point.
std::vector<uint8_t> steadyBlock(float rate, float timeScale) {
    std::vector<uint8_t> b(1488, 0);
    auto f = [&](uint32_t off, float v) { std::memcpy(&b[off], &v, 4); };
    auto u = [&](uint32_t off, uint32_t v) { std::memcpy(&b[off], &v, 4); };
    u(0x100, 1488);
    u(0x104, 272);
    for (int k = 0; k < 4; ++k)
        for (int c = 0; c < 4; ++c) f(psbf::kColourKeys + 16 * k + 4 * c, 1.0f);
    f(psbf::kColourT1, 0.3f);
    f(psbf::kColourT2, 0.6f);
    f(psbf::kLifeMin, 10.0f);
    f(psbf::kLifeMax, 10.0f);
    for (int a = 0; a < 3; ++a) {
        f(psbf::kSizeMin + 4 * a, 10.0f);
        f(psbf::kSizeMax + 4 * a, 10.0f);
        f(psbf::kSizeRow + 4 * a, 1.0f);
    }
    f(psbf::kSizeMidT, 0.5f);
    for (int c = 0; c < 4; ++c) f(psbf::kColour1 + 4 * c, 1.0f);
    f(psbf::kCap, 10000.0f);
    f(psbf::kTimeScale, timeScale);
    f(psbf::kRate, rate);
    f(psbf::kRingMin, 1.0f);
    f(psbf::kRingMax, 1.0f);
    u(psbf::kFrameCount, 1);
    u(psbf::kShape, 8);   // a point
    return b;
}

ParticleEffectArt trailArt(const std::string& name, float rate, float timeScale) {
    ParticleEffectArt a;
    a.effect = name;
    a.fowMask = 2;
    a.duration = 0.1f;
    ParticleEmitterArt e;
    e.psb = "trail.psb";
    e.name = "e0";
    const std::vector<uint8_t> b = steadyBlock(rate, timeScale);
    CHECK_OK(decodeEmitter(b.data(), b.size(), e.params));
    e.style.textures = {"dust.dds"};
    a.emitters.push_back(e);
    return a;
}

M4 at(float x, float y, float z) {
    M4 m;
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    return m;
}

ParticleEffectStart lasting(uint32_t handle, const std::string& effect) {
    ParticleEffectStart s;
    s.handle = handle;
    s.effect = effect;
    s.world = at(100, 200, 0);
    s.duration = 0.1f;
    s.lasting = true;   // FOLLOWS: a trail on a bone, until its stop
    return s;
}

uint64_t births(const ParticleEffectSet& set, uint32_t h) {
    return set.instances().at(h).emitters[0]->counters().births;
}

}  // namespace

// Two trails of one art: one stands, one moves at 45 world units a second (4794's horsemen, effects-server.md 5.16). Over
// 1 s the standing one births rate x 1 s; the moving one rate x (1 + k x 45) more. The record scale is 1.
C5R_TEST(trail_moving_births_more_than_standing) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(trailArt("TRAIL", 80.0f, 1.0f)));
    CHECK(set.start(lasting(1, "TRAIL")) == ParticleEffectSet::Result::Started);
    CHECK(set.start(lasting(2, "TRAIL")) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(1) && set.instances().count(2));
    const float speed = 45.0f;
    float x = 100;
    for (int i = 0; i < 60; ++i) {
        x += speed * kDt;
        CHECK(set.move(2, at(x, 200, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
        set.tick(kDt);
    }
    const double still = static_cast<double>(births(set, 1)), moving = static_cast<double>(births(set, 2));
    const double wantStill = 80.0, wantMoving = 80.0 * (1.0 + kK * speed);
    std::printf("trail_moving_births_more_than_standing: still %.0f (want %.0f), moving %.0f (want %.1f)\n", still,
                wantStill, moving, wantMoving);
    CHECK(std::fabs(still - wantStill) <= 1.0);
    CHECK(std::fabs(moving - wantMoving) <= 1.5);
}

// The term follows the distance, not the number of moves: one move of 45 units per tick of 1 s, or 60 moves of 0.75
// units in 60 ticks, give the same births; and it scales with the time scale (+0x220), as the rate does.
C5R_TEST(trail_distance_term_follows_distance_and_time_scale) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(trailArt("TRAIL", 40.0f, 1.0f)));
    CHECK_OK(set.addArt(trailArt("FAST", 40.0f, 2.0f)));
    CHECK(set.start(lasting(1, "TRAIL")) == ParticleEffectSet::Result::Started);
    CHECK(set.start(lasting(2, "FAST")) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(1) && set.instances().count(2));
    CHECK(set.move(1, at(145, 200, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    CHECK(set.move(2, at(145, 200, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    set.tick(1.0f);
    const double one = static_cast<double>(births(set, 1)), fast = static_cast<double>(births(set, 2));
    const double wantOne = 40.0 * (1.0 + kK * 45.0), wantFast = 2.0 * 40.0 * (1.0 + kK * 45.0);
    std::printf("trail_distance_term_follows_distance_and_time_scale: one move %.0f (want %.1f), time scale 2 %.0f "
                "(want %.1f)\n", one, wantOne, fast, wantFast);
    CHECK(std::fabs(one - wantOne) <= 1.0);
    CHECK(std::fabs(fast - wantFast) <= 1.0);
}

// A stopped trail births nothing more, moved or not (the term adds to the emission, it does not start it).
C5R_TEST(trail_stopped_births_nothing_when_moved) {
    ParticleEffectSet set;
    CHECK_OK(set.addArt(trailArt("TRAIL", 80.0f, 1.0f)));
    CHECK(set.start(lasting(1, "TRAIL")) == ParticleEffectSet::Result::Started);
    REQUIRE(set.instances().count(1));
    set.tick(kDt);
    CHECK(set.stop(1) == ParticleEffectSet::Result::Stopped);
    const uint64_t before = births(set, 1);
    CHECK(set.move(1, at(300, 200, 0), PlotSight::Visible) == ParticleEffectSet::Result::Moved);
    set.tick(kDt);
    CHECK(births(set, 1) == before);
}

C5R_TEST_MAIN
