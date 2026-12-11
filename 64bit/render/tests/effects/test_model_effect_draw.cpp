// test_model_effect_draw.cpp - ticket 4791 (epic 0042 C4b E6, route S stage B): the D3D11 draw of the model effects
// (c5r/effects/model_effect_draw.h). Own code, GPL-3.0-or-later. Synthetic: the digests' form and the FX stream repack.
// Install (C5R_GAME_DIR, C5R_EXE): the tread resolved and loaded, the FX programs found in the player's EXE by digest,
// and one tread instance drawn on a D3D11 device (hardware, else WARP); where no device can be made, the GPU case
// prints a NAMED skip line and passes (testkit's skip() would fail build.py --test). No picture is written.
#include <d3d11.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5models/effect_xml.h"
#include "c5models/gr2.h"
#include "c5r/effects/model_effect_draw.h"
#include "c5r/effects/model_effects.h"
#include "c5r/effects/projectile_model.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/shaders/shadersection.h"
#include "c5r/units/art.h"
#include "c5r/units/draw.h"
#include "testkit.h"

using namespace c5r::effects;

namespace {
bool isHex64(const char* s) {
    if (!s || std::strlen(s) != 64) return false;
    for (const char* p = s; *p; ++p)
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) return false;
    return true;
}
float f32(const std::vector<uint8_t>& v, size_t off) {
    float x;
    std::memcpy(&x, v.data() + off, 4);
    return x;
}
void addComp(c5m::Mesh& m, const char* name, uint32_t count) {
    c5m::VertexComponent c;
    c.type = c5m::MemberType::Real32;
    c.name = name;
    c.count = count;
    c.offset = m.format.stride;
    m.format.components.push_back(c);
    m.format.stride += 4 * count;
}
// One triangle: Position, Normal, TextureCoordinates0 (Real32), one group on material 0.
c5m::Mesh triangle() {
    c5m::Mesh m;
    m.name = "tri";
    addComp(m, "Position", 3);
    addComp(m, "Normal", 3);
    addComp(m, "TextureCoordinates0", 2);
    m.vertex_count = 3;
    const float v[3][8] = {{0, 0, 0, 0, 0, 1, 0, 0}, {1, 0, 0, 0, 0, 1, 1, 0}, {0, 2, 0, 0, 0, 1, 0, 1}};
    m.vertices.resize(3 * m.format.stride);
    std::memcpy(m.vertices.data(), v, sizeof(v));
    m.index_size = 4;
    m.indices = {0, 1, 2};
    m.materials = {0};
    return m;
}
struct NoFiles : c5m::FileProvider {
    bool read(const std::string&, c5m::Bytes&, std::string*) override { return false; }
};
struct Install {
    c5r::gamefs::GameFiles gf;
    std::unique_ptr<c5r::units::GameFilesProvider> files;
    c5m::EffectLibrary lib;
    c5m::StringDatabase strings;
    bool ok = false;
};
bool openInstall(Install& in) {
    if (!in.gf.open(c5r::gamefs::fromUtf8(c5r::test::gameDir())).ok()) return false;
    in.files.reset(new c5r::units::GameFilesProvider(in.gf));
    std::string err;
    if (!loadInstallEffects(in.gf, *in.files, in.lib, err)) return false;
    if (!c5r::units::loadStringDatabases(in.gf.names(), *in.files, in.strings).ok()) return false;
    in.ok = true;
    return true;
}
}  // namespace

// ---------------------------------------------------------------------------------------------- synthetic
C5R_TEST(program_digests_form) {
    CHECK(isHex64(kFxRigidVsSha256));
    CHECK(isHex64(kFxSkinnedVsSha256));
    CHECK(isHex64(kFxPsSha256));
    CHECK(std::strcmp(kFxRigidVsSha256, kFxSkinnedVsSha256) != 0);
    // a blob list without them: NotFound naming the first missing program; nothing is open
    NoFiles nf;
    ModelEffectRenderer r(nf, nullptr);
    const std::vector<std::vector<uint8_t>> blobs = {std::vector<uint8_t>(64, 0x44)};
    const c5r::Status s = r.openFromBlobs(blobs);
    CHECK(!s.ok());
    CHECK(s.str().find(kFxRigidVsSha256) != std::string::npos);
    CHECK(!r.programsOpen());
}

