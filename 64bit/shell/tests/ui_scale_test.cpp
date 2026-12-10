// ui_scale_test.cpp - unit test of composite/ui_scale.cpp (UI scaling: ui_scale, ui_clip_scale, ui_mouse_scale;
// research/05-graphics-composition/idea-ui-scaling.md). Written 2026-12-06 for this repository (GPL-3.0-or-later). A
// program with one hidden window (never shown), started by shell/tests/test_ui_scale.py on the tests' hidden desktop;
// never loaded into the game, nothing of the EXE read. Sections:
//   layout     UiScaleLayout (the scale, rounding, the 768-high cap), UiScaleOrtho (corners to NDC, m22/m32 kept),
//              UiScaleWrite (layout, projection, g_Viewport W/H only);
//   load screen (Task 31) UiScaleLoadClosed and the hold: the first write of each game waits for the game's close of
//              its load screen (or a size set in the game), on the first load and on a load from inside a game; HELD once
//              per game; a close with no grid kept; a grid seq bump and a game DLL reload (counts back to 0) lose nothing
//              and release nothing early; the size changed in the game unaffected; Task 33: as the composite's Present
//              runs it (PresentStep), a game loaded after an exit with the scale off is held when its size arrives;
//   state      UiScaleView / UiScaleDecide over game sequences: the first write waits for the map camera, kept through the
//              Strategic View, written again when the EXE writes the client size (a resize), the full size back when the
//              map grid goes (the main menu came back at 2x before), left alone when the EXE wrote its own size or the
//              UIManager changed, a game DLL unload ends it and the next game waits for the grid to go and come back,
//              the camera OK in the front end without a grid never scales; the scale changed during a game (rescaled
//              when our layout is there, the full size back on off, on again with the map camera), the applied percent;
//   clip-math  UiClipFactor, UiClipViewXf (viewport origin and size, no viewport = back buffer, identity, no layout),
//              UiClipScaleRect;
//   scan       UiClipScan on a synthetic PE32 image with test blobs: the handle after the create call (a store between
//              push and call is the previous program's), no call, a store too far, a store outside the image, a second
//              site, a blob in an executable or unreadable section, a size field past the section, an FNV mismatch, and
//              a `push 0` site never given to a program whose blob was not found; the real table finds nothing there;
//   objects    UiClipObjects: a pixel shader kept, a buffer refused by QueryInterface, null, a handle >= 1024, none;
//   draw       UiClip_Pre / Post / Map / Unmap on a WARP device: the first frame (no bytes seen) not scaled, the EXE's
//              bytes copied at Unmap, the rectangle uploaded scaled for the clip draw only (every other byte the EXE's)
//              and the EXE's bytes back after it, a viewport offset, no viewport, the identity, another shader, our own
//              calls (ownFlag), WRITE_NO_OVERWRITE and sub-resources ignored, a register past the buffer, a buffer over
//              1024 bytes, no layout, at most 8 buffers; Task 33: a texture at a cached address never read as a buffer,
//              a smaller buffer at a cached address never given the old shadow, the device's end (UiClip_ReleaseDevice)
//              forgets the buffers and the shadows;
//   contexts   one buffer written on two deferred contexts: each draw gets its own context's rectangle scaled and its own
//              bytes back; the immediate context, which wrote nothing, is not scaled;
//   bias       UiBias_Set / Pre / Post on a WARP device, drawing a texture whose mip level n holds n at a level of detail of
//              0.6 through a point-mip sampler: level 1 as drawn; level 0 once the bias is set, a scale is in force and the
//              draw's vertex shader was learned from a clip program's draw (on the immediate and a deferred context); a
//              map vertex shader never biased; the EXE's sampler back after each draw; one copy per sampler, its
//              description the original's with the bias added; another bias releases the copies; off (0, no scale in
//              force) draws level 1 again and holds no copy; no sampler bound; our own calls; at most 64 copies;
//              bias second vs (Task 21: the constant-free rule); bias twin (Task 23: a draw through the unclipped twin of a clip
//              program, its vertex shader with 2 constant buffers, before any clip draw: UI and learned; a map draw on the same
//              context and draws on another context are not; the cap shared with the clip programs); bias housekeeping (a
//              promoted shader counted once, the UI-context table's cap logged once, the device's release forgets everything);
//   mouse      UiMouseKindOf, UiMouseMapPoint, UiMouseOnFor, UiMouse_ImportSlot on synthetic images (by name, case, an
//              ordinal entry, a descriptor without names, none); the hook through a scripted PeekMessageW: client and
//              wheel messages mapped (lParam and pt), negative positions, a re-posted message (position not the cursor's)
//              left alone and counted, another window, off, no layout, a key message, nothing read;
//   posted     (Task 27) the EXE's own mouse posts through its PostMessageA slot: recorded, left as they were when they
//              come back (PM_NOREMOVE keeps the record, PM_REMOVE takes it), the full-screen re-post chain stays put, duplicates,
//              other windows / messages / wParams / failed posts not recorded, expiry, the cap, the loader notification;
//   unload     the hook chained to a real DLL (tests' ui_peek_peer.dll), the DLL unloaded: the hook calls user32's
//              PeekMessageW from then on (the crash at Exit to Main Menu came from calling the unloaded proxy's thunk);
//              a copy named CvGameCore_Expansion2.dll counts as a game unload; the loader notification's other cases;
//              Install's refusals.
// Usage: ui_scale_test.exe <scratch folder> [--expect-fail]. Prints "ui_scale_test: <section>: done" per section and
// "ui_scale_test: OK <n> checks" with exit 0, or every failed check and exit 1; exit 2 without the scratch folder.
// --expect-fail adds one check that must fail (the runner's own negative).
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include "ui_scale.h"
#include "PSHostUi.h"
#include "PSComposite.h"
#include "PSServer.h"
#include "PSGrid.h"
#include "VSFullscreen.h"
#include "VSGrid.h"
#include "PSMipProbe.h"

static int g_checks, g_fails;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_fails; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool Near(float a, float b) { return fabsf(a - b) <= 1e-5f * (1.0f + fabsf(b)); }

static std::string g_logText;
static void Log(const char* fmt, ...)
{
	char b[2048];
	va_list ap; va_start(ap, fmt); _vsnprintf_s(b, _TRUNCATE, fmt, ap); va_end(ap);
	g_logText += b; g_logText += "\n";
}
static bool LogHas(const char* s) { return g_logText.find(s) != std::string::npos; }
static int Count(const std::string& text, const char* s)
{
	int n = 0;
	for (size_t p = text.find(s); p != std::string::npos; p = text.find(s, p + 1)) ++n;
	return n;
}
static __declspec(thread) int t_own;
static int* OwnFlag() { return &t_own; }

// =========================================================================================================================
static void TestLayout()
{
	int32_t nw = 0, nh = 0;
	double s = UiScaleLayout(3840, 2160, 200, &nw, &nh);
	CHECK(s == 2.0 && nw == 1920 && nh == 1080);
	s = UiScaleLayout(5120, 2160, 200, &nw, &nh);
	CHECK(s == 2.0 && nw == 2560 && nh == 1080);
	s = UiScaleLayout(2560, 1440, 150, &nw, &nh);             // 1706.67 rounds up, 960
	CHECK(s == 1.5 && nw == 1707 && nh == 960);
	s = UiScaleLayout(3072, 1536, 200, &nw, &nh);             // exactly 768 high: not capped
	CHECK(s == 2.0 && nw == 1536 && nh == 768);
	s = UiScaleLayout(1920, 1080, 200, &nw, &nh);             // capped: 1080 / 768
	CHECK(fabs(s - 1.40625) < 1e-12 && nw == 1365 && nh == 768);
	s = UiScaleLayout(3840, 2160, 400, &nw, &nh);             // capped at 2.8125
	CHECK(fabs(s - 2.8125) < 1e-12 && nw == 1365 && nh == 768);
	s = UiScaleLayout(3840, 2160, 125, &nw, &nh);
	CHECK(s == 1.25 && nw == 3072 && nh == 1728);
	s = UiScaleLayout(3841, 2161, 200, &nw, &nh);             // 1920.5 and 1080.5 round half up
	CHECK(nw == 1921 && nh == 1081);

	float m[16];
	for (int i = 0; i < 16; ++i) m[i] = 99.0f + i;
	m[10] = -0.25f; m[14] = 0.125f;                           // 1/(zn-zf), zn/(zn-zf) as the EXE built them
	UiScaleOrtho(m, 1920, 1080);
	CHECK(Near(m[0], 2.0f / 1920.0f) && Near(m[5], -2.0f / 1080.0f) && m[10] == -0.25f && m[14] == 0.125f);
	CHECK(m[12] == -1.0f && m[13] == 1.0f && m[15] == 1.0f);
	CHECK(m[1] == 0 && m[2] == 0 && m[3] == 0 && m[4] == 0 && m[6] == 0 && m[7] == 0 && m[8] == 0 && m[9] == 0 && m[11] == 0);
	// row vectors (D3DX): (0,0) -> (-1, 1), (w,h) -> (1, -1), the centre -> (0, 0)
	CHECK(Near(0 * m[0] + m[12], -1.0f) && Near(0 * m[5] + m[13], 1.0f));
	CHECK(Near(1920 * m[0] + m[12], 1.0f) && Near(1080 * m[5] + m[13], -1.0f));
	CHECK(Near(960 * m[0] + m[12], 0.0f) && Near(540 * m[5] + m[13], 0.0f));

	static unsigned char ui[0x700];
	memset(ui, 0xCD, sizeof(ui));
	float* o = (float*)(ui + UISCALE_UI_ORTHO);
	o[10] = -0.5f; o[14] = 0.25f;
	uint32_t vp[6] = { 7, 8, 3840, 2160, 0, 0x3F800000u };
	UiScaleWrite(ui, vp, 1920, 1080);
	CHECK(*(int32_t*)(ui + UISCALE_UI_LAYOUT_W) == 1920 && *(int32_t*)(ui + UISCALE_UI_LAYOUT_W + 4) == 1080);
	CHECK(Near(o[0], 2.0f / 1920.0f) && Near(o[5], -2.0f / 1080.0f) && o[10] == -0.5f && o[14] == 0.25f);
	CHECK(vp[0] == 7 && vp[1] == 8 && vp[2] == 1920 && vp[3] == 1080 && vp[4] == 0 && vp[5] == 0x3F800000u);
	CHECK(ui[UISCALE_UI_ORTHO - 1] == 0xCD && ui[UISCALE_UI_ORTHO + 64] == 0xCD && ui[UISCALE_UI_LAYOUT_W - 1] == 0xCD && ui[UISCALE_UI_LAYOUT_W + 8] == 0xCD);
	UiScaleWrite(ui, nullptr, 3840, 2160);   // no viewport: the UIManager only
	CHECK(*(int32_t*)(ui + UISCALE_UI_LAYOUT_W) == 3840 && *(int32_t*)(ui + UISCALE_UI_LAYOUT_W + 4) == 2160 && vp[2] == 1920);
	printf("ui_scale_test: layout: done\n");
}

// =========================================================================================================================
struct Tick { bool camView, camOk, grid; LONG unloads; void* ui; int32_t w, h; };
// Task 31: the proxy's half of the UI scale block as the composite reads it each tick (UiScaleBlockTick): whether it carries
// the counts (a version 2 block), the load screens closed and the sizes set in the game since the proxy started
struct Blk { bool has; uint32_t closes, changes; };
static const Blk kNoCount = { false, 0, 0 };   // no block yet, or a version 1 block (an older proxy): never held
static UiScaleAct Step(UiScaleState* s, const Tick& t, const char** why, int pct = 200, int32_t cw = 3840, int32_t ch = 2160,
                       const Blk& blk = kNoCount, uint32_t seq = 1)
{
	const bool shown = UiScaleLoadClosed(s, t.grid, seq, blk.has, blk.closes, blk.changes);
	const bool view = UiScaleView(s, t.camView, t.grid, t.unloads);
	int32_t nw = cw, nh = ch;
	double sc = 1.0;
	if (pct > 100) sc = UiScaleLayout(cw, ch, pct, &nw, &nh);
	const UiScaleIn in = { view, t.camOk, t.grid, t.ui, t.w, t.h, cw, ch, nw, nh, pct > 100, shown, sc };
	return UiScaleDecide(s, in, why);
}
// Task 32: a tick as the composite's Present runs it (UiClipTick): UiScaleLoadClosed every tick, then the layout write only
// when UiScaleGate says so (the scale wanted, or our size still written); UISA_NONE on a tick it does not run
static UiScaleAct GatedStep(UiScaleState* s, const Tick& t, const char** why, int pct, const Blk& blk = kNoCount, uint32_t seq = 1)
{
	const int32_t cw = 3840, ch = 2160;
	const bool shown = UiScaleLoadClosed(s, t.grid, seq, blk.has, blk.closes, blk.changes);
	bool view = false;
	*why = nullptr;
	if (!UiScaleGate(s, pct > 100, t.camView, t.grid, t.unloads, &view)) return UISA_NONE;
	int32_t nw = cw, nh = ch;
	double sc = 1.0;
	if (pct > 100) sc = UiScaleLayout(cw, ch, pct, &nw, &nh);
	const UiScaleIn in = { view, t.camOk, t.grid, t.ui, t.w, t.h, cw, ch, nw, nh, pct > 100, shown, sc };
	return UiScaleDecide(s, in, why);
}
// Task 33: a Present exactly as the composite runs it with the shipped ini (ui_clip_scale and ui_mouse_scale 0): UiClipTick
// (UiScaleLoadClosed, then the gate and the layout write) only while the scale is wanted or our size is written; else only
// the tracking tick (UiScaleTrackTick: UiScaleGate). UISA_NONE on a Present that writes nothing.
static UiScaleAct PresentStep(UiScaleState* s, const Tick& t, const char** why, int pct, const Blk& blk, uint32_t seq)
{
	*why = nullptr;
	bool view = false;
	if (!(pct > 100 || s->active)) { UiScaleGate(s, false, t.camView, t.grid, t.unloads, &view); return UISA_NONE; }
	const int32_t cw = 3840, ch = 2160;
	const bool shown = UiScaleLoadClosed(s, t.grid, seq, blk.has, blk.closes, blk.changes);
	if (!UiScaleGate(s, pct > 100, t.camView, t.grid, t.unloads, &view)) return UISA_NONE;
	int32_t nw = cw, nh = ch;
	double sc = 1.0;
	if (pct > 100) sc = UiScaleLayout(cw, ch, pct, &nw, &nh);
	const UiScaleIn in = { view, t.camOk, t.grid, t.ui, t.w, t.h, cw, ch, nw, nh, pct > 100, shown, sc };
	return UiScaleDecide(s, in, why);
}
// Task 31: a tick at 3840 x 2160 with the proxy's block p (version 2); closed: the game closed a load screen just before it
// (the proxy's count moves on), changed: the size was set in the game's Options (the block's changes move on); grid seq seq
static UiScaleAct LoadTick(UiScaleState* s, Blk* p, const Tick& t, bool closed, uint32_t seq, const char** why, int pct = 200,
                           bool changed = false)
{
	p->has = true;
	if (closed) p->closes++;
	if (changed) p->changes++;
	return Step(s, t, why, pct, 3840, 2160, *p, seq);
}

