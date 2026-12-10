// ui_art.h - the compositor's UI art switch: recognise the game's interface textures by pixel hash, substitute the size in use at bind.
// SPDX-License-Identifier: GPL-3.0-or-later
// Written 2026-12-06 for this repository; design: the UI art at 2x design, section 5.5 (the art switch). Compiled into
// shell_composite.dll and shell/tests/ui_art_test.exe (tested there on a WARP device with synthetic stores only).
//
// - Recording (any thread): UiArt_OnCreateTex2D after a successful CreateTexture2D records a qualifying texture (initial data for
//   every level, DEFAULT or IMMUTABLE usage, no CPU access, R8G8B8A8_TYPELESS or BC1/BC2/BC3_TYPELESS, no render-target, depth or
//   UAV bind, any mip count, array size 1, a size in some store) whose level 0 hash (UiArtFmt::HashRows, or HashBlocks for BC) is
//   in a loaded store under its (hash, w, h, format) with the texture's mip count; UiArt_OnCreateSRV records each view of it. Each
//   recorded texture and view carries one lifetime object (SetPrivateDataInterface, GUID {8d3f6c1a-5b2e-4f7d-9a41-c6e2b07d3f58})
//   whose final Release drops its record, so a reused address is never mistaken for an old object. The registry holds no
//   reference to a game object. State is scoped to the device of the first UiArt_OnCreateTex2D call; other devices pass through.
// - Block-compressed and mipped originals (the design's 5.8 fixes 2 and 3; written 2026-12-07): the substitute is always an
//   R8G8B8A8_TYPELESS texture with every level of its file (one, or the output size's whole chain when the original is mipped).
//   Each view's description is mapped once, when it is recorded: BCn_UNORM to R8G8B8A8_UNORM, BCn_UNORM_SRGB to
//   R8G8B8A8_UNORM_SRGB, the R8G8B8A8 view formats unchanged, and a view of the whole chain (MostDetailedMip 0, MipLevels -1 or the
//   original's count) to the substitute's whole chain. Any other view (part of the chain, another format) is recorded without a
//   substitute: counted (viewsRefused) and logged once per texture.
// - Log: one line at every switch ("ui art: size <pct>%: N textures switched in M ms, K not in the store, F failed, decode D ms",
//   D the time spent decoding codec-1 files, added up over the decode threads, then " on T threads", or " inline" when the switch
//   decoded on its own thread; or "ui art: off: ..."); with listMisses, each miss a UI draw samples
//   (UiArt_NoteUiDraw) and the map-draw audit (UiArt_NoteNonUiDraw).
// - Store files (Task 22): codec 0 (raw levels) and codec 1 (ui_art_codec.h: filtered, XPRESS_HUFF, checked) both load; Cabinet.dll
//   is loaded at run time from System32 only. Without it (Windows 7) a codec-1 file is a failed load, and the session logs "ui art:
//   codec 1 needs Windows 8 or later; N textures without art" once.
// - Decoding (Task 24): a switch reads and decodes its files on min(4, processors - 1) threads (ui_art_pipeline.h), at most 128 MiB
//   of buffers reserved at once (one texture larger than that alone), every buffer freed at the switch's end; the textures are made
//   on the switch's thread in order as their files are ready, so the log lines, counts and failures are those of a serial switch.
//   No exception leaves a decode thread: a decode buffer that cannot be allocated (or any exception there) fails that texture
//   alone, logged "<file>: decode buffers: out of memory" (or "decode failed (exception)"), never as out of video memory.
// - Switching (render thread, once per Present): UiArt_Tick loads the target size's art for every recorded texture, publishes
//   the view -> substitute table in one step, then rebinds the immediate context's pixel-shader slots holding an original or an
//   old substitute. A texture recorded while a size is in use loads its art when its first view is recorded.
// - Binding (any thread): UiArt_BeginBind / UiArt_EndBind around the PSSetShaderResources trampoline, and on the immediate context
//   UiArt_AfterImmediateBind, which keeps a reference on each substituted original for the rebind at a switch.
// - Recognition at first bind (the design's 5.8 fix 1; written 2026-12-07): textures the game created before this DLL loaded (the
//   base icon font FontIcons, made in the front end before mod activation) are never seen at creation.
//   - The marker: every texture decided about carries private data under its own GUID {3b7e91d4-0c6a-4f25-8e13-5d9a2f64c7b0}
//     ("checked"): each creation the hooks see that is not recorded (also the compositor's own creations and its art), each
//     texture checked at a bind and not recorded, and each recorded texture dropped by a write. A texture is read back at most once.
//   - UiArt_NoteBind (any thread, any context, before BeginBind): for each bound view that a pointer cache does not know, the view
//     is looked up in the registry, then its texture: a view of a recorded texture is recorded on the spot (so BeginBind substitutes
//     it at this very bind); a texture neither recorded nor marked is queued with this view and its description. The cache
//     (1024 view pointers, direct-mapped) holds only views that are settled (recorded, or their texture marked); every view the
//     creation hook sees is evicted from it, so an address reused by a new view is never taken for the old one. A view whose
//     texture is only queued is not cached, so it is looked at again at its next bind (and recorded then, once its texture is).
//   - The queue: at most kUiArtQueueCap entries, one per texture (deduplicated by texture). An entry HOLDS A REFERENCE on the
//     texture and the view until it is checked, dropped or released by UiArt_ReleaseDevice: the check must copy the texture on the
//     render thread, and only a reference makes that safe while the game may free it on another thread (a lifetime object would
//     only report the death; taking a reference from a raw pointer then could touch an object whose destruction is under way). A
//     texture the game frees while queued is thus checked as usual; if it is recorded, our release is its last and its lifetime
//     object drops the record. A full queue counts the refusal and caches nothing, so the texture is queued at a later bind.
//   - UiArt_CheckQueued (render thread, immediate context, own flag set, before UiArt_Tick): an entry whose description cannot match
//     (ArtDescCould in ui_art.cpp, one predicate shared with the creation check: an original's format, any mip count, DEFAULT or
//     IMMUTABLE, no CPU access, no render-target, depth or UAV bind, array size 1, a store size) is marked at no cost: DYNAMIC and
//     STAGING textures are never read back. At most maxPerFrame others are copied (level 0 only, to a 1-level staging texture of
//     the same format: a BC one's block rows are hashed at the mapped pitch) to staging textures, mapped and hashed. A hit
//     records the texture and the queued view (with art at once when a size is in use, and the immediate context's slots holding
//     the view are rebound to it); a miss marks it. The written-later rule holds from the recording on.
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <string>

