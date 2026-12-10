// ui_scale.h - UI scaling for large resolutions (ini keys ui_scale, ui_clip_scale, ui_mouse_scale, ui_mip_bias of [composite];
// experimental): research/05-graphics-composition/idea-ui-scaling.md. Written 2026-12-06 for this repository
// (GPL-3.0-or-later); the logic moved here from shell_composite.cpp unchanged, so that shell/tests/ui_scale_test.cpp can
// test it without the game. Behaviour only (D83): nothing of the EXE is copied; the clip programs are known by size and
// FNV-1a of their bytes, the EXE's objects by the composite's build table.
//
// Three parts, each driven from the composite's Present tick (UiClipTick) and its D3D11 context hooks:
//   - the layout write (ui_scale): the UIManager's layout size (+0x644/+0x648), its UI projection (+0x5F4) and the EXE's
//     g_Viewport W/H set to client / s while a game is on screen, the full size written back when it goes (UiScale*);
//   - the clip shaders (ui_clip_scale): each UI pixel shader that discards outside a rectangle of its constant buffer 0
//     gets that rectangle mapped from layout pixels to the render-target pixels of its draw's viewport, for its own
//     draws only (UiClip*);
//   - the mouse (ui_mouse_scale): the EXE's PeekMessageW import hooked, mouse messages Windows made for the game window
//     mapped from client to layout pixels (UiMouse*);
//   - the mip bias (ui_mip_bias): while a scale is in force, the UI's draws sample through copies of their samplers with
//     a mip LOD bias, so that 2x and 4x art and fonts give their sharper level at scales between (UiBias*).
// The composite keeps the parts that need its own state (the build table, the camera read, the log, SEH guards).
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

// ---- the composite's services ---------------------------------------------------------------------------------------------
struct UiScaleEnv
{
	void (*log)(const char* fmt, ...);   // one line of the composite's log (may be null: nothing logged)
	int* (*ownFlag)();                   // the calling thread's "our own D3D call" flag (t_inComposite), or null
};
void UiScale_SetEnv(const UiScaleEnv& env);

// ---- the layout write (ui_scale) ------------------------------------------------------------------------------------------
#define UISCALE_UI_LAYOUT_W 0x644u   // UIManager: the UI's layout width, height (+4)
#define UISCALE_UI_ORTHO 0x5F4u      // UIManager: the UI projection, D3DXMatrixOrthoOffCenterRH(0, W, H, 0, zn, zf)
#define UISCALE_MIN_LAYOUT_H 768     // the game's screens assume at least 768 layout pixels of height
// The layout for a client of cw x ch at pct percent (> 100): *nw x *nh, rounded; s capped so *nh stays >= 768. Returns
// the scale used (below pct / 100 when capped).
double UiScaleLayout(int32_t cw, int32_t ch, int pct, int32_t* nw, int32_t* nh);
// The UI projection for a layout of w x h; m22 (m[10]) and m32 (m[14]) depend only on zn, zf and are kept.
void UiScaleOrtho(float m[16], int32_t w, int32_t h);
// The data write: the UIManager's layout size and projection, and g_Viewport's Width, Height (vp[2], vp[3]; may be null).
void UiScaleWrite(void* ui, uint32_t* viewport, int32_t w, int32_t h);

