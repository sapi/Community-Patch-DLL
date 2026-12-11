// render/tests/units/test_evaluate_range.cpp - ticket 5250 (U2 step 2; research/07-architecture-decisions/
// architect-2026-12-05-units-prepare-split.md 5 and 9): UnitRenderer::prepare's evaluation run as the frame job's declared
// pure range (server/src/render/srv_frame_jobs.h FrameJob::range, the pool compiled into this test as the server compiles
// it), on VP's real unit art (prepare_rig.h, 5240's rig). Own code, 2026-12-06.
//
//   range_equal_reference_claimers       the split renderer prepares inside a frame job whose evaluate runner is
//                                        FrameJob::runRange (as the server's units host sets it), 1-3 wrap copies per job
//                                        (each prepare opens and closes its own range: the design's risk 4); every plan
//                                        equal to the reference path's (field by field, the palette byte for byte) with
//                                        1 claimer (help 0), 2 (help join: the render thread at the join) and 3 (help all:
//                                        also an idle worker), under the TEST jitter (sleeps before a helper registers
//                                        and between its items), several seeds, the controller's and the module's sources.
//                                        The claimers really took items (the job's numbers), and the frozen check, armed,
//                                        saw no write to a resolve cache while a range was open.
//                                        Ticket 5351: "really took items" no longer depends on timing. Each helper an arm
//                                        expects (the join, a worker) is free to take nothing in a range: the job's
//                                        thread may finish it first (in a jittered arm beside other load the join took 0
//                                        of 2204 items once, 2026-12-07). So the test's runner holds one range an arm
//                                        (the first in which an expected helper that has not yet taken an item can
//                                        come): every claimer waits after its first item of that range until each
//                                        expected helper has taken one (HelperGate; the wait follows the item's work, so
//                                        it changes when, never what, and a helper that never comes fails the arm after
//                                        30 s instead of hanging). Every other range runs as before, with the jitter's
//                                        interleavings. New, exact: job + join + worker items == the items asked for.
//   helper_gate_ends_on_an_absent_helper the held range's negative (ticket 5351): a helper the gate expects and the pool
//                                        cannot send ends the wait after the limit, once, and every item still runs once.
//   frozen_check_fires_on_planted_write  the frozen check (units.h FrozenCaches; design 5.3): a cache call planted inside
//                                        an evaluation item (ModulePose::rows, ControllerPose::rows, on whichever thread
//                                        runs the item) is reported through the pool's FrameJobsReportViolation (counted
//                                        with the owner violations, the LOUD line); the same call outside the evaluation
//                                        is not; not armed (the product), nothing is counted.
// Inputs: as test_prepare_phases.cpp (a missing input skips, and build.py counts a skip as a failure).
#include "../../../server/src/render/srv_frame_jobs.cpp"   // the pool (the standard library and windows.h only)

#include <condition_variable>
#include <mutex>

#include "prepare_rig.h"

namespace {

struct Arm {
    const char* name;
    int workers;
    int help;
    bool jitter;
    int renderWorkUs;   // the render thread's own work between the fork and the join (the server's: about 3.5 ms)
};

struct Tally {
    size_t calls = 0, jobs = 0, inlineJobs = 0, ranges = 0, drawn = 0;
    uint64_t items[3] = {0, 0, 0};
    double closeMax = 0;
};

// Ticket 5351: the held range (see the file's head). Ranges come one at a time (one job at a time, its prepares one
// after another), so one range's state is enough. The job's own thread claims with slot 0, a helper with slot 1..: a
// helper on the render thread is the join, any other a worker. The expectations follow FrameJob::range: a range opens
// for n >= kFrameJobsRangeMinItems when the join can help (help join or all, the job not inline at the join) or a worker
// can (help all, the pool running).
struct HelperGate {
    std::mutex mu;
    std::condition_variable cv;
    DWORD renderThread = 0;   // the test's thread: it forks and joins
    int help = srvrender::kFrameJobsHelpNone;
    bool needJoin = false, needWorker = false;   // the arm's expected helpers not yet seen in a held range
    bool wantJoin = false, wantWorker = false, joinTook = false, workerTook = false;   // the range open now
    uint64_t asked = 0, held = 0, timeouts = 0;
    int limitMs = 30000;   // a held range's wait for the expected helpers (the negative case shortens it)

