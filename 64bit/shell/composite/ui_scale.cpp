// ui_scale.cpp - UI scaling for large resolutions (ui_scale, ui_clip_scale, ui_mouse_scale, ui_mip_bias); see ui_scale.h and
// research/05-graphics-composition/idea-ui-scaling.md. Written 2026-12-06 for this repository (GPL-3.0-or-later).
// Compiled into shell_composite.dll and into shell/tests/ui_scale_test.exe. No SEH here: the composite's callers guard
// every call that reads the EXE's memory or its D3D objects.
#include "ui_scale.h"
#include <stdio.h>
#include <string.h>

static UiScaleEnv g_env;
void UiScale_SetEnv(const UiScaleEnv& env) { g_env = env; }
#define ULOG(...) do { if (g_env.log) g_env.log(__VA_ARGS__); } while (0)

// =========================================================================================================================
// The layout write (ui_scale; idea-ui-scaling.md 6, 6a)
// Stage 0 and 1: the UIManager's +0x644/+0x648 is the one screen size for UI layout, the UI projection (+0x5F4), world
// anchors (g_Viewport) and the cursor's NDC; writing W/s x H/s there and re-laying out (ScreenResize) draws the UI s times
// larger, sharp. Only the EXE's video-mode function writes those fields (from the client rectangle, also at every window
// resize or mode change), so the composite writes them again whenever they hold the full client size while a game is on
// screen, and writes the full size back when the game view goes away. The re-layout is fired by the mod's in-game UI add-in
// UIScaleWatch.lua (Community Patch), since the composite has no Lua.
// =========================================================================================================================
double UiScaleLayout(int32_t cw, int32_t ch, int pct, int32_t* nw, int32_t* nh)
{
	double s = pct / 100.0;
	if (ch / s < (double)UISCALE_MIN_LAYOUT_H) s = ch / (double)UISCALE_MIN_LAYOUT_H;
	*nw = (int32_t)(cw / s + 0.5);
	*nh = (int32_t)(ch / s + 0.5);
	return s;
}

void UiScaleOrtho(float m[16], int32_t w, int32_t h)
{
	const float m22 = m[10], m32 = m[14];   // 1/(zn-zf) and zn/(zn-zf): independent of the size
	float n[16] = {};
	n[0] = 2.0f / (float)w; n[5] = -2.0f / (float)h; n[10] = m22; n[12] = -1.0f; n[13] = 1.0f; n[14] = m32; n[15] = 1.0f;
	memcpy(m, n, sizeof(n));
}

void UiScaleWrite(void* ui, uint32_t* viewport, int32_t w, int32_t h)
{
	*(int32_t*)((char*)ui + UISCALE_UI_LAYOUT_W) = w;
	*(int32_t*)((char*)ui + UISCALE_UI_LAYOUT_W + 4) = h;
	UiScaleOrtho((float*)((char*)ui + UISCALE_UI_ORTHO), w, h);
	if (viewport) { viewport[2] = (uint32_t)w; viewport[3] = (uint32_t)h; }   // D3DVIEWPORT9 {X, Y, Width, Height, MinZ, MaxZ}
}

bool UiScaleView(UiScaleState* s, bool camView, bool grid, LONG unloads)
{
	bool view = grid && camView;
	if (unloads != s->seenUnloads) { s->seenUnloads = unloads; s->waitNewGame = true; view = false; }
	else if (s->waitNewGame && !grid) s->waitNewGame = false;   // the old map is gone: the next valid grid is a new load
	if (s->waitNewGame) view = false;
	return view;
}

bool UiScaleGate(UiScaleState* s, bool on, bool camView, bool grid, LONG unloads, bool* view)
{
	// the view every tick, also with the gate shut: an unload seen then waits for the grid to go and come back as it
	// does with the scale on, rather than being found first by the next size set in the game (which then waited all game
	// for a grid that stays valid: Task 32)
	*view = UiScaleView(s, camView, grid, unloads);
	// Task 33: the load screen's state follows the grid also with the gate shut (UiScaleLoadClosed runs only behind it): no
	// grid, so the next valid grid is a new game with its load screen up, as UiScaleLoadClosed says. A close kept for
	// later (pending) stays as Task 31 defined it. Only the grid's going is taken here: with no proxy block yet a valid
	// grid would count as shown, so the rest of UiScaleLoadClosed stays behind the gate.
	if (!grid) { s->loadClosed = false; s->held = false; }
	if (!on && !s->active) { *view = false; return false; }
	return true;
}

bool UiScaleLoadClosed(UiScaleState* s, bool grid, uint32_t gridSeq, bool hasCount, uint32_t closes, uint32_t changes)
{
	s->loadSeq = gridSeq;
	s->released = 0;
	// no valid grid (the front end, or a load before its grid): the next valid grid is a new game, its load screen up
	if (!grid) { s->loadClosed = false; s->held = false; }
	if (!hasCount)   // no proxy block yet, or an older proxy's: no hold (as before Task 31), nothing kept for later
	{
		s->pending = 0;
		if (grid && !s->loadClosed) { s->loadClosed = true; s->released = 1; }
		return s->loadClosed;
	}
	uint8_t seen = 0;
	if (closes < s->seenCloses || changes < s->seenChanges)
	{
		// the counts went back: a new proxy (a game DLL reload) counting from 0 again. Not a close; a release kept from
		// before was the old game DLL's. What it counted past 0 already is new.
		s->restarts++;
		s->pending = 0;
		if (closes) seen |= 1;
		if (changes) seen |= 2;
	}
	else
	{
		if (closes != s->seenCloses) seen |= 1;    // the game closed a load screen
		if (changes != s->seenChanges) seen |= 2;  // a size set in the game's Options (never under the load screen)
	}
	s->seenCloses = closes;
	s->seenChanges = changes;
	s->pending |= seen;
	if (grid && s->pending)
	{
		if (!s->loadClosed) s->released = s->pending;
		s->loadClosed = true;
		s->pending = 0;
	}
	return s->loadClosed;
}

static volatile LONG g_uiScaleApplied;
LONG UiScale_AppliedPct() { return g_uiScaleApplied; }
void UiScale_ResetApplied() { InterlockedExchange(&g_uiScaleApplied, 0); }
static UiScaleAct Applied(UiScaleAct a, const UiScaleIn& in)
{
	LONG pct = 0;
	// from the scale used, not from ch / nh: nh is rounded, so 1600 / 1067 read back 149.95 % and published 149, which
	// never picked the 150 store (Task 33). 1e-6: pct / 100 x 100 may land just below the whole number.
	if ((a == UISA_WRITE || a == UISA_WRITE_AGAIN || a == UISA_RESCALE) && in.s > 0) pct = (LONG)(in.s * 100.0 + 1e-6);
	if (a != UISA_NONE && a != UISA_HELD) InterlockedExchange(&g_uiScaleApplied, pct);
	return a;
}
static UiScaleAct Decide(UiScaleState* s, const UiScaleIn& in, const char** why);
UiScaleAct UiScaleDecide(UiScaleState* s, const UiScaleIn& in, const char** why) { return Applied(Decide(s, in, why), in); }

static UiScaleAct Decide(UiScaleState* s, const UiScaleIn& in, const char** why)
{
	*why = nullptr;
	const bool full = in.w == in.cw && in.h == in.ch;   // the EXE wrote the client size
	const bool ours = s->active && in.ui == s->ui && in.w == s->ww && in.h == s->wh;   // our layout is still there
	// Start on the map camera (OK: the map is drawn, so the in-game UI and its add-in exist); keep through the Strategic
	// View; back to full size once the view is gone or the scale is turned off.
	// Task 31: not while the load screen is up (it was laid out at the full size): the first write waits for its close
	if (!s->active && in.on && in.view && in.camOk && full && !in.loadClosed)
	{
		if (s->held) return UISA_NONE;
		s->held = true;
		return UISA_HELD;
	}
	if (!s->active && in.on && in.view && in.camOk && full) { s->active = true; s->ui = in.ui; s->ww = in.nw; s->wh = in.nh; return UISA_WRITE; }
	if (s->active && (!in.view || !in.on))
	{
		// Only into the object scaled, and only while it still holds our size (the EXE may have written its own)
		*why = !in.on ? "the scale was turned off" : s->waitNewGame ? "the game DLL was unloaded" : !in.grid ? "the map grid is gone: the game ended" : "no game view";
		s->active = false; s->ui = nullptr; s->ww = s->wh = 0;
		return ours ? UISA_FULL_BACK : UISA_LEFT;
	}
	if (s->active && full) { s->ui = in.ui; s->ww = in.nw; s->wh = in.nh; return UISA_WRITE_AGAIN; }
	if (ours && (in.nw != s->ww || in.nh != s->wh)) { s->ww = in.nw; s->wh = in.nh; return UISA_RESCALE; }
	return UISA_NONE;
}