// ---- the composite's services ---------------------------------------------------------------------------------------------
struct UiArtEnv
{
	void (*log)(const char* fmt, ...);   // one line of the composite's log (may be null: nothing logged)
	int* (*ownFlag)();                   // the calling thread's "our own D3D call" flag (t_inComposite), or null
	std::wstring storeRoot;              // <root>\<pct>\index.bin and <root>\<pct>\<hash>_<w>x<h>.uia
	bool listMisses;                     // log "ui art: miss <hash> <w>x<h>" for each qualifying texture in no store that a UI draw
	                                     // samples, and run the map-draw audit (UiArt_OnDraw)
	// The UI-draw test (ui_scale.h: UiBias_IsUiDraw, UiBias_VsCount, UiBias_DescribeDraw), used only by UiArt_OnDraw (may be null:
	// no miss list, no audit). uiDrawKnown: non-zero once a UI draw can be told at all (a UI vertex shader is known).
	bool (*isUiDraw)(ID3D11DeviceContext* c);
	LONG (*uiDrawKnown)();
	void (*describeDraw)(ID3D11DeviceContext* c, char* buf, size_t n);   // the audit line's detail (may be null)
	UiArtEnv() : log(nullptr), ownFlag(nullptr), listMisses(false), isUiDraw(nullptr), uiDrawKnown(nullptr), describeDraw(nullptr) {}
};
void UiArt_SetEnv(const UiArtEnv& env);

// Reads <storeRoot>\<pct>\index.bin for each size (UiArtFmt::kSizes). Returns the number of sizes loaded; each refusal is logged
// with ParseIndex's message (a missing index is not a refusal: that size was not built). Call it before the hooks call in: the
// stores are read without a lock afterwards.
int UiArt_LoadStores();
// The sizes UiArt_LoadStores loaded, ascending, at most max of them into out; returns how many were written.
int UiArt_LoadedSizes(int* out, int max);

