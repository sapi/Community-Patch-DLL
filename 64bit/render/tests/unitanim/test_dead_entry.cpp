// render/tests/unitanim/test_dead_entry.cpp - ticket 5102 (epic 0042; unit-combat-server.md, "5102"): a figure that is
// in its fidget when combat ready (1600) is asked enters the omni machine's ENTER_COMBAT_READY (8) by the 3 -> 8
// socket, whose 1600 and 1100 groups write path 2 = 1 but not path 3. 8's one way out (8 -> 12) needs P3 == 0 (and the
// 1600 clip's length) or P3 == 1 (and 0.2 s). After a bombard defend entered from a run (17 -> 15 writes P3 = 2) path
// 3 holds 2, so the figure never leaves 8, never takes the strike the core asks, and the fight holds to its 12 s limit
// with the figure frozen in its combat-ready pose (4779's B7H, seq 48651: the Machine Gun 2/17435's figure 1).
// Install-backed (C5R_GAME_DIR; VP as DLC there, else its mod roots, ../units/units_mods.h): the Machine Gun's real
// member (ART_DEF_UNIT_MEMBER_MACHINEGUN, WW1_Machinegun.fxsxml, 1_omni_state_01.fsmxml, the install's clips) through
// the controller as the server opens it, on hand timelines with the B7H unit's history: run, bombard defend, idle,
// then 20 s idle (the fidget rolls), combat ready (1600) and 1.9 s later the strike (1180), over scene seeds 1-40.
// The fix: ControllerOptions::repair_dead_entry (machine.h MachineOptions; default on, off = the rule before 5102).
// Files are read at run time, nothing from them in git (D83). A missing input skips (exit 77), which build.py counts as
// a failure.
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

// The Machine Gun's art rows as 0327's database copy has them (VP 5.4.7): ART_DEF_UNIT_MACHINEGUN, formation
// ThreeBigGuns, one member ART_DEF_UNIT_MEMBER_MACHINEGUN x 3, scale 0.12, WW1_Machinegun.fxsxml.
void mgTables(c5m::TsvTables& db) {
    using units_test::tsv;
    c5m::Error e;
    db.add("Units", tsv({{"Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
                         {"UNIT_MACHINE_GUN", "ART_DEF_UNIT_MACHINEGUN", "0", "0"}}),
           &e);
    db.add("ArtDefine_UnitInfos", tsv({{"Type", "Formation", "DamageStates"}, {"ART_DEF_UNIT_MACHINEGUN", "ThreeBigGuns", "1"}}),
           &e);
    db.add("ArtDefine_UnitInfoMemberInfos",
           tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
                {"ART_DEF_UNIT_MACHINEGUN", "ART_DEF_UNIT_MEMBER_MACHINEGUN", "3"}}),
           &e);
    db.add("ArtDefine_UnitMemberInfos",
           tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
                {"ART_DEF_UNIT_MEMBER_MACHINEGUN", "0.12", "\\N", "", "WW1_Machinegun.fxsxml", "METAL"}}),
           &e);
    db.add("Eras", tsv({{"Type", "ArtPrefix"}, {"ERA_ANCIENT", "ANCIENT"}}), &e);
    db.add("Civilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("MinorCivilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("PlayerColors", tsv({{"Type", "SecondaryColor"}}), &e);
    db.add("Colors", tsv({{"Type", "Red", "Green", "Blue", "Alpha"}}), &e);
}

// B7H's create line of the Machine Gun (2, 17435) with its art row named; frames of 0.01 s (B7H's live rate).
const int kRequest = 2000;            // the frame of the 1600 (20 s of idle after the history)
const int kStrike = kRequest + 190;   // the core's 1180, 1.9 s later (seq 20024 -> 20207 in B7H)
const int kFrames = kStrike + 600;

