// render/tests/unitanim/test_held_request.cpp - ticket 5160 (epic 0042; unit-combat-server.md, "5160"): a rider left
// looping its shuffle after a fight. The omni mounted machine (1_omni_mounted_state_01) takes the shuffle request (1450)
// from its run loop (17) into its shuffle state (23), which reads only 1450, 1120, 1400 and 1200 and goes back to the run
// loop at its clip's end only while path 4 still holds 1450. 5077's end-of-fight flush (Sim::homeWaitsReface) writes a
// rider's held stand (1000) at once; a rider still in 23 loses its only exit and loops its shuffle until the unit's next
// request (W227's 5122 trace: wh_knight figure 0, kn_kill figure 1 on main). The same for the limit's Done 1000 and for
// 5136's residual (c): the end batch writes 1400 then 1000 in one frame.
// The fix: ControllerOptions::hold_stranding_request (default on, off = the rule before 5160): a request that would take
// every exit of the figure's state away is held and written once the figure's state reads it.
// Install-backed (C5R_GAME_DIR; VP as DLC there, else its mod roots, ../units/units_mods.h): the Knight's real member
// (ART_DEF_UNIT_MEMBER_KNIGHT, Knight.fxsxml, the install's machine and clips) through the controller as the server opens
// it, on hand timelines. Files are read at run time, nothing from them in git (D83). A missing input skips (exit 77),
// which build.py counts as a failure. The Machine Gun case of 5102 (test_dead_entry.cpp) is played again here with the
// hold on and off: 5102's repair writes path 3, never path 4, and must not change.
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "c5models/logic.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/unitanim/controller.h"
#include "c5r/unitanim/driver.h"
#include "c5r/unitanim/timeline.h"
#include "c5r/units/art.h"
#include "c5r/units/draw.h"
#include "c5r/units/pose.h"
#include "../units/units_mods.h"
#include "../units/units_testkit.h"

using namespace c5r::unitanim;

namespace {

struct Install {
    c5r::gamefs::GameFiles gf;
    std::unique_ptr<c5r::units::GameFilesProvider> files;
    c5m::StringDatabase strings;
    Install() {
        const std::string dir = c5r::test::gameDir();
        c5r::gamefs::GameFiles::Options o;
        o.extraLooseRoots = units_test::installModRoots(dir);
        CHECK_OK(gf.open(c5r::gamefs::fromUtf8(dir), o));
        files.reset(new c5r::units::GameFilesProvider(gf));
        CHECK_UNIT(c5r::units::loadStringDatabases(gf.names(), *files, strings), c5r::units::UnitCode::Ok);
    }
};

void commonTables(c5m::TsvTables& db) {
    using units_test::tsv;
    c5m::Error e;
    db.add("Eras", tsv({{"Type", "ArtPrefix"}, {"ERA_ANCIENT", "ANCIENT"}}), &e);
    db.add("Civilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("MinorCivilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("PlayerColors", tsv({{"Type", "SecondaryColor"}}), &e);
    db.add("Colors", tsv({{"Type", "Red", "Green", "Blue", "Alpha"}}), &e);
}

// The Knight's and the Machine Gun's art rows as 0327's database copy has them (VP 5.4.7): ART_DEF_UNIT_KNIGHT,
// formation DefaultCavalry, ART_DEF_UNIT_MEMBER_KNIGHT x 5, scale 0.12, Knight.fxsxml; ART_DEF_UNIT_MACHINEGUN (5102's).
void tables(c5m::TsvTables& db) {
    using units_test::tsv;
    c5m::Error e;
    db.add("Units", tsv({{"Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
                         {"UNIT_KNIGHT", "ART_DEF_UNIT_KNIGHT", "0", "0"},
                         {"UNIT_MACHINE_GUN", "ART_DEF_UNIT_MACHINEGUN", "0", "0"}}),
           &e);
    db.add("ArtDefine_UnitInfos", tsv({{"Type", "Formation", "DamageStates"},
                                       {"ART_DEF_UNIT_KNIGHT", "DefaultCavalry", "1"},
                                       {"ART_DEF_UNIT_MACHINEGUN", "ThreeBigGuns", "1"}}),
           &e);
    db.add("ArtDefine_UnitInfoMemberInfos",
           tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
                {"ART_DEF_UNIT_KNIGHT", "ART_DEF_UNIT_MEMBER_KNIGHT", "5"},
                {"ART_DEF_UNIT_MACHINEGUN", "ART_DEF_UNIT_MEMBER_MACHINEGUN", "3"}}),
           &e);
    db.add("ArtDefine_UnitMemberInfos",
           tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
                {"ART_DEF_UNIT_MEMBER_KNIGHT", "0.12", "\\N", "", "Assets/Units/Knight/Knight.fxsxml", "ARMOR"},
                {"ART_DEF_UNIT_MEMBER_MACHINEGUN", "0.12", "\\N", "", "WW1_Machinegun.fxsxml", "METAL"}}),
           &e);
    commonTables(db);
}

