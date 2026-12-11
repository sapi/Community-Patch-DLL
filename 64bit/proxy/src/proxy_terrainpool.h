// proxy_terrainpool.h - frees the EXE's startup terrain pool reserve before each game on the product route (ticket 5297;
// the first half of upstream VoxPopuliTeam/Vox-Populi pull request #13810). Written 2026-12-07 for this repository.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Written from the knowledge base's description (research/03-dll-engine-boundary/upstream-13810-terrain-memory.md
// sections 4 and 6, and section 8 "as built"), not from the pull request's code (D83). What the EXE does [C, read of
// build 4390913 for this ticket, research section 8]: at app start-up it calls the GridHeightmap object's reserve
// function with the block count of the largest supported map (MAX_SUPPORTED_MAP_X/Y, 152 x 96: 243,200 blocks of 16 x
// 16 texels); that function stores the count at +0x9C and grows each of the object's two block pools to it (+0x28 the
// height pool, 512-byte blocks; +0x68 the byte pool, 256-byte blocks; each { array, size, capacity }) with the pool's
// own resize function. 178.1 MiB stay allocated for the whole session, while a map uses 13 to 126 MiB of it. The grid
// set-up of each map build (GridHeightmap::Init, from CreateTerrain) empties the pools and grows a pool only when its
// capacity is below the map's block count. So a pool resized to 0 before a game is grown to exactly the map's blocks.
//
// What this file does: before the proxy forwards ICvGame1::Init (new game) and ICvGame1::Read (load) to the server,
// when [Memory] FreeTerrainReserve = 1, on the EXE's main thread: if both pools are empty (size 0, no block in use) and
// a pool has capacity, that pool is resized to 0 with the EXE's own resize function (the EXE frees its array). No code
// byte is written (D228): a call by address of the EXE's own function and reads of the object's fields. Before the first
// call the running image is checked once: a known build (PE stamp + SizeOfImage), the symbols carried (exebuild/symbols
// proxy.tsv tpr_*, shell.tsv cam_grid; local per-build tables, D202), and four patterns: the start-up site ties the
// object to the reserve function, the reserve function ties the pool offsets and the two resize functions, each resize
// function's bytes tie its block size, its allocator and its free, and its path for 0 (capacity 0, array freed and 0).
// Any failure (an unknown build, a pattern, a field out of its bounds) writes nothing and is logged once per session.
// After the map build (ICvGameContext1::SetGraphicsInitialized(true)) one usage line gives the capacity the build made.
//
// Header only, C++03 (the proxy's VC9 toolchain); the unit test rt_tests/terrainpool_unit.cpp includes it with a fake
// image and a fake environment. The glue is proxy_terrainpool.cpp.
#pragma once
#include <windows.h>
#include <stdio.h>
#include "proxy_exe.h"

// The run-time guard (exe-build-table.md section 4; exebuild/patterns.txt lists this file, so tools/exebuild/gen_table.py
// checks the rows on every build it generates). Bytes of build 4390913, read for ticket 5297 (research section 8).
//   tpr_startup_site: app start-up: mov ecx, <GridHeightmap>; call <reserve>
//   tpr_reserve:      the reserve function: count -> +0x9C; for the pools at +0x28 and +0x68: if capacity (+8) below the
//                     count, the pool's resize with the count; ret 4
//   tpr_resize16/8:   a pool's resize (thiscall, ret 4): size = min(size, n); n != 0: allocate n * 512 (n * 256) with the
//                     EXE's aligned allocator, copy, free the old array; n == 0: capacity 0, the array freed, array 0
#define VP_TERRAINPOOL_PATTERNS(X) \
	X(tpr_startup_site, "GridHeightmap reserve call at start-up", "B9 R(cam_grid) E8 C(tpr_reserve)") \
	X(tpr_reserve, "GridHeightmap reserve", "56 8B 74 24 08 57 8B F9 8D 4F 28 89 B7 9C 00 00 00 3B 71 08 76 06 56 E8 C(tpr_resize16) 3B 77 70 8D 4F 68 76 06 56 E8 C(tpr_resize8) 5F 5E C2 04 00") \
	X(tpr_resize16, "height pool resize", "53 55 56 8B F1 8B 6E 04 57 8B 7C 24 14 8B C5 3B EF 72 02 8B C7 33 DB 89 46 04 3B FB 76 5B 68 0A 01 00 00 6A 2B 6A 55 68 ?? ?? ?? ?? 8B C7 C1 E0 09 6A 04 50 E8 C(uid_malloc_aligned) 83 C4 18 89 7E 08 8B D8 85 C0 74 2A 8B 4E 04 8B 16 C1 E1 09 51 52 50 E8 ?? ?? ?? ?? 8B 06 83 C4 0C 50 89 7E 08 E8 C(uid_free_aligned) 83 C4 04 5F 89 1E 5E 5D 5B C2 04 00 5F 89 6E 04 5E 5D 5B C2 04 00 8B 06 50 89 5E 08 E8 C(uid_free_aligned) 83 C4 04 5F 89 1E") \
	X(tpr_resize8, "byte pool resize", "53 55 56 8B F1 8B 6E 04 57 8B 7C 24 14 8B C5 3B EF 72 02 8B C7 33 DB 89 46 04 3B FB 76 5B 68 0A 01 00 00 6A 2B 6A 55 68 ?? ?? ?? ?? 8B C7 C1 E0 08 6A 04 50 E8 C(uid_malloc_aligned) 83 C4 18 89 7E 08 8B D8 85 C0 74 2A 8B 4E 04 8B 16 C1 E1 08 51 52 50 E8 ?? ?? ?? ?? 8B 06 83 C4 0C 50 89 7E 08 E8 C(uid_free_aligned) 83 C4 04 5F 89 1E 5E 5D 5B C2 04 00 5F 89 6E 04 5E 5D 5B C2 04 00 8B 06 50 89 5E 08 E8 C(uid_free_aligned) 83 C4 04 5F 89 1E")

