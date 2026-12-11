// proxy_resync.h - Exe.CanScheduleResync / Exe.TryScheduleResync of VP 5.5 on the product route (ticket 5125). Written
// 2026-12-02 for this repository. SPDX-License-Identifier: GPL-3.0-or-later
//
// Origin (COMMON rule 13, decision D22): the behaviour is that of upstream's Exe table, VoxPopuliTeam/Vox-Populi (then
// LoneGazebo/Community-Patch-DLL, D378) pull request #13379 by vaderkos (GPL-3.0, like this repository), as carried in the fork's x64-vp55 a2627c8ac (read
// 2026-12-02):
//   CvGameCoreDLL_Expansion2/Exe/CvExe.cpp          -> Can (bin hooks, symbols, network game, host) and Try (writes 1 to
//                                                     the flag's byte, logs, sends TXT_KEY_VP_MP_WARNING_RESYNC_SCHEDULED
//                                                     to every player)
//   CvGameCoreDLL_Expansion2/Lua/CvLuaExe.cpp       -> "not_ui_thread" first (PushResultFromUIThread)
//   CvGameCoreDLL_Expansion2/Exe/CvExeAddresses.h   -> the signature of ResetNetMessageStatics_ClearWantForceResync and its
//                                                     EXE_CHECK (abs32 at +0x13 = Civ5NetMessage_s_wantForceResync)
// The flag's anchor VA in build 4390913 is VP 5.4.8's CvDllGame::InitExeStuff (DX11 0x02DD2F68). Only upstream's
// source and a byte scan of the EXE were read (D83). Only the EXE's .data is written (the one byte); no code byte is read beyond the pattern or
// written (D228).
//
// The proxy answers these two functions itself, in the EXE's process, as upstream's in-process DLL does (proxy_lua.cpp
// ReplaceExeTable): the DLL in server.exe cannot write the EXE's memory. Where the flag is comes from the build table
// (exebuild/symbols/proxy.tsv pxr_want_force_resync, pxr_netreset_clear_resync; local per-build tables, D202). Before the
// first answer the running image is checked once: a known build (PE stamp + SizeOfImage), both symbols carried, the
// clear site's bytes (the pattern below, whose R() operand ties the flag's address), and the flag's page committed and
// writable. Any failure answers "unsupported_exe" (upstream's answer for an EXE it cannot use) with one log line for the
// process. Header only, C++03 (the proxy's VC9 toolchain); the unit test rt_tests/resync_unit.cpp includes it with a
// fake image and a fake environment.
#pragma once
#include <windows.h>
#include <stdio.h>
#include "proxy_exe.h"

// The run-time guard (exe-build-table.md section 4; exebuild/patterns.txt lists this file, so tools/exebuild/gen_table.py
// checks the row on every build it generates). Upstream #13379's DX11 signature, then the flag's address as an operand:
// the clear "mov byte [s_wantForceResync], bl" whose abs32 is at +0x13.
#define VP_RESYNC_PATTERNS(X) \
	X(pxr_netreset_clear_resync, "ResetNetMessageStatics_ClearWantForceResync", "A1 ?? ?? ?? ?? 89 2D ?? ?? ?? ?? 89 1D ?? ?? ?? ?? 88 1D R(pxr_want_force_resync)")