const int kKnights = 5;
const int kFrames = 220;      // frames of 0.03 s
const int kRun = 10;          // the run (1400): the run loop (17) from about frame 16
const int kShuffle = 40;      // the shuffle (1450): 17 -> 23 in this frame's update
const int kStand = 41;        // the stand (1000) while the figure is still in 23 (its clip is about 5 frames)
const int kShuffleState = 23, kIdleState = 1, kDeathState = 13, kDeadState = 21;

std::string head(uint64_t seed) {
    return "c5anim\t1\nscene\t-\t" + std::to_string(seed) + "\tfree\n" +
           "player\t2\tPLAYERCOLOR_SPAIN\tCIVILIZATION_SPAIN\tERA_MODERN\n";
}
const char* kKnight = "ev\t2\t500\tcreate\tUNIT_KNIGHT\tART_DEF_UNIT_KNIGHT\t94\t39\t-\t-\t-\t2\t156\t0\t100\t-\t8\t1\t0\t0\n";

// A knight's hand timeline: per frame k (1-based) the event lines `at(k)` returns
template <class F>
std::string knightTimeline(uint64_t seed, F at) {
    std::string t = head(seed) + kKnight;
    for (int k = 1; k <= kFrames; ++k) {
        t += "frame\t" + std::to_string(k) + "\t0.03\t-\t-\n";
        t += at(k);
    }
    return t;
}
std::string act(const char* a, const char* figs = "*") {
    return std::string("ev\t2\t500\taction\t") + a + "\t-\t" + figs + "\n";
}

struct Run {
    std::vector<std::vector<int>> states;   // per frame, per figure: the machine state id (-1: no program)
    std::string trace;                      // states, clip instances and trigger counts per frame (on/off equality)
    size_t heldCounted = 0, writtenCounted = 0;   // summed ApplyCounts
    Controller::HeldStats stats;
    size_t repairs = 0;
    bool ok = true;
};

Run play(Install& in, c5r::units::ArtResolver& resolver, const std::string& text, int32_t id, int figures,
         const ControllerOptions& base) {
    Run r;
    Timeline tl;
    const TimelineStatus ts = parseTimeline(text, nullptr, tl);
    CHECK(ts.ok());
    if (!ts.ok()) {
        std::printf("timeline refused: %s\n", ts.str().c_str());
        r.ok = false;
        return r;
    }
    ResolverArtSource src(resolver);
    ClipGraphFactory graphs(c5r::units::clipLoaderFromProvider(*in.files, &in.strings));
    ControllerOptions opt = base;
    opt.seed = tl.seed;
    opt.strings = &in.strings;
    Controller c;
    c.open(*in.files, src, graphs, opt);
    c.addPlayers(tl.players);
    c.start(c5r::units::UnitScene());
    for (size_t fi = 0; fi < tl.frames.size(); ++fi) {
        CHECK(c.apply(tl.frames[fi]).ok());
        r.heldCounted += c.lastApply().held_requests;
        r.writtenCounted += c.lastApply().held_written;
        const AnimStatus* us = c.status(2, id);
        CHECK(us && us->ok());
        if (!us || !us->ok()) {
            std::printf("frame %zu: %s\n", fi, us ? us->text.c_str() : "no unit");
            r.ok = false;
            return r;
        }
        std::vector<int> st(static_cast<size_t>(figures), -1);
        for (const FigureProgram& p : c.programs())
            if (p.player == 2 && p.id == id && p.figure < static_cast<uint32_t>(figures)) {
                st[p.figure] = p.state;
                r.trace += std::to_string(p.state) + "/" + std::to_string(p.instance) + " ";
            }
        r.trace += "t" + std::to_string(c.triggers().size()) + "\n";
        r.states.push_back(st);
    }
    r.stats = c.heldStats();
    r.repairs = c.deadEntryRepairs();
    return r;
}

struct Setup {
    Install in;
    c5m::TsvTables db;
    c5r::units::ArtResolver resolver;
    Setup() {
        tables(db);
        CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    }
};

