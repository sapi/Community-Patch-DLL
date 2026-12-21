// proxy_turnstatus.h - the EXE's ICvUserInterface1::PublishPlayerTurnStatus served on the EXE's main thread (ticket 5455,
// fork #73, known-crash-causes.md K71). Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Why: the EXE's PublishPlayerTurnStatus posts one record into the EXE's event queue C (the manager of the LocalMachine*
// events) with no lock: it reads the queue's flip counter, appends a zero-filled record to that half and then writes the
// record's header. The EXE's main thread pumps queue C every frame (it flips the halves and walks the other one, also
// with no lock). Vox Populi's DLL calls PublishPlayerTurnStatus from CvPlayer::setTurnActive (TURN_START and TURN_END of
// every player at each turn change), i.e. inside ICvGame1::Update on the game-core thread. When the main thread flips
// between the core thread's read of the counter and its header write, the walk reads a zero record (type 0, no handler:
// the main thread executes address 0) or a half that the append has reallocated. The race is the stock EXE's; the
// patch removes it (the project's rule: EXE bugs eliminated) without any EXE code byte (D228): a call that reaches the
// proxy on any thread other than the EXE's main thread (the ui channel's) is queued here and made on the main thread at
// the UI bridge's next frame hook, in the order the DLL made them. A call on the main thread is made at once, after the
// queued ones. Only the time of the record changes (at most one frame later); its content is the DLL's.
//
// Bounds (each case makes the call at once, as the stock EXE does, counted, one LOUD line the first time):
//   - the queue holds kCap calls (two per player per turn change: 128 at most with 64 players);
//   - the frame hook has not run for kSilentMs (no in-game frame: a load, the front end, the bridge not installed), so a
//     queued call would wait an unknown time.
// Toolchain: clang-cl -m32, VC9 headers, C++03 (the proxy's). Pure apart from a critical section and GetTickCount: the
// EXE's method is called through the function set by SetPublish (tests: a fake).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace ProxyTurnStatus
{
// Calls the EXE's method on the engine's UI object (the proxy: ICvUserInterface1::PublishPlayerTurnStatus).
typedef void (*PublishFn)(void* ui, int status, int player, const char* tag);

enum
{
	kCap = 1024,         // queued calls
	kTagCap = 64,        // the tag's characters kept, with the terminator (the EXE copies at most 63)
	kSilentMs = 10000    // the frame hook's silence after which calls are made at once
};

void SetPublish(PublishFn fn);

// One served call. onMainThread: the calling thread is the EXE's main thread (the ui channel's). Returns true when the
// call was queued (the caller makes nothing); false when the caller must make it now: then the queued calls have been made
// first when onMainThread. nowMs: GetTickCount() (tests pass their own).
bool Serve(bool onMainThread, void* ui, int status, int player, const char* tag, uint32_t nowMs);

// The UI bridge's frame hook (main thread): makes every queued call in order. nowMs as above.
void Flush(uint32_t nowMs);

// Drops every queued call (the DLL interface goes away: SetDLLIFace(NULL)); counted as dropped.
void Clear();

struct Stats
{
	uint32_t served;          // calls that reached Serve
	uint32_t direct;          // made at once on the main thread
	uint32_t queued;          // queued from another thread
	uint32_t made;            // queued calls made by Flush or by a main-thread call
	uint32_t overflow;        // made at once off the main thread: the queue was full
	uint32_t silent;          // made at once off the main thread: the frame hook was silent
	uint32_t dropped;         // dropped by Clear
	uint32_t maxQueued;       // the most calls queued at one time
	uint32_t maxWaitMs;       // the longest time a queued call waited
	uint32_t flushes;         // Flush calls that made at least one call
	uint32_t firstOffThread;  // the thread id of the first call off the main thread (0 = none yet)
};
Stats GetStats();
// "turn status: served N (direct N, queued N, made N, ...)".
void FormatStats(char* out, size_t cap);

// Tests only.
void ResetForTest();
}  // namespace ProxyTurnStatus