// The end of a game: the camera's status is no guide (it stays OK in the front end), and the EXE unloads the game DLL only
// once the main menu is up, so a game is taken to be on while the camera block's map grid is valid. A game DLL unload
// also ends it, and the next scale then waits for the grid to go and come back (a new load).
struct UiScaleState
{
	bool active;        // our size is written (the game view was there)
	void* ui;           // the UIManager it was written to
	int32_t ww, wh;     // the size written there (to tell our layout from the EXE's own after the scale changes)
	LONG seenUnloads;   // the game DLL unload count last seen
	bool waitNewGame;   // the game DLL was unloaded: the next scale needs the grid to go first
	// Task 31: the load screen (UiScaleLoadClosed)
	bool loadClosed;    // the load screen of this game has closed (or the size was set in it), since its grid became valid
	uint32_t loadSeq;   // the camera block's grid seq at the last tick (the log's; a bump on a valid grid is the same game)
	bool held;          // the first write of this game was held once (UISA_HELD returned)
	uint32_t seenCloses, seenChanges;   // the proxy's counts at the last tick (0 before the first: the proxy starts at 0)
	uint8_t pending;    // a release seen with no valid grid, kept for the next one: bit 0 a close, bit 1 a size set
	uint8_t released;   // this tick released the hold: bit 0 a close, bit 1 a size set in the game (0: not this tick)
	uint32_t restarts;  // the proxy's counts went back (a game DLL reload: a new proxy starts at 0 again)
};
// Every tick, first: whether a game view is there. camView: the camera status is one of a game view (OK, NOT_MAP,
// INCONSISTENT, TORN); grid: the map grid is valid; unloads: UiMouse_GameUnloads().
bool UiScaleView(UiScaleState* s, bool camView, bool grid, LONG unloads);
// Task 32: the Present tick's gate. Returns whether the layout write runs this tick (the scale is wanted, or our size is
// still written and must go back: on || s->active), with *view UiScaleView's answer for it (false when it does not run).
// UiScaleView runs on every tick, whatever the scale: its game DLL unload and grid tracking stays current, so a size set
// in a game after an exit with the scale off is written (it waited all game for the grid to go before). Task 33: with no
// grid it also clears s->loadClosed and s->held (pending kept), so a game loaded after an exit with the scale off is held
// under its load screen when its size arrives above 100 %.
bool UiScaleGate(UiScaleState* s, bool on, bool camView, bool grid, LONG unloads, bool* view);
// Task 31: the load screen. It lays itself out once, at the layout size it finds when it opens. The map camera comes up
// under it (on the first load at load stage 8; on a reload the camera stays OK from the last game), so a scale written
// then drew the load screen laid out at the full size s times as large: the leader's portrait twice as large and its
// Continue button off screen (live run 3, both from the main menu and from inside a game). The map's own frames (the
// scene clear) are no sign of it closing: once loaded, the map is drawn under the load screen (Task 31 live run). So the
// first write of a game waits for the game's own close: Events.LoadScreenClose, which UIScaleWatch.lua reports through
// the proxy's VP64UIScale.LoadScreenClosed into the UI scale block (VPShellUiScale.loadScreenCloses, version 2).
// Fix round 1 (review): a missed close must never leave the scale off for a game, so
//   - a size set in the game (the block's changes move on) releases the hold too: the Options cannot open under the load
//     screen, and the pulldown is hidden in the front end;
//   - a release seen with no valid grid (multiplayer and hotseat close their load screen by themselves) is kept for the
//     next valid grid (pending);
//   - only the grid going invalid starts a new game here: a grid seq bump on a valid grid (the camera block's re-check
//     every 600 frames) keeps what was seen;
//   - counts that go back (a game DLL reload: the new proxy publishes 0 again) are a restart, not a close: nothing
//     released, a pending release dropped (it was the old game DLL's); what the new proxy counted past 0 counts.
// Every tick, before UiScaleDecide: grid and gridSeq from the camera block; hasCount: a version 2 block was read (false
// with no proxy block yet, or a version 1 one from an older proxy: shown on every valid grid, no hold, as before Task 31,
// and nothing kept); closes and changes: the block's loadScreenCloses and changes. Returns s->loadClosed; s->released
// tells the tick that released it (for the log).
bool UiScaleLoadClosed(UiScaleState* s, bool grid, uint32_t gridSeq, bool hasCount, uint32_t closes, uint32_t changes);
enum UiScaleAct { UISA_NONE, UISA_WRITE, UISA_WRITE_AGAIN, UISA_RESCALE, UISA_FULL_BACK, UISA_LEFT, UISA_HELD };
struct UiScaleIn
{
	bool view;              // UiScaleView's answer
	bool camOk;             // the camera status is OK (the map is drawn: the in-game UI and its add-in exist)
	bool grid;              // as for UiScaleView (only for the reason)
	void* ui;               // the UIManager now
	int32_t w, h;           // the layout it holds
	int32_t cw, ch;         // the client size
	int32_t nw, nh;         // the layout for the scale (UiScaleLayout; cw x ch while off)
	bool on;                // the scale is wanted (above 100 %); it may change during a game (plan-ui-scale-option.md 4.1)
	bool loadClosed;        // UiScaleLoadClosed's answer: the load screen of this grid has closed
	double s;               // the scale nw x nh came from (UiScaleLayout's return: pct / 100, or the cap; 1 while off)
};
// What to write this tick (the caller writes: WRITE, WRITE_AGAIN and RESCALE nw x nh, FULL_BACK cw x ch, LEFT nothing).
// RESCALE: our layout is there and the scale (or the client) changed, so nw x nh differs from it. Turning the scale off
// while active ends it as the game's end does (FULL_BACK when our layout is still there, else LEFT). *why names the end
// for FULL_BACK and LEFT. The first write waits for in.loadClosed (Task 31: the load screen stays at the full size while it is
// up); HELD (nothing written) on the first tick it waits, once per grid. Updates s->active, s->ui, s->ww, s->wh and s->held.
UiScaleAct UiScaleDecide(UiScaleState* s, const UiScaleIn& in, const char** why);
// The scale UiScaleDecide last put in force, in percent: in.s x 100, rounded down (the size chosen when not capped, 150
// for 1.5 whatever the rounding of the layout height; 140 for a cap at 1.40625, so the art store at or below the true
// scale is picked; Task 33), 0 while no layout of ours is written (off, the front end, a game DLL unload). Set by WRITE, WRITE_AGAIN and
// RESCALE, cleared by FULL_BACK and LEFT; any thread may read it (the UI art swap follows it, plan-ui-scale-option.md 7).
LONG UiScale_AppliedPct();
void UiScale_ResetApplied();   // tests