    void startArm(int armHelp) {
        std::lock_guard<std::mutex> lk(mu);
        help = armHelp;
        needJoin = armHelp >= srvrender::kFrameJobsHelpJoin;
        needWorker = armHelp >= srvrender::kFrameJobsHelpAll;
        wantJoin = wantWorker = joinTook = workerTook = false;
        asked = held = timeouts = 0;
    }
    bool satisfied() const { return (!wantJoin || joinTook) && (!wantWorker || workerTook); }

    void run(size_t n, const UnitRenderer::EvaluateFn& fn) {
        bool hold;
        {
            std::lock_guard<std::mutex> lk(mu);
            asked += n;
            const bool range = n >= srvrender::kFrameJobsRangeMinItems;
            const bool inlineAtJoin = GetCurrentThreadId() == renderThread;   // R4: no join to help
            wantJoin = range && needJoin && help >= srvrender::kFrameJobsHelpJoin && !inlineAtJoin;
            wantWorker = range && needWorker && help >= srvrender::kFrameJobsHelpAll;
            joinTook = workerTook = false;
            hold = wantJoin || wantWorker;
            if (hold) ++held;
        }
        if (!hold) {
            srvrender::FrameJob::runRange(n, fn);   // as the server
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(limitMs);
        srvrender::FrameJob::runRange(n, [this, &fn, deadline](size_t i, size_t slot) {
            fn(i, slot);   // the item's work first: the wait changes when, never what
            std::unique_lock<std::mutex> lk(mu);
            if (slot != 0) {
                if (GetCurrentThreadId() == renderThread) joinTook = true;
                else workerTook = true;
                cv.notify_all();
            }
            if (!cv.wait_until(lk, deadline, [this]() { return satisfied(); })) {
                ++timeouts;   // an expected helper never came: release everyone, hold nothing more in this arm
                wantJoin = wantWorker = needJoin = needWorker = false;
                cv.notify_all();
            }
        });
        std::lock_guard<std::mutex> lk(mu);
        if (joinTook) needJoin = false;
        if (workerTook) needWorker = false;
        wantJoin = wantWorker = false;
    }
};

void spinUs(int us) {
    const auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() < us) {
    }
}

// One arm: a pool with the arm's keys; every frame's wrap copies prepared by the reference on this thread and by the split
// renderer inside one frame job (fork, then the join), the plans compared.
void runArm(Rig& rig, Mode mode, const Arm& arm, uint64_t firstSeed, int seeds, int frames, Tally& t) {
    srvrender::FrameJobs pool;
    srvrender::FrameJobs::Options o;
    o.workers = arm.workers;
    o.help = arm.help;
    o.jitter = arm.jitter;
    o.seed = static_cast<uint32_t>(firstSeed * 977u + 5250u);
    std::string why;
    CHECK(pool.start(o, why));
    srvrender::FrameJob job("units-test");
    for (uint64_t seed = firstSeed; seed < firstSeed + static_cast<uint64_t>(seeds); ++seed) {
        Rng rng(seed);
        std::vector<UnitInput> units = rig.pool(rng);
        for (int frame = 0; frame < frames; ++frame) {
            for (UnitInput& u : units) rig.vary(u, rng, frame);
            if (mode == Mode::Controller) rig.setPrograms(units, rng, frame);
            UnitScene sc;
            sc.water_level = 7.25f;
            sc.players.push_back(rig.player);
            const size_t start = rng.below(units.size());
            for (size_t k = 0; k < 34; ++k) sc.units.push_back(units[(start + k) % units.size()]);
            const size_t copies = 1 + rng.below(3);
            std::vector<UnitScene> scenes(copies, sc);
            for (size_t c = 0; c < copies; ++c)
                for (UnitInput& u : scenes[c].units) u.plot_x += static_cast<int32_t>(80 * c);
            std::vector<FramePlan> want(copies), got(copies);
            for (size_t c = 0; c < copies; ++c) CHECK_OK(rig.ref.ur.prepare(scenes[c], nullptr, want[c]));
            std::vector<Status> st(copies);
            pool.fork(job, [&rig, &scenes, &got, &st](srvrender::FrameJob&) {
                for (size_t c = 0; c < scenes.size(); ++c) st[c] = rig.split.ur.prepare(scenes[c], nullptr, got[c]);
            });
            if (arm.renderWorkUs) spinUs(arm.renderWorkUs);
            const srvrender::FrameJobResult& r = pool.join(job);
            CHECK(r.ran && !r.failed);
            ++t.jobs;
            if (r.inlineRun) ++t.inlineJobs;
            t.ranges += r.ranges;
            for (int k = 0; k < 3; ++k) t.items[k] += r.rangeItems[k];
            t.closeMax = std::max(t.closeMax, r.rangeCloseMaxMs);
            for (size_t c = 0; c < copies; ++c) {
                CHECK_OK(st[c]);
                ++t.calls;
                t.drawn += got[c].drawn();
                const std::string d = diffPlans(want[c], got[c]);
                if (!d.empty())
                    test::fail(__FILE__, __LINE__, std::string(arm.name) + " seed " + std::to_string(seed) + " frame " +
                                                       std::to_string(frame) + " copy " + std::to_string(c) + ": " + d);
            }
        }
    }
    pool.stop();
}

void runClaimers(Mode mode, const char* modeName, const std::vector<Arm>& arms, int seeds, int frames) {
    Inputs in;
    Rig rig(in, mode);
    std::mutex mu;
    std::vector<std::string> violations;
    rig.split.ur.frozenCaches().arm([&mu, &violations](const std::string& line) {
        std::lock_guard<std::mutex> lk(mu);
        violations.push_back(line);
    });
    HelperGate gate;   // ticket 5351
    gate.renderThread = GetCurrentThreadId();
    rig.split.ur.setEvaluateRunner(
        [&gate](size_t n, const UnitRenderer::EvaluateFn& fn) { gate.run(n, fn); });   // FrameJob::runRange, as the server
    uint64_t seed = 1;
    for (const Arm& arm : arms) {
        Tally t;
        gate.startArm(arm.help);
        runArm(rig, mode, arm, seed, seeds, frames, t);
        seed += static_cast<uint64_t>(seeds);
        const uint64_t took = t.items[0] + t.items[1] + t.items[2];
        std::printf("%s %s (workers %d, help %s%s, render work %d us): %zu prepare calls in %zu jobs (%zu inline) equal to the "
                    "reference, %zu units drawn, %zu ranges (%llu held), items job/join/worker %llu/%llu/%llu of %llu asked, "
                    "close max %.3f ms\n",
                    modeName, arm.name, arm.workers, srvrender::FrameJobsHelpName(arm.help), arm.jitter ? ", jitter" : "",
                    arm.renderWorkUs, t.calls, t.jobs, t.inlineJobs, t.drawn, t.ranges,
                    static_cast<unsigned long long>(gate.held), static_cast<unsigned long long>(t.items[0]),
                    static_cast<unsigned long long>(t.items[1]), static_cast<unsigned long long>(t.items[2]),
                    static_cast<unsigned long long>(gate.asked), t.closeMax);
        if (gate.timeouts)
            std::printf("  %s %s: an expected helper took no item of a held range within 30 s (%llu waits ended)\n", modeName,
                        arm.name, static_cast<unsigned long long>(gate.timeouts));
        if (gate.needJoin && t.jobs == t.inlineJobs)
            std::printf("  %s %s: every job ran inline at the join, so the join never had a range to help\n", modeName, arm.name);
        CHECK(t.drawn > 500u);
        CHECK(took == gate.asked);   // every item claimed exactly once, by whichever claimer (exact, not timing)
        CHECK(gate.timeouts == 0u);
        if (arm.help == srvrender::kFrameJobsHelpNone) {
            CHECK(t.ranges == 0 && t.items[1] == 0 && t.items[2] == 0);   // 1 claimer: today's loop on the job's thread
            CHECK(gate.held == 0u);
        } else {
            CHECK(t.ranges > 0);
            CHECK(gate.held > 0u);
            CHECK(t.items[1] > 0);   // the render thread at the join took units (the held range makes sure it could)
            if (arm.help == srvrender::kFrameJobsHelpAll) CHECK(t.items[2] > 0);   // ... and so did a worker
            else CHECK(t.items[2] == 0);
        }
    }
    std::printf("%s: frozen-check violations while the ranges were open: %zu (counted %llu)\n", modeName, violations.size(),
                static_cast<unsigned long long>(rig.split.ur.frozenCaches().violations()));
    for (size_t k = 0; k < violations.size() && k < 5; ++k) std::printf("  %s\n", violations[k].c_str());
    CHECK(violations.empty());
    CHECK(rig.split.ur.frozenCaches().violations() == 0u);
}

}  // namespace

