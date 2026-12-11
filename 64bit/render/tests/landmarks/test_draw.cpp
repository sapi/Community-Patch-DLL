// test_draw.cpp - ticket 4873: the draw layer (BuildingPrograms, ModelRenderer): every refusal, and one draw of a
// library part with the EXE's programs on the hardware device (the install, the database and the EXE read at run time;
// skipped without them, which build.py counts as a failure). The harness (render/tools/cityscene) compares whole
// frames with the captures; this test keeps the code paths covered.
#include <d3d11.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "c5r/gamefs/gamefiles.h"
#include "c5r/landmarks/draw.h"
#include "landmarks_testkit.h"
#include "shell_model_scene.h"

using namespace c5r;
using namespace c5r::landmarks;

namespace {

struct Device {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    Device() {
        D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0, got;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev,
                                     &got, &ctx)))
            D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, &got, &ctx);
    }
    ~Device() {
        if (ctx) ctx->Release();
        if (dev) dev->Release();
    }
};

}  // namespace

C5R_TEST(programs_negative) {
    BuildingPrograms p;
    CHECK_ERR(p.openFromBlobs({}), Err::NotFound);
    CHECK(!p.opened());
    CHECK_ERR(p.openFromBlobs({std::vector<uint8_t>(64, 0x44)}), Err::NotFound);
    CHECK_ERR(p.create(nullptr), Err::Device);
    Device d;
    if (d.dev) CHECK_ERR(p.create(d.dev), Err::NotFound);   // not opened
    CHECK(p.vs(Material::Blocks) == nullptr);
    CHECK(p.layout(Material::Skinned) == nullptr);
}

C5R_TEST(renderer_negative) {
    ModelRenderer r;
    ModelScene s;
    ViewInput v;
    EnvInput e;
    CHECK_ERR(r.draw(nullptr, s, v, e, nullptr), Err::Device);
    CHECK_ERR(r.prepare(0), Err::Device);
    CHECK(!r.prepared(0));
    BuildingPrograms p;
    ModelLibrary lib;
    gamefs::GameFiles files;
    CHECK_ERR(r.init(nullptr, p, lib, files), Err::Device);
    Device d;
    if (d.dev) CHECK_ERR(r.init(d.dev, p, lib, files), Err::NotFound);   // programs not opened
}

C5R_TEST(tables) {
    // the input layouts: slot 0 the three vertex forms, slot 1 the instance rows or the id
    CHECK_EQ(inputElements(Material::Blocks).size(), 7u);
    CHECK_EQ(inputElements(Material::Instanced).size(), 7u);
    CHECK_EQ(inputElements(Material::Single).size(), 3u);
    CHECK_EQ(inputElements(Material::Skinned).size(), 6u);
    CHECK_EQ(inputElements(Material::Instanced)[6].AlignedByteOffset, 48u);
    CHECK_EQ(inputElements(Material::Skinned)[5].Format, DXGI_FORMAT_R32_UINT);
    // the captures' states (landmark-renderer.md 7.3)
    CHECK(!captureStates(Material::Blocks, DrawPass::Scene).blend.RenderTarget[0].BlendEnable);
    CHECK(captureStates(Material::Instanced, DrawPass::Scene).blend.RenderTarget[0].BlendEnable);
    CHECK_EQ(captureStates(Material::Single, DrawPass::Scene).raster.CullMode, D3D11_CULL_BACK);
    CHECK_EQ(captureStates(Material::Single, DrawPass::Reflection).raster.CullMode, D3D11_CULL_FRONT);
    CHECK_EQ(captureStates(Material::Skinned, DrawPass::Scene).depth.DepthFunc, D3D11_COMPARISON_LESS_EQUAL);
    CHECK_EQ(captureSampler(6).AddressU, D3D11_TEXTURE_ADDRESS_CLAMP);
    CHECK_EQ(captureSampler(0).AddressU, D3D11_TEXTURE_ADDRESS_WRAP);
}

