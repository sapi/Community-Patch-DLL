// render/tests/unitanim/test_machine.cpp - issue 4403: the state machine interpreter (machine.h; unit-controller.md
// 6.2): binding and its refusals, the update rule, and DoD D's distributions over 10^5 updates.
#include <cmath>
#include <cstdio>
#include <set>

#include "anim_testkit.h"
#include "c5r/unitanim/random.h"

using namespace c5r::unitanim;
using namespace anim_test;

namespace {

const double kZ = 3.2905;
bool inInterval(long k, long n, double p) {
    const double m = n * p, sd = std::sqrt(n * p * (1 - p));
    return std::fabs(k - m) <= kZ * sd;
}

class Host : public MachineHost {
public:
    std::set<int32_t> complete;
    bool fire = false;          // roll answer when no rng
    Rng* rng = nullptr;
    int rolls = 0, options = 0;
    int32_t optionValue = -1;   // >= 0: the forced answer
    AnimStatus optionStatus;
    bool ecComplete(int32_t ec, float) override { return complete.count(ec) != 0; }
    AnimStatus roll(size_t, float chance, bool& fires) override {
        ++rolls;
        fires = rng ? rng->roll(chance) : fire;
        return AnimStatus::Ok();
    }
    AnimStatus option(size_t, const c5m::FsmCondition& c, int32_t& value) override {
        ++options;
        if (!optionStatus.ok()) return optionStatus;
        value = optionValue >= 0 ? optionValue : drawOption(c, rng ? rng->uniform() : 0.0);
        return AnimStatus::Ok();
    }
};

c5m::StateMachine two(std::vector<c5m::FsmCondition> conds) {
    c5m::StateMachine m;
    m.default_state = 1;
    m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge")};
    m.sockets = {socket(1, 2, conds), socket(2, 1, {})};
    return m;
}

int idOf(const BoundMachine& b, const MachineState& s) { return b.fsm.states[s.state].id; }

}  // namespace

C5R_TEST(bind_ok_groups_and_sockets) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(idleMachine(), "omni.fsmxml", b), AnimCode::Ok);
    CHECK_EQ(b.fsm.states[b.default_state].id, 2);
    CHECK_EQ(b.out[b.index[1]].size(), static_cast<size_t>(3));
    BoundMachine g;
    CHECK_ANIM(bindMachine(two({checkPath(4, 1), orOp(), checkPath(4, 2), stateTime(0.1f), orOp()}), "x", g),
               AnimCode::Ok);
    CHECK_EQ(g.groups[0].size(), static_cast<size_t>(3));   // [0,1) [2,4) [5,5)
    CHECK_EQ(g.groups[0][1].first, static_cast<size_t>(2));
    CHECK_EQ(g.groups[0][2].first, g.groups[0][2].second);
}

C5R_TEST(refuse_bad_socket) {
    BoundMachine b;
    c5m::StateMachine m = two({});
    m.sockets.push_back(socket(2, 8, {}));
    CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::BadSocket);
    CHECK(b.fsm.states.empty());
    m = two({});
    m.default_state = 5;
    CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::BadSocket);
    m = two({});
    m.states.push_back(state(1, "dup.dge"));
    CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::BadSocket);
    m = two({});
    m.sockets.push_back(socket(9, 1, {}));
    CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::BadSocket);
}