namespace ProxyTerrainPool
{
enum
{
	kPool16 = 0x28,         // the height pool { array, size, capacity } in the GridHeightmap object (tied by tpr_reserve)
	kPool8 = 0x68,          // the byte pool
	kInUse16 = 0x24,        // blocks in use of the height layer (the field's +0x18; set 0 by the grid set-up)
	kInUse8 = 0x64,         // blocks in use of the byte layer
	kReserveCount = 0x9C,   // the count the reserve function stored (tied by tpr_reserve)
	kBlock16 = 512,         // bytes per height block (shl 9 in tpr_resize16)
	kBlock8 = 256,          // bytes per byte block (shl 8 in tpr_resize8)
	kMaxBlocks = 0x1000000  // a capacity above this is not the field this code knows (16.7 M blocks, 12 GiB)
};

// One pool as read from the object.
struct Pool
{
	uint32_t array, size, cap, inUse;
};

// The process's memory at one moment (for the log lines: the measured effect of a free).
struct Mem
{
	bool ok;
	uint64_t privateBytes;   // the commit charge (PrivateUsage)
	uint64_t freeBytes;      // free address space in the process's whole user range
	uint64_t largestFree;    // its largest free block
};

// What the feature needs besides the image: the thread, the EXE's resize, the memory counters and the log.
class Env
{
public:
	virtual ~Env() {}
	virtual uintptr_t ImageBase() = 0;                               // GetModuleHandle(NULL) in the product
	virtual bool OnMainThread() = 0;                                 // the EXE's main (UI) thread
	virtual unsigned long ThreadId() = 0;                            // for the log line
	virtual void Resize(uintptr_t fn, uintptr_t pool, uint32_t n) = 0;  // the EXE's pool resize: thiscall (pool, n)
	virtual void Memory(Mem& m) = 0;                                 // m.ok false when not available
	virtual void Log(const char* line) = 0;
};

inline double MiB(uint64_t bytes) { return (double)bytes / (1024.0 * 1024.0); }
inline double MiBDiff(uint64_t a, uint64_t b) { return a >= b ? MiB(a - b) : -MiB(b - a); }

// " (private bytes a -> b MiB, -d; free address space a -> b MiB, largest free block a -> b MiB)" or "".
inline void MemText(char* buf, size_t cap, const Mem& a, const Mem& b)
{
	if (!a.ok || !b.ok)
	{
		buf[0] = 0;
		return;
	}
	_snprintf_s(buf, cap, _TRUNCATE, "; private bytes %.1f -> %.1f MiB (%+.1f), free address space %.1f -> %.1f MiB "
	            "(%+.1f), largest free block %.1f -> %.1f MiB", MiB(a.privateBytes), MiB(b.privateBytes),
	            MiBDiff(b.privateBytes, a.privateBytes), MiB(a.freeBytes), MiB(b.freeBytes),
	            MiBDiff(b.freeBytes, a.freeBytes), MiB(a.largestFree), MiB(b.largestFree));
}

inline uint32_t Max3(uint32_t a, uint32_t b, uint32_t c)
{
	const uint32_t m = a > b ? a : b;
	return m > c ? m : c;
}

// The checked image (checked once per base) and the session's counters.
struct State
{
	uintptr_t base;         // the image checked (0 = not yet)
	int build;              // its build, kVpExeBuildUnknown when none
	uintptr_t grid;         // the GridHeightmap object in the running image, 0 when the check failed
	uintptr_t fn16, fn8;    // the two resize functions in the running image
	char why[224];          // the check's failure, for the one log line
	bool off;               // a failure after the check (a resize that did not empty its pool): off for the session
	bool loggedOption;      // the option-off line was written
	bool loggedThread;      // the not-main-thread line was written
	bool loggedBusy;        // the non-empty-pool line was written
	bool loggedLayout;      // the field-bounds line was written
	bool pendingUsage;      // a game started with the feature checked; the usage line waits for the map build
	uint64_t freedBytes;    // of the last free (for the usage line), 0 when that game's start freed nothing
	const char* lastWhy;    // NULL: the last game's start freed the reserve; else why not ("busy", "empty")
	Mem memBefore;          // the process's memory right before the game start's check (for the usage line)
	uint32_t stock16, stock8; // blocks each pool would hold without the feature: the EXE only grows a pool, so the
	                          // larger of the start-up reserve count and every capacity seen this session
	int frees, busy, empty; // counts (status)
};

inline State& St()
{
	static State s;
	return s;
}

// Reads one pool and its layer's in-use count; false when the fields are not readable.
inline bool ReadPool(uintptr_t grid, uint32_t at, uint32_t inUseAt, Pool& p)
{
	if (!ProxyExe::Readable(grid + at, 12) || !ProxyExe::Readable(grid + inUseAt, 4)) return false;
	memcpy(&p.array, (const void*)(grid + at), 4);
	memcpy(&p.size, (const void*)(grid + at + 4), 4);
	memcpy(&p.cap, (const void*)(grid + at + 8), 4);
	memcpy(&p.inUse, (const void*)(grid + inUseAt), 4);
	return true;
}

// Checks the image at base; fills s. Returns true when the feature may run.
inline bool CheckImage(uintptr_t base, State& s)
{
	s.base = base;
	s.grid = s.fn16 = s.fn8 = 0;
	s.why[0] = 0;
	uint32_t stamp = 0, size = 0;
	s.build = ProxyExe::BuildOfImage(base, &stamp, &size);
	if (s.build == kVpExeBuildUnknown)
	{
		ProxyExe::UnknownBuild(s.why, sizeof(s.why), "", stamp, size);
		return false;
	}
	const int syms[] = {VPX_cam_grid, VPX_tpr_startup_site, VPX_tpr_reserve, VPX_tpr_resize16, VPX_tpr_resize8,
	                    VPX_uid_malloc_aligned, VPX_uid_free_aligned};
	for (size_t i = 0; i < sizeof(syms) / sizeof(syms[0]); ++i)
		if (!ProxyExe::Va(s.build, syms[i]))
		{
			ProxyExe::NotCarried(s.why, sizeof(s.why), "", s.build, syms[i]);
			return false;
		}
	struct Row
	{
		int sym;
		const char* name;
		const char* bytes;
	};
#define VP_TERRAINPOOL_ROW(sym, name, bytes) {VPX_##sym, name, bytes},
	static const Row kRows[] = {VP_TERRAINPOOL_PATTERNS(VP_TERRAINPOOL_ROW)};
#undef VP_TERRAINPOOL_ROW
	for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); ++i)
	{
		VpExePatternResult r;
		if (!ProxyExe::CheckPattern(s.build, base, kRows[i].sym, kRows[i].bytes, &r))
		{
			_snprintf_s(s.why, sizeof(s.why), _TRUNCATE, "the pattern %s does not match on %s (%s at %d)", kRows[i].name,
			            VpExeBuildLabel(s.build), r.reason, r.offset);
			return false;
		}
	}
	const uintptr_t grid = ProxyExe::Addr(s.build, VPX_cam_grid, base);
	if (!ProxyExe::Readable(grid, kReserveCount + 4))
	{
		_snprintf_s(s.why, sizeof(s.why), _TRUNCATE, "the GridHeightmap object (cam_grid) is not readable on %s",
		            VpExeBuildLabel(s.build));
		return false;
	}
	s.grid = grid;
	s.fn16 = ProxyExe::Addr(s.build, VPX_tpr_resize16, base);
	s.fn8 = ProxyExe::Addr(s.build, VPX_tpr_resize8, base);
	return true;
}

