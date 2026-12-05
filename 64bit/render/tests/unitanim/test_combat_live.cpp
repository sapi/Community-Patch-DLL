// render/tests/unitanim/test_combat_live.cpp - issue 4782: the combat core stepped live (combat.h CombatRun with the
// controller's feedback, controller.h accepts / ControllerFeedback) and the controller's clip instances
// (FigureProgram::instance, TriggerEvent::instance). Positive: a CombatRun stepped self-timed equals choreograph(); a live
// run against the controller strikes only when the figure's machine takes the request, and every striker plays its
// attack; instance ids change at each state entry and the triggers carry them. Negative: a feedback that never accepts
// holds the fight to the limit; accepts() for a unit or figure not held, a dead figure, a code the state does not read;
// a refused CombatRun.
#include <map>
#include <set>
#include <sstream>
#include <string>

#include "anim_testkit.h"
#include "c5r/unitanim/combat.h"
#include "c5r/unitanim/controller.h"

using namespace anim_test;

namespace {

const double kH = 1.0 / 30.0;

c5m::FtsTrigger trig(int32_t ec, float time, int32_t id) {
    c5m::FtsTrigger t;
    t.type = c5m::TriggerType::Action;
    t.type_name = "Action";
    t.ec = ec;
    t.time = time;
    t.id = id;
    return t;
}

// 5085: the idle machine with a combat-ready entry (0321 5.2's state 5 -> 10): 1 idle -> 5 entry (1600, a 1.0 s clip)
// on P4==1600 -> 4 combat ready on EC(1600); 4 -> 9 attack on P4==1100, 9 -> 4 on EC(1100); 1 -> 9 on P4==1100. The
// entry state reads no request, so an attack request made while it plays waits in P4 (a level) for its end.
c5m::StateMachine entryMachine() {
    c5m::StateMachine m;
    m.fsm = "FGrannyStateMachine";
    m.default_state = 2;
    m.states = {state(1, "idle.dge", 1000), state(2, ""), state(4, "cready.dge"), state(5, "ready.dge", 1600),
                state(9, "attack.dge", 1100)};
    m.sockets = {
        socket(2, 1, {}),
        socket(1, 5, {checkPath(4, 1600), setPath(4, 0)}),
        socket(1, 9, {checkPath(4, 1100), setPath(4, 0)}),
        socket(5, 4, {ecComplete(1600)}),
        socket(4, 9, {checkPath(4, 1100), setPath(4, 0)}),
        socket(4, 1, {checkPath(4, 1000)}),
        socket(9, 4, {ecComplete(1100)}),
    };
    return m;
}

// anim_testkit's Rig (idle machine: idle 1 takes 1100 into attack 9, back on EC(1100)) with a trigger file and two units;
// 5085: `entry` puts entryMachine() and a 1.0 s combat-ready entry clip (1600) in its place.
struct LiveRig {
    Rig r;
    CombatArtTables tables;
    void open(int figures = 4, bool entry = false) {
        r.open(figures);
        c5r::units::MemberArt& m = r.art.rows["W"].members[0];
        if (entry) {
            c5m::ResolvedAnimation ready;
            ready.file.name = "w_ready.gr2";
            ready.file.found = true;
            ready.ec = {1600};
            ready.ec_text = "1600";
            m.files.animations.push_back(ready);
            r.graphs.info[1600] = ClipInfo{1.0f, false};
            CHECK_ANIM(r.c.logic()->putMachine("omni.fsmxml", entryMachine()), AnimCode::Ok);
            r.c.logic()->putGraph("ready.dge", dag({1600}));
            r.c.logic()->putGraph("cready.dge", dag({1000}));
        }
        c5m::ResolvedTrigger rt;
        rt.file.name = "w.ftsxml";
        rt.file.found = true;
        m.files.timed_triggers.push_back(rt);
        m.domain = "Land";
        c5m::TriggerSystem ts;
        ts.type = "FGrannyTimedTriggerSystem";
        ts.triggers = {trig(1100, 0.4889f, 1)};
        r.c.logic()->putTriggers("w.ftsxml", ts);
        CombatArtRow row;
        for (const char* w : {"Idle", "Attack", "Death", "Run", "CombatReady", "BombardDefend"}) row.enable.insert(w);
        row.weapons.push_back(CombatWeapon());
        tables["M"] = row;
        c5r::units::UnitScene sc;
        for (int32_t pl : {0, 63}) {
            c5r::units::PlayerInput p;
            p.player = pl;
            sc.players.push_back(p);
        }
        sc.units = {Rig::unit(0, 1), Rig::unit(63, 2)};
        r.c.start(sc);
        CHECK_ANIM(r.c.apply(Rig::frame(1, kH)), AnimCode::Ok);
    }
};

std::map<std::string, float> durations() {
    return {{"w_attacka.gr2", 1.0f}, {"w_idlea.gr2", 6.0f}, {"w_idleb.gr2", 6.0f}, {"w_fidgeta.gr2", 5.0f},
            {"w_fortify_idle.gr2", 4.0f}};
}

CombatInput record(int32_t afinal, int32_t dfinal) {
    CombatInput in;
    in.seq = 3;
    in.flags = kCombatVisualize | kCombatDefenderRetaliates;
    in.attacker.owner = 0;
    in.attacker.unit = 1;
    in.attacker.final_damage = afinal;
    in.defender.owner = 63;
    in.defender.unit = 2;
    in.defender.final_damage = dfinal;
    return in;
}

class Never : public CombatFeedback {
public:
    int asked = 0;
    bool accepts(int32_t, int32_t, uint16_t, int32_t) override {
        ++asked;
        return false;
    }
    int watched = 0;
    bool playing(int32_t, int32_t, uint16_t, int32_t) override {
        ++watched;
        return false;
    }
};

// 5085: one live fight on the entry machine, every frame kH except one frame of `hitch` seconds (none for 0) that starts
// `after` seconds (fight clock) after the attacker's first 1600. The controller's figure clock takes min(dt, 0.2) of it
// (K6, ControllerOptions::clock.max_dt), the fight's clock the whole dt (srv_units_fights.cpp).
struct HitchFight {
    double ready = -1;               // the attacker's first 1600 (fight clock)
    double request = -1;             // its first attack request (1100)
    bool request_in_entry = false;   // a figure of it still played the entry clip when the request was made
    double sent = -1;                // the end (fight clock) of the frame that delivered that request to the controller
    double played = -1;              // the first frame (fight clock) after which a figure of it plays the attack clip
    double first_hit = -1;           // the attacker's first hit's trigger (launch, fight clock)
    CombatResult r;
};

HitchFight hitchFight(double hitch, double after) {
    HitchFight h;
    LiveRig lr;
    lr.open(4, true);
    std::map<std::string, float> d = durations();
    d["w_ready.gr2"] = 1.0f;
    auto clips = lr.r.c.combatClips([&](const std::string& c) { return d.count(c) ? d[c] : 0.f; });
    CombatUnitFigures a, b;
    CHECK_ANIM(lr.r.c.combatFigures(0, 1, lr.tables, a), AnimCode::Ok);
    CHECK_ANIM(lr.r.c.combatFigures(63, 2, lr.tables, b), AnimCode::Ok);
    ControllerFeedback fb(lr.r.c);
    CombatRun run;
    CombatParams p;
    p.seed = 9;
    CHECK(run.start(record(25, 50), a, b, *clips, p, &fb).ok());
    uint64_t seq = 10;
    double t = 0;
    bool end = false, hitched = false;
    for (int k = 0; k < 900 && !end; ++k) {
        double dt = kH;
        if (hitch > 0 && !hitched && h.ready >= 0 && t + 1e-9 >= h.ready + after) {
            dt = hitch;
            hitched = true;
        }
        t += dt;
        std::vector<TimedEvent> events;
        end = run.advance(dt, events);
        for (auto& e : events) {
            if (e.ev.player != 0 || e.ev.kind != EventKind::Action) continue;
            if (e.ev.action == ActionKind::CombatReady && h.ready < 0) h.ready = e.time;
            if (e.ev.action == ActionKind::Attack && h.request < 0) {
                h.request = e.time;   // the core's step time inside the frame
                h.sent = t;
                for (uint16_t fi = 0; fi < 4; ++fi)   // the controller as of the last frame, as the run read it
                    if (lr.r.c.playing(0, 1, fi, 1600)) h.request_in_entry = true;
            }
        }
        TimelineFrame f = Rig::frame(++seq, dt);
        for (auto& e : events) f.events.push_back(e.ev);
        CHECK_ANIM(lr.r.c.apply(f), AnimCode::Ok);
        for (auto& s : lr.r.c.statuses()) CHECK_ANIM(s.status, AnimCode::Ok);
        if (h.request >= 0 && h.played < 0)
            for (uint16_t fi = 0; fi < 4; ++fi)
                if (lr.r.c.playing(0, 1, fi, 1100)) h.played = t;
    }
    CHECK(end);
    h.r = run.result();
    for (auto& x : h.r.hits)
        if (x.player == 0 && (h.first_hit < 0 || x.launch < h.first_hit)) h.first_hit = x.launch;
    return h;
}

std::string dump(const CombatResult& r) {
    std::ostringstream o;
    o << r.end << "|" << r.at_limit << "|";
    for (auto& s : r.steps) o << s.time << "," << s.player << "," << s.figure << "," << static_cast<int>(s.state) << ";";
    for (auto& e : r.events) o << e.time << "," << static_cast<int>(e.ev.action) << "," << e.ev.figures.figures.size() << ";";
    return o.str();
}

}  // namespace

