// c5r/effects/model_effects.h - ticket 4791 (epic 0042 C4b E6, route S stage B): the model effects the server draws
// itself. A VisEffect whose only parts are model effects (no particles, no children; the landship's tread shell is
// one) is resolved to its .fxsxml models; each record the trigger stream sends (start / move / stop) becomes an instance
// with an age; per draw the instance gives the FX pixel program its two times (PS b1 rows 0 and 1) and the material its
// 15 maps (5 layers x base, UV scroll map, alpha lookup). research/05-graphics-composition/effects-formats.md 17.
//
// Off by default (D255: server.cfg render_model_effects, default 0; off = main byte for byte). Nothing from the game
// is in this file or its .cpp (D83): the models, maps and programs are read from the player's install and EXE at run
// time; programs are named by SHA-256 digests only.
//
// The readings. Four behaviours of the EXE were not settled by the static read (STATE-4791.md, R1 items a-d); W254 took
// an inference for each ([I], kFxReadingsInferred, kept for the trace), and W255's capture of the landship's tread on
// oldpc (build 4390913, 2026-12-06, #32161 on 4791) measured them [L]. The defaults (kFxReadingsMeasured) are the
// measured values:
//   (a) times: the drawn pixel program reads its two time values from PS cb0 row 4 x and row 5 x (not b1). On the tread
//       both equal the effect's age: the first is the age, the second age / fScrollTime (fScrollTime 1.0 there; the [I]
//       "second = fScrollTime" is overturned). Which one the program calls ElapsedTime cannot be told on the tread.
//   (b) states: blend colour ONE + dest x SRC_ALPHA, alpha ZERO + dest x SRC_ALPHA (both ADD), write mask all; depth test
//       LESS_EQUAL WITH depth writes; CULL_BACK with front counter-clockwise (the [I] ONE / INV_SRC_ALPHA, no depth write
//       and no culling are overturned).
//   (c) samplers: one state for s0-s5, MIN_MAG_MIP_LINEAR, WRAP in u, v and w (confirmed).
//   (d) transform order (row vectors): world = scale(record scale x fScale) x the VisEffect's Transform (its scale and
//       translation) x the record's matrix (rotation and translation, no scale) (confirmed: the Transform's (0, -1, 0)
//       is turned by the record's rotation and not scaled by the record's scale).
#pragma once
#include <d3d11.h>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "c5models/effect_xml.h"
#include "c5models/gr2.h"
#include "c5r/effects/projectile.h"