// The size whose art to use: the largest built pct with pct <= appliedPct; 0 when appliedPct <= 100 or none qualifies.
// appliedPct is UiScale_AppliedPct() (the scale used in percent: the size chosen, or the cap rounded down; 0 while no layout
// is written).
int UiArtPickPct(LONG appliedPct, const int* built, int n);
// With ui_art_linear (the art drawn through linear-filtered samplers, ui_scale.h UiBias_SetLinear): at a scale between whole
// sizes (applied % 100 != 0: 125, 150, 175 ...) the smallest built whole size above it (150 -> 200), so the art is shrunk by
// the sampler rather than drawn 1:1 at half-pixel offsets; a whole scale, or none built above, as UiArtPickPct.
int UiArtPickPctWhole(LONG appliedPct, const int* built, int n);

// After a successful CreateTexture2D (created non-null) / CreateShaderResourceView. A null created (a validation call), a call
// with *ownFlag() set, or a call from another device records nothing. The view's description is taken from the created view
// (GetDesc), so a null vd is stored as the texture's default view.
void UiArt_OnCreateTex2D(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* td, const D3D11_SUBRESOURCE_DATA* sd, ID3D11Texture2D* created);
void UiArt_OnCreateSRV(ID3D11Device* d, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC* vd, ID3D11ShaderResourceView* created);

// The PSSetShaderResources hook: BeginBind copies in[0..n) into b->views with the substitutes applied (each AddRef'd into
// b->held) and returns whether any changed; the caller then passes b->views to the trampoline and calls EndBind, which releases
// b->held. False, copying nothing, when in is null, start + n exceeds the slot count, *ownFlag() is set or no size is in use.
// b->nHeld is always set, so EndBind is safe after either answer.
struct UiArtBind
{
	UINT n;
	ID3D11ShaderResourceView* views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
	ID3D11ShaderResourceView* held[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
	UINT nHeld;
};
bool UiArt_BeginBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in, UiArtBind* b);
void UiArt_EndBind(UiArtBind* b);
// On the IMMEDIATE context only, after the trampoline and before EndBind (substituted: BeginBind's answer): each slot in
// [start, start + n) drops the reference it held on a game view, and a slot whose view was substituted takes one on the game's
// original, so a switch can bind the original again from a reference of its own. Call it on the thread that owns the immediate
// context; nothing with *ownFlag() set.
void UiArt_AfterImmediateBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in, bool substituted, const UiArtBind* b);

// A write into r after its creation (UpdateSubresource, CopyResource, CopySubresourceRegion or Map as a destination): a recorded
// texture is dropped, since its hash no longer stands for its pixels, and marked, so no bind queues it again. A texture waiting
// in the bind queue is taken out of it (its references released) and marked the same way.
void UiArt_OnWrite(ID3D11Resource* r);

// ---- recognition at first bind (the design's 5.8 fix 1; see the note at the top) -------------------------------------------
const int kUiArtQueueCap = 256;        // textures waiting for a check
// Readbacks per Present. 4: the ~11 R8G8B8A8 interface textures a session makes before the DLL loads (about 33 once block-
// compressed and mipped originals qualify) are all recognised within 3 (9) frames of their first bind, while one frame never
// stalls on more than four small copies (all copies are issued before the first Map, so the GPU is waited on once).
const int kUiArtChecksPerFrame = 4;
// In the PSSetShaderResources hook, before UiArt_BeginBind, on any context and thread: queues the textures of views in[0..n) that
// are neither recorded nor marked, and records a view of a recorded texture. Nothing with in null, start + n past the slot
// count, *ownFlag() set or no store loaded. The bind itself is not changed.
void UiArt_NoteBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in);
// From the Present tick, before UiArt_Tick, on the thread that owns the immediate context, with *ownFlag() set: up to maxPerFrame
// queued textures read back and recorded or marked; those whose description cannot match marked without a readback. One log line
// per batch that took anything from the queue. Calls from another device do nothing (the first call latches it, as UiArt_Tick).
void UiArt_CheckQueued(ID3D11Device* d, ID3D11DeviceContext* immediate, int maxPerFrame);