C5R_TEST(range_equal_reference_claimers) {
    using srvrender::kFrameJobsHelpAll;
    using srvrender::kFrameJobsHelpJoin;
    using srvrender::kFrameJobsHelpNone;
    // with the jitter the render thread joins at once (the fork's sleep lets the worker claim first now and then); without
    // it the render thread first does 1.5 ms of its own work, as the server's does before the units' join
    runClaimers(Mode::Controller, "controller",
                {{"1 claimer", 1, kFrameJobsHelpNone, true, 0},
                 {"2 claimers", 1, kFrameJobsHelpJoin, true, 0},
                 {"3 claimers", 2, kFrameJobsHelpAll, true, 0},
                 {"2 claimers, no jitter", 1, kFrameJobsHelpJoin, false, 1500},
                 {"3 claimers, no jitter", 2, kFrameJobsHelpAll, false, 1500}},
                2, 30);
    runClaimers(Mode::Module, "module",
                {{"2 claimers", 1, kFrameJobsHelpJoin, true, 0},
                 {"3 claimers", 2, kFrameJobsHelpAll, true, 0},
                 {"3 claimers, no jitter", 2, kFrameJobsHelpAll, false, 1500}},
                2, 25);
}

// Ticket 5351, the gate's negative: a helper the gate expects but the pool cannot send (a worker, with help join) is
// waited for only up to the limit; then the wait ends once (counted), every claimer goes on, every item runs once a
// call, and the gate holds nothing more in the arm. No game files.
C5R_TEST(helper_gate_ends_on_an_absent_helper) {
    srvrender::FrameJobs pool;
    srvrender::FrameJobs::Options o;
    o.workers = 1;
    o.help = srvrender::kFrameJobsHelpJoin;
    std::string why;
    CHECK(pool.start(o, why));
    HelperGate gate;
    gate.renderThread = GetCurrentThreadId();
    gate.limitMs = 300;
    gate.startArm(srvrender::kFrameJobsHelpAll);   // the lie: expects a worker too
    std::vector<int> ran(16, 0);
    std::mutex mu;
    const UnitRenderer::EvaluateFn fn = [&ran, &mu](size_t i, size_t) {
        std::lock_guard<std::mutex> lk(mu);
        ++ran[i];
    };
    srvrender::FrameJob job("units-gate-negative");
    const auto t0 = std::chrono::steady_clock::now();
    pool.fork(job, [&gate, &fn, &ran](srvrender::FrameJob&) {
        gate.run(ran.size(), fn);   // held: wants the join (unless inline) and a worker that never comes
        gate.run(ran.size(), fn);   // after the timeout: not held
    });
    const srvrender::FrameJobResult& r = pool.join(job);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("gate negative: %llu held, %llu timeouts, %.0f ms, items job/join/worker %llu/%llu/%llu of %llu asked\n",
                static_cast<unsigned long long>(gate.held), static_cast<unsigned long long>(gate.timeouts), ms,
                static_cast<unsigned long long>(r.rangeItems[0]), static_cast<unsigned long long>(r.rangeItems[1]),
                static_cast<unsigned long long>(r.rangeItems[2]), static_cast<unsigned long long>(gate.asked));
    CHECK(r.ran && !r.failed);
    CHECK(gate.held == 1u);
    CHECK(gate.timeouts == 1u);
    CHECK(!gate.needJoin && !gate.needWorker);
    CHECK(ms >= 250.0);
    CHECK(r.rangeItems[2] == 0u);
    CHECK(r.rangeItems[0] + r.rangeItems[1] + r.rangeItems[2] == gate.asked && gate.asked == 2u * ran.size());
    bool once = true;
    for (int c : ran) once = once && c == 2;
    CHECK(once);
    pool.stop();
}

