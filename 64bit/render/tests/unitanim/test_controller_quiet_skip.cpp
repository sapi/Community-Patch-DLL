// render/tests/unitanim/test_controller_quiet_skip.cpp - ticket 5239 (U1, 0909's cut 3; research/08-performance/
// units-stage-cost.md 10): ControllerOptions::skip_quiet. With a drawn set, the controller works only on the units
// whose outputs can change on the frame (drawn, reached by an event, settle pending, not checked since they changed);
// a held unit that is not drawn, checked and unchanged is skipped. Own code, 2026-12-05; no game file (D83).
//   quiet_units_not_walked        the failing-first test: a held unit not drawn and unchanged is not read at all
//                                 (no programMayFail, no program built) on the frames after its check
//   skip_quiet_outputs_byte_equal two controllers, skip_quiet on and off, take the same long timeline (random drawn
//                                 sets that slide like a camera pan and flicker, every event kind the basic bridge
//                                 maps, removes and re-creates, failures made while hidden, figures that wait in a
//                                 graphless state on a roll): programs, triggers, statuses, the counts and the
//                                 dead-entry lines are byte-equal on every frame
//   visited_follows_the_changes   lastApply().visited: every unit on its creation frame, then the drawn ones plus
//                                 those an event reached; a remove and a re-create keep the statuses in key order
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "anim_testkit.h"

using namespace c5r::unitanim;
using namespace anim_test;
using c5m::DagNodeType;

