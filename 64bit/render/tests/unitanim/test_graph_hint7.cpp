// render/tests/unitanim/test_graph_hint7.cpp - issue 5101 (epic 0042; unit-combat-server.md, "5101"): a hint 7 path
// callback whose CallbackValue is not an integer. node 16 ("Scalar Function3") of aim_attack_city_to_run.dge, the
// landship's (ART_DEF_UNIT_MEMBER_WW1_TANK) attack-city-to-run aim graph, holds 2.11370341e-31 (bits 0x0C892FEC) as the
// Param of two Blends; VP's edited_aim_ms_attack_city_to_run.dge carries the same node. Before 5101 bindGraph's check
// refused it ("hint 7 value outside paths 0-8") and route S left the unit undrawn for the rest of the session (4779's
// B7H). Cases:
//   (1) synthetic (no game data): a Blend whose Param is a hint 7 callback, bound with the default options: the integer
//       paths 0-8 bind and read their path option; the landship's value binds and reads path 0; with
//       GraphOptions::hint7_truncate on (the default) a finite value truncating into 0-8 binds and reads that path, off
//       only the integers 0-8 bind (the rule before 5101); 9, -1, NaN, infinities and 1e10 are refused both ways with
//       the text before 5101;
//   (2) install-backed (C5R_GAME_DIR; VP as DLC there, else its mod roots, ../units/units_mods.h): the controller's
//       pre-check (Controller::checkArt, every reachable state's graph bound by the product's ClipGraphFactory over the
//       install's clips) of ART_DEF_UNIT_WW1_TANK's member is Ok; trigger_scene's landship-on-a-city fight does not load
//       this graph, so it is not this case;
//   (3) install-backed: VP's edited_aim_ms_attack_city_to_run.dge binds too.
// Files are read at run time, nothing from them in git (D83). A missing input skips (exit 77), which build.py counts as
// a failure.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "c5models/logic.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/unitanim/controller.h"
#include "c5r/unitanim/driver.h"
#include "c5r/unitanim/graph.h"
#include "c5r/unitanim/logic_cache.h"
#include "c5r/units/art.h"
#include "c5r/units/draw.h"
#include "c5r/units/pose.h"
#include "../units/units_mods.h"
#include "../units/units_testkit.h"

using namespace c5r::unitanim;
using c5m::DagNodeType;