// ---- the clip shaders (ui_clip_scale) -------------------------------------------------------------------------------------
struct UiClipShader { uint32_t fnv, size; UINT reg; };
enum { kUiClipN = 33, kUiClipCbMax = 8, kUiClipShadowMax = 8, kUiClipShadowBytes = 1024 };
extern const UiClipShader kUiClip[kUiClipN];
// Task 23: the unclipped twin of each clip program, index for index (kUiTwin[k] is kUiClip[k] without its four-discard rectangle
// test and its SV_POSITION input; reg is the clip program's, unused). The EXE builds every UI program twice, with and without the
// clip, in the same effect beside the same vertex shaders; the twins are found as the clip programs are (UiClipScan,
// UiClipObjects), research/05-graphics-composition/ui-art-2x.md 11.
extern const UiClipShader kUiTwin[kUiClipN];
uint32_t UiClipFnv(const uint8_t* b, uint32_t n);
// Every table blob in the image's readable non-executable sections (a DXBC container of that size and FNV-1a), then its
// create site in the executable ones: the `push <blob>`, the call after it (within 16 bytes), and the first
// `mov [handle], ax` (66 A3) after that call (within 0x30 bytes of the push; a store before the call is the previous
// program's). handles[k] = the 16-bit handle's address inside the image (0: not found; non-zero entries are kept).
// Returns the number of programs with a handle; *blobsFound the blobs.
int UiClipScan(uintptr_t base, const UiClipShader* table, int n, uintptr_t* handles, int* blobsFound);
// Each handle's object from the EXE's PS object table (4 bytes per handle, handles below 1024), kept only when it answers
// QueryInterface for ID3D11PixelShader. Returns the number found.
int UiClipObjects(uintptr_t psTable, const uintptr_t* handles, int n, void** objs);
// The clip factor of the Present tick: back buffer / layout when the layout is smaller in one axis and not larger in the
// other; false (1, 1) otherwise.
bool UiClipFactor(UINT bw, UINT bh, int32_t w, int32_t h, float* sx, float* sy);
// One draw's transform from layout pixels to its viewport's render-target pixels: xf = { x origin, x factor, y origin,
// y factor } = { TopLeftX, Width / lw, TopLeftY, Height / lh }; no viewport (nvp 0, or a size <= 0) is the back buffer at
// (0, 0). False when there is nothing to scale (no layout, or the identity).
bool UiClipViewXf(UINT nvp, const D3D11_VIEWPORT& vp, UINT bbW, UINT bbH, LONG lw, LONG lh, float xf[4]);
// left, right, top, bottom = origin + value x factor
void UiClipScaleRect(float ltrb[4], const float xf[4]);

