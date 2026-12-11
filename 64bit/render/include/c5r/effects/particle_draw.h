// c5r/effects/particle_draw.h - ticket 4790 (E5 of epic 0042, route S stage B): the Fork particles drawn by the server
// with the EXE's own Fork programs. Own code, GPL-3.0-or-later. Written only from the knowledge base
// (research/05-graphics-composition/effects-server.md 5.1, 5.9, 5.11.1 and 5.13; D83): no EXE code, no game data. The
// programs are found in the player's EXE at run time by the SHA-256 digests of shell/common/fork_programs.h; the
// textures and the emitter blocks are read from the player's install.
//
// Marks: [C] counted or captured (5.1, 5.9, 5.13's correlation), [C 5.14] settled by 5289's static read of stock's quad
// writer (effects-server.md 5.14.1 / 5.14.2; stage 3, W283, 2026-12-07), [I] a choice of this file where the knowledge
// base is silent. The DrawOptions seams keep their defaults, which 5.14.2 confirmed. [C records]: ticket 5359's rules
// (5.15) from 4788 a3's tap of stock's own vertex and index buffers: the strip, face the emitter, the list order.
//
// The draw (5.1 [C]): one 68-byte vertex x 4 per particle, all four with the particle's centre (the vertex program
// expands the quad), an R16 index list of 6 per quad, cb1 (VS and PS, 128 bytes) = view rows 0-3 and projection rows
// 4-7, t0 the particle texture, t1 AuxSampler0; blend on with alpha ONE / ZERO, colour by the emitter's mode; depth
// LESS_EQUAL without depth write; no culling; pass 0 only.
#pragma once
#include <d3d11.h>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5models/psb.h"
#include "c5r/effects/particles.h"
#include "c5r/status.h"

namespace c5r { namespace shaders { class ShaderSection; } }
namespace c5r { namespace units { class ModelCache; } }