// Task 31 (live run 3): the load screen lays itself out at the size it finds when it opens. The scale was written as
// soon as the map camera came up under it, 2 s after the grid (16:12:14 in the owner's log): the load screen drawn at 2x,
// its Continue button off screen. Now the first write of each game waits for the game's close of its load screen, or a
// size set in the game (fix round 1: the Options cannot open under the load screen, so a missed close never leaves the
// scale off for the game).
static void TestLoadScreen()
{
	int a = 0;
	void* ui = &a;
	const char* why = nullptr;
	const Tick menu = { true, true, false, 0, ui, 3840, 2160 }, map = { true, true, true, 0, ui, 3840, 2160 };
	const Tick ours = { true, true, true, 0, ui, 1920, 1080 }, gone = { true, true, false, 0, ui, 1920, 1080 };
	// the first load from the main menu: the front end (no grid), the grid valid under the load screen, the camera OK
	// under it (load stage 8) -> held at the full size, once logged; Continue (Events.LoadScreenClose) -> written
	{
		UiScale_ResetApplied();
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, menu, false, 1, &why) == UISA_NONE);   // the main menu
		CHECK(LoadTick(&s, &p, { false, false, true, 0, ui, 3840, 2160 }, false, 3, &why) == UISA_NONE);  // loading: no camera yet
		CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_HELD && !s.active);
		CHECK(UiScale_AppliedPct() == 0);
		for (int i = 0; i < 50; ++i)   // the load screen waits for the player: nothing written, HELD not repeated
			CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_NONE && !s.active);
		CHECK(UiScale_AppliedPct() == 0);
		CHECK(LoadTick(&s, &p, map, true, 3, &why) == UISA_WRITE && s.active && s.ww == 1920 && (s.released & 1));
		CHECK(UiScale_AppliedPct() == 200);
		// the game goes on: no further close changes nothing
		CHECK(LoadTick(&s, &p, ours, false, 3, &why) == UISA_NONE && s.active && !s.released);
		CHECK(LoadTick(&s, &p, { true, false, true, 0, ui, 3840, 2160 }, false, 3, &why) == UISA_WRITE_AGAIN);   // the EXE's own write
		// the size changed in the game's Options (the pulldown): rescaled at once
		CHECK(LoadTick(&s, &p, ours, false, 3, &why, 150, true) == UISA_RESCALE && s.ww == 2560);
		// off and on again in the game: written on the next tick with the map camera
		CHECK(LoadTick(&s, &p, { true, true, true, 0, ui, 2560, 1440 }, false, 3, &why, 0, true) == UISA_FULL_BACK);
		CHECK(LoadTick(&s, &p, map, false, 3, &why, 200, true) == UISA_WRITE && s.ww == 1920);
		// a load from inside the game: the grid goes (the full size back), a new grid seq, the camera still OK from the
		// last game while the load screen is up -> held again, once; Continue -> written
		CHECK(LoadTick(&s, &p, gone, false, 4, &why) == UISA_FULL_BACK && why && strstr(why, "map grid is gone"));
		CHECK(LoadTick(&s, &p, menu, false, 5, &why) == UISA_NONE);
		CHECK(LoadTick(&s, &p, map, false, 6, &why) == UISA_HELD && !s.active);
		for (int i = 0; i < 50; ++i) CHECK(LoadTick(&s, &p, map, false, 6, &why) == UISA_NONE);
		CHECK(UiScale_AppliedPct() == 0);
		CHECK(LoadTick(&s, &p, map, true, 6, &why) == UISA_WRITE && s.active);
		UiScale_ResetApplied();
	}
	// fix round 1: the grid seq bumped on a valid grid (the camera's re-check every 600 frames: the same game) loses nothing
	{
		// a close on the tick of a seq bump releases the hold of that game
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_HELD);
		CHECK(LoadTick(&s, &p, map, true, 4, &why) == UISA_WRITE && s.active);
		// a close seen, then seq bumps while the scale is off: turned on again in the game -> written, not held
		CHECK(LoadTick(&s, &p, ours, false, 4, &why, 0, true) == UISA_FULL_BACK);
		CHECK(LoadTick(&s, &p, map, false, 5, &why, 0) == UISA_NONE);
		CHECK(LoadTick(&s, &p, map, false, 6, &why, 0) == UISA_NONE && s.loadClosed);
		CHECK(LoadTick(&s, &p, map, false, 6, &why, 200, true) == UISA_WRITE);
		// even with no count moving at all (the size from shell_composite.ini, a developer override): still written
		UiScaleState t = {};
		Blk q = {};
		CHECK(LoadTick(&t, &q, map, true, 7, &why) == UISA_WRITE);
		CHECK(LoadTick(&t, &q, ours, false, 8, &why, 0) == UISA_FULL_BACK);
		CHECK(LoadTick(&t, &q, map, false, 9, &why, 0) == UISA_NONE);
		CHECK(LoadTick(&t, &q, map, false, 9, &why, 200) == UISA_WRITE);
	}
	// fix round 1: a close that comes while no grid is valid (multiplayer and hotseat close the load screen by themselves,
	// UI_bc1 LoadScreen.lua) is kept for the next valid grid: never held then
	{
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, menu, false, 1, &why) == UISA_NONE);
		CHECK(LoadTick(&s, &p, menu, true, 2, &why) == UISA_NONE && !s.loadClosed && s.pending);
		CHECK(LoadTick(&s, &p, menu, false, 2, &why) == UISA_NONE && s.pending);
		CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_WRITE && s.active && !s.pending && (s.released & 1));
		// the same on a load from inside a game: the close on the very tick the grid goes is kept, not dropped
		CHECK(LoadTick(&s, &p, gone, true, 3, &why) == UISA_FULL_BACK && !s.loadClosed && s.pending);
		CHECK(LoadTick(&s, &p, map, false, 4, &why) == UISA_WRITE);
	}
	// fix round 1: a size set in the game releases the hold (the Options cannot open under the load screen): a missed close
	// never leaves the scale off for the whole game
	{
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_HELD);
		for (int i = 0; i < 50; ++i) CHECK(LoadTick(&s, &p, map, false, 3, &why) == UISA_NONE);   // the close was missed
		CHECK(LoadTick(&s, &p, map, false, 3, &why, 150, true) == UISA_WRITE && s.active && s.ww == 2560 && s.released == 2);
		// the same size chosen again counts too (the block's changes move on whatever the size)
		UiScaleState t = {};
		Blk q = {};
		CHECK(LoadTick(&t, &q, map, false, 3, &why) == UISA_HELD);
		CHECK(LoadTick(&t, &q, map, false, 3, &why, 200, true) == UISA_WRITE);
		// the scale off during the whole load and turned on in the game: that change releases it
		UiScaleState u = {};
		Blk r = {};
		CHECK(LoadTick(&u, &r, map, false, 3, &why, 0) == UISA_NONE && !u.held);   // off: no hold logged
		CHECK(LoadTick(&u, &r, map, false, 3, &why, 200, true) == UISA_WRITE);
	}
	// fix round 1: a game DLL reload (exit to the main menu, then a load): the new proxy publishes counts of 0 again. That
	// N -> 0 is no close (nothing released early, a close kept from before dropped), and the next close counts
	{
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, map, true, 3, &why, 200, true) == UISA_WRITE);   // game 1: closes 1, changes 1
		CHECK(LoadTick(&s, &p, ours, true, 3, &why) == UISA_NONE);              // closes 2
		// exit to the main menu: the grid goes, then the game DLL is unloaded and the new proxy starts at 0
		CHECK(Step(&s, gone, &why, 200, 3840, 2160, p, 3) == UISA_FULL_BACK);
		const uint32_t restarts = s.restarts;
		p.closes = 0; p.changes = 0;
		CHECK(Step(&s, { true, true, false, 1, ui, 3840, 2160 }, &why, 200, 3840, 2160, p, 4) == UISA_NONE);
		CHECK(s.restarts == restarts + 1 && !s.pending && !s.loadClosed);
		CHECK(Step(&s, { true, true, false, 1, ui, 3840, 2160 }, &why, 200, 3840, 2160, p, 4) == UISA_NONE);   // the main menu
		// the next load: held (not released by the reset), until its close (0 -> 1)
		CHECK(Step(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 200, 3840, 2160, p, 5) == UISA_HELD);
		for (int i = 0; i < 50; ++i) CHECK(Step(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 200, 3840, 2160, p, 5) == UISA_NONE);
		p.closes = 1;
		CHECK(Step(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 200, 3840, 2160, p, 5) == UISA_WRITE && s.active);
	}
	// the reset read with the grid still valid (the protection no longer rests on the grid being gone at the proxy's boot)
	{
		UiScaleState s = {};
		Blk p = { true, 3, 2 };
		CHECK(Step(&s, map, &why, 200, 3840, 2160, p, 3) == UISA_WRITE);   // the composite started late in a game: 0 -> 3 counts
		CHECK(Step(&s, gone, &why, 200, 3840, 2160, p, 3) == UISA_FULL_BACK);
		CHECK(Step(&s, map, &why, 200, 3840, 2160, p, 4) == UISA_HELD);
		p.closes = 0; p.changes = 0;   // the reset seen only now, on the valid grid
		for (int i = 0; i < 20; ++i) CHECK(Step(&s, map, &why, 200, 3840, 2160, p, 4) == UISA_NONE && !s.active);
		p.closes = 1;
		CHECK(Step(&s, map, &why, 200, 3840, 2160, p, 4) == UISA_WRITE);
		// a close kept with no grid, then the proxy restarts: dropped (it belonged to the old game DLL)
		UiScaleState t = {};
		Blk q = { true, 1, 0 };
		CHECK(Step(&t, menu, &why, 200, 3840, 2160, q, 1) == UISA_NONE && t.pending);
		q.closes = 0;
		CHECK(Step(&t, menu, &why, 200, 3840, 2160, q, 1) == UISA_NONE && !t.pending);
		CHECK(Step(&t, map, &why, 200, 3840, 2160, q, 2) == UISA_HELD);
	}
	// no block yet (the proxy not booted) or a version 1 block: never held, and nothing kept for later: once the version 2
	// block is there, the next load is held as usual
	{
		UiScaleState s = {};
		CHECK(Step(&s, menu, &why, 200, 3840, 2160, kNoCount, 1) == UISA_NONE && !s.pending);
		CHECK(Step(&s, map, &why, 200, 3840, 2160, kNoCount, 2) == UISA_WRITE);   // an older proxy: as before Task 31
		CHECK(Step(&s, gone, &why, 200, 3840, 2160, kNoCount, 2) == UISA_FULL_BACK);
		const Blk p = { true, 0, 0 };
		CHECK(Step(&s, menu, &why, 200, 3840, 2160, p, 2) == UISA_NONE);
		CHECK(Step(&s, map, &why, 200, 3840, 2160, p, 3) == UISA_HELD);
	}
	// the hold and a game DLL unload: the unload's wait comes first (nothing held until the new grid's camera)
	{
		UiScaleState s = {};
		Blk p = {};
		CHECK(LoadTick(&s, &p, map, true, 3, &why) == UISA_WRITE);
		CHECK(LoadTick(&s, &p, { true, true, true, 1, ui, 1920, 1080 }, false, 3, &why) == UISA_FULL_BACK);
		CHECK(LoadTick(&s, &p, { true, true, false, 1, ui, 3840, 2160 }, false, 4, &why) == UISA_NONE);
		CHECK(LoadTick(&s, &p, { true, true, true, 1, ui, 3840, 2160 }, false, 5, &why) == UISA_HELD);
		CHECK(LoadTick(&s, &p, { true, true, true, 1, ui, 3840, 2160 }, true, 5, &why) == UISA_WRITE);
	}
	// Task 33 (Task 32 review): the load screen's state follows the grid also while the scale is off. Game 1 at 2x (held,
	// then written at the close), turned off in it; the exit to the main menu (the game DLL unloaded, the grid gone) with
	// the scale off, so only the tracking tick runs; game 2's proxy block arrives above 100 % (its counts from 0 again) with
	// the grid already valid under its load screen: held until its close. Before, loadClosed stayed true from game 1 (the
	// grid's going was never seen) and game 2 was written under its load screen.
	{
		UiScaleState s = {};
		Blk p = { true, 0, 0 };
		const Tick under = { true, true, true, 0, ui, 3840, 2160 };
		CHECK(PresentStep(&s, menu, &why, 200, p, 0) == UISA_NONE);
		CHECK(PresentStep(&s, under, &why, 200, p, 1) == UISA_HELD);
		p.closes = 1;
		CHECK(PresentStep(&s, under, &why, 200, p, 1) == UISA_WRITE);
		CHECK(PresentStep(&s, ours, &why, 0, p, 1) == UISA_FULL_BACK && !s.active);   // off in the game
		CHECK(PresentStep(&s, map, &why, 0, p, 1) == UISA_NONE);
		const Tick unloaded = { true, true, true, 1, ui, 3840, 2160 }, menu2 = { true, true, false, 1, ui, 3840, 2160 };
		CHECK(PresentStep(&s, unloaded, &why, 0, p, 1) == UISA_NONE);   // the game DLL unloaded, the grid still there
		CHECK(PresentStep(&s, menu2, &why, 0, p, 1) == UISA_NONE);      // the main menu: the grid gone
		CHECK(!s.loadClosed && !s.held && !s.waitNewGame);
		Blk q = { true, 0, 0 };                                          // game 2's proxy: its counts from 0
		const Tick under2 = { true, true, true, 1, ui, 3840, 2160 };
		CHECK(PresentStep(&s, under2, &why, 0, q, 2) == UISA_NONE);      // its grid, before its block
		CHECK(PresentStep(&s, under2, &why, 200, q, 2) == UISA_HELD);    // the block above 100 %: held under the load screen
		CHECK(PresentStep(&s, under2, &why, 200, q, 2) == UISA_NONE && !s.active);
		q.closes = 1;
		CHECK(PresentStep(&s, under2, &why, 200, q, 2) == UISA_WRITE && s.ww == 1920);   // its close
		// the gate on its own: no grid resets the load screen's state, a valid grid keeps it
		UiScaleState g = {};
		g.loadClosed = true; g.held = true; g.pending = 1;
		bool view = true;
		UiScaleGate(&g, false, true, true, 0, &view);
		CHECK(g.loadClosed && g.held);
		UiScaleGate(&g, false, true, false, 0, &view);
		CHECK(!g.loadClosed && !g.held && g.pending == 1);   // a close kept for later stays (Task 31)
	}
	// UiScaleLoadClosed on its own
	{
		UiScaleState s = {};
		CHECK(!UiScaleLoadClosed(&s, true, 1, true, 0, 0) && UiScaleLoadClosed(&s, true, 1, true, 1, 0) && UiScaleLoadClosed(&s, true, 1, true, 1, 0));
		CHECK(UiScaleLoadClosed(&s, true, 2, true, 1, 0));                   // a seq bump keeps it
		CHECK(!UiScaleLoadClosed(&s, false, 2, true, 1, 0) && !UiScaleLoadClosed(&s, true, 3, true, 1, 0));   // the grid went
		CHECK(UiScaleLoadClosed(&s, true, 3, true, 1, 1) && s.released == 2);   // a change in the game
		CHECK(UiScaleLoadClosed(&s, true, 3, false, 0, 0));                  // no count: shown on a valid grid
		CHECK(!UiScaleLoadClosed(&s, false, 3, false, 0, 0));
	}
	printf("ui_scale_test: load screen: done\n");
}

