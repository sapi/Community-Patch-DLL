// model_effects.cpp - ticket 4791 (epic 0042 C4b E6, route S stage B): the model effects the server draws
// (c5r/effects/model_effects.h; research/05-graphics-composition/effects-formats.md 17). Own code, GPL-3.0-or-later.
// The four [I] readings are the FxReadings fields; nothing here comes from the EXE or the game's files (D83).
#include "c5r/effects/model_effects.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace c5r { namespace effects {

namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// The lower-case bare file name (files are keyed by it: units::GameFilesProvider).
std::string bare(const std::string& s) {
    const size_t k = s.find_last_of("/\\");
    return lower(k == std::string::npos ? s : s.substr(k + 1));
}
// A struct member that is inline or a reference (both forms occur in ExtendedData trees; as units/model_params.cpp).
c5m::Object sub(const c5m::Object& o, const char* name) {
    const c5m::Member* m = o.type() ? o.type()->find(name) : nullptr;
    if (!m) return c5m::Object();
    if (m->type == c5m::MemberType::Inline) return o.inline_member(name);
    if (m->type == c5m::MemberType::Reference) return o.ref(name);
    if (m->type == c5m::MemberType::VariantReference) return o.variant(name);
    return c5m::Object();
}
int intMember(const c5m::Object& o, const char* name) {
    if (!o.has(name)) return -1;
    const c5m::Member* m = o.type() ? o.type()->find(name) : nullptr;
    if (m && m->type == c5m::MemberType::String) {
        const std::string s = o.str(name);
        return s.empty() ? -1 : std::atoi(s.c_str());
    }
    if (m && m->type == c5m::MemberType::Int32) return o.i32(name);
    return -1;
}
// The scroll direction component of one channel: -2 (c - 0.5) or 2 (c - 0.5), 0 inside the dead zone.
float dirOf(float c, float sign) {
    const float d = c - 0.5f;
    if (std::fabs(d) <= kFxScrollDeadZone) return 0.0f;
    return sign * 2.0f * d;
}
}  // namespace

float fxPositiveOrOne(float v) { return v > 0.0f ? v : 1.0f; }

FxTimes fxTimes(float age, float scroll_time, const FxReadings& r) {
    const float st = fxPositiveOrOne(scroll_time);
    FxTimes t;
    t.elapsed = r.elapsed_is_age ? age : age / st;
    if (r.second_is_age_over_scroll)
        t.life = age / st;   // [L] 2026-12-06: equal to the age on the tread (fScrollTime 1.0)
    else
        t.life = r.elapsed_is_age ? st : 1.0f;   // the [I] of 2026-12-05
    return t;
}

void fxPsB1(const FxTimes& t, float out[8]) {
    for (int i = 0; i < 8; ++i) out[i] = 0.0f;
    out[0] = t.elapsed;
    out[4] = t.life;
}

void fxScrollUv(const float uv[2], const float s[4], float elapsed, float out_uv[2]) {
    out_uv[0] = uv[0] + dirOf(s[0], -1.0f) * s[2] * elapsed;
    out_uv[1] = uv[1] + dirOf(s[1], 1.0f) * s[3] * elapsed;
}

float fxAlphaLookupU(const FxTimes& t) { return t.life != 0.0f ? t.elapsed / t.life : 0.0f; }

float fxLayerAlpha(float base_a, float lookup_r_at_time, float lookup_a_at_uv) {
    return base_a * base_a * lookup_r_at_time * lookup_r_at_time * lookup_a_at_uv * lookup_a_at_uv;
}

bool fxBlendDesc(int alpha_mode, D3D11_BLEND_DESC& out, const FxReadings& r) {
    if (alpha_mode != kFxAlphaModeOver) return false;
    D3D11_BLEND_DESC d = {};
    D3D11_RENDER_TARGET_BLEND_DESC& t = d.RenderTarget[0];
    t.BlendEnable = TRUE;
    if (r.blend_one_src_alpha) {   // [L] 2026-12-06, the tread: src.rgb + dst.rgb x src.a, alpha dst.a x src.a
        t.SrcBlend = D3D11_BLEND_ONE;
        t.DestBlend = D3D11_BLEND_SRC_ALPHA;
        t.SrcBlendAlpha = D3D11_BLEND_ZERO;
        t.DestBlendAlpha = D3D11_BLEND_SRC_ALPHA;
    } else {   // the [I] of 2026-12-05: premultiplied "over"
        t.SrcBlend = D3D11_BLEND_ONE;
        t.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        t.SrcBlendAlpha = D3D11_BLEND_ONE;
        t.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    }
    t.BlendOp = D3D11_BLEND_OP_ADD;
    t.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    out = d;
    return true;
}

