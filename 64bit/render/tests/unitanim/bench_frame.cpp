// bench_frame.cpp - the controller's frame and the drawn figures' pose rows on a recorded timeline, offline (issue 0441,
// epic 0375 follow-up F3; research/05-graphics-composition/unit-controller.md 19). Own code, 2026-11-16.
//
// What the server's render thread does per drawn frame for the units with render_units_anim=1 (srv_units_anim.cpp
// AnimRunner::apply, then UnitRenderer::prepare's pose step through ControllerPose), on the inputs of the driver
// (`unitanim play`): a timeline file (unitfeed's timeline.c5anim of a recorded bundle), the install, the database and
// the mods. After the timeline's frames it plays --frames more frames of --dt s with no event; from frame --warm on,
// each frame's time is measured in two parts:
//   apply  Controller::apply(frame, drawn) + ControllerPose::clearPrograms / setProgram for every program (AnimRunner)
//   pose   ControllerPose::rows for every figure program x every mesh that needs a pose (prepare's rule), as prepare
//          asks it (yaw and T fixed per figure: the placement is not this tool's part)
// The drawn set: --drawn K units of the held set, spread evenly over the units in key order (deterministic).
// --dump FILE writes one line per frame with the FNV-1a 64 hash of every output of the frame (the programs bit for bit,
// the triggers, every status with its text, the rows' bytes and each rows() status) and a last line with the hash of
// all lines: two builds whose dumps are equal gave byte-equal outputs on every frame.
// Timing is an indication on the machine that runs it (COMMON 23); the acceptance numbers come from the live series.
// --census (0470, unit-controller.md 19.7): after the timeline and at the end, the controller's graph census
// (Controller::graphCensus: figures, bound graph instances, their bytes by part, own and shared) and the process's
// private bytes.
// 5239 (research/08-performance/units-stage-cost.md 10): --no-skip opens the controller with
// ControllerOptions::skip_quiet off (the rule before 5239); --rotate N moves the drawn set by one held unit every N
// frames after the timeline (a camera pan: units leave and enter the set; 0 = fixed, the default); --evict MB writes a
// buffer of MB megabytes before each frame's apply, outside the timing, so the controller's data is cold as on the
// server's render thread, which does the whole pass between two frames (0 = none, the default). The summary adds the
// units the controller worked on per frame (Controller::ApplyCounts::visited).
// 5298 (research/08-performance/auto-cycle-pan-cost.md 13.9): --first R times the controller's first frame as the server
// takes it after a load: R times a fresh controller (open, the players, the clip durations seeded ahead as the server's
// read-ahead does, srv_units_scene.cpp) applies the timeline's first frame (the table's creates) with the drawn set of
// --drawn K of its units; each run's ms, the lazy clip reads and the summary are printed, then the tool ends (no other
// frame is played). --evict applies before each run. --no-fresh opens the controller with
// ControllerOptions::fresh_instances off (every figure's state entry binds: the rule before 5298); each run prints the
// first frame's outputs hash (programs with their clip instances, statuses), equal in both arms. Unless --no-pose, each
// run also times prepare's pose step for the drawn figures on a fresh ModulePose (its clip cache empty, as the
// server's controller pose module is at its first drawn frame; the model loads, the 0704 worker's part, not timed).
// --warm first does, untimed, what the server's drawing-renderer worker does since 5298: per art row of the creates one
// unit's row loaded, Controller::warmMembers of its art, and the pose module's default clips bound.
//
//   c5r_unitanim_bench_frame --timeline FILE --game DIR --db FILE --exe FILE [--mods "DIR;DIR"] [--frames N]
//       [--dt S] [--warm N] [--drawn K] [--dump FILE] [--no-pose] [--census] [--no-skip] [--rotate N] [--evict MB]
//       [--first R] [--no-fresh] [--warm]
//   c5r_unitanim_bench_frame --durations --game DIR --db FILE --exe FILE [--mods "DIR;DIR"]
// --durations: the server's clip-duration read-ahead (srv_units_scene.cpp PrecheckRun::readDurations) both ways on the
// database: the pre-check (UnitRenderer::precheck, timed), the clips of every art row it reached, then (a) every clip
// read again (ClipGraphFactory::readDurations, 4468's read-ahead, timed) and (b) the durations taken from the
// pre-check's clip cache (ClipGraphFactory::takeFromCache) with only the rest read (0441, timed); (a) and (b) must be
// equal entry for entry (duration bits and refusal text), else exit 7.
// Exit: 0 ok, 2 usage, 3 the timeline refused, 4 an input unavailable, 5 the dump not written, 6 a frame refused,
// 7 the durations differ.
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/unitanim/bridge.h"
#include "c5r/unitanim/controller.h"
#include "c5r/unitanim/controller_pose.h"
#include "c5r/unitanim/driver.h"
#include "c5r/unitanim/timeline.h"
#include "c5r/units/art.h"
#include "c5r/units/draw.h"
#include "c5r/units/pose.h"
#include "c5r/units/units.h"

using namespace c5r;
using namespace c5r::unitanim;