C5R_TEST(refuse_unknown_condition) {
    BoundMachine b;
    c5m::FsmCondition u;
    u.type = c5m::CondType::Unknown;
    u.type_name = "FFSMConditionSomethingNew";
    CHECK_ANIM(bindMachine(two({u}), "x.fsmxml", b), AnimCode::UnknownCondition);
    const c5m::CondType unimplemented[] = {c5m::CondType::AnyComplete, c5m::CondType::EventCopyVariable,
                                           c5m::CondType::EventSetVariable, c5m::CondType::Variable,
                                           c5m::CondType::True, c5m::CondType::False};
    for (auto t : unimplemented) CHECK_ANIM(bindMachine(two({cond(t)}), "x.fsmxml", b), AnimCode::UnknownCondition);
    c5m::FsmCondition c = checkPath(4, 1000);
    c.method = 2;
    CHECK_ANIM(bindMachine(two({c}), "x.fsmxml", b), AnimCode::UnknownCondition);
    c5m::FsmCondition t = stateTime(0.2f);
    t.method = 3;
    CHECK_ANIM(bindMachine(two({t}), "x.fsmxml", b), AnimCode::UnknownCondition);
    t.method = 1;   // read as method 5 (4408: the worker and engineer entries)
    CHECK_ANIM(bindMachine(two({t}), "x.fsmxml", b), AnimCode::Ok);
}

C5R_TEST(refuse_bad_logic_values) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(two({checkPath(9, 1)}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({setPath(-1, 1)}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({randomPath(12, 1)}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({randomPath(0, 1, {{0, 0.0f}, {1, 0.0f}})}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({randomPath(0, 1, {{0, -0.5f}, {1, 1.0f}})}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({randomPath(0, -2)}), "x.fsmxml", b), AnimCode::BadLogicFile);
    CHECK_ANIM(bindMachine(two({roll(1.5f)}), "x.fsmxml", b), AnimCode::BadLogicFile);
}

C5R_TEST(update_and_of_tests_or_of_groups) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(two({checkPath(4, 1100), checkPath(2, 1), orOp(), checkPath(4, 1500)}), "x", b),
               AnimCode::Ok);
    Host h;
    MachineState s;
    s.state = b.default_state;
    int taken = -2;
    s.opts.v[4] = 1100;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);                 // first group: P2 is 0
    s.opts.v[2] = 1;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 0);
    CHECK_EQ(idOf(b, s), 2);
    s.state = b.default_state;
    s.opts.v[4] = 1500;
    s.opts.v[2] = 0;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 0);                  // second group
    // not-equal
    BoundMachine n;
    CHECK_ANIM(bindMachine(two({checkPath(4, 1000, false)}), "x", n), AnimCode::Ok);
    MachineState t;
    t.opts.v[4] = 1000;
    CHECK_ANIM(updateMachine(n, t, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);
    t.opts.v[4] = 0;
    CHECK_ANIM(updateMachine(n, t, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 0);
}

C5R_TEST(update_first_socket_one_transition_events_of_firing_group) {
    c5m::StateMachine m;
    m.default_state = 1;
    m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge")};
    // socket 0 fails (its event must not apply), socket 1 holds with events, socket 2 would hold too
    m.sockets = {socket(1, 3, {setPath(5, 9), checkPath(4, 7)}),
                 socket(1, 2, {setPath(0, 4), checkPath(4, 1), orOp(), setPath(1, 8)}),
                 socket(1, 3, {}),
                 socket(2, 3, {})};
    BoundMachine b;
    CHECK_ANIM(bindMachine(m, "x", b), AnimCode::Ok);
    Host h;
    MachineState s;
    s.state = b.default_state;
    s.opts.v[4] = 1;
    s.time = 3;
    int taken = -1;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 1);
    CHECK_EQ(idOf(b, s), 2);             // one transition only (2 -> 3 waits for the next update)
    CHECK_EQ(s.opts.v[0], 4.0f);
    CHECK_EQ(s.opts.v[5], 0.0f);         // the failing socket's event is not applied
    CHECK_EQ(s.opts.v[1], 0.0f);         // nor the other group's
    CHECK_EQ(s.time, 0.0);
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(idOf(b, s), 3);
}