namespace ProxyResync
{
// What the answer needs besides the image: the thread, the game, the network, the chat and the log.
class Env
{
public:
	virtual ~Env() {}
	virtual uintptr_t ImageBase() = 0;          // the EXE's module base (GetModuleHandle(NULL) in the product)
	virtual bool OffUiThread() = 0;             // true on a thread other than the EXE's main (UI) thread
	virtual bool NetworkMultiplayer() = 0;      // the DLL's CvPreGame::isNetworkMultiplayerGame()
	virtual bool IsHost() = 0;                  // the engine's ICvEngineUtility1::IsHost()
	virtual void SendScheduledChat() = 0;       // TXT_KEY_VP_MP_WARNING_RESYNC_SCHEDULED to every player
	virtual void Log(const char* line) = 0;
};

// The layout check of one image, done once per base.
struct Layout
{
	uintptr_t base;    // the image checked (0 = not checked yet)
	int build;         // its build, kVpExeBuildUnknown when none
	uintptr_t flag;    // the flag's address in the running image, 0 when the check failed
	char why[224];     // the failure, for the one log line
};

inline Layout& State()
{
	static Layout s = {0, kVpExeBuildUnknown, 0, {0}};
	return s;
}

// True if the byte at p is committed and writable without a fault.
inline bool WritableByte(uintptr_t p)
{
	MEMORY_BASIC_INFORMATION mi;
	if (p < 0x10000 || VirtualQuery((const void*)p, &mi, sizeof(mi)) != sizeof(mi)) return false;
	if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
	return (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0;
}

// Checks the image at base; fills l. Returns true when the flag may be written.
inline bool CheckImage(uintptr_t base, Layout& l)
{
	l.base = base;
	l.flag = 0;
	l.why[0] = 0;
	uint32_t stamp = 0, size = 0;
	l.build = ProxyExe::BuildOfImage(base, &stamp, &size);
	if (l.build == kVpExeBuildUnknown)
	{
		ProxyExe::UnknownBuild(l.why, sizeof(l.why), "", stamp, size);
		return false;
	}
	const int syms[2] = {VPX_pxr_want_force_resync, VPX_pxr_netreset_clear_resync};
	for (int i = 0; i < 2; ++i)
		if (!ProxyExe::Va(l.build, syms[i]))
		{
			ProxyExe::NotCarried(l.why, sizeof(l.why), "", l.build, syms[i]);
			return false;
		}
	struct Row
	{
		int sym;
		const char* name;
		const char* bytes;
	};
#define VP_RESYNC_ROW(sym, name, bytes) {VPX_##sym, name, bytes},
	static const Row kRows[] = {VP_RESYNC_PATTERNS(VP_RESYNC_ROW)};
#undef VP_RESYNC_ROW
	for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); ++i)
	{
		VpExePatternResult r;
		if (!ProxyExe::CheckPattern(l.build, base, kRows[i].sym, kRows[i].bytes, &r))
		{
			_snprintf_s(l.why, sizeof(l.why), _TRUNCATE, "the pattern %s does not match on %s (%s at %d)", kRows[i].name,
			            VpExeBuildLabel(l.build), r.reason, r.offset);
			return false;
		}
	}
	const uintptr_t flag = ProxyExe::Addr(l.build, VPX_pxr_want_force_resync, base);
	if (!WritableByte(flag))
	{
		_snprintf_s(l.why, sizeof(l.why), _TRUNCATE, "the flag's page (pxr_want_force_resync) is not committed writable "
		            "memory on %s", VpExeBuildLabel(l.build));
		return false;
	}
	l.flag = flag;
	return true;
}

// The checked layout of the running image (checked once per base; the failure logged once).
inline const Layout& Checked(Env& e)
{
	Layout& l = State();
	const uintptr_t base = e.ImageBase();
	if (l.base != base || base == 0)
	{
		if (!CheckImage(base, l))
		{
			char line[320];
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "resync: Exe.Can/TryScheduleResync answer unsupported_exe: %s (ticket 5125; nothing is written)",
			            l.why);
			e.Log(line);
		}
		else
		{
			char line[200];
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "resync: the force-resync flag is checked on %s (pattern OK, page writable; ticket 5125)",
			            VpExeBuildLabel(l.build));
			e.Log(line);
		}
	}
	return l;
}

// Exe.CanScheduleResync: NULL = ok, else upstream's reason name.
inline const char* Can(Env& e)
{
	if (e.OffUiThread()) return "not_ui_thread";
	if (!Checked(e).flag) return "unsupported_exe";
	if (!e.NetworkMultiplayer()) return "not_network_game";
	if (!e.IsHost()) return "not_host";
	return NULL;
}

// Exe.TryScheduleResync: the same refusals; on ok the flag's byte is set to 1 (the 3 bytes after it are not ours), one
// log line and the chat line to every player, as upstream's TryScheduleResync. A flag that holds neither 0 nor 1 is not
// the byte this code knows: "unavailable", nothing written.
inline const char* Try(Env& e)
{
	const char* why = Can(e);
	char line[200];
	if (why)
	{
		_snprintf_s(line, sizeof(line), _TRUNCATE, "resync: Exe.TryScheduleResync refused: %s", why);
		e.Log(line);
		return why;
	}
	volatile BYTE* p = reinterpret_cast<volatile BYTE*>(State().flag);
	const BYTE was = *p;
	if (was > 1)
	{
		_snprintf_s(line, sizeof(line), _TRUNCATE,
		            "resync: Exe.TryScheduleResync refused: unavailable (the flag holds %u, not 0 or 1; nothing written)",
		            (unsigned)was);
		e.Log(line);
		return "unavailable";
	}
	*p = 1;
	_snprintf_s(line, sizeof(line), _TRUNCATE,
	            "resync: Exe.TryScheduleResync: Civ5NetMessage::s_wantForceResync set (was %u) on %s; the host resyncs "
	            "the session at its next sync check (ticket 5125)", (unsigned)was, VpExeBuildLabel(State().build));
	e.Log(line);
	e.SendScheduledChat();
	return NULL;
}

namespace Test
{
// Forgets the checked image (the unit test checks several images in one process).
inline void Reset()
{
	Layout& l = State();
	l.base = 0;
	l.build = kVpExeBuildUnknown;
	l.flag = 0;
	l.why[0] = 0;
}
}  // namespace Test
}  // namespace ProxyResync