namespace {

struct Fnv {
    uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, size_t n) {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (size_t i = 0; i < n; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    }
    template <class T> void pod(const T& v) { bytes(&v, sizeof v); }
    void str(const std::string& s) {
        pod(static_cast<uint64_t>(s.size()));
        bytes(s.data(), s.size());
    }
};

void hashProgram(Fnv& f, const PoseProgram& p) {
    f.pod(static_cast<uint64_t>(p.nodes.size()));
    for (const PoseNode& n : p.nodes) {
        f.pod(static_cast<int>(n.kind));
        f.str(n.clip);
        f.pod(n.ec);
        f.pod(n.t);
        f.pod(n.a);
        f.pod(n.b);
        f.pod(n.w);
        f.pod(n.mask);
    }
    f.pod(static_cast<uint64_t>(p.masks.size()));
    for (const TrackMaskWeights& m : p.masks) {
        f.str(m.binding);
        f.pod(m.default_weight);
        f.pod(m.target_weight);
        f.pod(static_cast<uint64_t>(m.bones.size()));
        for (const std::string& b : m.bones) f.str(b);
        for (float w : m.weights) f.pod(w);
    }
}

double nowMs() {
    LARGE_INTEGER c, fq;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&fq);
    return 1000.0 * static_cast<double>(c.QuadPart) / static_cast<double>(fq.QuadPart);
}

// 0470: the process's private bytes (commit), as the live series reads the server's
double privateMb() {
    PROCESS_MEMORY_COUNTERS_EX pm;
    std::memset(&pm, 0, sizeof pm);
    pm.cb = sizeof pm;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pm), sizeof pm)) return -1;
    return static_cast<double>(pm.PrivateUsage) / (1024.0 * 1024.0);
}

// 0470: the controller's graph census (Controller::graphCensus) with the process's private bytes
void printCensus(const Controller& c, const char* when) {
    const Controller::GraphCensus g = c.graphCensus();
    static const char* parts[] = {"graph", "tables", "sources", "other"};
    size_t own = 0, shared = 0;
    for (int p = 0; p < GraphFootprint::kParts; ++p) {
        own += g.own[p];
        shared += g.shared[p];
    }
    std::printf("bench_frame: census %s: figures %zu, graph instances %zu, member-states %zu, files %zu, shared blocks "
                "%zu; private %.1f MB\n",
                when, g.figures, g.instances, g.member_states, g.files, g.shared_blocks, privateMb());
    std::printf("bench_frame: census %s: own %zu B (%.1f per instance), shared %zu B, total %.2f MB\n", when, own,
                g.instances ? static_cast<double>(own) / static_cast<double>(g.instances) : 0.0, shared,
                static_cast<double>(own + shared) / (1024.0 * 1024.0));
    for (int p = 0; p < GraphFootprint::kParts; ++p)
        std::printf("bench_frame: census %s:   %-7s own %zu B (%.1f per instance), shared %zu B\n", when, parts[p],
                    g.own[p], g.instances ? static_cast<double>(g.own[p]) / static_cast<double>(g.instances) : 0.0,
                    g.shared[p]);
}

struct Stats {
    double mean = 0, sd = 0, median = 0, p95 = 0, min = 0, max = 0;
};
Stats statsOf(std::vector<double> v) {
    Stats s;
    if (v.empty()) return s;
    double sum = 0;
    for (double x : v) sum += x;
    s.mean = sum / static_cast<double>(v.size());
    double q = 0;
    for (double x : v) q += (x - s.mean) * (x - s.mean);
    s.sd = v.size() > 1 ? std::sqrt(q / static_cast<double>(v.size() - 1)) : 0;
    std::sort(v.begin(), v.end());
    s.median = v[v.size() / 2];
    s.p95 = v[std::min(v.size() - 1, static_cast<size_t>(0.95 * static_cast<double>(v.size())))];
    s.min = v.front();
    s.max = v.back();
    return s;
}

int fail(int code, const std::string& msg) {
    std::printf("bench_frame: FAILED (%d): %s\n", code, msg.c_str());
    return code;
}

std::wstring widen(const std::string& s) { return gamefs::fromUtf8(s); }

}  // namespace

