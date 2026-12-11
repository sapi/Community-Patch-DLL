// model_effect_draw.cpp - ticket 4791 (epic 0042 C4b E6, route S stage B): the D3D11 draw of the model effects
// (c5r/effects/model_effect_draw.h; research/05-graphics-composition/effects-formats.md 17). Own code,
// GPL-3.0-or-later. Nothing here comes from the EXE or the game's files (D83): programs by digest, files at run time.
#include "c5r/effects/model_effect_draw.h"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "c5models/unit_mesh.h"
#include "c5r/effects/projectile_model.h"
#include "c5r/shaders/shadersection.h"

namespace c5r { namespace effects {

const char* const kFxRigidVsSha256 = "da2382afcbdca8571682e431338df8f7471649c68ee971e23c86df3659f78c8e";
const char* const kFxSkinnedVsSha256 = "e76abcd1bf36127c453c7eeb2a80da76a1af42dc35a8200a07ff01ebb6e23668";
// the 2-layer pixel program the tread is drawn with [L, W255's capture, 2026-12-06, #32161]
const char* const kFxPsSha256 = "a095c8786033f2ef24e77345799966f3644c5e0d5de5298b8c26d5280d141e0e";

namespace {
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string bare(const std::string& s) {
    const size_t k = s.find_last_of("/\\");
    return lower(k == std::string::npos ? s : s.substr(k + 1));
}
template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
void putF(uint8_t* at, const float* v, int n) { std::memcpy(at, v, sizeof(float) * static_cast<size_t>(n)); }
// The map's file as the units' cache looks it up: a name without an extension takes .dds.
std::string mapFile(const std::string& f) { return f.find('.') == std::string::npos ? f + ".dds" : f; }
Status mapWrite(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const void* data, size_t bytes) {
    D3D11_MAPPED_SUBRESOURCE ms = {};
    const HRESULT hr = ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms);
    if (FAILED(hr)) return Status::fail(Err::Device, "Map of a constant buffer failed");
    std::memcpy(ms.pData, data, bytes);
    ctx->Unmap(b, 0);
    return Status::Ok();
}
Status dynamicCb(ID3D11Device* dev, UINT bytes, ID3D11Buffer** out) {
    D3D11_BUFFER_DESC d = {};
    d.ByteWidth = bytes;
    d.Usage = D3D11_USAGE_DYNAMIC;
    d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(dev->CreateBuffer(&d, nullptr, out))) return Status::fail(Err::Device, "a constant buffer");
    return Status::Ok();
}
}  // namespace