C5R_TEST(repack_rigid_triangle) {
    c5m::FileInfo f;   // no ArtToolInfo: the stock basis (identity at scale 1)
    c5m::Mesh m = triangle();
    FxMesh out;
    std::string why;
    CHECK(repackFxMesh(f, m, false, out, &why));
    std::printf("repack rigid: %s\n", why.c_str());
    CHECK_EQ(out.vertices.size(), (size_t)3 * kFxRigidStride);
    CHECK_EQ(out.indices.size(), (size_t)3);
    CHECK_EQ(out.groups.size(), (size_t)1);
    if (out.vertices.size() != 3 * kFxRigidStride) return;
    // vertex 2 in the EXE's order [L]: position (0, 2, 0) at 0, normal (0, 0, 1) at 12, uv (0, 1) at 24
    const size_t v2 = 2 * kFxRigidStride;
    CHECK(std::fabs(f32(out.vertices, v2 + 4) - 2.0f) < 1e-5f);
    CHECK(std::fabs(f32(out.vertices, v2 + 20) - 1.0f) < 1e-5f);
    CHECK(std::fabs(f32(out.vertices, v2 + 24) - 0.0f) < 1e-5f);
    CHECK(std::fabs(f32(out.vertices, v2 + 28) - 1.0f) < 1e-5f);
    // vertex 1: uv (1, 0)
    CHECK(std::fabs(f32(out.vertices, kFxRigidStride + 24) - 1.0f) < 1e-5f);
    CHECK_EQ(out.groups[0].count, 3u);
    CHECK_EQ(out.groups[0].material, 0);
}

C5R_TEST(repack_refuses_missing_components) {
    c5m::FileInfo f;
    c5m::Mesh m = triangle();
    FxMesh out;
    std::string why;
    CHECK(!repackFxMesh(f, m, true, out, &why));   // skinned without BoneWeights / BoneIndices
    CHECK(why.find("BoneWeights") != std::string::npos);
    m.indices = {0, 1, 5};
    CHECK(!repackFxMesh(f, m, false, out, &why));   // an index past the vertices
}

C5R_TEST(two_layer_maps) {
    // the tread's material binds layer 0 only: t3-t5 take t0-t2 again [L, the capture's views]
    FxMapSlots s;
    s.file[0] = "base.dds";
    s.file[1] = "scroll.dds";
    s.file[2] = "alpha.dds";
    std::string m[kFxPsMaps];
    CHECK(fxTwoLayerMaps(s, m));
    CHECK(m[0] == "base.dds" && m[3] == "base.dds" && m[4] == "scroll.dds" && m[5] == "alpha.dds");
    s.file[3] = "base1.dds";   // a layer 1 of its own is kept, its empty slots stay empty
    CHECK(fxTwoLayerMaps(s, m));
    CHECK(m[3] == "base1.dds" && m[4].empty() && m[5].empty() && m[1] == "scroll.dds");
    s.file[6] = "layer2.dds";   // past layer 1: no known program, refused
    CHECK(!fxTwoLayerMaps(s, m));
}

C5R_TEST(record_world_round_trip) {
    // the record's quaternion back through rotationQuaternion (the emitter's convention), the translation in row 3
    const float n = std::sqrt(0.1f * 0.1f + 0.2f * 0.2f + 0.3f * 0.3f + 0.9f * 0.9f);
    const float q[4] = {0.1f / n, 0.2f / n, 0.3f / n, 0.9f / n};
    const float pos[3] = {5, -6, 7};
    const M4 m = recordWorld(pos, q);
    float back[4];
    rotationQuaternion(m, back);
    const float sign = back[3] < 0 ? -1.0f : 1.0f;
    for (int k = 0; k < 4; ++k) CHECK(std::fabs(sign * back[k] - q[k]) < 1e-5f);
    CHECK(m.m[12] == 5 && m.m[13] == -6 && m.m[14] == 7);
    const float zero[4] = {0, 0, 0, 0};
    const M4 id = recordWorld(pos, zero);
    CHECK(id.m[0] == 1 && id.m[5] == 1 && id.m[10] == 1 && id.m[1] == 0);
}