static void TestState()
{
	int a = 0, b = 0;
	void* ui = &a;
	void* ui2 = &b;
	const char* why = nullptr;
	// the front end: the camera reads OK but no map grid (the main menu after a game) -> never scaled
	{
		UiScaleState s = {};
		for (int i = 0; i < 5; ++i) CHECK(Step(&s, { true, true, false, 0, ui, 3840, 2160 }, &why) == UISA_NONE);
		CHECK(!s.active);
	}
	// a game: loading (grid, the camera not OK yet) -> the map camera -> scaled; the layout ours -> nothing more
	{
		UiScaleState s = {};
		CHECK(Step(&s, { false, false, true, 0, ui, 3840, 2160 }, &why) == UISA_NONE);
		CHECK(Step(&s, { true, false, true, 0, ui, 3840, 2160 }, &why) == UISA_NONE);   // NOT_MAP first: waits for OK
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE && s.active && s.ui == ui);
		CHECK(Step(&s, { true, true, true, 0, ui, 1920, 1080 }, &why) == UISA_NONE);
		CHECK(Step(&s, { true, false, true, 0, ui, 1920, 1080 }, &why) == UISA_NONE);   // the Strategic View: kept
		CHECK(Step(&s, { true, false, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE_AGAIN);   // the EXE wrote the client size there
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE_AGAIN);    // a resize or mode change
		CHECK(Step(&s, { true, true, true, 0, ui2, 3840, 2160 }, &why) == UISA_WRITE_AGAIN && s.ui == ui2);   // a new UIManager
		CHECK(Step(&s, { true, true, true, 0, ui2, 1920, 1080 }, &why) == UISA_NONE);
		CHECK(Step(&s, { true, true, true, 0, ui2, 2000, 1000 }, &why) == UISA_NONE);   // a size of its own while on: left alone
		// the end of the game: the grid goes while frames are still presented -> the full size back, once
		CHECK(Step(&s, { true, true, false, 0, ui2, 1920, 1080 }, &why) == UISA_FULL_BACK && !s.active && !s.ui);
		CHECK(why && strstr(why, "map grid is gone"));
		CHECK(Step(&s, { true, true, false, 0, ui2, 3840, 2160 }, &why) == UISA_NONE);   // the front end: nothing
		// a second game without an unload: the grid comes back -> scaled again
		CHECK(Step(&s, { true, true, true, 0, ui2, 3840, 2160 }, &why) == UISA_WRITE && s.active);
	}
	// the end with the EXE's own size there, or another UIManager: our size is not there, nothing written back
	{
		UiScaleState s = {};
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE);
		CHECK(Step(&s, { true, true, false, 0, ui, 2000, 1000 }, &why) == UISA_LEFT && !s.active);
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE);
		CHECK(Step(&s, { true, true, false, 0, ui2, 1920, 1080 }, &why) == UISA_LEFT);
	}
	// no game view (a camera status that is not one) with the grid still valid
	{
		UiScaleState s = {};
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE);
		CHECK(Step(&s, { false, false, true, 0, ui, 1920, 1080 }, &why) == UISA_FULL_BACK && why && strstr(why, "no game view"));
		CHECK(Step(&s, { false, false, true, 0, ui, 3840, 2160 }, &why) == UISA_NONE);
	}
	// a game DLL unload while scaled: the full size back; the stale grid and an OK camera do not scale again until the grid
	// has gone and come back (a new load)
	{
		UiScaleState s = {};
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why) == UISA_WRITE);
		CHECK(Step(&s, { true, true, true, 1, ui, 1920, 1080 }, &why) == UISA_FULL_BACK && why && strstr(why, "game DLL was unloaded"));
		CHECK(s.waitNewGame && s.seenUnloads == 1);
		for (int i = 0; i < 3; ++i) CHECK(Step(&s, { true, true, true, 1, ui, 3840, 2160 }, &why) == UISA_NONE);
		CHECK(Step(&s, { true, true, false, 1, ui, 3840, 2160 }, &why) == UISA_NONE && !s.waitNewGame);
		CHECK(Step(&s, { true, true, true, 1, ui, 3840, 2160 }, &why) == UISA_WRITE);
		// a second unload while not scaled only arms the wait
		UiScaleState t = {};
		CHECK(Step(&t, { true, true, true, 2, ui, 3840, 2160 }, &why) == UISA_NONE && t.waitNewGame);
	}
	// the scale changed during a game (plan-ui-scale-option.md 4.1): our layout there -> written again at the new size; off
	// -> the full size back at once; on again -> written on the next tick with the map camera; the applied percent follows
	{
		UiScale_ResetApplied();
		UiScaleState s = {};
		CHECK(UiScale_AppliedPct() == 0);
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 200) == UISA_WRITE && s.ww == 1920 && s.wh == 1080);
		CHECK(UiScale_AppliedPct() == 200);
		CHECK(Step(&s, { true, true, true, 0, ui, 1920, 1080 }, &why, 200) == UISA_NONE && UiScale_AppliedPct() == 200);
		CHECK(Step(&s, { true, true, true, 0, ui, 1920, 1080 }, &why, 150) == UISA_RESCALE && s.ww == 2560 && s.wh == 1440 && s.active);
		CHECK(UiScale_AppliedPct() == 150);
		CHECK(Step(&s, { true, true, true, 0, ui, 2560, 1440 }, &why, 150) == UISA_NONE);
		CHECK(Step(&s, { true, false, true, 0, ui, 2560, 1440 }, &why, 250) == UISA_RESCALE && s.ww == 1536 && s.wh == 864);   // in the Strategic View too
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 250) == UISA_WRITE_AGAIN && s.ww == 1536);   // the EXE's own write after it
		CHECK(Step(&s, { true, true, true, 0, ui, 1536, 864 }, &why, 0) == UISA_FULL_BACK && !s.active && !s.ui && s.ww == 0);
		CHECK(why && strstr(why, "turned off") && UiScale_AppliedPct() == 0);
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 0) == UISA_NONE && !s.active);
		CHECK(Step(&s, { true, false, true, 0, ui, 3840, 2160 }, &why, 150) == UISA_NONE);   // on again in the Strategic View: waits for the map
		CHECK(Step(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 150) == UISA_WRITE && s.ww == 2560 && UiScale_AppliedPct() == 150);
		CHECK(Step(&s, { true, true, true, 0, ui, 2000, 1000 }, &why, 200) == UISA_NONE && s.ww == 2560);   // a size of its own: not ours, left
		CHECK(Step(&s, { true, true, true, 0, ui, 2000, 1000 }, &why, 0) == UISA_LEFT && !s.active && UiScale_AppliedPct() == 0);
		// off before any game: nothing; off at the game's end: the end's own reason
		UiScaleState t = {};
		CHECK(Step(&t, { true, true, true, 0, ui, 3840, 2160 }, &why, 0) == UISA_NONE && !t.active);
		CHECK(Step(&t, { true, true, true, 0, ui, 3840, 2160 }, &why, 200) == UISA_WRITE);
		CHECK(Step(&t, { true, true, false, 0, ui, 1920, 1080 }, &why, 0) == UISA_FULL_BACK && why && strstr(why, "turned off"));
		// capped: a 1080-high client at 200 % -> 768 high, applied 140 (1080 / 768 = 1.406, rounded down); a change of the
		// client while ours (the window resized before the EXE wrote) -> rescaled to it
		UiScaleState c = {};
		CHECK(Step(&c, { true, true, true, 0, ui, 1920, 1080 }, &why, 200, 1920, 1080) == UISA_WRITE && c.wh == 768 && UiScale_AppliedPct() == 140);
		CHECK(Step(&c, { true, true, true, 0, ui, 1365, 768 }, &why, 200, 3840, 2160) == UISA_RESCALE && c.ww == 1920 && c.wh == 1080 && UiScale_AppliedPct() == 200);
		UiScale_ResetApplied();
	}
	// Task 33: the applied percent is the size chosen whenever the layout came from it (not capped), whatever the rounding
	// of the layout height (1600 / 1.5 = 1066.67 -> 1067 rows read back as 149.95 %, which once published 149 and so
	// never picked the 150 store); capped, the true smaller scale rounded down (the store at or below it)
	{
		struct { int pct; int32_t cw, ch; LONG want; } k[] = {
			{ 150, 2560, 1600, 150 }, { 150, 2561, 1601, 150 }, { 150, 3767, 2119, 150 }, { 150, 3771, 2121, 150 },
			{ 150, 3840, 2160, 150 }, { 150, 1366, 1152, 150 },   // 1152 / 1.5 = 768 exactly: not capped
			{ 200, 2846, 1601, 200 }, { 200, 3767, 2119, 200 }, { 200, 3771, 2121, 200 }, { 200, 3841, 2161, 200 },
			{ 200, 3840, 2160, 200 }, { 200, 2560, 1600, 200 },
			{ 150, 2044, 1150, 149 },   // capped: 1150 / 768 = 1.4974, not 150
			{ 200, 2044, 1150, 149 },   // capped the same
			{ 200, 1920, 1080, 140 },   // capped: 1.40625
			{ 200, 1600, 1100, 143 },   // capped: 1.4323
		};
		for (const auto& c : k)
		{
			UiScale_ResetApplied();
			UiScaleState s = {};
			const UiScaleAct a = Step(&s, { true, true, true, 0, ui, c.cw, c.ch }, &why, c.pct, c.cw, c.ch);
			CHECK(a == UISA_WRITE && UiScale_AppliedPct() == c.want);
			if (UiScale_AppliedPct() != c.want) printf("  %d %% at %dx%d: applied %ld, want %ld\n", c.pct, c.cw, c.ch, UiScale_AppliedPct(), c.want);
			// a rescale to it publishes the same
			UiScaleState r = {};
			CHECK(Step(&r, { true, true, true, 0, ui, c.cw, c.ch }, &why, 125, c.cw, c.ch) == UISA_WRITE);
			int32_t nw = 0, nh = 0;
			UiScaleLayout(c.cw, c.ch, 125, &nw, &nh);
			CHECK(Step(&r, { true, true, true, 0, ui, nw, nh }, &why, c.pct, c.cw, c.ch) == UISA_RESCALE && UiScale_AppliedPct() == c.want);
		}
		UiScale_ResetApplied();
	}
	// Task 32 (review): the composite's gate. Game 1 at 2x, turned off in it; the exit to the main menu (the game DLL
	// unloaded, the grid gone) while the gate is shut; game 2 at 1x, then 2x picked in it: written. Before, the view was
	// evaluated only behind the gate, so game 2 first saw the unload and waited all game for the grid to go.
	{
		UiScaleState s = {};
		CHECK(GatedStep(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 200) == UISA_WRITE);
		CHECK(GatedStep(&s, { true, true, true, 0, ui, 1920, 1080 }, &why, 0) == UISA_FULL_BACK && !s.active);
		CHECK(GatedStep(&s, { true, true, true, 0, ui, 3840, 2160 }, &why, 0) == UISA_NONE);
		CHECK(GatedStep(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);    // the unload, grid still there
		CHECK(GatedStep(&s, { true, true, false, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);   // the main menu
		CHECK(!s.waitNewGame && s.seenUnloads == 1);
		CHECK(GatedStep(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);    // game 2 at 1x
		CHECK(GatedStep(&s, { true, true, true, 1, ui, 3840, 2160 }, &why, 200) == UISA_WRITE && s.ww == 1920);
		// the same with the unload seen only after the grid went
		UiScaleState t = {};
		CHECK(GatedStep(&t, { true, true, true, 0, ui, 3840, 2160 }, &why, 200) == UISA_WRITE);
		CHECK(GatedStep(&t, { true, true, true, 0, ui, 1920, 1080 }, &why, 0) == UISA_FULL_BACK);
		CHECK(GatedStep(&t, { true, true, false, 0, ui, 3840, 2160 }, &why, 0) == UISA_NONE);
		CHECK(GatedStep(&t, { true, true, false, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);
		CHECK(GatedStep(&t, { true, true, false, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);
		CHECK(GatedStep(&t, { true, true, true, 1, ui, 3840, 2160 }, &why, 0) == UISA_NONE);
		CHECK(GatedStep(&t, { true, true, true, 1, ui, 3840, 2160 }, &why, 150) == UISA_WRITE && t.ww == 2560);
		// unchanged while the scale is on: an unload seen at 2x still waits for the grid to go and come back
		UiScaleState u = {};
		CHECK(GatedStep(&u, { true, true, true, 0, ui, 3840, 2160 }, &why, 200) == UISA_WRITE);
		CHECK(GatedStep(&u, { true, true, true, 1, ui, 1920, 1080 }, &why, 200) == UISA_FULL_BACK && why && strstr(why, "game DLL was unloaded"));
		CHECK(GatedStep(&u, { true, true, true, 1, ui, 3840, 2160 }, &why, 200) == UISA_NONE && u.waitNewGame);
		CHECK(GatedStep(&u, { true, true, false, 1, ui, 3840, 2160 }, &why, 200) == UISA_NONE && !u.waitNewGame);
		CHECK(GatedStep(&u, { true, true, true, 1, ui, 3840, 2160 }, &why, 200) == UISA_WRITE);
		// the gate shut: no write, *view false
		UiScaleState g = {};
		bool view = true;
		CHECK(!UiScaleGate(&g, false, true, true, 0, &view) && !view);
		CHECK(UiScaleGate(&g, true, true, true, 0, &view) && view);
	}
	// UiScaleView on its own: the grid and the camera both needed
	{
		UiScaleState s = {};
		CHECK(UiScaleView(&s, true, true, 0) && !UiScaleView(&s, false, true, 0) && !UiScaleView(&s, true, false, 0));
	}
	printf("ui_scale_test: state: done\n");
}

// =========================================================================================================================
static void TestClipMath()
{
	float sx, sy;
	CHECK(UiClipFactor(3840, 2160, 1920, 1080, &sx, &sy) && sx == 2.0f && sy == 2.0f);
	CHECK(UiClipFactor(3840, 2160, 3840, 1080, &sx, &sy) && sx == 1.0f && sy == 2.0f);   // one axis smaller
	CHECK(!UiClipFactor(3840, 2160, 3840, 2160, &sx, &sy) && sx == 1.0f && sy == 1.0f);  // equal
	CHECK(!UiClipFactor(1920, 1080, 3840, 2160, &sx, &sy) && sx == 1.0f);                // larger
	CHECK(!UiClipFactor(3840, 2160, 1920, 2400, &sx, &sy));                              // one smaller, one larger
	CHECK(!UiClipFactor(3840, 2160, 0, 1080, &sx, &sy) && !UiClipFactor(3840, 2160, 1920, -1, &sx, &sy));
	CHECK(!UiClipFactor(0, 2160, 1920, 1080, &sx, &sy) && !UiClipFactor(3840, 0, 1920, 1080, &sx, &sy));

	float xf[4];
	D3D11_VIEWPORT vp = { 0, 0, 3840, 2160, 0, 1 };
	CHECK(UiClipViewXf(1, vp, 3840, 2160, 1920, 1080, xf) && xf[0] == 0 && xf[1] == 2.0f && xf[2] == 0 && xf[3] == 2.0f);
	vp = { 100, 50, 1920, 1080, 0, 1 };   // an offset viewport (not the back buffer)
	CHECK(UiClipViewXf(1, vp, 3840, 2160, 960, 540, xf) && xf[0] == 100 && xf[1] == 2.0f && xf[2] == 50 && xf[3] == 2.0f);
	CHECK(UiClipViewXf(1, vp, 3840, 2160, 1920, 1080, xf) && xf[1] == 1.0f);   // factor 1 but an origin: still mapped
	vp = { 0, 0, 1920, 1080, 0, 1 };
	CHECK(!UiClipViewXf(1, vp, 3840, 2160, 1920, 1080, xf));                   // the identity: nothing to do
	CHECK(UiClipViewXf(0, vp, 3840, 2160, 1920, 1080, xf) && xf[1] == 2.0f && xf[3] == 2.0f);   // no viewport: the back buffer
	vp = { 5, 5, 0, 1080, 0, 1 };
	CHECK(UiClipViewXf(1, vp, 3840, 2160, 1920, 1080, xf) && xf[0] == 0 && xf[1] == 2.0f);   // a zero width: the back buffer
	vp = { 0, 0, 3840, 2160, 0, 1 };
	CHECK(!UiClipViewXf(1, vp, 3840, 2160, 0, 1080, xf) && !UiClipViewXf(1, vp, 3840, 2160, 1920, 0, xf));
	vp = { 0, 0, 2560, 1440, 0, 1 };   // a second resolution: 1.5 x 1.5 (the 1920x1080 run of 2026-12-05 was 1.40625)
	CHECK(UiClipViewXf(1, vp, 2560, 1440, 1707, 960, xf) && Near(xf[1], 2560.0f / 1707.0f) && xf[3] == 1.5f);

	float r[4] = { 10, 300, 20, 400 };
	const float t[4] = { 100, 2, 50, 3 };
	UiClipScaleRect(r, t);
	CHECK(r[0] == 120 && r[1] == 700 && r[2] == 110 && r[3] == 1250);
	printf("ui_scale_test: clip-math: done\n");
}

// =========================================================================================================================
// A synthetic PE32 image at a fixed address (its addresses then hold no E8 or 66 A3 bytes by chance)
struct FakeImage
{
	uint8_t* base = nullptr;
	uint32_t size = 0x10000;
	IMAGE_NT_HEADERS32* nt = nullptr;
	IMAGE_SECTION_HEADER* sec = nullptr;
	bool Make()
	{
		for (uintptr_t at = 0x10000000; at < 0x70000000 && !base; at += 0x10000000)
			base = (uint8_t*)VirtualAlloc((void*)at, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
		if (!base) return false;
		IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
		dos->e_magic = IMAGE_DOS_SIGNATURE; dos->e_lfanew = 0x80;
		nt = (IMAGE_NT_HEADERS32*)(base + 0x80);
		nt->Signature = IMAGE_NT_SIGNATURE;
		nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
		nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
		nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
		nt->OptionalHeader.SizeOfImage = size;
		nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
		sec = IMAGE_FIRST_SECTION(nt);
		return true;
	}
	void Section(const char* name, uint32_t rva, uint32_t n, DWORD ch)
	{
		IMAGE_SECTION_HEADER& s = sec[nt->FileHeader.NumberOfSections++];
		memcpy(s.Name, name, strlen(name)); s.VirtualAddress = rva; s.Misc.VirtualSize = n; s.Characteristics = ch;
	}
	uint32_t Va(uint32_t rva) const { return (uint32_t)(uintptr_t)base + rva; }
	~FakeImage() { if (base) VirtualFree(base, 0, MEM_RELEASE); }
};
static const DWORD kText = IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
static const DWORD kRdata = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ;
static const DWORD kData = IMAGE_SCN_CNT_INITIALIZED_DATA | IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;

static void Blob(uint8_t* p, uint32_t size, uint32_t seed)   // a DXBC container header of `size` bytes, test bytes after it
{
	for (uint32_t i = 0; i < size; ++i) { seed = seed * 1103515245u + 12345u; p[i] = (uint8_t)(seed >> 16); }
	memcpy(p, "DXBC", 4);
	*(uint32_t*)(p + 20) = 1;
	*(uint32_t*)(p + 24) = size;
}
static uint8_t* Put(uint8_t* p, std::initializer_list<int> bytes) { for (int b : bytes) *p++ = (uint8_t)b; return p; }
static uint8_t* Put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); return p + 4; }
static bool NoE8(uint32_t v) { for (int i = 0; i < 4; ++i) if (((v >> (8 * i)) & 0xFF) == 0xE8) return false; return true; }

static void TestScan()
{
	FakeImage im;
	CHECK(im.Make());
	if (!im.base) return;
	im.Section(".text", 0x1000, 0x3000, kText);
	im.Section(".rdata", 0x4000, 0x3000, kRdata);
	im.Section(".noread", 0x7000, 0x1000, IMAGE_SCN_CNT_INITIALIZED_DATA);   // committed, but not marked readable
	im.Section(".data", 0x8000, 0x1000, kData);
	// the blobs: A, B, C, F, H in .rdata; D in .text; I in .noread; E nowhere; K = A's size with another FNV
	enum { A, B, C, D, E, F, H, I, K, N };
	const uint32_t sizes[N] = { 300, 320, 340, 360, 380, 400, 420, 440, 300 };
	const uint32_t rva[N] = { 0x4000, 0x4200, 0x4400, 0x3800, 0, 0x4600, 0x4800, 0x7000, 0 };
	UiClipShader table[N];
	for (int k = 0; k < N; ++k)
	{
		table[k].size = sizes[k]; table[k].reg = 6;
		if (rva[k]) { Blob(im.base + rva[k], sizes[k], 77u + k); table[k].fnv = UiClipFnv(im.base + rva[k], sizes[k]); }
		else table[k].fnv = 0x12345678u + k;
	}
	CHECK(table[K].fnv != table[A].fnv);
	// a size field past the end of .rdata (skipped, no read past the section)
	{
		uint8_t* p = im.base + 0x4000 + 0x3000 - 40;
		memcpy(p, "DXBC", 4); *(uint32_t*)(p + 24) = 0x10000;
	}
	const uint32_t hA = im.Va(0x8010), hB = im.Va(0x8020), hPrev = im.Va(0x8030), hF2 = im.Va(0x8040), hE = im.Va(0x8050), hG = im.Va(0x8060), hH = im.Va(0x8070), hD = im.Va(0x8080);
	CHECK(NoE8(hA) && NoE8(hB) && NoE8(hPrev) && NoE8(hF2) && NoE8(hE) && NoE8(hG) && NoE8(hH) && NoE8(hD));
	uint8_t* c = im.base + 0x1000;
	memset(c, 0x90, 0x2800);
	// A: push blob; call; mov [hA], ax
	uint8_t* p = c + 0x10;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[A])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hA);
	// B: push blob; mov [hPrev], ax (the previous program's store); call; mov [hB], ax
	p = c + 0x100;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[B])); p = Put(p, { 0x66, 0xA3 }); p = Put32(p, hPrev);
	p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hB);
	// C: push blob, no call within 16 bytes, then a store
	p = c + 0x200;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[C])); p += 16; p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hA);
	// D: a blob in an executable section is not a program's; its site is not taken
	p = c + 0x300;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[D])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hD);
	// E (no blob anywhere): a `push 0` site must not hand its store to a program that was not found
	p = c + 0x400;
	p = Put(p, { 0x68, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hE);
	// F: first site stores outside the image (refused), a second site stores inside (taken)
	p = c + 0x500;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[F])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, 0x7FFF0000u);
	p = c + 0x600;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[F])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hF2);
	// A again, later, with another store: the first site's handle is kept
	p = c + 0x700;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[A])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hG);
	// H: the store is 0x30 bytes after the push: too far
	p = c + 0x800;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[H])); p = Put(p, { 0xE8, 0, 0, 0, 0 });
	p = c + 0x800 + 0x30; p = Put(p, { 0x66, 0xA3 }); p = Put32(p, hH);
	// I: the unreadable section's blob
	p = c + 0x900;
	p = Put(p, { 0x68 }); p = Put32(p, im.Va(rva[I])); p = Put(p, { 0xE8, 0, 0, 0, 0, 0x66, 0xA3 }); p = Put32(p, hA);

	uintptr_t handles[N] = {};
	int blobs = -1;
	const int found = UiClipScan((uintptr_t)im.base, table, N, handles, &blobs);
	CHECK(blobs == 5);    // A, B, C, F, H
	CHECK(found == 3);    // A, B, F
	CHECK(handles[A] == hA);
	CHECK(handles[B] == hB);         // not hPrev: a store before the call is the previous program's
	CHECK(handles[C] == 0 && handles[D] == 0 && handles[H] == 0 && handles[I] == 0 && handles[K] == 0);
	CHECK(handles[E] == 0);          // the push 0 site (E's blob address 0 never matches)
	CHECK(handles[F] == hF2);
	// handles already known are kept (a second scan finds nothing new)
	int blobs2 = -1;
	CHECK(UiClipScan((uintptr_t)im.base, table, N, handles, &blobs2) == 0 && blobs2 == 5 && handles[A] == hA);
	// the product's table on this image: nothing (no EXE blob is here)
	uintptr_t real[kUiClipN] = {};
	int rb = -1;
	CHECK(UiClipScan((uintptr_t)im.base, kUiClip, kUiClipN, real, &rb) == 0 && rb == 0);
	// the table itself: 33 programs, 3 compiles each, the clip registers seen in the captures
	int regs[32] = {};
	for (int k = 0; k < kUiClipN; ++k) { CHECK(kUiClip[k].reg < 32 && kUiClip[k].size >= 32); regs[kUiClip[k].reg]++; }
	CHECK(regs[6] == 12 && regs[21] == 3 && regs[3] == 9 && regs[2] == 9);
	for (int k = 0; k < kUiClipN; ++k) for (int j = k + 1; j < kUiClipN; ++j) CHECK(kUiClip[k].fnv != kUiClip[j].fnv);
	CHECK(UiClipFnv((const uint8_t*)"", 0) == 2166136261u && UiClipFnv((const uint8_t*)"a", 1) == 0xE40C292Cu);
	// Task 23: the unclipped twins, index for index with the clip programs: each the same program without the four-discard rectangle
	// test and its SV_POSITION input (252-276 bytes smaller), none a clip program, none twice; the real table finds nothing here
	for (int k = 0; k < kUiClipN; ++k)
	{
		CHECK(kUiTwin[k].size >= 32 && kUiTwin[k].size + 252 <= kUiClip[k].size && kUiTwin[k].size + 276 >= kUiClip[k].size);
		CHECK(kUiTwin[k].reg == kUiClip[k].reg);
		for (int j = 0; j < kUiClipN; ++j) CHECK(kUiTwin[k].fnv != kUiClip[j].fnv && (j == k || kUiTwin[k].fnv != kUiTwin[j].fnv));
	}
	uintptr_t twin[kUiClipN] = {};
	rb = -1;
	CHECK(UiClipScan((uintptr_t)im.base, kUiTwin, kUiClipN, twin, &rb) == 0 && rb == 0);
	printf("ui_scale_test: scan: done\n");
}

