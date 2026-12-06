// ui_art.h - the compositor's UI art switch: recognise the game's interface textures by pixel hash, substitute the size in use at bind.
// SPDX-License-Identifier: GPL-3.0-or-later
// Written 2026-12-06 for this repository; design: the UI art at 2x design, section 5.5 (the art switch). Compiled into
// shell_composite.dll and shell/tests/ui_art_test.exe (tested there on a WARP device with synthetic stores only).
//
// - Recording (any thread): UiArt_OnCreateTex2D after a successful CreateTexture2D records a qualifying texture (initial data,
//   DEFAULT or IMMUTABLE usage, no CPU access, R8G8B8A8_TYPELESS, no render-target or depth bind, 1 mip, array size 1, a size in
//   some store) whose level 0 hash (UiArtFmt::HashRows) is in a loaded store; UiArt_OnCreateSRV records each view of it. Each
//   recorded texture and view carries one lifetime object (SetPrivateDataInterface, GUID {8d3f6c1a-5b2e-4f7d-9a41-c6e2b07d3f58})
//   whose final Release drops its record, so a reused address is never mistaken for an old object. The registry holds no
//   reference to a game object. State is scoped to the device of the first UiArt_OnCreateTex2D call; other devices pass through.
// - Switching (render thread, once per Present): UiArt_Tick loads the target size's art for every recorded texture, publishes
//   the view -> substitute table in one step, then rebinds the immediate context's pixel-shader slots holding an original or an
//   old substitute. A texture recorded while a size is in use loads its art when its first view is recorded.
// - Binding (any thread): UiArt_BeginBind / UiArt_EndBind around the PSSetShaderResources trampoline, and on the immediate context
//   UiArt_AfterImmediateBind, which keeps a reference on each substituted original for the rebind at a switch.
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
	bool listMisses;                     // log "ui art: miss <hash> <w>x<h>" for each qualifying texture in no store
};
void UiArt_SetEnv(const UiArtEnv& env);

// Reads <storeRoot>\<pct>\index.bin for each size (UiArtFmt::kSizes). Returns the number of sizes loaded; each refusal is logged
// with ParseIndex's message (a missing index is not a refusal: that size was not built). Call it before the hooks call in: the
// stores are read without a lock afterwards.
int UiArt_LoadStores();
// The sizes UiArt_LoadStores loaded, ascending, at most max of them into out; returns how many were written.
int UiArt_LoadedSizes(int* out, int max);

// The size whose art to use: the largest built pct with pct <= appliedPct; 0 when appliedPct <= 100 or none qualifies.
// appliedPct is UiScale_AppliedPct() (client height / layout height in percent, rounded down; 0 while no layout is written).
int UiArtPickPct(LONG appliedPct, const int* built, int n);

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
// texture is dropped, since its hash no longer stands for its pixels.
void UiArt_OnWrite(ID3D11Resource* r);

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
};
UiArtCounts UiArt_Counts();

// The device is going (or the swap chain changed devices): every art object, table, record and slot reference is released and the
// device forgotten; the stores stay loaded. Call it on the thread that owns the immediate context.
void UiArt_ReleaseDevice();

// The switch went off at run time (ui_art=0, or a fault): UiArt_Tick(d, immediate, 0), so the immediate context's slots get the
// game's originals back, then UiArt_ReleaseDevice. Every record goes too: with the switch off the creation and write hooks may
// be off, so a texture written meanwhile would otherwise get its art from before the write when the switch is on again. Only
// textures created after that are recorded (in the game: the next load). Safe to call again or with nothing recorded; call it
// on the thread that owns the immediate context.
void UiArt_SwitchOff(ID3D11Device* d, ID3D11DeviceContext* immediate);

// ---- for the tests --------------------------------------------------------------------------------------------------------
// Forgets everything (UiArt_ReleaseDevice, then the stores, counters and key map). Lifetime objects still
// attached to live objects are ignored when they go.
void UiArt_ResetForTest();
// Every texture and view pointer is turned into its registry and table key through map (null: the pointer itself), so a test can
// make a new object take an old one's key deterministically.
void UiArt_SetKeyMapForTest(void* (*map)(void* obj));
int UiArt_ViewCountForTest();   // views recorded now
