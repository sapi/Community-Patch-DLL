// render/tests/units/test_prepare_phases.cpp - ticket 5240 (U2 step 1; research/07-architecture-decisions/
// architect-2026-12-05-units-prepare-split.md 4 and 9): UnitRenderer::prepare in three phases (resolve, evaluate,
// emit) against the reference path it keeps (setPrepareReference: the one-pass rule before 5240), on VP's real unit art.
// Own code, 2026-12-06.
//
//   phases_equal_reference_module      the module's pose (ModulePose) over generated scenes: 3 seeds x 60 frames, each
//                                      frame 1-3 wrap copies (the same units moved; prepared one after the other), 34
//                                      of a pool of 60 units of the catalogue's art rows: default and named clips,
//                                      fortified units, a dropped clip (5215: one clip file the loader refuses as
//                                      undecodable), static meshes with and without bones, dead figures; units that
//                                      fail in the resolve (a player not in the scene, a figure index out of range in
//                                      the input and from the placement, a clip not named, a failed placement, art
//                                      rows that do not load). Evaluation in order, in reverse and shuffled over the
//                                      four scratch slots. Every plan equal to the reference's: statuses (code, text,
//                                      warnings), art, placement, blocks, draws (model, mesh, material, member, block
//                                      numbers, cb0 bytes), the palette byte for byte.
//   phases_equal_reference_controller  the same with the controller's source (ControllerPose over ModulePose) and
//                                      programs set per figure each frame: one Sample, blends with and without a mask,
//                                      masks with bones and masks named only by a binding (4410: TrackMaskAIM_LAYER,
//                                      bound or not by the model), five-node chains, a dropped clip's Sample, figures
//                                      without a program and programs that fail their checks.
//   phases_equal_reference_rows_only   a source that does not split (rows() asked in the resolve).
//   evaluate_failure_compaction        units made to fail in the evaluation (the test hook) as the first, a middle
//                                      and the last unit, two at once, and every unit: the plan equals the reference's
//                                      with those units failed and the later units' regions and block numbers moved
//                                      down (an oracle written here from the reference plan).
//   evaluate_allocates_nothing         the failing-first property: after the first frame the evaluation makes no heap
//                                      allocation (a counting operator new in this file) and asks no cache (the
//                                      module's and the clip cache's counters unchanged across it).
// Inputs (read only): the install (C5R_GAME_DIR; VP as DLC there, else its mod roots, units_mods.h), the EXE (C5R_EXE),
// the catalogue's database copy (C5R_UNITS_DB) and figure table, as test_pose_catalogue.cpp. A missing input skips,
// and build.py counts a skip as a failure.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/unitanim/controller_pose.h"
#include "c5r/units/pose.h"
#include "c5r/units/units.h"
#include "units_mods.h"
#include "units_testkit.h"

