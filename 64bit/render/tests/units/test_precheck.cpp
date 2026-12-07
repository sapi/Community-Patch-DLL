// test_precheck.cpp - the unit module's pre-check (issue 4352; unit-renderer.md 7): every unit type of the database
// with every style and era through L0, L1 and the clip binding (pose.h's bindAll), one entry per reachable art row,
// with the named status of each failing type. Install-backed (C5R_GAME_DIR, C5R_EXE) with the fixture's database.
#include <cstdio>
#include <fstream>
#include <map>
#include <utility>

#include "c5r/units/pose.h"
#include "units_fixture.h"

using namespace c5r::units;

namespace {

C5R_TEST(precheck_per_type) {
    units_test::InstallFixture fx;
    UnitRenderer r;
    CHECK_OK(r.open(nullptr, fx.gf, fx.db, fx.exe));
    std::vector<UnitTypeStatus> out;
    CHECK_OK(r.precheck(out));
    std::map<std::string, UnitTypeStatus> by;
    for (auto& e : out) {
        CHECK(by.count(e.unit_type) == 0);   // one reachable row per type in this database
        by[e.unit_type] = e;
        std::printf("precheck %s %s %s\n", e.unit_type.c_str(), e.art_row.c_str(), e.status.str().c_str());
    }
    CHECK_EQ(out.size(), static_cast<size_t>(5));
    CHECK_UNIT(by["UNIT_WARRIOR"].status, UnitCode::Ok);   // the real clips bind (pose.h)
    CHECK_EQ(by["UNIT_WARRIOR"].art_row, std::string("ART_DEF_UNIT__WARRIOR"));
    CHECK_UNIT(by["UNIT_TRIREME"].status, UnitCode::Ok);
    CHECK_UNIT(by["UNIT_BADMODEL"].status, UnitCode::ModelNotFound);
    CHECK_UNIT(by["UNIT_NOMEMBERS"].status, UnitCode::NoMembers);
    CHECK_UNIT(by["UNIT_NOART"].status, UnitCode::NoArtRow);
    for (size_t i = 1; i < out.size(); ++i) CHECK(out[i - 1].unit_type <= out[i].unit_type);
}

// A pose source whose clip check fails: the pre-check reports it per type.
class FailingClips : public PoseSource {
public:
    UnitStatus rows(const PoseRequest&, Float4*) override { return UnitStatus::fail(UnitCode::ClipNotFound, "x"); }
    UnitStatus checkClips(const MemberArt& m, const UnitModel&) override {
        return UnitStatus::fail(UnitCode::CurveUnsupported, "format 13 in " + m.member);
    }
};

C5R_TEST(precheck_clip_failures) {
    units_test::InstallFixture fx;
    UnitRenderer r;
    CHECK_OK(r.open(nullptr, fx.gf, fx.db, fx.exe));
    FailingClips fc;
    r.setPoseSource(&fc);
    std::vector<UnitTypeStatus> out;
    CHECK_OK(r.precheck(out));
    for (auto& e : out)
        if (e.unit_type == "UNIT_WARRIOR" || e.unit_type == "UNIT_TRIREME") CHECK_UNIT(e.status, UnitCode::CurveUnsupported);
    UnitRenderer closed;
    CHECK_ERR(closed.precheck(out), c5r::Err::NotFound);
    CHECK(out.empty());
}


// Issue 4460 (epic 0375; MC ruling 2026-11-16): a clip the art file names but no package ships is the warning
// ClipMissingInInstall on an Ok row (the stock Assyrian siege tower: its .fxsxml names U_Assyrian_Siege_Tower_Charge_Attack.gr2,
// which the game does not ship); a file that is a real fault (a .fxsxml no package ships, UNIT_BADMODEL) stays a failure.
C5R_TEST(precheck_clip_missing_in_install_is_a_warning) {
    units_test::InstallFixture fx;
    c5m::Error e;
    fx.db.add("Units", units_test::tsv({{"Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
                            {"UNIT_ASSYRIAN_SIEGE_TOWER", "ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER", "0", "0"},
                            {"UNIT_BADMODEL", "ART_DEF_UNIT_BADMODEL", "0", "0"}}),
              &e);
    fx.db.add("ArtDefine_UnitInfos", units_test::tsv({{"Type", "Formation", "DamageStates"},
                                          {"ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER", "\\N", "3"},
                                          {"ART_DEF_UNIT_BADMODEL", "\\N", "1"}}),
              &e);
    fx.db.add("ArtDefine_UnitInfoMemberInfos",
              units_test::tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
                   {"ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER", "ART_DEF_UNIT_MEMBER_U_ASSYRIAN_SIEGE_TOWER", "1"},
                   {"ART_DEF_UNIT_BADMODEL", "ART_DEF_UNIT_MEMBER_BADMODEL", "1"}}),
              &e);
    fx.db.add("ArtDefine_UnitMemberInfos",
              units_test::tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
                   {"ART_DEF_UNIT_MEMBER_U_ASSYRIAN_SIEGE_TOWER", "0.10000000149011612", "\\N", "", "U_Assyrian_Siege_Tower.fxsxml", "WOOD"},
                   {"ART_DEF_UNIT_MEMBER_BADMODEL", "0.1", "\\N", "", "Assets/Units/None/No_Such_Unit_4352.fxsxml", ""}}),
              &e);
    UnitRenderer r;
    CHECK_OK(r.open(nullptr, fx.gf, fx.db, fx.exe));
    std::vector<UnitTypeStatus> out;
    CHECK_OK(r.precheck(out));
    std::map<std::string, UnitTypeStatus> by;
    for (auto& s : out) {
        by[s.unit_type] = s;
        std::printf("precheck %s %s %s warnings %zu\n", s.unit_type.c_str(), s.art_row.c_str(), s.status.str().c_str(),
                    s.status.warnings.size());
        for (auto& w : s.status.warnings) std::printf("  warning %s\n", w.c_str());
    }
    CHECK_EQ(out.size(), static_cast<size_t>(2));
    const UnitTypeStatus& st = by["UNIT_ASSYRIAN_SIEGE_TOWER"];
    CHECK_UNIT(st.status, UnitCode::Ok);   // drawn: the clips that exist bind
    CHECK_EQ(st.art_row, std::string("ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER"));
    size_t clipWarnings = 0;
    for (auto& w : st.status.warnings)
        if (w.find("ClipMissingInInstall: ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER: member ART_DEF_UNIT_MEMBER_U_ASSYRIAN_SIEGE_TOWER: "
                   "animation file ") == 0 && w.find("Charge_Attack") != std::string::npos)
            ++clipWarnings;
    CHECK_EQ(clipWarnings, static_cast<size_t>(1));
    CHECK_UNIT(by["UNIT_BADMODEL"].status, UnitCode::ModelNotFound);   // a real fault stays one
    CHECK(by["UNIT_BADMODEL"].status.warnings.empty());
}