C5R_TEST(frozen_check_fires_on_planted_write) {
    srvrender::FrameJobsSetOwnerChecksFatal(false);
    Inputs in;
    Rig rig(in, Mode::Controller);
    srvrender::FrameJobs pool;
    srvrender::FrameJobs::Options o;
    o.workers = 2;
    o.help = srvrender::kFrameJobsHelpAll;
    std::string why;
    CHECK(pool.start(o, why));
    srvrender::FrameJob job("units-planted");
    bool plant = true;
    ModulePose* mod = rig.split.mod.get();
    unitanim::ControllerPose* ctl = rig.split.ctl.get();
    rig.split.ur.setEvaluateRunner([&plant, mod, ctl](size_t n, const UnitRenderer::EvaluateFn& fn) {
        srvrender::FrameJob::runRange(n, [&fn, &plant, mod, ctl, n](size_t i, size_t slot) {
            fn(i, slot);
            if (plant && i + 1 == n) {   // the planted writes: harmless calls that would change a cache (both refuse
                Float4 tmp[kPaletteBones * 3];   // an empty request right after their check)
                mod->rows(PoseRequest(), tmp);
                ctl->rows(PoseRequest(), tmp);
            }
        });
    });
    Rng rng(41);
    std::vector<UnitInput> units = rig.pool(rng);
    auto frame = [&](int f, bool armed, bool planted) {
        plant = planted;
        if (armed)
            rig.split.ur.frozenCaches().arm([](const std::string& line) { srvrender::FrameJobsReportViolation(line); });
        else
            rig.split.ur.frozenCaches().disarm();
        for (UnitInput& u : units) rig.vary(u, rng, f);
        rig.setPrograms(units, rng, f);
        UnitScene sc;
        sc.water_level = 2.0f;
        sc.players.push_back(rig.player);
        for (size_t k = 0; k < 30; ++k) sc.units.push_back(units[k]);
        FramePlan a, b;
        CHECK_OK(rig.ref.ur.prepare(sc, nullptr, a));
        Status st;
        pool.fork(job, [&rig, &sc, &b, &st](srvrender::FrameJob&) { st = rig.split.ur.prepare(sc, nullptr, b); });
        CHECK(pool.join(job).ran);
        CHECK_OK(st);
        const std::string d = diffPlans(a, b);   // the planted calls change nothing of the plan
        if (!d.empty()) test::fail(__FILE__, __LINE__, "frame " + std::to_string(f) + ": " + d);
    };
    srvrender::FrameJobsTakeLoudLines();
    const uint64_t v0 = srvrender::FrameJobsOwnerViolations();
    frame(0, true, true);
    const uint64_t v1 = srvrender::FrameJobsOwnerViolations();
    std::vector<std::string> loud = srvrender::FrameJobsTakeLoudLines();
    std::printf("planted: %llu violations reported, frozen check counted %llu; LOUD lines:\n",
                static_cast<unsigned long long>(v1 - v0),
                static_cast<unsigned long long>(rig.split.ur.frozenCaches().violations()));
    bool sawModule = false, sawController = false;
    for (const std::string& l : loud) {
        std::printf("  %s\n", l.c_str());
        if (l.find("ModulePose::rows changes a cache that is frozen") != std::string::npos) sawModule = true;
        if (l.find("ControllerPose::rows changes a cache that is frozen") != std::string::npos) sawController = true;
    }
    CHECK(v1 - v0 == 2u);
    CHECK(rig.split.ur.frozenCaches().violations() == 2u);
    CHECK(sawModule && sawController);
    // the same calls outside the evaluation (after prepare) are no violation
    Float4 tmp[kPaletteBones * 3];
    mod->rows(PoseRequest(), tmp);
    ctl->rows(PoseRequest(), tmp);
    CHECK(srvrender::FrameJobsOwnerViolations() == v1);
    // armed, nothing planted: none; not armed (the product), planted: none counted
    frame(1, true, false);
    CHECK(srvrender::FrameJobsOwnerViolations() == v1);
    frame(2, false, true);
    CHECK(srvrender::FrameJobsOwnerViolations() == v1);
    CHECK(rig.split.ur.frozenCaches().violations() == 2u);
    pool.stop();
}

C5R_TEST_MAIN