// ---------------------------------------------------------------------------------------------- repack
bool repackFxMesh(const c5m::FileInfo& f, const c5m::Mesh& m, bool skinned, FxMesh& out, std::string* why) {
    auto fail = [&](const std::string& w) {
        if (why) *why = "mesh " + m.name + ": " + w;
        return false;
    };
    out = FxMesh();
    out.name = m.name;
    out.skinned = skinned;
    out.bones = static_cast<uint32_t>(m.bone_bindings.size());
    if (skinned && out.bones > kFxPaletteBones) return fail("binds " + std::to_string(out.bones) + " bones (palette: 32)");
    if (!m.format.find("Position") || !m.format.find("Normal") || !m.format.find("TextureCoordinates0"))
        return fail("no Position, Normal or TextureCoordinates0 (" + m.format.key() + ")");
    if (skinned && (!m.format.find("BoneWeights") || !m.format.find("BoneIndices")))
        return fail("skinned material without BoneWeights / BoneIndices (" + m.format.key() + ")");
    c5m::UnitBasis b;
    std::string berr;
    if (!c5m::unit_basis(f, 1.0f, b, &berr)) return fail("basis: " + berr);
    const uint32_t stride = skinned ? kFxSkinnedStride : kFxRigidStride;
    out.vertex_count = m.vertex_count;
    out.vertices.assign(static_cast<size_t>(m.vertex_count) * stride, 0);
    for (uint32_t v = 0; v < m.vertex_count; ++v) {
        uint8_t* at = out.vertices.data() + static_cast<size_t>(v) * stride;
        float p[4] = {}, n[4] = {}, uv[4] = {};
        m.read(v, "Position", p);
        m.read(v, "Normal", n);
        m.read(v, "TextureCoordinates0", uv);
        const float* L = b.L;
        const float* I = b.I;
        const float P[3] = {b.A[0] + ((L[0] * p[0] + L[1] * p[1]) + L[2] * p[2]),
                            b.A[1] + ((L[3] * p[0] + L[4] * p[1]) + L[5] * p[2]),
                            b.A[2] + ((L[6] * p[0] + L[7] * p[1]) + L[8] * p[2])};
        const float N[3] = {(n[1] * I[3] + n[2] * I[6]) + n[0] * I[0], (n[1] * I[4] + n[2] * I[7]) + I[1] * n[0],
                            (n[2] * I[8] + I[2] * n[0]) + I[5] * n[1]};
        putF(at, P, 3);         // [L] the EXE's order: POSITION 0, NORMAL 12, TEXCOORD 24
        putF(at + 12, N, 3);
        putF(at + 24, uv, 2);
        if (skinned) {
            float w[4] = {}, bi[4] = {};
            m.read(v, "BoneWeights", w);
            m.read(v, "BoneIndices", bi);
            putF(at + 32, w, 3);
            for (int k = 0; k < 4; ++k) {
                const float x = bi[k] < 0 ? 0.0f : bi[k];
                at[44 + k] = static_cast<uint8_t>(std::min(x, static_cast<float>(kFxPaletteBones - 1)));
            }
        }
    }
    out.indices = m.indices;
    if (out.indices.empty()) return fail("no indices");
    for (uint32_t i : out.indices)
        if (i >= m.vertex_count) return fail("an index past the vertices");
    if (m.groups.empty()) {
        FxGroup g;
        g.count = static_cast<uint32_t>(out.indices.size());
        g.material = m.materials.empty() ? -1 : m.materials[0];
        out.groups.push_back(g);
    }
    for (const c5m::TriGroup& tg : m.groups) {
        FxGroup g;
        g.first = tg.tri_first * 3;
        g.count = tg.tri_count * 3;
        g.material = tg.material < m.materials.size() ? m.materials[tg.material] : -1;
        if (g.first + g.count > out.indices.size()) return fail("a triangle group past the indices");
        out.groups.push_back(g);
    }
    return true;
}

// ---------------------------------------------------------------------------------------------- the effect's art
bool resolveModelEffect(const c5m::EffectLibrary& lib, c5m::FileProvider& files, const std::string& effect,
                        ModelEffectArt& out, std::string* why) {
    out = ModelEffectArt();
    out.effect = effect;
    auto fail = [&](const std::string& w) {
        if (why) *why = effect + ": " + w;
        return false;
    };
    c5m::FxSubstitutions dirt;
    dirt.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
    c5m::ResolvedEffect r;
    c5m::Error e;
    if (!lib.resolve(files, effect, dirt, r, &e)) return fail(e.what);
    if (!isModelOnlyEffect(r) || !r.def) return fail("not a model-only VisEffect");
    out.local = effectLocal(*r.def);
    out.duration = std::max(0.0f, r.def->base_duration * r.def->base_duration_scale);
    for (const c5m::ResolvedFxModel& m : r.models) {
        if (!m.def) return fail("model " + m.ref.name + " has no definition");
        c5m::ResolvedArt a;
        if (!c5m::resolve_fxsxml(files, m.def->file, a, &e)) return fail(m.ref.name + ": " + e.what);
        if (!a.mesh.found) return fail(m.ref.name + ": its .gr2 is not in the install");
        ModelEffectPart p;
        p.model = m.ref.name;
        p.gr2 = bare(a.mesh.name);
        for (const c5m::FileRef& t : a.textures) p.textures.push_back(t.name);
        p.fscale = fxPositiveOrOne(m.def->scale);
        p.scroll_time = fxPositiveOrOne(m.def->scroll_time);
        p.animated = m.ref.has_animation;
        out.parts.push_back(p);
    }
    return true;
}