// The draw-time state (any thread; the shadows are per thread): the programs' objects, the layout and back buffer the tick
// read.
void UiClip_SetObjects(void* const* objs);   // kUiClipN entries (null: not found)
void UiClip_SetTwinObjects(void* const* objs);   // kUiClipN entries, kUiTwin's (null: not found); used by the mip bias only
void UiClip_SetLayout(LONG lw, LONG lh, UINT bbW, UINT bbH);
LONG UiClip_CbCount();
LONG UiClip_TakeScaled();    // clip draws scaled since the last call
// The context hooks. Pre before a draw: true when this draw's rectangle was uploaded scaled (then Post after the draw puts
// the EXE's bytes back). Map after a successful Map, Unmap before the real Unmap (the EXE's bytes are copied there).
struct UiClipSave { ID3D11Buffer* cb; const uint8_t* orig; UINT n; };
bool UiClip_Pre(ID3D11DeviceContext* c, UiClipSave* s);
void UiClip_Post(ID3D11DeviceContext* c, const UiClipSave* s);
void UiClip_Map(ID3D11DeviceContext* c, ID3D11Resource* r, UINT sub, D3D11_MAP t, const D3D11_MAPPED_SUBRESOURCE* m);
void UiClip_Unmap(ID3D11DeviceContext* c, ID3D11Resource* r, UINT sub);
// For the tests: forget the buffers, objects and this thread's shadows and map records.
void UiClip_ResetForTest();
// Task 33: the device goes (the composite's DropTarget): the constant buffers the clip draws were seen with (addresses, no
// reference held) forgotten, and every thread's shadows and map records with them (each thread drops its own at its next
// clip call), so an address reused by a new device's object is never taken for an old buffer.
void UiClip_ReleaseDevice();
// For the tests (Task 33): r as a known constant buffer, and (c, r)'s shadow set to n bytes of d, as a recycled address
// would leave them.
void UiClip_LearnForTest(void* r);
void UiClip_ShadowForTest(void* c, void* r, const void* d, UINT n);