// The map-draw audit (the design's 5.8 fix 4; only with listMisses, i.e. ui_art_misses=1): views[0..n) are the pixel-shader
// slots bound at a draw that ui_scale does not count as a UI draw (UiBias_IsUiDraw). Each substitute among them is logged once
// per texture hash for the session: "ui art: non-ui draw <hash> <w>x<h>" (a map or 3D texture that got art: add it to the
// generator's name rule). Nothing with n past the slot count, views null, no size in use or listMisses off. Any thread.
// c (may be null): the draw's context, described in the line by env.describeDraw ("ui art: non-ui draw <hash> <w>x<h> (<detail>)").
void UiArt_NoteNonUiDraw(UINT n, ID3D11ShaderResourceView* const* views, ID3D11DeviceContext* c = nullptr);
// The miss list (Task 21; only with listMisses): views[0..n) are the pixel-shader slots bound at a UI draw. Each view's texture that
// qualified and is in no store (it carries the miss note CountMiss attached) is listed once per hash for the session: "ui art: miss
// <hash> <w>x<h>". A miss is thus listed only for a texture a UI draw samples, so 3D and terrain textures that qualify by description
// (block-compressed, mipped) are counted (notInStore) but not listed. Any thread.
void UiArt_NoteUiDraw(UINT n, ID3D11ShaderResourceView* const* views);
// At every draw (the composite's draw hooks, only while listMisses): env.isUiDraw first (it learns the UI vertex shaders, also at 1x
// with no mip bias); a UI draw lists its misses (UiArt_NoteUiDraw), and while a size is in use and env.uiDrawKnown() any other draw
// is audited (UiArt_NoteNonUiDraw; before a UI vertex shader is known every draw would read as a map draw). Reads the first
// kUiArtDrawSlots pixel-shader slots. Nothing with *ownFlag() set. Without draw hooks (hook_units=0) nothing is listed.
const UINT kUiArtDrawSlots = 16;
void UiArt_OnDraw(ID3D11DeviceContext* c);
bool UiArt_InUse();   // a size is in use (a lock-free read: the audit's quick refusal in the draw hooks)
// Bit i set when views[i] (i < n, at most 32) is a substitute of the current size (ui_art_linear's per-draw test: those slots get
// a linear-filtered sampler). 0 with views null or no size in use. Any thread; the table under its shared lock.
unsigned UiArt_SubstituteMask(UINT n, ID3D11ShaderResourceView* const* views);

// Once per Present on the adopted swap chain's device, after the layout tick: when targetPct (UiArtPickPct's answer) differs from
// the last one asked for, switches to it (a size whose store is not loaded, or 0, means no art), then rebinds the immediate
// context's pixel-shader slots: the current substitute, or the game's original from the slot's own reference
// (UiArt_AfterImmediateBind), or null when the slot holds an old substitute and no reference to its original. The first Tick
// latches the device when no texture has been seen yet; calls from another device do nothing.
void UiArt_Tick(ID3D11Device* d, ID3D11DeviceContext* immediate, int targetPct);
int UiArt_CurrentPct();   // the size whose art is in use (0: none)