// =========================================================================================================================
// The clip shaders (ui_clip_scale; idea-ui-scaling.md 6d)
// The UI is laid out at W/s x H/s and drawn at s times by the EXE's own projection. Controls that clip (scroll panels, the
// unit list, the text inside them) draw with UI pixel shaders that discard every pixel whose SV_Position lies outside a
// rectangle in their constant buffer 0 (left, right, top, bottom): register 6 for PS 88345e21 (the textured quads), 21 for
// PS 01864711, 3 for PS d911101e (the clipped text), and so on (RenderDoc captures, 6d; kUiClip lists every program of the
// EXE with that four-discard shape, three compiles each). The EXE writes that rectangle in layout pixels while SV_Position
// is in render-target pixels of the UI pass's viewport, so at s = 2 a full-screen panel keeps only the top-left quarter.
// The rectangle is mapped from layout pixels to that viewport for the clip shaders' own draws only: each clip draw gets the
// EXE's last bytes for that buffer back with the rectangle scaled, and the next draw sees the EXE's bytes again, so other
// shaders sharing that buffer keep their data.
// =========================================================================================================================
const UiClipShader kUiClip[kUiClipN] = {
	{ 0x88345e21u, 1560u, 6u }, { 0x99fb1368u, 1536u, 6u }, { 0x28adbac4u, 1532u, 6u },
	{ 0xa0d6b4e7u, 1652u, 6u }, { 0x59278836u, 1628u, 6u }, { 0x22cd70e8u, 1624u, 6u },
	{ 0x29d944e1u, 2596u, 6u }, { 0x70647a1eu, 2548u, 6u }, { 0x7b042a76u, 2544u, 6u },
	{ 0x1f213e91u, 544u, 6u },  { 0xef944ce6u, 544u, 6u },  { 0x3fc2c57fu, 540u, 6u },
	{ 0x01864711u, 784u, 21u }, { 0x09fa0850u, 768u, 21u }, { 0xdedf868eu, 764u, 21u },
	{ 0xd911101eu, 2568u, 3u }, { 0x79f6565cu, 2520u, 3u }, { 0x16772a18u, 2516u, 3u },
	{ 0xb20d012bu, 1556u, 3u }, { 0x58627078u, 1532u, 3u }, { 0x892dd411u, 1528u, 3u },
	{ 0x32a5a5beu, 736u, 3u },  { 0x467ffd5fu, 728u, 3u },  { 0x5d03fbbdu, 724u, 3u },
	{ 0xa99393a1u, 2520u, 2u }, { 0x89ff58d2u, 2472u, 2u }, { 0xbb22dbe7u, 2468u, 2u },
	{ 0x45c661adu, 1496u, 2u }, { 0xf790e98fu, 1472u, 2u }, { 0xc23e4a61u, 1468u, 2u },
	{ 0x4458ac86u, 648u, 2u },  { 0xfa138decu, 648u, 2u },  { 0x41e5e40bu, 644u, 2u },
};

// Task 23: the unclipped twins, kUiClip's order (each family's three compiles; ui-art-2x.md 11 lists the pairs)
const UiClipShader kUiTwin[kUiClipN] = {
	{ 0x65bbc6f1u, 1308u, 6u }, { 0xc94662f7u, 1284u, 6u }, { 0xb99eb48au, 1280u, 6u },
	{ 0x83de66e9u, 1400u, 6u }, { 0x9aeda2e3u, 1376u, 6u }, { 0x2fb1d08du, 1372u, 6u },
	{ 0x7179b078u, 2344u, 6u }, { 0x611b7035u, 2296u, 6u }, { 0x55df0f6bu, 2292u, 6u },
	{ 0x2bd98928u, 268u, 6u },  { 0xa1289424u, 268u, 6u },  { 0x9cf9e1e2u, 264u, 6u },
	{ 0x6717b304u, 516u, 21u }, { 0xa3136043u, 500u, 21u }, { 0x831e5f8cu, 496u, 21u },
	{ 0xd51d13bdu, 2316u, 3u }, { 0xfb545ddau, 2268u, 3u }, { 0xf2a7e38du, 2264u, 3u },
	{ 0xb932866bu, 1304u, 3u }, { 0x0dc150cau, 1280u, 3u }, { 0xb5cba1b1u, 1276u, 3u },
	{ 0x7f4cb32fu, 484u, 3u },  { 0x754bed1bu, 476u, 3u },  { 0xfd0cf7f7u, 472u, 3u },
	{ 0xb8968ce1u, 2268u, 2u }, { 0x21545624u, 2220u, 2u }, { 0xbaf387b7u, 2216u, 2u },
	{ 0x6defd431u, 1244u, 2u }, { 0xb321d097u, 1220u, 2u }, { 0x85830a31u, 1216u, 2u },
	{ 0x7fdc8bafu, 380u, 2u },  { 0xf6a2d98eu, 380u, 2u },  { 0xead2598fu, 376u, 2u },
};

uint32_t UiClipFnv(const uint8_t* b, uint32_t n) { uint32_t h = 2166136261u; for (uint32_t i = 0; i < n; ++i) { h ^= b[i]; h *= 16777619u; } return h; }