// ---- the mip bias (ui_mip_bias; plan-ui-scale-option.md 7) ---------------------------------------------------------------
// The UI samples its art with the EXE's samplers, whose mip choice is the nearest level. With 2x (or 4x) art and fonts
// in place, a scale between the levels (1.25x, 2.5x) rounds to the coarser one: 1.25x looks like stock. While the bias
// is set, each UI draw has the samplers of its pixel-shader slots 0..kUiBiasSlots-1 replaced by cached copies with
// MipLODBias + bias (-0.49: the finer level unless the coarser one is nearly exact), and the EXE's samplers put back
// after the draw. A UI draw is one whose vertex shader is a UI vertex shader, learned in two ways:
//   - from the UI programs' draws: the clip programs (UiClip_SetObjects) and (Task 23) their unclipped twins
//     (UiClip_SetTwinObjects), whose vertex shaders the UI's other programs share (idea-ui-scaling.md 6d: "the same shader
//     without that input and test"); each context such a shader draws on is a UI context. The UI's vertex shaders read
//     constant buffers (CB0 the control's rectangles, CB1 the screen projection: ui-art-2x.md 11), so the pixel
//     shader, not the bound state, tells a UI draw from a 3D or map draw; the twins are the UI effect's own programs;
//   - (Task 21) from a draw on a UI context whose vertex shader slots hold no constant buffer: some UI vertex shaders are
//     constant-free pass-throughs (6c test 2: the vertices arrive in clip space), so such a shader that draws before any
//     clip program draws with it, or never with one, is learned at its first draw (Task 23: most UI vertex shaders are not). A 3D or map vertex shader reads its
//     transforms from a constant buffer, and a draw on any other context is never learned this way. A shader learned so is a
//     UI one only on a UI context (a post-process pass-through learned by mistake stays untouched elsewhere).
// Each way has its own list and cap (kUiBiasClipVsMax, kUiBiasCtxVsMax; a full list is logged once), so context learning can
// never take the room clip learning needs. The UI effect has 10 vertex-shader families (one compile of each per device), so the
// clip-and-twin list holds 16 (Task 23; it held 8). A full list or context table is a lock-free test: no exclusive lock per draw.
// The map's draws use their own vertex shaders and are never touched.
enum { kUiBiasSlots = 4, kUiBiasClipVsMax = 16, kUiBiasCtxVsMax = 16, kUiBiasCtxMax = 8, kUiBiasCopyMax = 64 };
struct UiBiasSave { ID3D11SamplerState* orig[kUiBiasSlots]; };
// From the Present tick: the bias wanted now (the ini's while UiScale_AppliedPct() != 0, else 0). A change releases the
// copies (they hold the old bias); 0 turns it off. Returns true when the value changed.
bool UiBias_Set(float bias);
float UiBias_Get();
// The draw hooks: Pre before a draw, true when samplers were replaced (then Post after the draw puts the EXE's back).
// Draws are biased only while the bias is set and UiScale_AppliedPct() != 0.
bool UiBias_Pre(ID3D11DeviceContext* c, UiBiasSave* s);
// The test UiBias_Pre uses, on its own (also the UI art's map-draw audit, ui_art.h): is the draw about to be made on c a UI draw,
// i.e. is its vertex shader a learned UI vertex shader? A draw with a clip program's pixel shader or its unclipped twin's, or a draw
// on a UI context with no vertex-shader constant buffer, teaches its vertex shader first. Learning happens whatever the bias; nothing else is checked
// (no scale, own-flag or bias test).
bool UiBias_IsUiDraw(ID3D11DeviceContext* c);
// The draw about to be made on c, for a diagnostic line: its vertex shader (and whether it is a UI one), the number of vertex-shader
// constant buffers bound, its pixel shader (and which clip program it is, or the twin of), whether c is a UI context, immediate or
// deferred.
void UiBias_DescribeDraw(ID3D11DeviceContext* c, char* buf, size_t n);
LONG UiBias_CtxCount();      // UI contexts known
void UiBias_Post(ID3D11DeviceContext* c, const UiBiasSave* s);
LONG UiBias_TakeDraws();     // UI draws biased since the last call
// ---- linear art (ui_art_linear; idea-ui-scaling.md 9) ----
// The EXE samples its plain UI art through a point sampler, which draws art made at a fractional size (1.5x) unevenly: half the
// quads land on half pixels. With linear on, a UI draw's pixel-shader slots 0..kUiBiasSlots-1 that hold a UI art substitute (the
// test set by UiBias_SetSubstituteTest: ui_art.h UiArt_SubstituteMask) sample through a copy of their sampler with the point
// minification and magnification made linear (the mip filter and the bias as for the mip bias), so 2x art is shrunk evenly. The
// UI shaders pair texture n with sampler n (the tagged path's index texture t0 / s0 is never a substitute, so it keeps its point
// sampler). An anisotropic sampler is left alone. Linear works with or without the mip bias, only while a scale is in force.
// A change releases the copies. Returns true when the value changed.
bool UiBias_SetLinear(bool on);
bool UiBias_GetLinear();
void UiBias_SetSubstituteTest(unsigned (*mask)(UINT n, ID3D11ShaderResourceView* const* views));
LONG UiBias_TakeLinearDraws();   // UI draws with at least one linear slot since the last call
LONG UiBias_VsCount();       // UI vertex shaders learned, both ways, each once (references held, so an address is never reused)
LONG UiBias_ClipVsCount();   // of those, learned from a clip program's or a twin's draw
LONG UiBias_CtxVsCount();    // of those, learned from a constant-free draw on a UI context
LONG UiBias_CopyCount();     // sampler copies held now
void UiBias_ResetForTest();  // the copies and the learned shaders released
// The device goes (the composite's DropTarget): the sampler copies, the learned vertex shaders (their references) and the UI contexts
// released, so the next device learns afresh with every list empty. The bias value is the tick's and stays.
void UiBias_ReleaseDevice();