int main(int argc, char** argv) {
    std::string timeline, game, db, exe, mods, dump;
    size_t frames = 1200, warm = 120, drawnK = 32;
    size_t rotate = 0, evictMb = 0;   // 5239
    size_t firstRuns = 0;             // 5298
    bool freshInstances = true;       // 5298
    bool warmFirst = false;           // 5298
    bool startClipsArm = false;       // 5347
    double dt = 1.0 / 115.0;
    bool doPose = true, durationsMode = false, census = false, skipQuiet = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&](std::string& v) {
            if (i + 1 >= argc) return false;
            v = argv[++i];
            return true;
        };
        std::string v;
        bool ok = true;
        if (a == "--timeline") ok = next(timeline);
        else if (a == "--game") ok = next(game);
        else if (a == "--db") ok = next(db);
        else if (a == "--exe") ok = next(exe);
        else if (a == "--mods") ok = next(mods);
        else if (a == "--dump") ok = next(dump);
        else if (a == "--no-pose") doPose = false;
        else if (a == "--durations") durationsMode = true;
        else if (a == "--census") census = true;
        else if (a == "--no-skip") skipQuiet = false;   // 5239
        else if (a == "--no-fresh") freshInstances = false;   // 5298
        else if (a == "--warm") warmFirst = true;             // 5298
        else if (a == "--start-clips") startClipsArm = true;  // 5347 (with --warm)
        else if (a == "--rotate" && (ok = next(v))) rotate = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (a == "--evict" && (ok = next(v))) evictMb = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (a == "--frames" && (ok = next(v))) frames = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (a == "--warm" && (ok = next(v))) warm = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (a == "--drawn" && (ok = next(v))) drawnK = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else if (a == "--dt" && (ok = next(v))) dt = std::strtod(v.c_str(), nullptr);
        else if (a == "--first" && (ok = next(v))) firstRuns = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
        else return fail(2, "unknown argument " + a);
        if (!ok) return fail(2, a + " needs a value");
    }
    if ((timeline.empty() && !durationsMode) || game.empty() || db.empty() || exe.empty())
        return fail(2, "needs --timeline (or --durations), --game, --db and --exe");
    if (!(dt > 0) || !std::isfinite(dt) || warm >= frames) return fail(2, "--dt must be > 0 and --warm below --frames");
    if (startClipsArm && !warmFirst) return fail(2, "--start-clips needs --warm");

    Timeline tl;
    units::UnitScene start;
    if (!durationsMode) {
        TimelineStatus ts = readTimelineFile(widen(timeline), tl, start);
        if (!ts.ok()) return fail(3, timeline + ": " + ts.str());
    }

    gamefs::GameFiles gf;
    gamefs::GameFiles::Options gopt;
    size_t at = 0;
    while (!mods.empty() && at <= mods.size()) {
        const size_t sc = mods.find(';', at);
        const std::string d = mods.substr(at, sc == std::string::npos ? std::string::npos : sc - at);
        if (!d.empty()) gopt.extraLooseRoots.push_back(widen(d));
        if (sc == std::string::npos) break;
        at = sc + 1;
    }
    Status s = gf.open(widen(game), gopt);
    if (!s.ok()) return fail(4, "game files " + game + ": " + s.str());
    c5m::SqliteTables tables;
    c5m::Error e;
    if (!c5m::SqliteTables::available() || !tables.open(db, &e)) return fail(4, "database " + db + ": " + e.what);
    units::GameFilesProvider provider(gf);
    units::ArtResolver resolver;
    units::UnitStatus us = resolver.open(tables, provider);
    if (!us.ok()) return fail(4, "art tables: " + us.str());
    c5m::StringDatabase strings;
    us = units::loadStringDatabases(gf.names(), provider, strings);
    if (!us.ok()) return fail(4, "string databases: " + us.str());
    BridgeTables bt;
    AnimStatus as = loadBridgeTables(tables, bt);
    if (!as.ok()) return fail(4, as.text);
    units::UnitRenderer renderer;   // CPU only: the models of the drawn units (loadUnit)
    s = renderer.open(nullptr, gf, tables, widen(exe), widen(game));
    if (!s.ok()) return fail(4, "unit renderer: " + s.str());

    if (durationsMode) {
        const double p0 = nowMs();
        std::vector<units::UnitTypeStatus> out;
        s = renderer.precheck(out);
        const double p1 = nowMs();
        if (!s.ok()) return fail(4, "pre-check: " + s.str());
        std::set<std::string> rowSet;
        for (const units::UnitTypeStatus& t : out)
            if (!t.art_row.empty()) rowSet.insert(t.art_row);
        std::vector<std::string> clips;
        size_t rowsN = 0;
        for (const std::string& row : rowSet) {
            units::UnitArt ua;
            if (!renderer.art().resolve(row, ua).ok()) continue;
            ++rowsN;
            for (const units::MemberArt& m : ua.members)
                for (const c5m::ResolvedAnimation& ra : m.files.animations) clips.push_back(ra.file.name);
        }
        const units::ClipFileLoader loader = units::clipLoaderFromProvider(provider, &strings);
        ClipGraphFactory::Durations full, mine;
        const double r0 = nowMs();
        ClipGraphFactory::readDurations(loader, clips, full);
        const double r1 = nowMs();
        size_t cached = 0;
        const units::ModulePose* mp = dynamic_cast<const units::ModulePose*>(renderer.poseSource());
        if (mp) cached = ClipGraphFactory::takeFromCache(mp->cache(), clips, mine);
        ClipGraphFactory::readDurations(loader, clips, mine);
        const double r2 = nowMs();
        size_t differ = 0, failed = 0;
        std::string first;
        for (const auto& kv : full) {
            failed += kv.second.first > 0 ? 0 : 1;
            auto it = mine.find(kv.first);
            const bool same = it != mine.end() &&
                              std::memcmp(&it->second.first, &kv.second.first, sizeof(float)) == 0 &&
                              it->second.second == kv.second.second;
            if (!same && !differ++) first = kv.first;
        }
        if (mine.size() != full.size() && !differ++) first = "(the maps' sizes)";
        std::printf("bench_frame: durations: pre-check %.1f ms (%zu entries, %s), %zu art rows, %zu clip names, %zu "
                    "clips (%zu without a duration)\n",
                    p1 - p0, out.size(), mp ? "module pose" : "no module pose", rowsN, clips.size(), full.size(), failed);
        std::printf("bench_frame: durations: read again %.1f ms; from the pre-check's cache %zu + read %zu: %.1f ms\n",
                    r1 - r0, cached, mine.size() - cached, r2 - r1);
        std::printf("bench_frame: durations: %zu of %zu differ%s%s\n", differ, full.size(), differ ? ", first " : "",
                    first.c_str());
        if (differ) return fail(7, "the durations differ");
        std::printf("bench_frame: OK\n");
        return 0;
    }

    // AnimRunner::open's controller
    units::ModulePose module(provider, &strings);
    ControllerPose pose(module);
    ResolverArtSource art(resolver);
    ClipGraphFactory graphs(units::clipLoaderFromProvider(provider, &strings));
    graphs.options.hold_from_continue = true;
    ActionBridge bridge(bt);
    bridge.remove_fallen = true;
    ControllerOptions co;
    co.seed = tl.seed;
    co.forced = tl.forced;
    co.bridge = &bridge;
    co.strings = &strings;
    co.skip_quiet = skipQuiet;   // 5239
    co.fresh_instances = freshInstances;   // 5298
    if (firstRuns) {   // 5298: the controller's first frame after a load (the table's creates), R fresh controllers
        if (tl.frames.empty()) return fail(3, "--first needs a timeline frame");
        const TimelineFrame& f0 = tl.frames[0];
        std::vector<Controller::UnitKey> ck;
        for (const TimelineEvent& ev : f0.events)
            if (ev.kind == EventKind::Create) ck.push_back(std::make_pair(ev.player, ev.id));
        std::sort(ck.begin(), ck.end());
        ck.erase(std::unique(ck.begin(), ck.end()), ck.end());
        std::set<Controller::UnitKey> fd;   // K of them spread in key order, as the main loop's set
        const size_t nd = std::min(drawnK, ck.size());
        for (size_t k = 0; k < nd; ++k) fd.insert(ck[(k * ck.size()) / nd]);
        std::map<int32_t, units::PlayerInput> pl;
        for (auto& p : start.players) pl[p.player] = p;
        for (auto& p : tl.players) pl[p.player] = p;
        // the server's read-ahead (not timed): every clip of every created unit's art
        std::vector<std::string> clips;
        for (const TimelineEvent& ev : f0.events) {
            if (ev.kind != EventKind::Create) continue;
            units::UnitArt ua;
            auto po = pl.find(ev.player);
            if (!art.resolve(ev.unit, po == pl.end() ? nullptr : &po->second, ua).ok()) continue;
            for (const units::MemberArt& m : ua.members)
                for (const c5m::ResolvedAnimation& ra : m.files.animations) clips.push_back(ra.file.name);
        }
        {   // the art the controller's create() copies per unit (ResolverArtSource::resolve: the row's cached UnitArt copied)
            const double a0 = nowMs();
            size_t members = 0;
            for (const TimelineEvent& ev : f0.events) {
                if (ev.kind != EventKind::Create) continue;
                units::UnitArt ua;
                auto po = pl.find(ev.player);
                if (art.resolve(ev.unit, po == pl.end() ? nullptr : &po->second, ua).ok()) members += ua.members.size();
            }
            std::printf("bench_frame: first: the creates' art resolved (warm, copied per unit) in %.2f ms, %zu members\n",
                        nowMs() - a0, members);
        }
        ClipGraphFactory::Durations durs;
        const double r0 = nowMs();
        ClipGraphFactory::readDurations(units::clipLoaderFromProvider(provider, &strings), clips, durs);
        std::printf("bench_frame: first: %zu creates, %zu drawn, %zu clips read ahead in %.0f ms (not timed)\n", ck.size(),
                    fd.size(), durs.size(), nowMs() - r0);
        std::vector<double> ms, poseFirstMs;
        std::map<Controller::UnitKey, units::UnitInput> firstInputs;
        for (const TimelineEvent& ev : f0.events)
            if (ev.kind == EventKind::Create) firstInputs[std::make_pair(ev.player, ev.id)] = ev.unit;
        struct FirstLoaded {
            units::UnitStatus st;
            units::UnitArt art;
            std::vector<const units::UnitModel*> models;
        };
        std::map<Controller::UnitKey, FirstLoaded> firstLoaded;
        std::map<std::string, std::set<std::string>> startSets;   // 5347: art row | member -> its start clips
        std::set<std::string> uncovered;                           // 5347: clips of the frame not named (listed once)
        // --warm (5298): what the server's drawing-renderer worker does before the controller's first frame, not timed:
        // one unit per art row of the creates, its row loaded (UnitRenderer::loadUnit), the controller's members of
        // that art warmed (Controller::warmMembers) and the pose module's default clips bound (ModulePose::rows, no clip)
        std::vector<std::pair<units::UnitInput, FirstLoaded>> warmUnits;
        if (warmFirst) {
            std::set<std::string> rowsSeen;
            const double w0 = nowMs();
            for (const TimelineEvent& ev : f0.events) {
                if (ev.kind != EventKind::Create) continue;
                auto po = pl.find(ev.player);
                FirstLoaded l;
                l.st = renderer.loadUnit(ev.unit, po == pl.end() ? nullptr : &po->second, l.art, l.models);
                if (!l.st.ok() || !rowsSeen.insert(l.art.art_row).second) continue;
                warmUnits.emplace_back(ev.unit, std::move(l));
            }
            std::printf("bench_frame: first: --warm: %zu art rows loaded in %.0f ms (not timed)\n", warmUnits.size(),
                        nowMs() - w0);
        }
        for (size_t r = 0; r < firstRuns; ++r) {
            // 5298 (22.4): the controller's own resolver, cold as the server's is after a load (the read-ahead above
            // resolved through `resolver`; until 2026-12-07 the runs used that warm one and the bench missed the
            // creates' first resolves); --warm hands it the renderer's rows (ArtResolver::adopt), as the server's worker
            units::ArtResolver runResolver;
            if (!runResolver.open(tables, provider).ok()) return fail(1, "the run's art resolver did not open");
            ResolverArtSource artR(runResolver);
            ClipGraphFactory g(units::clipLoaderFromProvider(provider, &strings));
            g.options.hold_from_continue = true;
            g.seed(durs);
            ActionBridge br(bt);
            br.remove_fallen = true;
            ControllerOptions o = co;
            o.bridge = &br;
            Controller cr;
            cr.open(provider, artR, g, o);
            cr.addPlayers(tl.players);
            cr.start(start);
            if (warmFirst) {
                const double w0 = nowMs();
                size_t members = 0;
                size_t adopted = 0;
                for (const auto& wu : warmUnits) {
                    members += cr.warmMembers(wu.second.art);
                    std::shared_ptr<const units::UnitArt> sa;
                    const units::UnitStatus ras = renderer.art().resolve_shared(wu.second.art.art_row, sa);
                    if (ras.ok() && runResolver.adopt(wu.second.art.art_row, ras, sa)) ++adopted;
                }
                std::printf("bench_frame: first frame run %zu: --warm: %zu members warmed, %zu binds, %zu art rows adopted, "
                            "%.1f ms (not timed)\n",
                            r + 1, members, cr.bindStats().warm_binds, adopted, nowMs() - w0);
            }
            if (evictMb) {
                std::vector<char> eb(evictMb * 1024 * 1024);
                for (size_t i = 0; i < eb.size(); i += 64) eb[i] = static_cast<char>(eb[i] + 1);
            }
            const double t0 = nowMs();
            AnimStatus st = cr.apply(f0, &fd);
            const double t1 = nowMs();
            if (!st.ok()) return fail(6, "first frame: " + st.text);
            size_t failed = 0;
            Fnv fh;   // the frame's outputs (programs bit for bit with their clip instances, statuses with texts)
            for (const FigureProgram& p : cr.programs()) {
                fh.pod(p.player);
                fh.pod(p.id);
                fh.pod(p.figure);
                fh.pod(p.member);
                fh.pod(p.state);
                fh.pod(p.instance);
                hashProgram(fh, p.program);
            }
            for (const UnitAnimStatus& u : cr.statuses()) {
                failed += u.status.ok() ? 0 : 1;
                fh.pod(u.player);
                fh.pod(u.id);
                fh.pod(static_cast<int>(u.status.code));
                fh.str(u.status.text);
            }
            std::printf("bench_frame: first frame run %zu: outputs hash %016llx\n", r + 1,
                        static_cast<unsigned long long>(fh.h));
            ms.push_back(t1 - t0);
            if (doPose) {   // prepare's pose step for the drawn figures, on a fresh pose module (its clip cache empty)
                units::ModulePose mp(provider, &strings);
                ControllerPose cp(mp);
                if (warmFirst) {   // the worker's warm of the pose module (not timed)
                    units::Float4 wrows[units::kPaletteBones * 3];
                    const double w0 = nowMs();
                    size_t startNamed = 0, startBinds = 0, startFailed = 0;
                    double startMs = 0;
                    for (const auto& wu : warmUnits) {
                        // 5347: the start states' clips of this art (Controller::startClips), as the server's worker binds them
                        std::vector<std::vector<std::string>> sc;
                        if (startClipsArm) {
                            cr.startClips(wu.second.art, sc);
                            for (size_t m = 0; m < sc.size(); ++m) {
                                startNamed += sc[m].size();
                                startSets[wu.second.art.art_row + "|" + std::to_string(m)].insert(sc[m].begin(), sc[m].end());
                            }
                        }
                        for (size_t m = 0; m < wu.second.art.members.size() && m < wu.second.models.size(); ++m) {
                            if (!wu.second.models[m]) continue;
                            for (const units::ModelMesh& mesh : wu.second.models[m]->meshes) {
                                if (mesh.material == units::Material::Static && mesh.bones == 0) continue;
                                units::PoseRequest rq;
                                rq.unit = &wu.first;
                                rq.member = &wu.second.art.members[m];
                                rq.model = wu.second.models[m];
                                rq.mesh = &mesh;
                                rq.scale = wu.second.art.members[m].scale;
                                mp.rows(rq, wrows);
                                if (m < sc.size()) {   // 5347
                                    const double s0 = nowMs();
                                    const size_t b0 = mp.cache().stats().binds;
                                    for (const std::string& clip : sc[m]) startFailed += mp.warmClip(rq, clip).ok() ? 0 : 1;
                                    startBinds += mp.cache().stats().binds - b0;
                                    startMs += nowMs() - s0;
                                }
                            }
                        }
                    }
                    std::printf("bench_frame: first frame run %zu: --warm: pose module %zu clips bound, %.1f ms (not "
                                "timed)\n",
                                r + 1, mp.cache().stats().binds, nowMs() - w0);
                    if (startClipsArm)
                        std::printf("bench_frame: first frame run %zu: --start-clips: %zu clips named, %zu bound (%zu failed), "
                                    "%.1f ms (not timed); the module's cache %zu entries, %.1f MB\n",
                                    r + 1, startNamed, startBinds, startFailed, startMs, mp.cache().stats().entries,
                                    static_cast<double>(mp.cache().stats().bytes) / 1048576.0);
                }
                const size_t bindsBefore = mp.cache().stats().binds;
                const double bindMsBefore = mp.cache().stats().bind_ms;
                for (const FigureProgram& p : cr.programs()) cp.setProgram(p.player, p.id, p.figure, p.program);
                std::vector<units::PoseRequest> reqs;
                for (const FigureProgram& p : cr.programs()) {
                    const auto key = std::make_pair(p.player, p.id);
                    auto in = firstInputs.find(key);
                    if (in == firstInputs.end()) continue;
                    auto it = firstLoaded.find(key);
                    if (it == firstLoaded.end()) {   // the model loads: the 0704 worker's part in the server (not timed)
                        FirstLoaded l;
                        auto po = pl.find(p.player);
                        l.st = renderer.loadUnit(in->second, po == pl.end() ? nullptr : &po->second, l.art, l.models);
                        it = firstLoaded.emplace(key, std::move(l)).first;
                    }
                    const FirstLoaded& l = it->second;
                    if (!l.st.ok() || p.member >= l.models.size() || !l.models[p.member]) continue;
                    if (startClipsArm) {   // 5347: the frame's clips that the start clips do not name (each listed once)
                        const auto ss = startSets.find(l.art.art_row + "|" + std::to_string(p.member));
                        for (const PoseNode& n : p.program.nodes) {
                            if (n.kind != PoseNode::Sample) continue;
                            if (ss != startSets.end() && ss->second.count(n.clip)) continue;
                            const std::string clipKey = l.art.art_row + "|" + std::to_string(p.member) + "|" + n.clip;
                            if (uncovered.insert(clipKey).second)
                                std::printf("bench_frame: first frame run %zu: --start-clips: not named: %s member %u state %d "
                                            "clip %s\n",
                                            r + 1, l.art.art_row.c_str(), p.member, p.state, n.clip.c_str());
                        }
                    }
                    for (const units::ModelMesh& mesh : l.models[p.member]->meshes) {
                        if (mesh.material == units::Material::Static && mesh.bones == 0) continue;
                        units::PoseRequest rq;
                        rq.unit = &in->second;
                        rq.member = &l.art.members[p.member];
                        rq.model = l.models[p.member];
                        rq.mesh = &mesh;
                        rq.figure = p.figure;
                        rq.scale = l.art.members[p.member].scale;
                        rq.yaw = 0.25f + 0.125f * static_cast<float>(p.figure % 8);
                        rq.T[0] = 10.0f * static_cast<float>(p.figure);
                        rq.T[1] = 3.0f;
                        rq.T[2] = 1.0f;
                        reqs.push_back(rq);
                    }
                }
                units::Float4 rows[units::kPaletteBones * 3];
                size_t bad = 0;
                const double p0 = nowMs();
                for (const units::PoseRequest& rq : reqs) bad += cp.rows(rq, rows).ok() ? 0 : 1;
                const double p1 = nowMs();
                const units::ClipCache::Stats& cs = mp.cache().stats();
                poseFirstMs.push_back(p1 - p0);
                std::printf("bench_frame: first frame run %zu: pose %.2f ms, %zu rows calls (%zu failed), clip binds %zu "
                            "(%.1f ms), %zu entries, %.1f MB decoded\n",
                            r + 1, p1 - p0, reqs.size(), bad, cs.binds - bindsBefore, cs.bind_ms - bindMsBefore,
                            cs.entries, static_cast<double>(cs.bytes) / 1048576.0);
            }
            std::printf("bench_frame: first frame run %zu: %.2f ms, %zu units held (%zu failed), %zu drawn, %zu programs, "
                        "lazy clip reads %zu, graph binds %zu, fresh instances %zu\n",
                        r + 1, t1 - t0, cr.units(), failed, cr.lastApply().drawn, cr.programs().size(), g.lazyReads(),
                        cr.bindStats().binds, cr.bindStats().fresh);
            {   // 5347: the controller's parts (Controller::lastTimes)
                const Controller::FrameTimes& ft = cr.lastTimes();
                std::printf("bench_frame: first frame run %zu: parts: events %.2f (%zu creates %.2f = art %.2f + members %.2f + "
                            "first states %.2f), units %.2f, collect %.2f ms\n",
                            r + 1, ft.events_ms, ft.creates, ft.creates_ms, ft.create_art_ms, ft.create_members_ms,
                            ft.create_enter_ms, ft.units_ms, ft.collect_ms);
            }
        }
        const Stats fs = statsOf(ms);
        std::printf("bench_frame: first frame ms mean %.2f sd %.2f median %.2f min %.2f max %.2f (n %zu)\n", fs.mean, fs.sd,
                    fs.median, fs.min, fs.max, ms.size());
        if (!poseFirstMs.empty()) {
            const Stats ps = statsOf(poseFirstMs);
            std::printf("bench_frame: first frame pose ms mean %.2f sd %.2f median %.2f min %.2f max %.2f (n %zu)\n", ps.mean,
                        ps.sd, ps.median, ps.min, ps.max, poseFirstMs.size());
        }
        std::printf("bench_frame: OK\n");
        return 0;
    }
    Controller c;
    c.open(provider, art, graphs, co);
    c.addPlayers(tl.players);
    c.start(start);
    std::map<int32_t, units::PlayerInput> players;
    for (auto& p : start.players) players[p.player] = p;
    for (auto& p : tl.players) players[p.player] = p;
    std::map<Controller::UnitKey, units::UnitInput> inputs;
    for (auto& u : start.units) inputs[std::make_pair(u.player, u.id)] = u;

    FILE* df = nullptr;
    if (!dump.empty() && !(df = std::fopen(dump.c_str(), "wb"))) return fail(5, "cannot write " + dump);
    Fnv all;
    std::set<Controller::UnitKey> drawn;
    std::vector<double> applyMs, poseMs;
    size_t rowsCalls = 0, rowsFailed = 0, programsDrawn = 0, blends = 0;
    struct Loaded {
        units::UnitStatus st;
        units::UnitArt art;
        std::vector<const units::UnitModel*> models;
    };
    std::map<Controller::UnitKey, Loaded> loaded;
    std::vector<Controller::UnitKey> keys;   // the held units after the timeline, in key order
    size_t offset = 0;                       // 5239: --rotate's place
    std::vector<char> evictBuf(evictMb * 1024 * 1024);
    size_t visited = 0;                      // 5239: units the controller worked on, measured frames
    const size_t total = tl.frames.size() + frames;
    for (size_t fi = 0; fi < total; ++fi) {
        TimelineFrame extra;
        const TimelineFrame* fr = nullptr;
        if (fi < tl.frames.size()) {
            fr = &tl.frames[fi];
            for (const TimelineEvent& ev : fr->events) {
                const auto key = std::make_pair(ev.player, ev.id);
                if (ev.kind == EventKind::Create) inputs[key] = ev.unit;
                else if (ev.kind == EventKind::Remove) inputs.erase(key);
            }
        } else {
            extra.seq = (tl.frames.empty() ? 0 : tl.frames.back().seq) + (fi - tl.frames.size()) + 1;
            extra.dt = dt;
            fr = &extra;
        }
        if (fi == tl.frames.size()) {   // the drawn set, after the timeline: K units spread over the held ones
            if (census) printCensus(c, "after the timeline");
            for (auto& kv : inputs)
                if (c.status(kv.first.first, kv.first.second)) keys.push_back(kv.first);
            // 0470: K above the held units draws every unit (the loop ran past `keys` before)
            for (size_t k = 0; k < std::min(drawnK, keys.size()); ++k)
                drawn.insert(keys[(k * keys.size()) / std::min(drawnK, keys.size())]);
            std::printf("bench_frame: %zu units held, %zu drawn, %zu timeline frames, %zu more of %.6f s%s, rotate %zu, "
                        "evict %zu MB\n",
                        keys.size(), drawn.size(), tl.frames.size(), frames, dt, skipQuiet ? "" : ", skip_quiet off",
                        rotate, evictMb);
        } else if (rotate && fi > tl.frames.size() && (fi - tl.frames.size()) % rotate == 0 && !keys.empty()) {
            // 5239: the set moves by one held unit (each of its K units' places in key order + the offset)
            ++offset;
            drawn.clear();
            const size_t n = std::min(drawnK, keys.size());
            for (size_t k = 0; k < n; ++k) drawn.insert(keys[((k * keys.size()) / n + offset) % keys.size()]);
        }
        if (evictMb) {   // 5239: the controller's data out of the caches, as after the server's pass (not timed)
            for (size_t i = 0; i < evictBuf.size(); i += 64) evictBuf[i] = static_cast<char>(evictBuf[i] + 1);
        }
        const bool measured = fi >= tl.frames.size() + warm;
        const double t0 = nowMs();
        AnimStatus st = c.apply(*fr, fi < tl.frames.size() ? nullptr : &drawn);
        if (!st.ok()) return fail(6, "frame " + std::to_string(fi) + ": " + st.text);
        pose.clearPrograms();
        for (const FigureProgram& p : c.programs()) pose.setProgram(p.player, p.id, p.figure, p.program);
        const double t1 = nowMs();
        Fnv fh;
        for (const FigureProgram& p : c.programs()) {
            fh.pod(p.player);
            fh.pod(p.id);
            fh.pod(p.figure);
            fh.pod(p.member);
            fh.pod(p.state);
            hashProgram(fh, p.program);
        }
        for (const TriggerEvent& t : c.triggers()) {
            fh.pod(t.player);
            fh.pod(t.id);
            fh.pod(t.figure);
            fh.pod(static_cast<int>(t.type));
            fh.pod(t.ec);
            fh.pod(t.trigger);
            fh.pod(t.time);
            fh.pod(t.offset);
            fh.str(t.event);
            fh.str(t.bone);
        }
        for (const UnitAnimStatus& u : c.statuses()) {
            fh.pod(u.player);
            fh.pod(u.id);
            fh.pod(static_cast<int>(u.status.code));
            fh.str(u.status.text);
        }
        double t2 = nowMs(), t3 = t2;
        if (doPose && fi >= tl.frames.size()) {
            // the requests prepare makes for the drawn units' figures (draw.cpp: per figure, per mesh needing a pose)
            std::vector<units::PoseRequest> reqs;
            for (const FigureProgram& p : c.programs()) {
                const auto key = std::make_pair(p.player, p.id);
                auto in = inputs.find(key);
                if (in == inputs.end()) continue;
                auto it = loaded.find(key);
                if (it == loaded.end()) {
                    Loaded l;
                    auto po = players.find(p.player);
                    l.st = renderer.loadUnit(in->second, po == players.end() ? nullptr : &po->second, l.art, l.models);
                    it = loaded.emplace(key, std::move(l)).first;
                }
                const Loaded& l = it->second;
                if (!l.st.ok() || p.member >= l.models.size() || !l.models[p.member]) continue;
                const units::UnitModel* model = l.models[p.member];
                for (const units::ModelMesh& mesh : model->meshes) {
                    if (mesh.material == units::Material::Static && mesh.bones == 0) continue;
                    units::PoseRequest rq;
                    rq.unit = &in->second;
                    rq.member = &l.art.members[p.member];
                    rq.model = model;
                    rq.mesh = &mesh;
                    rq.figure = p.figure;
                    rq.scale = l.art.members[p.member].scale;
                    rq.yaw = 0.25f + 0.125f * static_cast<float>(p.figure % 8);
                    rq.T[0] = 10.0f * static_cast<float>(p.figure);
                    rq.T[1] = 3.0f;
                    rq.T[2] = 1.0f;
                    reqs.push_back(rq);
                }
            }
            units::Float4 rows[units::kPaletteBones * 3];
            std::vector<units::UnitStatus> rs(reqs.size());
            std::vector<units::Float4> out(reqs.size() * units::kPaletteBones * 3);
            t2 = nowMs();
            for (size_t k = 0; k < reqs.size(); ++k) {
                rs[k] = pose.rows(reqs[k], rows);
                std::memcpy(&out[k * units::kPaletteBones * 3], rows, sizeof rows);
            }
            t3 = nowMs();
            for (size_t k = 0; k < reqs.size(); ++k) {
                fh.pod(static_cast<int>(rs[k].code));
                fh.str(rs[k].text);
                rowsFailed += rs[k].ok() ? 0 : 1;
            }
            if (!out.empty()) fh.bytes(out.data(), out.size() * sizeof(units::Float4));
            if (measured) rowsCalls += reqs.size();
        }
        if (measured) {
            applyMs.push_back(t1 - t0);
            if (doPose) poseMs.push_back(t3 - t2);
            programsDrawn += c.programs().size();
            for (const FigureProgram& p : c.programs()) blends += p.program.single() ? 0 : 1;
            visited += c.lastApply().visited;   // 5239
        }
        if (df) std::fprintf(df, "%zu %016llx\n", fi, static_cast<unsigned long long>(fh.h));
        all.pod(fh.h);
    }
    if (census) printCensus(c, "at the end");
    const size_t n = applyMs.size();
    const Stats a = statsOf(applyMs), p = statsOf(poseMs);
    std::printf("bench_frame: apply ms per frame mean %.4f sd %.4f median %.4f p95 %.4f min %.4f max %.4f (n %zu)\n", a.mean,
                a.sd, a.median, a.p95, a.min, a.max, n);
    if (doPose)
        std::printf("bench_frame: pose ms per frame mean %.4f sd %.4f median %.4f p95 %.4f min %.4f max %.4f (n %zu)\n",
                    p.mean, p.sd, p.median, p.p95, p.min, p.max, poseMs.size());
    std::printf("bench_frame: programs per frame %.1f (blends %.1f), rows calls per frame %.1f, rows failed %zu, "
                "units %zu\n",
                n ? static_cast<double>(programsDrawn) / static_cast<double>(n) : 0.0,
                n ? static_cast<double>(blends) / static_cast<double>(n) : 0.0,
                n ? static_cast<double>(rowsCalls) / static_cast<double>(n) : 0.0, rowsFailed, c.units());
    std::printf("bench_frame: units worked on per frame %.1f (5239)\n",
                n ? static_cast<double>(visited) / static_cast<double>(n) : 0.0);
    std::printf("bench_frame: world memo hits %zu samples %zu\n", module.worldHits(), module.worldSamples());
    std::printf("bench_frame: outputs hash %016llx over %zu frames\n", static_cast<unsigned long long>(all.h), total);
    if (df) {
        std::fprintf(df, "all %016llx\n", static_cast<unsigned long long>(all.h));
        if (std::fclose(df) != 0) return fail(5, "cannot close " + dump);
    }
    std::printf("bench_frame: OK\n");
    return 0;
}