int UiClipScan(uintptr_t base, const UiClipShader* table, int n, uintptr_t* handles, int* blobsFound)
{
	const IMAGE_NT_HEADERS32* nt = (const IMAGE_NT_HEADERS32*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
	const int nsec = nt->FileHeader.NumberOfSections;
	const uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
	uint32_t blobVa[64] = {};
	if (n > 64) n = 64;
	int blobs = 0, found = 0;
	for (int s = 0; s < nsec; ++s)
	{
		if ((sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(sec[s].Characteristics & IMAGE_SCN_MEM_READ)) continue;
		const uint8_t* p = (const uint8_t*)(base + sec[s].VirtualAddress);
		const size_t len = sec[s].Misc.VirtualSize;
		for (size_t i = 0; i + 32 <= len; ++i)
		{
			if (*(const uint32_t*)(p + i) != 0x43425844u) continue;   // "DXBC"
			const uint32_t size = *(const uint32_t*)(p + i + 24);
			if (size < 32 || size > len - i) continue;
			for (int k = 0; k < n; ++k)
				if (!blobVa[k] && table[k].size == size && UiClipFnv(p + i, size) == table[k].fnv)
				{ blobVa[k] = (uint32_t)(uintptr_t)(p + i); ++blobs; break; }
		}
	}
	for (int s = 0; s < nsec; ++s)
	{
		if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
		const uint8_t* p = (const uint8_t*)(base + sec[s].VirtualAddress);
		const size_t len = sec[s].Misc.VirtualSize;
		for (size_t i = 0; i + 0x40 <= len; ++i)
		{
			if (p[i] != 0x68) continue;   // push imm32
			const uint32_t v = *(const uint32_t*)(p + i + 1);
			for (int k = 0; k < n; ++k)
				if (blobVa[k] && blobVa[k] == v && !handles[k])
				{
					size_t call = 5;   // the create call; a store between push and call is the previous program's
					while (call < 0x10 && p[i + call] != 0xE8) ++call;
					if (call == 0x10) break;
					for (size_t j = call + 5; j < 0x30; ++j)
						if (p[i + j] == 0x66 && p[i + j + 1] == 0xA3)
						{
							const uint32_t h = *(const uint32_t*)(p + i + j + 2);
							if (h >= base && h + 2 <= end) { handles[k] = h; ++found; }
							break;
						}
					break;
				}
		}
	}
	*blobsFound = blobs;
	return found;
}

int UiClipObjects(uintptr_t psTable, const uintptr_t* handles, int n, void** objs)
{
	int found = 0;
	for (int k = 0; k < n; ++k)
	{
		void* obj = nullptr;
		if (handles[k])
		{
			const uint32_t h = *(const uint16_t*)handles[k];
			if (h < 1024) obj = *(void* const*)(psTable + 4 * h);
			void* q = nullptr;
			if (obj && SUCCEEDED(((IUnknown*)obj)->QueryInterface(__uuidof(ID3D11PixelShader), &q)) && q) ((IUnknown*)q)->Release();
			else obj = nullptr;
		}
		objs[k] = obj;
		if (obj) ++found;
	}
	return found;
}

bool UiClipFactor(UINT bw, UINT bh, int32_t w, int32_t h, float* sx, float* sy)
{
	*sx = *sy = 1.0f;
	if (!(bw && bh && w > 0 && h > 0 && (UINT)w <= bw && (UINT)h <= bh && ((UINT)w < bw || (UINT)h < bh))) return false;
	*sx = (float)bw / (float)w; *sy = (float)bh / (float)h;
	return true;
}

bool UiClipViewXf(UINT nvp, const D3D11_VIEWPORT& vpIn, UINT bbW, UINT bbH, LONG lw, LONG lh, float xf[4])
{
	D3D11_VIEWPORT vp = vpIn;
	if (!nvp || vp.Width <= 0.0f || vp.Height <= 0.0f) { vp.TopLeftX = vp.TopLeftY = 0.0f; vp.Width = (float)bbW; vp.Height = (float)bbH; }
	if (lw <= 0 || lh <= 0) return false;
	xf[0] = vp.TopLeftX; xf[1] = vp.Width / (float)lw; xf[2] = vp.TopLeftY; xf[3] = vp.Height / (float)lh;
	return !(xf[0] == 0.0f && xf[2] == 0.0f && xf[1] == 1.0f && xf[3] == 1.0f);   // the identity: already in the right frame
}

void UiClipScaleRect(float f[4], const float xf[4])
{
	f[0] = xf[0] + f[0] * xf[1]; f[1] = xf[0] + f[1] * xf[1]; f[2] = xf[2] + f[2] * xf[3]; f[3] = xf[2] + f[3] * xf[3];
}

static void* volatile g_uiClipPs[kUiClipN];       // each program's ID3D11PixelShader* (no reference held: the EXE keeps them)
static void* volatile g_uiClipCb[kUiClipCbMax];   // the constant buffers the clip shaders have drawn with (no reference held)
static volatile LONG g_uiClipCbN;
static volatile LONG g_uiClipLw, g_uiClipLh;      // the layout size the tick last read (the rectangle's units)
static volatile LONG g_uiClipBbW, g_uiClipBbH;    // the back buffer (the frame when a draw has no viewport)
static volatile LONG g_uiClipScaled;
struct UiClipMapRec { void* c; void* r; void* p; };
static __declspec(thread) UiClipMapRec t_uiClipMap[4];
static __declspec(thread) int t_uiClipMapN;
// The last bytes the EXE wrote to each clip shader's constant buffer, per context (copied at its Unmap).
struct UiClipShadow { void* c; void* r; UINT n; uint8_t d[kUiClipShadowBytes]; };
static __declspec(thread) UiClipShadow t_uiShadow[kUiClipShadowMax];
static __declspec(thread) int t_uiShadowN;
// Task 33: the device's end (UiClip_ReleaseDevice) raises the generation; a thread whose records are of an older one drops
// them at its next clip call (another thread's thread-locals cannot be cleared from the composite's thread)
static volatile LONG g_uiClipGen;
static __declspec(thread) LONG t_uiClipGen;
static void UiClipThreadGen()
{
	const LONG g = g_uiClipGen;
	if (t_uiClipGen != g) { t_uiClipMapN = 0; t_uiShadowN = 0; t_uiClipGen = g; }
}

void UiClip_SetObjects(void* const* objs) { for (int k = 0; k < kUiClipN; ++k) g_uiClipPs[k] = objs[k]; }
static void* volatile g_uiTwinPs[kUiClipN];       // each twin's ID3D11PixelShader* (no reference held: the EXE keeps them)
void UiClip_SetTwinObjects(void* const* objs) { for (int k = 0; k < kUiClipN; ++k) g_uiTwinPs[k] = objs[k]; }
void UiClip_SetLayout(LONG lw, LONG lh, UINT bbW, UINT bbH) { g_uiClipLw = lw; g_uiClipLh = lh; g_uiClipBbW = (LONG)bbW; g_uiClipBbH = (LONG)bbH; }
LONG UiClip_CbCount() { return g_uiClipCbN; }
LONG UiClip_TakeScaled() { return InterlockedExchange(&g_uiClipScaled, 0); }
void UiClip_ResetForTest()
{
	for (int k = 0; k < kUiClipN; ++k) g_uiClipPs[k] = nullptr;
	for (int i = 0; i < kUiClipCbMax; ++i) g_uiClipCb[i] = nullptr;
	g_uiClipCbN = 0; g_uiClipScaled = 0;
	t_uiClipMapN = 0; t_uiShadowN = 0;
}

void UiClip_ReleaseDevice()
{
	const LONG n = InterlockedExchange(&g_uiClipCbN, 0);
	for (LONG i = 0; i < n && i < kUiClipCbMax; ++i) g_uiClipCb[i] = nullptr;
	InterlockedIncrement(&g_uiClipGen);
}

void UiClip_LearnForTest(void* r)
{
	const LONG i = g_uiClipCbN;
	if (i < kUiClipCbMax) { g_uiClipCb[i] = r; g_uiClipCbN = i + 1; }
}

static UiClipShadow* UiClipShadowOf(void* c, void* r, bool make);
void UiClip_ShadowForTest(void* c, void* r, const void* d, UINT n)
{
	UiClipShadow* sh = UiClipShadowOf(c, r, true);
	if (!sh || n > sizeof(sh->d)) return;
	sh->n = n;
	memcpy(sh->d, d, n);
}

static bool UiClipIsCb(void* r)
{
	const LONG n = g_uiClipCbN;
	for (LONG i = 0; i < n; ++i) if (g_uiClipCb[i] == r) return true;
	return false;
}

static UiClipShadow* UiClipShadowOf(void* c, void* r, bool make)
{
	for (int i = 0; i < t_uiShadowN; ++i) if (t_uiShadow[i].c == c && t_uiShadow[i].r == r) return &t_uiShadow[i];
	if (!make || t_uiShadowN == kUiClipShadowMax) return nullptr;
	UiClipShadow* e = &t_uiShadow[t_uiShadowN++]; e->c = c; e->r = r; e->n = 0;
	return e;
}

static int UiOwnGet() { int* f = g_env.ownFlag ? g_env.ownFlag() : nullptr; return f ? *f : 0; }

// xf (scaleReg >= 0): the rectangle's transform (UiClipViewXf). Our own Map/Unmap pass every hook untouched (ownFlag).
static bool UiClipUpload(ID3D11DeviceContext* c, ID3D11Buffer* cb, const uint8_t* d, UINT n, int scaleReg, const float* xf)
{
	int* own = g_env.ownFlag ? g_env.ownFlag() : nullptr;
	const int saved = own ? *own : 0;
	if (own) *own = 1;
	D3D11_MAPPED_SUBRESOURCE m = {};
	const bool ok = SUCCEEDED(c->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)) && m.pData;
	if (ok)
	{
		memcpy(m.pData, d, n);
		if (scaleReg >= 0) UiClipScaleRect((float*)m.pData + scaleReg * 4, xf);   // left, right, top, bottom
		c->Unmap(cb, 0);
	}
	if (own) *own = saved;
	return ok;
}

bool UiClip_Pre(ID3D11DeviceContext* c, UiClipSave* s)
{
	if (UiOwnGet()) return false;
	UiClipThreadGen();
	ID3D11PixelShader* ps = nullptr;
	c->PSGetShader(&ps, nullptr, nullptr);
	if (!ps) return false;
	int which = -1;
	for (int k = 0; k < kUiClipN; ++k) if (ps == g_uiClipPs[k]) { which = k; break; }
	ps->Release();
	if (which < 0) return false;
	ID3D11Buffer* cb = nullptr;
	c->PSGetConstantBuffers(0, 1, &cb);
	if (!cb) return false;
	cb->Release();   // the EXE keeps it bound and alive across this draw
	if (!UiClipIsCb(cb))
	{
		const LONG i = g_uiClipCbN;   // draw threads only add; a lost race costs one buffer's first frame
		if (i < kUiClipCbMax) { g_uiClipCb[i] = cb; InterlockedExchange(&g_uiClipCbN, i + 1); }
		ULOG("ui clip scale: PS %08x draws with constant buffer %p", kUiClip[which].fnv, (void*)cb);
	}
	// The frame SV_Position is in: this draw's viewport (the UI pass's target size; the back buffer when none is set)
	D3D11_VIEWPORT vp = {};
	UINT nvp = 1;
	c->RSGetViewports(&nvp, &vp);
	const UINT bbW = (UINT)g_uiClipBbW, bbH = (UINT)g_uiClipBbH;
	const LONG lw = g_uiClipLw, lh = g_uiClipLh;
	float xf[4];
	if (!UiClipViewXf(nvp, vp, bbW, bbH, lw, lh, xf)) return false;
	{
		static volatile LONG loggedVpW = -1, loggedVpH = -1;
		const LONG vw = nvp && vp.Width > 0.0f && vp.Height > 0.0f ? (LONG)vp.Width : (LONG)bbW;
		const LONG vh = nvp && vp.Width > 0.0f && vp.Height > 0.0f ? (LONG)vp.Height : (LONG)bbH;
		if (vw != loggedVpW || vh != loggedVpH)
		{
			loggedVpW = vw; loggedVpH = vh;
			ULOG("ui clip scale: UI viewport %ldx%ld at (%.0f, %.0f), back buffer %ux%u, layout %ldx%ld: factor %.4f x %.4f%s", vw, vh,
			     xf[0], xf[2], bbW, bbH, lw, lh, xf[1], xf[3], (UINT)vw != bbW || (UINT)vh != bbH ? " (viewport is not the back buffer)" : "");
		}
	}
	const UINT reg = kUiClip[which].reg;
	const UiClipShadow* sh = UiClipShadowOf(c, cb, false);
	if (!sh || sh->n < (reg + 1) * 16) return false;   // its bytes not seen yet (the first frame)
	// Task 33: the cache holds addresses, not references: a smaller buffer made where the shadow's buffer was would get the old
	// bytes copied past its end. The shadow is used only when the bound buffer holds all of it.
	D3D11_BUFFER_DESC bd = {};
	cb->GetDesc(&bd);
	if (bd.ByteWidth < sh->n) return false;
	if (!UiClipUpload(c, cb, sh->d, sh->n, (int)reg, xf)) return false;
	s->cb = cb; s->orig = sh->d; s->n = sh->n;
	InterlockedIncrement(&g_uiClipScaled);
	return true;
}

void UiClip_Post(ID3D11DeviceContext* c, const UiClipSave* s) { UiClipUpload(c, s->cb, s->orig, s->n, -1, nullptr); }

// =========================================================================================================================
// The mip bias (ui_mip_bias; plan-ui-scale-option.md 7). What and why: ui_scale.h. The copies are keyed by the EXE's
// sampler, whose reference the cache holds (an address in the cache is never a new object's). One lock guards the cache;
// the copy is bound under it, so a release by UiBias_Set never frees a copy between its lookup and its bind (the context
// holds its own reference once bound).
// =========================================================================================================================
static volatile LONG g_uiBiasBits;                   // the bias's float bits; 0 = off
static SRWLOCK g_uiBiasLock = SRWLOCK_INIT;
// The learned UI vertex shaders, in two lists with their own caps (fix round 1: context learning can never take the room clip
// learning needs). Clip-learned: UI on every context. Context-learned: UI only on a UI context, so a post-process pass-through
// learned by mistake never gets the bias (or leaves the audit) where it draws on another context.
static ID3D11VertexShader* volatile g_uiBiasClipVs[kUiBiasClipVsMax];
static volatile LONG g_uiBiasClipVsN;
static ID3D11VertexShader* volatile g_uiBiasCtxVs[kUiBiasCtxVsMax];
static volatile LONG g_uiBiasCtxVsN;
static volatile LONG g_uiBiasClipFullLogged, g_uiBiasCtxVsFullLogged, g_uiBiasCtxFullLogged;
// The UI contexts: those a vertex shader learned from a clip program has drawn on (no reference held: a context lives as long as
// the renderer, and an address reused by a new context only loosens this gate; the constant-buffer test still holds).
static void* volatile g_uiBiasCtx[kUiBiasCtxMax];
static volatile LONG g_uiBiasCtxN;
// copy null: could not be made (orig used). linear: the copy's point minification and magnification made linear (ui_art_linear)
struct UiBiasCopy { ID3D11SamplerState* orig; ID3D11SamplerState* copy; bool linear; };
static UiBiasCopy g_uiBiasCopies[kUiBiasCopyMax];
static int g_uiBiasCopyN;
static volatile LONG g_uiBiasDraws, g_uiBiasFullLogged, g_uiBiasFailLogged;
static volatile LONG g_uiLinear, g_uiLinearDraws;   // ui_art_linear on; UI draws with a linear slot
static unsigned (*volatile g_uiSubTest)(UINT n, ID3D11ShaderResourceView* const* views);

static void UiBiasReleaseLocked()
{
	for (int i = 0; i < g_uiBiasCopyN; ++i)
	{
		if (g_uiBiasCopies[i].copy) g_uiBiasCopies[i].copy->Release();
		g_uiBiasCopies[i].orig->Release();
	}
	g_uiBiasCopyN = 0;
}

static float UiBiasFloat(LONG bits) { float f; memcpy(&f, &bits, 4); return f; }

bool UiBias_Set(float bias)
{
	LONG bits = 0;
	if (bias == bias && bias != 0.0f) memcpy(&bits, &bias, 4);   // NaN and -0 are off
	if (bits == g_uiBiasBits) return false;
	AcquireSRWLockExclusive(&g_uiBiasLock);
	UiBiasReleaseLocked();
	InterlockedExchange(&g_uiBiasBits, bits);
	ReleaseSRWLockExclusive(&g_uiBiasLock);
	return true;
}

float UiBias_Get() { return UiBiasFloat(g_uiBiasBits); }

bool UiBias_SetLinear(bool on)
{
	if ((g_uiLinear != 0) == on) return false;
	AcquireSRWLockExclusive(&g_uiBiasLock);
	UiBiasReleaseLocked();
	InterlockedExchange(&g_uiLinear, on ? 1 : 0);
	ReleaseSRWLockExclusive(&g_uiBiasLock);
	return true;
}
bool UiBias_GetLinear() { return g_uiLinear != 0; }
void UiBias_SetSubstituteTest(unsigned (*mask)(UINT n, ID3D11ShaderResourceView* const* views)) { g_uiSubTest = mask; }
LONG UiBias_TakeLinearDraws() { return InterlockedExchange(&g_uiLinearDraws, 0); }
LONG UiBias_TakeDraws() { return InterlockedExchange(&g_uiBiasDraws, 0); }
static bool UiBiasInList(ID3D11VertexShader* const volatile* list, LONG n, ID3D11VertexShader* vs);
// Distinct shaders: a context-learned shader later promoted by a clip program's draw is in both lists (Task 21 review)
LONG UiBias_VsCount()
{
	const LONG nc = g_uiBiasClipVsN, nx = g_uiBiasCtxVsN;
	LONG n = nc;
	for (LONG i = 0; i < nx; ++i) if (!UiBiasInList(g_uiBiasClipVs, nc, g_uiBiasCtxVs[i])) ++n;
	return n;
}
LONG UiBias_ClipVsCount() { return g_uiBiasClipVsN; }
LONG UiBias_CtxVsCount() { return g_uiBiasCtxVsN; }
LONG UiBias_CopyCount() { AcquireSRWLockShared(&g_uiBiasLock); const LONG n = g_uiBiasCopyN; ReleaseSRWLockShared(&g_uiBiasLock); return n; }

// Under the lock: every learned shader, context and copy released. The counts go to 0 before the entries are cleared, so a lock-free
// reader sees at most a stale pointer it only compares.
static void UiBiasForgetLocked()
{
	UiBiasReleaseLocked();
	const LONG nc = InterlockedExchange(&g_uiBiasClipVsN, 0);
	for (LONG i = 0; i < nc; ++i) { ID3D11VertexShader* v = g_uiBiasClipVs[i]; g_uiBiasClipVs[i] = nullptr; if (v) v->Release(); }
	const LONG nx = InterlockedExchange(&g_uiBiasCtxVsN, 0);
	for (LONG i = 0; i < nx; ++i) { ID3D11VertexShader* v = g_uiBiasCtxVs[i]; g_uiBiasCtxVs[i] = nullptr; if (v) v->Release(); }
	const LONG nctx = InterlockedExchange(&g_uiBiasCtxN, 0);
	for (LONG i = 0; i < nctx; ++i) g_uiBiasCtx[i] = nullptr;
	g_uiBiasClipFullLogged = g_uiBiasCtxVsFullLogged = g_uiBiasCtxFullLogged = 0;
}

void UiBias_ReleaseDevice()
{
	AcquireSRWLockExclusive(&g_uiBiasLock);
	UiBiasForgetLocked();
	ReleaseSRWLockExclusive(&g_uiBiasLock);
}

void UiBias_ResetForTest()
{
	AcquireSRWLockExclusive(&g_uiBiasLock);
	UiBiasForgetLocked();
	g_uiBiasBits = 0;
	g_uiBiasDraws = g_uiBiasFullLogged = g_uiBiasFailLogged = 0;
	g_uiLinear = g_uiLinearDraws = 0;
	g_uiSubTest = nullptr;
	ReleaseSRWLockExclusive(&g_uiBiasLock);
}

// vs is in the list (entries are written before the count is raised: a lock-free read sees only complete ones)
static bool UiBiasInList(ID3D11VertexShader* const volatile* list, LONG n, ID3D11VertexShader* vs)
{
	for (LONG i = 0; i < n; ++i) if (list[i] == vs) return true;
	return false;
}
static bool UiBiasIsClipVs(ID3D11VertexShader* vs) { return UiBiasInList(g_uiBiasClipVs, g_uiBiasClipVsN, vs); }
static bool UiBiasIsCtxVs(ID3D11VertexShader* vs) { return UiBiasInList(g_uiBiasCtxVs, g_uiBiasCtxVsN, vs); }
static bool UiBiasIsUiCtx(void* c)
{
	const LONG n = g_uiBiasCtxN;
	for (LONG i = 0; i < n; ++i) if (g_uiBiasCtx[i] == c) return true;
	return false;
}
// The list is full (lock-free; logged once per list): the caller then skips the exclusive lock (Task 21 review).
static bool UiBiasListFull(bool clip)
{
	const LONG cap = clip ? (LONG)kUiBiasClipVsMax : (LONG)kUiBiasCtxVsMax;
	if ((clip ? g_uiBiasClipVsN : g_uiBiasCtxVsN) < cap) return false;
	if (InterlockedExchange(clip ? &g_uiBiasClipFullLogged : &g_uiBiasCtxVsFullLogged, 1) == 0)
		ULOG("ui mip bias: %ld %s UI vertex shaders held: further ones not learned (their draws without the bias)", cap,
		     clip ? "clip-learned" : "context-learned");
	return true;
}
// Under the lock: vs added to its list (its reference kept). False when it is there already or the list is full (logged once
// per list).
static bool UiBiasLearnLocked(ID3D11VertexShader* vs, bool clip)
{
	ID3D11VertexShader* volatile* list = clip ? g_uiBiasClipVs : g_uiBiasCtxVs;
	volatile LONG* n = clip ? &g_uiBiasClipVsN : &g_uiBiasCtxVsN;
	if (UiBiasInList(list, *n, vs) || UiBiasListFull(clip)) return false;
	vs->AddRef();
	list[*n] = vs;
	InterlockedIncrement(n);
	return true;
}
static void UiBiasAddCtxLocked(void* c)
{
	if (UiBiasIsUiCtx(c)) return;
	if (g_uiBiasCtxN < kUiBiasCtxMax) { g_uiBiasCtx[g_uiBiasCtxN] = c; InterlockedIncrement(&g_uiBiasCtxN); }
	else if (InterlockedExchange(&g_uiBiasCtxFullLogged, 1) == 0)
		ULOG("ui mip bias: %d UI contexts held: further ones not known (constant-free draws there not learned)", (int)kUiBiasCtxMax);
}
// The draw's pixel shader among the UI programs: a clip program (*twin false) or the unclipped twin of one (*twin true), its index in
// kUiClip / kUiTwin; -1 when neither (or no pixel shader).
static int UiBiasProgramOf(ID3D11PixelShader* ps, bool* twin)
{
	*twin = false;
	if (!ps) return -1;
	for (int j = 0; j < kUiClipN; ++j) if (ps == g_uiClipPs[j]) return j;
	for (int j = 0; j < kUiClipN; ++j) if (ps == g_uiTwinPs[j]) { *twin = true; return j; }
	return -1;
}
// No constant buffer bound in any of the draw's vertex-shader slots: the UI's vertex shaders are pass-throughs without one (its
// vertices arrive in clip space, projected on the CPU: idea-ui-scaling.md 6c test 2), while a 3D or map vertex shader needs its
// transforms from one.
static bool UiBiasVsNoConstants(ID3D11DeviceContext* c, UINT* nBound)
{
	ID3D11Buffer* cb[D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT] = {};
	c->VSGetConstantBuffers(0, D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT, cb);
	UINT n = 0;
	for (UINT i = 0; i < D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT; ++i) if (cb[i]) { ++n; cb[i]->Release(); }
	if (nBound) *nBound = n;
	return n == 0;
}

// The filter with its point minification and magnification made linear (D3D11_FILTER bits: 0x10 min, 0x04 mag, 0x01 mip
// linear, 0x40 anisotropic, 0x80/0x100/0x180 the reduction); an anisotropic filter unchanged.
static D3D11_FILTER UiLinearFilter(D3D11_FILTER f) { return (f & 0x40) ? f : (D3D11_FILTER)(f | 0x14); }

// Under the lock: the copy for (orig, linear) (made on first use; orig itself when it cannot be made, the cache is full, or it
// would equal orig: no bias and the filter already linear).
static ID3D11SamplerState* UiBiasCopyOfLocked(ID3D11DeviceContext* c, ID3D11SamplerState* orig, float bias, bool linear = false)
{
	if (linear)
	{
		D3D11_SAMPLER_DESC o;
		orig->GetDesc(&o);
		if (UiLinearFilter(o.Filter) == o.Filter) linear = false;   // nothing to change: the bias's copy (or orig) serves
	}
	if (!linear && bias == 0.0f) return orig;
	for (int i = 0; i < g_uiBiasCopyN; ++i)
		if (g_uiBiasCopies[i].orig == orig && g_uiBiasCopies[i].linear == linear) return g_uiBiasCopies[i].copy ? g_uiBiasCopies[i].copy : orig;
	if (g_uiBiasCopyN == kUiBiasCopyMax)
	{
		if (InterlockedExchange(&g_uiBiasFullLogged, 1) == 0)
			ULOG("ui mip bias: %d sampler copies held: further samplers drawn without the bias", (int)kUiBiasCopyMax);
		return orig;
	}
	D3D11_SAMPLER_DESC d;
	orig->GetDesc(&d);
	const float was = d.MipLODBias;
	float b = was + bias;
	if (b < -16.0f) b = -16.0f;
	if (b > 15.99f) b = 15.99f;
	d.MipLODBias = b;
	const D3D11_FILTER wasF = d.Filter;
	if (linear) d.Filter = UiLinearFilter(d.Filter);
	ID3D11SamplerState* copy = nullptr;
	ID3D11Device* dev = nullptr;
	c->GetDevice(&dev);
	const HRESULT hr = dev ? dev->CreateSamplerState(&d, &copy) : E_FAIL;
	if (dev) dev->Release();
	if (FAILED(hr)) copy = nullptr;
	orig->AddRef();
	g_uiBiasCopies[g_uiBiasCopyN].orig = orig;
	g_uiBiasCopies[g_uiBiasCopyN].copy = copy;
	g_uiBiasCopies[g_uiBiasCopyN].linear = linear;
	++g_uiBiasCopyN;
	if (!copy)
	{
		if (InterlockedExchange(&g_uiBiasFailLogged, 1) == 0)
			ULOG("ui mip bias: a sampler copy could not be made (0x%08X): that sampler drawn without the bias", (unsigned)hr);
		return orig;
	}
	if (linear)
		ULOG("ui mip bias: sampler copy %d made (filter 0x%X -> 0x%X for UI art, mip LOD bias %.2f -> %.2f)", g_uiBiasCopyN, (unsigned)wasF,
		     (unsigned)d.Filter, was, b);
	else ULOG("ui mip bias: sampler copy %d made (filter 0x%X, mip LOD bias %.2f -> %.2f)", g_uiBiasCopyN, (unsigned)d.Filter, was, b);
	return copy;
}

// Room for c in the UI-context table (lock-free; a full table logged once): the caller then skips the exclusive lock.
static bool UiBiasCtxRoom()
{
	if (g_uiBiasCtxN < kUiBiasCtxMax) return true;
	if (InterlockedExchange(&g_uiBiasCtxFullLogged, 1) == 0)
		ULOG("ui mip bias: %d UI contexts held: further ones not known (constant-free draws there not learned)", (int)kUiBiasCtxMax);
	return false;
}

bool UiBias_IsUiDraw(ID3D11DeviceContext* c)
{
	ID3D11VertexShader* vs = nullptr;
	c->VSGetShader(&vs, nullptr, nullptr);
	if (!vs) return false;
	bool ui = false;
	if (UiBiasIsClipVs(vs))
	{
		// a vertex shader learned from a UI program: UI on every context, and its context is one the UI draws on
		ui = true;
		if (!UiBiasIsUiCtx(c) && UiBiasCtxRoom())
		{
			AcquireSRWLockExclusive(&g_uiBiasLock);
			UiBiasAddCtxLocked(c);
			ReleaseSRWLockExclusive(&g_uiBiasLock);
		}
	}
	else if (UiBiasIsUiCtx(c) && UiBiasIsCtxVs(vs)) ui = true;   // context-learned: UI on a UI context only
	else
	{
		// A UI program's draw: a clip program, or (Task 23) the unclipped twin of one. Its vertex shader is a UI one (learned once,
		// its reference kept; also when it was context-learned). The UI's vertex shaders read constant buffers (the control's
		// rectangles and the screen projection), so the pixel shader is what tells a UI draw from a 3D or map draw on the same
		// context: the twins are the UI effect's own programs, built beside the clip programs and drawn by no other pass
		// (ui-art-2x.md 11).
		ID3D11PixelShader* ps = nullptr;
		c->PSGetShader(&ps, nullptr, nullptr);
		bool twin = false;
		const int which = UiBiasProgramOf(ps, &twin);
		const bool prog = which >= 0;
		// else a draw on a UI context with no vertex-shader constant buffer: another UI vertex shader (Task 21)
		const bool ctxUi = !prog && UiBiasIsUiCtx(c) && !UiBiasIsCtxVs(vs) && UiBiasVsNoConstants(c, nullptr);
		if (prog || ctxUi)
		{
			// the exclusive lock only for something to add (a full list or table is a lock-free test, logged once)
			const bool learn = !UiBiasListFull(prog);
			const bool addCtx = prog && !UiBiasIsUiCtx(c) && UiBiasCtxRoom();
			if (learn || addCtx)
			{
				AcquireSRWLockExclusive(&g_uiBiasLock);
				if (learn && UiBiasLearnLocked(vs, prog))
				{
					if (prog && twin)
						ULOG("ui mip bias: UI vertex shader %p learned from UI program PS %08x (the unclipped twin of clip program %08x) (%ld known)",
						     (void*)vs, kUiTwin[which].fnv, kUiClip[which].fnv, UiBias_VsCount());
					else if (prog)
						ULOG("ui mip bias: UI vertex shader %p learned from clip program PS %08x (%ld known)", (void*)vs, kUiClip[which].fnv, UiBias_VsCount());
					else
						ULOG("ui mip bias: UI vertex shader %p learned from a draw with no vertex-shader constant buffer on a UI context, PS %p "
						     "(%ld known; UI on UI contexts only)", (void*)vs, (void*)ps, UiBias_VsCount());
				}
				if (addCtx) UiBiasAddCtxLocked(c);
				ReleaseSRWLockExclusive(&g_uiBiasLock);
			}
			ui = prog ? UiBiasIsClipVs(vs) : UiBiasIsCtxVs(vs);
		}
		if (ps) ps->Release();
	}
	vs->Release();
	return ui;
}

void UiBias_DescribeDraw(ID3D11DeviceContext* c, char* buf, size_t n)
{
	if (!buf || !n) return;
	buf[0] = 0;
	if (!c) return;
	ID3D11VertexShader* vs = nullptr;
	ID3D11PixelShader* ps = nullptr;
	c->VSGetShader(&vs, nullptr, nullptr);
	c->PSGetShader(&ps, nullptr, nullptr);
	UINT ncb = 0;
	UiBiasVsNoConstants(c, &ncb);
	const char* kind = !vs ? "" : UiBiasIsClipVs(vs) ? " (ui, clip-learned)" : UiBiasIsCtxVs(vs) ? " (ui on UI contexts, context-learned)" : "";
	bool twin = false;
	const int which = UiBiasProgramOf(ps, &twin);
	char prog[40] = "";
	if (which >= 0) _snprintf_s(prog, _TRUNCATE, twin ? " (twin of %08x)" : " (clip program %08x)", kUiClip[which].fnv);
	_snprintf_s(buf, n, _TRUNCATE, "vs %p%s, %u vs constant buffers, ps %p%s, %s context, %s", (void*)vs, kind,
	            ncb, (void*)ps, prog, UiBiasIsUiCtx(c) ? "a UI" : "not a UI", c->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE ? "immediate" : "deferred");
	if (vs) vs->Release();
	if (ps) ps->Release();
}

LONG UiBias_CtxCount() { return g_uiBiasCtxN; }

bool UiBias_Pre(ID3D11DeviceContext* c, UiBiasSave* s)
{
	const LONG bits = g_uiBiasBits;
	const LONG linear = g_uiLinear;
	if ((!bits && !linear) || UiScale_AppliedPct() == 0 || UiOwnGet()) return false;
	if (!UiBias_IsUiDraw(c)) return false;
	// ui_art_linear: which of the slots hold UI art (the art switch's substitutes)
	unsigned art = 0;
	unsigned (*const test)(UINT, ID3D11ShaderResourceView* const*) = g_uiSubTest;
	if (linear && test)
	{
		ID3D11ShaderResourceView* v[kUiBiasSlots] = {};
		c->PSGetShaderResources(0, kUiBiasSlots, v);
		art = test(kUiBiasSlots, v);
		for (int i = 0; i < kUiBiasSlots; ++i) if (v[i]) v[i]->Release();
		if (!bits && !art) return false;
	}
	ID3D11SamplerState* cur[kUiBiasSlots] = {};
	c->PSGetSamplers(0, kUiBiasSlots, cur);
	ID3D11SamplerState* rep[kUiBiasSlots] = {};
	bool any = false, anyLinear = false;
	AcquireSRWLockExclusive(&g_uiBiasLock);
	if (g_uiBiasBits == bits && g_uiLinear == linear)   // not turned off or changed since the check above
	{
		const float bias = UiBiasFloat(bits);
		for (int i = 0; i < kUiBiasSlots; ++i)
		{
			const bool lin = (art >> i) & 1u;
			rep[i] = cur[i] ? UiBiasCopyOfLocked(c, cur[i], bias, lin) : nullptr;
			if (rep[i] != cur[i]) { any = true; if (lin) anyLinear = true; }
		}
		if (any) c->PSSetSamplers(0, kUiBiasSlots, rep);
	}
	ReleaseSRWLockExclusive(&g_uiBiasLock);
	if (anyLinear) InterlockedIncrement(&g_uiLinearDraws);
	if (!any)
	{
		for (int i = 0; i < kUiBiasSlots; ++i) if (cur[i]) cur[i]->Release();
		return false;
	}
	for (int i = 0; i < kUiBiasSlots; ++i) s->orig[i] = cur[i];   // references held until Post
	InterlockedIncrement(&g_uiBiasDraws);
	return true;
}

void UiBias_Post(ID3D11DeviceContext* c, const UiBiasSave* s)
{
	ID3D11SamplerState* orig[kUiBiasSlots];
	for (int i = 0; i < kUiBiasSlots; ++i) orig[i] = s->orig[i];
	c->PSSetSamplers(0, kUiBiasSlots, orig);
	for (int i = 0; i < kUiBiasSlots; ++i) if (orig[i]) orig[i]->Release();
}

void UiClip_Map(ID3D11DeviceContext* c, ID3D11Resource* r, UINT sub, D3D11_MAP t, const D3D11_MAPPED_SUBRESOURCE* m)
{
	if (UiOwnGet() || sub || !r || !m || !m->pData || (t != D3D11_MAP_WRITE_DISCARD && t != D3D11_MAP_WRITE)) return;
	UiClipThreadGen();
	if (!UiClipIsCb(r)) return;
	int i = 0; for (; i < t_uiClipMapN; ++i) if (t_uiClipMap[i].c == c && t_uiClipMap[i].r == r) break;
	if (i == t_uiClipMapN) { if (t_uiClipMapN == 4) return; ++t_uiClipMapN; }
	t_uiClipMap[i].c = c; t_uiClipMap[i].r = r; t_uiClipMap[i].p = m->pData;
}

void UiClip_Unmap(ID3D11DeviceContext* c, ID3D11Resource* r, UINT sub)
{
	if (UiOwnGet() || sub) return;
	UiClipThreadGen();
	for (int i = 0; i < t_uiClipMapN; ++i)
		if (t_uiClipMap[i].c == c && t_uiClipMap[i].r == r)
		{
			const UiClipMapRec m = t_uiClipMap[i];
			t_uiClipMap[i] = t_uiClipMap[--t_uiClipMapN];
			// Task 33: an address the cache knows may now be another kind of resource (no reference is held): GetDesc through
			// ID3D11Buffer* on a texture would write its larger description past bd
			D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
			r->GetType(&dim);
			if (dim != D3D11_RESOURCE_DIMENSION_BUFFER) return;
			D3D11_BUFFER_DESC bd; ((ID3D11Buffer*)r)->GetDesc(&bd);
			UiClipShadow* sh = UiClipShadowOf(c, r, true);
			if (!sh) return;
			sh->n = bd.ByteWidth <= sizeof(sh->d) ? bd.ByteWidth : 0;
			if (sh->n) memcpy(sh->d, m.p, sh->n);
			return;
		}
}

// =========================================================================================================================
// The mouse (ui_mouse_scale; idea-ui-scaling.md 6b)
// With the layout at W/s x H/s the EXE hit-tests the UI, places tooltips and picks hexes in layout pixels, but the window's
// mouse messages carry real client pixels. Mapping them in the window procedure is not enough: the EXE's message loop reads
// the queued MSG itself (PeekMessageW) before DispatchMessage, so a subclass left two positions alternating. This hooks the
// EXE's own PeekMessageW import instead: each mouse message it takes for the game window has lParam (client coordinates;
// screen coordinates for the wheel) and pt (screen) mapped by layout / client per axis, so the loop and the window
// procedure see the same layout position. Windows' own hit-testing and the cursor image are left alone.
// The slot is shared: the proxy's FixSmoothWheel puts its thunk there first, so this hook calls that thunk. The EXE unloads
// the proxy at every return to the main menu, and the proxy gives the slot back only while it holds its own thunk, so this
// hook would go on calling an unloaded image. The loader notification therefore switches the hook to user32's PeekMessageW
// when the module it calls is unloaded; the next proxy then installs on top of this hook and chains to it.
// The EXE also posts mouse messages of its own (its re-post of the last position it read, about every 0.4 s), in layout
// pixels already. Windows gives a posted mouse message its lParam as pt, so in a window the re-post's position does not
// match its pt and it is left alone; in full screen (client origin = screen origin) the two match, and it was mapped
// again (Task 27: the hover lost after a second, the game's mouse halved towards the top left at each re-post). The
// EXE's PostMessageA import is therefore hooked too: its mouse posts to the game window are recorded, and a recorded
// message is left as it was.
// =========================================================================================================================
typedef BOOL (WINAPI* PFN_PeekMessageW)(LPMSG, HWND, UINT, UINT, UINT);
typedef BOOL (WINAPI* PFN_PostMessageA)(HWND, UINT, WPARAM, LPARAM);
static PFN_PeekMessageW volatile g_uiMouseOrig;
static volatile LONG g_uiMouseRechained;
static volatile LONG g_uiGameUnloads;
static HWND volatile g_uiMouseHwnd;
static volatile LONG g_uiMouseOn, g_uiMouseLw, g_uiMouseLh;
static volatile LONG g_uiMouseScaled, g_uiMouseSkipped, g_uiMouseSkipLogged;
// The EXE's own posts: a record per mouse message it posted to the game window and that has not been taken from the queue
// yet, oldest first, under g_uiPostedLock (the EXE may post from any thread).
struct UiPosted { UINT msg; WPARAM wp; LPARAM lp; DWORD tick; };
static PFN_PostMessageA volatile g_uiPostOrig;
static SRWLOCK g_uiPostedLock = SRWLOCK_INIT;
static UiPosted g_uiPosted[kUiPostedMax];
static volatile LONG g_uiPostedN;
static volatile LONG g_uiPostedLeft, g_uiPostedLogged;
static DWORD (WINAPI* volatile g_uiTick)() = GetTickCount;

// Under the lock: records older than kUiPostedMs dropped.
static void UiPostedExpireLocked(DWORD now)
{
	LONG keep = 0;
	for (LONG i = 0; i < g_uiPostedN; ++i)
		if (now - g_uiPosted[i].tick <= (DWORD)kUiPostedMs) g_uiPosted[keep++] = g_uiPosted[i];
	g_uiPostedN = keep;
}
// Whether m is a message the EXE posted (a record matches its message, wParam and lParam); its record taken when take.
static bool UiPostedMatch(const MSG* m, bool take)
{
	if (!g_uiPostedN) return false;   // the common case, without the lock
	bool found = false;
	AcquireSRWLockExclusive(&g_uiPostedLock);
	UiPostedExpireLocked(g_uiTick());
	for (LONG i = 0; i < g_uiPostedN; ++i)
	{
		const UiPosted& r = g_uiPosted[i];
		if (r.msg != m->message || r.wp != m->wParam || r.lp != m->lParam) continue;
		found = true;
		if (take)
		{
			for (LONG j = i + 1; j < g_uiPostedN; ++j) g_uiPosted[j - 1] = g_uiPosted[j];
			--g_uiPostedN;
		}
		break;
	}
	ReleaseSRWLockExclusive(&g_uiPostedLock);
	return found;
}

BOOL WINAPI UiMouse_Post(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
	const bool mine = h && h == g_uiMouseHwnd && UiMouseKindOf(msg) != UIMK_NONE;
	UiPosted rec = { msg, wp, lp, 0 };
	if (mine)
	{
		// recorded before it is posted: the main thread may take it from the queue before PostMessageA returns
		AcquireSRWLockExclusive(&g_uiPostedLock);
		rec.tick = g_uiTick();
		UiPostedExpireLocked(rec.tick);
		if (g_uiPostedN == kUiPostedMax)
		{
			for (LONG j = 1; j < g_uiPostedN; ++j) g_uiPosted[j - 1] = g_uiPosted[j];
			--g_uiPostedN;
		}
		g_uiPosted[g_uiPostedN] = rec;
		InterlockedIncrement(&g_uiPostedN);
		ReleaseSRWLockExclusive(&g_uiPostedLock);
	}
	const BOOL ok = g_uiPostOrig(h, msg, wp, lp);
	if (mine && !ok)
	{
		// not posted: its record goes (the newest one that matches)
		AcquireSRWLockExclusive(&g_uiPostedLock);
		for (LONG i = g_uiPostedN - 1; i >= 0; --i)
		{
			const UiPosted& r = g_uiPosted[i];
			if (r.msg != msg || r.wp != wp || r.lp != lp) continue;
			for (LONG j = i + 1; j < g_uiPostedN; ++j) g_uiPosted[j - 1] = g_uiPosted[j];
			--g_uiPostedN;
			break;
		}
		ReleaseSRWLockExclusive(&g_uiPostedLock);
	}
	return ok;
}

UiMouseKind UiMouseKindOf(UINT msg)
{
	if ((msg >= WM_MOUSEFIRST && msg <= WM_MBUTTONDBLCLK) || (msg >= WM_XBUTTONDOWN && msg <= WM_XBUTTONDBLCLK) || msg == WM_MOUSEHOVER)
		return UIMK_CLIENT;
	if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL) return UIMK_SCREEN;
	return UIMK_NONE;
}