std::string timelineText(uint64_t seed, bool history) {
    std::string t = "c5anim\t1\nscene\t-\t" + std::to_string(seed) + "\tfree\n";
    t += "player\t2\tPLAYERCOLOR_SPAIN\tCIVILIZATION_SPAIN\tERA_MODERN\n";
    t += "ev\t2\t17435\tcreate\tUNIT_MACHINE_GUN\tART_DEF_UNIT_MACHINEGUN\t94\t39\t-\t-\t-\t2\t156\t0\t100\t-\t8\t1\t0\t0\n";
    for (int k = 1; k <= kFrames; ++k) {
        t += "frame\t" + std::to_string(k) + "\t0.01\t-\t-\n";
        if (history && k == 10) t += "ev\t2\t17435\taction\trun\t-\t*\n";
        if (history && k == 40) t += "ev\t2\t17435\taction\tbombard_defend\t-\t*\n";   // 17 -> 15: P3 = 2
        if (history && k == 400) t += "ev\t2\t17435\taction\tidle\t-\t*\n";
        if (k == kRequest) t += "ev\t2\t17435\taction\tcombat_ready\t-\t0,1,2\n";
        if (k == kStrike) t += "ev\t2\t17435\taction\tbombard\t-\t0,1,2\n";
    }
    return t;
}

struct Outcome {
    int fidgeting = 0, fidgetStruck = 0, idle = 0, idleStruck = 0;
    std::vector<std::string> lines;
    size_t repairs = 0, repairsCounted = 0;    // 5102: Controller::deadEntryRepairs(), the sum of ApplyCounts
    std::vector<std::string> repairLines;     // takeDeadEntryLines()
};

// Plays one seed; per figure: its state on the frame the 1600 arrives (3 = the fidget) and whether it reached the
// attack (14) afterwards.
void playSeed(Install& in, c5r::units::ArtResolver& resolver, uint64_t seed, bool history, const ControllerOptions& base,
              Outcome& o) {
    Timeline tl;
    const TimelineStatus ts = parseTimeline(timelineText(seed, history), nullptr, tl);
    CHECK(ts.ok());
    if (!ts.ok()) {
        std::printf("timeline refused: %s\n", ts.str().c_str());
        return;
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
    int atRequest[3] = {-1, -1, -1};
    bool struck[3] = {false, false, false};
    for (size_t fi = 0; fi < tl.frames.size(); ++fi) {
        CHECK(c.apply(tl.frames[fi]).ok());
        o.repairsCounted += c.lastApply().dead_entry_repairs;
        for (const std::string& l : c.takeDeadEntryLines()) o.repairLines.push_back("seed " + std::to_string(seed) + ": " + l);
        const AnimStatus* us = c.status(2, 17435);
        CHECK(us && us->ok());
        if (us && !us->ok()) {
            std::printf("seed %llu frame %zu: %s\n", static_cast<unsigned long long>(seed), fi, us->text.c_str());
            return;
        }
        const int frame = static_cast<int>(fi) + 1;
        for (const FigureProgram& p : c.programs()) {
            if (p.player != 2 || p.id != 17435 || p.figure > 2) continue;
            if (frame == kRequest) atRequest[p.figure] = p.state;   // the state the 1600 meets (it applies next frame)
            if (frame >= kStrike && p.state == 14) struck[p.figure] = true;
        }
    }
    o.repairs += c.deadEntryRepairs();
    for (int f = 0; f < 3; ++f) {
        if (atRequest[f] == 3) {
            ++o.fidgeting;
            o.fidgetStruck += struck[f] ? 1 : 0;
            o.lines.push_back("seed " + std::to_string(seed) + " figure " + std::to_string(f) +
                              ": in its fidget at the 1600, struck " + (struck[f] ? "yes" : "NO"));
        } else if (atRequest[f] == 1) {
            ++o.idle;
            o.idleStruck += struck[f] ? 1 : 0;
        }
    }
}

}  // namespace

// The B7H case: after the bombard defend from a run, every figure that is in its fidget when combat ready is asked
// still plays the strike (main: none of them does; every idle figure does, on main too).
C5R_TEST(a_machine_gun_figure_in_its_fidget_after_a_bombard_defend_still_strikes) {
    Install in;
    c5m::TsvTables db;
    mgTables(db);
    c5r::units::ArtResolver resolver;
    CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    Outcome o;
    ControllerOptions opt;   // the defaults, as the server opens it
    for (uint64_t seed = 1; seed <= 40; ++seed) playSeed(in, resolver, seed, true, opt, o);
    for (const std::string& l : o.lines) std::printf("%s\n", l.c_str());
    std::printf("after a bombard defend: %d figures in their fidget at the 1600, %d struck; %d idle, %d struck\n",
                o.fidgeting, o.fidgetStruck, o.idle, o.idleStruck);
    CHECK(o.fidgeting >= 5);                  // the case is exercised (10 of 120 figures with this machine and seeds)
    CHECK_EQ(o.fidgetStruck, o.fidgeting);    // main: 0
    CHECK_EQ(o.idleStruck, o.idle);
}