C5R_TEST(draw_one_block) {
    const std::string exe = test::exePath();
    if (exe.empty()) test::skip("C5R_EXE not set");
    lmt::Install& in = lmt::install(true);
    CHECK_OK(in.libStatus);
    Device d;
    if (!d.dev) test::skip("no D3D11 device");
    BuildingPrograms prog;
    CHECK_OK(prog.open(gamefs::fromUtf8(exe)));
    ModelRenderer r;
    CHECK_OK(r.init(d.dev, prog, in.lib, in.files));
    CHECK_ERR(r.prepare(static_cast<uint32_t>(in.lib.files().size())), Err::BadLayout);
    const int32_t fi = in.lib.fileIndex("euro_anc_city.gr2", 1.0f);
    CHECK(fi >= 0);
    if (fi < 0) return;
    CHECK_OK(r.prepare(static_cast<uint32_t>(fi)));
    CHECK(r.prepared(static_cast<uint32_t>(fi)));
    CHECK_OK(r.prepare(static_cast<uint32_t>(fi)));   // idempotent
    const ModelFile& mf = in.lib.files()[fi];
    const ModelLibrary::Buffers* b = nullptr;
    CHECK_OK(in.lib.resident(static_cast<uint32_t>(fi), &b));
    // part 0's box from its float vertices, the world rows put it at the origin, z from 0 up; an orthographic
    // view-projection that is diagonal (the same under either matrix convention)
    const Part& p = mf.layout.parts[0];
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const uint16_t* ix = reinterpret_cast<const uint16_t*>(b->indices.data());
    for (uint32_t k = 0; k < p.key.indexCount; ++k) {
        const uint32_t v = ix[p.key.firstIndex + k] + static_cast<uint32_t>(p.key.baseVertex);
        float pos[3];
        std::memcpy(pos, b->vertices.data() + static_cast<size_t>(v) * 32, 12);
        for (int c = 0; c < 3; ++c) {
            lo[c] = std::min(lo[c], pos[c]);
            hi[c] = std::max(hi[c], pos[c]);
        }
    }
    const float e = std::max(hi[0] - lo[0], hi[1] - lo[1]) * 0.6f + 1e-3f, ez = (hi[2] - lo[2]) * 2.0f + 1e-3f;
    ModelScene s;
    s.targets.push_back(TapTarget{64, 64, 1, 28, 64, 64, 1});
    s.rows.resize(4 + 22);
    s.rows[0] = {1, 0, 0, 0};
    s.rows[1] = {0, 1, 0, 0};
    s.rows[2] = {0, 0, 1, 0};
    s.rows[3] = {-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2] + 1e-3f, 1};
    s.rows[4] = {1 / e, 0, 0, 0};       // cb1 rows 0-3: the view-projection
    s.rows[5] = {0, 1 / e, 0, 0};
    s.rows[6] = {0, 0, 1 / ez, 0};
    s.rows[7] = {0, 0, 0, 1};
    s.consts.push_back(TapConst{4, 22, 1, 1});
    DrawItem it;
    it.file = static_cast<uint32_t>(fi);
    it.part = 0;
    it.material = Material::Blocks;
    it.instanceCount = 1;
    it.instRow = 0;
    it.vsCb1 = it.psCb1 = 0;
    s.items.push_back(it);
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = 64;
    td.MipLevels = td.ArraySize = 1;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    ID3D11Texture2D *rt = nullptr, *idt = nullptr, *dt = nullptr;
    ID3D11RenderTargetView *rtv = nullptr, *idv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &rt)) && SUCCEEDED(d.dev->CreateRenderTargetView(rt, nullptr, &rtv)));
    td.Format = DXGI_FORMAT_R32_UINT;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &idt)) && SUCCEEDED(d.dev->CreateRenderTargetView(idt, nullptr, &idv)));
    td.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &dt)) && SUCCEEDED(d.dev->CreateDepthStencilView(dt, nullptr, &dsv)));
    const float clear[4] = {0, 0, 0, 0};
    d.ctx->ClearRenderTargetView(rtv, clear);
    d.ctx->ClearRenderTargetView(idv, clear);
    d.ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
    ViewInput v;
    v.rtv = rtv;
    v.dsv = dsv;
    v.idRtv = idv;
    v.viewport = {0, 0, 64, 64, 0, 1};
    EnvInput env;
    DrawReport rep;
    CHECK_OK(r.draw(d.ctx, s, v, env, &rep));
    CHECK_EQ(rep.items, 1u);
    CHECK_EQ(rep.drawn, 1u);
    CHECK_EQ(rep.skipped, 0u);
    // the id target holds 1 (item 0) where the block was drawn
    td.Format = DXGI_FORMAT_R32_UINT;
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* st = nullptr;
    CHECK(SUCCEEDED(d.dev->CreateTexture2D(&td, nullptr, &st)));
    uint32_t covered = 0, other = 0;
    if (st) {
        d.ctx->CopyResource(st, idt);
        D3D11_MAPPED_SUBRESOURCE ms;
        if (SUCCEEDED(d.ctx->Map(st, 0, D3D11_MAP_READ, 0, &ms))) {
            for (uint32_t y = 0; y < 64; ++y)
                for (uint32_t x = 0; x < 64; ++x) {
                    const uint32_t id = static_cast<const uint32_t*>(ms.pData)[y * ms.RowPitch / 4 + x];
                    covered += id == 1;
                    other += id != 0 && id != 1;
                }
            d.ctx->Unmap(st, 0);
        }
        st->Release();
    }
    CHECK(covered > 100);
    CHECK_EQ(other, 0u);
    // an item of another target is not drawn; a scene item out of range is skipped and named
    s.items[0].target = 1;
    CHECK_OK(r.draw(d.ctx, s, v, env, &rep));
    CHECK_EQ(rep.items, 0u);
    s.items[0].target = 0;
    s.items[0].part = 100000;
    CHECK_OK(r.draw(d.ctx, s, v, env, &rep));
    CHECK_EQ(rep.skipped, 1u);
    ViewInput none;
    CHECK_ERR(r.draw(d.ctx, s, none, env, &rep), Err::BadLayout);   // no render target
    for (IUnknown* u : std::initializer_list<IUnknown*>{rtv, idv, dsv, rt, idt, dt})
        if (u) u->Release();
}