void UiMouseMapPoint(POINT* p, POINT o, LONG lw, LONG lh, LONG cw, LONG ch)
{
	p->x = (LONG)((LONGLONG)(p->x - o.x) * lw / cw) + o.x;
	p->y = (LONG)((LONGLONG)(p->y - o.y) * lh / ch) + o.y;
}

bool UiMouseOnFor(int32_t w, int32_t h, LONG cw, LONG ch)
{
	return w > 0 && h > 0 && cw > 0 && ch > 0 && w <= cw && h <= ch && (w < cw || h < ch);
}

BOOL WINAPI UiMouse_Peek(LPMSG m, HWND hw, UINT lo, UINT hi, UINT rm)
{
	const BOOL got = g_uiMouseOrig(m, hw, lo, hi, rm);
	if (!got || !m || !m->hwnd || m->hwnd != g_uiMouseHwnd) return got;
	const UINT msg = m->message;
	const UiMouseKind kind = UiMouseKindOf(msg);
	if (kind == UIMK_NONE) return got;
	// the EXE's own post (already in layout pixels): as it was, its record taken once it leaves the queue (also while off)
	if (UiPostedMatch(m, (rm & PM_REMOVE) != 0))
	{
		if (!g_uiMouseOn) return got;
		InterlockedIncrement(&g_uiPostedLeft);
		if (InterlockedIncrement(&g_uiPostedLogged) <= 4)
			ULOG("ui mouse scale: message 0x%04X left as it was: posted by the EXE at %d,%d", msg, (int)(short)LOWORD(m->lParam), (int)(short)HIWORD(m->lParam));
		return got;
	}
	if (!g_uiMouseOn) return got;
	const bool screen = kind == UIMK_SCREEN;
	RECT rc;
	const LONG lw = g_uiMouseLw, lh = g_uiMouseLh;
	if (lw <= 0 || lh <= 0 || !GetClientRect(m->hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return got;
	POINT p = { (short)LOWORD(m->lParam), (short)HIWORD(m->lParam) };
	// Only input as Windows made it: its lParam is where pt (the cursor, screen) was. A message whose position does not
	// match pt was posted by someone with coordinates of their own (the EXE re-posts mouse messages it has already read, in
	// layout pixels): mapping it again would halve it twice.
	POINT c = m->pt;
	if (!screen) ScreenToClient(m->hwnd, &c);
	if (c.x != p.x || c.y != p.y)
	{
		InterlockedIncrement(&g_uiMouseSkipped);
		if (InterlockedIncrement(&g_uiMouseSkipLogged) <= 8)
			ULOG("ui mouse scale: message 0x%04X left as it was: position %ld,%ld, cursor %ld,%ld (%s)", msg, p.x, p.y, c.x, c.y, screen ? "screen" : "client");
		return got;
	}
	POINT o = { 0, 0 };
	ClientToScreen(m->hwnd, &o);
	const POINT zero = { 0, 0 };
	UiMouseMapPoint(&p, screen ? o : zero, lw, lh, rc.right, rc.bottom);
	m->lParam = MAKELPARAM((WORD)(short)p.x, (WORD)(short)p.y);
	UiMouseMapPoint(&m->pt, o, lw, lh, rc.right, rc.bottom);
	InterlockedIncrement(&g_uiMouseScaled);
	return got;
}

// Under the loader lock, on the unloading thread: if the hook calls into the image being unloaded, it calls user32 from
// now on. Nothing else is done here (no log, no allocation).
void CALLBACK UiMouse_OnDll(ULONG reason, const UiLdrNotification* d, void*)
{
	if (reason != 2 || !d) return;   // LDR_DLL_NOTIFICATION_REASON_UNLOADED
	static const wchar_t kGame[] = L"CvGameCore_Expansion2.dll";
	if (d->BaseDllName && d->BaseDllName->Buffer && d->BaseDllName->Length == (sizeof(kGame) - sizeof(wchar_t)) &&
	    !_wcsnicmp(d->BaseDllName->Buffer, kGame, d->BaseDllName->Length / sizeof(wchar_t)))
		InterlockedIncrement(&g_uiGameUnloads);
	const uintptr_t o = (uintptr_t)g_uiMouseOrig, b = (uintptr_t)d->DllBase;
	if (o && o >= b && o < b + d->SizeOfImage)
	{
		InterlockedExchangePointer((void* volatile*)&g_uiMouseOrig, (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PeekMessageW"));
		InterlockedIncrement(&g_uiMouseRechained);
	}
	const uintptr_t po = (uintptr_t)g_uiPostOrig;
	if (po && po >= b && po < b + d->SizeOfImage)
		InterlockedExchangePointer((void* volatile*)&g_uiPostOrig, (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PostMessageA"));
}

void** UiMouse_ImportSlot(uintptr_t base, const char* name)
{
	const IMAGE_NT_HEADERS32* nt = (const IMAGE_NT_HEADERS32*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	if (!dir.VirtualAddress) return nullptr;
	for (const IMAGE_IMPORT_DESCRIPTOR* id = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); id->Name; ++id)
	{
		if (_stricmp((const char*)(base + id->Name), "USER32.dll") || !id->OriginalFirstThunk) continue;
		const IMAGE_THUNK_DATA32* names = (const IMAGE_THUNK_DATA32*)(base + id->OriginalFirstThunk);
		void** slots = (void**)(base + id->FirstThunk);
		for (int i = 0; names[i].u1.AddressOfData; ++i)
			if (!(names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG32) &&
			    !strcmp((const char*)((const IMAGE_IMPORT_BY_NAME*)(base + names[i].u1.AddressOfData))->Name, name))
				return &slots[i];
	}
	return nullptr;
}

typedef void (CALLBACK* PFN_UiLdrNotify)(ULONG reason, const UiLdrNotification* data, void* ctx);
typedef LONG (NTAPI* PFN_LdrRegisterDllNotification)(ULONG flags, PFN_UiLdrNotify fn, void* ctx, void** cookie);

// The slot swapped to hook, its old value in *orig, once the loader notification is registered (so a module the hook calls
// can never unload under it). False with why (nothing written) when it cannot.
static bool UiHookSlot(void** slot, void* hook, void* volatile* orig, const char* name, char* why, size_t whyN)
{
	static bool registered;
	DWORD old = 0;
	if (!slot || !*slot || !VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old))
	{ _snprintf_s(why, whyN, _TRUNCATE, "the EXE's %s import %s", name, slot && *slot ? "is not writable" : "was not found"); return false; }
	if (!registered)
	{
		PFN_LdrRegisterDllNotification reg = (PFN_LdrRegisterDllNotification)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
		static void* cookie;
		if (!reg || reg(0, UiMouse_OnDll, nullptr, &cookie) < 0)
		{
			VirtualProtect(slot, sizeof(void*), old, &old);
			_snprintf_s(why, whyN, _TRUNCATE, "no loader notification (LdrRegisterDllNotification), so a module the hook calls could unload under it");
			return false;
		}
		registered = true;
	}
	InterlockedExchangePointer(orig, *slot);
	InterlockedExchangePointer(slot, hook);
	VirtualProtect(slot, sizeof(void*), old, &old);
	return true;
}

bool UiMouse_Install(void** slot, char* why, size_t whyN)
{
	return UiHookSlot(slot, (void*)UiMouse_Peek, (void* volatile*)&g_uiMouseOrig, "PeekMessageW", why, whyN);
}

bool UiMouse_InstallPost(void** slot, char* why, size_t whyN)
{
	return UiHookSlot(slot, (void*)UiMouse_Post, (void* volatile*)&g_uiPostOrig, "PostMessageA", why, whyN);
}

void* UiMouse_Orig() { return (void*)g_uiMouseOrig; }
void* UiMouse_PostOrig() { return (void*)g_uiPostOrig; }
LONG UiMouse_PostedCount() { return g_uiPostedN; }
LONG UiMouse_TakePostedLeft() { return InterlockedExchange(&g_uiPostedLeft, 0); }
void UiMouse_SetTickForTest(DWORD (WINAPI* tick)()) { g_uiTick = tick ? tick : GetTickCount; }
void UiMouse_Set(HWND target, LONG lw, LONG lh, bool on)
{
	g_uiMouseHwnd = target; g_uiMouseLw = lw; g_uiMouseLh = lh;
	InterlockedExchange(&g_uiMouseOn, on ? 1 : 0);
}
LONG UiMouse_GameUnloads() { return g_uiGameUnloads; }
bool UiMouse_TakeRechained() { return InterlockedExchange(&g_uiMouseRechained, 0) != 0; }
LONG UiMouse_TakeScaled() { return InterlockedExchange(&g_uiMouseScaled, 0); }
LONG UiMouse_TakeSkipped() { return InterlockedExchange(&g_uiMouseSkipped, 0); }
void UiMouse_ResetForTest()
{
	g_uiMouseOrig = nullptr; g_uiMouseRechained = 0; g_uiGameUnloads = 0; g_uiMouseHwnd = nullptr;
	g_uiMouseOn = g_uiMouseLw = g_uiMouseLh = 0; g_uiMouseScaled = g_uiMouseSkipped = g_uiMouseSkipLogged = 0;
	AcquireSRWLockExclusive(&g_uiPostedLock);
	g_uiPostOrig = nullptr; g_uiPostedN = 0; g_uiPostedLeft = g_uiPostedLogged = 0;
	ReleaseSRWLockExclusive(&g_uiPostedLock);
}