// =========================================================================================================================
static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;

static void TestObjects()
{
	ID3D11PixelShader* ps = nullptr;
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &ps)) && ps);
	D3D11_BUFFER_DESC bd = { 64, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
	ID3D11Buffer* buf = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateBuffer(&bd, nullptr, &buf)) && buf);
	static void* table[1024];
	table[3] = ps; table[5] = buf; table[7] = nullptr;
	static uint16_t hv[5] = { 3, 5, 7, 2000, 3 };
	const uintptr_t handles[5] = { (uintptr_t)&hv[0], (uintptr_t)&hv[1], (uintptr_t)&hv[2], (uintptr_t)&hv[3], 0 };
	void* objs[5] = { (void*)1, (void*)1, (void*)1, (void*)1, (void*)1 };
	CHECK(UiClipObjects((uintptr_t)table, handles, 5, objs) == 1);
	CHECK(objs[0] == ps && objs[1] == nullptr && objs[2] == nullptr && objs[3] == nullptr && objs[4] == nullptr);
	// no reference is kept: the shader's count is what it was
	ps->AddRef(); CHECK(ps->Release() == 1);
	buf->Release(); ps->Release();
	printf("ui_scale_test: objects: done\n");
}

static ID3D11Buffer* Cb(UINT bytes)
{
	D3D11_BUFFER_DESC bd = { bytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
	ID3D11Buffer* b = nullptr;
	g_dev->CreateBuffer(&bd, nullptr, &b);
	return b;
}
// The EXE's write: Map (the composite's hook calls UiClip_Map after it), the bytes, UiClip_Unmap, Unmap.
static void ExeWrite(ID3D11Buffer* cb, const float* f, UINT n)
{
	const D3D11_MAP type = D3D11_MAP_WRITE_DISCARD;
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(g_ctx->Map(cb, 0, type, 0, &m))) { CHECK(!"Map"); return; }
	UiClip_Map(g_ctx, cb, 0, type, &m);
	memcpy(m.pData, f, n);
	UiClip_Unmap(g_ctx, cb, 0);
	g_ctx->Unmap(cb, 0);
}
static void ReadBack(ID3D11Buffer* cb, float* out, UINT n)
{
	D3D11_BUFFER_DESC bd; cb->GetDesc(&bd);
	bd.Usage = D3D11_USAGE_STAGING; bd.BindFlags = 0; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ID3D11Buffer* st = nullptr;
	if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &st))) { CHECK(!"staging"); return; }
	g_ctx->CopyResource(st, cb);
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) { memcpy(out, m.pData, n); g_ctx->Unmap(st, 0); }
	st->Release();
}
static void Viewport(float x, float y, float w, float h) { D3D11_VIEWPORT v = { x, y, w, h, 0, 1 }; g_ctx->RSSetViewports(1, &v); }

// Task 33: a resource that is not a buffer at an address the clip cache knows (a texture made where a released constant buffer
// was): it reports its type, and records a GetDesc call (through an ID3D11Buffer* it would get a D3D11_BUFFER_DESC-sized
// destination for its larger D3D11_TEXTURE2D_DESC)
struct FakeTexture : ID3D11Texture2D
{
	int getDesc = 0, getType = 0;
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** p) override { *p = nullptr; return E_NOINTERFACE; }
	ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
	ULONG STDMETHODCALLTYPE Release() override { return 1; }
	void STDMETHODCALLTYPE GetDevice(ID3D11Device** d) override { *d = nullptr; }
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_FAIL; }
	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_FAIL; }
	HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_FAIL; }
	void STDMETHODCALLTYPE GetType(D3D11_RESOURCE_DIMENSION* t) override { ++getType; *t = D3D11_RESOURCE_DIMENSION_TEXTURE2D; }
	void STDMETHODCALLTYPE SetEvictionPriority(UINT) override {}
	UINT STDMETHODCALLTYPE GetEvictionPriority() override { return 0; }
	void STDMETHODCALLTYPE GetDesc(D3D11_TEXTURE2D_DESC* d) override { ++getDesc; memset(d, 0, sizeof(D3D11_BUFFER_DESC)); ((D3D11_BUFFER_DESC*)d)->ByteWidth = 512; }
};
static void TestDrawRecycled();

static void TestDraw()
{
	UiClip_ResetForTest();
	ID3D11PixelShader *ps6 = nullptr, *ps21 = nullptr, *ps3 = nullptr, *other = nullptr;
	g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &ps6);
	g_dev->CreatePixelShader(g_PSComposite, sizeof(g_PSComposite), nullptr, &ps21);
	g_dev->CreatePixelShader(g_PSServer, sizeof(g_PSServer), nullptr, &ps3);
	g_dev->CreatePixelShader(g_PSGrid, sizeof(g_PSGrid), nullptr, &other);
	CHECK(ps6 && ps21 && ps3 && other && ps6 != ps21 && ps6 != ps3 && ps6 != other);
	void* objs[kUiClipN] = {};
	objs[0] = ps6;     // 88345e21: register 6
	objs[12] = ps21;   // 01864711: register 21
	objs[15] = ps3;    // d911101e: register 3
	CHECK(kUiClip[0].reg == 6 && kUiClip[12].reg == 21 && kUiClip[15].reg == 3);
	UiClip_SetObjects(objs);
	UiClip_SetLayout(1920, 1080, 3840, 2160);
	ID3D11Buffer* cb = Cb(512);
	float exe[128];
	for (int i = 0; i < 128; ++i) exe[i] = 1000.0f + i;
	exe[24] = 100; exe[25] = 500; exe[26] = 50; exe[27] = 300;   // register 6: left, right, top, bottom (layout pixels)
	exe[12] = 10; exe[13] = 20; exe[14] = 30; exe[15] = 40;      // register 3
	g_ctx->PSSetShader(ps6, nullptr, 0);
	g_ctx->PSSetConstantBuffers(0, 1, &cb);
	Viewport(0, 0, 3840, 2160);
	UiClipSave sv = {};
	float got[128];

	// the first clip draw: the buffer becomes known, its bytes not seen yet -> not scaled
	CHECK(!UiClip_Pre(g_ctx, &sv) && UiClip_CbCount() == 1);
	CHECK(LogHas("ui clip scale: PS 88345e21 draws with constant buffer"));
	ExeWrite(cb, exe, sizeof(exe));
	// the next: scaled for this draw, every other byte the EXE's
	CHECK(UiClip_Pre(g_ctx, &sv) && sv.cb == cb && sv.n == 512);
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 200 && got[25] == 1000 && got[26] == 100 && got[27] == 600);
	bool rest = true;
	for (int i = 0; i < 128; ++i) if ((i < 24 || i > 27) && got[i] != exe[i]) rest = false;
	CHECK(rest);
	CHECK(LogHas("ui clip scale: UI viewport 3840x2160 at (0, 0), back buffer 3840x2160, layout 1920x1080: factor 2.0000 x 2.0000"));
	UiClip_Post(g_ctx, &sv);
	ReadBack(cb, got, sizeof(got));
	CHECK(!memcmp(got, exe, sizeof(exe)));   // the EXE's bytes back for the draws after it
	CHECK(UiClip_TakeScaled() == 1 && UiClip_TakeScaled() == 0);

	// another program on the same buffer: its own register (3) scaled, register 6 left
	g_ctx->PSSetShader(ps3, nullptr, 0);
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[12] == 20 && got[13] == 40 && got[14] == 60 && got[15] == 80 && got[24] == 100 && got[27] == 300);
	UiClip_Post(g_ctx, &sv);
	g_ctx->PSSetShader(ps6, nullptr, 0);

	// an offset viewport of another size (the UI pass's own target): origin + layout x viewport / layout
	Viewport(10, 20, 1920, 1080);
	UiClip_SetLayout(960, 540, 3840, 2160);
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 210 && got[25] == 1010 && got[26] == 120 && got[27] == 620);
	CHECK(LogHas("(viewport is not the back buffer)"));
	UiClip_Post(g_ctx, &sv);
	// no viewport set: the back buffer is the frame
	g_ctx->RSSetViewports(0, nullptr);
	UiClip_SetLayout(1920, 1080, 3840, 2160);
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 200 && got[27] == 600);
	UiClip_Post(g_ctx, &sv);
	// the identity (layout = viewport): nothing uploaded
	Viewport(0, 0, 1920, 1080);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	// no layout
	Viewport(0, 0, 3840, 2160);
	UiClip_SetLayout(0, 1080, 3840, 2160);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	UiClip_SetLayout(1920, 1080, 3840, 2160);
	// another shader on the buffer: not a clip draw, the buffer count unchanged
	g_ctx->PSSetShader(other, nullptr, 0);
	CHECK(!UiClip_Pre(g_ctx, &sv) && UiClip_CbCount() == 1);
	g_ctx->PSSetShader(nullptr, nullptr, 0);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	g_ctx->PSSetShader(ps6, nullptr, 0);
	// no constant buffer bound
	ID3D11Buffer* none = nullptr;
	g_ctx->PSSetConstantBuffers(0, 1, &none);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	g_ctx->PSSetConstantBuffers(0, 1, &cb);

	// our own calls (ownFlag): no draw handled, no bytes taken
	float exe2[128];
	memcpy(exe2, exe, sizeof(exe2)); exe2[24] = 1; exe2[25] = 2; exe2[26] = 3; exe2[27] = 4;
	t_own = 1;
	CHECK(!UiClip_Pre(g_ctx, &sv));
	ExeWrite(cb, exe2, sizeof(exe2));
	t_own = 0;
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 200 && got[27] == 600);   // still the EXE's last bytes as the hooks saw them
	UiClip_Post(g_ctx, &sv);
	// WRITE_NO_OVERWRITE (not a full write) and READ: not taken (the hook calls as the composite's Map hook makes them)
	{
		D3D11_MAPPED_SUBRESOURCE m = {};
		m.pData = exe2;
		UiClip_Map(g_ctx, cb, 0, D3D11_MAP_WRITE_NO_OVERWRITE, &m);
		UiClip_Unmap(g_ctx, cb, 0);
		UiClip_Map(g_ctx, cb, 0, D3D11_MAP_READ, &m);
		UiClip_Unmap(g_ctx, cb, 0);
	}
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 200);
	UiClip_Post(g_ctx, &sv);
	// a sub-resource other than 0, or no data: ignored
	{
		D3D11_MAPPED_SUBRESOURCE m = {};
		m.pData = exe2;
		UiClip_Map(g_ctx, cb, 1, D3D11_MAP_WRITE_DISCARD, &m);
		UiClip_Unmap(g_ctx, cb, 1);
		D3D11_MAPPED_SUBRESOURCE z = {};
		UiClip_Map(g_ctx, cb, 0, D3D11_MAP_WRITE_DISCARD, &z);
		UiClip_Map(g_ctx, cb, 0, D3D11_MAP_WRITE_DISCARD, nullptr);
		UiClip_Unmap(g_ctx, cb, 0);   // no record: nothing copied
		CHECK(UiClip_Pre(g_ctx, &sv));
		ReadBack(cb, got, sizeof(got));
		CHECK(got[24] == 200);
		UiClip_Post(g_ctx, &sv);
	}
	// the new bytes once the EXE writes them through the hooks
	ExeWrite(cb, exe2, sizeof(exe2));
	CHECK(UiClip_Pre(g_ctx, &sv));
	ReadBack(cb, got, sizeof(got));
	CHECK(got[24] == 2 && got[25] == 4 && got[26] == 6 && got[27] == 8);
	UiClip_Post(g_ctx, &sv);

	// register 21 in a 256-byte buffer: past its end -> never scaled
	ID3D11Buffer* cb256 = Cb(256);
	g_ctx->PSSetShader(ps21, nullptr, 0);
	g_ctx->PSSetConstantBuffers(0, 1, &cb256);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	ExeWrite(cb256, exe, 256);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	// a buffer over 1024 bytes: its bytes are not kept -> never scaled
	ID3D11Buffer* cb2048 = Cb(2048);
	g_ctx->PSSetShader(ps6, nullptr, 0);
	g_ctx->PSSetConstantBuffers(0, 1, &cb2048);
	CHECK(!UiClip_Pre(g_ctx, &sv));
	static float data2048[512];
	ExeWrite(cb2048, data2048, sizeof(data2048));
	CHECK(!UiClip_Pre(g_ctx, &sv));
	CHECK(UiClip_CbCount() == 3);
	// at most 8 buffers are known
	ID3D11Buffer* more[8] = {};
	for (int i = 0; i < 8; ++i) { more[i] = Cb(512); g_ctx->PSSetConstantBuffers(0, 1, &more[i]); UiClip_Pre(g_ctx, &sv); }
	CHECK(UiClip_CbCount() == kUiClipCbMax);
	for (int i = 0; i < 8; ++i) more[i]->Release();
	cb2048->Release(); cb256->Release();
	g_ctx->PSSetConstantBuffers(0, 1, &none);
	g_ctx->PSSetShader(nullptr, nullptr, 0);
	cb->Release(); ps6->Release(); ps21->Release(); ps3->Release(); other->Release();
	UiClip_ResetForTest();
	TestDrawRecycled();
	printf("ui_scale_test: draw: done\n");
}

// Task 33: the clip cache keeps addresses with no reference. A non-buffer at a known address is never read as a buffer; a
// smaller buffer at a known address never gets the old, larger shadow copied into it; the device's end forgets them all.
static void TestDrawRecycled()
{
	UiClip_ResetForTest();
	ID3D11PixelShader* ps6 = nullptr;
	g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &ps6);
	void* objs[kUiClipN] = {};
	objs[0] = ps6;   // register 6
	UiClip_SetObjects(objs);
	UiClip_SetLayout(1920, 1080, 3840, 2160);
	Viewport(0, 0, 3840, 2160);
	UiClipSave sv = {};
	float exe[128], got[128];
	for (int i = 0; i < 128; ++i) exe[i] = 1000.0f + i;
	exe[24] = 100; exe[25] = 500; exe[26] = 50; exe[27] = 300;

	// a texture at a cached address: the EXE's Map and Unmap of it are not taken, its GetDesc never called, no shadow made
	FakeTexture tex;
	UiClip_LearnForTest(&tex);
	{
		D3D11_MAPPED_SUBRESOURCE m = {};
		m.pData = exe;
		UiClip_Map(g_ctx, &tex, 0, D3D11_MAP_WRITE_DISCARD, &m);
		UiClip_Unmap(g_ctx, &tex, 0);
	}
	CHECK(tex.getDesc == 0);
	CHECK(tex.getType >= 1);

	// a 256-byte buffer where a 512-byte one was: the old 512-byte shadow is not uploaded into it (Pre: not scaled)
	ID3D11Buffer* cbSmall = Cb(256);
	g_ctx->PSSetShader(ps6, nullptr, 0);
	g_ctx->PSSetConstantBuffers(0, 1, &cbSmall);
	CHECK(!UiClip_Pre(g_ctx, &sv));   // learned, no bytes yet
	UiClip_ShadowForTest(g_ctx, cbSmall, exe, 512);
	const bool scaledSmall = UiClip_Pre(g_ctx, &sv);
	CHECK(!scaledSmall);
	if (scaledSmall) UiClip_Post(g_ctx, &sv);
	// its own 256 bytes once written through the hooks: scaled
	ExeWrite(cbSmall, exe, 256);
	CHECK(UiClip_Pre(g_ctx, &sv) && sv.n == 256);
	ReadBack(cbSmall, got, 256);
	CHECK(got[24] == 200 && got[25] == 1000);
	UiClip_Post(g_ctx, &sv);

	// the device goes: the buffers and this thread's shadows forgotten; the next clip draw is a first frame again
	ID3D11Buffer* cb = Cb(512);
	g_ctx->PSSetConstantBuffers(0, 1, &cb);
	UiClip_Pre(g_ctx, &sv);
	ExeWrite(cb, exe, sizeof(exe));
	CHECK(UiClip_Pre(g_ctx, &sv));
	UiClip_Post(g_ctx, &sv);
	CHECK(UiClip_CbCount() >= 2);
	UiClip_ReleaseDevice();
	CHECK(UiClip_CbCount() == 0);
	{
		// a buffer the cache no longer knows gets no record (its Unmap copies nothing)
		D3D11_MAPPED_SUBRESOURCE m = {};
		m.pData = exe;
		UiClip_Map(g_ctx, cb, 0, D3D11_MAP_WRITE_DISCARD, &m);   // not a known buffer now: no record
	}
	CHECK(!UiClip_Pre(g_ctx, &sv) && UiClip_CbCount() == 1);   // learned again, its old shadow gone
	ExeWrite(cb, exe, sizeof(exe));
	CHECK(UiClip_Pre(g_ctx, &sv));
	UiClip_Post(g_ctx, &sv);

	ID3D11Buffer* none = nullptr;
	g_ctx->PSSetConstantBuffers(0, 1, &none);
	g_ctx->PSSetShader(nullptr, nullptr, 0);
	cb->Release(); cbSmall->Release(); ps6->Release();
	UiClip_ResetForTest();
	printf("ui_scale_test: draw: recycled addresses and the device's end done\n");
}