// ---- ticket 5234 (fork #52): the skinned palette's own buffer, its views and the row check ----
namespace {

Float4 f4(float x, float y, float z, float w) {
    Float4 v;
    v.x = x;
    v.y = y;
    v.z = z;
    v.w = w;
    return v;
}

float halfToFloat(uint16_t h) {
    const uint32_t s = (h >> 15) & 1u, e = (h >> 10) & 31u, m = h & 1023u;
    float v;
    if (e == 0)
        v = std::ldexp(static_cast<float>(m), -24);
    else if (e == 31)
        v = m ? std::nanf("") : INFINITY;
    else
        v = std::ldexp(static_cast<float>(m | 1024u), static_cast<int>(e) - 25);
    return s ? -v : v;
}

// The 96 rows of one instance: every bone the identity moved by t (3 x 4, translation in w).
void identityBones(Float4* rows96, const float t[3]) {
    for (int b = 0; b < 32; ++b) {
        rows96[b * 3 + 0] = f4(1, 0, 0, t[0]);
        rows96[b * 3 + 1] = f4(0, 1, 0, t[1]);
        rows96[b * 3 + 2] = f4(0, 0, 1, t[2]);
    }
}

// Colour and id targets of 64 x 64, drawn once, read back.
struct Targets {
    ID3D11Texture2D *rt = nullptr, *idt = nullptr, *dt = nullptr;
    ID3D11RenderTargetView *rtv = nullptr, *idv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    explicit Targets(ID3D11Device* dev) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = td.Height = 64;
        td.MipLevels = td.ArraySize = 1;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &rt))) dev->CreateRenderTargetView(rt, nullptr, &rtv);
        td.Format = DXGI_FORMAT_R32_UINT;
        if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &idt))) dev->CreateRenderTargetView(idt, nullptr, &idv);
        td.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (SUCCEEDED(dev->CreateTexture2D(&td, nullptr, &dt))) dev->CreateDepthStencilView(dt, nullptr, &dsv);
    }
    ~Targets() {
        for (IUnknown* u : std::initializer_list<IUnknown*>{rtv, idv, dsv, rt, idt, dt})
            if (u) u->Release();
    }
    bool ok() const { return rtv && idv && dsv; }
    void clear(ID3D11DeviceContext* ctx) {
        const float c[4] = {0, 0, 0, 0};
        ctx->ClearRenderTargetView(rtv, c);
        ctx->ClearRenderTargetView(idv, c);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);
    }
    ViewInput view() const {
        ViewInput v;
        v.rtv = rtv;
        v.dsv = dsv;
        v.idRtv = idv;
        v.viewport = {0, 0, 64, 64, 0, 1};
        return v;
    }
    // The colour target's and the id target's texels (64 x 64 x 4 bytes each), tightly packed
    std::vector<uint8_t> read(ID3D11Device* dev, ID3D11DeviceContext* ctx) const {
        std::vector<uint8_t> out;
        for (ID3D11Texture2D* src : {rt, idt}) {
            D3D11_TEXTURE2D_DESC td = {};
            src->GetDesc(&td);
            td.Usage = D3D11_USAGE_STAGING;
            td.BindFlags = 0;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ID3D11Texture2D* st = nullptr;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &st))) return {};
            ctx->CopyResource(st, src);
            D3D11_MAPPED_SUBRESOURCE ms;
            if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &ms))) {
                for (uint32_t y = 0; y < 64; ++y) {
                    const uint8_t* row = static_cast<const uint8_t*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch;
                    out.insert(out.end(), row, row + 64 * 4);
                }
                ctx->Unmap(st, 0);
            }
            st->Release();
        }
        return out;
    }
};

}  // namespace

