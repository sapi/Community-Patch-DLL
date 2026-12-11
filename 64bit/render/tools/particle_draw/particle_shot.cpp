// particle_shot.cpp - c5r_particle_shot (epic 0042, ticket 4790, E5): one VisEffect of the install simulated by 4789's
// emitters (particle_effects.h) and drawn with the EXE's own Fork programs (particle_draw.h) into an offscreen target
// (hardware device, else WARP) at given times; one PNG per time. DIAGNOSTIC: the pictures stay outside git (COMMON 27,
// D83: they are made from the player's files).
//
//   c5r_particle_shot --effect NAME --out DIR [--game DIR] [--exe PATH] [--times 0.5,1,2] [--size 512] [--dist 300]
//                     [--any] [--seed N] [--warp] [--scale S] [--duration D]
//   --scale: the record's scale (live: the figure's member Scale, about 0.13); --duration D: a one-shot of D s (0: the
//   effect's own duration) instead of a lasting instance (W288).
//   --move VX,VY,VZ: the record moves at this world velocity (units a second) from the origin, so a strip shows its
//   trail (5359); each time also prints the strips and segments drawn and the face-the-emitter items' origins.
//   c5r_particle_shot --list    (every VisEffect with particles: particle-only or mixed, each emitter's set / blend / facing)
//
// --game / --exe default to C5R_GAME_DIR / C5R_EXE. --any takes the particle parts of any VisEffect (models, children
// and sounds are left out; the product takes particle-only effects). The camera looks at the origin from the south,
// pitched 45 degrees, at --dist world units (a 60-degree perspective). Prints per time: live particles, draw items,
// draws, quads and the drawn pixel count. Exit 0 ok; 2 usage; 3 inputs (install, EXE, effect); 4 device or draw.
#include <d3d11.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "c5r/effects/particle_draw.h"
#include "c5r/effects/particle_effects.h"
#include "c5r/effects/projectile_model.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5r/shaders/shadersection.h"
#include "c5r/units/art.h"

using namespace c5r::effects;

namespace {

// ---------------------------------------------------------------------------------------------- a minimal PNG writer
// RGBA8, zlib "stored" blocks (no compression): enough for diagnostic pictures without a third-party library.
uint32_t crcTable[256];
void crcInit() {
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crcTable[n] = c;
    }
}
uint32_t crc(const uint8_t* p, size_t n, uint32_t c = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; ++i) c = crcTable[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c;
}
void be32(std::vector<uint8_t>& o, uint32_t v) {
    o.push_back(static_cast<uint8_t>(v >> 24));
    o.push_back(static_cast<uint8_t>(v >> 16));
    o.push_back(static_cast<uint8_t>(v >> 8));
    o.push_back(static_cast<uint8_t>(v));
}
void chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
    be32(o, static_cast<uint32_t>(data.size()));
    const size_t at = o.size();
    o.insert(o.end(), type, type + 4);
    o.insert(o.end(), data.begin(), data.end());
    be32(o, crc(o.data() + at, o.size() - at) ^ 0xFFFFFFFFu);
}
bool writePng(const std::string& path, uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba) {
    crcInit();
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), rgba.begin() + static_cast<size_t>(y) * w * 4, rgba.begin() + static_cast<size_t>(y + 1) * w * 4);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t at = 0; at < raw.size() || at == 0;) {
        const size_t n = std::min<size_t>(raw.size() - at, 65535);
        const bool last = at + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n));
        z.push_back(static_cast<uint8_t>(~n >> 8));
        z.insert(z.end(), raw.begin() + at, raw.begin() + at + n);
        at += n;
        if (last) break;
    }
    be32(z, (b << 16) | a);
    std::vector<uint8_t> o = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    be32(ihdr, w);
    be32(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk(o, "IHDR", ihdr);
    chunk(o, "IDAT", z);
    chunk(o, "IEND", {});
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(o.data(), 1, o.size(), f) == o.size();
    return std::fclose(f) == 0 && ok;
}