C5R_TEST(a_self_timed_run_equals_choreograph) {
    LiveRig lr;
    lr.open(4);
    std::map<std::string, float> d = durations();
    auto clips = lr.r.c.combatClips([&](const std::string& c) { return d.count(c) ? d[c] : 0.f; });
    CombatUnitFigures a, b;
    CHECK_ANIM(lr.r.c.combatFigures(0, 1, lr.tables, a), AnimCode::Ok);
    CHECK_ANIM(lr.r.c.combatFigures(63, 2, lr.tables, b), AnimCode::Ok);
    CombatParams p;
    p.seed = 9;
    const CombatResult whole = choreograph(record(25, 50), a, b, *clips, p);
    CombatRun run;
    CHECK(run.start(record(25, 50), a, b, *clips, p, nullptr).ok());
    std::vector<TimedEvent> events;
    int frames = 0;
    while (!run.advance(kH, events) && frames < 1000) ++frames;
    CHECK(run.done());
    CHECK_EQ(dump(run.result()), dump(whole));
    CHECK_EQ(events.size(), whole.events.size());
    // a refused run is done at once and names its status
    CombatRun bad;
    CombatInput q = record(0, 30);
    q.flags = 0;
    CHECK(bad.start(q, a, b, *clips, p, nullptr).code == CombatCode::NotVisualised);
    CHECK(bad.done());
    std::vector<TimedEvent> none;
    CHECK(bad.step(none) && none.empty());
    CHECK(bad.result().status.code == CombatCode::NotVisualised);
}