// Without the bombard defend path 3 holds 0 from the creation: a fidget figure leaves 8 by ECComplete(1600), on main
// too (the rule does not act: nothing is dead).
C5R_TEST(without_the_bombard_defend_a_fidget_figure_strikes_on_main_too) {
    Install in;
    c5m::TsvTables db;
    mgTables(db);
    c5r::units::ArtResolver resolver;
    CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    Outcome o;
    ControllerOptions opt;
    for (uint64_t seed = 1; seed <= 40; ++seed) playSeed(in, resolver, seed, false, opt, o);
    std::printf("no bombard defend: %d figures in their fidget at the 1600, %d struck; %d idle, %d struck\n", o.fidgeting,
                o.fidgetStruck, o.idle, o.idleStruck);
    CHECK(o.fidgeting >= 5);
    CHECK_EQ(o.fidgetStruck, o.fidgeting);
    CHECK_EQ(o.idleStruck, o.idle);
    CHECK_EQ(o.repairs, static_cast<size_t>(0));   // nothing is dead: the rule never acts
    CHECK(o.repairLines.empty());
}

// The switch (ControllerOptions::repair_dead_entry): on, each figure in its fidget is repaired once at its entry into
// 8 (P3 2 -> 0), counted per frame and in all, and one line per controller names the machine, the state, the path and
// the unit; off, the rule before 5102: no figure in its fidget strikes, no count, no line.
C5R_TEST(the_switch_counts_and_names_each_repair_and_off_is_the_rule_before_5102) {
    Install in;
    c5m::TsvTables db;
    mgTables(db);
    c5r::units::ArtResolver resolver;
    CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    Outcome on, off;
    ControllerOptions optOn, optOff;
    optOff.repair_dead_entry = false;
    for (uint64_t seed = 1; seed <= 40; ++seed) {
        playSeed(in, resolver, seed, true, optOn, on);
        playSeed(in, resolver, seed, true, optOff, off);
    }
    for (const std::string& l : on.repairLines) std::printf("%s\n", l.c_str());
    std::printf("on: %d in their fidget, %d struck, %zu repairs (%zu counted per frame), %zu lines; off: %d in their "
                "fidget, %d struck, %zu repairs, %zu lines\n", on.fidgeting, on.fidgetStruck, on.repairs, on.repairsCounted,
                on.repairLines.size(), off.fidgeting, off.fidgetStruck, off.repairs, off.repairLines.size());
    CHECK(on.fidgeting >= 5);
    CHECK_EQ(off.fidgeting, on.fidgeting);   // the same rolls up to the 1600: the rule has not acted before it
    CHECK_EQ(on.fidgetStruck, on.fidgeting);
    CHECK_EQ(off.fidgetStruck, 0);
    CHECK_EQ(on.repairs, static_cast<size_t>(on.fidgeting));
    CHECK_EQ(on.repairsCounted, on.repairs);
    // one line per controller (each seed has its own) and only for the seeds with a fidget figure, each naming the case
    std::set<std::string> seeds;
    for (const std::string& l : on.repairLines) {
        CHECK(l.find("1_omni_state_01.fsmxml state 8 (ENTER_COMBAT_READY) entered from state 3 with P3 = 2") !=
              std::string::npos);
        CHECK(l.find("P3 := 0") != std::string::npos);
        CHECK(l.find("unit 2/17435 UNIT_MACHINE_GUN") != std::string::npos);
        seeds.insert(l.substr(0, l.find(':')));
    }
    CHECK_EQ(seeds.size(), on.repairLines.size());   // never two lines for the same case in one controller
    CHECK(!on.repairLines.empty());
    CHECK_EQ(off.repairs, static_cast<size_t>(0));
    CHECK_EQ(off.repairsCounted, static_cast<size_t>(0));
    CHECK(off.repairLines.empty());
}

C5R_TEST_MAIN