// The checked image of the running process (checked once per base; a failure logged once).
inline const State& Checked(Env& e)
{
	State& s = St();
	const uintptr_t base = e.ImageBase();
	if (s.base != base || base == 0)
	{
		char line[320];
		if (!CheckImage(base, s))
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "terrainpool: off: %s (ticket 5297; nothing is written, the EXE keeps its terrain reserve)", s.why);
		else
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "terrainpool: the EXE's terrain pools are checked on %s (4 patterns OK; ticket 5297)",
			            VpExeBuildLabel(s.build));
		e.Log(line);
	}
	return s;
}

// The free before a game. on: [Memory] FreeTerrainReserve; trigger: "ICvGame1::Init" or "ICvGame1::Read". Returns NULL
// when a pool was freed, else the reason nothing was written: "option_off", "not_ui_thread", "unsupported_exe",
// "off" (failed earlier this session), "layout" (a field out of its bounds), "busy" (a pool holds blocks: the last
// game's map is still built), "empty" (no capacity left to free: freed before and no map built since), "failed" (a
// resize did not leave its pool empty; off for the session).
inline const char* BeforeGame(Env& e, bool on, const char* trigger)
{
	State& s = St();
	char line[640];
	if (!on)
	{
		if (!s.loggedOption)
		{
			s.loggedOption = true;
			_snprintf_s(line, sizeof(line), _TRUNCATE, "terrainpool: off ([Memory] FreeTerrainReserve = 0): the EXE keeps "
			            "its terrain reserve (ticket 5297)");
			e.Log(line);
		}
		return "option_off";
	}
	if (!e.OnMainThread())
	{
		if (!s.loggedThread)
		{
			s.loggedThread = true;
			_snprintf_s(line, sizeof(line), _TRUNCATE, "terrainpool: %s arrived on thread %lu, not the EXE's main thread: "
			            "nothing is written (logged once per session; ticket 5297)", trigger, e.ThreadId());
			e.Log(line);
		}
		return "not_ui_thread";
	}
	if (!Checked(e).grid) return "unsupported_exe";
	if (s.off) return "off";
	Pool p16, p8;
	uint32_t reserve = 0;
	const bool readable = ReadPool(s.grid, kPool16, kInUse16, p16) && ReadPool(s.grid, kPool8, kInUse8, p8);
	if (readable) memcpy(&reserve, (const void*)(s.grid + kReserveCount), 4);
	const bool bounds = readable && p16.size <= p16.cap && p8.size <= p8.cap && p16.cap <= kMaxBlocks &&
	                    p8.cap <= kMaxBlocks && (p16.cap == 0 || p16.array != 0) && (p8.cap == 0 || p8.array != 0);
	if (!bounds)
	{
		if (!s.loggedLayout)
		{
			s.loggedLayout = true;
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "terrainpool: %s: the pools are not as this code knows them (height %u/%u blocks at 0x%08X, byte "
			            "%u/%u at 0x%08X%s): nothing is written (logged once per session; ticket 5297)", trigger,
			            p16.size, p16.cap, p16.array, p8.size, p8.cap, p8.array, readable ? "" : ", unreadable");
			e.Log(line);
		}
		return "layout";
	}
	if (reserve <= kMaxBlocks)
	{
		s.stock16 = Max3(s.stock16, reserve, p16.cap);
		s.stock8 = Max3(s.stock8, reserve, p8.cap);
	}
	if (p16.size || p8.size || p16.inUse || p8.inUse)
	{
		++s.busy;
		s.pendingUsage = true;
		s.freedBytes = 0;
		s.lastWhy = "busy";
		if (!s.loggedBusy)
		{
			s.loggedBusy = true;
			_snprintf_s(line, sizeof(line), _TRUNCATE,
			            "terrainpool: %s: the pools hold the last map's blocks (height %u in use %u, byte %u in use %u): "
			            "nothing is freed, the map build reuses them (logged once per session; ticket 5297)", trigger,
			            p16.size, p16.inUse, p8.size, p8.inUse);
			e.Log(line);
		}
		return "busy";
	}
	if (!p16.cap && !p8.cap)
	{
		++s.empty;
		if (!s.pendingUsage)
		{
			s.pendingUsage = true;
			s.freedBytes = 0;
			s.lastWhy = "empty";
		}
		return "empty";
	}
	const uint64_t bytes = (uint64_t)p16.cap * kBlock16 + (uint64_t)p8.cap * kBlock8;
	Mem m0, m1;
	e.Memory(m0);
	if (p16.cap) e.Resize(s.fn16, s.grid + kPool16, 0);
	Pool a16 = p16, a8 = p8;
	bool ok = ReadPool(s.grid, kPool16, kInUse16, a16) && a16.array == 0 && a16.size == 0 && a16.cap == 0;
	if (ok && p8.cap)
	{
		e.Resize(s.fn8, s.grid + kPool8, 0);
		ok = ReadPool(s.grid, kPool8, kInUse8, a8) && a8.array == 0 && a8.size == 0 && a8.cap == 0;
	}
	else if (ok)
		ok = ReadPool(s.grid, kPool8, kInUse8, a8);
	if (!ok)
	{
		s.off = true;
		_snprintf_s(line, sizeof(line), _TRUNCATE,
		            "terrainpool: FAILED: %s: a resize to 0 did not empty its pool (height now 0x%08X %u/%u, byte now "
		            "0x%08X %u/%u): off for this session (ticket 5297)", trigger, a16.array, a16.size, a16.cap,
		            a8.array, a8.size, a8.cap);
		e.Log(line);
		return "failed";
	}
	e.Memory(m1);
	++s.frees;
	s.pendingUsage = true;
	s.freedBytes = bytes;
	s.lastWhy = NULL;
	s.memBefore = m0;
	char mem[240];
	MemText(mem, sizeof(mem), m0, m1);
	_snprintf_s(line, sizeof(line), _TRUNCATE,
	            "terrainpool: freed before %s: height %u + byte %u blocks, %.1f MiB (the start-up reserve count %u; "
	            "free %d of this session; ticket 5297)%s", trigger, p16.cap, p8.cap, MiB(bytes), reserve, s.frees, mem);
	e.Log(line);
	return NULL;
}