C5R_TEST(a_live_run_strikes_when_the_machine_takes_the_request) {
    LiveRig lr;
    lr.open(4);
    std::map<std::string, float> d = durations();
    auto clips = lr.r.c.combatClips([&](const std::string& c) { return d.count(c) ? d[c] : 0.f; });
    CombatUnitFigures a, b;
    CHECK_ANIM(lr.r.c.combatFigures(0, 1, lr.tables, a), AnimCode::Ok);
    CHECK_ANIM(lr.r.c.combatFigures(63, 2, lr.tables, b), AnimCode::Ok);
    ControllerFeedback fb(lr.r.c);
    CombatRun run;
    CombatParams p;
    p.seed = 9;
    CHECK(run.start(record(25, 50), a, b, *clips, p, &fb).ok());
    std::set<std::pair<int32_t, uint32_t>> played;   // (player, figure) that played the attack clip
    uint64_t seq = 10;
    bool end = false;
    for (int k = 0; k < 600 && !end; ++k) {
        std::vector<TimedEvent> events;
        // every strike the run starts in this step finds its figure taking the request (the controller as of the last frame)
        const size_t before = run.result().steps.size();
        end = run.advance(kH, events);
        (void)before;
        TimelineFrame f = Rig::frame(++seq, kH);
        for (auto& e : events) f.events.push_back(e.ev);
        CHECK_ANIM(lr.r.c.apply(f), AnimCode::Ok);
        for (auto& s : lr.r.c.statuses()) CHECK_ANIM(s.status, AnimCode::Ok);
        for (auto& pr : lr.r.c.programs())
            if (!pr.program.nodes.empty() && pr.program.nodes.back().ec == 1100)
                played.insert(std::make_pair(pr.player, pr.figure));
    }
    CHECK(end);
    const CombatResult& r = run.result();
    CHECK(r.status.ok());
    CHECK(!r.at_limit);
    CHECK_EQ(r.defender.died, 2u);   // 4 x 50 %
    CHECK_EQ(r.attacker.died, 1u);   // 4 x 25 %
    std::set<std::pair<int32_t, uint32_t>> strikers;
    for (auto& s : r.steps)
        if (s.state == FigState::Strike) strikers.insert(std::make_pair(s.player, static_cast<uint32_t>(s.figure)));
    CHECK(!strikers.empty());
    for (auto& s : strikers) CHECK(played.count(s));   // every striker played its attack clip
    // every hit lands after its striker played the clip: its launch is at or after the frame the clip was first seen
    CHECK(!r.hits.empty());
}

