// miles_guard_test.cpp - offline test of proxy/src/proxy_miles_guard.cpp (ticket 5352, fork #66, K67).
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   miles_guard_test.exe [--asi <the install's miles\win32\mssogg.asi>] [--ogg <an .ogg music file of the install>]
//                        [--expect-fail] [-v]
//
// Part A (always; ASan-clean): the guard on a synthetic 32-bit image built in this process's memory (DOS and NT
//   headers, an import directory with mss32.dll!_AIL_mem_alloc_lock@4 and others): the slot found by name, installed,
//   the wrapper's zero fill and failure count, the LOUD line, the slot given back (and left alone when another hook
//   wrote over it), the refusals (no module, no such import, a broken import directory).
// Part B (with --asi; the proxy's toolchain only: it runs the game's own plug-in, read from the player's install at run
//   time, nothing of it in this repository, D83): the plug-in is mapped without its imports resolved, its imports are
//   bound by hand (mss32.dll's to this program's stand-ins: a dirty allocator whose blocks start with the word 8, as the
//   player's heap block did; the RIB registration that hands over the plug-in's ASI functions), and ASI_stream_open is
//   called with a fetch that returns nothing:
//     B1 (fail first, without the guard): the open faults with the player's signature: an access violation reading
//        0x000000DC inside the plug-in (at +0x6575 when the file is the known one, SHA-256 a648539f...);
//     B2 the same with the 64 KiB buffer's allocation failing (the out-of-memory route);
//     B3 with the guard installed on the plug-in's import slot: both opens return 0 without a fault, and every block
//        the plug-in allocated was freed;
//     B4 (with --ogg) a real music file opens, decodes and closes with the guard on (the cleared blocks do not change
//        a good stream).
// --expect-fail inverts one check (the program's own failure path: exit 1, one FAIL line, the summary one short).
#include "proxy_miles_guard.h"
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

namespace ProxyRtInt
{
std::vector<std::string> g_lines;
void Log(const char* fmt, ...)
{
	char buf[2048];
	va_list ap;
	va_start(ap, fmt);
	_vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
	va_end(ap);
	g_lines.push_back(buf);
}
}  // namespace ProxyRtInt

namespace
{
int g_checks = 0, g_passed = 0;
bool g_verbose = false, g_expectFail = false, g_inverted = false;

void Check(bool ok, const char* name, const char* detail = "")
{
	if (g_expectFail && !g_inverted)
	{
		ok = !ok;
		g_inverted = true;
	}
	++g_checks;
	if (ok) ++g_passed;
	if (!ok || g_verbose) printf("%s %s%s%s\n", ok ? "ok  " : "FAIL line:", name, detail[0] ? "  " : "", detail);
}

bool AnyLine(const char* needle)
{
	for (size_t i = 0; i < ProxyRtInt::g_lines.size(); ++i)
		if (strstr(ProxyRtInt::g_lines[i].c_str(), needle)) return true;
	return false;
}

// ============================================================================================ stand-in allocators
LONG g_allocCount = 0, g_freeCount = 0;
DWORD g_failBytes = 0;   // an allocation of exactly this many bytes returns NULL (0 = none fails)
bool g_failAll = false;

void* WINAPI DirtyAlloc(DWORD bytes)
{
	if (g_failAll || (g_failBytes && bytes == g_failBytes)) return NULL;
	DWORD* p = static_cast<DWORD*>(malloc(bytes + 4));
	if (!p) return NULL;
	for (DWORD i = 0; i < (bytes + 4) / 4; ++i) p[i] = 8;  // the player's word: a stale heap block's first dword
	++g_allocCount;
	return p;
}

void WINAPI StandInFree(void* p)
{
	if (p)
	{
		++g_freeCount;
		free(p);
	}
}

void* WINAPI OtherHook(DWORD) { return NULL; }

DWORD g_fakeNow = 0;
DWORD WINAPI FakeTick() { return g_fakeNow; }

// ============================================================================================ part A: synthetic image
struct Synth
{
	BYTE* base;
	DWORD* allocSlot;
	DWORD* otherSlot;
};

// A 32-bit image in committed memory: headers, then at 0x1000 the import directory (mss32.dll: _AIL_MMX_available@0,
// _AIL_mem_alloc_lock@4; USER32.dll: GetCursorPos), the name table, the address table (bound to the stand-ins).
Synth MakeSynth(const char* dllName, bool brokenDir)
{
	Synth s = {NULL, NULL, NULL};
	const DWORD size = 0x3000;
	s.base = static_cast<BYTE*>(VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	if (!s.base) return s;
	IMAGE_DOS_HEADER* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(s.base);
	dos->e_magic = IMAGE_DOS_SIGNATURE;
	dos->e_lfanew = 0x80;
	IMAGE_NT_HEADERS32* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(s.base + 0x80);
	nt->Signature = IMAGE_NT_SIGNATURE;
	nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
	nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
	nt->OptionalHeader.SizeOfImage = size;
	nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
	IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	dir.VirtualAddress = brokenDir ? 0x5000 : 0x1000;  // broken: past the image's end
	dir.Size = 3 * sizeof(IMAGE_IMPORT_DESCRIPTOR);
	IMAGE_IMPORT_DESCRIPTOR* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(s.base + 0x1000);
	// strings at 0x1800
	strcpy_s(reinterpret_cast<char*>(s.base + 0x1800), 32, "USER32.dll");
	strcpy_s(reinterpret_cast<char*>(s.base + 0x1820), 32, dllName);
	// hint/name entries
	strcpy_s(reinterpret_cast<char*>(s.base + 0x1842), 32, "GetCursorPos");
	strcpy_s(reinterpret_cast<char*>(s.base + 0x1862), 32, "_AIL_MMX_available@0");
	strcpy_s(reinterpret_cast<char*>(s.base + 0x1882), 32, "_AIL_mem_alloc_lock@4");
	// USER32: lookup 0x1100, address 0x1200
	imp[0].OriginalFirstThunk = 0x1100;
	imp[0].Name = 0x1800;
	imp[0].FirstThunk = 0x1200;
	reinterpret_cast<DWORD*>(s.base + 0x1100)[0] = 0x1840;
	reinterpret_cast<DWORD*>(s.base + 0x1200)[0] = reinterpret_cast<DWORD>(&OtherHook);
	// mss32: lookup 0x1110 (an ordinal first), address 0x1210
	imp[1].OriginalFirstThunk = 0x1110;
	imp[1].Name = 0x1820;
	imp[1].FirstThunk = 0x1210;
	DWORD* look = reinterpret_cast<DWORD*>(s.base + 0x1110);
	DWORD* iat = reinterpret_cast<DWORD*>(s.base + 0x1210);
	look[0] = IMAGE_ORDINAL_FLAG32 | 7;
	iat[0] = reinterpret_cast<DWORD>(&OtherHook);
	look[1] = 0x1860;
	iat[1] = reinterpret_cast<DWORD>(&OtherHook);
	look[2] = 0x1880;
	iat[2] = reinterpret_cast<DWORD>(&DirtyAlloc);
	s.otherSlot = &iat[1];
	s.allocSlot = &iat[2];
	return s;
}

void PartA()
{
	using namespace ProxyMilesGuard;
	Synth s = MakeSynth("mss32.dll", false);
	Check(s.base != NULL, "A: synthetic image made");
	if (!s.base) return;
	const DWORD base = reinterpret_cast<DWORD>(s.base);
	Check(FindImportSlot(base, "mss32.dll", "_AIL_mem_alloc_lock@4") == s.allocSlot, "A1: the allocator slot found by name");
	Check(FindImportSlot(base, "MSS32.DLL", "_AIL_mem_alloc_lock@4") == s.allocSlot, "A1: the DLL's name compared without case");
	Check(FindImportSlot(base, "mss32.dll", "_AIL_MMX_available@0") == s.otherSlot, "A1: another import of the DLL found");
	Check(FindImportSlot(base, "mss32.dll", "_AIL_mem_alloc_lock") == NULL, "A1: a name that only starts the same: not found");
	Check(FindImportSlot(base, "mss32.dl", "_AIL_mem_alloc_lock@4") == NULL, "A1: a DLL name that only starts the same: not found");
	Check(FindImportSlot(base, "USER32.dll", "_AIL_mem_alloc_lock@4") == NULL, "A1: the name under another DLL: not found");

	// A2: installed; the wrapper clears, counts, and the slot holds it
	Test::Reset();
	ProxyRtInt::g_lines.clear();
	const char* why = Test::InstallOn(reinterpret_cast<HMODULE>(s.base));
	Check(why == NULL && Test::Installed(), "A2: installed on the synthetic image", why ? why : "");
	Check(*s.allocSlot == reinterpret_cast<DWORD>(Test::Wrapper()), "A2: the slot holds the wrapper");
	Check(*s.otherSlot == reinterpret_cast<DWORD>(&OtherHook), "A2: no other slot written");
	Check(AnyLine("miles guard: active") && AnyLine("address space at boot: committed"), "A2: the install line with the address space");
	typedef void*(WINAPI * AllocFn)(DWORD);
	AllocFn call = reinterpret_cast<AllocFn>(*s.allocSlot);
	BYTE* blk = static_cast<BYTE*>(call(0x34));
	bool zero = blk != NULL;
	for (int i = 0; blk && i < 0x34; ++i) zero = zero && blk[i] == 0;
	Check(zero, "A2: a block from the wrapper is all zeros (the stand-in filled it with 8s)");
	Check(blk && blk[0x34] == 8, "A2: nothing past the requested size is written");
	StandInFree(blk);
	Check(Test::Allocations() == 1 && Test::Failed() == 0 && Test::Inside() == 0, "A2: counters 1 / 0 / 0");

	// A3: a failed allocation: NULL through, counted, LOUD with the address space; only kLoudFailures lines
	g_failBytes = 0x10000;
	ProxyRtInt::g_lines.clear();
	void* none = call(0x10000);
	Check(none == NULL && Test::Failed() == 1, "A3: a failed allocation returns NULL and is counted");
	Check(AnyLine("LOUD: miles guard: an allocation of 65536 bytes by mssogg.asi failed (failure 1)") &&
	          AnyLine("largest free block"),
	      "A3: the LOUD line names the size and the address space",
	      ProxyRtInt::g_lines.empty() ? "" : ProxyRtInt::g_lines.back().c_str());
	for (int i = 0; i < 5; ++i) call(0x10000);
	size_t loud = 0;
	for (size_t i = 0; i < ProxyRtInt::g_lines.size(); ++i)
		if (strstr(ProxyRtInt::g_lines[i].c_str(), "LOUD: miles guard: an allocation")) ++loud;
	Check(loud == static_cast<size_t>(kLoudFailures) && Test::Failed() == 6, "A3: 6 failures, 3 LOUD lines");
	g_failBytes = 0;
	char line[600];
	StatusLine(line, sizeof(line));
	Check(strstr(line, "allocations 7 (failed 6, the last failed one 65536 bytes)") != NULL, "A3: the status line", line);

	// A4: a second install does nothing
	ProxyRtInt::g_lines.clear();
	Check(Test::InstallOn(reinterpret_cast<HMODULE>(s.base)) == NULL && ProxyRtInt::g_lines.empty(), "A4: a second install: no change, no line");

	// A5: given back
	char un[600];
	Check(OnUnload(un, sizeof(un)) && *s.allocSlot == reinterpret_cast<DWORD>(&DirtyAlloc), "A5: OnUnload gives the slot back", un);
	Check(strstr(un, "the import slot given back") != NULL, "A5: the detach line");
	Check(!OnUnload(un, sizeof(un)) && un[0] == 0, "A5: a second OnUnload: nothing");

	// A6: another hook on top of the wrapper is left alone
	Test::Reset();
	Test::InstallOn(reinterpret_cast<HMODULE>(s.base));
	*s.allocSlot = reinterpret_cast<DWORD>(&OtherHook);
	Test::Reset();
	Check(*s.allocSlot == reinterpret_cast<DWORD>(&OtherHook), "A6: a hook written over the wrapper is left in place");
	*s.allocSlot = reinterpret_cast<DWORD>(&DirtyAlloc);

	// A8: the address-space sample at a Miles allocation: at most one per kSampleMs (the install line is the first)
	Test::Reset();
	Test::SetClock(&FakeTick);
	g_fakeNow = 1000;
	Test::InstallOn(reinterpret_cast<HMODULE>(s.base));
	call = reinterpret_cast<AllocFn>(*s.allocSlot);
	ProxyRtInt::g_lines.clear();
	StandInFree(call(16));
	g_fakeNow += kSampleMs - 1;
	StandInFree(call(16));
	Check(Test::Samples() == 0 && !AnyLine("address space at a Miles allocation"),
	      "A8: no sample before 5 minutes after the install");
	g_fakeNow += 1;
	StandInFree(call(16));
	StandInFree(call(16));
	Check(Test::Samples() == 1 &&
	          AnyLine("miles guard: address space at a Miles allocation (sample 1, at most one per 300 s): committed"),
	      "A8: one sample at the first allocation 5 minutes on, none at the next",
	      ProxyRtInt::g_lines.empty() ? "" : ProxyRtInt::g_lines.back().c_str());
	g_fakeNow += 2 * kSampleMs;
	StandInFree(call(16));
	Check(Test::Samples() == 2, "A8: the next sample after another 5 minutes");
	Test::Reset();
	*s.allocSlot = reinterpret_cast<DWORD>(&DirtyAlloc);

	// A7: refusals
	Test::Reset();
	ProxyRtInt::g_lines.clear();
	why = Test::InstallOn(NULL);
	Check(why && strstr(why, "is not loaded") && !Test::Installed() && AnyLine("miles guard: off: mssogg.asi is not loaded"),
	      "A7: no plug-in loaded: off, one line", why ? why : "");
	Synth other = MakeSynth("binkw32.dll", false);
	Test::Reset();
	ProxyRtInt::g_lines.clear();
	why = Test::InstallOn(reinterpret_cast<HMODULE>(other.base));
	Check(why && strstr(why, "no mss32.dll!_AIL_mem_alloc_lock@4 import") && AnyLine("LOUD: miles guard"),
	      "A7: no such import: refused LOUD, slot untouched", why ? why : "");
	Check(*other.allocSlot == reinterpret_cast<DWORD>(&DirtyAlloc), "A7: the other image's slot unchanged");
	Synth broken = MakeSynth("mss32.dll", true);
	Test::Reset();
	why = Test::InstallOn(reinterpret_cast<HMODULE>(broken.base));
	Check(why != NULL && *broken.allocSlot == reinterpret_cast<DWORD>(&DirtyAlloc), "A7: an import directory past the image: refused");
	Check(FindImportSlot(0, "mss32.dll", "x") == NULL && FindImportSlot(0x10, "mss32.dll", "x") == NULL, "A7: no image: NULL");
	Test::Reset();
	*s.allocSlot = 0;
	why = Test::InstallOn(reinterpret_cast<HMODULE>(s.base));
	Check(why && strstr(why, "not bound"), "A7: an unbound slot: refused", why ? why : "");
	Test::Reset();
	VirtualFree(s.base, 0, MEM_RELEASE);
	VirtualFree(other.base, 0, MEM_RELEASE);
	VirtualFree(broken.base, 0, MEM_RELEASE);
	g_allocCount = g_freeCount = 0;
}

// ============================================================================================ part B: the real plug-in
struct RibEntry
{
	DWORD type;
	const char* name;
	DWORD token;
	DWORD subtype;
};
std::vector<std::pair<std::string, DWORD> > g_funcs;

DWORD WINAPI StandInRegister(DWORD, const char*, int count, const RibEntry* list)
{
	for (int i = 0; i < count; ++i)
		if (list[i].name) g_funcs.push_back(std::make_pair(std::string(list[i].name), list[i].token));
	return 1;
}
DWORD WINAPI StandInUnregister(DWORD, const char*, int, const RibEntry*) { return 1; }
DWORD WINAPI StandInMmx() { return 1; }
DWORD WINAPI StandInDisableThreadCalls(HMODULE) { return 1; }

DWORD FuncToken(const char* name)
{
	for (size_t i = 0; i < g_funcs.size(); ++i)
		if (g_funcs[i].first == name) return g_funcs[i].second;
	return 0;
}

// The fetch: an empty file (returns nothing) or a real file.
FILE* g_ogg = NULL;
long WINAPI FetchNothing(DWORD, void*, long, long) { return 0; }
long WINAPI FetchFile(DWORD, void* dest, long bytes, long offset)
{
	if (!g_ogg || bytes <= 0) return 0;
	if (offset != -1) fseek(g_ogg, offset, SEEK_SET);
	return static_cast<long>(fread(dest, 1, static_cast<size_t>(bytes), g_ogg));
}

typedef DWORD(WINAPI* OpenFn)(DWORD user, void* fetch, DWORD totalSize);
typedef long(WINAPI* ProcessFn)(DWORD stream, void* buffer, long bytes);
typedef long(WINAPI* CloseFn)(DWORD stream);
typedef BOOL(WINAPI* EntryFn)(HINSTANCE, DWORD, LPVOID);
typedef DWORD(WINAPI* RibMainFn)(DWORD provider, DWORD upDown);

struct Fault
{
	bool faulted;
	DWORD code;
	DWORD kind;
	DWORD address;
	DWORD where;
};
Fault g_fault;

int Filter(EXCEPTION_POINTERS* ep)
{
	g_fault.faulted = true;
	g_fault.code = ep->ExceptionRecord->ExceptionCode;
	g_fault.where = reinterpret_cast<DWORD>(ep->ExceptionRecord->ExceptionAddress);
	if (ep->ExceptionRecord->NumberParameters >= 2)
	{
		g_fault.kind = static_cast<DWORD>(ep->ExceptionRecord->ExceptionInformation[0]);
		g_fault.address = static_cast<DWORD>(ep->ExceptionRecord->ExceptionInformation[1]);
	}
	return EXCEPTION_EXECUTE_HANDLER;
}

DWORD GuardedOpen(OpenFn open, void* fetch)
{
	memset(&g_fault, 0, sizeof(g_fault));
	DWORD h = 0xFFFFFFFF;
	__try
	{
		h = open(0, fetch, 0x100000);
	}
	__except (Filter(GetExceptionInformation()))
	{
		h = 0xFFFFFFFF;
	}
	return h;
}

bool BindImports(BYTE* base)
{
	const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	for (IMAGE_IMPORT_DESCRIPTOR* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp)
	{
		const char* dll = reinterpret_cast<const char*>(base + imp->Name);
		const bool miles = _stricmp(dll, "mss32.dll") == 0;
		HMODULE lib = miles ? NULL : LoadLibraryA(dll);
		DWORD* look = reinterpret_cast<DWORD*>(base + imp->OriginalFirstThunk);
		DWORD* iat = reinterpret_cast<DWORD*>(base + imp->FirstThunk);
		for (; *look; ++look, ++iat)
		{
			if (IMAGE_SNAP_BY_ORDINAL32(*look)) return false;
			const char* name = reinterpret_cast<const char*>(base + *look + 2);
			DWORD fn = 0;
			if (!miles)
				fn = reinterpret_cast<DWORD>(GetProcAddress(lib, name));
			else if (!strcmp(name, "_RIB_register_interface@16"))
				fn = reinterpret_cast<DWORD>(&StandInRegister);
			else if (!strcmp(name, "_RIB_unregister_interface@16"))
				fn = reinterpret_cast<DWORD>(&StandInUnregister);
			else if (!strcmp(name, "_AIL_MMX_available@0"))
				fn = reinterpret_cast<DWORD>(&StandInMmx);
			else if (!strcmp(name, "_MSSDisableThreadLibraryCalls@4"))
				fn = reinterpret_cast<DWORD>(&StandInDisableThreadCalls);
			else if (!strcmp(name, "_AIL_mem_alloc_lock@4"))
				fn = reinterpret_cast<DWORD>(&DirtyAlloc);
			else if (!strcmp(name, "_AIL_mem_free_lock@4"))
				fn = reinterpret_cast<DWORD>(&StandInFree);
			if (!fn)
			{
				printf("note: no stand-in for %s!%s\n", dll, name);
				return false;
			}
			DWORD old = 0, ignored = 0;
			VirtualProtect(iat, 4, PAGE_READWRITE, &old);
			*iat = fn;
			VirtualProtect(iat, 4, old, &ignored);
		}
	}
	return true;
}

bool KnownFile(const char* path)
{
	// SHA-256 of the plug-in in Steam builds 4390913 and 26577625 (the same file): a648539f...; compared through the
	// system's CNG so that no hashing code is needed here.
	typedef LONG(WINAPI * OpenAlg)(void**, LPCWSTR, LPCWSTR, ULONG);
	typedef LONG(WINAPI * Hash)(void*, void*, ULONG, PUCHAR, ULONG, PUCHAR, ULONG);  // BCryptHash: 7 arguments
	HMODULE b = LoadLibraryA("bcrypt.dll");
	if (!b) return false;
	OpenAlg open = reinterpret_cast<OpenAlg>(GetProcAddress(b, "BCryptOpenAlgorithmProvider"));
	Hash hash = reinterpret_cast<Hash>(GetProcAddress(b, "BCryptHash"));
	if (!open || !hash) return false;
	FILE* f = NULL;
	if (fopen_s(&f, path, "rb") != 0 || !f) return false;
	std::vector<unsigned char> data;
	unsigned char buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) data.insert(data.end(), buf, buf + n);
	fclose(f);
	void* alg = NULL;
	if (open(&alg, L"SHA256", NULL, 0) != 0) return false;
	unsigned char out[32];
	if (hash(alg, NULL, 0, data.empty() ? NULL : &data[0], static_cast<ULONG>(data.size()), out, 32) != 0) return false;
	static const unsigned char known[32] = {0xa6, 0x48, 0x53, 0x9f, 0xc3, 0xf9, 0xcf, 0x64, 0x24, 0xa8, 0x97, 0x14, 0x97, 0x4b, 0x85, 0x7c, 0xcc, 0xd6, 0x83, 0x05, 0x65, 0x48, 0x3c, 0x72, 0xca, 0xb0, 0x15, 0xd1, 0x06, 0xda, 0xb4, 0xe3};
	return memcmp(out, known, 32) == 0;
}

void PartB(const char* asi, const char* ogg)
{
	using namespace ProxyMilesGuard;
	const bool known = KnownFile(asi);
	printf("note: the plug-in %s the known file (SHA-256 a648539f...)\n", known ? "is" : "is NOT");
	HMODULE h = LoadLibraryExA(asi, NULL, DONT_RESOLVE_DLL_REFERENCES);
	Check(h != NULL, "B: the plug-in mapped without its imports resolved");
	if (!h) return;
	BYTE* base = reinterpret_cast<BYTE*>(h);
	Check(BindImports(base), "B: its imports bound (mss32.dll to the stand-ins)");
	const IMAGE_NT_HEADERS32* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
	EntryFn entry = reinterpret_cast<EntryFn>(base + nt->OptionalHeader.AddressOfEntryPoint);
	Check(entry(h, DLL_PROCESS_ATTACH, NULL) != FALSE, "B: its entry point ran (process attach)");
	RibMainFn ribMain = reinterpret_cast<RibMainFn>(GetProcAddress(h, "_RIB_Main@8"));
	Check(ribMain != NULL && ribMain(1, 1) != 0, "B: RIB_Main registered its interface");
	OpenFn open = reinterpret_cast<OpenFn>(FuncToken("ASI_stream_open"));
	ProcessFn process = reinterpret_cast<ProcessFn>(FuncToken("ASI_stream_process"));
	CloseFn close = reinterpret_cast<CloseFn>(FuncToken("ASI_stream_close"));
	Check(open && process && close, "B: ASI_stream_open, _process and _close handed over");
	if (!open || !process || !close) return;
	const DWORD lo = reinterpret_cast<DWORD>(base), hi = lo + nt->OptionalHeader.SizeOfImage;

	// B1: fail first: without the guard, an open whose first read returns nothing faults as the player's game did
	DWORD r = GuardedOpen(open, reinterpret_cast<void*>(&FetchNothing));
	char d[200];
	_snprintf_s(d, sizeof(d), _TRUNCATE, "faulted %d code 0x%08lX kind %lu address 0x%08lX at +0x%lX", g_fault.faulted ? 1 : 0,
	            g_fault.code, g_fault.kind, g_fault.address, g_fault.where - lo);
	printf("measure: B1 without the guard, empty read: %s\n", d);
	Check(r == 0xFFFFFFFF && g_fault.faulted && g_fault.code == EXCEPTION_ACCESS_VIOLATION && g_fault.kind == 0 &&
	          g_fault.address == 0xDC && g_fault.where >= lo && g_fault.where < hi,
	      "B1: without the guard, a failed open faults: read of 0x000000DC inside the plug-in (fork #66's record)", d);
	if (known) Check(g_fault.where - lo == 0x6575, "B1: at mssogg.asi+0x6575, the player's offset", d);

	// B2: the out-of-memory route: the 64 KiB buffer cannot be allocated
	g_failBytes = 0x10000;
	r = GuardedOpen(open, reinterpret_cast<void*>(&FetchNothing));
	_snprintf_s(d, sizeof(d), _TRUNCATE, "faulted %d code 0x%08lX kind %lu address 0x%08lX at +0x%lX", g_fault.faulted ? 1 : 0,
	            g_fault.code, g_fault.kind, g_fault.address, g_fault.where - lo);
	printf("measure: B2 without the guard, 64 KiB allocation fails: %s\n", d);
	Check(r == 0xFFFFFFFF && g_fault.faulted && g_fault.address == 0xDC,
	      "B2: without the guard, a failed 64 KiB allocation in the open faults the same way", d);
	g_failBytes = 0;

	// B3: with the guard on the plug-in's own import slot
	Test::Reset();
	ProxyRtInt::g_lines.clear();
	const char* why = Test::InstallOn(h);
	Check(why == NULL, "B3: the guard installed on the plug-in's mss32.dll!_AIL_mem_alloc_lock@4 slot", why ? why : "");
	g_allocCount = g_freeCount = 0;
	r = GuardedOpen(open, reinterpret_cast<void*>(&FetchNothing));
	_snprintf_s(d, sizeof(d), _TRUNCATE, "returned 0x%08lX, faulted %d; blocks %ld allocated, %ld freed", r,
	            g_fault.faulted ? 1 : 0, g_allocCount, g_freeCount);
	printf("measure: B3 with the guard, empty read: %s\n", d);
	Check(r == 0 && !g_fault.faulted, "B3: with the guard, the empty-read open returns 0 without a fault", d);
	Check(g_allocCount > 0 && g_allocCount == g_freeCount, "B3: every block the failed open allocated was freed", d);
	g_failBytes = 0x10000;
	g_allocCount = g_freeCount = 0;
	r = GuardedOpen(open, reinterpret_cast<void*>(&FetchNothing));
	_snprintf_s(d, sizeof(d), _TRUNCATE, "returned 0x%08lX, faulted %d; blocks %ld allocated, %ld freed", r,
	            g_fault.faulted ? 1 : 0, g_allocCount, g_freeCount);
	printf("measure: B3 with the guard, 64 KiB allocation fails: %s\n", d);
	Check(r == 0 && !g_fault.faulted && g_allocCount == g_freeCount,
	      "B3: with the guard, the out-of-memory open returns 0 without a fault, nothing leaked", d);
	Check(Test::Failed() == 1 && AnyLine("LOUD: miles guard: an allocation of 65536 bytes by mssogg.asi failed"),
	      "B3: the failed allocation counted and logged LOUD");
	g_failBytes = 0;

	// B4: a real music file opens, decodes and closes with the guard on
	if (ogg && ogg[0])
	{
		if (fopen_s(&g_ogg, ogg, "rb") != 0) g_ogg = NULL;
		Check(g_ogg != NULL, "B4: the music file opened");
		if (g_ogg)
		{
			g_allocCount = g_freeCount = 0;
			r = GuardedOpen(open, reinterpret_cast<void*>(&FetchFile));
			Check(r != 0 && r != 0xFFFFFFFF && !g_fault.faulted, "B4: with the guard, a good Ogg stream opens");
			long total = 0;
			if (r != 0 && r != 0xFFFFFFFF)
			{
				static char pcm[65536];
				for (int i = 0; i < 16; ++i)
				{
					const long got = process(r, pcm, sizeof(pcm));
					if (got <= 0) break;
					total += got;
				}
				close(r);
			}
			_snprintf_s(d, sizeof(d), _TRUNCATE, "%ld bytes of PCM; blocks %ld allocated, %ld freed", total, g_allocCount,
			            g_freeCount);
			printf("measure: B4 with the guard, a music file: %s\n", d);
			Check(total > 0, "B4: it decodes", d);
			Check(g_allocCount > 0 && g_allocCount == g_freeCount, "B4: closed, every block freed", d);
			fclose(g_ogg);
			g_ogg = NULL;
		}
	}
	else
		printf("note: no --ogg: B4 not run\n");
	Test::Reset();
	ribMain(1, 0);
	entry(h, DLL_PROCESS_DETACH, NULL);
	printf("note: the plug-in's process detach ran\n");
	FreeLibrary(h);
	printf("note: the plug-in unmapped\n");
}
}  // namespace

int main(int argc, char** argv)
{
	const char* asi = NULL;
	const char* ogg = NULL;
	setvbuf(stdout, NULL, _IONBF, 0);  // a fault in the plug-in must not lose the lines before it
	for (int i = 1; i < argc; ++i)
	{
		if (!strcmp(argv[i], "-v"))
			g_verbose = true;
		else if (!strcmp(argv[i], "--expect-fail"))
			g_expectFail = true;
		else if (!strcmp(argv[i], "--asi") && i + 1 < argc)
			asi = argv[++i];
		else if (!strcmp(argv[i], "--ogg") && i + 1 < argc)
			ogg = argv[++i];
	}
	PartA();
	if (asi) PartB(asi, ogg);
	printf("miles_guard_test: %d/%d checks passed\n", g_passed, g_checks);
	return g_passed == g_checks ? 0 : 1;
}