namespace {

// ------------------------------------------------------------------------------------------- real graphs (bindGraph)
// (as test_controller_drawn.cpp builds them)
c5m::DagEdge edge(const char* name, int32_t from) {
    c5m::DagEdge e;
    e.name = name;
    e.input_node = from;
    return e;
}
c5m::DagNode node(DagNodeType t, const char* type_name, std::vector<c5m::DagEdge> in = {}) {
    c5m::DagNode n;
    n.type = t;
    n.type_name = std::string("TypeMarker_NodeData") + type_name;
    n.name = type_name;
    n.has_node_data = true;
    n.inputs = std::move(in);
    return n;
}
c5m::DagNode source(int32_t index, int32_t loops, bool cont) {
    c5m::DagNode n = node(DagNodeType::PoseAnimSource, "PoseAnimSource", {edge("Speed", -1), edge("Offset", -1)});
    n.source_index = index;
    n.loop_count = loops;
    n.clamped_loop = true;
    n.continue_offset = cont;
    n.has_continue_offset = true;
    n.data_edge_count = 1;
    n.speed = 1;
    return n;
}
c5m::DagNode callback(int hint, float value) {
    c5m::DagNode n = node(DagNodeType::ScalarCallback, "ScalarCallback", {edge("Input (0)", -1), edge("Input (1)", -1)});
    n.callback_hint = hint;
    n.callback_value = value;
    n.has_callback_value = true;
    return n;
}
c5m::DagFile file(c5m::DagGraph g) {
    g.root = 0;
    c5m::DagFile f;
    f.dags.push_back(g);
    return f;
}
// Subgraph -> Selection(path `path`, default `def`) over two looping sources (ContinueOffset 1). A default out of range
// (7) makes the graph's program able to fail (programMayFail true).
c5m::DagFile selGraph(int32_t ecA, int32_t ecB, int path, int32_t def) {
    c5m::DagGraph g;
    g.source_ecs = {ecA, ecB};
    g.nodes.push_back(node(DagNodeType::Subgraph, "Subgraph", {edge("Pose out", 1)}));                    // 0
    g.nodes.push_back(node(DagNodeType::Selection, "Selection",
                           {edge("Selector", 2), edge("Pose in (0)", 3), edge("Pose in (1)", 4)}));       // 1
    g.nodes.back().default_edge = def;
    g.nodes.push_back(callback(7, static_cast<float>(path)));                                             // 2
    g.nodes.push_back(source(0, 0, true));                                                                // 3
    g.nodes.push_back(source(1, 0, true));                                                                // 4
    return file(g);
}
c5m::DagFile oneGraph(int32_t ec, int32_t loops) {
    c5m::DagGraph g;
    g.source_ecs = {ec};
    g.nodes.push_back(node(DagNodeType::Subgraph, "Subgraph", {edge("Pose out", 1)}));
    g.nodes.push_back(source(0, loops, false));
    return file(g);
}
c5m::DagFile fidgetGraph() {
    c5m::DagGraph g;
    g.source_ecs = {1000, 2000, 1040};
    g.nodes.push_back(node(DagNodeType::Subgraph, "Subgraph", {edge("Pose out", 1)}));                    // 0
    g.nodes.push_back(node(DagNodeType::Blend, "Blend",
                           {edge("Param", 3), edge("From", 2), edge("To", 4), edge("Mask", -1)}));         // 1
    g.nodes.push_back(node(DagNodeType::Selection, "Selection",
                           {edge("Selector", 5), edge("Pose in (0)", 6), edge("Pose in (1)", 7)}));        // 2
    g.nodes.back().default_edge = 0;
    g.nodes.push_back(callback(5, 0.3f));                                                                 // 3
    g.nodes.push_back(source(2, 1, false));                                                               // 4 fidget
    g.nodes.push_back(callback(7, 0));                                                                    // 5
    g.nodes.push_back(source(0, 0, true));                                                                // 6
    g.nodes.push_back(source(1, 0, true));                                                                // 7
    return file(g);
}

// A bound graph that counts what the controller asks of it (shared counters of one factory).
struct Calls {
    size_t may_fail = 0, programs = 0, advances = 0;
};
class CountingGraph : public GraphInstance {
public:
    CountingGraph(std::unique_ptr<GraphInstance> g, Calls& n) : g_(std::move(g)), n_(n) {}
    void restart() override { g_->restart(); }
    void advance(float dt, const PathOptions& o) override {
        ++n_.advances;
        g_->advance(dt, o);
    }
    AnimStatus program(const PathOptions& o, PoseProgram& out) const override {
        ++n_.programs;
        return g_->program(o, out);
    }
    bool complete(const PathOptions& o) const override { return g_->complete(o); }
    void active(const PathOptions& o, std::vector<ActiveSource>& out) const override { g_->active(o, out); }
    float stateTime() const override { return g_->stateTime(); }
    void restartFrom(const std::vector<ActiveSource>& p) override { g_->restartFrom(p); }
    bool programMayFail() const override {
        ++n_.may_fail;
        return g_->programMayFail();
    }
    void activeTimes(const PathOptions& o, std::vector<ActiveSource>& out) const override { g_->activeTimes(o, out); }
    bool ecComplete(int32_t ec, const PathOptions& o) const override { return g_->ecComplete(ec, o); }

private:
    std::unique_ptr<GraphInstance> g_;
    Calls& n_;
};
class Factory : public GraphFactory {
public:
    Calls calls;
    AnimStatus bind(const c5m::DagFile& f, const EcMap& ecs, const std::string& name,
                    std::unique_ptr<GraphInstance>& out) override {
        EcMap m = ecs;   // every clip 6 s, the fidget 2 s, the attack 1 s (test_controller_drawn.cpp's RealFactory)
        m.durations.clear();
        for (int32_t ec : m.ecs) m.durations.push_back(ec == 1040 ? 2.0f : ec == 1100 ? 1.0f : 6.0f);
        std::unique_ptr<GraphInstance> g;
        AnimStatus st = bindGraph(f, m, name, g);
        if (g) out.reset(new CountingGraph(std::move(g), calls));
        return st;
    }
};

c5m::TriggerSystem triggerFile() {
    c5m::TriggerSystem t;
    t.type = "FGrannyTimedTriggerSystem";
    c5m::FtsTrigger a;
    a.type = c5m::TriggerType::Sound;
    a.type_name = "Sound";
    a.id = 1;
    a.ec = 1000;
    a.time = 0.5f;
    a.attrs["event"] = "STEP";
    c5m::FtsTrigger b;
    b.type = c5m::TriggerType::Effect;
    b.type_name = "Effect";
    b.id = 2;
    b.ec = 1040;
    b.time = 1.0f;
    b.attrs["event"] = "FIDGET";
    t.triggers = {a, b};
    return t;
}

// The roll machine: the idle (1) goes to the graphless state (2) on a roll while stepped, and 2 leaves for the idle
// only on a roll of 0.3. A figure in 2 keeps the idle's graph (a graphless state holds the previous one) and its unit's
// settle pending, which draws the roll on every frame, drawn or not: so a unit hidden with its settle pending must still
// be worked on until the roll fires.
c5m::StateMachine rollMachine() {
    c5m::StateMachine m;
    m.fsm = "FGrannyStateMachine";
    m.default_state = 1;
    m.states = {state(1, "maybe.dge", 1000), state(2, "")};
    m.sockets = {socket(2, 1, {roll(0.3f)}), socket(1, 2, {roll(0.05f)})};
    return m;
}

// Types: W (3 figures, the omni-shaped idle machine, triggers), F (2 figures, whose fortify graph fails at 1500),
// Q (4 figures, the idle machine with an idle graph whose program may fail but does not on these options), R (2
// figures, the roll machine over a may-fail graph).
struct Rig5239 {
    MemFiles files;
    FakeArt art;
    Factory graphs;
    Controller c;
    ControllerOptions opt;
    void open(bool skip, float roll = 0.05f) {
        c5r::units::UnitArt w;
        w.art_row = "ART_W";
        w.members.push_back(memberArt("M", 3, "omni.fsmxml", warriorClips(), {"m.ftsxml"}));
        art.rows["W"] = w;
        c5r::units::UnitArt f;
        f.art_row = "ART_F";
        f.members.push_back(memberArt("N", 2, "f.fsmxml", warriorClips()));
        art.rows["F"] = f;
        c5r::units::UnitArt q;
        q.art_row = "ART_Q";
        q.members.push_back(memberArt("Q", 4, "q.fsmxml", warriorClips(), {"m.ftsxml"}));
        art.rows["Q"] = q;
        c5r::units::UnitArt r;
        r.art_row = "ART_R";
        r.members.push_back(memberArt("R", 2, "r.fsmxml", warriorClips()));
        art.rows["R"] = r;
        opt.seed = 5239;
        opt.skip_quiet = skip;
        c.open(files, art, graphs, opt);
        CHECK_ANIM(c.logic()->putMachine("omni.fsmxml", idleMachine(roll)), AnimCode::Ok);
        c5m::StateMachine fm = idleMachine(roll);
        for (auto& s : fm.states)
            if (s.id == 7) s.asset = "badfort.dge";
        CHECK_ANIM(c.logic()->putMachine("f.fsmxml", fm), AnimCode::Ok);
        c5m::StateMachine qm = idleMachine(roll);
        for (auto& s : qm.states)
            if (s.id == 1) s.asset = "maybe.dge";
        CHECK_ANIM(c.logic()->putMachine("q.fsmxml", qm), AnimCode::Ok);
        CHECK_ANIM(c.logic()->putMachine("r.fsmxml", rollMachine()), AnimCode::Ok);
        c.logic()->putGraph("idle.dge", selGraph(1000, 2000, 0, 0));
        c.logic()->putGraph("idlecont.dge", selGraph(1000, 2000, 0, 0));
        c.logic()->putGraph("maybe.dge", selGraph(1000, 2000, 0, 7));   // may fail; path 0 is 0 or 1 here
        c.logic()->putGraph("fidget.dge", fidgetGraph());
        c.logic()->putGraph("fortify.dge", oneGraph(1520, 0));
        c.logic()->putGraph("attack.dge", oneGraph(1100, 1));
        c.logic()->putGraph("badfort.dge", selGraph(1520, 1000, 4, 7));
        c.logic()->putTriggers("m.ftsxml", triggerFile());
    }
};

std::string bits(float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, 4);
    char b[16];
    std::snprintf(b, sizeof(b), "%08x", u);
    return b;
}
std::string text(const FigureProgram& p) {
    std::string s = std::to_string(p.player) + "," + std::to_string(p.id) + "," + std::to_string(p.figure) + "," +
                    std::to_string(p.member) + "," + std::to_string(p.state) + "," + std::to_string(p.instance) + ":";
    for (auto& n : p.program.nodes)
        s += std::to_string(static_cast<int>(n.kind)) + "/" + n.clip + "/" + std::to_string(n.ec) + "/" + bits(n.t) + "/" +
             std::to_string(n.a) + "/" + std::to_string(n.b) + "/" + bits(n.w) + "/" + std::to_string(n.mask) + ";";
    for (auto& m : p.program.masks) s += "m" + m.binding + bits(m.default_weight) + bits(m.target_weight) + ";";
    return s;
}
std::string text(const TriggerEvent& t) {
    return std::to_string(t.player) + "," + std::to_string(t.id) + "," + std::to_string(t.figure) + "," +
           std::to_string(t.trigger) + "," + std::to_string(t.ec) + "," + bits(t.time) + "," + bits(t.offset) + "," +
           t.event + "," + std::to_string(t.instance) + "," + std::to_string(t.unit_figures);
}
std::string text(const UnitAnimStatus& s) {
    return std::to_string(s.player) + "," + std::to_string(s.id) + ":" + name(s.status.code) + ":" + s.status.text;
}
std::string text(const Controller::ApplyCounts& a) {
    return "drawn " + std::to_string(a.drawn) + " quiet " + std::to_string(a.quiet) + " unread " +
           std::to_string(a.unread_requests) + " revived " + std::to_string(a.revived) + " dead_entry " +
           std::to_string(a.dead_entry_repairs) + " held " + std::to_string(a.held_requests) + "/" +
           std::to_string(a.held_written);
}