namespace c5r { namespace effects {

// ---------------------------------------------------------------------------------------------- the draw-side fields
// Block-relative offsets (5.13's correlation over 223 single-assigned emitters [C]).
namespace forkf {
constexpr uint32_t kBlend = 0x21C;         // u32: the colour blend mode (ForkBlend, 0-7)
constexpr uint32_t kVolume = 0x290;        // u32: 1 = a FakeVolume-family emitter (exactly the blocks with a .txt slot)
constexpr uint32_t kBuilder = 0x1F9;       // byte: the quad builder (ForkBuilder) [C 5.14]
// Bits of +0x178 [C 5.14.1]. The emitter's axes, first match in this order: 0x08, 0x10, 0x20, 0x40, the locks.
constexpr uint32_t kFacingSide = 0x08;     // A (0, 0, 1), R (0, 1, 0), N (1, 0, 0)
constexpr uint32_t kFacingUpright = 0x10;  // A (0, 0, 1), R (1, 0, 0), N (0, 1, 0)
constexpr uint32_t kFacingGround = 0x20;   // A (0, 1, 0), R (1, 0, 0), N (0, 0, 1)
constexpr uint32_t kFacingEmitter = 0x40;  // A, R, N = the emitter's placed x, z, y axes (normalised)
constexpr uint32_t kLockX = 0x800000;      // A = the emitter's x (normalised), N = the camera's back, R = A x N
constexpr uint32_t kLockY = 0x1000000;     // ... its y
constexpr uint32_t kLockZ = 0x2000000;     // ... its z
constexpr uint32_t kFacingMask = kFacingSide | kFacingUpright | kFacingGround | kFacingEmitter | kLockX | kLockY | kLockZ;
constexpr uint32_t kFaceEmitter = 0x80000;     // per particle: faces the emitter's origin (5359 [C records])
constexpr uint32_t kVelocityStreak = 0x4000000;   // per particle (without 0x80000): A = the velocity, a streak
constexpr uint32_t kForceCorner = 0x8000000;   // forces builder 1
constexpr uint32_t kForceStrip = 0x40000000;   // forces builder 2
constexpr uint32_t kStyleEnd = 0x294;      // a block must hold at least this many bytes for the style
}  // namespace forkf

// The Fork shader sets (2903's material table): 45 Default, 46 Glow, 47 Brightness, 48 Mask, 49 FakeVolume.
enum class ForkSet : uint8_t { Default = 45, Glow = 46, Brightness = 47, Mask = 48, FakeVolume = 49 };
// The colour blend of +0x21C, the value itself [C 5.14.1's table; alpha ONE / ZERO, ADD in all eight]:
// 0 SRC_ALPHA / INV_SRC_ALPHA; 1 ONE / ONE; 2 SRC_ALPHA / ONE, REV_SUBTRACT; 3 ZERO / SRC_ALPHA; 4 ZERO / SRC_COLOR;
// 5 ONE / INV_SRC_COLOR; 6 SRC_ALPHA / ONE; 7 ONE / INV_SRC_ALPHA. Above 7 stock leaves the previous emitter's state
// bound: EmitterStyle::blendKnown false (blend AlphaInvAlpha as a placeholder); the renderer keeps the state bound
// before the item (AlphaInvAlpha for the first command of a draw call) and counts it.
enum class ForkBlend : uint8_t {
    AlphaInvAlpha = 0, OneOne = 1, RevSubAlphaOne = 2, ZeroSrcAlpha = 3, ZeroSrcColor = 4, OneInvSrcColor = 5,
    AlphaOne = 6, OneInvSrcAlpha = 7
};
constexpr int kForkBlends = 8;
const char* forkBlendName(ForkBlend b);
// The emitter's axes (A up, R right, N = NORMAL) by the bits of +0x178 [C 5.14.1], first match wins in the order
// Side (0x08), Upright (0x10), Ground (0x20), Emitter (0x40), LockX, LockY, LockZ; else the camera's.
enum class ForkFacing : uint8_t { Camera = 0, Upright = 1, Ground = 2, Emitter = 3, Side = 4, LockX = 5, LockY = 6, LockZ = 7 };
const char* forkFacingName(ForkFacing f);
// The quad builder by +0x1F9 [C 5.14.1]: 0 (and any value above 4) the axis quad, 1 the corner quad, 2 the strip,
// 3 a triangle, 4 not drawn; bit 0x8000000 of +0x178 forces 1, else bit 0x40000000 forces 2 (the order of the two is
// [I]: no block sets 0x8000000). The strip is built by buildStrip (ticket 5359, effects-server.md 5.15 [C records]).
// Triangle and None are not built: the item is not drawn, counted (ForkDrawStats::builderNotDrawn; the one triangle
// block is in a .psb no VisEffect names [C census], and no block has 4).
enum class ForkBuilder : uint8_t { Axis = 0, Corner = 1, Strip = 2, Triangle = 3, None = 4 };
const char* forkBuilderName(ForkBuilder b);

struct EmitterStyle {
    ForkSet set = ForkSet::Default;
    ForkBlend blend = ForkBlend::AlphaInvAlpha;
    ForkFacing facing = ForkFacing::Camera;
    ForkBuilder builder = ForkBuilder::Axis;
    bool velocityStreak = false;   // 0x4000000 without 0x80000: per particle A = the velocity [C 5.14.1]
    bool facesEmitter = false;     // 0x80000: per particle the look-at from the emitter's origin (5359 [C records])
    float tangentY = 0;            // TANGENT.y = the angle row's x (+0x1A8, degrees) in radians [C, 223 of 223]
    uint32_t blendField = 0, facingBits = 0, builderField = 0, volumeField = 0, flags = 0;   // flags: +0x178 whole
    bool blendKnown = true;        // +0x21C in 0..7
    bool setCaptured = true;       // 45 or 49: 47 and 48 were never in a capture (their .txt slot names them [I])
    bool volumeAgrees = true;      // +0x290 == 1 exactly when the block has a .txt shader slot [C]
    std::vector<std::string> textures;   // the frame textures (t0): bare lower-case names of the texture slots, in
                                         // block order, without the FakeVolume gradient (aux)
    std::string aux;               // set 49 only: the block's fx_gradient_*.dds, bound as t1 [C 5.14.2 item 3;
                                   // I: taken by its name when +0x290 = 1, the +0x294 list is not read]
    int auxSlot = -1;              // the gradient's index among the block's texture slots (0 in 338 of 338 [C])
};
// The style of one emitter block (PsbEmitter as c5m::parse_psb gives it). The set: +0x290 = 1 with the .txt slot
// fakevolume -> 49, brightness -> 47, mask -> 48 (a .txt slot of another name, or none: 49 [I]); +0x290 = 0 -> 45 (46 Glow is
// never chosen: no field names it [I]). Err::Truncated below forkf::kStyleEnd; Err::BadLayout when +0x1A8 is not finite.
Status decodeStyle(const c5m::PsbEmitter& e, EmitterStyle& out);

// ---------------------------------------------------------------------------------------------- D3D11 states [C, 5.1]
void forkBlendDesc(ForkBlend b, D3D11_BLEND_DESC& out);   // blend on; colour by b (5.14.1); alpha ONE / ZERO, ADD; mask all
void forkDepthDesc(D3D11_DEPTH_STENCIL_DESC& out);        // depth on, LESS_EQUAL, write mask ZERO, no stencil
void forkRasterDesc(D3D11_RASTERIZER_DESC& out);          // solid, no culling, depth clip on
void forkSamplerDesc(D3D11_SAMPLER_DESC& out);            // linear, wrap (5.1 "samplers linear, wrap")

// ---------------------------------------------------------------------------------------------- the vertex [C, 5.1]
constexpr uint32_t kForkStride = 68;
#pragma pack(push, 1)
struct ForkVertex {
    float pos[3];        // POSITION @0: the particle's centre (world, z up)
    uint8_t c0[4];       // COLOR0 @12: RGBA8, the colour keys at the particle's age
    uint8_t c1[4];       // COLOR1 @16: RGBA8, the emitter's tint
    float uv[2];         // TEXCOORD0 @20: the corner in the texture cell
    float tangent[4];    // TANGENT @28: (the corner's distance, style.tangentY, the particle's angle, 1)
    float binormal[3];   // BINORMAL @44: the corner's direction (per vertex; the builder's)
    float normal[3];     // NORMAL @56: N, the rotation axis (per quad)
};
#pragma pack(pop)
static_assert(sizeof(ForkVertex) == kForkStride, "the Fork vertex is 68 bytes");
// The four corners of a quad in vertex order, and the index list per quad (0-1-2, 2-1-3) [C for the corners; I for the
// order of the indices, which the capture does not fix beyond "6 per quad"].
constexpr float kForkCorners[4][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
constexpr uint16_t kForkQuadIndices[6] = {0, 1, 2, 2, 1, 3};
// A strip segment's 4 vertices (the newer particle's pair, then the older one's) and its indices [C records, 5359:
// every strip draw of 4788 a3's sweep: 0,1,2,1,2,3 per segment, 4 vertices apart].
constexpr uint16_t kForkStripIndices[6] = {0, 1, 2, 1, 2, 3};
constexpr float kForkStripCorners[4][2] = {{0, 1}, {1, 1}, {0, 0}, {1, 0}};
constexpr uint32_t kForkMaxQuadsPerDraw = 16384;   // R16 indices: 65,536 vertices (the EXE's buffer holds 16,384 quads [C])

// The camera as the Fork programs take it: the EXE's view and projection matrices (row vectors, as g_View / g_Proj),
// and the camera's world axes for the facing rules.
struct ForkView {
    M4 view, proj;
    V3 eye;      // the camera's position (world)
    V3 right;    // world direction of view-space +x
    V3 up;       // world direction of view-space +y
    V3 back;     // world direction towards the camera (view-space -z; D3DX left-handed views look along +z)
};
// From a view matrix whose upper 3 x 3 is a rotation (row vectors): eye = -T R^T, right / up / back = the columns.
ForkView forkView(const float view[16], const float proj[16]);
// The view-space depth of a point (larger = farther).
float forkDepth(const ForkView& v, const V3& p);

// The open items of 5.13, each with its default; 5.14.2 confirmed every default (the switches stay for tests).
struct DrawOptions {
    bool colour0TimesTint = false;  // [C 5.14.2 item 4] COLOR0 = the keys only; true: keys x tint
    bool binormalPerQuad = false;   // [C 5.14.2 item 1] BINORMAL per vertex; true: vertex 0's on all four
    bool sortInsideDraw = false;    // [C 5.14.2 item 5] the emitter's list order; true = back to front
    bool cbTransposed = false;      // [C 5.14.2]: cb1 rows as the EXE's matrices are stored (row vectors); true: transposed
};

// The texture cell of a frame: which texture slot and the uv rectangle (u0, v0, u1, v1). With one texture slot per
// frame (slots >= frameCount): slot frame % slots, the whole texture. With fewer slots than frames: slot 0 as a sheet of
// n x n cells, n = ceil(sqrt(frameCount)), row by row [I: 5.11.1 saw quarter cells of a 4 x 4 sheet in some emitters].
// No slot: texture -1 (the emitter is not drawn, counted).
struct FrameCell {
    int texture = -1;
    float uv[4] = {0, 0, 1, 1};
};
FrameCell frameCell(size_t textureSlots, uint32_t frameCount, uint32_t frame);

// The emitter's placed axes in the world (the rows 0, 1, 2 of its placed matrix, normalised): x, y, z; and its placed
// origin (row 3: where 0x80000's particles look from; 5359 [C records]).
struct EmitterAxes {
    V3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    V3 origin{0, 0, 0};
};
// One particle's axes (N = NORMAL, R right, A up) [C 5.14.1; 5359 C records]: the emitter-level axes of the facing
// (facingAxes), or per particle: with style.facesEmitter (0x80000) N = unit(pos - em.origin), R = unit(world x x N),
// A = N x R (a particle at the origin, or N along world x, gives zero axes: a quad of no area, as stock's records);
// with style.velocityStreak A = the velocity normalised, N = the camera's back, R = A x N. Returns false when a streak
// particle is at rest (no direction): the axes are then A = R = 0 with N the camera's back.
bool particleAxes(const ParticleDraw& d, const EmitterStyle& s, const ForkView& v, const EmitterAxes& em, V3& normal,
                  V3& right, V3& up);
// The four vertices of one particle [C 5.14.1], with w = size[0] / 2 and h = size[1] / 2 (size[] carries the size
// row). The axis quad: v0 BINORMAL +A with TANGENT.x h, v1 -R with w, v2 +R with w, v3 -A with h (A and R as they
// come). The corner quad: the unit directions of A h - R w, -(A h + R w), A h + R w, -A h + R w, TANGENT.x =
// (w + h) x 0.7071 on all four. NORMAL = N. The axes are particleAxes'. `offset` is added to the position (a wrap
// copy). The colours are clamped to 0..1 and rounded (x 255 + 0.5). Returns false (out untouched) when the quad is not
// drawn: a builder other than axis or corner, or a streak particle at rest (stock's NaN BINORMALs, which the GPU drops).
bool buildQuad(const ParticleDraw& d, const EmitterStyle& s, const ForkView& v, const EmitterAxes& em, const V3& offset,
               const FrameCell& cell, const DrawOptions& o, ForkVertex out[4]);
// The strip (builder 2) over the particles in `order` (draw order: newest first, particleOrder) [5359, C records]: one
// segment of 4 vertices per particle after the first, appended to `out`: v0 / v1 = the previous (newer) particle's
// -R / +R, v2 / v3 = this particle's -R / +R; each pair with its own particle's POSITION (+ offset), COLOR0 / COLOR1,
// TANGENT (w = size[0] / 2, TANGENT.y, its angle, 1) and NORMAL; TEXCOORD0 (u0, v1), (u1, v1), (u0, v0), (u1, v0) of
// the cell (the whole texture in every strip block of the install: one frame each [C census]). R and N as particleAxes
// gives them, R as it comes (a lock's R is not normalised); a streak particle at rest keeps BINORMAL 0 (a pinch: stock's
// strips write 0 there, not NaN [C records]). Returns the segments appended (particles - 1; 0 for fewer than 2).
size_t buildStrip(const std::vector<ParticleDraw>& draws, const std::vector<uint32_t>& order, const EmitterStyle& s,
                  const ForkView& v, const EmitterAxes& em, const V3& offset, const FrameCell& cell, const DrawOptions& o,
                  std::vector<ForkVertex>& out);
// The emitter-level axes (N = NORMAL, R right, A up) for a facing [C 5.14.1]: Camera (back, right, up of the
// camera); Side, Upright, Ground (constants); Emitter (the emitter's y, z, x); LockX / LockY / LockZ (N the camera's
// back, A the emitter's x / y / z, R = A x N, not normalised).
void facingAxes(ForkFacing f, const ForkView& v, const EmitterAxes& em, V3& normal, V3& right, V3& up);

// ---------------------------------------------------------------------------------------------- fog of war
// The plot's sight for the active team (the server's PlotState) and the VisEffect's FOWMask (1 revealed, 2 visible,
// 3 both; default 2) [C 8.1's fog test; I the mapping]: Visible -> bit 2, Seen (revealed, not visible) -> bit 1,
// Unexplored -> 0. Shown when (mask & bits) != 0; always shown with the fog off.
enum class PlotSight : uint8_t { Unexplored = 0, Seen = 1, Visible = 2 };
bool fowShows(int fowMask, PlotSight s, bool fogOn);

// ---------------------------------------------------------------------------------------------- draw items and order
// One emitter's particles as one draw (one texture, one style): Fork draws an emitter per draw [C, 5.9.1 for the
// Default set; a FakeVolume emitter took 1 to 75 draws, which this code does not split [I]].
struct DrawItem {
    const std::vector<ParticleDraw>* draws = nullptr;
    const EmitterStyle* style = nullptr;
    uint32_t frameCount = 1;     // the block's +0x234 (at least 1)
    EmitterAxes emitter;         // the emitter's placed axes in the world
    V3 offset;                   // the wrap copy's offset
    float depth = 0;             // view depth of the particles' centroid (sortBackToFront fills it)
    uint64_t serial = 0;         // stable tie order (collection order)
};
// Fills depth from the particles' centroid (offset included) and sorts far to near; equal depths keep their serial order.
void sortBackToFront(std::vector<DrawItem>& items, const ForkView& v);
// The order in which an item's particles are written: stock's live list order, newest first, which is 4789's draws()
// backwards (births at the head of the EXE's list [C records, 5359]); or with sortInside far to near (stable).
void particleOrder(const std::vector<ParticleDraw>& draws, const ForkView& v, const V3& offset, bool sortInside,
                   std::vector<uint32_t>& out);

// ---------------------------------------------------------------------------------------------- the programs
// Pass 0's (VS, PS) of a set as indices into fork_programs.h's kVPForkPrograms (false for a set the table lacks).
bool forkPassZeroPrograms(ForkSet set, int& vs, int& ps);
// Lower-case hex SHA-256 of kVPForkPrograms[i] (0..11).
std::string forkProgramDigest(int i);
constexpr int kForkPrograms = 12;

// ---------------------------------------------------------------------------------------------- the renderer
struct ForkPass {
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11DepthStencilView* dsv = nullptr;
    D3D11_VIEWPORT viewport = {};
    ForkView view;
};
struct ForkDrawStats {
    size_t items = 0;            // items drawn (at least one quad)
    size_t draws = 0;            // DrawIndexed calls
    size_t quads = 0;
    size_t noTexture = 0;        // items whose texture slot is missing or does not load (not drawn)
    size_t noProgram = 0;        // items whose set's programs are not open (not drawn)
    size_t blendUnknown = 0;     // items drawn with the state bound before them for a +0x21C above 7
    size_t emptyItems = 0;       // items without particles
    size_t builderNotDrawn = 0;  // items whose builder is the triangle or 4 (not drawn)
    size_t restDropped = 0;      // streak quads at rest (no direction: not drawn)
    size_t facesEmitter = 0;     // items with 0x80000 (each particle facing the emitter's origin)
    size_t strips = 0;           // items drawn as strips (builder 2)
    size_t segments = 0;         // strip segments drawn (also in quads: a segment is 4 vertices and 6 indices)
    size_t auxBound = 0;         // set-49 items drawn with their gradient as t1
    size_t auxMissing = 0;       // set-49 items whose gradient is absent or does not load (t1 the white default)
};
class ParticleRenderer {
public:
    explicit ParticleRenderer(c5m::FileProvider& files);
    ~ParticleRenderer();
    ParticleRenderer(const ParticleRenderer&) = delete;
    ParticleRenderer& operator=(const ParticleRenderer&) = delete;

    // The twelve Fork programs from the EXE's .shader section by digest. Err::NotFound naming the first digest absent
    // (the route is then off: the caller logs it LOUD once).
    Status openPrograms(const shaders::ShaderSection& sec);
    Status openFromBlobs(const std::vector<std::vector<uint8_t>>& blobs);   // tests
    bool programsOpen() const;
    // Shaders, layouts, states, the constant buffer, t1's default and the static index buffer.
    Status create(ID3D11Device* dev);
    // A texture by bare name, decoded and uploaded once (the units' cache, D85). False when it does not load.
    bool texture(const std::string& name, ID3D11ShaderResourceView** out);
    // A texture as it is bound (diagnostic, 5.14.2 item 9): "name W x H, N mips, DXGI <format> (<name>)", or why not.
    std::string describeTexture(const std::string& name);
    // Draws the items in the given order (sort them first) into the pass, pass 0 of each item's set. Binds its own
    // shaders, layout, buffers, states and slots and leaves them bound. Items without a texture or program are counted.
    Status draw(ID3D11DeviceContext* ctx, const std::vector<DrawItem>& items, const ForkPass& pass,
                const DrawOptions& o = DrawOptions(), ForkDrawStats* stats = nullptr);
    void release();

    // t1 AuxSampler0 where no gradient is bound (45-48 [C 5.14.2 item 3: they do not sample it], a set-49 block
    // without one): an 8 x 8 RGBA8 texture of this value (default opaque white).
    void setAuxDefault(const uint8_t rgba[4]);

private:
    Status ensureVertexBuffer(ID3D11Device* dev, size_t quads);

    c5m::FileProvider& files_;
    units::ModelCache* cache_ = nullptr;
    std::vector<uint8_t> blob_[kForkPrograms];
    ID3D11Device* dev_ = nullptr;
    ID3D11VertexShader* vs_[kForkPrograms] = {};
    ID3D11PixelShader* ps_[kForkPrograms] = {};
    ID3D11InputLayout* layout_[kForkPrograms] = {};
    ID3D11Buffer* vb_ = nullptr;
    size_t vbQuads_ = 0;
    ID3D11Buffer* ib_ = nullptr;
    ID3D11Buffer* ibStrip_ = nullptr;   // kForkStripIndices per segment (5359)
    ID3D11Buffer* cb_ = nullptr;
    ID3D11BlendState* blend_[kForkBlends] = {};
    ID3D11DepthStencilState* depth_ = nullptr;
    ID3D11RasterizerState* raster_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11Texture2D* auxTex_ = nullptr;
    ID3D11ShaderResourceView* aux_ = nullptr;
    uint8_t auxRgba_[4] = {255, 255, 255, 255};
    std::map<std::string, bool> failedTextures_;
    std::vector<ForkVertex> scratch_;
};

}}  // namespace c5r::effects