// ---------------------------------------------------------------------------------------------- the allocation counter
namespace {
std::atomic<bool> g_counting(false);
std::atomic<size_t> g_allocations(0);
void* counted(size_t n) {
    if (g_counting.load(std::memory_order_relaxed)) g_allocations.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
}  // namespace
void* operator new(size_t n) { return counted(n); }
void* operator new[](size_t n) { return counted(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

using namespace c5r;
using namespace c5r::units;

#include "prepare_rig.h"   // 5250: Inputs, Rng, the sources, diffPlans, withFailed, Side, Rig

namespace {

// Evaluation runners: in order (null), in reverse over the four slots, shuffled.
void setRunner(UnitRenderer& ur, int kind, uint64_t seed) {
    if (kind == 0) {
        ur.setEvaluateRunner(nullptr);
    } else if (kind == 1) {
        ur.setEvaluateRunner([](size_t n, const UnitRenderer::EvaluateFn& fn) {
            for (size_t i = n; i-- > 0;) fn(i, i % UnitRenderer::kEvaluateSlots);
        });
    } else {
        ur.setEvaluateRunner([seed](size_t n, const UnitRenderer::EvaluateFn& fn) {
            std::vector<size_t> order(n);
            for (size_t i = 0; i < n; ++i) order[i] = i;
            Rng r(seed + n);
            for (size_t i = n; i > 1; --i) std::swap(order[i - 1], order[r.below(i)]);
            for (size_t k = 0; k < n; ++k) fn(order[k], (k * 3) % UnitRenderer::kEvaluateSlots);
        });
    }
}

void runEqual(Mode mode, const char* name) {
    Inputs in;
    Rig rig(in, mode);
    for (uint64_t seed = 1; seed <= 3; ++seed) {
        Rng rng(seed);
        std::vector<UnitInput> pool = rig.pool(rng);
        for (int frame = 0; frame < 60; ++frame) {
            setRunner(rig.split.ur, frame % 3, seed * 1000 + static_cast<uint64_t>(frame));
            for (UnitInput& u : pool) rig.vary(u, rng, frame);
            if (mode == Mode::Controller) rig.setPrograms(pool, rng, frame);
            UnitScene sc;
            sc.water_level = 10.117f;
            sc.players.push_back(rig.player);
            const size_t start = rng.below(pool.size());
            for (size_t k = 0; k < 34; ++k) sc.units.push_back(pool[(start + k) % pool.size()]);
            const size_t copies = 1 + rng.below(3);
            for (size_t c = 0; c < copies; ++c) {   // wrap copies: the same units moved, prepared one after the other
                UnitScene copy = sc;
                for (UnitInput& u : copy.units) u.plot_x += static_cast<int32_t>(80 * c);
                rig.compare(copy, std::string(name) + " seed " + std::to_string(seed) + " frame " + std::to_string(frame) +
                                      " copy " + std::to_string(c));
            }
        }
    }
    rig.report(name);
    CHECK(rig.drawn > 1000u);
    CHECK(rig.failed > 100u);
    CHECK(rig.failures.size() >= 4u);   // BadInput, PlacementFailed, ClipNotFound and the art row's own code
}

}  // namespace

C5R_TEST(phases_equal_reference_module) { runEqual(Mode::Module, "module"); }

C5R_TEST(phases_equal_reference_controller) { runEqual(Mode::Controller, "controller"); }

C5R_TEST(phases_equal_reference_rows_only) { runEqual(Mode::RowsOnly, "rows only"); }

C5R_TEST(evaluate_failure_compaction) {
    Inputs in;
    Rig rig(in, Mode::Controller);
    std::set<int32_t> failIds;
    rig.split.ur.setEvaluateFailureForTests([&failIds](const UnitInput& u) { return failIds.count(u.id) != 0; });
    Rng rng(11);
    std::vector<UnitInput> pool = rig.pool(rng);
    size_t cases = 0, failedUnits = 0;
    for (int frame = 0; frame < 24; ++frame) {
        for (UnitInput& u : pool) rig.vary(u, rng, frame);
        rig.setPrograms(pool, rng, frame);
        UnitScene sc;
        sc.water_level = 3.5f;
        sc.players.push_back(rig.player);
        for (size_t k = 0; k < 30; ++k) sc.units.push_back(pool[(static_cast<size_t>(frame) * 5 + k) % pool.size()]);
        // which units pass the resolve: the reference plan's drawn units
        FramePlan probe;
        CHECK_OK(rig.ref.ur.prepare(sc, nullptr, probe));
        std::vector<int32_t> ok;
        for (const UnitPlan& u : probe.units)
            if (u.status.ok() && u.blocks > 0) ok.push_back(u.id);
        CHECK(ok.size() >= 3u);
        if (ok.size() < 3) continue;
        std::vector<std::set<int32_t>> sets = {{ok.front()}, {ok[ok.size() / 2]}, {ok.back()},
                                               {ok[1], ok[ok.size() - 2]}, std::set<int32_t>(ok.begin(), ok.end())};
        for (size_t s = 0; s < sets.size(); ++s) {
            failIds = sets[s];
            setRunner(rig.split.ur, static_cast<int>(s % 3), static_cast<uint64_t>(frame));
            rig.compare(sc, "compaction frame " + std::to_string(frame) + " set " + std::to_string(s), &failIds);
            ++cases;
            failedUnits += failIds.size();
        }
        failIds.clear();
        rig.compare(sc, "compaction frame " + std::to_string(frame) + " none");
    }
    std::printf("compaction: %zu cases, %zu units failed in the evaluation, every plan equal to the oracle\n", cases,
                failedUnits);
    CHECK(cases >= 100u);
}

C5R_TEST(evaluate_allocates_nothing) {
    Inputs in;
    for (Mode mode : {Mode::Controller, Mode::Module}) {
        Rig rig(in, mode);
        Rng rng(5);
        std::vector<UnitInput> pool = rig.pool(rng);
        for (UnitInput& u : pool) rig.vary(u, rng, 0);
        UnitScene sc;
        sc.water_level = 1.0f;
        sc.players.push_back(rig.player);
        for (size_t k = 0; k < 40; ++k) sc.units.push_back(pool[k]);
        // the same programs' structure every frame, the times moving (as a held camera over animating units)
        std::vector<std::pair<size_t, size_t>> allocs;   // (frame, allocations in the evaluation)
        size_t evaluated = 0;
        bool cacheTouched = false;
        ModulePose& mod = *rig.split.mod;
        rig.split.ur.setEvaluateRunner([&](size_t n, const UnitRenderer::EvaluateFn& fn) {
            const ClipCache::Stats c0 = mod.cache().stats();
            const size_t h0 = mod.worldHits(), s0 = mod.worldSamples(), n0 = mod.samples(), d0 = mod.droppedRequests(),
                         m0 = mod.models();
            g_allocations.store(0);
            g_counting.store(true);
            for (size_t i = 0; i < n; ++i) fn(i, 0);
            g_counting.store(false);
            const ClipCache::Stats c1 = mod.cache().stats();
            if (c1.hits != c0.hits || c1.binds != c0.binds || c1.entries != c0.entries || mod.worldHits() != h0 ||
                mod.worldSamples() != s0 || mod.samples() != n0 || mod.droppedRequests() != d0 || mod.models() != m0)
                cacheTouched = true;
            evaluated += n;
        });
        for (int frame = 0; frame < 12; ++frame) {
            if (mode == Mode::Controller) {
                Rng same(9);   // the same programs every frame, their times moving with the frame
                rig.setPrograms(pool, same, frame);
            }
            UnitScene f = sc;
            for (UnitInput& u : f.units)
                for (FigureInput& fi : u.figures) fi.t += 0.05f * static_cast<float>(frame);   // ...at moving times
            FramePlan plan;
            CHECK_OK(rig.split.ur.prepare(f, nullptr, plan));
            allocs.push_back(std::make_pair(static_cast<size_t>(frame), g_allocations.load()));
            CHECK(plan.drawn() > 10u);
        }
        std::printf("allocations in the evaluation (%s), frame: count:", mode == Mode::Controller ? "controller" : "module");
        for (const auto& a : allocs) std::printf(" %zu:%zu", a.first, a.second);
        std::printf("; %zu units evaluated\n", evaluated);
        for (size_t k = 1; k < allocs.size(); ++k)
            if (allocs[k].second != 0)
                test::fail(__FILE__, __LINE__, "frame " + std::to_string(allocs[k].first) + ": " +
                                                   std::to_string(allocs[k].second) + " heap allocations in the evaluation");
        CHECK(!cacheTouched);
        CHECK(evaluated > 200u);
    }
}

C5R_TEST_MAIN