bool fxTwoLayerMaps(const FxMapSlots& s, std::string out[kFxPsMaps]) {
    for (int k = 0; k < kFxPsMaps; ++k) out[k].clear();
    for (int k = kFxPsMaps; k < kFxMaps; ++k)
        if (!s.file[k].empty()) return false;
    const bool layer1 = !s.file[3].empty() || !s.file[4].empty() || !s.file[5].empty();
    for (int k = 0; k < 3; ++k) {
        out[k] = s.file[k];
        out[3 + k] = layer1 ? s.file[3 + k] : s.file[k];
    }
    return true;
}

// ---------------------------------------------------------------------------------------------- the renderer
ModelEffectRenderer::ModelEffectRenderer(c5m::FileProvider& files, const c5m::StringDatabase* strings)
    : files_(files), strings_(strings), textures_(files) {}

ModelEffectRenderer::~ModelEffectRenderer() { release(); }

Status ModelEffectRenderer::openFromBlobs(const std::vector<std::vector<uint8_t>>& blobs) {
    rigidVs_.clear();
    skinnedVs_.clear();
    ps_.clear();
    for (const auto& b : blobs) {
        const std::string h = units::sha256Hex(b.data(), b.size());
        if (h == kFxRigidVsSha256) rigidVs_ = b;
        if (h == kFxSkinnedVsSha256) skinnedVs_ = b;
        if (h == kFxPsSha256) ps_ = b;
    }
    if (rigidVs_.empty()) return Status::fail(Err::NotFound, std::string("FX rigid vertex program ") + kFxRigidVsSha256);
    if (skinnedVs_.empty())
        return Status::fail(Err::NotFound, std::string("FX skinned vertex program ") + kFxSkinnedVsSha256);
    if (ps_.empty()) return Status::fail(Err::NotFound, std::string("FX pixel program ") + kFxPsSha256);
    return Status::Ok();
}

Status ModelEffectRenderer::openPrograms(const shaders::ShaderSection& sec) {
    std::vector<std::vector<uint8_t>> blobs;
    for (const shaders::ShaderBlob& b : sec.blobs())
        if (b.bytes && b.size) blobs.emplace_back(b.bytes, b.bytes + b.size);
    return openFromBlobs(blobs);
}

bool ModelEffectRenderer::loadModel(const std::string& gr2, std::string* why) {
    if (models_.count(gr2)) return true;
    c5m::Bytes bytes;
    if (!files_.read(gr2, bytes, nullptr)) {
        if (why) *why = gr2 + ": not in the install";
        return false;
    }
    std::unique_ptr<FxModel> fm(new FxModel());
    fm->gr2 = gr2;
    c5m::FileInfo info;
    c5m::Error e;
    if (!c5m::read_gr2(bytes.data(), bytes.size(), strings_, info, &e)) {
        if (why) *why = gr2 + ": " + e.what;
        return false;
    }
    std::string w;
    if (!fxMaterialParams(bytes.data(), bytes.size(), strings_, fm->materials, &w)) {
        if (why) *why = gr2 + ": " + w;
        return false;
    }
    for (const c5m::Mesh& m : info.meshes) {
        int set = 0;   // 1 rigid FX, 2 skinned FX, 0 other
        for (int32_t mi : m.materials) {
            if (mi < 0 || static_cast<size_t>(mi) >= fm->materials.size()) continue;
            const std::string& s = fm->materials[static_cast<size_t>(mi)].shader_set;
            if (s == "FXShader") set = set ? set : 1;
            if (s == "FXShader_Skinned") set = 2;
        }
        if (!set) {
            fm->skipped.push_back(m.name + ": no FXShader / FXShader_Skinned material (first cut)");
            continue;
        }
        FxMesh mesh;
        std::string mw;
        if (!repackFxMesh(info, m, set == 2, mesh, &mw)) {
            fm->skipped.push_back(mw);
            continue;
        }
        fm->meshes.push_back(std::move(mesh));
    }
    fm->slots.resize(fm->materials.size());
    models_[gr2] = std::move(fm);
    return true;
}