C5R_TEST(update_state_time_ec_complete_roll_short_circuit) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(two({stateTime(0.2f), ecComplete(1100), roll(0.5f)}), "x", b), AnimCode::Ok);
    Host h;
    h.fire = true;
    MachineState s;
    int taken = -1;
    s.time = 0.1;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);
    CHECK_EQ(h.rolls, 0);                // a failing test stops the group: no draw
    s.time = 6 * (1.0 / 30.0);           // 0.2 in whole steps
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);
    CHECK_EQ(h.rolls, 0);
    h.complete.insert(1100);
    h.fire = false;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);
    CHECK_EQ(h.rolls, 1);
    h.fire = true;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 0);
    // invert
    BoundMachine inv;
    CHECK_ANIM(bindMachine(two({roll(0.5f, true)}), "x", inv), AnimCode::Ok);
    MachineState t;
    h.fire = true;
    CHECK_ANIM(updateMachine(inv, t, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, -1);
    h.fire = false;
    CHECK_ANIM(updateMachine(inv, t, h, taken), AnimCode::Ok);
    CHECK_EQ(taken, 0);
}

C5R_TEST(update_failing_option_leaves_state) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(two({setPath(3, 5), randomPath(0, 1)}), "x", b), AnimCode::Ok);
    Host h;
    h.optionStatus = AnimStatus::Fail(AnimCode::ForcedChoiceMissing, "no record");
    MachineState s;
    int taken = -1;
    CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::ForcedChoiceMissing);
    CHECK_EQ(taken, -1);
    CHECK_EQ(idOf(b, s), 1);
    CHECK_EQ(s.opts.v[3], 0.0f);
}

C5R_TEST(draw_option_values) {
    c5m::FsmCondition u = randomPath(0, 2);
    CHECK_EQ(drawOption(u, 0.0), 0);
    CHECK_EQ(drawOption(u, 0.34), 1);
    CHECK_EQ(drawOption(u, 0.9999), 2);
    CHECK_EQ(drawOption(randomPath(0, 0), 0.7), 0);
    c5m::FsmCondition w = randomPath(1, 1, {{3, 0.6f}, {7, 0.4f}});
    CHECK_EQ(drawOption(w, 0.59), 3);
    CHECK_EQ(drawOption(w, 0.61), 7);
    CHECK(optionAllowed(w, 7));
    CHECK(!optionAllowed(w, 1));
    CHECK(optionAllowed(u, 2));
    CHECK(!optionAllowed(u, 3));
    CHECK(!optionAllowed(u, -1));
}

C5R_TEST(distribution_roll_rate_dod_d) {
    // an idle state rolling 0.0007 per update (omni idle) and 0.0001 (fortify), 10^5 updates each
    const float chances[] = {0.0007f, 0.0001f};
    for (float p : chances) {
        BoundMachine b;
        CHECK_ANIM(bindMachine(two({roll(p)}), "x", b), AnimCode::Ok);
        Rng r(unitSeed(4403, 1, static_cast<int32_t>(p * 1e5f)));
        Host h;
        h.rng = &r;
        const long n = 100000;
        long fires = 0;
        for (long i = 0; i < n; ++i) {
            MachineState s;
            s.state = b.default_state;
            int taken = -1;
            CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
            fires += taken == 0;
        }
        CHECK(inInterval(fires, n, p));
        std::printf("DoD D RandomRoll chance %.4f: %ld of %ld updates fired (expected %.1f, 99.9%% interval +-%.1f)\n", p,
                    fires, n, n * p, kZ * std::sqrt(n * p * (1 - p)));
    }
}

C5R_TEST(distribution_random_path_option_dod_d) {
    struct Case { c5m::FsmCondition c; int32_t value; double p; };
    const Case cases[] = {
        {randomPath(0, 1, {{0, 0.6f}, {1, 0.4f}}), 0, 0.6},   // useweights 1, idle A/B after create
        {randomPath(1, 1, {{0, 0.3f}, {1, 0.7f}}), 1, 0.7},   // fidget / swap
        {randomPath(6, 1), 1, 0.5},                           // useweights 0: uniform over 0..1
        {randomPath(2, 2), 2, 1.0 / 3.0},                     // uniform over 0..2
    };
    for (auto& k : cases) {
        BoundMachine b;
        CHECK_ANIM(bindMachine(two({k.c}), "x", b), AnimCode::Ok);
        Rng r(unitSeed(4403, 2, k.c.path));
        Host h;
        h.rng = &r;
        const long n = 100000;
        long hits = 0;
        for (long i = 0; i < n; ++i) {
            MachineState s;
            int taken = -1;
            CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
            hits += s.opts.v[k.c.path] == static_cast<float>(k.value);
        }
        CHECK(inInterval(hits, n, k.p));
        std::printf("DoD D EventRandomPathOption path %d useweights %d value %d: %ld of %ld draws gave %d (expected %.1f, "
                    "99.9%% interval +-%.1f)\n", k.c.path, k.c.use_weights ? 1 : 0, k.c.value, hits, n, k.value,
                    n * k.p, kZ * std::sqrt(n * k.p * (1 - k.p)));
    }
}