TimelineEvent ev(EventKind k, int player, int id, int a = 0) {
    TimelineEvent e;
    e.kind = k;
    e.player = player;
    e.id = id;
    e.a = a;
    return e;
}
TimelineEvent create(int player, int id, const std::string& type) {
    TimelineEvent e = ev(EventKind::Create, player, id);
    e.unit = Rig::unit(player, id, type);
    return e;
}

typedef Controller::UnitKey Key;

struct Lcg {
    uint64_t s;
    explicit Lcg(uint64_t seed) : s(seed) {}
    uint32_t next() {
        s = s * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<uint32_t>(s >> 33);
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
    bool chance(uint32_t percent) { return below(100) < percent; }
};

const char* kTypes[] = {"W", "F", "Q", "R"};

}  // namespace

// The failing-first test (5239). 200 held units, 5 drawn, no event after the first frame: on frames 2-21 the controller
// asks the graphs of the 195 units it does not draw nothing at all (before 5239: programMayFail of every figure of every
// such unit, and a program for each figure whose graph may fail, on every frame).
C5R_TEST(quiet_units_not_walked) {
    Rig5239 r;
    r.open(true, 0.0f);
    TimelineFrame f;
    f.seq = 1;
    f.dt = 0;
    for (int id = 1; id <= 200; ++id) f.events.push_back(create(0, id, id % 2 ? "Q" : "W"));
    std::set<Key> d;
    for (int id = 1; id <= 5; ++id) d.insert(Key(0, id));
    CHECK_ANIM(r.c.apply(f, &d), AnimCode::Ok);
    CHECK_EQ(r.c.units(), 200u);
    const Calls first = r.graphs.calls;
    std::printf("  frame 1: programMayFail %zu, programs %zu (195 hidden units checked once)\n", first.may_fail,
                first.programs);
    CHECK(first.may_fail >= 195u * 3u);
    for (uint64_t seq = 2; seq <= 21; ++seq) {
        TimelineFrame g;
        g.seq = seq;
        g.dt = 1.0 / 30.0;
        CHECK_ANIM(r.c.apply(g, &d), AnimCode::Ok);
        CHECK_EQ(r.c.programs().size(), 3u * 4u + 2u * 3u);   // the drawn units' figures: ids 1, 3, 5 Q (4); 2, 4 W (3)
        CHECK_EQ(r.c.statuses().size(), 200u);
    }
    const size_t mayFail = r.graphs.calls.may_fail - first.may_fail;
    const size_t programs = r.graphs.calls.programs - first.programs;
    std::printf("  frames 2-21: programMayFail %zu, programs %zu (the drawn units' 18 a frame: %u)\n", mayFail, programs,
                18u * 20u);
    CHECK_EQ(mayFail, 0u);
    CHECK_EQ(programs, 18u * 20u);
    for (auto& s : r.c.statuses()) CHECK(s.status.ok());
}