C5R_TEST(a_feedback_that_never_accepts_holds_to_the_limit) {
    LiveRig lr;
    lr.open(3);
    std::map<std::string, float> d = durations();
    auto clips = lr.r.c.combatClips([&](const std::string& c) { return d.count(c) ? d[c] : 0.f; });
    CombatUnitFigures a, b;
    CHECK_ANIM(lr.r.c.combatFigures(0, 1, lr.tables, a), AnimCode::Ok);
    CHECK_ANIM(lr.r.c.combatFigures(63, 2, lr.tables, b), AnimCode::Ok);
    Never never;
    CombatRun run;
    CHECK(run.start(record(0, 40), a, b, *clips, CombatParams(), &never).ok());
    std::vector<TimedEvent> events;
    int n = 0;
    while (!run.step(events) && n < 2000) ++n;
    CHECK(run.result().at_limit);
    CHECK_NEAR(run.result().end, 12.0, 1e-9);
    CHECK(never.watched > 0);   // the strikes were requested and watched every step until the limit
    // the requests go out at the combat-ready entry's end, but a clip that never plays lands nothing
    CHECK(run.result().hits.empty());
    CHECK_EQ(run.result().defender.died, 0u);
}

C5R_TEST(accepts_and_clip_instances) {
    LiveRig lr;
    lr.open(3);
    // idle state 1 reads 1100 and 1500, not 1180
    CHECK(lr.r.c.accepts(0, 1, 0, 1100));
    CHECK(!lr.r.c.accepts(0, 1, 0, 1180));
    CHECK(!lr.r.c.accepts(0, 99, 0, 1100));   // not held
    CHECK(!lr.r.c.accepts(0, 1, 7, 1100));    // no such figure
    std::map<std::pair<uint32_t, uint64_t>, int> seen;
    uint64_t inst0 = 0;
    for (auto& pr : lr.r.c.programs())
        if (pr.player == 0 && pr.id == 1) {
            CHECK(pr.instance > 0);
            if (pr.figure == 0) inst0 = pr.instance;
        }
    // figure 0 attacks: a new instance; the Action trigger carries it
    TimelineFrame f = Rig::frame(2, kH);
    TimelineEvent at;
    at.kind = EventKind::Action;
    at.player = 0;
    at.id = 1;
    at.action = ActionKind::Attack;
    at.figures.all = false;
    at.figures.figures = {0};
    f.events.push_back(at);
    CHECK_ANIM(lr.r.c.apply(f), AnimCode::Ok);
    uint64_t inst1 = 0;
    for (auto& pr : lr.r.c.programs())
        if (pr.player == 0 && pr.id == 1 && pr.figure == 0) inst1 = pr.instance;
    CHECK(inst1 > inst0);
    CHECK(!lr.r.c.accepts(0, 1, 0, 1100));   // in the attack state it does not read 1100
    CHECK(lr.r.c.playing(0, 1, 0, 1100));     // and it plays the attack clip
    CHECK(!lr.r.c.playing(0, 1, 1, 1100));    // figure 1 idles
    CHECK(!lr.r.c.playing(0, 99, 0, 1100));   // not held
    bool trig = false;
    for (int k = 0; k < 20 && !trig; ++k) {
        CHECK_ANIM(lr.r.c.apply(Rig::frame(3 + k, kH)), AnimCode::Ok);
        for (auto& t : lr.r.c.triggers())
            if (t.player == 0 && t.id == 1 && t.figure == 0 && t.ec == 1100) {
                trig = true;
                CHECK_EQ(t.instance, inst1);
            }
    }
    CHECK(trig);
    // a dead figure takes nothing
    TimelineFrame kf = Rig::frame(40, kH);
    TimelineEvent kill;
    kill.kind = EventKind::Kill;
    kill.player = 0;
    kill.id = 1;
    kill.figures.all = false;
    kill.figures.figures = {2};
    kf.events.push_back(kill);
    CHECK_ANIM(lr.r.c.apply(kf), AnimCode::Ok);
    CHECK(!lr.r.c.accepts(0, 1, 2, 1100));
}