// ------------------------------------------------------------------------------------------- 5102: dead on entry
// Ticket 5102 (W224; unit-combat-server.md, "5102"): the omni machine's fidget socket 3 -> 8 (ENTER_COMBAT_READY) on a
// 1600 request writes only path 2 = 1, not path 3 (its 1160 and 1180 groups write P3 = 0, and every 1 -> 8 group does);
// 8's one socket out is 8 -> 12 on (P3 == 0 and ECComplete 1600) or (P3 == 1 and state time 0.2). Path 3 keeps what an
// earlier entry into bombard defend wrote (17 -> 15: 2; 14 -> 15: 3; 12 -> 15: 4; 22 -> 15: 5; 16 -> 15: 6), so a
// figure in its fidget when combat ready is asked, after a bombard defend from a run, never reaches 12, never takes
// the attack, and its fight holds to the 12 s limit (4779's B7H seq 48651). The machine below is that shape (the ids
// are the omni machine's).
namespace {

c5m::StateMachine fidgetToCombatReady() {
    c5m::StateMachine m;
    m.default_state = 1;
    m.states = {state(1, "idle.dge"), state(3, "fidget.dge"), state(8, "enter_cr.dge"), state(12, "cr.dge"),
                state(14, "attack.dge")};
    m.sockets = {
        socket(1, 8, {checkPath(4, 1600), setPath(2, 0), setPath(3, 0), setPath(0, 0)}),
        socket(3, 8, {setPath(2, 1), checkPath(4, 1600), orOp(), checkPath(4, 1100), setPath(2, 1), orOp(),
                      checkPath(4, 1180), setPath(2, 0), setPath(3, 0)}),
        socket(8, 12, {checkPath(3, 0), ecComplete(1600), orOp(), checkPath(3, 1), stateTime(0.2f)}),
        socket(12, 14, {checkPath(4, 1180), setPath(1, 3), setPath(4, 0)}),
    };
    return m;
}

// Steps `s` (time += dt per update without a transition) until it is in state `id` or `n` updates have passed; the
// updates used, or -1.
int stepsTo(const BoundMachine& b, MachineState& s, Host& h, int id, int n, double dt = 1.0 / 30.0) {
    for (int i = 0; i < n; ++i) {
        if (idOf(b, s) == id) return i;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
        if (taken < 0) s.time += dt;
    }
    return idOf(b, s) == id ? n : -1;
}

}  // namespace