// =========================================================================================================================
// contexts: one buffer written on two deferred contexts (recorded on this thread, run later in order). Each context's draw
// gets its own write's rectangle scaled and its own bytes back after it; the immediate context, which wrote nothing, is not
// scaled. A shadow kept per buffer only would hand context A the bytes context B wrote last.
static void CtxWrite(ID3D11DeviceContext* c, ID3D11Buffer* cb, const float* f, UINT n)
{
	const D3D11_MAP type = D3D11_MAP_WRITE_DISCARD;
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(c->Map(cb, 0, type, 0, &m))) { CHECK(!"deferred Map"); return; }
	UiClip_Map(c, cb, 0, type, &m);
	memcpy(m.pData, f, n);
	UiClip_Unmap(c, cb, 0);
	c->Unmap(cb, 0);
}
static ID3D11Buffer* Staging(UINT bytes)
{
	D3D11_BUFFER_DESC bd = { bytes, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
	ID3D11Buffer* b = nullptr;
	g_dev->CreateBuffer(&bd, nullptr, &b);
	return b;
}
static void ReadStaging(ID3D11Buffer* st, float* out, UINT n)
{
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) { memcpy(out, m.pData, n); g_ctx->Unmap(st, 0); }
	else CHECK(!"staging Map");
}

// ---- the mip bias -----------------------------------------------------------------------------------------------------
struct MipRig
{
	ID3D11VertexShader *vsUi, *vsMap;
	ID3D11PixelShader *psClip, *psMip;
	ID3D11ShaderResourceView* srv;
	ID3D11SamplerState* smp;
	ID3D11Buffer* cb;
	ID3D11Texture2D *rt, *st;
	ID3D11RenderTargetView* rtv;
};
static MipRig g_mip;

static bool MipRigMake()
{
	MipRig& r = g_mip;
	bool ok = SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &r.vsUi));
	ok = ok && SUCCEEDED(g_dev->CreateVertexShader(g_VSGrid, sizeof(g_VSGrid), nullptr, &r.vsMap));
	ok = ok && SUCCEEDED(g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &r.psClip));
	ok = ok && SUCCEEDED(g_dev->CreatePixelShader(g_PSMipProbe, sizeof(g_PSMipProbe), nullptr, &r.psMip));
	static float lv[3][16];
	D3D11_SUBRESOURCE_DATA init[3];
	for (int n = 0; n < 3; ++n)
	{
		for (int i = 0; i < 16; ++i) lv[n][i] = (float)n;
		init[n].pSysMem = lv[n]; init[n].SysMemPitch = (4u >> n) * 4u; init[n].SysMemSlicePitch = 0;
	}
	D3D11_TEXTURE2D_DESC md = { 4, 4, 3, 1, DXGI_FORMAT_R32_FLOAT, { 1, 0 }, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0 };
	ID3D11Texture2D* mt = nullptr;
	ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&md, init, &mt)) && SUCCEEDED(g_dev->CreateShaderResourceView(mt, nullptr, &r.srv));
	if (mt) mt->Release();
	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MipLODBias = 0.0f;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	ok = ok && SUCCEEDED(g_dev->CreateSamplerState(&sd, &r.smp));
	// register 7's zw: 2^0.6 texels of the 4-texel level 0 per pixel in a 256 x 256 viewport (the coordinate goes 0 .. 2
	// over twice the viewport)
	float d[32] = {};
	d[30] = d[31] = 1.5157166f * 256.0f / 4.0f;
	D3D11_BUFFER_DESC bd = { sizeof(d), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
	D3D11_SUBRESOURCE_DATA cd = { d, 0, 0 };
	ok = ok && SUCCEEDED(g_dev->CreateBuffer(&bd, &cd, &r.cb));
	D3D11_TEXTURE2D_DESC td = { 1, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0 };
	ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&td, nullptr, &r.rt)) && SUCCEEDED(g_dev->CreateRenderTargetView(r.rt, nullptr, &r.rtv));
	td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&td, nullptr, &r.st));
	return ok;
}

static void MipRigFree()
{
	MipRig& r = g_mip;
	IUnknown* all[] = { r.vsUi, r.vsMap, r.psClip, r.psMip, r.srv, r.smp, r.cb, r.rt, r.st, r.rtv };
	for (IUnknown* u : all) if (u) u->Release();
	memset(&r, 0, sizeof(r));
}

// One draw as the EXE makes it (the hooks around it as the composite's draw hooks call them): ps, vs, the rig's sampler
// (or smp) in slot 0. *biased: UiBias_Pre's answer. Returns the level read (0..2), or -1 when the sampler was not put back.
static int MipDraw(ID3D11DeviceContext* c, ID3D11VertexShader* vs, ID3D11PixelShader* ps, bool* biased, ID3D11SamplerState* smp = nullptr)
{
	MipRig& r = g_mip;
	if (!smp) smp = r.smp;
	D3D11_VIEWPORT vp = { 0, 0, 256, 256, 0, 1 };
	c->OMSetRenderTargets(1, &r.rtv, nullptr);
	c->RSSetViewports(1, &vp);
	c->IASetInputLayout(nullptr);
	c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	c->VSSetShader(vs, nullptr, 0);
	// a map vertex shader reads its transforms from a constant buffer; the UI's are constant-free pass-throughs (Task 21)
	ID3D11Buffer* vcb = vs == r.vsMap ? r.cb : nullptr;
	c->VSSetConstantBuffers(0, 1, &vcb);
	c->PSSetShader(ps, nullptr, 0);
	c->PSSetConstantBuffers(0, 1, &r.cb);
	c->PSSetShaderResources(0, 1, &r.srv);
	c->PSSetSamplers(0, 1, &smp);
	UiBiasSave bs = {};
	const bool b = UiBias_Pre(c, &bs);
	if (biased) *biased = b;
	c->Draw(3, 0);
	if (b) UiBias_Post(c, &bs);
	ID3D11SamplerState* after = nullptr;
	c->PSGetSamplers(0, 1, &after);
	const bool back = after == smp;
	if (after) after->Release();
	c->CopyResource(r.st, r.rt);
	if (c != g_ctx)
	{
		ID3D11CommandList* cl = nullptr;
		if (SUCCEEDED(c->FinishCommandList(FALSE, &cl)) && cl) { g_ctx->ExecuteCommandList(cl, FALSE); cl->Release(); }
		else CHECK(!"FinishCommandList");
	}
	float got[4] = { -1, -1, -1, -1 };
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (SUCCEEDED(g_ctx->Map(r.st, 0, D3D11_MAP_READ, 0, &m))) { memcpy(got, m.pData, 16); g_ctx->Unmap(r.st, 0); }
	return back ? (int)(got[0] + 0.5f) : -1;
}

static void SetApplied(int pct)
{
	UiScale_ResetApplied();
	if (!pct) return;
	int a = 0;
	UiScaleState s = {};
	const char* why = nullptr;
	Step(&s, { true, true, true, 0, &a, 3840, 2160 }, &why, pct);
}

// ---- ui_art_linear: the UI art's slots sampled through linear-filtered sampler copies -------------------------------------
static ID3D11ShaderResourceView* g_linSub;   // the view the stand-in substitute test reports as UI art
static unsigned LinSubTest(UINT n, ID3D11ShaderResourceView* const* v)
{
	unsigned m = 0;
	for (UINT i = 0; i < n && i < 32; ++i) if (v[i] && v[i] == g_linSub) m |= 1u << i;
	return m;
}
// The hooks around one draw as the composite makes them, the rig's view in slot 0 and smp in sampler slot 0: the filter of the
// sampler bound during the draw (and its bias in *bias), or -1 when the EXE's sampler was not put back after it.
static int LinDraw(ID3D11DeviceContext* c, ID3D11VertexShader* vs, ID3D11PixelShader* ps, ID3D11SamplerState* smp, bool* replaced, float* bias = nullptr)
{
	MipRig& r = g_mip;
	c->VSSetShader(vs, nullptr, 0);
	ID3D11Buffer* vcb = vs == r.vsMap ? r.cb : nullptr;
	c->VSSetConstantBuffers(0, 1, &vcb);
	c->PSSetShader(ps, nullptr, 0);
	c->PSSetShaderResources(0, 1, &r.srv);
	c->PSSetSamplers(0, 1, &smp);
	UiBiasSave bs = {};
	const bool b = UiBias_Pre(c, &bs);
	if (replaced) *replaced = b;
	ID3D11SamplerState* in = nullptr;
	c->PSGetSamplers(0, 1, &in);
	D3D11_SAMPLER_DESC d = {};
	if (in) { in->GetDesc(&d); in->Release(); }
	if (b) UiBias_Post(c, &bs);
	ID3D11SamplerState* after = nullptr;
	c->PSGetSamplers(0, 1, &after);
	const bool back = after == smp;
	if (after) after->Release();
	if (bias) *bias = d.MipLODBias;
	return back ? (int)d.Filter : -1;
}

static void TestArtLinear()
{
	UiClip_ResetForTest();
	UiBias_ResetForTest();
	if (!MipRigMake()) { CHECK(!"the mip rig"); MipRigFree(); return; }
	MipRig& r = g_mip;
	void* objs[kUiClipN] = {};
	objs[0] = r.psClip;
	UiClip_SetObjects(objs);
	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;   // the EXE's plain art sampler
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	ID3D11SamplerState *point = nullptr, *aniso = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateSamplerState(&sd, &point)) && point);
	sd.Filter = D3D11_FILTER_ANISOTROPIC; sd.MaxAnisotropy = 4;
	CHECK(SUCCEEDED(g_dev->CreateSamplerState(&sd, &aniso)) && aniso);
	bool b = true;
	float bias = 1.0f;
	SetApplied(150);

	// off (no bias, no linear): nothing replaced, nothing learned
	CHECK(!UiBias_GetLinear() && LinDraw(g_ctx, r.vsUi, r.psClip, point, &b) == 0 && !b && UiBias_VsCount() == 0);
	// on, no substitute test set: the clip draw teaches its vertex shader, but nothing is art, so nothing is replaced
	CHECK(UiBias_SetLinear(true) && !UiBias_SetLinear(true) && UiBias_GetLinear());
	CHECK(LinDraw(g_ctx, r.vsUi, r.psClip, point, &b) == 0 && !b && UiBias_VsCount() == 1);
	UiBias_SetSubstituteTest(LinSubTest);
	g_linSub = nullptr;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0 && !b && UiBias_CopyCount() == 0);   // slot 0 not art
	// slot 0 holds UI art: a linear copy during the draw (mip filter and bias kept), the EXE's sampler back after it
	g_linSub = r.srv;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b, &bias) == (int)D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT && b && bias == 0.0f);
	CHECK(UiBias_CopyCount() == 1 && LogHas("ui mip bias: sampler copy 1 made (filter 0x0 -> 0x14 for UI art, mip LOD bias 0.00 -> 0.00)"));
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0x14 && b && UiBias_CopyCount() == 1);   // the same copy again
	CHECK(UiBias_TakeLinearDraws() == 2 && UiBias_TakeLinearDraws() == 0);
	// a deferred context: the same
	ID3D11DeviceContext* dc = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &dc)) && dc);
	if (dc) CHECK(LinDraw(dc, r.vsUi, r.psMip, point, &b) == 0x14 && b && UiBias_CopyCount() == 1);
	// a map draw (its own vertex shader) with UI art bound: untouched
	CHECK(LinDraw(g_ctx, r.vsMap, r.psMip, point, &b) == 0 && !b);
	// a sampler already linear: nothing to change without a bias
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, r.smp, &b) == 0x14 && !b);
	// an anisotropic sampler: left alone
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, aniso, &b) == (int)D3D11_FILTER_ANISOTROPIC && !b);
	// our own calls: untouched
	t_own = 1;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0 && !b);
	t_own = 0;
	// with the mip bias as well: the art slot gets linear and the bias, another slot the bias alone (copies kept apart)
	CHECK(UiBias_Set(-0.49f) && UiBias_CopyCount() == 0);
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b, &bias) == 0x14 && b && bias == -0.49f);
	g_linSub = nullptr;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b, &bias) == 0 && b && bias == -0.49f && UiBias_CopyCount() == 2);
	// an already-linear sampler as art with the bias: the bias's own copy serves (no second one)
	g_linSub = r.srv;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, r.smp, &b, &bias) == 0x14 && b && bias == -0.49f && UiBias_CopyCount() == 3);
	g_linSub = nullptr;
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, r.smp, &b) == 0x14 && b && UiBias_CopyCount() == 3);
	CHECK(UiBias_Set(0.0f) && UiBias_CopyCount() == 0);
	// no scale in force: untouched
	g_linSub = r.srv;
	SetApplied(0);
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0 && !b);
	SetApplied(150);
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0x14 && b && UiBias_CopyCount() == 1);
	// turned off: the copies released, the draws as the EXE set them
	CHECK(UiBias_SetLinear(false) && !UiBias_GetLinear() && UiBias_CopyCount() == 0);
	CHECK(LinDraw(g_ctx, r.vsUi, r.psMip, point, &b) == 0 && !b);
	if (dc) dc->Release();
	if (point) point->Release();
	if (aniso) aniso->Release();
	UiBias_ResetForTest();
	void* noObjs[kUiClipN] = {};
	UiClip_SetObjects(noObjs);
	MipRigFree();
	SetApplied(0);
	g_linSub = nullptr;
	printf("ui_scale_test: art linear: done\n");
}

