// proxy_uiscale.h - the interface size in force, published for the composite (research/05-graphics-composition/
// plan-ui-scale-option.md sections 3-5, stage 3). Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// VP64Options.ini [Interface] (options/: UIScaling, UIScale125 .. UIScale300, UIScale) says which interface sizes the
// player's install offers and which one is in use. The proxy reads the file once at its boot (ProxyOptions); this module
// takes the size in force from it (Vp64Opt::UIScaleInForce: UIScale when that size is offered, else off), logs one line
// and publishes it in the main section's UI scale block (shell_shared.h VPShellUiScale, its proxy half under seqlock
// seqP). The composite reads the block at every Present and writes its layout at that size (ui_scale.cpp; a non-zero
// ui_scale in shell_composite.ini wins, a developer override). The composite writes the game window's client size and
// the scale it applied into the block's other half.
//
// A size chosen in the game (the VP64UIScale Lua table, stage 4) goes through Choose: it must be an offered size (or 0,
// off) and fit the window (768 * size <= client height * 100; an unknown height, 0, fits: no composite report yet, and
// the composite never reports 0 for a minimised window); then the block is published again
// (the composite changes the layout at its next Present) and the choice is saved into the file with
// Vp64Opt::SetValueInFile for the next start. The file is never re-read during a game.
//
// The main section is opened by the VPSHELL_SECTION name (never created: the server makes it), at every OnUpdate until it
// opens and again when the name changes; the block is written when it changed or the section is new. Nothing of the EXE
// is read or written. The state is shared by the update thread and the Lua thread under one spin lock.
// Toolchain: clang-cl -m32, VC9 headers, C++03 (the proxy's).
#pragma once
#include <windows.h>
#include <stddef.h>
#include "shell_shared.h"
#include "vp64_options.h"

struct lua_State;

namespace ProxyUiScale
{
enum Result
{
	kOk = 0,
	kBadIndex = 1,     // not 0 .. Vp64Opt::kUIScaleSizes
	kNotOffered = 2,   // UIScaling = 0 or the size's line is 0: its art was not made at the install
	kTooTall = 3       // 768 * size > the window's client height * 100: the layout would be smaller than the game's 768 rows
};
const char* ResultText(int r);

// ---- the core: no Windows call but the interlocked ones (the offline tests drive it directly) ---------------------
struct Core
{
	VPShellUiScale block;   // the proxy half is what Write publishes (seqP is the writer's)
	int offered[Vp64Opt::kUIScaleSizes + 1];   // 1 for each offered index (index 0, off, is always 1)
};
// The size in force from the options; *line gets the start log's line (Vp64Opt::UIScaleInForce's text).
void Init(Core& c, const Vp64Opt::Options& o, DWORD pid, char* line, size_t cap);
// True when the size of index fits a client height (index 0 and height 0, unknown, always fit).
bool Fits(int index, uint32_t clientH);
// The checks of a size chosen in the game; on kOk the block's pct and index are set and changes counts one.
int Choose(Core& c, int index, uint32_t clientH);
// Task 31: one load screen closed (Events.LoadScreenClose, from UIScaleWatch.lua): the block's loadScreenCloses counts one.
// The composite holds a new game's layout at the full size until the count moves (the load screen laid itself out at the
// full size and is drawn so).
void CountLoadScreenClose(Core& c);
// Writes the proxy half (bytes 4 .. 31) under the seqlock; the composite's half is left as it is.
void Write(VPShellUiScale* dst, const VPShellUiScale& src);

// ---- the product -----------------------------------------------------------------------------------------------
typedef void (*LineFn)(const char* line);
// From proxy_update.cpp at every Update: the first call takes the size from the options and logs it; every call
// publishes the block when the section is open and the block changed or the section is new.
void OnUpdate(const Vp64Opt::Options& o, LineFn log);
// The size index in force (0 = off) and the offered mask (bit i - 1: index i offered); the client height the composite
// reported (0 = not known).
int Index();
uint32_t OfferedMask();
uint32_t ClientHeight();
// A size chosen in the game (stage 4): Choose, publish, then save UIScale = index into the options file. kOk with
// *saved false when the file could not be written (the size still changes now; *why says why). Task 32: with no shared
// section open (VPSHELL_SECTION unset or its section not there) nothing is published, so nothing changes now: kOk, saved
// as usual, and *why says it was not applied now. *why (may be NULL) gets one clause for a refusal, a failed save or a
// size not applied now; it is empty when the size changed now and was saved. Fits: a client height of 0 is unknown (the
// composite has not reported one yet; it keeps its last good size while the window is minimised) and fits.
int Set(const Vp64Opt::Options& o, int index, bool* saved, char* why, size_t cap);
// The options file's UIScale changed in the running game (proxy_live_sinks.cpp): Choose and publish as Set, nothing saved (the
// file has it). o = the start's options (the offered sizes). *text: one clause, what was done or why not. A Result.
int Live(const Vp64Opt::Options& o, int index, char* text, size_t cap);
// Task 31: the game closed a load screen (VP64UIScale.LoadScreenClosed): CountLoadScreenClose, publish. Returns the count.
unsigned long LoadScreenClosed(const Vp64Opt::Options& o);

// Task 33: from the proxy's unload (ProxyRt's DetachOnUnload, DLL_PROCESS_DETACH under the loader lock): the main
// section's view unmapped and its handle closed. The section's name changes per boot and each Exit to Main Menu unloads
// the proxy with the process alive, so without this each unload leaked a handle and a view, and kept that boot's
// section alive. Logs nothing. A later OnUpdate or Set opens the section again.
void Shutdown();

// From proxy_lua.cpp's RegisterScriptLibraries hook: sets the global table VP64UIScale (GetChoices, Get, Set, LoadScreenClosed;
// proxy_uiscale_lua.cpp) into L and boots as OnUpdate does. o must live as long as the proxy (ProxyOptions()).
void RegisterLua(lua_State* L, const Vp64Opt::Options& o, LineFn log);

// ---- for the offline tests; the product calls none of these ----------------------------------------------------
namespace Test
{
void UseBlock(VPShellUiScale* b);   // write here instead of the main section (NULL: back to the section)
void UseFile(const wchar_t* path);  // save here instead of the options file's path (NULL: back to it)
void Reset();                       // as before the first OnUpdate
long Writes();
bool SectionOpen();                 // the main section is mapped (Task 33)
}  // namespace Test
}  // namespace ProxyUiScale