// ---- the mouse (ui_mouse_scale) -------------------------------------------------------------------------------------------
enum UiMouseKind { UIMK_NONE, UIMK_CLIENT, UIMK_SCREEN };
// Which mouse messages carry a position: client coordinates (WM_MOUSEMOVE .. WM_MBUTTONDBLCLK, the X buttons, hover) or
// screen coordinates (the two wheels).
UiMouseKind UiMouseKindOf(UINT msg);
// p (relative to origin) from a client of cw x ch to a layout of lw x lh, per axis, truncated toward zero.
void UiMouseMapPoint(POINT* p, POINT origin, LONG lw, LONG lh, LONG cw, LONG ch);
// Whether the mapping is on: a layout smaller than the client in one axis and not larger in the other.
bool UiMouseOnFor(int32_t lw, int32_t lh, LONG cw, LONG ch);
// The image's import slot for USER32.dll!<name> (by name; a hook already in the slot is chained), or null.
void** UiMouse_ImportSlot(uintptr_t base, const char* name = "PeekMessageW");
// Hooks the slot: registers the loader notification first (so a module the hook calls can never unload under it), then
// swaps the slot to UiMouse_Peek, chaining to what it held. False with why (nothing written) when it cannot.
bool UiMouse_Install(void** slot, char* why, size_t whyN);
// What the hook calls (the slot's old value, or user32's after that module was unloaded); null before Install.
void* UiMouse_Orig();
// The hook (in the slot after Install).
BOOL WINAPI UiMouse_Peek(LPMSG m, HWND hw, UINT lo, UINT hi, UINT rm);
// The EXE's own mouse posts (Task 27). The EXE re-posts the position it last read as a WM_MOUSEMOVE about every 0.4 s
// (PostMessageA), and Windows gives a posted mouse message its lParam as pt. In a window the client origin is not the
// screen's, so the re-post's position does not match its pt and the hook leaves it alone; in full screen the client is
// at the screen origin, the two match, and the hook mapped the already-mapped position again: the game's mouse halved
// every 0.4 s towards the top left (the hover and its tooltip lost after about a second). So the hook also takes the
// EXE's PostMessageA import: every mouse message the EXE posts to the game window is recorded (before it is posted),
// and the Peek hook leaves a recorded message as it was (taking the record when the message is removed from the queue).
// Records are kept at most kUiPostedMs; at most kUiPostedMax are kept (the oldest goes first).
enum { kUiPostedMax = 64, kUiPostedMs = 5000 };
// Hooks the EXE's PostMessageA slot (UiMouse_ImportSlot(base, "PostMessageA")) as UiMouse_Install does PeekMessageW's.
bool UiMouse_InstallPost(void** slot, char* why, size_t whyN);
void* UiMouse_PostOrig();          // what the post hook calls; null before UiMouse_InstallPost
BOOL WINAPI UiMouse_Post(HWND h, UINT msg, WPARAM wp, LPARAM lp);
LONG UiMouse_PostedCount();        // records held now
LONG UiMouse_TakePostedLeft();     // the EXE's posted messages left as they were since the last call
void UiMouse_SetTickForTest(DWORD (WINAPI* tick)());   // the records' clock (GetTickCount; null puts it back)
// The loader notification (exposed for the tests): reason 2 = unloaded. It also points the post hook at user32's
// PostMessageA when the module it calls is unloaded.
struct UiLdrUnicodeString { USHORT Length, MaximumLength; PWSTR Buffer; };
struct UiLdrNotification { ULONG Flags; const UiLdrUnicodeString* FullDllName; const UiLdrUnicodeString* BaseDllName; void* DllBase; ULONG SizeOfImage; };
void CALLBACK UiMouse_OnDll(ULONG reason, const UiLdrNotification* d, void* ctx);
// The tick's state for the hook: the game window, the layout, on.
void UiMouse_Set(HWND target, LONG lw, LONG lh, bool on);
LONG UiMouse_GameUnloads();        // unloads of CvGameCore_Expansion2.dll seen (the EXE unloads it when a game ends)
bool UiMouse_TakeRechained();      // the module the hook called was unloaded since the last call
LONG UiMouse_TakeScaled();         // messages mapped since the last call
LONG UiMouse_TakeSkipped();        // messages left as they were since the last call
// For the tests: the hook's state back to before Install (the loader notification stays registered).
void UiMouse_ResetForTest();