// Task 21: a second UI vertex shader (the T19 city screen's frames, scrollbar and meter) drawn before, or without, any clip program
// drawing with it: learned at its first draw on a UI context (one a clip-learned vertex shader drew on) when no vertex-shader
// constant buffer is bound. Not learned: the same draw with a constant buffer bound (a map draw), or on another context.
static void TestBiasSecondVs(MipRig& r)
{
	UiBias_ResetForTest();
	ID3D11VertexShader* vs2 = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vs2)) && vs2 && vs2 != r.vsUi);
	if (!vs2 || vs2 == r.vsUi) { if (vs2) vs2->Release(); return; }
	ID3D11DeviceContext* other = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &other)) && other);
	ID3D11Buffer* none = nullptr;
	// before any clip program drew: the second shader is not a UI one anywhere (no UI context known)
	g_ctx->VSSetConstantBuffers(0, 1, &none);
	g_ctx->VSSetShader(vs2, nullptr, 0);
	g_ctx->PSSetShader(r.psMip, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 0);
	// the first clip program's draw (vsUi) makes g_ctx a UI context
	g_ctx->VSSetShader(r.vsUi, nullptr, 0);
	g_ctx->PSSetShader(r.psClip, nullptr, 0);
	CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1 && UiBias_CtxCount() == 1);
	// negative: a map draw on the UI context (its vertex shader with a constant buffer) is not learned
	g_ctx->VSSetShader(r.vsMap, nullptr, 0);
	g_ctx->VSSetConstantBuffers(0, 1, &r.cb);
	g_ctx->PSSetShader(r.psMip, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1);
	// negative: the second shader with a stale constant buffer still bound is not learned either
	g_ctx->VSSetShader(vs2, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1);
	// negative: the second shader, constant-free, on a context no clip-learned shader drew on
	other->VSSetShader(vs2, nullptr, 0);
	other->PSSetShader(r.psMip, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(other) && UiBias_VsCount() == 1);
	// the second shader, constant-free, with a non-clip pixel shader on the UI context: learned, and a UI draw from then on
	g_ctx->VSSetConstantBuffers(0, 1, &none);
	CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 2);
	CHECK(LogHas("learned from a draw with no vertex-shader constant buffer on a UI context, PS ") && LogHas("(2 known; UI on UI contexts only)"));
	CHECK(UiBias_ClipVsCount() == 1 && UiBias_CtxVsCount() == 1);
	// fix round 1: a context-learned shader is a UI one only on a UI context (a pass-through learned by mistake stays untouched
	// elsewhere), and it does not make its context a UI one (only clip-learned shaders do)
	CHECK(!UiBias_IsUiDraw(other) && UiBias_VsCount() == 2);
	CHECK(UiBias_CtxCount() == 1);
	// the mip bias reaches the second shader's draws
	SetApplied(200);
	CHECK(UiBias_Set(-0.49f));
	bool b = false;
	CHECK(MipDraw(g_ctx, vs2, r.psMip, &b) == 0 && b);
	CHECK(MipDraw(g_ctx, r.vsMap, r.psMip, &b) >= 0 && !b);   // the map draw still as drawn
	// the diagnostic description
	char how[160];
	g_ctx->VSSetShader(r.vsMap, nullptr, 0);
	g_ctx->VSSetConstantBuffers(0, 1, &r.cb);
	UiBias_DescribeDraw(g_ctx, how, sizeof how);
	CHECK(strstr(how, "1 vs constant buffers") && strstr(how, "a UI context") && strstr(how, "immediate") && !strstr(how, "(ui"));
	g_ctx->VSSetShader(vs2, nullptr, 0);
	UiBias_DescribeDraw(g_ctx, how, sizeof how);
	CHECK(strstr(how, "(ui on UI contexts, context-learned)") != nullptr);
	g_ctx->VSSetShader(r.vsUi, nullptr, 0);
	UiBias_DescribeDraw(g_ctx, how, sizeof how);
	CHECK(strstr(how, "(ui, clip-learned)") != nullptr);
	UiBias_DescribeDraw(other, how, sizeof how);
	CHECK(strstr(how, "not a UI context") && strstr(how, "deferred"));
	g_ctx->VSSetConstantBuffers(0, 1, &none);
	UiBias_Set(0.0f);
	SetApplied(0);
	// fix round 1: the context-learned cap filled (kUiBiasCtxVsMax constant-free pass-throughs on the UI context before any other
	// clip program draws) never stops a clip program's vertex shader from being learned
	UiBias_ResetForTest();
	g_ctx->VSSetShader(r.vsUi, nullptr, 0);
	g_ctx->PSSetShader(r.psClip, nullptr, 0);
	CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_ClipVsCount() == 1 && UiBias_CtxCount() == 1);
	ID3D11VertexShader* many[kUiBiasCtxVsMax + 2] = {};
	int made = 0, learned = 0;
	for (int i = 0; i < kUiBiasCtxVsMax + 2; ++i)
		if (SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &many[i])) && many[i]) ++made;
	CHECK(made == kUiBiasCtxVsMax + 2);
	g_ctx->PSSetShader(r.psMip, nullptr, 0);
	for (int i = 0; i < kUiBiasCtxVsMax + 1 && many[i]; ++i)
	{
		g_ctx->VSSetShader(many[i], nullptr, 0);
		if (UiBias_IsUiDraw(g_ctx)) ++learned;
	}
	CHECK(learned == kUiBiasCtxVsMax && UiBias_CtxVsCount() == kUiBiasCtxVsMax);   // the 17th not learned
	CHECK(Count(g_logText, "16 context-learned UI vertex shaders held: further ones not learned") == 1);
	g_ctx->VSSetShader(many[kUiBiasCtxVsMax], nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx));
	CHECK(Count(g_logText, "context-learned UI vertex shaders held") == 1);   // logged once
	// a clip program's draw through a new vertex shader: still learned (its own room), and UI everywhere
	if (many[kUiBiasCtxVsMax + 1])
	{
		g_ctx->VSSetShader(many[kUiBiasCtxVsMax + 1], nullptr, 0);
		g_ctx->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_ClipVsCount() == 2);
		other->VSSetShader(many[kUiBiasCtxVsMax + 1], nullptr, 0);
		other->PSSetShader(r.psMip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(other));
	}
	// a context-learned shader drawn with a clip program on the UI context stays context-learned (answered before the pixel shader
	// is looked at: no extra cost per UI draw) ...
	g_ctx->VSSetShader(many[0], nullptr, 0);
	g_ctx->PSSetShader(r.psClip, nullptr, 0);
	CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_ClipVsCount() == 2);
	// ... and is promoted to clip-learned by a clip program's draw on another context, which then becomes a UI context
	ID3D11DeviceContext* third = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &third)) && third);
	if (third)
	{
		third->VSSetShader(many[0], nullptr, 0);
		third->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_CtxCount() == 2);   // g_ctx, and other (the clip-learned shader drew there above)
		CHECK(UiBias_IsUiDraw(third) && UiBias_ClipVsCount() == 3 && UiBias_CtxCount() == 3);
		other->VSSetShader(many[0], nullptr, 0);
		CHECK(UiBias_IsUiDraw(other));   // clip-learned: UI everywhere
		third->ClearState();
		third->Release();
	}
	g_ctx->ClearState();
	other->ClearState();
	UiBias_ResetForTest();
	for (ID3D11VertexShader* m : many) if (m) m->Release();
	// the clip-learned cap: logged once when full
	ID3D11VertexShader* clips[kUiBiasClipVsMax + 1] = {};
	int clipLearned = 0;
	for (int i = 0; i < kUiBiasClipVsMax + 1; ++i)
	{
		if (FAILED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &clips[i])) || !clips[i]) continue;
		g_ctx->VSSetShader(clips[i], nullptr, 0);
		g_ctx->PSSetShader(r.psClip, nullptr, 0);
		if (UiBias_IsUiDraw(g_ctx)) ++clipLearned;
	}
	CHECK(clipLearned == kUiBiasClipVsMax && UiBias_ClipVsCount() == kUiBiasClipVsMax);
	{
		char full[96];
		snprintf(full, sizeof full, "%d clip-learned UI vertex shaders held: further ones not learned", (int)kUiBiasClipVsMax);
		CHECK(Count(g_logText, full) == 1);
	}
	g_ctx->ClearState();
	UiBias_ResetForTest();
	for (ID3D11VertexShader* m : clips) if (m) m->Release();
	CHECK(UiBias_CtxCount() == 0 && UiBias_VsCount() == 0);
	other->Release();
	vs2->Release();
	printf("ui_scale_test: bias second vs: done\n");
}

// Task 23: the second live run's misses. The UI's vertex shaders read constant buffers (the EXE's UI programs: CB0 the control's
// rectangles, CB1 the screen projection), so the grid9 frames, the scrollbar (VS with 2 constant buffers, PS 2358F938, the unclipped
// twin of clip program 01864711) and productionpanelmeter (another UI vertex shader with 2 constant buffers) were not UI draws until
// a clip program happened to draw through the same vertex shader. A draw whose pixel shader is the unclipped twin of a clip program
// is a UI draw by that pixel shader, and teaches its vertex shader as a clip program's draw does.
static void TestBiasTwin(MipRig& r)
{
	UiBias_ResetForTest();
	ID3D11VertexShader *vsGrid = nullptr, *vsMeter = nullptr;
	ID3D11PixelShader *psGrid = nullptr, *psMeter = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vsGrid)) && vsGrid != r.vsUi);
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vsMeter)) && vsMeter != vsGrid);
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSMipProbe, sizeof(g_PSMipProbe), nullptr, &psGrid)) && psGrid != r.psMip);
	CHECK(SUCCEEDED(g_dev->CreatePixelShader(g_PSMipProbe, sizeof(g_PSMipProbe), nullptr, &psMeter)) && psMeter != psGrid);
	ID3D11DeviceContext *dc = nullptr, *other = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &dc)) && dc);
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &other)) && other);
	if (!vsGrid || !vsMeter || !psGrid || !psMeter || !dc || !other) goto done;
	{
		void* twins[kUiClipN] = {};
		twins[12] = psGrid;    // 6717b304, the twin of 01864711 (the grid9 frames and scrollbars)
		twins[3] = psMeter;    // 83de66e9, the twin of a0d6b4e7
		UiClip_SetTwinObjects(twins);
		ID3D11Buffer* two[2] = { r.cb, r.cb };
		ID3D11Buffer* none2[2] = {};
		// the grid9 frame: a UI vertex shader with 2 constant buffers and the twin, on a deferred context, before any clip program drew
		// anywhere: a UI draw, its vertex shader learned (UI everywhere), its context a UI context
		dc->VSSetShader(vsGrid, nullptr, 0);
		dc->VSSetConstantBuffers(0, 2, two);
		dc->PSSetShader(psGrid, nullptr, 0);
		CHECK(UiBias_IsUiDraw(dc) && UiBias_ClipVsCount() == 1 && UiBias_CtxVsCount() == 0 && UiBias_CtxCount() == 1);
		CHECK(LogHas("learned from UI program PS 6717b304 (the unclipped twin of clip program 01864711) (1 known)"));
		// the same vertex shader with another (unknown) pixel shader and its constant buffers: UI, also on another context
		dc->PSSetShader(r.psMip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(dc));
		other->VSSetShader(vsGrid, nullptr, 0);
		other->VSSetConstantBuffers(0, 2, two);
		other->PSSetShader(r.psMip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(other) && UiBias_CtxCount() == 2);
		// productionpanelmeter: a second UI vertex shader with 2 constant buffers, the twin of another clip program, deferred
		dc->VSSetShader(vsMeter, nullptr, 0);
		dc->PSSetShader(psMeter, nullptr, 0);
		CHECK(UiBias_IsUiDraw(dc) && UiBias_ClipVsCount() == 2 && UiBias_VsCount() == 2);
		CHECK(LogHas("learned from UI program PS 83de66e9 (the unclipped twin of clip program a0d6b4e7) (2 known)"));
		// negative: a 3D / map draw with its constant buffers on the same UI context (its own vertex shader, a non-UI pixel shader)
		dc->VSSetShader(r.vsMap, nullptr, 0);
		dc->PSSetShader(r.psMip, nullptr, 0);
		CHECK(!UiBias_IsUiDraw(dc) && UiBias_VsCount() == 2);
		ID3D11DeviceContext* plain = nullptr;
		CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &plain)) && plain);
		if (plain)
		{
			// negative: a draw on a context no UI program drew on, unknown shaders: not a UI draw, nothing learned
			plain->VSSetShader(r.vsMap, nullptr, 0);
			plain->VSSetConstantBuffers(0, 2, none2);
			plain->PSSetShader(r.psMip, nullptr, 0);
			CHECK(!UiBias_IsUiDraw(plain) && UiBias_VsCount() == 2 && UiBias_CtxCount() == 2);
			plain->VSSetConstantBuffers(0, 2, two);
			CHECK(!UiBias_IsUiDraw(plain));
			// no pixel shader bound: never a twin (the table's empty entries are null)
			plain->PSSetShader(nullptr, nullptr, 0);
			CHECK(!UiBias_IsUiDraw(plain) && UiBias_VsCount() == 2);
			plain->ClearState();
			plain->Release();
		}
		// the description names the program
		char how[256];
		dc->VSSetShader(vsGrid, nullptr, 0);
		dc->PSSetShader(psGrid, nullptr, 0);
		UiBias_DescribeDraw(dc, how, sizeof how);
		CHECK(strstr(how, "(ui, clip-learned)") && strstr(how, "2 vs constant buffers") && strstr(how, "(twin of 01864711)") && strstr(how, "deferred"));
		// the mip bias reaches the twin's draws and those of the vertex shaders it taught
		SetApplied(200);
		CHECK(UiBias_Set(-0.49f));
		bool b = false;
		CHECK(MipDraw(g_ctx, vsGrid, r.psMip, &b) == 0 && b);
		CHECK(MipDraw(g_ctx, r.vsUi, psGrid, &b) == 0 && b && UiBias_ClipVsCount() == 3);   // a new vertex shader taught by the twin
		CHECK(MipDraw(g_ctx, r.vsMap, r.psMip, &b) >= 0 && !b);
		UiBias_Set(0.0f);
		SetApplied(0);
		// the clip programs still teach as before, and a clip program's draw through a twin-taught shader changes nothing
		void* objs[kUiClipN] = {};
		objs[0] = r.psClip;
		UiClip_SetObjects(objs);
		dc->VSSetShader(vsGrid, nullptr, 0);
		dc->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(dc) && UiBias_ClipVsCount() == 3);
		// the cap: twin draws share the clip programs' room, kUiBiasClipVsMax in all, logged once when full
		UiBias_ResetForTest();
		char full[96];
		snprintf(full, sizeof full, "%d clip-learned UI vertex shaders held: further ones not learned", (int)kUiBiasClipVsMax);
		const int fullBefore = Count(g_logText, full);   // the clip programs' own cap test logged it once already
		ID3D11VertexShader* many[kUiBiasClipVsMax + 2] = {};
		int learned = 0;
		dc->PSSetShader(psGrid, nullptr, 0);
		for (int i = 0; i < kUiBiasClipVsMax + 2; ++i)
		{
			if (FAILED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &many[i])) || !many[i]) continue;
			dc->VSSetShader(many[i], nullptr, 0);
			if (UiBias_IsUiDraw(dc)) ++learned;
		}
		CHECK(learned == kUiBiasClipVsMax && UiBias_ClipVsCount() == kUiBiasClipVsMax);
		CHECK(Count(g_logText, full) == fullBefore + 1);
		dc->ClearState();
		UiBias_ResetForTest();
		for (ID3D11VertexShader* m : many) if (m) m->Release();
	}
done:
	{
		void* none[kUiClipN] = {};
		UiClip_SetTwinObjects(none);
		UiClip_SetObjects(none);
	}
	if (dc) { dc->ClearState(); dc->Release(); }
	if (other) { other->ClearState(); other->Release(); }
	g_ctx->ClearState();
	UiBias_ResetForTest();
	IUnknown* all[] = { vsGrid, vsMeter, psGrid, psMeter };
	for (IUnknown* u : all) if (u) u->Release();
	printf("ui_scale_test: bias twin: done\n");
}

// Task 23 (the Task 21 review's minors): a promoted shader counted once; the UI-context table's cap logged once; the device's release
// clears every learned shader, context and sampler copy.
static void TestBiasHousekeeping(MipRig& r)
{
	UiBias_ResetForTest();
	void* objs[kUiClipN] = {};
	objs[0] = r.psClip;
	UiClip_SetObjects(objs);
	ID3D11Buffer* none = nullptr;
	// a context-learned shader promoted by a clip program's draw on another context: in both lists, one shader
	ID3D11VertexShader* vs2 = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateVertexShader(g_VSFullscreen, sizeof(g_VSFullscreen), nullptr, &vs2)) && vs2);
	ID3D11DeviceContext* ctx[kUiBiasCtxMax + 1] = {};
	for (int i = 0; i <= kUiBiasCtxMax; ++i) CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &ctx[i])) && ctx[i]);
	if (vs2 && ctx[kUiBiasCtxMax])
	{
		g_ctx->VSSetShader(r.vsUi, nullptr, 0);
		g_ctx->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1);
		g_ctx->VSSetShader(vs2, nullptr, 0);
		g_ctx->VSSetConstantBuffers(0, 1, &none);
		g_ctx->PSSetShader(r.psMip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 2 && UiBias_CtxVsCount() == 1);
		ctx[0]->VSSetShader(vs2, nullptr, 0);
		ctx[0]->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(ctx[0]) && UiBias_ClipVsCount() == 2 && UiBias_CtxVsCount() == 1);
		CHECK(UiBias_VsCount() == 2);   // was 3: the promoted shader counted twice
		CHECK(LogHas("learned from clip program PS 88345e21 (2 known)"));
		// the UI-context table: g_ctx and ctx[0] so far; a clip draw on each further context until it is full, logged once
		for (int i = 1; i <= kUiBiasCtxMax; ++i)
		{
			ctx[i]->VSSetShader(r.vsUi, nullptr, 0);
			ctx[i]->PSSetShader(r.psClip, nullptr, 0);
			CHECK(UiBias_IsUiDraw(ctx[i]));   // a clip-learned shader: UI on every context, full table or not
		}
		CHECK(UiBias_CtxCount() == kUiBiasCtxMax);
		char full[80];
		snprintf(full, sizeof full, "ui mip bias: %d UI contexts held: further ones not known", (int)kUiBiasCtxMax);
		CHECK(Count(g_logText, full) == 1);
		// the device goes: every learned shader, context and copy released
		SetApplied(200);
		CHECK(UiBias_Set(-0.49f));
		bool b = false;
		CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 0 && b && UiBias_CopyCount() == 1);
		ULONG before = 0;
		vs2->AddRef(); before = vs2->Release();
		UiBias_ReleaseDevice();
		CHECK(UiBias_VsCount() == 0 && UiBias_ClipVsCount() == 0 && UiBias_CtxVsCount() == 0 && UiBias_CtxCount() == 0 && UiBias_CopyCount() == 0);
		vs2->AddRef();
		CHECK(vs2->Release() == before - 2);   // both lists' references gone
		CHECK(UiBias_Get() == -0.49f);         // the bias itself is the tick's
		// learning starts again on the next device's first UI program draw
		g_ctx->VSSetShader(vs2, nullptr, 0);
		g_ctx->PSSetShader(r.psMip, nullptr, 0);
		CHECK(!UiBias_IsUiDraw(g_ctx));
		g_ctx->PSSetShader(r.psClip, nullptr, 0);
		CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1 && UiBias_CtxCount() == 1);
		UiBias_Set(0.0f);
		SetApplied(0);
	}
	for (ID3D11DeviceContext* c : ctx) if (c) { c->ClearState(); c->Release(); }
	g_ctx->ClearState();
	UiBias_ResetForTest();
	if (vs2) vs2->Release();
	void* noObjs[kUiClipN] = {};
	UiClip_SetObjects(noObjs);
	printf("ui_scale_test: bias housekeeping: done\n");
}