bool fxDepthDesc(int z_mode, D3D11_DEPTH_STENCIL_DESC& out, const FxReadings& r) {
    if (z_mode != kFxZMode4 && z_mode != kFxZMode7) return false;
    D3D11_DEPTH_STENCIL_DESC d = {};
    d.DepthEnable = r.depth_test ? TRUE : FALSE;
    d.DepthWriteMask = r.depth_write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    d.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    d.StencilEnable = FALSE;
    d.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    d.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    const D3D11_DEPTH_STENCILOP_DESC keep = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP,
                                             D3D11_COMPARISON_ALWAYS};
    d.FrontFace = keep;
    d.BackFace = keep;
    out = d;
    return true;
}

void fxRasterDesc(D3D11_RASTERIZER_DESC& out, const FxReadings& r) {
    D3D11_RASTERIZER_DESC d = {};
    d.FillMode = D3D11_FILL_SOLID;
    d.CullMode = r.cull_back_ccw ? D3D11_CULL_BACK : D3D11_CULL_NONE;   // [L] 2026-12-06: back, front CCW
    d.FrontCounterClockwise = r.cull_back_ccw ? TRUE : FALSE;
    d.DepthClipEnable = TRUE;
    out = d;
}

void fxSamplerDesc(D3D11_SAMPLER_DESC& out, const FxReadings& r) {
    D3D11_SAMPLER_DESC d = {};
    d.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    const D3D11_TEXTURE_ADDRESS_MODE a = r.sampler_wrap ? D3D11_TEXTURE_ADDRESS_WRAP : D3D11_TEXTURE_ADDRESS_CLAMP;
    d.AddressU = d.AddressV = d.AddressW = a;
    d.MaxAnisotropy = 1;   // the capture read 0 (ignored for a linear filter; 1 is D3D11's valid minimum)
    d.ComparisonFunc = D3D11_COMPARISON_NEVER;
    d.MinLOD = 0.0f;
    d.MaxLOD = D3D11_FLOAT32_MAX;
    out = d;
}

bool fxMaterialParams(const uint8_t* data, size_t size, const c5m::StringDatabase* strings,
                      std::vector<FxMaterial>& out, std::string* why) {
    out.clear();
    c5m::RawFile f;
    c5m::Error e;
    if (!f.load(data, size, strings, &e)) {
        if (why) *why = e.what;
        return false;
    }
    try {
        c5m::Object root = f.root();
        if (!root.has("Materials")) return true;
        c5m::Array mats = root.array("Materials");
        for (uint32_t i = 0; i < mats.size(); ++i) {
            out.emplace_back();
            FxMaterial& fm = out.back();
            c5m::Object m = mats.at(i);
            if (m.null()) continue;
            c5m::Object ed = sub(m, "ExtendedData");
            if (ed.null()) continue;
            const c5m::Member* ss = ed.type() ? ed.type()->find("ShaderSet") : nullptr;
            if (ss && ss->type == c5m::MemberType::String) fm.shader_set = ed.str("ShaderSet");
            else if (ss && ss->type == c5m::MemberType::Int32) fm.shader_set = std::to_string(ed.i32("ShaderSet"));
            fm.alpha_mode = intMember(ed, "AlphaMode");
            fm.z_mode = intMember(ed, "ZMode");
            fm.alpha_ref = intMember(ed, "AlphaRef");
            if (!ed.has("ParameterSetCount")) continue;
            const int32_t sets = ed.i32("ParameterSetCount");
            for (int32_t s = 0; s < sets && s < 64; ++s) {
                const std::string nm = "ParameterSet" + std::to_string(s);
                c5m::Object ps = sub(ed, nm.c_str());
                if (ps.null() || !ps.has("ParamBlock") || !ps.has("ParamNames")) continue;
                const std::string block = ps.str("ParamBlock");
                c5m::Array names = ps.array("ParamNames");
                if (block == "FXShaderMaxData") {
                    for (uint32_t k = 0; k < names.size(); ++k) {
                        c5m::Object n = names.at(k);
                        if (!n.null()) fm.time_params.push_back(n.str("String"));
                    }
                    continue;
                }
                if (block != "FXShaderTextures" || !ps.has("ParamStoreIdx") || !ps.has("ParamDataT")) continue;
                c5m::Array store = ps.array("ParamStoreIdx");
                c5m::Array dataT = ps.array("ParamDataT");
                for (uint32_t k = 0; k < names.size() && k < store.size(); ++k) {
                    c5m::Object n = names.at(k), si = store.at(k);
                    if (n.null() || si.null()) continue;
                    const int32_t idx = si.i32("Int32");
                    if (idx < 0 || static_cast<uint32_t>(idx) >= dataT.size()) continue;
                    c5m::Object t = dataT.at(static_cast<uint32_t>(idx));
                    if (t.null()) continue;
                    fm.textures.emplace_back(n.str("String"), t.str("String"));
                }
            }
        }
    } catch (const c5m::ParseError& pe) {
        if (why) *why = pe.what();
        out.clear();
        return false;
    } catch (const std::exception& se) {
        if (why) *why = se.what();
        out.clear();
        return false;
    }
    return true;
}

