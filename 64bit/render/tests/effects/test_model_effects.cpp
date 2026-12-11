// test_model_effects.cpp - ticket 4791 (epic 0042 C4b E6, route S stage B): the model effects the server draws
// (c5r/effects/model_effects.h). Own code, GPL-3.0-or-later. The synthetic part pins the behaviour of the EXE read in
// R1 [C] and the four [I] readings behind their named constants (a capture settles them; START-REQUEST #31914 on 0136);
// the install part (C5R_GAME_DIR) checks the routing rule and the tread's material against the player's files.
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5models/effect_xml.h"
#include "c5r/effects/model_effects.h"
#include "c5r/effects/projectile_model.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/units/art.h"
#include "c5r/units/draw.h"
#include "testkit.h"

using namespace c5r::effects;

namespace {
bool approx(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
M4 at(float x, float y, float z) {
    M4 m;
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    return m;
}
ModelEffectStart startOf(uint32_t h, float duration, bool lasting = false) {
    ModelEffectStart s;
    s.handle = h;
    s.effect = "ART_DEF_VEFFECT_TANK_TREADS";
    s.world = at(1, 2, 3);
    s.duration = duration;
    s.lasting = lasting;
    return s;
}
}  // namespace

// ---------------------------------------------------------------------------------------------- [C] rules
C5R_TEST(positive_or_one) {
    CHECK(approx(fxPositiveOrOne(0.0f), 1.0f));
    CHECK(approx(fxPositiveOrOne(-2.0f), 1.0f));
    CHECK(approx(fxPositiveOrOne(4.67f), 4.67f));
    CHECK(approx(fxPositiveOrOne(40.0f), 40.0f));
}

C5R_TEST(scroll_uv_dead_zone_and_speed) {
    const float uv[2] = {0.25f, 0.75f};
    float o[2];
    const float still[4] = {0.5f, 0.5f, 1.0f, 1.0f};
    fxScrollUv(uv, still, 3.0f, o);
    CHECK(approx(o[0], 0.25f) && approx(o[1], 0.75f));
    const float dead[4] = {0.5f + 0.0019f, 0.5f - 0.0019f, 1.0f, 1.0f};   // inside the dead zone: no motion
    fxScrollUv(uv, dead, 3.0f, o);
    CHECK(approx(o[0], 0.25f) && approx(o[1], 0.75f));
    const float right[4] = {0.0f, 0.5f, 0.25f, 0.0f};   // direction x = -2 (0 - 0.5) = 1, speed 0.25
    fxScrollUv(uv, right, 2.0f, o);
    CHECK(approx(o[0], 0.75f) && approx(o[1], 0.75f));
    const float diag[4] = {1.0f, 1.0f, 1.0f, 0.5f};     // direction (-1, 1), speeds (1, 0.5)
    fxScrollUv(uv, diag, 1.0f, o);
    CHECK(approx(o[0], -0.75f) && approx(o[1], 1.25f));
}

C5R_TEST(layer_alpha_squares) {
    CHECK(approx(fxLayerAlpha(0.5f, 1.0f, 1.0f), 0.25f));
    CHECK(approx(fxLayerAlpha(1.0f, 0.5f, 0.5f), 0.0625f));
    CHECK(approx(fxLayerAlpha(0.0f, 1.0f, 1.0f), 0.0f));
}

C5R_TEST(instance_lifecycle) {
    ModelEffectSet set;
    CHECK(set.start(startOf(7, 0.7f)) == ModelEffectSet::Result::Started);
    CHECK_EQ(set.instances().size(), (size_t)1);
    CHECK(approx(set.instances().at(7).age, 0.0f) && approx(set.instances().at(7).end, 0.7f));
    CHECK_EQ(set.tick(0.5f), (size_t)0);
    CHECK(approx(set.instances().at(7).age, 0.5f));
    // a re-post on a live handle extends the end to age + duration and takes the new matrix
    ModelEffectStart again = startOf(7, 0.7f);
    again.world = at(9, 9, 9);
    CHECK(set.start(again) == ModelEffectSet::Result::Extended);
    CHECK(approx(set.instances().at(7).end, 1.2f) && approx(set.instances().at(7).world.m[12], 9.0f));
    CHECK(approx(set.instances().at(7).age, 0.5f));
    CHECK_EQ(set.tick(0.6f), (size_t)0);   // age 1.1 < 1.2
    CHECK_EQ(set.tick(0.2f), (size_t)1);   // age 1.3: gone
    CHECK(set.instances().empty());
    // move, stop, unknown handles
    CHECK(set.move(3, at(0, 0, 0)) == ModelEffectSet::Result::Unknown);
    CHECK(set.stop(3) == ModelEffectSet::Result::Unknown);
    CHECK(set.start(startOf(3, 0.0f, true)) == ModelEffectSet::Result::Started);
    CHECK_EQ(set.tick(10.0f), (size_t)0);   // lasting: alive past its end
    CHECK(set.move(3, at(4, 5, 6)) == ModelEffectSet::Result::Moved);
    CHECK(approx(set.instances().at(3).world.m[13], 5.0f));
    CHECK(set.stop(3) == ModelEffectSet::Result::Stopped);
    CHECK_EQ(set.instances().size(), (size_t)1);   // ends at the next tick
    CHECK_EQ(set.tick(0.01f), (size_t)1);
    // a negative duration counts as 0: the instance ends at its first tick
    CHECK(set.start(startOf(4, -1.0f)) == ModelEffectSet::Result::Started);
    CHECK(approx(set.instances().at(4).end, 0.0f));
    CHECK_EQ(set.tick(0.01f), (size_t)1);
    // a handle is free again after its instance ended
    CHECK(set.start(startOf(4, 1.0f)) == ModelEffectSet::Result::Started);
    CHECK(approx(set.instances().at(4).age, 0.0f));
}

C5R_TEST(routing_rule) {
    c5m::ResolvedEffect r;
    CHECK(!isModelOnlyEffect(r));   // nothing
    r.models.push_back(c5m::ResolvedFxModel());
    CHECK(isModelOnlyEffect(r));
    r.particles.push_back(c5m::ResolvedFxParticle());
    CHECK(!isModelOnlyEffect(r));   // mixed: stays stage A
    r.particles.clear();
    r.children.push_back(c5m::ResolvedFxChild());
    CHECK(!isModelOnlyEffect(r));   // a child the server would not start
}

C5R_TEST(map_slots_parameters_win) {
    FxMaterial m;
    m.textures = {{"BaseTextureMap0", "WW1_tank_DIFF"}, {"UVScrollingMap0", "FX_UV_LeftToRight_01"},
                  {"AlphaLookupMap0", "white_alpha"}, {"BaseTextureMap2", "Glow.dds"}, {"Unrelated", "x.dds"}};
    FxMapSlots s = fxMapSlots(m, {"ww1_tank_treads.dds"});
    CHECK(s.from_parameters);
    CHECK_EQ(s.file[0], std::string("ww1_tank_diff"));
    CHECK_EQ(s.file[1], std::string("fx_uv_lefttoright_01"));
    CHECK_EQ(s.file[2], std::string("white_alpha"));
    CHECK_EQ(s.file[6], std::string("glow.dds"));
    CHECK(s.file[3].empty() && s.file[7].empty() && s.file[14].empty());
    // no FXShaderTextures set: the .fxsxml list by role for layer 0 [I]
    FxMaterial none;
    FxMapSlots f = fxMapSlots(none, {"FX_UV_LeftToRight_01.dds", "WW1_tank_treads.dds", "white_alpha.dds"});
    CHECK(!f.from_parameters);
    CHECK_EQ(f.file[0], std::string("ww1_tank_treads.dds"));
    CHECK_EQ(f.file[1], std::string("fx_uv_lefttoright_01.dds"));
    CHECK_EQ(f.file[2], std::string("white_alpha.dds"));
    CHECK(f.file[3].empty());
}

// ---------------------------------------------------------------------------------------------- [I] readings
C5R_TEST(reading_a_times) {
    // measured [L] 2026-12-06 (#32161): on the tread (fScrollTime 1.0) both time values equal the age
    FxReadings m = kFxReadingsMeasured;   // a local copy: no constant-expression check (C4127 under /WX)
    int row = kFxPsTimeRow;
    CHECK(m.elapsed_is_age && m.second_is_age_over_scroll);
    CHECK_EQ(row, 4);
    FxTimes t = fxTimes(0.43336f, 1.0f);
    CHECK(approx(t.elapsed, 0.43336f) && approx(t.life, 0.43336f));
    t = fxTimes(2.0f, 4.0f);   // the EXE hands each draw age and age / fScrollTime [C]
    CHECK(approx(t.elapsed, 2.0f) && approx(t.life, 0.5f));
    t = fxTimes(2.0f, 0.0f);   // fScrollTime not above 0 -> 1.0
    CHECK(approx(t.elapsed, 2.0f) && approx(t.life, 2.0f));
    // the [I] of 2026-12-05 (overturned): the second value was fScrollTime
    t = fxTimes(0.43336f, 1.0f, kFxReadingsInferred);
    CHECK(approx(t.elapsed, 0.43336f) && approx(t.life, 1.0f));
    t = fxTimes(2.0f, 4.0f, kFxReadingsInferred);
    CHECK(approx(t.elapsed, 2.0f) && approx(t.life, 4.0f));
    CHECK(approx(fxAlphaLookupU(t), 0.5f));
    FxReadings other = kFxReadingsInferred;
    other.elapsed_is_age = false;
    t = fxTimes(2.0f, 4.0f, other);
    CHECK(approx(t.elapsed, 0.5f) && approx(t.life, 1.0f));
    FxTimes zero;
    zero.elapsed = 1.0f;
    zero.life = 0.0f;
    CHECK(approx(fxAlphaLookupU(zero), 0.0f));
    float rows[8];
    fxPsB1(fxTimes(0.25f, 2.0f), rows);
    CHECK(approx(rows[0], 0.25f) && approx(rows[4], 0.125f));
    CHECK(approx(rows[1], 0) && approx(rows[2], 0) && approx(rows[3], 0) && approx(rows[5], 0) && approx(rows[6], 0) &&
          approx(rows[7], 0));
}

C5R_TEST(reading_b_states) {
    D3D11_BLEND_DESC b = {};
    CHECK(fxBlendDesc(kFxAlphaModeOver, b));
    // measured [L] 2026-12-06 (#32161): ONE / SRC_ALPHA, ZERO / SRC_ALPHA, ADD, all channels
    CHECK(b.RenderTarget[0].BlendEnable == TRUE);
    CHECK(b.RenderTarget[0].SrcBlend == D3D11_BLEND_ONE && b.RenderTarget[0].DestBlend == D3D11_BLEND_SRC_ALPHA);
    CHECK(b.RenderTarget[0].SrcBlendAlpha == D3D11_BLEND_ZERO &&
          b.RenderTarget[0].DestBlendAlpha == D3D11_BLEND_SRC_ALPHA);
    CHECK(b.RenderTarget[0].BlendOp == D3D11_BLEND_OP_ADD && b.RenderTarget[0].BlendOpAlpha == D3D11_BLEND_OP_ADD);
    CHECK(b.RenderTarget[0].RenderTargetWriteMask == D3D11_COLOR_WRITE_ENABLE_ALL);
    CHECK(b.AlphaToCoverageEnable == FALSE && b.IndependentBlendEnable == FALSE);
    // the [I] of 2026-12-05 (overturned): premultiplied over
    CHECK(fxBlendDesc(kFxAlphaModeOver, b, kFxReadingsInferred));
    CHECK(b.RenderTarget[0].SrcBlend == D3D11_BLEND_ONE && b.RenderTarget[0].DestBlend == D3D11_BLEND_INV_SRC_ALPHA);
    D3D11_BLEND_DESC untouched = {};
    CHECK(!fxBlendDesc(3, untouched));   // a mode outside the census: refused
    CHECK(untouched.RenderTarget[0].BlendEnable == FALSE);
    D3D11_DEPTH_STENCIL_DESC d = {};
    CHECK(fxDepthDesc(kFxZMode4, d));
    // measured [L] (ZMode 4, the tread): LESS_EQUAL with depth writes, no stencil
    CHECK(d.DepthEnable == TRUE && d.DepthFunc == D3D11_COMPARISON_LESS_EQUAL &&
          d.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL && d.StencilEnable == FALSE);
    D3D11_DEPTH_STENCIL_DESC d7 = {};
    CHECK(fxDepthDesc(kFxZMode7, d7));   // ZMode 7: the same states [I]
    CHECK(d7.DepthEnable == TRUE && d7.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL);
    D3D11_DEPTH_STENCIL_DESC di = {};
    CHECK(fxDepthDesc(kFxZMode4, di, kFxReadingsInferred));   // the [I] (overturned): no depth write
    CHECK(di.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ZERO);
    D3D11_DEPTH_STENCIL_DESC d5 = {};
    CHECK(!fxDepthDesc(5, d5));
    D3D11_RASTERIZER_DESC rs = {};
    fxRasterDesc(rs);   // measured [L]: solid, back faces culled, front counter-clockwise, depth clip
    CHECK(rs.FillMode == D3D11_FILL_SOLID && rs.CullMode == D3D11_CULL_BACK && rs.FrontCounterClockwise == TRUE &&
          rs.DepthClipEnable == TRUE && rs.DepthBias == 0 && rs.ScissorEnable == FALSE);
    fxRasterDesc(rs, kFxReadingsInferred);   // the [I] (overturned): no culling
    CHECK(rs.CullMode == D3D11_CULL_NONE);
}

C5R_TEST(reading_c_samplers) {
    D3D11_SAMPLER_DESC s = {};
    fxSamplerDesc(s);
    CHECK(s.AddressU == D3D11_TEXTURE_ADDRESS_WRAP && s.AddressV == D3D11_TEXTURE_ADDRESS_WRAP &&
          s.AddressW == D3D11_TEXTURE_ADDRESS_WRAP);
    CHECK(s.Filter == D3D11_FILTER_MIN_MAG_MIP_LINEAR && s.MaxLOD > 1000.0f);
    FxReadings clamp;
    clamp.sampler_wrap = false;
    fxSamplerDesc(s, clamp);
    CHECK(s.AddressU == D3D11_TEXTURE_ADDRESS_CLAMP && s.AddressV == D3D11_TEXTURE_ADDRESS_CLAMP);
}

C5R_TEST(reading_d_transform_order) {
    ModelEffectInstance in;
    in.world = at(10, 20, 0);
    in.world.m[0] = 0; in.world.m[1] = 1; in.world.m[4] = -1; in.world.m[5] = 0;   // 90 degrees about z
    in.scale = 2;
    const M4 local = at(0, -1, 0);
    // scale x local x record: the local offset turns with the record
    V3 p = transformPoint(V3{0, 0, 0}, fxWorld(in, local, 1.0f));
    CHECK(approx(p.x, 11.0f) && approx(p.y, 20.0f) && approx(p.z, 0.0f));
    p = transformPoint(V3{1, 0, 0}, fxWorld(in, local, 1.5f));   // scale 2 x fScale 1.5 = 3
    CHECK(approx(p.x, 11.0f) && approx(p.y, 23.0f));
    FxReadings other;
    other.local_before_record = false;
    p = transformPoint(V3{0, 0, 0}, fxWorld(in, local, 1.0f, other));
    CHECK(approx(p.x, 10.0f) && approx(p.y, 19.0f));
    // the capture [L] 2026-12-06 (#32161): member scale 0.11 x the VisEffect's scale 1.01 in every basis row (0.1111),
    // and _TANK_TREADS' (0, -1, 0) turned by the record's rotation and NOT scaled: the two treads 1.0 unit apart
    ModelEffectInstance t;
    t.world = in.world;
    t.scale = 0.11f;
    M4 treads = at(0, -1, 0);
    treads.m[0] = treads.m[5] = treads.m[10] = 1.01f;
    M4 treads02;
    treads02.m[0] = treads02.m[5] = treads02.m[10] = 1.01f;
    const M4 w1 = fxWorld(t, treads, 1.0f), w2 = fxWorld(t, treads02, 1.0f);
    const float len = std::sqrt(w1.m[4] * w1.m[4] + w1.m[5] * w1.m[5] + w1.m[6] * w1.m[6]);
    CHECK(approx(len, 0.1111f, 1e-4f));
    const float dx = w1.m[12] - w2.m[12], dy = w1.m[13] - w2.m[13], dz = w1.m[14] - w2.m[14];
    CHECK(approx(std::sqrt(dx * dx + dy * dy + dz * dz), 1.0f, 1e-4f));
    CHECK(approx(dx, 1.0f) && approx(dy, 0.0f));   // (0, -1, 0) turned 90 degrees about z = (1, 0, 0)
}

// ---------------------------------------------------------------------------------------------- install
C5R_TEST(install_routing_and_tread_material) {
    const std::string dir = c5r::test::gameDir();
    c5r::gamefs::GameFiles gf;
    CHECK_OK(gf.open(c5r::gamefs::fromUtf8(dir)));
    c5r::units::GameFilesProvider files(gf);
    c5m::EffectLibrary lib;
    std::string err;
    CHECK(loadInstallEffects(gf, files, lib, err));
    const size_t models = lib.distinct(c5m::FxKind::Model);
    size_t animated = 0;
    for (const std::string& n : lib.names(c5m::FxKind::VisEffect))
        for (const c5m::FxModelRef& m : lib.vis_effect(n)->models)
            if (m.has_animation) ++animated;
    const std::vector<std::string> only = modelOnlyEffects(lib, files);
    std::printf("install: %zu model definitions, %zu animated model references, %zu model-only VisEffects\n", models,
                animated, only.size());
    CHECK(models > 0 && !only.empty());
    bool tread = false, tread2 = false;
    for (const std::string& n : only) {
        if (n == "ART_DEF_VEFFECT_TANK_TREADS") tread = true;
        if (n == "ART_DEF_VEFFECT_TANK_TREADS_02") tread2 = true;
    }
    CHECK(tread && tread2);
    // the tread's model: fScrollTime 1.0, fScale 1.0, one rigid FXShader material with the 3 maps of layer 0
    c5m::FxSubstitutions dirt;
    dirt.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
    c5m::ResolvedEffect r;
    c5m::Error e;
    CHECK(lib.resolve(files, "ART_DEF_VEFFECT_TANK_TREADS", dirt, r, &e));
    CHECK_EQ(r.models.size(), (size_t)1);
    if (r.models.size() != 1 || !r.models[0].def) return;
    CHECK(approx(fxPositiveOrOne(r.models[0].def->scroll_time), 1.0f));
    CHECK(approx(fxPositiveOrOne(r.models[0].def->scale), 1.0f));
    c5m::ResolvedArt art;
    CHECK(c5m::resolve_fxsxml(files, r.models[0].def->file, art, &e));
    CHECK(art.mesh.found);
    c5m::StringDatabase strings;
    CHECK(c5r::units::loadStringDatabases(gf.names(), files, strings).ok());
    c5m::Bytes gr2;
    std::string mesh = art.mesh.name;
    for (auto& c : mesh) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const size_t slash = mesh.find_last_of("/\\");
    if (slash != std::string::npos) mesh = mesh.substr(slash + 1);
    CHECK(files.read(mesh, gr2, nullptr));
    std::vector<FxMaterial> mats;
    std::string why;
    CHECK(fxMaterialParams(gr2.data(), gr2.size(), &strings, mats, &why));
    size_t fx = 0;
    for (const FxMaterial& m : mats) {
        if (m.shader_set != "FXShader") continue;
        ++fx;
        CHECK_EQ(m.alpha_mode, kFxAlphaModeOver);
        CHECK_EQ(m.z_mode, kFxZMode4);
        CHECK(m.time_params.size() >= 2 && m.time_params[0] == "ElapsedTime" && m.time_params[1] == "LifeTime");
        std::vector<std::string> list;
        for (const c5m::FileRef& t : art.textures) list.push_back(t.name);
        FxMapSlots s = fxMapSlots(m, list);
        CHECK(s.from_parameters);
        for (const auto& p : m.textures) std::printf("  tread parameter %s = %s\n", p.first.c_str(), p.second.c_str());
        for (int k = 0; k < 3; ++k) std::printf("  tread slot t%d = %s\n", k, s.file[k].c_str());
        CHECK(s.file[0].find("ww1_tank_diff") == 0);
        CHECK(s.file[1].find("fx_uv_lefttoright_01") == 0);
        CHECK(s.file[2].find("white_alpha") == 0);
    }
    CHECK_EQ(fx, (size_t)1);
    // every model-only VisEffect: its models' materials carry modes inside the census (printed for research)
    std::map<std::string, size_t> modes;
    for (const std::string& n : only) {
        c5m::ResolvedEffect ro;
        if (!lib.resolve(files, n, dirt, ro, &e)) continue;
        for (const c5m::ResolvedFxModel& m : ro.models) {
            c5m::ResolvedArt a;
            if (!m.def || !c5m::resolve_fxsxml(files, m.def->file, a, &e) || !a.mesh.found) {
                ++modes["(no mesh)"];
                continue;
            }
            std::string mn = a.mesh.name;
            for (auto& c : mn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const size_t sl = mn.find_last_of("/\\");
            if (sl != std::string::npos) mn = mn.substr(sl + 1);
            c5m::Bytes b;
            std::vector<FxMaterial> ms;
            if (!files.read(mn, b, nullptr) || !fxMaterialParams(b.data(), b.size(), &strings, ms, &why)) {
                ++modes["(unreadable)"];
                continue;
            }
            for (const FxMaterial& fm : ms)
                ++modes[fm.shader_set + " a" + std::to_string(fm.alpha_mode) + " z" + std::to_string(fm.z_mode)];
        }
    }
    for (const auto& kv : modes) std::printf("  model-only material %s: %zu\n", kv.first.c_str(), kv.second);
}

C5R_TEST_MAIN