C5R_TEST(a_fidget_figure_with_path_3_left_by_a_bombard_defend_reaches_combat_ready) {
    BoundMachine b;
    CHECK_ANIM(bindMachine(fidgetToCombatReady(), "1_omni_state_01.fsmxml", b), AnimCode::Ok);
    Host h;
    h.complete = {1600};   // the entry clip's length has passed (4738's ECComplete) whenever it is asked
    for (int p3 : {0, 1, 2, 3, 4, 5, 6}) {
        // from the fidget: 1600, then the strike 1180 as the core sends it
        MachineState s;
        s.state = b.index.at(3);
        s.opts.v[3] = static_cast<float>(p3);
        s.opts.v[4] = 1600;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 8);
        CHECK_EQ(s.opts.v[2], 1.0f);
        const int to12 = stepsTo(b, s, h, 12, 300);
        s.opts.v[4] = 1180;
        const int to14 = to12 >= 0 ? stepsTo(b, s, h, 14, 30) : -1;
        std::printf("fidget -> 8 with P3 = %d: combat ready after %d updates, the attack after %d (P3 now %g)\n", p3,
                    to12, to14, static_cast<double>(s.opts.v[3]));
        CHECK(to12 >= 0);   // main: P3 2..6 never leaves 8 (no socket out of 8 holds, none reads path 4)
        CHECK(to14 >= 0);
        // from idle the 1 -> 8 group writes P3 = 0 whatever it held: never stuck, on main too
        MachineState t;
        t.state = b.index.at(1);
        t.opts.v[3] = static_cast<float>(p3);
        t.opts.v[4] = 1600;
        CHECK_ANIM(updateMachine(b, t, h, taken), AnimCode::Ok);
        CHECK_EQ(idOf(b, t), 8);
        CHECK(stepsTo(b, t, h, 12, 300) >= 0);
    }
}

namespace {

int stepsToWith(const BoundMachine& b, MachineState& s, Host& h, int id, int n, const MachineOptions& mo,
                DeadEntryRepair* rep = nullptr, double dt = 1.0 / 30.0) {
    for (int i = 0; i < n; ++i) {
        if (idOf(b, s) == id) return i;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken, mo, rep), AnimCode::Ok);
        if (taken < 0) s.time += dt;
    }
    return idOf(b, s) == id ? n : -1;
}

MachineOptions repairOff() {
    MachineOptions o;
    o.repair_dead_entry = false;
    return o;
}

}  // namespace

// The switch: on by default (the four-argument form too); off is the rule before 5102 (the figure stays in 8 for good).
C5R_TEST(dead_entry_repair_on_by_default_and_off_is_the_rule_before_5102) {
    CHECK(MachineOptions().repair_dead_entry);
    CHECK(ControllerOptions().repair_dead_entry);
    BoundMachine b;
    CHECK_ANIM(bindMachine(fidgetToCombatReady(), "1_omni_state_01.fsmxml", b), AnimCode::Ok);
    Host h;
    h.complete = {1600};
    for (int p3 : {2, 3, 4, 5, 6}) {
        MachineState on, off;
        on.state = off.state = b.index.at(3);
        on.opts.v[3] = off.opts.v[3] = static_cast<float>(p3);
        on.opts.v[4] = off.opts.v[4] = 1600;
        DeadEntryRepair rep;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, on, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, on), 8);
        CHECK_EQ(rep.writes.size(), static_cast<size_t>(1));   // P3 p3 -> 0, on the transition
        if (!rep.writes.empty()) {
            CHECK_EQ(rep.writes[0].path, 3);
            CHECK_EQ(rep.writes[0].from, static_cast<float>(p3));
            CHECK_EQ(rep.writes[0].to, 0.0f);
        }
        CHECK_EQ(on.opts.v[3], 0.0f);
        CHECK_EQ(on.opts.v[2], 1.0f);    // the firing group's own event stays
        CHECK_EQ(on.opts.v[4], 1600.0f); // path 4 is never written by the rule
        CHECK(stepsToWith(b, on, h, 12, 300, MachineOptions()) >= 0);
        CHECK_ANIM(updateMachine(b, off, h, taken, repairOff(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, off), 8);
        CHECK(rep.writes.empty());
        CHECK_EQ(off.opts.v[3], static_cast<float>(p3));
        CHECK(deadOnEntry(b, off));
        CHECK_EQ(stepsToWith(b, off, h, 12, 300, repairOff()), -1);   // main: never
        off.opts.v[4] = 1180;                                          // no request reaches it either
        CHECK_EQ(stepsToWith(b, off, h, 14, 300, repairOff()), -1);
    }
}