namespace {

// node 16 of aim_attack_city_to_run.dge, by its bits (models/tools/logicdump, 4779's runbook line (d))
float landshipValue() {
    const uint32_t bits = 0x0C892FECu;
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

// ------------------------------------------------------------------------------------------- synthetic graphs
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
c5m::DagNode source(int32_t index) {
    c5m::DagNode n = node(DagNodeType::PoseAnimSource, "PoseAnimSource", {edge("Speed", -1), edge("Offset", -1)});
    n.source_index = index;
    n.loop_count = 0;
    n.clamped_loop = true;
    n.data_edge_count = 1;
    n.speed = 1;
    return n;
}
// Subgraph -> Blend(Param = hint 7 callback `value`, From = source 0, To = source 1): the shape node 16 drives.
c5m::DagFile blendGraph(float value) {
    c5m::DagGraph g;
    g.source_ecs = {1000, 2000};
    g.nodes.push_back(node(DagNodeType::Subgraph, "Subgraph", {edge("Pose out", 1)}));                       // 0
    g.nodes.push_back(node(DagNodeType::Blend, "Blend",
                           {edge("Param", 2), edge("From", 3), edge("To", 4), edge("Mask", -1)}));           // 1
    c5m::DagNode cb = node(DagNodeType::ScalarCallback, "ScalarCallback", {edge("Input (0)", -1), edge("Input (1)", -1)});
    cb.callback_hint = 7;
    cb.callback_value = value;
    cb.has_callback_value = true;
    g.nodes.push_back(cb);                                                                                   // 2
    g.nodes.push_back(source(0));                                                                            // 3
    g.nodes.push_back(source(1));                                                                            // 4
    g.root = 0;
    c5m::DagFile f;
    f.dags.push_back(g);
    return f;
}
EcMap ecs2() {
    EcMap m;
    m.ecs = {1000, 2000};
    m.clips = {"a.gr2", "b.gr2"};
    m.durations = {1.0f, 1.0f};
    return m;
}
// The Blend's weight in the program with path `path` set to `w` and every other path to 0.9 (-1 when the program
// has no Blend, or fails).
float blendWeight(const GraphInstance& g, int path, float w) {
    PathOptions o;
    for (int k = 0; k < kPathOptions; ++k) o.v[k] = 0.9f;
    o.v[path] = w;
    PoseProgram p;
    if (!g.program(o, p).ok()) return -1;
    for (const PoseNode& n : p.nodes)
        if (n.kind == PoseNode::Blend) return n.w;
    return -1;
}

C5R_TEST(integer_paths_bind_and_read_their_path_option) {
    for (int path = 0; path < kPathOptions; ++path) {
        std::unique_ptr<GraphInstance> g;
        const AnimStatus st = bindGraph(blendGraph(static_cast<float>(path)), ecs2(), "blend.dge", g);
        CHECK(st.ok());
        if (!g) continue;
        CHECK_EQ(blendWeight(*g, path, 0.25f), 0.25f);
    }
}

C5R_TEST(the_landships_value_binds_and_reads_path_0) {
    const float v = landshipValue();
    CHECK(v > 0 && v < 1e-30f);
    std::unique_ptr<GraphInstance> g;
    const AnimStatus st = bindGraph(blendGraph(v), ecs2(), "aim_attack_city_to_run.dge", g);
    if (!st.ok()) std::printf("refused: %s %s\n", name(st.code), st.text.c_str());
    CHECK(st.ok());
    if (!g) return;
    CHECK_EQ(blendWeight(*g, 0, 0.25f), 0.25f);   // path 0, as the EXE's truncation reads it
    CHECK_EQ(blendWeight(*g, 0, 0.75f), 0.75f);
}

// GraphOptions::hint7_truncate on (the default) and off: what binds, and the path a bound value reads.
C5R_TEST(hint7_truncate_on_and_off) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    struct Case { float v; bool on; bool off; int path; };   // binds with the switch on / off; the path it reads
    const Case cases[] = {
        {0.0f, true, true, 0},          {8.0f, true, true, 8},         {landshipValue(), true, false, 0},
        {-0.5f, true, false, 0},        {-0.0f, true, true, 0},        {8.99f, true, false, 8},
        {6.5f, true, false, 6},         {9.0f, false, false, -1},      {-1.0f, false, false, -1},
        {-1.5f, false, false, -1},      {1e10f, false, false, -1},     {nan, false, false, -1},
        {inf, false, false, -1},        {-inf, false, false, -1},
    };
    GraphOptions on, off;
    off.hint7_truncate = false;
    CHECK(on.hint7_truncate);   // the default
    for (const Case& c : cases) {
        std::unique_ptr<GraphInstance> g;
        const AnimStatus son = bindGraph(blendGraph(c.v), ecs2(), "h7.dge", on, g);
        std::unique_ptr<GraphInstance> g2;
        const AnimStatus soff = bindGraph(blendGraph(c.v), ecs2(), "h7.dge", off, g2);
        std::printf("value %.9g: on %s, off %s\n", c.v, name(son.code), name(soff.code));
        CHECK_EQ(son.ok(), c.on);
        CHECK_EQ(soff.ok(), c.off);
        // a refusal, on or off, is the one before 5101: BadLogicFile with the same text
        const std::string refusal = "h7.dge: node 2 (ScalarCallback, TypeMarker_NodeDataScalarCallback): hint 7 value "
                                    "outside paths 0-8";
        if (!son.ok()) CHECK(son.code == AnimCode::BadLogicFile && son.text == refusal);
        if (!soff.ok()) CHECK(soff.code == AnimCode::BadLogicFile && soff.text == refusal);
        if (g) CHECK_EQ(blendWeight(*g, c.path, 0.25f), 0.25f);
        if (g2) CHECK_EQ(blendWeight(*g2, c.path, 0.25f), 0.25f);
    }
    // the three-argument bindGraph and the product's factory use the default (on)
    ClipGraphFactory f([](const std::string& key, c5m::FileInfo& out, bool& miss, std::string&) {
        out = c5m::FileInfo();
        miss = false;
        c5m::Animation an;
        an.name = key;
        an.duration = 1.0f;
        out.animations.push_back(an);
        return true;
    });
    CHECK(f.options.hint7_truncate);
    std::unique_ptr<GraphInstance> g;
    CHECK(f.bind(blendGraph(landshipValue()), ecs2(), "aim_attack_city_to_run.dge", g).ok());
    f.options.hint7_truncate = false;
    CHECK(!f.bind(blendGraph(landshipValue()), ecs2(), "aim_attack_city_to_run.dge", g).ok());
}

// ------------------------------------------------------------------------------------------- the install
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

// Every art row whose member's .fxsxml names MECHANIZED_AIM_STATE_01.fsmxml (the machine that plays
// aim_attack_city_to_run.dge in its state 27), member and model as the database has them (5101's census of the
// install's and VP's .fxsxml files, unit-combat-server.md 18.71). The landship first.
// VP's four modern ships play VP's edited copy of the graph through edited_modern_ship_aim_state_01.fsmxml.
struct Row { const char* art; const char* member; const char* model; const char* n; const char* machine; const char* dge; };
const char* kMech = "mechanized_aim_state_01.fsmxml";
const char* kShip = "edited_modern_ship_aim_state_01.fsmxml";
const char* kStock = "aim_attack_city_to_run.dge";
const char* kVp = "edited_aim_ms_attack_city_to_run.dge";
const Row kRows[] = {
    {"ART_DEF_UNIT_WW1_TANK", "ART_DEF_UNIT_MEMBER_WW1_TANK", "WW1_Tank.fxsxml", "2", kMech, kStock},
    {"ART_DEF_UNIT_SMOKEY_LANDSHIP_LEVEL_1", "ART_DEF_UNIT_MEMBER_SMOKEY_LANDSHIP_LEVEL_1", "Smokey_Landship_Level1.fxsxml", "2", kMech, kStock},
    {"ART_DEF_UNIT_SMOKEY_LANDSHIP_LEVEL_2", "ART_DEF_UNIT_MEMBER_SMOKEY_LANDSHIP_LEVEL_2", "Smokey_Landship_Level2.fxsxml", "2", kMech, kStock},
    {"ART_DEF_UNIT_SMOKEY_LANDSHIP_LEVEL_3", "ART_DEF_UNIT_MEMBER_SMOKEY_LANDSHIP_LEVEL_3", "Smokey_Landship_Level3.fxsxml", "1", kMech, kStock},
    {"ART_DEF_UNIT_TANK", "ART_DEF_UNIT_MEMBER_TANK", "Assets/Units/Tank/Tank.fxsxml", "3", kMech, kStock},
    {"ART_DEF_UNIT_U_GERMAN_PANZER", "ART_DEF_UNIT_MEMBER_U_GERMAN_PANZER", "Assets/Units/U_German_Panzer/U_German_Panzer.fxsxml", "3", kMech, kStock},
    {"ART_DEF_UNIT_MODERN_ARMOR", "ART_DEF_UNIT_MEMBER_MODERNARMOR", "Assets/Units/ModernArmor/ModernArmor.fxsxml", "3", kMech, kStock},
    {"ART_DEF_UNIT_MECHANIZED_INFANTRY", "ART_DEF_UNIT_MEMBER_MECHANIZEDINFANTRY", "Assets/Units/MechanizedInfantry/MechanizedInfantry.fxsxml", "3", kMech, kStock},
    {"ART_DEF_UNIT_MOBILE_SAM", "ART_DEF_UNIT_MEMBER_MOBILESAM", "Assets/Units/MobileSAM/MobileSAM.fxsxml", "3", kMech, kStock},
    {"ART_DEF_UNIT_MECH", "ART_DEF_UNIT_MEMBER_MECH", "Assets/Units/Mech/Mech.fxsxml", "1", kMech, kStock},
    {"ART_DEF_UNIT_ARMORED_CAR", "ART_DEF_UNIT_MEMBER_ARMORED_CAR", "FordM1918.fxsxml", "2", kMech, kStock},   // VP's
    {"ART_DEF_UNIT_DESTROYER", "ART_DEF_UNIT_MEMBER_DESTROYER", "Wickes.fxsxml", "1", kShip, kVp},
    {"ART_DEF_UNIT_DREADNOUGHT", "ART_DEF_UNIT_MEMBER_DREADNOUGHT", "Dreadnought_Generic.fxsxml", "1", kShip, kVp},
    {"ART_DEF_UNIT_FLEET_DESTROYER", "ART_DEF_UNIT_MEMBER_FLEET_DESTROYER", "Z_Class.fxsxml", "1", kShip, kVp},
    {"ART_DEF_UNIT_YAMATO", "ART_DEF_UNIT_MEMBER_YAMATO", "Yamato_Class.fxsxml", "1", kShip, kVp},
};

void tankTables(c5m::TsvTables& db) {
    using units_test::tsv;
    c5m::Error e;
    db.add("Units", tsv({{"Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
                         {"UNIT_WWI_TANK", "ART_DEF_UNIT_WW1_TANK", "0", "0"}}),
           &e);
    std::vector<std::vector<std::string>> infos = {{"Type", "Formation", "DamageStates"}};
    std::vector<std::vector<std::string>> links = {{"UnitInfoType", "UnitMemberInfoType", "NumMembers"}};
    std::vector<std::vector<std::string>> members = {{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"}};
    for (const Row& r : kRows) {
        infos.push_back({r.art, "\\N", "1"});
        links.push_back({r.art, r.member, r.n});
        members.push_back({r.member, "0.1", "\\N", "", r.model, "METAL"});
    }
    db.add("ArtDefine_UnitInfos", tsv(infos), &e);
    db.add("ArtDefine_UnitInfoMemberInfos", tsv(links), &e);
    db.add("ArtDefine_UnitMemberInfos", tsv(members), &e);
    db.add("Eras", tsv({{"Type", "ArtPrefix"}, {"ERA_ANCIENT", "ANCIENT"}}), &e);
    db.add("Civilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("MinorCivilizations", tsv({{"Type", "ArtStyleType", "ArtStyleSuffix"}}), &e);
    db.add("PlayerColors", tsv({{"Type", "SecondaryColor"}}), &e);
    db.add("Colors", tsv({{"Type", "Red", "Green", "Blue", "Alpha"}}), &e);
}

C5R_TEST(the_landships_member_passes_the_controllers_precheck) {
    Install in;
    c5m::TsvTables db;
    tankTables(db);
    c5r::units::ArtResolver resolver;
    CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    c5r::units::UnitArt art;
    CHECK_UNIT(resolver.resolve("ART_DEF_UNIT_WW1_TANK", art), c5r::units::UnitCode::Ok);
    CHECK_EQ(art.members.size(), static_cast<size_t>(1));
    // the member's machine names the aim-at-city graph in a state (the case is about that file), and the file reads
    LogicCache cache(*in.files);
    const BoundMachine* bm = nullptr;
    CHECK(!art.members[0].files.state_machines.empty());
    if (art.members[0].files.state_machines.empty()) return;
    CHECK(cache.machine(art.members[0].files.state_machines[0].name, bm).ok());
    size_t aimStates = 0;
    if (bm)
        for (const auto& s : bm->fsm.states)
            if (logicName(s.asset) == "aim_attack_city_to_run.dge") ++aimStates;
    std::printf("%s: %zu state(s) play aim_attack_city_to_run.dge\n",
                art.members[0].files.state_machines[0].name.c_str(), aimStates);
    CHECK(aimStates >= 1);
    const c5m::DagFile* g = nullptr;
    CHECK(cache.graph("aim_attack_city_to_run.dge", g).ok());
    ResolverArtSource src(resolver);
    ClipGraphFactory graphs(c5r::units::clipLoaderFromProvider(*in.files, &in.strings));
    Controller c;
    ControllerOptions opt;
    opt.strings = &in.strings;
    c.open(*in.files, src, graphs, opt);
    const AnimStatus st = c.checkArt(art);
    std::printf("checkArt ART_DEF_UNIT_WW1_TANK: %s %s\n", name(st.code), st.text.c_str());
    CHECK(st.ok());
    // off: the refusal before 5101, as 4779's B7H logged it
    ClipGraphFactory graphsOff(c5r::units::clipLoaderFromProvider(*in.files, &in.strings));
    graphsOff.options.hint7_truncate = false;
    Controller cOff;
    cOff.open(*in.files, src, graphsOff, opt);
    const AnimStatus stOff = cOff.checkArt(art);
    std::printf("checkArt ART_DEF_UNIT_WW1_TANK, hint7_truncate off: %s %s\n", name(stOff.code), stOff.text.c_str());
    CHECK(stOff.code == AnimCode::BadLogicFile);
    CHECK(stOff.text.find("aim_attack_city_to_run.dge: node 16 (Scalar Function3, TypeMarker_NodeDataScalarCallback): "
                          "hint 7 value outside paths 0-8") != std::string::npos);
}

// Every art row that plays one of the two graphs: on main each was refused when a figure entered that state (the
// controller binds a state's graph at its entry), i.e. at its first attack on a city; with the switch on each passes
// the pre-check.
C5R_TEST(every_member_playing_the_two_graphs_passes_the_precheck) {
    Install in;
    c5m::TsvTables db;
    tankTables(db);
    c5r::units::ArtResolver resolver;
    CHECK_UNIT(resolver.open(db, *in.files), c5r::units::UnitCode::Ok);
    ResolverArtSource src(resolver);
    ControllerOptions opt;
    opt.strings = &in.strings;
    ClipGraphFactory on(c5r::units::clipLoaderFromProvider(*in.files, &in.strings));
    ClipGraphFactory off(c5r::units::clipLoaderFromProvider(*in.files, &in.strings));
    off.options.hint7_truncate = false;
    Controller cOn, cOff;
    cOn.open(*in.files, src, on, opt);
    cOff.open(*in.files, src, off, opt);
    for (const Row& r : kRows) {
        c5r::units::UnitArt art;
        const c5r::units::UnitStatus rs = resolver.resolve(r.art, art);
        std::printf("%s (%s): resolve %s\n", r.art, r.model, rs.str().c_str());
        CHECK_UNIT(rs, c5r::units::UnitCode::Ok);
        if (!rs.ok()) continue;
        CHECK(!art.members.empty() && !art.members[0].files.state_machines.empty() &&
              logicName(art.members[0].files.state_machines[0].name) == r.machine);
        const AnimStatus son = cOn.checkArt(art);
        const AnimStatus soff = cOff.checkArt(art);
        std::printf("  on: %s %s\n  off: %s %s\n", name(son.code), son.text.c_str(), name(soff.code), soff.text.c_str());
        CHECK(son.ok());
        CHECK(soff.code == AnimCode::BadLogicFile &&
              soff.text.find(std::string(r.dge) + ": node 16 (Scalar Function3, TypeMarker_NodeDataScalarCallback): "
                             "hint 7 value outside paths 0-8") != std::string::npos);
    }
}

C5R_TEST(vps_edited_aim_graph_binds) {
    Install in;
    LogicCache cache(*in.files);
    const c5m::DagFile* g = nullptr;
    const AnimStatus rd = cache.graph("edited_aim_ms_attack_city_to_run.dge", g);
    if (rd.code == AnimCode::GraphNotFound) c5r::test::skip("edited_aim_ms_attack_city_to_run.dge not in the install or VP");
    CHECK(rd.ok());
    if (!g || g->dags.empty()) return;
    // every source ec bound to a clip of one second (the check under test is the hint 7 one, not the clips)
    EcMap m;
    for (int32_t ec : g->dags[0].source_ecs) {
        m.ecs.push_back(ec);
        m.clips.push_back("clip" + std::to_string(ec) + ".gr2");
        m.durations.push_back(1.0f);
    }
    std::unique_ptr<GraphInstance> inst;
    const AnimStatus st = bindGraph(*g, m, "edited_aim_ms_attack_city_to_run.dge", inst);
    std::printf("bind edited_aim_ms_attack_city_to_run.dge: %s %s\n", name(st.code), st.text.c_str());
    CHECK(st.ok());
    GraphOptions off;
    off.hint7_truncate = false;
    CHECK(bindGraph(*g, m, "edited_aim_ms_attack_city_to_run.dge", off, inst).code == AnimCode::BadLogicFile);
}

}  // namespace

C5R_TEST_MAIN