namespace c5r { namespace effects {

// ---------------------------------------------------------------------------------------------- the readings
struct FxReadings {
    bool elapsed_is_age = true;             // (a) [L] the first time value = age; false: age / fScrollTime
    bool second_is_age_over_scroll = true;  // (a) [L] the second = age / fScrollTime; false: fScrollTime when the first
                                            //     is age, else 1 (the [I] of 2026-12-05)
    bool blend_one_src_alpha = true;        // (b) [L] ONE, SRC_ALPHA / ZERO, SRC_ALPHA; false: ONE, INV_SRC_ALPHA ([I])
    bool depth_test = true;                 // (b) [L] LESS_EQUAL
    bool depth_write = true;                // (b) [L] (false: the [I])
    bool cull_back_ccw = true;              // (b) [L] CULL_BACK, front counter-clockwise; false: no culling ([I])
    bool sampler_wrap = true;               // (c) [L] false: CLAMP
    bool local_before_record = true;        // (d) [L] false: scale x record x local
};
constexpr FxReadings kFxReadingsMeasured{};
// W254's inference of 2026-12-05, before the capture (the trace of what the measurement replaced).
constexpr FxReadings kFxReadingsInferred{true, false, false, true, false, false, true, true};

// The material modes the install's model-only FX materials carry (test install part, 2026-12-06 [C]: FXShader a8 with
// z4 or z7, FXShader_Skinned a8 with z0, z4 or z7: the ZMode does not follow rigid / skinned). Modes 8, 4 and 7 take the
// measured states (a8 z4 [L] on the tread; z7 takes the same states [I]); any other mode (z0 on 2 skinned materials, a0)
// is refused until a capture reads one (no guess).
constexpr int kFxAlphaModeOver = 8;
constexpr int kFxZMode4 = 4;
constexpr int kFxZMode7 = 7;
// The EXE's rule for fScrollTime and fScale [C]: not above 0 -> 1.0.
float fxPositiveOrOne(float v);

// ---------------------------------------------------------------------------------------------- times (PS cb0 rows 4-5)
// The drawn pixel program's constants are PS cb0 [L]: rows 0-3 the world matrix (the rows the rigid VS reads from its
// cb0, the same buffer), rows 4 and 5 the two time values (x; y, z and w 0); rows 6-7 unused.
constexpr int kFxPsTimeRow = 4;
struct FxTimes {
    float elapsed = 0;   // PS cb0 row 4 x
    float life = 1;      // PS cb0 row 5 x
};
FxTimes fxTimes(float age, float scroll_time, const FxReadings& r = kFxReadingsMeasured);
// The 2 time rows: (elapsed, 0, 0, 0), (life, 0, 0, 0) (written at PS cb0 rows 4 and 5; the name is from the [I] b1).
void fxPsB1(const FxTimes& t, float out[8]);

// ---------------------------------------------------------------------------------------------- the pixel program [C]
// The behaviour of one layer of the 5-layer FX pixel program W251 read statically (effects-formats.md 17; a reference
// for tests and research). The capture showed that the tread is drawn by a DIFFERENT, 2-layer program (17.8 [L]) whose
// code is not read: whether its layers follow these rules is [I]. The UV scroll map's texel (r, g, b, a) at the mesh uv gives a direction
// (-2 (r - 0.5), 2 (g - 0.5)), each component 0 within kFxScrollDeadZone of 0.5, times the speed (b, a) and ElapsedTime,
// added to uv.
constexpr float kFxScrollDeadZone = 0.002f;
void fxScrollUv(const float uv[2], const float scroll_texel[4], float elapsed, float out_uv[2]);
// The u at which the alpha lookup's red channel is read: ElapsedTime / LifeTime (LifeTime 0 -> 0).
float fxAlphaLookupU(const FxTimes& t);
// A layer's alpha: base.a^2 x lookup.r(at fxAlphaLookupU)^2 x lookup.a(at the mesh uv)^2.
float fxLayerAlpha(float base_a, float lookup_r_at_time, float lookup_a_at_uv);

// ---------------------------------------------------------------------------------------------- D3D11 states
// From the material's modes under the readings. False (out untouched) for a mode outside the census.
bool fxBlendDesc(int alpha_mode, D3D11_BLEND_DESC& out, const FxReadings& r = kFxReadingsMeasured);
bool fxDepthDesc(int z_mode, D3D11_DEPTH_STENCIL_DESC& out, const FxReadings& r = kFxReadingsMeasured);
void fxRasterDesc(D3D11_RASTERIZER_DESC& out, const FxReadings& r = kFxReadingsMeasured);
void fxSamplerDesc(D3D11_SAMPLER_DESC& out, const FxReadings& r = kFxReadingsMeasured);

// ---------------------------------------------------------------------------------------------- the material
constexpr int kFxLayers = 5;
constexpr int kFxMaps = 15;   // t0-t14 = layer k: 3k base, 3k + 1 UV scroll map, 3k + 2 alpha lookup
// One material of an FX .gr2 as its ExtendedData (FireGrafixMaterial) gives it [C].
struct FxMaterial {
    std::string shader_set;               // "FXShader", "FXShader_Skinned", ... ("" when not written)
    int alpha_mode = -1, z_mode = -1, alpha_ref = -1;
    std::vector<std::pair<std::string, std::string>> textures;   // FXShaderTextures: (parameter name, file name)
    std::vector<std::string> time_params;                        // FXShaderMaxData: parameter names in register order
};
// Per material in the file's Materials order. False (why set) when the .gr2 does not load.
bool fxMaterialParams(const uint8_t* data, size_t size, const c5m::StringDatabase* strings,
                      std::vector<FxMaterial>& out, std::string* why);
struct FxMapSlots {
    std::string file[kFxMaps];   // lower-case file names, "" = unbound (the layer adds nothing [C])
    bool from_parameters = false;
};
// The maps by register: the material's FXShaderTextures parameters (BaseTextureMap<k>, UVScrollingMap<k>,
// AlphaLookupMap<k>) win, as for units (unit-renderer.md 10.8). A material without that set takes the .fxsxml's
// texture list for layer 0 by role [I]: a name with "_uv_" = the scroll map, one with "alpha" = the lookup, the first
// other = the base.
FxMapSlots fxMapSlots(const FxMaterial& m, const std::vector<std::string>& fxsxml_textures);

// ---------------------------------------------------------------------------------------------- routing
// Stage B takes a VisEffect only when the server draws all of it: at least one model, no particles, no children.
bool isModelOnlyEffect(const c5m::ResolvedEffect& r);
// The model-only VisEffects of a library (resolved with DIRT / DIRT / "" for the variables), sorted.
std::vector<std::string> modelOnlyEffects(const c5m::EffectLibrary& lib, c5m::FileProvider& files);

// ---------------------------------------------------------------------------------------------- instances
// What the trigger stream sends for one VisEffect (EffectStart / Move / Stop, by handle).
struct ModelEffectStart {
    uint32_t handle = 0;
    std::string effect;
    M4 world;               // the record's matrix (position and orientation)
    float scale = 1;        // the VisEffect's scale times the reference's
    float duration = 0;     // seconds (4786's rule; at least 0)
    bool lasting = false;   // alive regardless of the duration until stopped
    float scroll_time = 1;  // the model definition's fScrollTime (fxPositiveOrOne)
};
struct ModelEffectInstance {
    uint32_t handle = 0;
    std::string effect;
    M4 world;
    float scale = 1;
    float age = 0;          // seconds since the start (+= dt each tick)
    float end = 0;          // alive while lasting or end > age
    bool lasting = false;
    float scroll_time = 1;
};
// The EXE's instance rules [C]: age 0 at the start; a start on a live handle (a re-post) extends end to age + duration
// and takes the new matrix; alive while lasting or end above age. A stop ends lasting and the instance at the next tick.
class ModelEffectSet {
public:
    enum class Result { Started, Extended, Moved, Stopped, Unknown };
    Result start(const ModelEffectStart& s);
    Result move(uint32_t handle, const M4& world);
    Result stop(uint32_t handle);
    // age += dt for every instance, then drops those no longer alive. Returns how many were dropped.
    size_t tick(float dt);
    const std::map<uint32_t, ModelEffectInstance>& instances() const { return live_; }
    void clear() { live_.clear(); }
private:
    std::map<uint32_t, ModelEffectInstance> live_;
};
// The instance's world matrix under reading (d): `local` = the VisEffect's Transform (effectLocal), `model_scale` =
// the model definition's fScale.
M4 fxWorld(const ModelEffectInstance& in, const M4& local, float model_scale, const FxReadings& r = kFxReadingsMeasured);
// A trigger record's matrix (row vectors): the rotation of its orientation quaternion (x, y, z, w; the convention of
// projectile.h's rotationQuaternion, the form the emitter's records carry), then the translation `pos`. A quaternion of
// length 0 is the identity rotation; any other is normalised first.
M4 recordWorld(const float pos[3], const float orient[4]);

}}  // namespace c5r::effects