// The rule's limits (lead-0042 #26579 b): only on a transition, never path 4 (nor 7 / 8), the first group whose failing
// tests are all equalities, its other tests waited for, a not-equal skipped, nothing when no group qualifies, nothing
// when the state is not dead.
C5R_TEST(dead_entry_repair_acts_only_on_entry_and_only_on_a_dead_state) {
    Host h;
    // (1) the first exit group also needs a time: P3 := 1 at entry, the exit 0.2 s later, not at once
    {
        c5m::StateMachine m;
        m.default_state = 1;
        m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge")};
        m.sockets = {socket(1, 2, {checkPath(4, 1600)}),
                     socket(2, 3, {checkPath(3, 1), stateTime(0.2f), orOp(), checkPath(3, 0), ecComplete(1600)})};
        BoundMachine b;
        CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.opts.v[3] = 7;
        s.opts.v[4] = 1600;
        DeadEntryRepair rep;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 2);
        CHECK_EQ(s.opts.v[3], 1.0f);   // the first group's value, not the second's
        CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 2);       // its time has not passed
        CHECK(rep.writes.empty());     // and nothing is written without a transition
        s.time = 0.2;
        CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 3);
    }
    // (2) a not-equal in the first group: skipped, the second group's equality taken
    {
        c5m::StateMachine m;
        m.default_state = 1;
        m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge"), state(4, "d.dge")};
        m.sockets = {socket(1, 2, {checkPath(4, 1600)}), socket(2, 3, {checkPath(5, 2, false)}),
                     socket(2, 4, {checkPath(5, 1)})};
        BoundMachine b;
        CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.opts.v[5] = 2;
        s.opts.v[4] = 1600;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 2);
        CHECK_EQ(s.opts.v[5], 1.0f);
        // the next update takes the first socket in file order that now holds (P5 != 2: 2 -> 3), as always
        CHECK_ANIM(updateMachine(b, s, h, taken), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 3);
    }
    // (3) dead, but only not-equal tests: left as it is
    {
        c5m::StateMachine m;
        m.default_state = 1;
        m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge")};
        m.sockets = {socket(1, 2, {checkPath(4, 1600)}), socket(2, 3, {checkPath(5, 2, false)})};
        BoundMachine b;
        CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.opts.v[5] = 2;
        s.opts.v[4] = 1600;
        DeadEntryRepair rep;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 2);
        CHECK(deadOnEntry(b, s));
        CHECK(rep.writes.empty());
        CHECK_EQ(s.opts.v[5], 2.0f);
    }
    // (4) not dead: an exit waiting on path 4, 7 or 8 only, or a group with no path test, is left alone
    for (int p : {4, 7, 8}) {
        c5m::StateMachine m;
        m.default_state = 1;
        m.states = {state(1, "a.dge"), state(2, "b.dge"), state(3, "c.dge")};
        m.sockets = {socket(1, 2, {checkPath(4, 1600)}), socket(2, 3, {checkPath(p, 1000), checkPath(3, 0)})};
        if (p == 7 || p == 8) m.sockets[1] = socket(2, 3, {checkPath(p, 1)});
        BoundMachine b;
        CHECK_ANIM(bindMachine(m, "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.opts.v[4] = 1600;
        DeadEntryRepair rep;
        int taken = -1;
        CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(idOf(b, s), 2);
        CHECK(!deadOnEntry(b, s));
        CHECK(rep.writes.empty());
        CHECK_EQ(s.opts.v[4], 1600.0f);
    }
    // (5) a state with an exit group that has no path test (a time only) is never dead
    {
        BoundMachine b;
        CHECK_ANIM(bindMachine(fidgetToCombatReady(), "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.state = b.index.at(12);   // 12 -> 14 waits on path 4 only
        CHECK(!deadOnEntry(b, s));
        s.state = b.index.at(14);   // no socket out: not "dead on entry" (a final state)
        CHECK(!deadOnEntry(b, s));
    }
    // (6) only on a transition: a figure already sitting in a dead state (no update takes a socket) gets no write
    {
        BoundMachine b;
        CHECK_ANIM(bindMachine(fidgetToCombatReady(), "x.fsmxml", b), AnimCode::Ok);
        MachineState s;
        s.state = b.index.at(8);
        s.opts.v[3] = 2;
        DeadEntryRepair rep;
        int taken = -1;
        for (int i = 0; i < 10; ++i) CHECK_ANIM(updateMachine(b, s, h, taken, MachineOptions(), &rep), AnimCode::Ok);
        CHECK_EQ(taken, -1);
        CHECK(rep.writes.empty());
        CHECK_EQ(s.opts.v[3], 2.0f);
        CHECK(deadOnEntry(b, s));
    }
}

// The census row the rule can act on outside the omni family (lead-0042 #26579 d): mechanized_aim_state_01's fortify
// fidget 16 -> 10 (LEAVE_FORTIFY) on ECComplete(1540), a group that writes no path. 10's exits: (P1 == 1, P0 == 1,
// ECComplete 1560) -> 12; (0.2 s, P1 == 2) -> 12; (ECComplete 1580, P1 == 0; P0 := 0) -> 1. With P1 left at 3 (an
// attack 1180 writes S1 = 3) or at 1 with P0 0, no exit can hold: the rule writes the first group's P1 = 1, P0 = 1 and
// the figure leaves to 12 after the 1560 clip, where main leaves it in 10 for good. P1 0 or 2 is not touched.
C5R_TEST(mechanized_aim_leave_fortify_with_a_stale_path_1) {
    c5m::StateMachine m;
    m.default_state = 16;
    m.states = {state(16, "fortify_fidget.dge"), state(10, "leave_fortify.dge"), state(12, "cr.dge"), state(1, "idle.dge")};
    m.sockets = {
        socket(16, 10, {checkPath(4, 1000), setPath(1, 0), setPath(3, 1), orOp(), checkPath(4, 1600), setPath(0, 1),
                        setPath(1, 1), setPath(3, 1), orOp(), ecComplete(1540)}),
        socket(10, 12, {checkPath(1, 1), checkPath(0, 1), ecComplete(1560), orOp(), stateTime(0.2f), checkPath(1, 2)}),
        socket(10, 1, {ecComplete(1580), checkPath(1, 0), setPath(0, 0)}),
    };
    BoundMachine b;
    CHECK_ANIM(bindMachine(m, "mechanized_aim_state_01.fsmxml", b), AnimCode::Ok);
    Host h;
    h.complete = {1540, 1560, 1580};
    struct Case { float p1, p0; bool acts; int to; };
    const Case cases[] = {{3, 0, true, 12}, {3, 1, true, 12}, {1, 0, true, 12}, {1, 1, false, 12}, {0, 0, false, 1},
                          {2, 0, false, 12}};
    for (const Case& c : cases) {
        for (bool on : {true, false}) {
            MachineState s;
            s.state = b.index.at(16);
            s.opts.v[1] = c.p1;
            s.opts.v[0] = c.p0;
            DeadEntryRepair rep;
            const MachineOptions mo = on ? MachineOptions() : repairOff();
            int taken = -1;
            CHECK_ANIM(updateMachine(b, s, h, taken, mo, &rep), AnimCode::Ok);
            CHECK_EQ(idOf(b, s), 10);
            CHECK_EQ(!rep.writes.empty(), on && c.acts);
            const int steps = stepsToWith(b, s, h, c.to, 30, mo);
            std::printf("mechanized 16 -> 10 with P1 %g P0 %g, repair %s: %s; to %d after %d updates\n",
                        static_cast<double>(c.p1), static_cast<double>(c.p0), on ? "on" : "off",
                        rep.writes.empty() ? "no write" : "written", c.to, steps);
            if (on || !c.acts) CHECK(steps >= 0);
            else CHECK_EQ(steps, -1);   // main: stays in 10
            if (on && c.acts) {
                CHECK_EQ(s.opts.v[1], 1.0f);
                CHECK_EQ(s.opts.v[0], 1.0f);
            }
        }
    }
}

C5R_TEST_MAIN
