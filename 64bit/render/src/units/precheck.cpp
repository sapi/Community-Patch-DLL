// precheck.cpp - the unit module's pre-check: every unit type of the database, with every art style suffix and every
// era present, through L0 (art row, members, files), L1 (models, repacks, textures) and the clip check of the pose
// step, without drawing (epic 0041, issue 4352; unit-renderer.md 7; MC #1845 decision 7: every art row the game can
// reach). U6 calls it at game start.
// Issue 4460 (epic 0375; MC ruling 2026-11-16, file granted to 0375): an animation file that the member's .fxsxml names
// but that the install (and the mods) do not ship is not a failure: it is the named warning "ClipMissingInInstall: ..."
// on a row that stays Ok (the unit is drawn), and the clip binding checks the clips that exist. VP's database reaches one
// such row (ART_DEF_UNIT_U_ASSYRIAN_SIEGE_TOWER: U_Assyrian_Siege_Tower_Charge_Attack.gr2 is shipped by no package), and
// failing it ended every game with render_units=1. A missing model, .fxsxml or anything else stays a failure (D125).
// Ticket 5215 (D377, the owner 2026-12-04): a clip whose file is shipped but cannot be read, decoded or bound is dropped
// by the clip check (pose.h's bindAll): the warning "ClipUndecodable: <art row>: member <m>: clip <file> (ec <ec>):
// <reason>; ..." on a row that stays Ok (the server logs it LOUD); the unit draws its idle clip in the dropped clip's
// place. The row still fails for a model it cannot read and for a member with no usable clip (no idle, the idle dropped,
// every clip dropped).
// Ticket 5261 (fork #63): a <TimedTrigger>, <DecisionTree>, <AnimGraph> or <Texture> of a member's .fxsxml without a usable
// file attribute is left out by the parser (c5models parse_fxsxml) and named here as the warning "FxsEntryWithoutFile:
// <art row>: member <m>: <fxsxml> (<origin>): line N: <Element> without a file attribute; the entry is skipped (the unit
// is drawn)" on a row that stays Ok; before 5261 it failed the row (BadModel) and the game ended. A <Mesh>, <Animation> or
// <StateMachine> without a file still fails the row.
#include "c5r/units/units.h"

#include <algorithm>
#include <set>

namespace c5r { namespace units {

Status UnitRenderer::precheck(std::vector<UnitTypeStatus>& out) {
    out.clear();
    if (!open_) return Status::fail(Err::NotFound, "unit renderer not opened");
    PoseSource* pose = pose_ ? pose_ : ownPose_.get();
    std::vector<std::string> eras = art_.eras();
    if (eras.empty()) eras.push_back(std::string());
    for (const std::string& type : art_.unit_types()) {
        std::set<std::string> seen;   // art rows, or failure texts, already recorded for this type
        for (const std::string& suffix : art_.style_suffixes())
            for (const std::string& era : eras) {
                UnitTypeStatus e;
                e.unit_type = type;
                e.art_style = suffix;
                e.era = era;
                e.status = art_.art_row(type, suffix, era, e.art_row);
                const std::string key = e.status.ok() ? e.art_row : "!" + e.status.str();
                if (!seen.insert(key).second) continue;
                if (e.status.ok()) {
                    UnitInput u;
                    u.unit_type = type;
                    u.art_row = e.art_row;
                    UnitArt art;
                    std::vector<const UnitModel*> models;
                    e.status = loadUnit(u, nullptr, art, models);
                    std::vector<std::string> missing;   // issue 4460: ClipMissingInInstall warnings of this row
                    for (size_t m = 0; e.status.ok() && m < art.members.size(); ++m) {
                        const MemberArt& ma = art.members[m];
                        // 5261: the .fxsxml's optional entries that the parser left out for want of a file
                        for (const c5m::FxsSkipped& k : ma.files.skipped)
                            missing.push_back("FxsEntryWithoutFile: " + e.art_row + ": member " + ma.member + ": " +
                                              c5m::basename_lower(ma.model) + " (" + ma.files.fxsxml.origin + "): " +
                                              k.text() + "; the entry is skipped (the unit is drawn)");
                        MemberArt shipped = ma;   // the member with the clips the install ships
                        shipped.files.animations.clear();
                        for (auto& a : ma.files.animations) {
                            if (a.file.found)
                                shipped.files.animations.push_back(a);
                            else
                                missing.push_back("ClipMissingInInstall: " + e.art_row + ": member " + ma.member +
                                                  ": animation file " + a.file.name +
                                                  " is named by the art file but shipped by no package (the unit is drawn)");
                        }
                        UnitStatus c = pose->checkClips(shipped, *models[m]);
                        if (!c.ok()) e.status = UnitStatus::fail(c.code, e.art_row + ": member " + ma.member + ": " + c.text);
                        // 5215: the clip check's warnings (ClipUndecodable: a dropped clip), the row and member after
                        // the kind, as ClipMissingInInstall's
                        for (const std::string& w : c.warnings) {
                            const size_t k = w.find(": ");
                            missing.push_back(k == std::string::npos
                                                  ? w + ": " + e.art_row + ": member " + ma.member
                                                  : w.substr(0, k) + ": " + e.art_row + ": member " + ma.member + ": " +
                                                        w.substr(k + 2));
                        }
                    }
                    if (e.status.ok())
                        e.status.warnings.insert(e.status.warnings.end(), missing.begin(), missing.end());
                }
                out.push_back(std::move(e));
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const UnitTypeStatus& a, const UnitTypeStatus& b) { return a.unit_type < b.unit_type; });
    return Status::Ok();
}

}}  // namespace c5r::units
