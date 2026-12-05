// no_winsqlite3.h - a test-only stand-in for a system without System32's winsqlite3.dll (ticket 5172, K56: Steam's
// Proton 10.0 has none). Written 2026-12-03 for this repository (GPL-3.0-or-later). Header only, standard Win32.
//
// NoWinsqlite3::Install() rewrites this test program's own import table (the main module's IAT, nothing else and no
// code byte) so that its calls of LoadLibraryExW, LoadLibraryW, LoadLibraryExA and LoadLibraryA return NULL with
// ERROR_MOD_NOT_FOUND for any name that contains "winsqlite3"; every other name is passed on. Code compiled into the
// test program (the server's srv_feed_dbcopy.cpp, models' art_db.cpp, srv_remote_savemods.cpp) then sees what it would
// see on such a system. The old binders (before 5172) called LoadLibraryExW(L"winsqlite3.dll", ...) from the program's
// own code, so the stand-in makes them fail; the bundled SQLite loads no library and is not affected.
//
// NoWinsqlite3::Blocked() counts the refused loads; NoWinsqlite3::Loaded() says whether winsqlite3.dll is in the process
// at all (it must stay false: proof that nothing bound it another way).
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

namespace NoWinsqlite3 {

inline volatile LONG& BlockedCount()
{
	static volatile LONG n = 0;
	return n;
}
inline long Blocked() { return (long)BlockedCount(); }
inline bool Loaded() { return GetModuleHandleW(L"winsqlite3.dll") != nullptr; }

inline bool NameIsW(const wchar_t* s)
{
	if (!s) return false;
	wchar_t low[MAX_PATH] = {};
	for (size_t i = 0; s[i] && i + 1 < MAX_PATH; ++i) low[i] = (wchar_t)towlower(s[i]);
	return wcsstr(low, L"winsqlite3") != nullptr;
}
inline bool NameIsA(const char* s)
{
	if (!s) return false;
	char low[MAX_PATH] = {};
	for (size_t i = 0; s[i] && i + 1 < MAX_PATH; ++i) low[i] = (char)((s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i]);
	return strstr(low, "winsqlite3") != nullptr;
}

inline HMODULE Refuse()
{
	InterlockedIncrement(&BlockedCount());
	SetLastError(ERROR_MOD_NOT_FOUND);
	return nullptr;
}

// Patches the main module's import table; returns the number of slots rewritten (0: the program imports none of the
// four, which a test must treat as a failure of the stand-in).
inline int Install()
{
	static int done = -1;
	if (done >= 0) return done;
	// the real functions, taken from kernel32 before the slots change: a call of LoadLibrary* by name in this program
	// goes through the patched slots, so the trampolines call these addresses instead
	struct Real
	{
		static FARPROC& ExW() { static FARPROC p = nullptr; return p; }
		static FARPROC& W() { static FARPROC p = nullptr; return p; }
		static FARPROC& ExA() { static FARPROC p = nullptr; return p; }
		static FARPROC& A() { static FARPROC p = nullptr; return p; }
	};
	HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
	Real::ExW() = GetProcAddress(k32, "LoadLibraryExW");
	Real::W() = GetProcAddress(k32, "LoadLibraryW");
	Real::ExA() = GetProcAddress(k32, "LoadLibraryExA");
	Real::A() = GetProcAddress(k32, "LoadLibraryA");
	struct Tramp
	{
		static HMODULE WINAPI ExW(LPCWSTR n, HANDLE f, DWORD fl)
		{
			return NameIsW(n) ? Refuse() : ((HMODULE(WINAPI*)(LPCWSTR, HANDLE, DWORD))(void*)Real::ExW())(n, f, fl);
		}
		static HMODULE WINAPI W(LPCWSTR n) { return NameIsW(n) ? Refuse() : ((HMODULE(WINAPI*)(LPCWSTR))(void*)Real::W())(n); }
		static HMODULE WINAPI ExA(LPCSTR n, HANDLE f, DWORD fl)
		{
			return NameIsA(n) ? Refuse() : ((HMODULE(WINAPI*)(LPCSTR, HANDLE, DWORD))(void*)Real::ExA())(n, f, fl);
		}
		static HMODULE WINAPI A(LPCSTR n) { return NameIsA(n) ? Refuse() : ((HMODULE(WINAPI*)(LPCSTR))(void*)Real::A())(n); }
	};
	BYTE* base = (BYTE*)GetModuleHandleW(nullptr);
	const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
	const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
	const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
	int patched = 0;
	if (dir.VirtualAddress)
	{
		for (const IMAGE_IMPORT_DESCRIPTOR* d = (const IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; ++d)
		{
			if (!d->OriginalFirstThunk) continue;
			const IMAGE_THUNK_DATA* names = (const IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
			IMAGE_THUNK_DATA* slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
			for (; names->u1.AddressOfData; ++names, ++slots)
			{
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
				const char* fn = (const char*)((const IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name;
				void* to = nullptr;
				if (!strcmp(fn, "LoadLibraryExW")) to = (void*)&Tramp::ExW;
				else if (!strcmp(fn, "LoadLibraryW")) to = (void*)&Tramp::W;
				else if (!strcmp(fn, "LoadLibraryExA")) to = (void*)&Tramp::ExA;
				else if (!strcmp(fn, "LoadLibraryA")) to = (void*)&Tramp::A;
				if (!to) continue;
				DWORD old = 0;
				if (VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), PAGE_READWRITE, &old))
				{
					slots->u1.Function = (ULONG_PTR)to;
					VirtualProtect(&slots->u1.Function, sizeof(slots->u1.Function), old, &old);
					++patched;
				}
			}
		}
	}
	done = patched;
	return done;
}

}  // namespace NoWinsqlite3