// skip_quiet on against off on the same long timeline: every output byte-equal on every frame.
C5R_TEST(skip_quiet_outputs_byte_equal) {
    for (uint64_t seed : {1ull, 2ull, 3ull}) {
        Rig5239 on, off;
        on.open(true);
        off.open(false);
        Lcg rng(seed * 7919u);
        const int kIds = 48;
        std::set<Key> held;
        size_t programs = 0, triggers = 0, skippedUnitFrames = 0, hiddenFails = 0, workedOn = 0, frames = 0;
        int window = 0;
        for (uint64_t seq = 1; seq <= 900; ++seq) {
            TimelineFrame f;
            f.seq = seq;
            static const double kDt[] = {1.0 / 30.0, 0.05, 0.3, 0.0, 1.0 / 60.0, 0.21, 0.017, 1.0 / 115.0};
            f.dt = seq == 1 ? 0.0 : kDt[rng.below(8)];
            if (seq == 1)
                for (int id = 1; id <= kIds; ++id) {
                    f.events.push_back(create(id % 3, id, kTypes[id % 4]));
                    held.insert(Key(id % 3, id));
                }
            // events: a few a frame on random units (held or not: the controller ignores unknown ones)
            const uint32_t n = rng.chance(40) ? 1 + rng.below(4) : 0;
            for (uint32_t k = 0; k < n; ++k) {
                const int id = 1 + static_cast<int>(rng.below(kIds));
                const int player = id % 3;
                switch (rng.below(14)) {
                case 0: f.events.push_back(ev(EventKind::Fortify, player, id, 1)); break;
                case 1: f.events.push_back(ev(EventKind::Fortify, player, id, 0)); break;
                case 2: f.events.push_back(ev(EventKind::Damage, player, id, static_cast<int>(rng.below(90)))); break;
                case 3: {
                    TimelineEvent a = ev(EventKind::Action, player, id);
                    a.action = ActionKind::Attack;
                    f.events.push_back(a);
                    break;
                }
                case 4:
                    f.events.push_back(ev(EventKind::Remove, player, id));
                    held.erase(Key(player, id));
                    break;
                case 5: {   // created when not held, replaced when it failed (a failed unit stays failed until then)
                    const AnimStatus* s = off.c.status(player, id);
                    if (!s || !s->ok()) {
                        f.events.push_back(create(player, id, kTypes[rng.below(4)]));
                        held.insert(Key(player, id));
                    }
                    break;
                }
                case 6: f.events.push_back(ev(EventKind::Move, player, id, static_cast<int>(rng.below(6)))); break;
                case 7: f.events.push_back(ev(EventKind::Arrive, player, id, static_cast<int>(rng.below(6)))); break;
                case 8: {
                    TimelineEvent p = ev(EventKind::Place, player, id, static_cast<int>(rng.below(20)));
                    p.b = static_cast<int>(rng.below(20));
                    p.c = static_cast<int>(rng.below(6));
                    f.events.push_back(p);
                    break;
                }
                case 9: f.events.push_back(ev(EventKind::Embark, player, id, static_cast<int>(rng.below(2)))); break;
                case 10: {
                    TimelineEvent s = ev(EventKind::Steer, player, id, static_cast<int>(rng.below(3)));
                    s.weight = 0.25f * static_cast<float>(rng.below(5));
                    f.events.push_back(s);
                    break;
                }
                case 11: f.events.push_back(ev(EventKind::Garrison, player, id, static_cast<int>(rng.below(2)))); break;
                case 12: {
                    TimelineEvent w = ev(EventKind::Action, player, id);   // no code in the basic bridge: BadEvent
                    w.action = ActionKind::Work;
                    w.argument = "BUILD_ROAD";
                    if (rng.chance(30)) f.events.push_back(w);
                    break;
                }
                default: {
                    TimelineEvent k2 = ev(EventKind::Kill, player, id);
                    k2.figures.all = false;
                    k2.figures.figures = {0};
                    f.events.push_back(k2);
                    break;
                }
                }
            }
            // the drawn set: a window of 8 ids sliding like a camera pan (a step every 5 frames, back and forth), plus
            // a random flicker of 0-3 ids, plus now and then every unit (no set) or none
            if (seq % 5 == 0) window = (window + 1) % (2 * kIds);
            const int at = window < kIds ? window : 2 * kIds - window;
            std::set<Key> d;
            for (int id = at; id < at + 8; ++id)
                if (id >= 1 && id <= kIds) d.insert(Key(id % 3, id));
            for (uint32_t k = rng.below(4); k > 0; --k) {
                const int id = 1 + static_cast<int>(rng.below(kIds));
                d.insert(Key(id % 3, id));
            }
            d.insert(Key(5, 999));   // drawn by the caller, never held
            const bool all = seq % 97 == 0;
            if (seq % 131 == 0) d.clear();
            CHECK_ANIM(on.c.apply(f, all ? nullptr : &d), AnimCode::Ok);
            CHECK_ANIM(off.c.apply(f, all ? nullptr : &d), AnimCode::Ok);
            ++frames;
            CHECK_EQ(on.c.programs().size(), off.c.programs().size());
            for (size_t i = 0; i < on.c.programs().size() && i < off.c.programs().size(); ++i)
                CHECK_EQ(text(on.c.programs()[i]), text(off.c.programs()[i]));
            CHECK_EQ(on.c.triggers().size(), off.c.triggers().size());
            for (size_t i = 0; i < on.c.triggers().size() && i < off.c.triggers().size(); ++i)
                CHECK_EQ(text(on.c.triggers()[i]), text(off.c.triggers()[i]));
            CHECK_EQ(on.c.statuses().size(), off.c.statuses().size());
            for (size_t i = 0; i < on.c.statuses().size() && i < off.c.statuses().size(); ++i)
                CHECK_EQ(text(on.c.statuses()[i]), text(off.c.statuses()[i]));
            CHECK_EQ(text(on.c.lastApply()), text(off.c.lastApply()));
            CHECK(on.c.takeDeadEntryLines() == off.c.takeDeadEntryLines());
            CHECK_EQ(off.c.lastApply().visited, off.c.units());
            CHECK(on.c.lastApply().visited <= on.c.units());
            skippedUnitFrames += on.c.units() - on.c.lastApply().visited;
            programs += on.c.programs().size();
            triggers += on.c.triggers().size();
            for (auto& s : off.c.statuses())
                if (!s.status.ok() && !all && !d.count(Key(s.player, s.id))) ++hiddenFails;
            workedOn += on.c.lastApply().visited;
        }
        std::printf("  seed %llu: %zu frames, %zu programs and %zu triggers compared, %zu unit-frames skipped, %zu "
                    "hidden failed unit-frames, %zu unit-frames worked on\n",
                    static_cast<unsigned long long>(seed), frames, programs, triggers, skippedUnitFrames, hiddenFails,
                    workedOn);
        CHECK(programs > 5000 && triggers > 20 && skippedUnitFrames > 10000 && hiddenFails > 50);
    }
}