C5R_TEST(palette_check) {
    std::vector<Float4> rows(96);
    const float t[3] = {5, 6, 7};
    identityBones(rows.data(), t);
    CHECK_EQ(checkPaletteBlock(rows.data(), 0xFFFFFFFFu).nonFiniteBones, 0u);
    CHECK_EQ(checkPaletteBlock(rows.data(), 0xFFFFFFFFu).zeroBones, 0u);
    CHECK_EQ(checkPaletteBlock(nullptr, 0xFFFFFFFFu).zeroBones, 0u);
    // bone 3 all zero, bone 7 a NaN, bone 9 an infinity: counted only when the mask uses them
    for (int r = 0; r < 3; ++r) rows[3 * 3 + r] = f4(0, 0, 0, 0);
    rows[7 * 3 + 1].z = std::nanf("");
    rows[9 * 3 + 2].w = INFINITY;
    PaletteCheck c = checkPaletteBlock(rows.data(), 0xFFFFFFFFu);
    CHECK_EQ(c.zeroBones, 1u);
    CHECK_EQ(c.nonFiniteBones, 2u);
    c = checkPaletteBlock(rows.data(), (1u << 3));
    CHECK_EQ(c.zeroBones, 1u);
    CHECK_EQ(c.nonFiniteBones, 0u);
    c = checkPaletteBlock(rows.data(), ~((1u << 3) | (1u << 7) | (1u << 9)));
    CHECK_EQ(c.zeroBones, 0u);
    CHECK_EQ(c.nonFiniteBones, 0u);
    CHECK_EQ(checkPaletteBlock(rows.data(), 0u).nonFiniteBones, 0u);
}

C5R_TEST(skinned_bone_mask) {
    // four vertices of 28 bytes: weights at 8, bone indices at 12
    std::vector<uint8_t> v(4 * 28, 0);
    // vertex vi's j-th (weight, bone)
    auto set = [&](int vi, int j, int weight, int bone) {
        v[static_cast<size_t>(vi * 28 + 8 + j)] = static_cast<uint8_t>(weight);
        v[static_cast<size_t>(vi * 28 + 12 + j)] = static_cast<uint8_t>(bone);
    };
    set(0, 0, 255, 2);
    set(1, 0, 128, 5);
    set(1, 1, 127, 6);
    set(2, 0, 0, 9);     // bone 9 weighted 0: not used
    set(2, 1, 255, 1);
    set(3, 0, 255, 40);  // bone 40: outside the 96 rows, not in the mask
    const uint16_t ix16[] = {0, 1, 2, 3};
    MeshKey k;
    k.firstIndex = 0;
    k.indexCount = 3;
    k.baseVertex = 0;
    CHECK_EQ(skinnedBoneMask(v.data(), v.size(), reinterpret_cast<const uint8_t*>(ix16), sizeof ix16, 2, k),
             (1u << 2) | (1u << 5) | (1u << 6) | (1u << 1));
    k.indexCount = 4;
    CHECK_EQ(skinnedBoneMask(v.data(), v.size(), reinterpret_cast<const uint8_t*>(ix16), sizeof ix16, 2, k),
             (1u << 2) | (1u << 5) | (1u << 6) | (1u << 1));
    const uint32_t ix32[] = {0, 1};
    k.firstIndex = 0;
    k.indexCount = 2;
    k.baseVertex = 1;   // vertices 1 and 2
    CHECK_EQ(skinnedBoneMask(v.data(), v.size(), reinterpret_cast<const uint8_t*>(ix32), sizeof ix32, 4, k),
             (1u << 5) | (1u << 6) | (1u << 1));
    k.baseVertex = 3;   // vertex 3 (bone 40 only) and vertex 4 (does not exist: skipped)
    CHECK_EQ(skinnedBoneMask(v.data(), v.size(), reinterpret_cast<const uint8_t*>(ix32), sizeof ix32, 4, k), 0u);
    CHECK_EQ(skinnedBoneMask(v.data(), v.size(), reinterpret_cast<const uint8_t*>(ix32), sizeof ix32, 3, k), 0u);
    CHECK_EQ(skinnedBoneMask(nullptr, 0, nullptr, 0, 2, k), 0u);
}