template <class T> void rel(T*& p) {
    if (p) p->Release();
    p = nullptr;
}
std::string env(const char* n) {
    const char* v = std::getenv(n);
    return v ? v : "";
}
std::vector<float> parseTimes(const std::string& s) {
    std::vector<float> t;
    size_t at = 0;
    while (at <= s.size()) {
        const size_t k = s.find(',', at);
        const std::string part = s.substr(at, k == std::string::npos ? std::string::npos : k - at);
        if (!part.empty()) t.push_back(std::strtof(part.c_str(), nullptr));
        if (k == std::string::npos) break;
        at = k + 1;
    }
    return t;
}
std::string safeName(std::string s) {
    for (auto& c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-')) c = '_';
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    std::string effect, out, game = env("C5R_GAME_DIR"), exe = env("C5R_EXE"), times = "0.5,1,2";
    int size = 512;
    float dist = 300;
    bool any = false, warp = false, list = false;
    uint64_t seed = 1;
    float recScale = 1, duration = -1;   // W288: the record's scale (a figure's member Scale live); a one-shot's duration
    float move[3] = {0, 0, 0};           // 5359: the record's world velocity
    bool moveOk = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--effect") effect = next();
        else if (a == "--out") out = next();
        else if (a == "--game") game = next();
        else if (a == "--exe") exe = next();
        else if (a == "--times") times = next();
        else if (a == "--size") size = std::atoi(next().c_str());
        else if (a == "--dist") dist = std::strtof(next().c_str(), nullptr);
        else if (a == "--seed") seed = std::strtoull(next().c_str(), nullptr, 10);
        else if (a == "--scale") recScale = std::strtof(next().c_str(), nullptr);
        else if (a == "--duration") duration = std::strtof(next().c_str(), nullptr);
        else if (a == "--move") {
            const std::string m = next();
            moveOk = std::sscanf(m.c_str(), "%f,%f,%f", &move[0], &move[1], &move[2]) == 3 && std::isfinite(move[0]) &&
                     std::isfinite(move[1]) && std::isfinite(move[2]);
        }
        else if (a == "--any") any = true;
        else if (a == "--list") list = true;
        else if (a == "--warp") warp = true;
        else {
            std::fprintf(stderr, "unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    const std::vector<float> ts = parseTimes(times);
    if ((!list && (effect.empty() || out.empty())) || game.empty() || exe.empty() || ts.empty() || size < 16 || size > 4096 ||
        !(dist > 0) || !(recScale > 0) || !std::isfinite(recScale) || !std::isfinite(duration) || !moveOk) {
        std::fprintf(stderr, "usage: c5r_particle_shot --effect NAME --out DIR [--game DIR] [--exe PATH] [--times a,b]"
                             " [--size N] [--dist D] [--any] [--seed N] [--warp] [--scale S] [--duration D]"
                             " [--move VX,VY,VZ]\n");
        return 2;
    }
    c5r::gamefs::GameFiles gf;
    if (!gf.open(c5r::gamefs::fromUtf8(game)).ok()) {
        std::fprintf(stderr, "the install does not open\n");
        return 3;
    }
    c5r::units::GameFilesProvider files(gf);
    c5m::EffectLibrary lib;
    std::string err;
    if (!loadInstallEffects(gf, files, lib, err)) {
        std::fprintf(stderr, "effects: %s\n", err.c_str());
        return 3;
    }
    if (list) {   // every VisEffect with particles: name, particle-only, emitters, set / blend / facing per emitter
        for (const std::string& n : lib.names(c5m::FxKind::VisEffect)) {
            ParticleEffectArt a;
            std::string w;
            if (!resolveParticleEffect(lib, files, n, a, &w, false)) continue;
            c5m::ResolvedEffect re;
            c5m::FxSubstitutions subs;
            subs.set_terrain("DIRT").set_base_terrain("DIRT").set_weapon("");
            const bool only = lib.resolve(files, n, subs, re, nullptr) && isParticleOnlyEffect(re);
            std::printf("%s\t%s\t%zu", n.c_str(), only ? "particle-only" : "mixed", a.emitters.size());
            for (const ParticleEmitterArt& e : a.emitters)
                std::printf("\t%d/%s/%s", static_cast<int>(e.style.set), forkBlendName(e.style.blend),
                            forkFacingName(e.style.facing));
            std::printf("\n");
        }
        return 0;
    }
    ParticleEffectArt art;
    if (!resolveParticleEffect(lib, files, effect, art, &err, !any)) {
        std::fprintf(stderr, "effect: %s\n", err.c_str());
        return 3;
    }
    c5r::shaders::ShaderSection sec;
    c5r::Status s = sec.open(c5r::gamefs::fromUtf8(exe));
    ParticleRenderer r(files);
    if (s.ok()) s = r.openPrograms(sec);
    if (!s.ok()) {
        std::fprintf(stderr, "programs: %s\n", s.str().c_str());
        return 3;
    }
    std::printf("effect %s: %zu emitters (%zu refused), duration %.3f s, FOWMask %d\n", effect.c_str(),
                art.emitters.size(), art.refused.size(), art.duration, art.fowMask);
    std::printf("  VisEffect Scale %.3f (the system scale's factor)\n", art.visScale);
    for (const ParticleEmitterArt& e : art.emitters)
        std::printf("  %s/%s: set %d, blend %s%s, facing %s, builder %s%s%s, TANGENT.y %.3f, %zu frame textures, t1 %s\n",
                    e.psb.c_str(), e.name.c_str(), static_cast<int>(e.style.set), forkBlendName(e.style.blend),
                    e.style.blendKnown ? "" : " (field above 7: the state bound before)", forkFacingName(e.style.facing),
                    forkBuilderName(e.style.builder), e.style.velocityStreak ? ", velocity streak" : "",
                    e.style.facesEmitter ? ", faces the emitter" : "", e.style.tangentY,
                    e.style.textures.size(), e.style.aux.empty() ? "(white default)" : e.style.aux.c_str());

    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = E_FAIL;
    if (!warp) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev,
                                      nullptr, &ctx);
    if (FAILED(hr)) {
        warp = true;
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    }
    if (FAILED(hr)) {
        std::fprintf(stderr, "no D3D11 device\n");
        return 4;
    }
    s = r.create(dev);
    if (s.ok())   // item 6 of 5.14.2: t0 and t1 as they are bound, against the .dds header
        for (const ParticleEmitterArt& e : art.emitters) {
            for (const std::string& t : e.style.textures) std::printf("  t0 %s\n", r.describeTexture(t).c_str());
            if (!e.style.aux.empty()) std::printf("  t1 %s\n", r.describeTexture(e.style.aux).c_str());
        }
    const UINT W = static_cast<UINT>(size), H = static_cast<UINT>(size);
    ID3D11Texture2D *rt = nullptr, *ds = nullptr, *stg = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = W;
    td.Height = H;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    D3D11_TEXTURE2D_DESC dd = td;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (s.ok() && (FAILED(dev->CreateTexture2D(&td, nullptr, &rt)) || FAILED(dev->CreateRenderTargetView(rt, nullptr, &rtv)) ||
                   FAILED(dev->CreateTexture2D(&dd, nullptr, &ds)) || FAILED(dev->CreateDepthStencilView(ds, nullptr, &dsv)) ||
                   FAILED(dev->CreateTexture2D(&sd, nullptr, &stg))))
        s = c5r::Status::fail(c5r::Err::Device, "the offscreen target");
    int rc = 0;
    if (!s.ok()) {
        std::fprintf(stderr, "device: %s\n", s.str().c_str());
        rc = 4;
    }
    // the camera: south of the origin, pitched 45 degrees (the sweep's, effects-server.md 5.13)
    const float r2 = 0.70710678f, pi = 3.14159265f;
    float view[16] = {1, 0, 0, 0, 0, r2, r2, 0, 0, r2, -r2, 0, 0, 0, 0, 1};
    const float eye[3] = {0, -dist * r2, dist * r2};
    for (int c = 0; c < 3; ++c) view[12 + c] = -(eye[0] * view[c] + eye[1] * view[4 + c] + eye[2] * view[8 + c]);
    float proj[16] = {};
    const float ys = 1.0f / std::tan(pi / 6), zn = 1.0f, zf = 10000.0f;
    proj[0] = ys;
    proj[5] = ys;
    proj[10] = zf / (zf - zn);
    proj[11] = 1;
    proj[14] = -zn * zf / (zf - zn);
    ForkPass pass;
    pass.rtv = rtv;
    pass.dsv = dsv;
    pass.viewport.Width = static_cast<float>(W);
    pass.viewport.Height = static_cast<float>(H);
    pass.viewport.MaxDepth = 1;
    pass.view = forkView(view, proj);

    ParticleEffectSet set;
    set.addArt(art);
    ParticleEffectStart st;
    st.handle = 1;
    st.effect = effect;
    st.lasting = duration < 0;   // W288: --duration D runs it as a one-shot of D seconds (0: the effect's own)
    st.duration = duration < 0 ? 0.0f : (duration > 0 ? duration : art.duration);
    st.scale = recScale;
    st.seed = seed;
    std::printf("  record scale %.3f, %s\n", recScale,
                st.lasting ? "lasting" : ("one-shot of " + std::to_string(st.duration) + " s").c_str());
    set.start(st);
    const float dt = 1.0f / 30.0f;
    float now = 0;
    std::vector<uint8_t> px(static_cast<size_t>(W) * H * 4);
    const bool moving = move[0] != 0 || move[1] != 0 || move[2] != 0;
    if (moving) std::printf("  the record moves at (%.1f, %.1f, %.1f) a second\n", move[0], move[1], move[2]);
    for (size_t k = 0; k < ts.size() && rc == 0; ++k) {
        while (now + dt * 0.5f < ts[k]) {
            if (moving) {   // 5359: the record's place at the end of this tick
                M4 w;
                w.m[12] = move[0] * (now + dt);
                w.m[13] = move[1] * (now + dt);
                w.m[14] = move[2] * (now + dt);
                set.move(1, w, PlotSight::Visible);
            }
            set.tick(dt);
            now += dt;
        }
        std::vector<DrawItem> items;
        set.collect(items);
        for (const DrawItem& it : items)   // 5359: where face-the-emitter particles look from
            if (it.style && it.style->facesEmitter && it.draws && !it.draws->empty())
                std::printf("  t %.3f s: a face-the-emitter item (%zu particles), origin (%.2f, %.2f, %.2f)\n", ts[k],
                            it.draws->size(), it.emitter.origin.x, it.emitter.origin.y, it.emitter.origin.z);
        sortBackToFront(items, pass.view);
        const float clear[4] = {0.15f, 0.15f, 0.15f, 1.0f};
        ctx->ClearRenderTargetView(rtv, clear);
        ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        ForkDrawStats fs;
        s = r.draw(ctx, items, pass, DrawOptions(), &fs);
        if (!s.ok()) {
            std::fprintf(stderr, "draw: %s\n", s.str().c_str());
            rc = 4;
            break;
        }
        ctx->CopyResource(stg, rt);
        D3D11_MAPPED_SUBRESOURCE ms = {};
        if (FAILED(ctx->Map(stg, 0, D3D11_MAP_READ, 0, &ms))) {
            rc = 4;
            break;
        }
        size_t changed = 0;
        for (UINT y = 0; y < H; ++y) {
            const uint8_t* row = static_cast<const uint8_t*>(ms.pData) + static_cast<size_t>(y) * ms.RowPitch;
            std::memcpy(&px[static_cast<size_t>(y) * W * 4], row, W * 4);
            for (UINT x = 0; x < W; ++x)
                if (row[4 * x] != 38 || row[4 * x + 1] != 38 || row[4 * x + 2] != 38) ++changed;
        }
        ctx->Unmap(stg, 0);
        size_t live = 0;
        for (const auto& kv : set.instances())
            for (const auto& e : kv.second.emitters) live += e ? e->live() : 0;
        char name[64];
        std::snprintf(name, sizeof(name), "_t%05d.png", static_cast<int>(std::lround(ts[k] * 1000)));
        const std::string path = out + "/" + safeName(effect) + name;
        const bool wrote = writePng(path, W, H, px);
        std::printf("t %.3f s: live %zu, items %zu, draws %zu, quads %zu, no texture %zu, no program %zu, blend unknown"
                    " %zu, builder not drawn %zu, at rest %zu, faces emitter %zu, strips %zu (segments %zu), t1 gradient"
                    " %zu (missing %zu), pixels %zu (%s) -> %s%s\n", ts[k], live, items.size(), fs.draws, fs.quads,
                    fs.noTexture, fs.noProgram, fs.blendUnknown, fs.builderNotDrawn, fs.restDropped, fs.facesEmitter,
                    fs.strips, fs.segments, fs.auxBound, fs.auxMissing, changed, warp ? "WARP" : "hardware",
                    path.c_str(), wrote ? "" : " (NOT WRITTEN)");
        if (!wrote) rc = 3;
    }
    r.release();
    rel(stg);
    rel(dsv);
    rel(ds);
    rel(rtv);
    rel(rt);
    rel(ctx);
    rel(dev);
    return rc;
}