// on: the controller's defaults as the server opens it (so a build with the default flipped false, main's rule, fails
// the cases: the failing-first proof); off: the switch off by hand
ControllerOptions arm(bool on) {
    ControllerOptions o;
    if (!on) o.hold_stranding_request = false;
    return o;
}

// The figures that the stand meets in the shuffle state. An event line written after 'frame k' applies with frame k + 1
// (5102's test: "it applies next frame"); states[k - 1] is the state after frame k, so the stand (after frame kStand,
// applied with kStand + 1) meets the state after frame kStand: states[kStand - 1].
std::vector<int> inShuffleAtStand(const Run& r) {
    std::vector<int> out;
    for (int f = 0; f < kKnights; ++f)
        if (r.states[kStand - 1][static_cast<size_t>(f)] == kShuffleState) out.push_back(f);
    return out;
}

}  // namespace

// (1) The failing case (main: the rule off). The run, the shuffle and, one frame later, the stand (5077's end flush as
// trigger_scene shows it): off, every figure the stand meets in 23 stays in 23 to the timeline's end (6 s); on, none
// does: each is held, leaves 23 by its own exit and ends idle.
C5R_TEST(a_stand_written_into_the_shuffle_state_is_held_until_the_run_loop_takes_it) {
    CHECK(ControllerOptions().hold_stranding_request);   // the default (a fault fix, D255)
    Setup s;
    size_t met = 0, offStuck = 0, onStuck = 0, onIdle = 0;
    double maxHold = 0;
    for (uint64_t seed = 1; seed <= 6; ++seed) {
        const std::string t = knightTimeline(seed, [](int k) {
            return k == kRun ? act("run") : k == kShuffle ? act("walk") : k == kStand ? act("idle") : std::string();
        });
        const Run on = play(s.in, s.resolver, t, 500, kKnights, arm(true));
        const Run off = play(s.in, s.resolver, t, 500, kKnights, arm(false));
        if (!on.ok || !off.ok) continue;
        const std::vector<int> fs = inShuffleAtStand(off);
        CHECK(fs == inShuffleAtStand(on));   // the same machine up to the stand
        met += fs.size();
        for (int f : fs) {
            if (off.states.back()[static_cast<size_t>(f)] == kShuffleState) ++offStuck;
            if (on.states.back()[static_cast<size_t>(f)] == kShuffleState) ++onStuck;
            if (on.states.back()[static_cast<size_t>(f)] == kIdleState) ++onIdle;
        }
        CHECK_EQ(on.stats.held, fs.size());
        CHECK_EQ(on.stats.written, fs.size());   // each written by a state that reads it, none at the cap
        CHECK_EQ(on.stats.capped, static_cast<size_t>(0));
        CHECK_EQ(on.heldCounted, on.stats.held);
        CHECK_EQ(on.writtenCounted, on.stats.written);
        CHECK_EQ(off.stats.held, static_cast<size_t>(0));
        CHECK_EQ(off.heldCounted, static_cast<size_t>(0));
        if (on.stats.max_s > maxHold) maxHold = on.stats.max_s;
        std::printf("seed %llu: %zu figures in 23 at the stand; off left in 23: %s; on held %zu, longest hold %.3f s\n",
                    static_cast<unsigned long long>(seed), fs.size(), fs.empty() ? "-" : "see counts", on.stats.held,
                    on.stats.max_s);
        if (fs.size() != on.stats.held || seed == 1)   // the figures' states around the stand, both arms
            for (int k = kShuffle - 5; k <= kStand + 20 && k <= kFrames; ++k) {
                std::string l = "  frame " + std::to_string(k) + " off";
                for (int f = 0; f < kKnights; ++f) l += " " + std::to_string(off.states[k - 1][static_cast<size_t>(f)]);
                l += " | on";
                for (int f = 0; f < kKnights; ++f) l += " " + std::to_string(on.states[k - 1][static_cast<size_t>(f)]);
                std::printf("%s\n", l.c_str());
            }
    }
    std::printf("figures met in 23: %zu; off stuck %zu; on stuck %zu, idle %zu; longest hold %.3f s\n", met, offStuck,
                onStuck, onIdle, maxHold);
    CHECK(met >= 10);              // the case is exercised
    CHECK_EQ(offStuck, met);       // main: every one loops its shuffle
    CHECK_EQ(onStuck, static_cast<size_t>(0));
    CHECK_EQ(onIdle, met);
    CHECK(maxHold > 0 && maxHold < 1.0);   // below held_request_cap_s
}