// Ticket 5215 (D377, the owner 2026-12-04): a clip the pose step cannot decode is dropped, not a failure: the clip check's
// warnings come back on an Ok row, each with the art row and the member put after its kind, for the server's LOUD line.
class DroppingClips : public PoseSource {
public:
    UnitStatus rows(const PoseRequest&, Float4*) override { return UnitStatus::fail(UnitCode::ClipNotFound, "x"); }
    UnitStatus checkClips(const MemberArt&, const UnitModel&) override {
        UnitStatus s;
        s.warnings.push_back("ClipUndecodable: clip X_Attack.gr2 (ec 1100): CurveUnsupported: format 23; dropped");
        return s;
    }
};

C5R_TEST(precheck_dropped_clip_is_a_warning) {
    units_test::InstallFixture fx;
    UnitRenderer r;
    CHECK_OK(r.open(nullptr, fx.gf, fx.db, fx.exe));
    DroppingClips dc;
    r.setPoseSource(&dc);
    std::vector<UnitTypeStatus> out;
    CHECK_OK(r.precheck(out));
    std::map<std::string, UnitTypeStatus> by;
    for (auto& s : out) by[s.unit_type] = s;
    const UnitTypeStatus& w = by["UNIT_WARRIOR"];
    CHECK_UNIT(w.status, UnitCode::Ok);
    CHECK_EQ(w.status.warnings.size(), static_cast<size_t>(3));   // one per member (V2, the warrior, V4)
    for (const std::string& s : w.status.warnings) {
        std::printf("  warning %s\n", s.c_str());
        CHECK(s.rfind("ClipUndecodable: ART_DEF_UNIT__WARRIOR: member ART_DEF_UNIT_MEMBER_WARRIOR", 0) == 0);
        CHECK(s.find(": clip X_Attack.gr2 (ec 1100): CurveUnsupported: format 23; dropped") != std::string::npos);
    }
    CHECK_UNIT(by["UNIT_TRIREME"].status, UnitCode::Ok);
    CHECK_UNIT(by["UNIT_BADMODEL"].status, UnitCode::ModelNotFound);   // a model it cannot read still fails
    CHECK(by["UNIT_BADMODEL"].status.warnings.empty());
}

