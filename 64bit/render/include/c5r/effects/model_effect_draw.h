// c5r/effects/model_effect_draw.h - ticket 4791 (epic 0042 C4b E6, route S stage B): the D3D11 draw of the model
// effects (model_effects.h): the FX meshes of a model-only VisEffect repacked from its .gr2, their maps by register,
// the EXE's own FX programs found in the player's EXE by SHA-256 digest, one draw per mesh group and instance with the
// measured states of FxReadings (W255's capture, 2026-12-06, #32161 on 4791). effects-formats.md 17.
//
// Nothing from the game is in this file or its .cpp (D83): the meshes, maps and programs are read from the player's
// install and EXE at run time; the programs are named by digests only. Off by default (server.cfg render_model_effects,
// D255): nothing here runs while the key is 0.
//
// First cut [I]: FXShader (rigid) meshes are drawn at the instance's world; FXShader_Skinned meshes take the instance's
// world for every bound bone (the rest pose; the 15 animated references are not posed yet: STATE-4791.md). Meshes of
// other shader sets (SimpleShader, BuildingShader), materials whose modes are outside the census and materials with maps
// past layer 1 (the 2-layer program cannot draw them; the EXE's program for them is not known) are skipped and counted,
// not guessed.
#pragma once
#include <d3d11.h>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "c5models/art.h"
#include "c5models/effect_xml.h"
#include "c5models/gr2.h"
#include "c5r/effects/model_effects.h"
#include "c5r/status.h"
#include "c5r/units/draw.h"

namespace c5r { namespace shaders { class ShaderSection; } }

namespace c5r { namespace effects {

// ---------------------------------------------------------------------------------------------- the programs
// Lower-case hex SHA-256 of the DXBC containers (build 4390913). The renderer finds them by digest in the EXE it is given.
// Vertex programs [L, #32161: the tread's VS is the rigid one W251 digested]. Pixel program [L]: the tread is drawn by a
// 2-layer program (PS cb0 rows 0-5, s0-s5, t0-t5), NOT the 5-layer container W251 read statically (cb1, s0-s14,
// t0-t14), which this code does not use.
extern const char* const kFxRigidVsSha256;
extern const char* const kFxSkinnedVsSha256;
extern const char* const kFxPsSha256;   // the 2-layer pixel program
constexpr int kFxPsLayers = 2;
constexpr int kFxPsMaps = 6;            // t0-t5 = layer k: 3k base, 3k + 1 scroll, 3k + 2 alpha lookup; s0-s5
constexpr uint32_t kFxCbRows = 8;       // VS / PS cb0: rows 0-3 world, rows 4-5 times, rows 6-7 unused (written 0)

// ---------------------------------------------------------------------------------------------- vertex streams
// The server's streams for the FX vertex programs' inputs. Rigid [L, the tread's draw]: 32 bytes, POSITION R32G32B32 at
// 0 (read as xyzw, w = 1), NORMAL R32G32B32 at 12, TEXCOORD R32G32 at 24, the EXE's own repack of the .gr2's 60-byte
// vertex. Skinned [I, not captured]: the same, then BLENDWEIGHT xyz (the program renormalises over three) and
// BLENDINDICES as four bytes (uint; palette rows 3 x index).
constexpr uint32_t kFxRigidStride = 32;     // POSITION f32x3, NORMAL f32x3, TEXCOORD f32x2
constexpr uint32_t kFxSkinnedStride = 48;   // + BLENDWEIGHT f32x3 (offset 32), BLENDINDICES u8x4 (offset 44)
constexpr uint32_t kFxPaletteBones = 32;    // skinned VS cb0: 32 bones x 3 rows

struct FxGroup {
    uint32_t first = 0, count = 0;   // indices
    int material = -1;               // index into FxModel::materials (-1: none, not drawn)
};
struct FxMesh {
    std::string name;
    bool skinned = false;
    uint32_t vertex_count = 0;
    std::vector<uint8_t> vertices;   // vertex_count x (kFxRigidStride or kFxSkinnedStride)
    std::vector<uint32_t> indices;
    std::vector<FxGroup> groups;
    uint32_t bones = 0;              // bone bindings (palette slots 0 .. bones - 1)
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
};
// Repacks one .gr2 mesh: positions and normals through the file's basis at scale 1 (c5m::unit_basis, the units' rule;
// the model's fScale goes into the world matrix, fxWorld), uv from TextureCoordinates0. `skinned` picks the stream.
// False with why when a needed component is missing or the mesh binds more than 32 bones.
bool repackFxMesh(const c5m::FileInfo& f, const c5m::Mesh& m, bool skinned, FxMesh& out, std::string* why);

struct FxModel {
    std::string gr2;                      // lower-case bare file name
    std::vector<FxMaterial> materials;    // the file's Materials order
    std::vector<FxMapSlots> slots;        // per material
    std::vector<FxMesh> meshes;           // the meshes drawn
    std::vector<std::string> skipped;     // meshes not drawn and why
};

// ---------------------------------------------------------------------------------------------- the effect's art
struct ModelEffectPart {
    std::string model;                    // ART_DEF_MEFFECT_*
    std::string gr2;                      // lower-case bare file name of the .fxsxml's mesh
    std::vector<std::string> textures;    // the .fxsxml's texture list (fxMapSlots' fallback)
    float fscale = 1;                     // fxPositiveOrOne(fScale)
    float scroll_time = 1;                // fxPositiveOrOne(fScrollTime)
    bool animated = false;                // the reference carries <Animation> (not posed in the first cut)
};
struct ModelEffectArt {
    std::string effect;
    M4 local;                             // effectLocal(def): the VisEffect's Transform
    float duration = 0;                   // fBaseDuration x fBaseDurationScale (at least 0; effects-formats.md 1)
    std::vector<ModelEffectPart> parts;
};
// A model-only VisEffect (isModelOnlyEffect) resolved to its models. False with why otherwise.
bool resolveModelEffect(const c5m::EffectLibrary& lib, c5m::FileProvider& files, const std::string& effect,
                        ModelEffectArt& out, std::string* why);

// ---------------------------------------------------------------------------------------------- the renderer
struct FxDrawStats {
    size_t instances = 0;          // instances drawn (at least one draw)
    size_t draws = 0;              // DrawIndexed calls
    size_t unknown_effects = 0;    // instances whose effect was not added
    size_t skipped_groups = 0;     // groups without an FX material or with modes outside the census
    size_t skipped_layers = 0;     // groups whose material has maps past layer 1 (no known program for them)
};
// The six maps the 2-layer program reads, from the material's 15 slots: layer 0 as it is; layer 1 as it is, or, when
// the material binds nothing in layer 1, layer 0 again (the tread's t3-t5 are t0-t2's views [L]). False when a map past
// layer 1 is bound.
bool fxTwoLayerMaps(const FxMapSlots& s, std::string out[kFxPsMaps]);

class ModelEffectRenderer {
public:
    ModelEffectRenderer(c5m::FileProvider& files, const c5m::StringDatabase* strings);
    ~ModelEffectRenderer();
    ModelEffectRenderer(const ModelEffectRenderer&) = delete;
    ModelEffectRenderer& operator=(const ModelEffectRenderer&) = delete;