static void TestBias()
{
	UiClip_ResetForTest();
	UiBias_ResetForTest();
	if (!MipRigMake()) { CHECK(!"the mip rig"); MipRigFree(); return; }
	MipRig& r = g_mip;
	void* objs[kUiClipN] = {};
	objs[0] = r.psClip;   // 88345e21: a clip program
	UiClip_SetObjects(objs);
	bool b = true;

	// off: as drawn (level 1), nothing replaced
	SetApplied(0);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b);
	// the bias set but no scale in force: still as drawn
	CHECK(UiBias_Set(-0.49f) && !UiBias_Set(-0.49f) && UiBias_Get() == -0.49f);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b && UiBias_VsCount() == 0);
	// a scale in force, the vertex shader not known yet: as drawn
	SetApplied(200);
	CHECK(UiScale_AppliedPct() == 200);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b);
	// a clip program's draw: its vertex shader learned (and that draw biased too)
	CHECK(MipDraw(g_ctx, r.vsUi, r.psClip, &b) >= 0 && b && UiBias_VsCount() == 1);
	CHECK(LogHas("ui mip bias: UI vertex shader") && LogHas("learned from clip program PS 88345e21 (1 known)"));
	// now another UI program on that vertex shader: the finer level, the EXE's sampler back after the draw
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 0 && b);
	CHECK(UiBias_CopyCount() == 1);
	CHECK(LogHas("ui mip bias: sampler copy 1 made (filter 0x14, mip LOD bias 0.00 -> -0.49)"));
	// a map draw (its own vertex shader) with the same sampler and program: untouched
	CHECK(MipDraw(g_ctx, r.vsMap, r.psMip, &b) >= 0 && !b);
	// a deferred context: the same, through the same copy
	ID3D11DeviceContext* dc = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &dc)) && dc);
	if (dc) CHECK(MipDraw(dc, r.vsUi, r.psMip, &b) == 0 && b);
	CHECK(UiBias_CopyCount() == 1 && UiBias_TakeDraws() == 3 && UiBias_TakeDraws() == 0);
	// the copy's description: the original's, the bias added to its own
	D3D11_SAMPLER_DESC sd;
	r.smp->GetDesc(&sd);
	sd.MipLODBias = 0.25f;
	ID3D11SamplerState* own = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateSamplerState(&sd, &own)) && own);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b, own) == 0 && b);   // 0.6 + 0.25 - 0.49 = 0.36: level 0 (0.85 unbiased: level 1)
	CHECK(LogHas("mip LOD bias 0.25 -> -0.24") && UiBias_CopyCount() == 2);
	// our own calls are never biased
	t_own = 1;
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b);
	t_own = 0;
	// no sampler bound: nothing to replace
	{
		ID3D11SamplerState* none = nullptr;
		g_ctx->VSSetShader(r.vsUi, nullptr, 0);
		g_ctx->PSSetSamplers(0, 1, &none);
		UiBiasSave bs = {};
		CHECK(!UiBias_Pre(g_ctx, &bs));
	}
	// another bias: the copies released, a new one made with it
	CHECK(UiBias_Set(-0.2f) && UiBias_CopyCount() == 0);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 0 && b && UiBias_CopyCount() == 1);   // 0.6 - 0.2 = 0.4: level 0
	CHECK(LogHas("mip LOD bias 0.00 -> -0.20"));
	// the scale turned off (no layout of ours): level 1 at once, even before the tick sets the bias to 0
	SetApplied(0);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b);
	// the tick turns it off: no copy held, the original sampler's reference count as before
	r.smp->AddRef();
	const ULONG held = r.smp->Release();
	CHECK(UiBias_Set(0.0f) && UiBias_Get() == 0.0f && UiBias_CopyCount() == 0);
	r.smp->AddRef();
	CHECK(r.smp->Release() == held - 1);   // the cache's reference gone
	SetApplied(200);
	CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b) == 1 && !b);   // bias 0: off even with a scale in force
	CHECK(!UiBias_Set(-0.0f) && UiBias_Get() == 0.0f);        // -0 is off too
	// at most 64 copies: the 65th sampler drawn as it is, logged once
	CHECK(UiBias_Set(-0.49f));
	ID3D11SamplerState* many[kUiBiasCopyMax + 1] = {};
	int madeOk = 0;
	for (int i = 0; i <= kUiBiasCopyMax; ++i)
	{
		r.smp->GetDesc(&sd);
		sd.MaxLOD = 100.0f + (float)i;   // a distinct sampler each (the runtime shares identical descriptions)
		if (SUCCEEDED(g_dev->CreateSamplerState(&sd, &many[i])) && many[i]) ++madeOk;
	}
	CHECK(madeOk == kUiBiasCopyMax + 1);
	int lv0 = 0;
	for (int i = 0; i < kUiBiasCopyMax && many[i]; ++i) if (MipDraw(g_ctx, r.vsUi, r.psMip, &b, many[i]) == 0 && b) ++lv0;
	CHECK(lv0 == kUiBiasCopyMax && UiBias_CopyCount() == kUiBiasCopyMax);
	if (many[kUiBiasCopyMax]) CHECK(MipDraw(g_ctx, r.vsUi, r.psMip, &b, many[kUiBiasCopyMax]) == 1 && !b);
	CHECK(LogHas("ui mip bias: 64 sampler copies held: further samplers drawn without the bias"));
	UiBias_ResetForTest();
	CHECK(UiBias_CopyCount() == 0 && UiBias_VsCount() == 0);
	// the UI-draw test alone (UiBias_IsUiDraw, which the UI art's map-draw audit shares): it learns from a clip program's draw
	// even with the bias off, and tells a map draw from a UI one
	CHECK(UiBias_Get() == 0.0f);
	g_ctx->VSSetShader(r.vsUi, nullptr, 0);
	g_ctx->PSSetShader(r.psMip, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 0);   // not learned yet
	g_ctx->PSSetShader(r.psClip, nullptr, 0);
	CHECK(UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1);
	g_ctx->PSSetShader(r.psMip, nullptr, 0);
	CHECK(UiBias_IsUiDraw(g_ctx));
	g_ctx->VSSetShader(r.vsMap, nullptr, 0);
	g_ctx->VSSetConstantBuffers(0, 1, &r.cb);   // a map vertex shader with its transforms
	CHECK(!UiBias_IsUiDraw(g_ctx));
	g_ctx->VSSetShader(nullptr, nullptr, 0);
	CHECK(!UiBias_IsUiDraw(g_ctx) && UiBias_VsCount() == 1);
	UiBias_ResetForTest();
	TestBiasSecondVs(r);
	TestBiasTwin(r);
	TestBiasHousekeeping(r);
	for (ID3D11SamplerState* s : many) if (s) s->Release();
	if (own) own->Release();
	if (dc) dc->Release();
	ID3D11ShaderResourceView* noSrv = nullptr;
	g_ctx->PSSetShaderResources(0, 1, &noSrv);
	ID3D11SamplerState* noSmp = nullptr;
	g_ctx->PSSetSamplers(0, 1, &noSmp);
	g_ctx->ClearState();
	UiClip_ResetForTest();
	UiScale_ResetApplied();
	MipRigFree();
	printf("ui_scale_test: bias: done\n");
}

static void TestContexts()
{
	UiClip_ResetForTest();
	ID3D11PixelShader* ps6 = nullptr;
	g_dev->CreatePixelShader(g_PSHostUi, sizeof(g_PSHostUi), nullptr, &ps6);
	ID3D11DeviceContext *a = nullptr, *b = nullptr;
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &a)) && a);
	CHECK(SUCCEEDED(g_dev->CreateDeferredContext(0, &b)) && b);
	ID3D11Buffer* cb = Cb(512);
	ID3D11Buffer* st[4] = { Staging(512), Staging(512), Staging(512), Staging(512) };
	CHECK(ps6 && cb && st[0] && st[1] && st[2] && st[3]);
	if (!ps6 || !a || !b || !cb || !st[0] || !st[1] || !st[2] || !st[3]) return;
	void* objs[kUiClipN] = {};
	objs[0] = ps6;   // 88345e21: register 6
	UiClip_SetObjects(objs);
	UiClip_SetLayout(1920, 1080, 3840, 2160);
	float da[128], db[128], got[128];
	for (int i = 0; i < 128; ++i) { da[i] = 1000.0f + i; db[i] = 2000.0f + i; }
	da[24] = 100; da[25] = 500; da[26] = 50; da[27] = 300;
	db[24] = 10; db[25] = 20; db[26] = 30; db[27] = 40;
	const D3D11_VIEWPORT vp = { 0, 0, 3840, 2160, 0, 1 };
	for (ID3D11DeviceContext* c : { a, b, g_ctx }) { c->PSSetShader(ps6, nullptr, 0); c->PSSetConstantBuffers(0, 1, &cb); c->RSSetViewports(1, &vp); }
	UiClipSave sv = {};
	CHECK(!UiClip_Pre(a, &sv) && UiClip_CbCount() == 1);   // the buffer becomes known
	CtxWrite(a, cb, da, sizeof(da));
	CtxWrite(b, cb, db, sizeof(db));   // B writes after A, before either draw
	CHECK(!UiClip_Pre(g_ctx, &sv));     // the immediate context wrote nothing: no bytes of its own
	CHECK(UiClip_Pre(a, &sv) && sv.cb == cb);
	a->CopyResource(st[0], cb);         // what A's draw reads
	UiClip_Post(a, &sv);
	a->CopyResource(st[1], cb);         // what A's next draw reads
	CHECK(UiClip_Pre(b, &sv) && sv.cb == cb);
	b->CopyResource(st[2], cb);
	UiClip_Post(b, &sv);
	b->CopyResource(st[3], cb);
	ID3D11CommandList *la = nullptr, *lb = nullptr;
	CHECK(SUCCEEDED(a->FinishCommandList(FALSE, &la)) && la);
	CHECK(SUCCEEDED(b->FinishCommandList(FALSE, &lb)) && lb);
	if (la) { g_ctx->ExecuteCommandList(la, FALSE); la->Release(); }
	ReadStaging(st[0], got, sizeof(got));
	CHECK(got[24] == 200 && got[25] == 1000 && got[26] == 100 && got[27] == 600);   // A's rectangle x 2
	bool rest = true;
	for (int i = 0; i < 128; ++i) if ((i < 24 || i > 27) && got[i] != da[i]) rest = false;
	CHECK(rest);
	ReadStaging(st[1], got, sizeof(got));
	CHECK(!memcmp(got, da, sizeof(da)));
	if (lb) { g_ctx->ExecuteCommandList(lb, FALSE); lb->Release(); }
	ReadStaging(st[2], got, sizeof(got));
	CHECK(got[24] == 20 && got[25] == 40 && got[26] == 60 && got[27] == 80);        // B's rectangle x 2
	rest = true;
	for (int i = 0; i < 128; ++i) if ((i < 24 || i > 27) && got[i] != db[i]) rest = false;
	CHECK(rest);
	ReadStaging(st[3], got, sizeof(got));
	CHECK(!memcmp(got, db, sizeof(db)));
	CHECK(UiClip_TakeScaled() == 2);
	ID3D11Buffer* none = nullptr;
	g_ctx->PSSetConstantBuffers(0, 1, &none);
	g_ctx->PSSetShader(nullptr, nullptr, 0);
	for (ID3D11Buffer* s : st) s->Release();
	cb->Release(); a->Release(); b->Release(); ps6->Release();
	UiClip_ResetForTest();
	printf("ui_scale_test: contexts: done\n");
}

// =========================================================================================================================
static HWND g_wnd;
static MSG g_next;
static BOOL g_nextGot;
static int g_fakeCalls;
static BOOL WINAPI FakePeek(LPMSG m, HWND, UINT, UINT, UINT)
{
	++g_fakeCalls;
	if (g_nextGot) *m = g_next;
	return g_nextGot;
}
static void Script(HWND h, UINT msg, int x, int y, LONG ptx, LONG pty, BOOL got = TRUE)
{
	g_next = {};
	g_next.hwnd = h; g_next.message = msg; g_next.wParam = 0x55; g_next.lParam = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
	g_next.pt.x = ptx; g_next.pt.y = pty; g_next.time = 1234;
	g_nextGot = got;
}
static POINT LParamPt(const MSG& m) { POINT p = { (short)LOWORD(m.lParam), (short)HIWORD(m.lParam) }; return p; }
typedef BOOL (WINAPI* PFN_Peek)(LPMSG, HWND, UINT, UINT, UINT);

static void ImportImage(FakeImage& im, bool withPeek, bool noDir)
{
	im.Make();
	im.Section(".rdata", 0x1000, 0x2000, kRdata);
	if (noDir) return;
	uint8_t* b = im.base;
	IMAGE_IMPORT_DESCRIPTOR* id = (IMAGE_IMPORT_DESCRIPTOR*)(b + 0x1000);
	auto name = [&](uint32_t rva, const char* s) { memcpy(b + rva, s, strlen(s) + 1); return rva; };
	auto byName = [&](uint32_t rva, const char* s) { *(WORD*)(b + rva) = 0; memcpy(b + rva + 2, s, strlen(s) + 1); return rva; };
	// 0: KERNEL32.dll importing a "PeekMessageW" (not user32's)
	id[0].Name = name(0x1400, "KERNEL32.dll");
	id[0].OriginalFirstThunk = 0x1500; id[0].FirstThunk = 0x1600;
	((uint32_t*)(b + 0x1500))[0] = byName(0x1700, "PeekMessageW");
	// 1: user32.dll bound only (no names): skipped
	id[1].Name = name(0x1420, "user32.dll");
	id[1].OriginalFirstThunk = 0; id[1].FirstThunk = 0x1680;
	// 2: USER32.DLL (another case): an ordinal, GetMessageW, then PeekMessageW
	id[2].Name = name(0x1440, "USER32.DLL");
	id[2].OriginalFirstThunk = 0x1800; id[2].FirstThunk = 0x1900;
	uint32_t* oft = (uint32_t*)(b + 0x1800);
	oft[0] = IMAGE_ORDINAL_FLAG32 | 0x10;
	oft[1] = byName(0x1A00, "GetMessageW");
	if (withPeek) oft[2] = byName(0x1A20, "PeekMessageW");
	im.nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = 0x1000;
	im.nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = 4 * sizeof(IMAGE_IMPORT_DESCRIPTOR);
}

static void TestMouse()
{
	// kinds
	CHECK(UiMouseKindOf(WM_MOUSEMOVE) == UIMK_CLIENT && UiMouseKindOf(WM_LBUTTONDOWN) == UIMK_CLIENT && UiMouseKindOf(WM_LBUTTONDBLCLK) == UIMK_CLIENT);
	CHECK(UiMouseKindOf(WM_RBUTTONUP) == UIMK_CLIENT && UiMouseKindOf(WM_MBUTTONDBLCLK) == UIMK_CLIENT && UiMouseKindOf(WM_MOUSEHOVER) == UIMK_CLIENT);
	CHECK(UiMouseKindOf(WM_XBUTTONDOWN) == UIMK_CLIENT && UiMouseKindOf(WM_XBUTTONDBLCLK) == UIMK_CLIENT);
	CHECK(UiMouseKindOf(WM_MOUSEWHEEL) == UIMK_SCREEN && UiMouseKindOf(WM_MOUSEHWHEEL) == UIMK_SCREEN);
	CHECK(UiMouseKindOf(WM_KEYDOWN) == UIMK_NONE && UiMouseKindOf(WM_NCMOUSEMOVE) == UIMK_NONE && UiMouseKindOf(WM_MOUSELEAVE) == UIMK_NONE);
	CHECK(UiMouseKindOf(WM_MOUSEMOVE - 1) == UIMK_NONE && UiMouseKindOf(WM_MOUSEHWHEEL + 1) == UIMK_NONE && UiMouseKindOf(WM_XBUTTONDBLCLK + 1) == UIMK_SCREEN);
	// the point arithmetic
	POINT p = { 400, 300 }, o = { 0, 0 };
	UiMouseMapPoint(&p, o, 1920, 1080, 3840, 2160); CHECK(p.x == 200 && p.y == 150);
	p = { 3839, 2159 }; UiMouseMapPoint(&p, o, 1920, 1080, 3840, 2160); CHECK(p.x == 1919 && p.y == 1079);   // truncated
	p = { 1100, 1200 }; o = { 100, 200 }; UiMouseMapPoint(&p, o, 960, 540, 1920, 1080); CHECK(p.x == 600 && p.y == 700);
	p = { -3, -5 }; o = { 0, 0 }; UiMouseMapPoint(&p, o, 1, 1, 2, 2); CHECK(p.x == -1 && p.y == -2);   // toward zero
	p = { 1707, 960 }; UiMouseMapPoint(&p, o, 1365, 768, 1920, 1080); CHECK(p.x == 1213 && p.y == 682);
	// on
	CHECK(UiMouseOnFor(1920, 1080, 3840, 2160) && UiMouseOnFor(3840, 1080, 3840, 2160));
	CHECK(!UiMouseOnFor(3840, 2160, 3840, 2160) && !UiMouseOnFor(0, 1080, 3840, 2160) && !UiMouseOnFor(1920, 2400, 3840, 2160) && !UiMouseOnFor(1920, 1080, 0, 0));

	// the import slot
	{
		FakeImage im; ImportImage(im, true, false);
		void** slot = UiMouse_ImportSlot((uintptr_t)im.base);
		CHECK(slot == (void**)(im.base + 0x1900) + 2);
		FakeImage no; ImportImage(no, false, false);
		CHECK(UiMouse_ImportSlot((uintptr_t)no.base) == nullptr);
		FakeImage nodir; ImportImage(nodir, true, true);
		CHECK(UiMouse_ImportSlot((uintptr_t)nodir.base) == nullptr);
	}
	// this program's own import (the stand-in for the EXE's)
	CHECK(UiMouse_ImportSlot((uintptr_t)GetModuleHandleW(nullptr)) != nullptr);

	// the hook over a scripted PeekMessageW. Window: client 800 x 600 at screen (100, 200), never shown.
	UiMouse_ResetForTest();
	static void* slot = (void*)FakePeek;
	char why[256] = "";
	CHECK(UiMouse_Install(&slot, why, sizeof(why)) && slot == (void*)UiMouse_Peek && UiMouse_Orig() == (void*)FakePeek);
	RECT rc; GetClientRect(g_wnd, &rc);
	POINT org = { 0, 0 }; ClientToScreen(g_wnd, &org);
	CHECK(rc.right == 800 && rc.bottom == 600 && org.x == 100 && org.y == 200);
	PFN_Peek peek = (PFN_Peek)slot;
	MSG m;
	UiMouse_Set(g_wnd, 400, 300, true);
	// a move Windows made: lParam = client position of pt
	Script(g_wnd, WM_MOUSEMOVE, 400, 300, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 200 && LParamPt(m).y == 150 && m.pt.x == 300 && m.pt.y == 350);
	CHECK(m.wParam == 0x55 && m.time == 1234 && m.message == WM_MOUSEMOVE && m.hwnd == g_wnd);
	// a click, a double-click, an X button, hover
	const UINT clicks[] = { WM_LBUTTONDOWN, WM_LBUTTONDBLCLK, WM_RBUTTONUP, WM_XBUTTONDOWN, WM_MOUSEHOVER };
	for (UINT c : clicks) { Script(g_wnd, c, 798, 598, 898, 798); CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 399 && LParamPt(m).y == 299 && m.pt.x == 499 && m.pt.y == 499); }
	// the wheel: screen coordinates in lParam
	Script(g_wnd, WM_MOUSEWHEEL, 500, 500, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 300 && LParamPt(m).y == 350 && m.pt.x == 300 && m.pt.y == 350);
	// left of and above the window (a monitor at negative coordinates): truncated toward zero
	Script(g_wnd, WM_MOUSEMOVE, -11, -21, 89, 179);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == -5 && LParamPt(m).y == -10 && m.pt.x == 95 && m.pt.y == 190);
	CHECK(UiMouse_TakeScaled() == 8 && UiMouse_TakeSkipped() == 0);
	// the EXE's re-post (its position is not the cursor's): left as it was, counted, logged
	Script(g_wnd, WM_MOUSEMOVE, 200, 150, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 200 && LParamPt(m).y == 150 && m.pt.x == 500 && m.pt.y == 500);
	CHECK(UiMouse_TakeSkipped() == 1 && UiMouse_TakeScaled() == 0);
	CHECK(LogHas("ui mouse scale: message 0x0200 left as it was: position 200,150, cursor 400,300 (client)"));
	Script(g_wnd, WM_MOUSEWHEEL, 499, 500, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 499 && m.pt.x == 500 && UiMouse_TakeSkipped() == 1);
	// another window, a key message, nothing read
	Script((HWND)(uintptr_t)0x1234, WM_MOUSEMOVE, 400, 300, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 400 && m.pt.x == 500);
	Script(g_wnd, WM_KEYDOWN, 400, 300, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 400 && m.pt.x == 500);
	m = {}; m.lParam = 77;
	Script(g_wnd, WM_MOUSEMOVE, 400, 300, 500, 500, FALSE);
	CHECK(!peek(&m, nullptr, 0, 0, PM_REMOVE) && m.lParam == 77);
	// off, or no layout
	UiMouse_Set(g_wnd, 400, 300, false);
	Script(g_wnd, WM_MOUSEMOVE, 400, 300, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 400 && m.pt.x == 500);
	UiMouse_Set(g_wnd, 0, 300, true);
	Script(g_wnd, WM_MOUSEMOVE, 400, 300, 500, 500);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 400);
	CHECK(UiMouse_TakeScaled() == 0);
	// a null MSG pointer passes through
	g_nextGot = FALSE;
	CHECK(!peek(nullptr, nullptr, 0, 0, PM_REMOVE));

	// Install's refusals: no slot, an empty slot
	void* empty = nullptr;
	CHECK(!UiMouse_Install(nullptr, why, sizeof(why)) && strstr(why, "was not found"));
	CHECK(!UiMouse_Install(&empty, why, sizeof(why)) && strstr(why, "was not found") && empty == nullptr);
	printf("ui_scale_test: mouse: done\n");
}