// The module's own pose step over the install's real warrior art, with one clip file made undecodable as it is read (every
// curve set to format 19, no Granny format): the warrior row stays Ok with a ClipUndecodable warning per member using it;
// with the idle clip made undecodable instead, the row fails (the idle is the fallback of every dropped clip).
class LoaderPose : public ModulePose {
public:
    explicit LoaderPose(ClipFileLoader l) : ModulePose(std::move(l)) {}
    UnitStatus checkClips(const MemberArt& m, const UnitModel& model) override { return bindAll(m, model); }
};

ClipFileLoader corrupting(ClipFileLoader inner, std::string target) {
    return [inner, target](const std::string& name, c5m::FileInfo& out, bool& missing, std::string& why) {
        if (!inner(name, out, missing, why)) return false;
        if (name == target)
            for (c5m::TrackGroup& g : out.track_groups)
                for (c5m::TransformTrack& t : g.transform_tracks) {
                    t.position.format = 19;
                    t.orientation.format = 19;
                    t.scale_shear.format = 19;
                }
        return true;
    };
}

void warriorClips(UnitRenderer& r, std::string& idle, std::string& other) {
    UnitArt art;
    CHECK(r.art().resolve("ART_DEF_UNIT__WARRIOR", art).ok());
    for (const MemberArt& m : art.members)
        for (const c5m::ResolvedAnimation& a : m.files.animations) {
            if (!a.file.found) continue;
            bool isIdle = false, isFort = false;
            for (int e : a.ec) {
                isIdle = isIdle || e == 1000;
                isFort = isFort || e == 1520;
            }
            if (isIdle && idle.empty()) idle = c5m::basename_lower(a.file.name);
            if (!isIdle && !isFort && other.empty()) other = c5m::basename_lower(a.file.name);
        }
}

C5R_TEST(precheck_undecodable_real_clip_is_dropped) {
    units_test::InstallFixture fx;
    GameFilesProvider prov(fx.gf);
    c5m::StringDatabase strings;
    CHECK(loadStringDatabases(fx.gf.names(), prov, strings).ok());
    std::string idle, other;
    {
        UnitRenderer probe;
        CHECK_OK(probe.open(nullptr, fx.gf, fx.db, fx.exe));
        warriorClips(probe, idle, other);
    }
    std::printf("warrior idle %s, dropped %s\n", idle.c_str(), other.c_str());
    CHECK(!idle.empty() && !other.empty());
    for (int pass = 0; pass < 2; ++pass) {
        const std::string target = pass == 0 ? other : idle;
        UnitRenderer r;
        CHECK_OK(r.open(nullptr, fx.gf, fx.db, fx.exe));
        LoaderPose lp(corrupting(clipLoaderFromProvider(prov, &strings), target));
        r.setPoseSource(&lp);
        std::vector<UnitTypeStatus> out;
        CHECK_OK(r.precheck(out));
        std::map<std::string, UnitTypeStatus> by;
        for (auto& s : out) by[s.unit_type] = s;
        const UnitTypeStatus& w = by["UNIT_WARRIOR"];
        std::printf("pass %d: %s, %zu warnings\n", pass, w.status.str().c_str(), w.status.warnings.size());
        for (const std::string& s : w.status.warnings) std::printf("  warning %s\n", s.c_str());
        if (pass == 0) {
            CHECK_UNIT(w.status, UnitCode::Ok);
            size_t n = 0;
            for (const std::string& s : w.status.warnings) {
                CHECK(s.rfind("ClipUndecodable: ART_DEF_UNIT__WARRIOR: member ART_DEF_UNIT_MEMBER_WARRIOR", 0) == 0);
                if (c5m::ascii_lower(s).find(other) != std::string::npos && s.find("UnsupportedFormat") != std::string::npos)
                    ++n;
            }
            CHECK(n >= 1);
            CHECK(n == w.status.warnings.size());
        } else {
            CHECK_UNIT(w.status, UnitCode::CurveUnsupported);
            CHECK(w.status.text.find("the idle clip (ec 1000)") != std::string::npos);
            CHECK(w.status.text.find("ART_DEF_UNIT__WARRIOR: member ART_DEF_UNIT_MEMBER_WARRIOR") == 0);
        }
        CHECK_UNIT(by["UNIT_TRIREME"].status, UnitCode::Ok);
        CHECK_UNIT(by["UNIT_BADMODEL"].status, UnitCode::ModelNotFound);
    }
}