// After the map build (SetGraphicsInitialized(true)): one usage line per free, the capacity the build made. Reads only.
inline void AfterMapBuild(Env& e)
{
	State& s = St();
	if (!s.pendingUsage || !s.grid) return;
	s.pendingUsage = false;
	Pool p16, p8;
	char line[640];
	if (!ReadPool(s.grid, kPool16, kInUse16, p16) || !ReadPool(s.grid, kPool8, kInUse8, p8))
	{
		e.Log("terrainpool: usage: the pools are not readable after the map build (ticket 5297)");
		return;
	}
	const uint64_t made = (uint64_t)p16.cap * kBlock16 + (uint64_t)p8.cap * kBlock8;
	s.stock16 = Max3(s.stock16, p16.cap, 0);
	s.stock8 = Max3(s.stock8, p8.cap, 0);
	const uint64_t stock = (uint64_t)s.stock16 * kBlock16 + (uint64_t)s.stock8 * kBlock8;
	if (s.lastWhy)
		_snprintf_s(line, sizeof(line), _TRUNCATE,
		            "terrainpool: usage: the map build made height %u/%u + byte %u/%u blocks (size/capacity), %.1f MiB; "
		            "nothing was freed before it (%s; ticket 5297)", p16.size, p16.cap, p8.size, p8.cap, MiB(made),
		            s.lastWhy);
	else
	{
		Mem m2;
		e.Memory(m2);
		char mem[240];
		MemText(mem, sizeof(mem), s.memBefore, m2);
		_snprintf_s(line, sizeof(line), _TRUNCATE,
		            "terrainpool: usage: the map build made height %u/%u + byte %u/%u blocks (size/capacity), %.1f MiB; "
		            "%.1f MiB freed before it; without the free the pools would hold %.1f MiB (the start-up reserve or "
		            "the session's largest map), so the EXE holds %.1f MiB less (ticket 5297; since the free, whole "
		            "process:%s)", p16.size, p16.cap, p8.size, p8.cap, MiB(made), MiB(s.freedBytes), MiB(stock),
		            stock > made ? MiB(stock - made) : 0.0, mem[0] ? mem + 1 : " no counters");
	}
	e.Log(line);
}

namespace Test
{
// Forgets the checked image and the session (the unit test runs several sessions in one process).
inline void Reset()
{
	memset(&St(), 0, sizeof(State));
	St().build = kVpExeBuildUnknown;
}
}  // namespace Test
}  // namespace ProxyTerrainPool