struct UiArtCounts
{
	LONG recorded;           // textures recorded now
	LONG switched;           // size switches done
	LONG notInStore;         // qualifying textures whose hash is in no loaded store
	LONG failed;             // textures left without a substitute by a failure (file missing or damaged, creation refused)
	LONG substitutedBinds;   // BeginBind calls that substituted at least one view
	LONG droppedWritten;     // recorded textures dropped by a write
	LONG oom;                // loads stopped by out of memory or a removed device
	LONG checkedAtBind;      // textures queued at a bind and read back (UiArt_CheckQueued)
	LONG recordedAtBind;     // of those, recorded
	LONG refusedAtBind;      // textures queued at a bind and marked by their description, without a readback
	LONG queueFull;          // textures not queued because the queue was full (queued at a later bind)
	LONG recordedTotal;      // textures recorded since the start (recorded: those alive now); never lowered by a release
	LONG viewsRefused;       // views of recorded textures that get no substitute (a part of the chain, or a view format not mapped)
	LONG nonUiDraw;          // texture hashes logged by the map-draw audit (UiArt_NoteNonUiDraw)
	LONG missAtUiDraw;       // texture hashes listed as a miss at a UI draw (UiArt_NoteUiDraw)
	LONG artBefore;          // textures that had art until the last switch (a game ends with the switch off: its art in use)
	LONG artBeforeBc;        // of those, block-compressed originals
	LONG artBeforeMipped;    // of those, mipped originals (more than one level)
};
UiArtCounts UiArt_Counts();
// The game-end line's "recorded during the game": textures recorded (recordedTotal's growth) since the previous call, or since the
// start for the first call, so each game's count covers its front end, load and play. Each call starts the next count from now.
LONG UiArt_TakeGameRecorded();

// The device is going (or the swap chain changed devices): every art object, table, record, slot reference and queued texture is
// released, the bind cache emptied and the device forgotten; the stores stay loaded. Call it on the thread that owns the immediate
// context.
void UiArt_ReleaseDevice();

// The switch went off at run time (ui_art=0, or a fault): UiArt_Tick(d, immediate, 0), so the immediate context's slots get the
// game's originals back, then UiArt_ReleaseDevice. Every record goes too: with the switch off the creation and write hooks may
// be off, so a texture written meanwhile would otherwise get its art from before the write when the switch is on again. Turned on
// again, textures created after that are recorded, and the others (not marked) are checked with their content at their next bind.
// The queue goes too. Safe to call again or with nothing recorded; call it on the thread that owns the immediate context.
void UiArt_SwitchOff(ID3D11Device* d, ID3D11DeviceContext* immediate);

// ---- for the tests --------------------------------------------------------------------------------------------------------
// Forgets everything (UiArt_ReleaseDevice, then the stores, counters and key map). Lifetime objects still
// attached to live objects are ignored when they go.
void UiArt_ResetForTest();
// Every texture and view pointer is turned into its registry and table key through map (null: the pointer itself), so a test can
// make a new object take an old one's key deterministically.
void UiArt_SetKeyMapForTest(void* (*map)(void* obj));
int UiArt_ViewCountForTest();   // views recorded now
int UiArt_QueueCountForTest();  // textures queued now
// Codec 1 (Task 22): Cabinet.dll is found through load (null: UiArtCodec::LoadSystem, System32 only) the first time a codec-1
// file is read after this call or UiArt_ResetForTest (which puts LoadSystem back), so a test can simulate Cabinet missing.
namespace UiArtCodec { struct Api; }
void UiArt_SetCodecLoaderForTest(bool (*load)(UiArtCodec::Api* out));
// Task 24: the decode threads of a switch (0: every file decoded on the switch's own thread; -1: the default,
// min(4, processors - 1)).
void UiArt_SetDecodeThreadsForTest(int n);
struct UiArtDecodeStats
{
	unsigned threads;   // the last switch's decode threads (0: on its own thread)
	size_t peakBytes;   // the most the last switch's decode buffers held at once
	LONG liveBytes;     // decode buffers allocated now, by every load (0 between loads)
};
UiArtDecodeStats UiArt_DecodeStatsForTest();
// Called on the switch's thread for texture i of a switch (in order), once its file is decoded and before its texture is made;
// returning true treats that texture as out of video memory (the switch stops there). Null: none.
void UiArt_SetLoadHookForTest(bool (*hook)(size_t item));
// Called on the decode thread (or the switch's thread, inline) as texture i of a switch starts its read and decode. It may throw
// (an exception on a decode thread fails only that texture); returning 1 makes that texture's decode buffers fail to allocate.
// Null: none. UiArt_ResetForTest puts back the defaults of every Task 24 hook (threads, load and prepare hooks, art counter).
void UiArt_SetPrepareHookForTest(int (*hook)(size_t item));
// With on, every art texture made from then carries a counter: UiArt_ArtAliveForTest is how many of them are alive.
void UiArt_CountArtForTest(bool on);
LONG UiArt_ArtAliveForTest();
