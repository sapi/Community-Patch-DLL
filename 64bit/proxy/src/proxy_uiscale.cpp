// proxy_uiscale.cpp - the interface size in force, published for the composite (plan-ui-scale-option.md, stage 3).
// Hand-written. SPDX-License-Identifier: GPL-3.0-or-later
// What and why: proxy_uiscale.h. Toolchain: clang-cl -m32, VC9 headers, C++03.
#include "proxy_uiscale.h"
#include <stdio.h>
#include <string.h>

namespace ProxyUiScale
{
const char* ResultText(int r)
{
	switch (r)
	{
	case kOk: return "set";
	case kBadIndex: return "no such size";
	case kNotOffered: return "the size was not chosen at the install (its art was not made)";
	case kTooTall: return "the size does not fit the game window (the layout would be smaller than 768 rows)";
	}
	return "?";
}

// ---- the core -------------------------------------------------------------------------------------------------------
void Init(Core& c, const Vp64Opt::Options& o, DWORD pid, char* line, size_t cap)
{
	memset(&c, 0, sizeof(c));
	const int index = Vp64Opt::UIScaleInForce(o, line, cap);
	c.block.version = VPSHELL_UISCALE_VERSION;
	c.block.proxyPid = pid;
	c.block.index = (uint32_t)index;
	c.block.pct = (uint32_t)Vp64Opt::UIScalePercent(index);
	c.offered[0] = 1;
	for (int i = 1; i <= Vp64Opt::kUIScaleSizes; ++i)
	{
		c.offered[i] = Vp64Opt::UIScaleOffered(o, i) ? 1 : 0;
		if (c.offered[i]) c.block.offeredMask |= 1u << (i - 1);
	}
}

bool Fits(int index, uint32_t clientH)
{
	const int pct = Vp64Opt::UIScalePercent(index);
	return pct == 0 || clientH == 0 || 768u * (uint32_t)pct <= clientH * 100u;
}

int Choose(Core& c, int index, uint32_t clientH)
{
	if (index < 0 || index > Vp64Opt::kUIScaleSizes) return kBadIndex;
	if (!c.offered[index]) return kNotOffered;
	if (!Fits(index, clientH)) return kTooTall;
	c.block.index = (uint32_t)index;
	c.block.pct = (uint32_t)Vp64Opt::UIScalePercent(index);
	c.block.changes++;
	return kOk;
}

void CountLoadScreenClose(Core& c)
{
	c.block.loadScreenCloses++;
}

void Write(VPShellUiScale* dst, const VPShellUiScale& src)
{
	const size_t from = offsetof(VPShellUiScale, version), to = offsetof(VPShellUiScale, clientW);
	uint32_t s = dst->seqP;
	if (s & 1u) s++;   // one writer (under the lock): never odd here; a torn start (a crash mid-write) is repaired
	InterlockedExchange((volatile LONG*)&dst->seqP, (LONG)(s + 1u));
	MemoryBarrier();
	memcpy((char*)dst + from, (const char*)&src + from, to - from);
	MemoryBarrier();
	uint32_t e = s + 2u;
	if (e == 0) e = 2u;   // 0 reads as "never written"
	InterlockedExchange((volatile LONG*)&dst->seqP, (LONG)e);
}

// ---- the product ----------------------------------------------------------------------------------------------------
namespace
{
struct Globals
{
	volatile LONG lock;
	bool booted;
	bool dirty;            // the block changed since the last write
	Core core;
	HANDLE map;
	VPShellHeader* hdr;
	wchar_t name[256];
	VPShellUiScale* testBlock;
	const wchar_t* testFile;
	volatile LONG writes;
	volatile LONG openFails;
};
Globals g;

struct Lock
{
	Lock() { while (InterlockedCompareExchange(&g.lock, 1, 0) != 0) YieldProcessor(); }
	~Lock() { InterlockedExchange(&g.lock, 0); }
};

// The block to write: the test's, or the main section's (opened by name, again when the name changed); NULL: not open.
// *fresh: the section was (re)opened by this call.
VPShellUiScale* Target(bool* fresh)
{
	*fresh = false;
	if (g.testBlock) return g.testBlock;
	wchar_t name[256];
	const DWORD n = GetEnvironmentVariableW(L"VPSHELL_SECTION", name, 256);
	if (n == 0 || n >= 256) return NULL;
	if (g.hdr && wcscmp(name, g.name) == 0) return VPSHELL_UISCALE(g.hdr);
	if (g.hdr) UnmapViewOfFile(g.hdr);
	if (g.map) CloseHandle(g.map);
	g.hdr = NULL;
	g.map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
	if (!g.map)
	{
		InterlockedIncrement(&g.openFails);
		return NULL;
	}
	g.hdr = (VPShellHeader*)MapViewOfFile(g.map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, VPSHELL_SECTION_BYTES);
	if (!g.hdr)
	{
		CloseHandle(g.map);
		g.map = NULL;
		InterlockedIncrement(&g.openFails);
		return NULL;
	}
	wcscpy_s(g.name, 256, name);
	*fresh = true;
	return VPSHELL_UISCALE(g.hdr);
}

// Under the lock.
void Boot(const Vp64Opt::Options& o, LineFn log)
{
	if (g.booted) return;
	char line[256];
	Init(g.core, o, GetCurrentProcessId(), line, sizeof(line));
	g.booted = true;
	g.dirty = true;
	if (log)
	{
		char out[320];
		_snprintf_s(out, sizeof(out), _TRUNCATE, "ui scale: %s (offered mask 0x%X; published for the composite)", line,
		            g.core.block.offeredMask);
		log(out);
	}
}

// Under the lock. False when no block is open (VPSHELL_SECTION unset, or its section not there): nothing published, so
// no composite takes the size now.
bool Publish()
{
	bool fresh = false;
	VPShellUiScale* b = Target(&fresh);
	if (!b) return false;
	if (!(g.dirty || fresh)) return true;
	Write(b, g.core.block);
	g.dirty = false;
	InterlockedIncrement(&g.writes);
	return true;
}
}  // namespace

void OnUpdate(const Vp64Opt::Options& o, LineFn log)
{
	Lock l;
	Boot(o, log);
	Publish();
}

int Index()
{
	Lock l;
	return g.booted ? (int)g.core.block.index : 0;
}

uint32_t OfferedMask()
{
	Lock l;
	return g.booted ? g.core.block.offeredMask : 0u;
}

uint32_t ClientHeight()
{
	Lock l;
	bool fresh = false;
	const VPShellUiScale* b = Target(&fresh);
	return b ? b->clientH : 0u;
}

int Set(const Vp64Opt::Options& o, int index, bool* saved, char* why, size_t cap)
{
	if (saved) *saved = false;
	if (why && cap) why[0] = 0;
	int r;
	bool applied;
	{
		Lock l;
		Boot(o, NULL);
		bool fresh = false;
		const VPShellUiScale* b = Target(&fresh);
		r = Choose(g.core, index, b ? b->clientH : 0u);
		if (r != kOk)
		{
			if (why && cap) _snprintf_s(why, cap, _TRUNCATE, "%s", ResultText(r));
			return r;
		}
		g.dirty = true;
		applied = Publish();
	}
	// Task 32: no shared section open, so no composite takes the size now: it is only saved (it is in force at the next
	// start that runs with VP64's compositor)
	static const char kNotNow[] = "not applied now: the game runs without VP64's compositor (no shared section)";
	wchar_t path[1024];
	const wchar_t* file = g.testFile;
	if (!file)
	{
		if (Vp64Opt::DefaultPath(path, sizeof(path) / sizeof(path[0])) == Vp64Opt::kPathNone)
		{
			if (why && cap)
				_snprintf_s(why, cap, _TRUNCATE, "the options file has no path: not saved for the next start%s%s",
				            applied ? "" : "; ", applied ? "" : kNotNow);
			return kOk;
		}
		file = path;
	}
	unsigned long err = 0;
	const Vp64Opt::SetStatus st = Vp64Opt::SetValueInFile(file, Vp64Opt::kUIScale, index, &err);
	if (st == Vp64Opt::kSet)
	{
		if (saved) *saved = true;
		if (!applied && why && cap) _snprintf_s(why, cap, _TRUNCATE, "saved for the next start, but %s", kNotNow);
	}
	else if (why && cap)
		_snprintf_s(why, cap, _TRUNCATE, "the options file could not be %s (%s, error %lu): not saved for the next start%s%s",
		            st == Vp64Opt::kSetUnreadable ? "read" : "written",
		            st == Vp64Opt::kSetBadValue ? "bad value" : st == Vp64Opt::kSetUnreadable ? "unreadable" : "write failed",
		            err, applied ? "" : "; ", applied ? "" : kNotNow);
	return kOk;
}

int Live(const Vp64Opt::Options& o, int index, char* text, size_t cap)
{
	Lock l;
	Boot(o, NULL);
	const int pct = Vp64Opt::UIScalePercent(index);
	if (index == (int)g.core.block.index)
	{
		_snprintf_s(text, cap, _TRUNCATE, "the interface already has this size (%d %%)", pct ? pct : 100);
		return kOk;
	}
	bool fresh = false;
	const VPShellUiScale* b = Target(&fresh);
	const int r = Choose(g.core, index, b ? b->clientH : 0u);
	if (r != kOk)
	{
		_snprintf_s(text, cap, _TRUNCATE, "%s", ResultText(r));
		return r;
	}
	g.dirty = true;
	if (Publish()) _snprintf_s(text, cap, _TRUNCATE, "the interface is drawn at %d %% from now on", pct ? pct : 100);
	else _snprintf_s(text, cap, _TRUNCATE, "nothing is drawn differently now: the game runs without VP64's compositor");
	return kOk;
}

unsigned long LoadScreenClosed(const Vp64Opt::Options& o)
{
	Lock l;
	Boot(o, NULL);
	CountLoadScreenClose(g.core);
	g.dirty = true;
	Publish();
	return g.core.block.loadScreenCloses;
}

void Shutdown()
{
	Lock l;
	if (g.hdr) UnmapViewOfFile(g.hdr);
	if (g.map) CloseHandle(g.map);
	g.hdr = NULL;
	g.map = NULL;
	g.name[0] = 0;
}

namespace Test
{
void UseBlock(VPShellUiScale* b)
{
	Lock l;
	g.testBlock = b;
}
void UseFile(const wchar_t* path) { g.testFile = path; }
void Reset()
{
	Lock l;
	g.booted = false;
	g.dirty = false;
	memset(&g.core, 0, sizeof(g.core));
}
long Writes() { return g.writes; }
bool SectionOpen()
{
	Lock l;
	return g.hdr != NULL;
}
}  // namespace Test
}  // namespace ProxyUiScale