// lastApply().visited, and the statuses kept in key order across a remove and a re-create while others are skipped.
C5R_TEST(visited_follows_the_changes) {
    Rig5239 r;
    r.open(true, 0.0f);
    TimelineFrame f;
    f.seq = 1;
    for (int id = 1; id <= 30; ++id) f.events.push_back(create(id % 2, id, "W"));
    std::set<Key> d = {Key(1, 1), Key(0, 2), Key(1, 3)};
    CHECK_ANIM(r.c.apply(f, &d), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 30u);   // every unit on its creation frame
    CHECK_EQ(r.c.lastApply().drawn, 3u);
    CHECK_EQ(r.c.lastApply().quiet, 27u);
    TimelineFrame g;
    g.seq = 2;
    g.dt = 1.0 / 30.0;
    CHECK_ANIM(r.c.apply(g, &d), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 3u);
    CHECK_EQ(r.c.lastApply().quiet, 27u);
    g.seq = 3;
    g.events = {ev(EventKind::Fortify, 0, 10, 1), ev(EventKind::Remove, 1, 11), ev(EventKind::Damage, 7, 70, 10)};
    CHECK_ANIM(r.c.apply(g, &d), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 4u);    // the drawn 3 and the fortified 10 (11 removed, 7/70 not held)
    CHECK_EQ(r.c.statuses().size(), 29u);
    g.seq = 4;
    g.events = {create(1, 11, "F")};
    CHECK_ANIM(r.c.apply(g, &d), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 4u);    // the drawn 3 and the re-created 11
    CHECK_EQ(r.c.statuses().size(), 30u);
    g.seq = 5;
    g.events.clear();
    CHECK_ANIM(r.c.apply(g, &d), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 3u);
    Key last(-1, -1);
    for (auto& s : r.c.statuses()) {   // key order, every held unit once
        CHECK(last < Key(s.player, s.id));
        last = Key(s.player, s.id);
        CHECK(s.status.ok());
    }
    // every unit drawn (no set): every unit worked on; then none drawn: only the unchecked ones (none)
    g.seq = 6;
    CHECK_ANIM(r.c.apply(g), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 30u);
    CHECK_EQ(r.c.lastApply().drawn, 30u);
    std::set<Key> none;
    g.seq = 7;
    CHECK_ANIM(r.c.apply(g, &none), AnimCode::Ok);
    CHECK_EQ(r.c.lastApply().visited, 0u);
    CHECK_EQ(r.c.lastApply().quiet, 30u);
    CHECK_EQ(r.c.statuses().size(), 30u);
    // a refused frame changes nothing and reports nothing worked on (negative path)
    g.seq = 8;
    g.dt = -1;
    CHECK_ANIM(r.c.apply(g, &d), AnimCode::BadEvent);
    CHECK_EQ(r.c.lastApply().visited, 0u);
    CHECK_EQ(r.c.statuses().size(), 30u);
}

C5R_TEST_MAIN