// =========================================================================================================================
// posted: the EXE's own mouse posts (Task 27, found live in full screen). The EXE re-posts its last position (in layout
// pixels) as a WM_MOUSEMOVE through its PostMessageA import; Windows gives a posted mouse message its lParam as pt. In
// full screen the client is at the screen origin, so lParam is ScreenToClient(pt), as for input Windows made: mapped
// again, the game's position halved every 0.4 s (live: 140,56 70,28 35,14 ... 0,0). Here the test window is at (100, 200),
// so the full-screen re-post is scripted with pt = ClientToScreen(lParam).
static int g_postCalls;
static BOOL g_postResult = TRUE;
static HWND g_postHwnd; static UINT g_postMsg; static WPARAM g_postWp; static LPARAM g_postLp;
static BOOL WINAPI FakePost(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
	++g_postCalls; g_postHwnd = h; g_postMsg = msg; g_postWp = wp; g_postLp = lp;
	return g_postResult;
}
static DWORD g_fakeTick = 1000000;
static DWORD WINAPI FakeTick() { return g_fakeTick; }
typedef BOOL (WINAPI* PFN_Post)(HWND, UINT, WPARAM, LPARAM);

static void TestPosted()
{
	// the import slot by name: the synthetic image's USER32.DLL descriptor has PeekMessageW only
	{
		FakeImage im;
		ImportImage(im, true, false);
		CHECK(UiMouse_ImportSlot((uintptr_t)im.base, "PostMessageA") == nullptr);
		CHECK(UiMouse_ImportSlot((uintptr_t)im.base, "PeekMessageW") == UiMouse_ImportSlot((uintptr_t)im.base));
	}
	UiMouse_ResetForTest();
	UiMouse_SetTickForTest(FakeTick);
	static void* peekSlot = (void*)FakePeek;
	static void* postSlot = (void*)FakePost;
	char why[256] = "";
	CHECK(UiMouse_Install(&peekSlot, why, sizeof(why)));
	CHECK(UiMouse_InstallPost(&postSlot, why, sizeof(why)) && postSlot == (void*)UiMouse_Post && UiMouse_PostOrig() == (void*)FakePost);
	PFN_Peek peek = (PFN_Peek)peekSlot;
	PFN_Post post = (PFN_Post)postSlot;
	UiMouse_Set(g_wnd, 400, 300, true);
	MSG m;
	const LPARAM at = MAKELPARAM(200, 150);   // a layout position the EXE read before

	// the EXE's re-post goes through to PostMessageA unchanged, and comes back left as it was
	CHECK(post(g_wnd, WM_MOUSEMOVE, 0, at) && g_postCalls == 1 && g_postHwnd == g_wnd && g_postMsg == WM_MOUSEMOVE && g_postWp == 0 && g_postLp == at);
	CHECK(UiMouse_PostedCount() == 1);
	Script(g_wnd, WM_MOUSEMOVE, 200, 150, 300, 350);   // pt = ClientToScreen(lParam): the full-screen look
	g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_NOREMOVE) && LParamPt(m).x == 200 && LParamPt(m).y == 150 && m.pt.x == 300 && m.pt.y == 350);
	CHECK(UiMouse_PostedCount() == 1);   // only looked at: the record stays
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 200 && LParamPt(m).y == 150 && m.pt.x == 300 && m.pt.y == 350);
	CHECK(UiMouse_PostedCount() == 0);
	CHECK(UiMouse_TakePostedLeft() == 2 && UiMouse_TakeScaled() == 0 && UiMouse_TakeSkipped() == 0);
	CHECK(LogHas("ui mouse scale: message 0x0200 left as it was: posted by the EXE at 200,150"));
	// input Windows made at the same position afterwards: mapped as before (the record was taken)
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 100 && LParamPt(m).y == 75 && m.pt.x == 200 && m.pt.y == 275);
	CHECK(UiMouse_TakeScaled() == 1 && UiMouse_TakePostedLeft() == 0);

	// the live sequence: the EXE re-posts what it read, every time; its position stays where it was
	LONG x = 200, y = 150;
	for (int i = 0; i < 6; ++i)
	{
		const LPARAM lp = MAKELPARAM((WORD)(short)x, (WORD)(short)y);
		post(g_wnd, WM_MOUSEMOVE, 0, lp);
		POINT s = { x, y }; ClientToScreen(g_wnd, &s);
		Script(g_wnd, WM_MOUSEMOVE, x, y, s.x, s.y); g_next.wParam = 0;
		CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE));
		x = LParamPt(m).x; y = LParamPt(m).y;   // what the game read: it re-posts that
	}
	CHECK(x == 200 && y == 150 && UiMouse_TakePostedLeft() == 6 && UiMouse_TakeScaled() == 0);

	// duplicates: each record answers one removal
	post(g_wnd, WM_MOUSEMOVE, 0, at); post(g_wnd, WM_MOUSEMOVE, 0, at);
	CHECK(UiMouse_PostedCount() == 2);
	Script(g_wnd, WM_MOUSEMOVE, 200, 150, 300, 350); g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 200);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 200);
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 100);
	CHECK(UiMouse_TakePostedLeft() == 2 && UiMouse_TakeScaled() == 1);

	// not recorded: another window, a message without a position, a failed post; wParam and message must match too
	post((HWND)(uintptr_t)0x1234, WM_MOUSEMOVE, 0, at);
	post(g_wnd, WM_KEYDOWN, 0, at);
	g_postResult = FALSE;
	CHECK(!post(g_wnd, WM_MOUSEMOVE, 0, at));
	g_postResult = TRUE;
	CHECK(UiMouse_PostedCount() == 0);
	post(g_wnd, WM_MOUSEMOVE, 0x1, at);   // MK_LBUTTON
	Script(g_wnd, WM_MOUSEMOVE, 200, 150, 300, 350); g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 100);   // another wParam: mapped
	Script(g_wnd, WM_LBUTTONDOWN, 200, 150, 300, 350); g_next.wParam = 0x1;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 100);   // another message: mapped
	CHECK(UiMouse_PostedCount() == 1);
	// a record older than kUiPostedMs is dropped (its message never came: the queue went with a window, say)
	g_fakeTick += kUiPostedMs + 1;
	Script(g_wnd, WM_MOUSEMOVE, 200, 150, 300, 350); g_next.wParam = 0x1;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 100 && UiMouse_PostedCount() == 0);
	// at most kUiPostedMax records: the oldest goes first
	for (int i = 0; i < kUiPostedMax + 3; ++i) post(g_wnd, WM_MOUSEMOVE, 0, MAKELPARAM(i, 7));
	CHECK(UiMouse_PostedCount() == kUiPostedMax);
	Script(g_wnd, WM_MOUSEMOVE, 0, 7, 100, 207); g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 0 && LParamPt(m).y == 3);   // record 0 dropped: mapped
	Script(g_wnd, WM_MOUSEMOVE, 3, 7, 103, 207); g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 3 && LParamPt(m).y == 7);   // record 3 kept: left
	// the mapping off: a posted message is not mapped anyway; its record still taken at removal
	UiMouse_Set(g_wnd, 400, 300, false);
	const LONG held = UiMouse_PostedCount();
	Script(g_wnd, WM_MOUSEMOVE, 4, 7, 104, 207); g_next.wParam = 0;
	CHECK(peek(&m, nullptr, 0, 0, PM_REMOVE) && LParamPt(m).x == 4 && UiMouse_PostedCount() == held - 1);
	UiMouse_TakeScaled(); UiMouse_TakeSkipped(); UiMouse_TakePostedLeft();

	// the loader notification: the post hook's module unloaded -> user32's PostMessageA
	void* fakeMod = (void*)0x7F000000;
	static void* s3 = (void*)0x7F000100;
	CHECK(UiMouse_InstallPost(&s3, why, sizeof(why)) && UiMouse_PostOrig() == (void*)0x7F000100);
	wchar_t nm[] = L"some.dll";
	UiLdrUnicodeString us = { (USHORT)(wcslen(nm) * 2), (USHORT)sizeof(nm), nm };
	UiLdrNotification d = { 0, &us, &us, fakeMod, 0x1000 };
	UiMouse_OnDll(2, &d, nullptr);
	CHECK(UiMouse_PostOrig() == (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PostMessageA"));
	// refusals
	void* empty = nullptr;
	CHECK(!UiMouse_InstallPost(nullptr, why, sizeof(why)) && strstr(why, "PostMessageA"));
	CHECK(!UiMouse_InstallPost(&empty, why, sizeof(why)) && empty == nullptr);
	UiMouse_SetTickForTest(nullptr);
	UiMouse_ResetForTest();
	CHECK(UiMouse_PostOrig() == nullptr && UiMouse_PostedCount() == 0);
	printf("ui_scale_test: posted: done\n");
}

// =========================================================================================================================
static void TestUnload(const wchar_t* scratch)
{
	wchar_t exe[MAX_PATH], dir[MAX_PATH], peerPath[MAX_PATH], gamePath[MAX_PATH];
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	wcscpy_s(dir, exe);
	*wcsrchr(dir, L'\\') = 0;
	_snwprintf_s(peerPath, _TRUNCATE, L"%s\\ui_peek_peer.dll", dir);
	CreateDirectoryW(scratch, nullptr);
	_snwprintf_s(gamePath, _TRUNCATE, L"%s\\CvGameCore_Expansion2.dll", scratch);
	CHECK(CopyFileW(peerPath, gamePath, FALSE));
	void* user32Peek = (void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "PeekMessageW");

	// the proxy's case: its thunk in the slot, the hook on top, the proxy unloaded at Exit to Main Menu
	UiMouse_ResetForTest();
	HMODULE peer = LoadLibraryW(peerPath);
	CHECK(peer != nullptr);
	if (!peer) return;
	typedef LONG (*PFN_Calls)();
	PFN_Calls calls = (PFN_Calls)GetProcAddress(peer, "PeerCalls");
	static void* slot;
	slot = (void*)GetProcAddress(peer, "PeerPeek");
	CHECK(slot && calls);
	if (!slot || !calls) { FreeLibrary(peer); return; }
	char why[256] = "";
	CHECK(UiMouse_Install(&slot, why, sizeof(why)) && slot == (void*)UiMouse_Peek);
	CHECK(UiMouse_Orig() == GetProcAddress(peer, "PeerPeek"));
	PFN_Peek peek = (PFN_Peek)slot;
	MSG m;
	PostMessageW(g_wnd, WM_USER + 1, 1, 2);
	CHECK(peek(&m, g_wnd, WM_USER + 1, WM_USER + 1, PM_REMOVE) && m.message == WM_USER + 1 && m.wParam == 1 && calls() == 1);
	CHECK(!UiMouse_TakeRechained());
	CHECK(FreeLibrary(peer));
	CHECK(GetModuleHandleW(L"ui_peek_peer.dll") == nullptr);   // really unloaded
	CHECK(UiMouse_TakeRechained() && !UiMouse_TakeRechained());
	CHECK(UiMouse_Orig() == user32Peek);
	CHECK(UiMouse_GameUnloads() == 0);   // not the game DLL's name
	// the EXE's next PeekMessageW through the slot: user32's, no call into the unloaded image
	PostMessageW(g_wnd, WM_USER + 2, 3, 4);
	CHECK(peek(&m, g_wnd, WM_USER + 2, WM_USER + 2, PM_REMOVE) && m.message == WM_USER + 2 && m.wParam == 3);
	CHECK(!peek(&m, g_wnd, WM_USER + 2, WM_USER + 2, PM_REMOVE));   // the queue empty: FALSE, as user32 says

	// the next proxy installs on top of the hook (chains to it); a module that is not the one called unloads: nothing
	HMODULE game = LoadLibraryW(gamePath);
	CHECK(game != nullptr);
	if (!game) return;
	CHECK(FreeLibrary(game));
	CHECK(UiMouse_GameUnloads() == 1 && !UiMouse_TakeRechained() && UiMouse_Orig() == user32Peek);
	// the game DLL as the module called: both counted
	game = LoadLibraryW(gamePath);
	slot = (void*)GetProcAddress(game, "PeerPeek");
	CHECK(UiMouse_Install(&slot, why, sizeof(why)) && UiMouse_Orig() == GetProcAddress(game, "PeerPeek"));
	CHECK(FreeLibrary(game));
	CHECK(UiMouse_GameUnloads() == 2 && UiMouse_TakeRechained() && UiMouse_Orig() == user32Peek);
	PostMessageW(g_wnd, WM_USER + 3, 5, 6);
	CHECK(peek(&m, g_wnd, WM_USER + 3, WM_USER + 3, PM_REMOVE) && m.wParam == 5);

	// the notification's other cases (called directly)
	UiMouse_ResetForTest();
	static void* s2 = (void*)FakePeek;
	CHECK(UiMouse_Install(&s2, why, sizeof(why)));
	wchar_t nm[] = L"cvgamecore_expansion2.DLL";
	UiLdrUnicodeString us = { (USHORT)(wcslen(nm) * 2), (USHORT)sizeof(nm), nm };
	UiLdrNotification d = { 0, &us, &us, (void*)0x7F000000, 0x1000 };
	UiMouse_OnDll(1, &d, nullptr);          // loaded: nothing
	CHECK(UiMouse_GameUnloads() == 0);
	UiMouse_OnDll(2, nullptr, nullptr);     // no data: nothing
	UiMouse_OnDll(2, &d, nullptr);          // the name in another case: a game unload; the hook's module not this one
	CHECK(UiMouse_GameUnloads() == 1 && !UiMouse_TakeRechained() && UiMouse_Orig() == (void*)FakePeek);
	wchar_t nm2[] = L"CvGameCore_Expansion2.dll.bak";
	UiLdrUnicodeString us2 = { (USHORT)(wcslen(nm2) * 2), (USHORT)sizeof(nm2), nm2 };
	UiLdrNotification d2 = { 0, &us2, &us2, (void*)0x7F000000, 0x1000 };
	UiMouse_OnDll(2, &d2, nullptr);
	CHECK(UiMouse_GameUnloads() == 1);
	UiLdrNotification d3 = { 0, nullptr, nullptr, (void*)((uintptr_t)FakePeek & ~(uintptr_t)0xFFF), 0x2000 };   // the module holding the hook's target
	UiMouse_OnDll(2, &d3, nullptr);
	CHECK(UiMouse_TakeRechained() && UiMouse_Orig() == user32Peek && UiMouse_GameUnloads() == 1);
	UiMouse_ResetForTest();
	DeleteFileW(gamePath);
	printf("ui_scale_test: unload: done\n");
}

// =========================================================================================================================
int wmain(int argc, wchar_t** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);   // a crash still leaves every line written
	if (argc < 2 || !argv[1][0] || argv[1][0] == L'-') { printf("usage: ui_scale_test.exe <scratch folder> [--expect-fail]\n"); return 2; }
	const bool expectFail = argc > 2 && !wcscmp(argv[2], L"--expect-fail");
	MSG q;
	while (PeekMessageW(&q, nullptr, 0, 0, PM_REMOVE)) {}   // (also this program's own PeekMessageW import, checked below)
	UiScaleEnv env = { Log, OwnFlag };
	UiScale_SetEnv(env);

	WNDCLASSW wc = {};
	wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"UiScaleTest";
	RegisterClassW(&wc);
	RECT r = { 0, 0, 800, 600 };
	AdjustWindowRectEx(&r, WS_POPUP, FALSE, WS_EX_TOOLWINDOW);
	g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"UiScaleTest", L"ui_scale_test", WS_POPUP, 100, 200, r.right - r.left, r.bottom - r.top,
	                        nullptr, nullptr, wc.hInstance, nullptr);   // never shown
	CHECK(g_wnd != nullptr);
	const D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &g_dev, nullptr, &g_ctx);
	CHECK(SUCCEEDED(hr) && g_dev && g_ctx);

	TestLayout();
	TestState();
	TestLoadScreen();
	TestClipMath();
	TestScan();
	if (g_dev) { TestObjects(); TestDraw(); TestContexts(); TestBias(); TestArtLinear(); }
	if (g_wnd) { TestMouse(); TestPosted(); TestUnload(argv[1]); }
	// the log's null case: no crash without a log
	UiScaleEnv quiet = {};
	UiScale_SetEnv(quiet);
	UiClip_ResetForTest();
	if (expectFail) CHECK(!"--expect-fail: this check must fail");

	if (g_ctx) g_ctx->Release();
	if (g_dev) g_dev->Release();
	if (g_wnd) DestroyWindow(g_wnd);
	if (g_fails) { printf("ui_scale_test: %d of %d checks FAILED\n", g_fails, g_checks); return 1; }
	printf("ui_scale_test: OK %d checks\n", g_checks);
	return 0;
}