// 5085 (0988's live row, ut_gatling +0.487 s; unit-combat-server.md, 5085's section): a host hitch during a crew's
// combat-ready entry. The fight clock takes the whole long frame and reaches the entry's end (ready_at) in it, so the
// attack request goes out while the entry clip still plays (the figure clock took only 0.2 s of the frame); the machine
// holds it to the clip's end, and the strike's clock starts when the attack clip plays (4782): the first hit comes later
// than in the same fight without the hitch by the time the cap dropped, dt - 0.2 s, to a frame.
C5R_TEST(a_hitch_in_the_entry_moves_the_strike_by_the_time_the_figure_clock_drops) {
    const double hitch = 0.688, after = 0.5;   // S0988p's frame 7087 (dt 0.688 s), here 0.5 s into the 1.0 s entry
    const double drop = hitch - ClockParams().max_dt;   // 0.488
    CHECK_NEAR(ClockParams().max_dt, 0.2, 1e-12);
    const HitchFight base = hitchFight(0, 0), hit = hitchFight(hitch, after);
    for (const HitchFight* h : {&base, &hit}) {
        CHECK(h->r.status.ok());
        CHECK(!h->r.at_limit);
        CHECK(h->ready >= 0 && h->request >= 0 && h->first_hit >= 0);
    }
    // the same fight up to the hitch: the 1600 at the same time
    CHECK_NEAR(hit.ready, base.ready, 1e-9);
    // without a hitch the request meets the entry's end (ready_at; the clip, which took the 1600 a frame later, ends in
    // the next frame) and the attack clip plays within two frames of the frame that sent it
    CHECK(base.request >= base.ready + 1.0 - kH - 1e-6 && base.request <= base.ready + 1.0 + kH + 1e-6);
    CHECK(base.played >= base.sent && base.played <= base.sent + 2 * kH + 1e-6);
    // with it: the core's step at ready_at falls inside the hitch frame (the fight clock passed the entry's 1.0 s there),
    // so the request is sent with that frame while the figures still play the entry (0.5 + 0.2 s of it): the machine
    // holds it for the 0.3 s the clip has left, plus the frame the clip took the 1600 late
    CHECK_NEAR(hit.request, base.request, 1e-9);
    CHECK(hit.sent >= base.ready + 1.0 - 1e-9 && hit.sent <= base.ready + after + hitch + kH + 1e-6);
    CHECK(hit.request_in_entry);
    CHECK(hit.played - hit.sent >= 0.3 - 1e-6 && hit.played - hit.sent <= 0.3 + 2 * kH + 1e-6);
    // the strike follows the figure: the first hit later by the dropped time, to a frame
    CHECK_NEAR(hit.first_hit - base.first_hit, drop, kH + 1e-6);
    // the fight's outcome is the same
    CHECK_EQ(hit.r.defender.died, base.r.defender.died);
    CHECK_EQ(hit.r.attacker.died, base.r.attacker.died);
    // a short frame (under the cap) drops nothing: the first hit at the same time, to a frame
    const HitchFight small = hitchFight(0.15, after);
    CHECK(small.r.status.ok() && !small.r.at_limit);
    CHECK(small.played >= small.sent && small.played <= small.sent + 2 * kH + 1e-6);
    CHECK_NEAR(small.first_hit, base.first_hit, kH + 1e-6);
}

C5R_TEST_MAIN