// (2) 5136's residual (c), the end batch: the shuffle, then the run (1400) and the stand (1000) in ONE frame while the
// figure is in 23. Off: path 4 keeps 1000 and the figure stays in 23. On: 23 reads 1400 (written), the 1000 is held
// and the run loop takes it: idle.
C5R_TEST(the_end_batch_run_then_stand_in_one_frame_ends_idle) {
    Setup s;
    size_t met = 0, offStuck = 0, onIdle = 0;
    for (uint64_t seed = 1; seed <= 6; ++seed) {
        const std::string t = knightTimeline(seed, [](int k) {
            return k == kRun ? act("run") : k == kShuffle ? act("walk") : k == kStand ? act("run") + act("idle") : std::string();
        });
        const Run on = play(s.in, s.resolver, t, 500, kKnights, arm(true));
        const Run off = play(s.in, s.resolver, t, 500, kKnights, arm(false));
        if (!on.ok || !off.ok) continue;
        const std::vector<int> fs = inShuffleAtStand(off);
        met += fs.size();
        for (int f : fs) {
            if (off.states.back()[static_cast<size_t>(f)] == kShuffleState) ++offStuck;
            if (on.states.back()[static_cast<size_t>(f)] == kIdleState) ++onIdle;
        }
        CHECK_EQ(on.stats.held, fs.size());
        CHECK_EQ(on.stats.capped, static_cast<size_t>(0));
    }
    std::printf("end batch: %zu figures in 23; off stuck %zu; on idle %zu\n", met, offStuck, onIdle);
    CHECK(met >= 10);
    CHECK_EQ(offStuck, met);
    CHECK_EQ(onIdle, met);
}

// (3a) Never held: a death. A kill of figures 0-2 while they are in 23 (no stand before it), and a kill of figures 0-2
// two frames after a held stand: the death is written at once in both (on equals off frame by frame where nothing was
// held; the held stand is dropped), and the killed figures enter the death state on the same frame on and off.
C5R_TEST(a_death_is_never_held_and_drops_a_held_request) {
    Setup s;
    size_t killed = 0;
    for (uint64_t seed = 1; seed <= 4; ++seed) {
        const std::string a = knightTimeline(seed, [](int k) {
            return k == kRun ? act("run") : k == kShuffle ? act("walk") : k == kStand ? std::string("ev\t2\t500\tkill\t0,1,2\n")
                                                                                       : std::string();
        });
        const Run on = play(s.in, s.resolver, a, 500, kKnights, arm(true));
        const Run off = play(s.in, s.resolver, a, 500, kKnights, arm(false));
        if (!on.ok || !off.ok) continue;
        CHECK_EQ(on.stats.held, static_cast<size_t>(0));
        CHECK(on.trace == off.trace);   // nothing held: the same controller, byte for byte in what it gives
        const std::string b = knightTimeline(seed, [](int k) {
            return k == kRun ? act("run") : k == kShuffle ? act("walk") : k == kStand ? act("idle")
                 : k == kStand + 2 ? std::string("ev\t2\t500\tkill\t0,1,2\n") : std::string();
        });
        const Run on2 = play(s.in, s.resolver, b, 500, kKnights, arm(true));
        const Run off2 = play(s.in, s.resolver, b, 500, kKnights, arm(false));
        if (!on2.ok || !off2.ok) continue;
        for (int f = 0; f < 3; ++f) {
            const size_t fz = static_cast<size_t>(f);
            // the frame the figure enters the death (13) and where it ends: the same on and off
            auto dies = [fz](const Run& r) {
                for (size_t k = 0; k < r.states.size(); ++k)
                    if (r.states[k][fz] == kDeathState || r.states[k][fz] == kDeadState) return static_cast<int>(k);
                return -1;
            };
            CHECK(dies(on2) > 0);
            CHECK_EQ(dies(on2), dies(off2));
            CHECK_EQ(on2.states.back()[fz], off2.states.back()[fz]);
            ++killed;
        }
        // the held stands of the killed figures were dropped, never written
        size_t heldKilled = 0;
        for (int f : inShuffleAtStand(off2))
            if (f < 3) ++heldKilled;
        CHECK(on2.stats.replaced >= heldKilled);
    }
    CHECK(killed > 0);
}