FxMapSlots fxMapSlots(const FxMaterial& m, const std::vector<std::string>& fxsxml_textures) {
    FxMapSlots s;
    static const char* const kRole[3] = {"BaseTextureMap", "UVScrollingMap", "AlphaLookupMap"};
    for (const auto& p : m.textures) {
        for (int role = 0; role < 3; ++role) {
            const std::string prefix = kRole[role];
            if (p.first.size() != prefix.size() + 1 || p.first.compare(0, prefix.size(), prefix) != 0) continue;
            const char c = p.first.back();
            if (c < '0' || c >= '0' + kFxLayers) continue;
            const int slot = 3 * (c - '0') + role;
            if (!p.second.empty()) {
                s.file[slot] = bare(p.second);
                s.from_parameters = true;
            }
        }
    }
    if (s.from_parameters) return s;
    for (const std::string& t : fxsxml_textures) {
        const std::string l = bare(t);
        int role = 0;
        if (l.find("_uv_") != std::string::npos) role = 1;
        else if (l.find("alpha") != std::string::npos) role = 2;
        if (s.file[role].empty()) s.file[role] = l;
    }
    return s;
}

bool isModelOnlyEffect(const c5m::ResolvedEffect& r) {
    return !r.models.empty() && r.particles.empty() && r.children.empty();
}

std::vector<std::string> modelOnlyEffects(const c5m::EffectLibrary& lib, c5m::FileProvider& files) {
    c5m::FxSubstitutions dirt;
    dirt.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
    std::vector<std::string> out;
    for (const std::string& n : lib.names(c5m::FxKind::VisEffect)) {
        c5m::ResolvedEffect r;
        c5m::Error e;
        if (lib.resolve(files, n, dirt, r, &e) && isModelOnlyEffect(r)) out.push_back(n);
    }
    std::sort(out.begin(), out.end());
    return out;
}

ModelEffectSet::Result ModelEffectSet::start(const ModelEffectStart& s) {
    const float duration = std::max(0.0f, s.duration);
    auto it = live_.find(s.handle);
    if (it != live_.end()) {   // a re-post: the end moves to age + duration (the EXE's rule [C])
        ModelEffectInstance& in = it->second;
        in.end = in.age + duration;
        in.world = s.world;
        in.lasting = in.lasting || s.lasting;
        return Result::Extended;
    }
    ModelEffectInstance in;
    in.handle = s.handle;
    in.effect = s.effect;
    in.world = s.world;
    in.scale = s.scale;
    in.age = 0.0f;
    in.end = duration;
    in.lasting = s.lasting;
    in.scroll_time = fxPositiveOrOne(s.scroll_time);
    live_[s.handle] = in;
    return Result::Started;
}

ModelEffectSet::Result ModelEffectSet::move(uint32_t handle, const M4& world) {
    auto it = live_.find(handle);
    if (it == live_.end()) return Result::Unknown;
    it->second.world = world;
    return Result::Moved;
}

ModelEffectSet::Result ModelEffectSet::stop(uint32_t handle) {
    auto it = live_.find(handle);
    if (it == live_.end()) return Result::Unknown;
    it->second.lasting = false;
    it->second.end = std::min(it->second.end, it->second.age);
    return Result::Stopped;
}

size_t ModelEffectSet::tick(float dt) {
    size_t dropped = 0;
    for (auto it = live_.begin(); it != live_.end();) {
        ModelEffectInstance& in = it->second;
        in.age += dt;
        if (in.lasting || in.end > in.age) {
            ++it;
        } else {
            it = live_.erase(it);
            ++dropped;
        }
    }
    return dropped;
}

M4 fxWorld(const ModelEffectInstance& in, const M4& local, float model_scale, const FxReadings& r) {
    M4 sc;
    const float k = in.scale * fxPositiveOrOne(model_scale);
    sc.m[0] = sc.m[5] = sc.m[10] = k;
    return r.local_before_record ? mul(mul(sc, local), in.world) : mul(mul(sc, in.world), local);
}

M4 recordWorld(const float pos[3], const float orient[4]) {
    M4 out;
    const float n = std::sqrt(orient[0] * orient[0] + orient[1] * orient[1] + orient[2] * orient[2] +
                              orient[3] * orient[3]);
    if (n > 0.0f) {
        const float x = orient[0] / n, y = orient[1] / n, z = orient[2] / n, w = orient[3] / n;
        // the column form R, stored transposed (row vectors: out = R^T)
        out.m[0] = 1 - 2 * (y * y + z * z);
        out.m[1] = 2 * (x * y + w * z);
        out.m[2] = 2 * (x * z - w * y);
        out.m[4] = 2 * (x * y - w * z);
        out.m[5] = 1 - 2 * (x * x + z * z);
        out.m[6] = 2 * (y * z + w * x);
        out.m[8] = 2 * (x * z + w * y);
        out.m[9] = 2 * (y * z - w * x);
        out.m[10] = 1 - 2 * (x * x + y * y);
    }
    out.m[12] = pos[0];
    out.m[13] = pos[1];
    out.m[14] = pos[2];
    return out;
}

}}  // namespace c5r::effects