// ---------------------------------------------------------------------------------------------- install
C5R_TEST(install_tread_loaded) {
    Install in;
    CHECK(openInstall(in));
    if (!in.ok) return;
    ModelEffectArt a;
    std::string why;
    CHECK(resolveModelEffect(in.lib, *in.files, "ART_DEF_VEFFECT_TANK_TREADS", a, &why));
    std::printf("tread: %zu parts, duration %.3f s, %s\n", a.parts.size(), a.duration, why.c_str());
    CHECK_EQ(a.parts.size(), (size_t)1);
    if (a.parts.size() != 1) return;
    CHECK(std::fabs(a.parts[0].scroll_time - 1.0f) < 1e-6f);
    ModelEffectRenderer r(*in.files, &in.strings);
    CHECK(r.addEffect(in.lib, "ART_DEF_VEFFECT_TANK_TREADS", &why));
    const FxModel* fm = r.model(a.parts[0].gr2);
    CHECK(fm != nullptr);
    if (!fm) return;
    std::printf("tread model %s: %zu meshes drawn, %zu skipped\n", fm->gr2.c_str(), fm->meshes.size(), fm->skipped.size());
    for (const std::string& s : fm->skipped) std::printf("  skipped %s\n", s.c_str());
    CHECK_EQ(fm->meshes.size(), (size_t)1);
    if (fm->meshes.size() != 1) return;
    CHECK(!fm->meshes[0].skinned);
    CHECK_EQ(fm->meshes[0].vertex_count, 96u);
    // an unknown effect is refused
    ModelEffectArt b;
    CHECK(!resolveModelEffect(in.lib, *in.files, "ART_DEF_VEFFECT_NO_SUCH_EFFECT_4791", b, &why));
}

C5R_TEST(install_programs_in_exe_by_digest) {
    c5r::shaders::ShaderSection sec;
    CHECK_OK(sec.open(c5r::gamefs::fromUtf8(c5r::test::exePath())));
    NoFiles nf;
    ModelEffectRenderer r(nf, nullptr);
    const c5r::Status s = r.openPrograms(sec);
    std::printf("FX programs in the EXE (build %d): %s\n", sec.build(), s.ok() ? "all three found" : s.str().c_str());
    CHECK_OK(s);
    CHECK(r.programsOpen());
}