// Ticket 5261 (fork #63): a mod unit's .fxsxml with a <TimedTrigger> that has no file attribute (the player's
// hydra.fxsxml, line 36) failed the whole model (BadModel) and the server ended the game. Now the entry is skipped: the
// row is Ok with one FxsEntryWithoutFile warning naming the art row, the member, the file and the line. An <Animation>
// without a file still fails the row (BadModel). The two .fxsxml files are made at test time in a loose root under
// C5R_WORK from the install's warrior .fxsxml with one line added (nothing of the game's files is in the repository).
std::string insertBeforeAssetEnd(const std::string& text, const std::string& line, int& lineNo) {
    const size_t at = text.rfind("</Asset>");
    if (at == std::string::npos) return std::string();
    lineNo = 1;
    for (size_t i = 0; i < at; ++i) lineNo += text[i] == '\n';
    std::string out = text.substr(0, at) + line;
    if (at > 0 && text[at - 1] != '\n') {   // "</Asset>" not at a line start: the new line starts one line later
        out = text.substr(0, at) + "\n" + line;
        ++lineNo;
    }
    return out + "\n" + text.substr(at);
}

C5R_TEST(precheck_fxsxml_entry_without_file_is_a_warning) {
    const std::string game = c5r::test::gameDir();
    const std::string exe = c5r::test::exePath();
    // the install's warrior .fxsxml, read through the units' own provider
    std::string warriorModel, warriorText;
    {
        units_test::InstallFixture fx;
        UnitRenderer probe;
        CHECK_OK(probe.open(nullptr, fx.gf, fx.db, fx.exe));
        UnitArt art;
        CHECK(probe.art().resolve("ART_DEF_UNIT__WARRIOR", art).ok());
        for (const MemberArt& m : art.members)
            if (m.member == "ART_DEF_UNIT_MEMBER_WARRIOR") warriorModel = m.model;
        GameFilesProvider prov(fx.gf);
        c5m::Bytes b;
        CHECK(prov.read(c5m::basename_lower(warriorModel), b, nullptr));
        warriorText.assign(b.begin(), b.end());
    }
    CHECK(!warriorText.empty());
    int triggerLine = 0, animLine = 0;
    const std::string hydra = insertBeforeAssetEnd(warriorText, "\t<TimedTrigger state=\"3\"/>", triggerLine);
    const std::string noAnim = insertBeforeAssetEnd(warriorText, "\t<Animation ec=\"1000\"/>", animLine);
    CHECK(!hydra.empty() && !noAnim.empty() && triggerLine > 1);
    const std::string root = c5r::test::workDir() + "\\precheck_5261";
    CreateDirectoryW(c5r::gamefs::fromUtf8(root).c_str(), nullptr);
    {
        std::ofstream f(c5r::gamefs::fromUtf8(root + "\\Hydra_5261.fxsxml").c_str(), std::ios::binary | std::ios::trunc);
        f << hydra;
        std::ofstream g(c5r::gamefs::fromUtf8(root + "\\Hydra_5261_NoAnimFile.fxsxml").c_str(), std::ios::binary | std::ios::trunc);
        g << noAnim;
    }
    c5r::gamefs::GameFiles gf;
    c5r::gamefs::GameFiles::Options o;
    o.extraLooseRoots.push_back(c5r::gamefs::fromUtf8(root));
    CHECK_OK(gf.open(c5r::gamefs::fromUtf8(game), o));
    c5m::TsvTables db;
    units_test::addTables(db);
    c5m::Error e;
    db.add("Units", units_test::tsv({{"Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
                                     {"UNIT_FW_HYDRA", "ART_DEF_UNIT_FW_HYDRA", "0", "0"},
                                     {"UNIT_HYDRA_NOANIMFILE", "ART_DEF_UNIT_HYDRA_NOANIMFILE", "0", "0"}}),
           &e);
    db.add("ArtDefine_UnitInfos", units_test::tsv({{"Type", "Formation", "DamageStates"},
                                                   {"ART_DEF_UNIT_FW_HYDRA", "\\N", "1"},
                                                   {"ART_DEF_UNIT_HYDRA_NOANIMFILE", "\\N", "1"}}),
           &e);
    db.add("ArtDefine_UnitInfoMemberInfos",
           units_test::tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
                            {"ART_DEF_UNIT_FW_HYDRA", "ART_DEF_UNIT_MEMBER_FW_HYDRA", "1"},
                            {"ART_DEF_UNIT_HYDRA_NOANIMFILE", "ART_DEF_UNIT_MEMBER_HYDRA_NOANIMFILE", "1"}}),
           &e);
    db.add("ArtDefine_UnitMemberInfos",
           units_test::tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
                            {"ART_DEF_UNIT_MEMBER_FW_HYDRA", "0.14000000059604645", "\\N", "", "Art/Units/Hydra/Hydra_5261.fxsxml", "CLOTH"},
                            {"ART_DEF_UNIT_MEMBER_HYDRA_NOANIMFILE", "0.14000000059604645", "\\N", "", "Hydra_5261_NoAnimFile.fxsxml", "CLOTH"}}),
           &e);
    UnitRenderer r;
    CHECK_OK(r.open(nullptr, gf, db, c5r::gamefs::fromUtf8(exe)));
    std::vector<UnitTypeStatus> out;
    CHECK_OK(r.precheck(out));
    std::map<std::string, UnitTypeStatus> by;
    for (auto& s : out) {
        by[s.unit_type] = s;
        std::printf("precheck %s %s %s warnings %zu\n", s.unit_type.c_str(), s.art_row.c_str(), s.status.str().c_str(),
                    s.status.warnings.size());
        for (auto& w : s.status.warnings) std::printf("  warning %s\n", w.c_str());
    }
    CHECK_EQ(out.size(), static_cast<size_t>(2));
    const UnitTypeStatus& h = by["UNIT_FW_HYDRA"];
    CHECK_UNIT(h.status, UnitCode::Ok);   // drawn, as the stock game draws it
    size_t skipped = 0;
    const std::string line = "line " + std::to_string(triggerLine) + ": <TimedTrigger> without a file attribute";
    for (const std::string& w : h.status.warnings)
        if (w.rfind("FxsEntryWithoutFile: ART_DEF_UNIT_FW_HYDRA: member ART_DEF_UNIT_MEMBER_FW_HYDRA: hydra_5261.fxsxml (", 0) == 0 &&
            w.find("precheck_5261") != std::string::npos && w.find(line) != std::string::npos &&
            w.find("the entry is skipped (the unit is drawn)") != std::string::npos)
            ++skipped;
    CHECK_EQ(skipped, static_cast<size_t>(1));
    const UnitTypeStatus& n = by["UNIT_HYDRA_NOANIMFILE"];
    CHECK_UNIT(n.status, UnitCode::BadModel);   // an animation without a file still fails the row (D118)
    CHECK(n.status.text.find("line " + std::to_string(animLine) + ": <Animation> without a file attribute") != std::string::npos);
    CHECK(n.status.warnings.empty());
}

}  // namespace

C5R_TEST_MAIN