    // The three FX programs from the EXE's .shader section by digest. NotFound naming the digest that is absent.
    Status openPrograms(const shaders::ShaderSection& sec);
    // The same from DXBC containers (tests).
    Status openFromBlobs(const std::vector<std::vector<uint8_t>>& blobs);
    bool programsOpen() const { return !rigidVs_.empty() && !skinnedVs_.empty() && !ps_.empty(); }

    // Resolves `effect` and loads its models and their maps (once per effect; the models once per file). False with
    // why (the effect is then not drawn; a later call tries again).
    bool addEffect(const c5m::EffectLibrary& lib, const std::string& effect, std::string* why);
    const ModelEffectArt* art(const std::string& effect) const;
    const FxModel* model(const std::string& gr2) const;

    // Shaders, layouts, states (under the readings `r`), constant buffers, and the buffers and textures of every model
    // added so far (call again after addEffect on the same device: only what is new is made).
    Status create(ID3D11Device* dev, const FxReadings& r = kFxReadingsMeasured);

    // Draws every instance of `set` into the pass (its RTV, DSV, viewport; VS cb2 = its cb1, the units' camera layout),
    // after the units. One cb0 for VS (rigid) and PS: rows 0-3 fxWorld, rows 4-5 fxPsB1(fxTimes(age, part's
    // fScrollTime)) [L]; skinned: VS cb0 = the same world in every bound bone's palette rows [I], PS cb0 as rigid.
    // Binds its own shaders, layout, states and slots; leaves them bound.
    Status draw(ID3D11DeviceContext* ctx, const ModelEffectSet& set, const units::PassDesc& pass,
                FxDrawStats* stats = nullptr);
    void release();

private:
    bool loadModel(const std::string& gr2, std::string* why);

    c5m::FileProvider& files_;
    FxReadings readings_ = kFxReadingsMeasured;
    const c5m::StringDatabase* strings_ = nullptr;
    units::ModelCache textures_;          // the maps, decoded and uploaded by the units' cache (D85)
    std::vector<uint8_t> rigidVs_, skinnedVs_, ps_;
    std::map<std::string, ModelEffectArt> arts_;
    std::map<std::string, std::unique_ptr<FxModel>> models_;
    ID3D11Device* dev_ = nullptr;
    ID3D11VertexShader* vsRigid_ = nullptr;
    ID3D11VertexShader* vsSkinned_ = nullptr;
    ID3D11PixelShader* psFx_ = nullptr;
    ID3D11InputLayout* layoutRigid_ = nullptr;
    ID3D11InputLayout* layoutSkinned_ = nullptr;
    ID3D11Buffer* cbPalette_ = nullptr;   // skinned VS b0: 96 rows
    ID3D11Buffer* cbCamera_ = nullptr;    // VS b2: the pass's cb1
    ID3D11Buffer* cbFx_ = nullptr;        // rigid VS b0 and PS b0: kFxCbRows rows (world, times)
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11RasterizerState* raster_ = nullptr;
    std::map<int, ID3D11BlendState*> blend_;          // by alpha mode
    std::map<int, ID3D11DepthStencilState*> depth_;   // by z mode
};

}}  // namespace c5r::effects