// (3b) Never held: a fight's first request. An idle knight (no request before) asked combat ready (1600), a run
// (1400), a strike (1100) or the shuffle stance (1450): on equals off, byte for byte, and nothing is held.
C5R_TEST(a_fights_first_request_is_never_held) {
    Setup s;
    const char* firsts[] = {"combat_ready", "run", "attack", "walk", "charge"};
    for (uint64_t seed = 1; seed <= 3; ++seed)
        for (const char* a : firsts) {
            const std::string t = knightTimeline(seed, [a](int k) { return k == kShuffle ? act(a) : std::string(); });
            const Run on = play(s.in, s.resolver, t, 500, kKnights, arm(true));
            const Run off = play(s.in, s.resolver, t, 500, kKnights, arm(false));
            if (!on.ok || !off.ok) continue;
            CHECK_EQ(on.stats.held, static_cast<size_t>(0));
            if (on.trace != off.trace)
                c5r::test::fail(__FILE__, __LINE__, std::string("first request ") + a + " seed " +
                                                        std::to_string(seed) + ": on differs from off");
        }
}

// (3c) Never held: 5102's repair. The Machine Gun's B7H history (test_dead_entry.cpp: run, bombard defend, idle, 20 s
// idle, combat ready, the strike 1.9 s later) over seeds 1-40: the hold on and off give the same repairs, the same
// controller output, and nothing is held.
namespace {
const int kMgRequest = 2000, kMgStrike = kMgRequest + 190, kMgFrames = kMgStrike + 600;
std::string mgTimeline(uint64_t seed) {
    std::string t = head(seed);
    t += "ev\t2\t17435\tcreate\tUNIT_MACHINE_GUN\tART_DEF_UNIT_MACHINEGUN\t94\t39\t-\t-\t-\t2\t156\t0\t100\t-\t8\t1\t0\t0\n";
    for (int k = 1; k <= kMgFrames; ++k) {
        t += "frame\t" + std::to_string(k) + "\t0.01\t-\t-\n";
        if (k == 10) t += "ev\t2\t17435\taction\trun\t-\t*\n";
        if (k == 40) t += "ev\t2\t17435\taction\tbombard_defend\t-\t*\n";
        if (k == 400) t += "ev\t2\t17435\taction\tidle\t-\t*\n";
        if (k == kMgRequest) t += "ev\t2\t17435\taction\tcombat_ready\t-\t0,1,2\n";
        if (k == kMgStrike) t += "ev\t2\t17435\taction\tbombard\t-\t0,1,2\n";
    }
    return t;
}
}  // namespace

C5R_TEST(the_5102_repair_is_never_held_and_unchanged) {
    Setup s;
    size_t repairsOn = 0, repairsOff = 0, held = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed) {
        const std::string t = mgTimeline(seed);
        const Run on = play(s.in, s.resolver, t, 17435, 3, arm(true));
        const Run off = play(s.in, s.resolver, t, 17435, 3, arm(false));
        if (!on.ok || !off.ok) continue;
        repairsOn += on.repairs;
        repairsOff += off.repairs;
        held += on.stats.held;
        if (on.trace != off.trace)
            c5r::test::fail(__FILE__, __LINE__, "seed " + std::to_string(seed) + ": the hold changed the B7H case");
    }
    std::printf("5102's case: repairs on %zu, off %zu; held %zu\n", repairsOn, repairsOff, held);
    CHECK(repairsOn > 0);
    CHECK_EQ(repairsOn, repairsOff);
    CHECK_EQ(held, static_cast<size_t>(0));
}

// (4) The cap: with held_request_cap_s 0 the held stand is written at the next update, as before but one update later:
// the figure is stranded as off (the cap bounds the hold, it is not a second way out).
C5R_TEST(the_cap_writes_a_held_request_as_before) {
    Setup s;
    size_t met = 0, stuck = 0, capped = 0;
    for (uint64_t seed = 1; seed <= 3; ++seed) {
        const std::string t = knightTimeline(seed, [](int k) {
            return k == kRun ? act("run") : k == kShuffle ? act("walk") : k == kStand ? act("idle") : std::string();
        });
        ControllerOptions o = arm(true);
        o.held_request_cap_s = 0;
        const Run on = play(s.in, s.resolver, t, 500, kKnights, o);
        if (!on.ok) continue;
        for (int f : inShuffleAtStand(on)) {
            ++met;
            if (on.states.back()[static_cast<size_t>(f)] == kShuffleState) ++stuck;
        }
        capped += on.stats.capped;
    }
    CHECK(met > 0);
    CHECK_EQ(stuck, met);
    CHECK_EQ(capped, met);
}

C5R_TEST_MAIN