bool ModelEffectRenderer::addEffect(const c5m::EffectLibrary& lib, const std::string& effect, std::string* why) {
    if (arts_.count(effect)) return true;
    ModelEffectArt a;
    if (!resolveModelEffect(lib, files_, effect, a, why)) return false;
    for (const ModelEffectPart& p : a.parts) {
        if (!loadModel(p.gr2, why)) return false;
        FxModel& fm = *models_[p.gr2];
        for (size_t k = 0; k < fm.materials.size(); ++k) {
            const FxMaterial& mat = fm.materials[k];
            if (mat.shader_set != "FXShader" && mat.shader_set != "FXShader_Skinned") continue;
            if (fm.slots[k].from_parameters || !fm.slots[k].file[0].empty()) continue;   // first part's list wins
            fm.slots[k] = fxMapSlots(mat, p.textures);
            for (int s = 0; s < kFxMaps; ++s) {
                if (fm.slots[k].file[s].empty()) continue;
                const units::UnitTexture* t = nullptr;
                if (!textures_.texture(mapFile(fm.slots[k].file[s]), t).ok()) {
                    if (why) *why = effect + ": map " + fm.slots[k].file[s] + " of " + p.gr2 + " not readable";
                    return false;
                }
            }
        }
    }
    arts_[effect] = a;
    return true;
}

const ModelEffectArt* ModelEffectRenderer::art(const std::string& effect) const {
    auto it = arts_.find(effect);
    return it == arts_.end() ? nullptr : &it->second;
}

const FxModel* ModelEffectRenderer::model(const std::string& gr2) const {
    auto it = models_.find(gr2);
    return it == models_.end() ? nullptr : it->second.get();
}