// The default route (Own) and the old one (Rows) give the same colour and id pixels for a library skinned part with two
// instances; Own keeps one view across draws and makes none again; a non-finite used bone skips the item, an all-zero
// one is drawn and counted.
C5R_TEST(skinned_palette_routes_same_pixels) {
    const std::string exe = test::exePath();
    if (exe.empty()) test::skip("C5R_EXE not set");
    lmt::Install& in = lmt::install(true);
    CHECK_OK(in.libStatus);
    Device d;
    if (!d.dev) test::skip("no D3D11 device");
    BuildingPrograms prog;
    CHECK_OK(prog.open(gamefs::fromUtf8(exe)));
    // the first laid-out file with a skinned part of at least 30 indices
    int32_t fi = -1;
    uint32_t pi = 0;
    for (size_t f = 0; f < in.lib.files().size() && fi < 0; ++f) {
        const ModelFile& mf = in.lib.files()[f];
        if (!mf.ok) continue;
        for (size_t p = 0; p < mf.layout.parts.size(); ++p)
            if (mf.layout.parts[p].skinned && mf.layout.parts[p].key.indexCount >= 30) {
                fi = static_cast<int32_t>(f);
                pi = static_cast<uint32_t>(p);
                break;
            }
    }
    CHECK(fi >= 0);
    if (fi < 0) return;
    const ModelFile& mf = in.lib.files()[fi];
    const Part& part = mf.layout.parts[pi];
    // the part's box from its skinned vertices (POSITION half4 at 0) and the bones it uses
    const ModelLibrary::Buffers* b = nullptr;
    CHECK_OK(in.lib.resident(static_cast<uint32_t>(fi), &b));
    if (!b) return;
    const uint32_t mask = skinnedBoneMask(b->skinnedVertices.data(), b->skinnedVertices.size(), b->indices.data(),
                                          b->indices.size(), mf.layout.indexBytes, part.key);
    CHECK(mask != 0u);
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t k = 0; k < part.key.indexCount; ++k) {
        const size_t at = static_cast<size_t>(part.key.firstIndex) + k;
        uint32_t ix = 0;
        if (mf.layout.indexBytes == 2) {
            uint16_t s;
            std::memcpy(&s, b->indices.data() + at * 2, 2);
            ix = s;
        } else {
            std::memcpy(&ix, b->indices.data() + at * 4, 4);
        }
        const size_t vtx = static_cast<size_t>(static_cast<int64_t>(ix) + part.key.baseVertex);
        uint16_t h[3];
        std::memcpy(h, b->skinnedVertices.data() + vtx * 28, 6);
        for (int c = 0; c < 3; ++c) {
            lo[c] = std::min(lo[c], halfToFloat(h[c]));
            hi[c] = std::max(hi[c], halfToFloat(h[c]));
        }
    }
    const float e = std::max(hi[0] - lo[0], hi[1] - lo[1]) * 0.6f + 1e-3f, ez = (hi[2] - lo[2]) * 2.0f + 1e-3f;
    const float t0[3] = {-(lo[0] + hi[0]) / 2, -(lo[1] + hi[1]) / 2, -lo[2] + 1e-3f};
    const float t1[3] = {t0[0] + e * 0.3f, t0[1], t0[2]};   // the second instance moved right
    ModelScene s;
    s.targets.push_back(TapTarget{64, 64, 1, 28, 64, 64, 1});
    s.rows.resize(2 * 96 + 22);
    identityBones(&s.rows[0], t0);
    identityBones(&s.rows[96], t1);
    s.rows[192] = f4(1 / e, 0, 0, 0);   // cb1 rows 0-3: the view-projection
    s.rows[193] = f4(0, 1 / e, 0, 0);
    s.rows[194] = f4(0, 0, 1 / ez, 0);
    s.rows[195] = f4(0, 0, 0, 1);
    s.consts.push_back(TapConst{192, 22, 1, 1});
    DrawItem it;
    it.file = static_cast<uint32_t>(fi);
    it.part = pi;
    it.material = Material::Skinned;
    it.instanceCount = 2;
    it.instRow = 0;
    it.vsCb1 = it.psCb1 = 0;
    s.items.push_back(it);
    EnvInput env;
    Targets tOwn(d.dev), tRows(d.dev);
    CHECK(tOwn.ok() && tRows.ok());
    if (!tOwn.ok() || !tRows.ok()) return;

    ModelRenderer r;
    CHECK_OK(r.init(d.dev, prog, in.lib, in.files));
    CHECK_OK(r.prepare(static_cast<uint32_t>(fi)));
    CHECK(r.paletteBuffer() == PaletteBuffer::Own);   // the default
    DrawReport rep;
    tOwn.clear(d.ctx);
    CHECK_OK(r.draw(d.ctx, s, tOwn.view(), env, &rep));
    CHECK_EQ(rep.drawn, 1u);
    CHECK_EQ(rep.paletteViewsMade, 1u);
    CHECK_EQ(r.paletteViews(), 1u);
    CHECK_EQ(rep.paletteNonFinite + rep.paletteZeroBones, 0u);
    const std::vector<uint8_t> own = tOwn.read(d.dev, d.ctx);
    tOwn.clear(d.ctx);
    CHECK_OK(r.draw(d.ctx, s, tOwn.view(), env, &rep));   // the same range again: the view is kept, none made
    CHECK_EQ(rep.paletteViewsMade, 0u);
    CHECK_EQ(r.paletteViews(), 1u);
    CHECK(tOwn.read(d.dev, d.ctx) == own);

    r.setPaletteBuffer(PaletteBuffer::Rows);
    tRows.clear(d.ctx);
    CHECK_OK(r.draw(d.ctx, s, tRows.view(), env, &rep));
    CHECK_EQ(rep.drawn, 1u);
    CHECK_EQ(rep.paletteViewsMade, 0u);
    const std::vector<uint8_t> rows = tRows.read(d.dev, d.ctx);
    CHECK_EQ(own.size(), static_cast<size_t>(2 * 64 * 64 * 4));
    CHECK(rows == own);
    // the id target holds 1 (item 0) where the part was drawn, on both routes
    uint32_t covered = 0;
    for (size_t k = 64 * 64 * 4; k + 4 <= own.size(); k += 4) {
        uint32_t id;
        std::memcpy(&id, &own[k], 4);
        covered += id == 1;
    }
    CHECK(covered > 50);

    // a NaN in a used bone of instance 0: the item is not drawn (both routes), counted once per instance
    r.setPaletteBuffer(PaletteBuffer::Own);
    uint32_t used = 0;
    while (!(mask & (1u << used))) ++used;
    ModelScene bad = s;
    bad.rows[used * 3].x = std::nanf("");
    CHECK_OK(r.draw(d.ctx, bad, tOwn.view(), env, &rep));
    CHECK_EQ(rep.drawn, 0u);
    CHECK_EQ(rep.paletteNonFinite, 1u);
    CHECK_EQ(rep.paletteBadFile, fi);
    r.setPaletteBuffer(PaletteBuffer::Rows);
    CHECK_OK(r.draw(d.ctx, bad, tRows.view(), env, &rep));
    CHECK_EQ(rep.drawn, 0u);
    // an all-zero used bone of instance 1: drawn, counted
    r.setPaletteBuffer(PaletteBuffer::Own);
    ModelScene zero = s;
    for (int k = 0; k < 3; ++k) zero.rows[96 + used * 3 + k] = f4(0, 0, 0, 0);
    CHECK_OK(r.draw(d.ctx, zero, tOwn.view(), env, &rep));
    CHECK_EQ(rep.drawn, 1u);
    CHECK_EQ(rep.paletteZeroBones, 1u);
    CHECK_EQ(rep.paletteNonFinite, 0u);
    // a scene whose rows grow past the buffer: the buffer is made anew and its views go with it
    ModelScene big = s;
    big.rows.resize(s.rows.size() + 70000);
    CHECK_OK(r.draw(d.ctx, big, tOwn.view(), env, &rep));
    CHECK_EQ(rep.drawn, 1u);
    CHECK_EQ(rep.paletteViewsMade, 1u);
    CHECK_EQ(r.paletteViews(), 1u);
    // palette rows outside the row block: skipped, not drawn
    ModelScene shortRows = s;
    shortRows.items[0].instanceCount = 3;
    CHECK_OK(r.draw(d.ctx, shortRows, tOwn.view(), env, &rep));
    CHECK_EQ(rep.drawn, 0u);
    CHECK_EQ(rep.skipped, 1u);
}

C5R_TEST_MAIN