C5R_TEST(gpu_tread_draw) {
    Install in;
    CHECK(openInstall(in));
    if (!in.ok) return;
    c5r::shaders::ShaderSection sec;
    CHECK_OK(sec.open(c5r::gamefs::fromUtf8(c5r::test::exePath())));
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev,
                                   nullptr, &ctx);
    const char* kind = "hardware";
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
        kind = "WARP";
    }
    if (FAILED(hr) || !dev) {
        std::printf("NAMED SKIP gpu_tread_draw: no D3D11 device (hardware and WARP refused, hr 0x%08lx)\n",
                    static_cast<unsigned long>(hr));
        return;
    }
    std::printf("gpu_tread_draw on a %s device\n", kind);
    {
        ModelEffectRenderer r(*in.files, &in.strings);
        std::string why;
        CHECK_OK(r.openPrograms(sec));
        CHECK(r.addEffect(in.lib, "ART_DEF_VEFFECT_TANK_TREADS", &why));
        CHECK_OK(r.create(dev));
        const ModelEffectArt* a = r.art("ART_DEF_VEFFECT_TANK_TREADS");
        const FxModel* fm = a && !a->parts.empty() ? r.model(a->parts[0].gr2) : nullptr;
        CHECK(fm && !fm->meshes.empty());
        if (fm && !fm->meshes.empty()) {
            // the mesh's bounds in the world of an instance at the origin (fxWorld with the VisEffect's Transform)
            ModelEffectSet set;
            ModelEffectStart s;
            s.handle = 1;
            s.effect = "ART_DEF_VEFFECT_TANK_TREADS";
            s.duration = 0.7f;
            s.scroll_time = a->parts[0].scroll_time;
            set.start(s);
            set.tick(0.35f);
            const M4 w = fxWorld(set.instances().begin()->second, a->local, a->parts[0].fscale);
            float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
            const FxMesh& m = fm->meshes[0];
            for (uint32_t v = 0; v < m.vertex_count; ++v) {
                float p[3];
                std::memcpy(p, m.vertices.data() + static_cast<size_t>(v) * kFxRigidStride, 12);
                for (int k = 0; k < 3; ++k) {
                    const float x = p[0] * w.m[k] + p[1] * w.m[4 + k] + p[2] * w.m[8 + k] + w.m[12 + k];
                    lo[k] = std::fmin(lo[k], x);
                    hi[k] = std::fmax(hi[k], x);
                }
            }
            // a top-down orthographic camera over the bounds (row vectors: clip = x r4 + y r5 + z r6 + r7)
            const float cx = (lo[0] + hi[0]) / 2, cy = (lo[1] + hi[1]) / 2;
            const float half = std::fmax(hi[0] - lo[0], hi[1] - lo[1]) / 2 + 1.0f;
            const float zr = (hi[2] - lo[2]) + 2.0f, zmax = hi[2] + 1.0f;
            c5r::units::PassCamera pc;
            pc.eye[0] = cx;
            pc.eye[1] = cy;
            pc.eye[2] = zmax + 100.0f;
            pc.viewProj[0] = {1.0f / half, 0, 0, 0};
            pc.viewProj[1] = {0, 1.0f / half, 0, 0};
            pc.viewProj[2] = {0, 0, -1.0f / zr, 0};
            pc.viewProj[3] = {-cx / half, -cy / half, zmax / zr, 1};
            const UINT size = 128;
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = td.Height = size;
            td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_RENDER_TARGET;
            ID3D11Texture2D* rt = nullptr;
            ID3D11RenderTargetView* rtv = nullptr;
            CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &rt)) && SUCCEEDED(dev->CreateRenderTargetView(rt, nullptr, &rtv)));
            D3D11_TEXTURE2D_DESC dd = td;
            dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            ID3D11Texture2D* ds = nullptr;
            ID3D11DepthStencilView* dsv = nullptr;
            CHECK(SUCCEEDED(dev->CreateTexture2D(&dd, nullptr, &ds)) && SUCCEEDED(dev->CreateDepthStencilView(ds, nullptr, &dsv)));
            if (rtv && dsv) {
                const float clear[4] = {0, 0, 0, 0};
                ctx->ClearRenderTargetView(rtv, clear);
                ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
                c5r::units::PassDesc pass;
                pass.rtv = rtv;
                pass.dsv = dsv;
                pass.viewport.Width = pass.viewport.Height = static_cast<float>(size);
                pass.viewport.MaxDepth = 1;
                pass.cb1 = c5r::units::makeCb1(pc);
                FxDrawStats st;
                CHECK_OK(r.draw(ctx, set, pass, &st));
                std::printf("tread draw: %zu instances, %zu draws, %zu skipped groups\n", st.instances, st.draws,
                            st.skipped_groups);
                CHECK_EQ(st.draws, (size_t)1);
                td.Usage = D3D11_USAGE_STAGING;
                td.BindFlags = 0;
                td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                ID3D11Texture2D* stg = nullptr;
                CHECK(SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &stg)));
                if (stg) {
                    ctx->CopyResource(stg, rt);
                    D3D11_MAPPED_SUBRESOURCE ms = {};
                    CHECK(SUCCEEDED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms)));
                    size_t covered = 0;
                    if (ms.pData)
                        for (UINT y = 0; y < size; ++y) {
                            const uint8_t* row = static_cast<const uint8_t*>(ms.pData) + y * ms.RowPitch;
                            for (UINT x = 0; x < size; ++x)
                                if (row[x * 4 + 0] || row[x * 4 + 1] || row[x * 4 + 2] || row[x * 4 + 3]) ++covered;
                        }
                    if (ms.pData) ctx->Unmap(stg, 0);
                    std::printf("tread draw: %zu of %u pixels written (DIAGNOSTIC: no picture kept)\n", covered, size * size);
                    CHECK(covered > 0);
                    stg->Release();
                }
            }
            if (rtv) rtv->Release();
            if (rt) rt->Release();
            if (dsv) dsv->Release();
            if (ds) ds->Release();
        }
        r.release();
    }
    ctx->Release();
    dev->Release();
}

C5R_TEST_MAIN