Status ModelEffectRenderer::create(ID3D11Device* dev, const FxReadings& r) {
    if (!dev) return Status::fail(Err::Device, "no device");
    if (!programsOpen()) return Status::fail(Err::NotFound, "the FX programs are not open");
    if (dev_ && dev_ != dev) release();
    dev_ = dev;
    readings_ = r;
    if (!vsRigid_) {
        if (FAILED(dev->CreateVertexShader(rigidVs_.data(), rigidVs_.size(), nullptr, &vsRigid_)) ||
            FAILED(dev->CreateVertexShader(skinnedVs_.data(), skinnedVs_.size(), nullptr, &vsSkinned_)) ||
            FAILED(dev->CreatePixelShader(ps_.data(), ps_.size(), nullptr, &psFx_)))
            return Status::fail(Err::Device, "the FX programs do not create");
        const D3D11_INPUT_ELEMENT_DESC rigid[] = {   // [L] the tread's draw
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        const D3D11_INPUT_ELEMENT_DESC skinned[] = {   // [I] the rigid order, then weights and indices
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDWEIGHT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 44, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        if (FAILED(dev->CreateInputLayout(rigid, 3, rigidVs_.data(), rigidVs_.size(), &layoutRigid_)) ||
            FAILED(dev->CreateInputLayout(skinned, 5, skinnedVs_.data(), skinnedVs_.size(), &layoutSkinned_)))
            return Status::fail(Err::Device, "the FX input layouts do not match the programs' signatures");
        Status s = dynamicCb(dev, kFxPaletteBones * 3 * 16, &cbPalette_);
        if (s.ok()) s = dynamicCb(dev, sizeof(units::Cb1), &cbCamera_);
        if (s.ok()) s = dynamicCb(dev, kFxCbRows * 16, &cbFx_);
        if (!s.ok()) return s;
        D3D11_SAMPLER_DESC sd = {};
        fxSamplerDesc(sd, r);
        D3D11_RASTERIZER_DESC rd = {};
        fxRasterDesc(rd, r);
        if (FAILED(dev->CreateSamplerState(&sd, &sampler_)) || FAILED(dev->CreateRasterizerState(&rd, &raster_)))
            return Status::fail(Err::Device, "the FX sampler or rasterizer state");
    }
    for (auto& kv : models_) {
        for (FxMesh& m : kv.second->meshes) {
            if (m.vb) continue;
            D3D11_BUFFER_DESC d = {};
            d.Usage = D3D11_USAGE_IMMUTABLE;
            d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            d.ByteWidth = static_cast<UINT>(m.vertices.size());
            D3D11_SUBRESOURCE_DATA init = {m.vertices.data(), 0, 0};
            if (FAILED(dev->CreateBuffer(&d, &init, &m.vb))) return Status::fail(Err::Device, kv.first + " vertices");
            d.BindFlags = D3D11_BIND_INDEX_BUFFER;
            d.ByteWidth = static_cast<UINT>(m.indices.size() * sizeof(uint32_t));
            init.pSysMem = m.indices.data();
            if (FAILED(dev->CreateBuffer(&d, &init, &m.ib))) return Status::fail(Err::Device, kv.first + " indices");
        }
        for (const FxMaterial& mat : kv.second->materials) {
            if (mat.shader_set != "FXShader" && mat.shader_set != "FXShader_Skinned") continue;
            D3D11_BLEND_DESC bd = {};
            if (!blend_.count(mat.alpha_mode) && fxBlendDesc(mat.alpha_mode, bd, r)) {
                ID3D11BlendState* b = nullptr;
                if (FAILED(dev->CreateBlendState(&bd, &b))) return Status::fail(Err::Device, "an FX blend state");
                blend_[mat.alpha_mode] = b;
            }
            D3D11_DEPTH_STENCIL_DESC dd = {};
            if (!depth_.count(mat.z_mode) && fxDepthDesc(mat.z_mode, dd, r)) {
                ID3D11DepthStencilState* z = nullptr;
                if (FAILED(dev->CreateDepthStencilState(&dd, &z))) return Status::fail(Err::Device, "an FX depth state");
                depth_[mat.z_mode] = z;
            }
        }
    }
    return textures_.upload(dev);
}

Status ModelEffectRenderer::draw(ID3D11DeviceContext* ctx, const ModelEffectSet& set, const units::PassDesc& pass,
                                 FxDrawStats* stats) {
    FxDrawStats local;
    FxDrawStats& st = stats ? *stats : local;
    if (set.instances().empty()) return Status::Ok();
    if (!ctx || !vsRigid_) return Status::fail(Err::Device, "the FX renderer is not created");
    ctx->OMSetRenderTargets(1, &pass.rtv, pass.dsv);
    ctx->RSSetViewports(1, &pass.viewport);
    ctx->RSSetState(raster_);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->HSSetShader(nullptr, nullptr, 0);
    ctx->DSSetShader(nullptr, nullptr, 0);
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->PSSetShader(psFx_, nullptr, 0);
    Status s = mapWrite(ctx, cbCamera_, &pass.cb1, sizeof(units::Cb1));
    if (!s.ok()) return s;
    ctx->VSSetConstantBuffers(2, 1, &cbCamera_);
    ctx->PSSetConstantBuffers(0, 1, &cbFx_);   // [L] the PS reads cb0 (rows 0-5); cb1 is bound empty by the EXE
    ID3D11SamplerState* samplers[kFxPsMaps];
    for (auto& p : samplers) p = sampler_;
    ctx->PSSetSamplers(0, kFxPsMaps, samplers);
    for (const auto& kv : set.instances()) {
        const ModelEffectInstance& in = kv.second;
        const ModelEffectArt* a = art(in.effect);
        if (!a) {
            ++st.unknown_effects;
            continue;
        }
        bool drew = false;
        for (const ModelEffectPart& part : a->parts) {
            const FxModel* fm = model(part.gr2);
            if (!fm) continue;
            const M4 w = fxWorld(in, a->local, part.fscale, readings_);
            // cb0 [L]: rows 0-3 the world (row vectors), rows 4-5 the two time values, rows 6-7 0
            float fx[kFxCbRows * 4] = {};
            std::memcpy(fx, w.m, sizeof(w.m));
            fxPsB1(fxTimes(in.age, part.scroll_time, readings_), fx + kFxPsTimeRow * 4);
            s = mapWrite(ctx, cbFx_, fx, sizeof(fx));
            if (!s.ok()) return s;
            for (const FxMesh& m : fm->meshes) {
                if (m.skinned) {   // the rest pose [I]: the instance's world in every bound bone's 3 rows (column vectors)
                    float rows[kFxPaletteBones * 3 * 4] = {};
                    for (uint32_t b = 0; b < std::max<uint32_t>(m.bones, 1); ++b)
                        for (int i = 0; i < 3; ++i)
                            for (int c = 0; c < 4; ++c) rows[(b * 3 + i) * 4 + c] = w.m[c * 4 + i];
                    s = mapWrite(ctx, cbPalette_, rows, sizeof(rows));
                    if (!s.ok()) return s;
                }
                ctx->VSSetConstantBuffers(0, 1, m.skinned ? &cbPalette_ : &cbFx_);
                const UINT stride = m.skinned ? kFxSkinnedStride : kFxRigidStride, offset = 0;
                ctx->IASetInputLayout(m.skinned ? layoutSkinned_ : layoutRigid_);
                ctx->VSSetShader(m.skinned ? vsSkinned_ : vsRigid_, nullptr, 0);
                ctx->IASetVertexBuffers(0, 1, &m.vb, &stride, &offset);
                ctx->IASetIndexBuffer(m.ib, DXGI_FORMAT_R32_UINT, 0);
                for (const FxGroup& g : m.groups) {
                    if (g.material < 0 || static_cast<size_t>(g.material) >= fm->materials.size()) {
                        ++st.skipped_groups;
                        continue;
                    }
                    const FxMaterial& mat = fm->materials[static_cast<size_t>(g.material)];
                    auto bi = blend_.find(mat.alpha_mode);
                    auto di = depth_.find(mat.z_mode);
                    if ((mat.shader_set != "FXShader" && mat.shader_set != "FXShader_Skinned") || bi == blend_.end() ||
                        di == depth_.end()) {
                        ++st.skipped_groups;
                        continue;
                    }
                    std::string maps[kFxPsMaps];
                    if (!fxTwoLayerMaps(fm->slots[static_cast<size_t>(g.material)], maps)) {
                        ++st.skipped_layers;
                        continue;
                    }
                    const float factor[4] = {0, 0, 0, 0};
                    ctx->OMSetBlendState(bi->second, factor, 0xffffffffu);
                    ctx->OMSetDepthStencilState(di->second, 0);
                    ID3D11ShaderResourceView* srv[kFxPsMaps] = {};
                    for (int k = 0; k < kFxPsMaps; ++k) {
                        if (maps[k].empty()) continue;
                        const units::UnitTexture* t = nullptr;
                        if (textures_.texture(mapFile(maps[k]), t).ok() && t) srv[k] = t->srv;
                    }
                    ctx->PSSetShaderResources(0, kFxPsMaps, srv);
                    ctx->DrawIndexed(g.count, g.first, 0);
                    ++st.draws;
                    drew = true;
                }
            }
        }
        if (drew) ++st.instances;
    }
    return Status::Ok();
}

void ModelEffectRenderer::release() {
    for (auto& kv : models_)
        for (FxMesh& m : kv.second->meshes) {
            rel(m.vb);
            rel(m.ib);
        }
    for (auto& kv : blend_) rel(kv.second);
    for (auto& kv : depth_) rel(kv.second);
    blend_.clear();
    depth_.clear();
    rel(vsRigid_);
    rel(vsSkinned_);
    rel(psFx_);
    rel(layoutRigid_);
    rel(layoutSkinned_);
    rel(cbPalette_);
    rel(cbCamera_);
    rel(cbFx_);
    rel(sampler_);
    rel(raster_);
    dev_ = nullptr;
}

}}  // namespace c5r::effects
