// vp_native_machine.h - ticket 5365 (fork #67, the first report from Windows 11 on ARM): the processor line of the three
// reports names the machine Windows really runs on. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Why: GetNativeSystemInfo answers inside the emulation on Windows on ARM: the 32-bit EXE and the x64 server both read an
// x86 or x64 architecture there (the server's report of fork #67 said 9, AMD64, on an ARM64 machine;
// research/06-tooling-and-workflows/windows-arm64.md 5.1 and 5.5). IsWow64Process2 (kernel32, Windows 10 1709 and later)
// gives the native machine as an IMAGE_FILE_MACHINE_* value: ARM64 is 0xAA64. Callers, each in its [system] section:
//   proxy/src/proxy_report.cpp           the error report (in the EXE)
//   proxy/helper/vp64helper.cpp          the diagnostic report (`vp64helper report`, after the game)
//   server/src/remote/srv_exe_crash.cpp  the server's report (D119, in server.exe)
// The line keeps GetNativeSystemInfo's "native architecture N" and adds "; native machine <name> (0x<hex>)" beside it.
//
// IsWow64Process2 is resolved by name at run time (the toolchains' headers, VC9's for the proxy and the helper, do not
// declare it, and Windows before 1709 does not export it): where it is missing the clause says so and nothing fails.
//
// Header only, included by relative path (no builder's include path changes). C++ of the helper's and the proxy's
// toolchain (VC9's headers, no C++11 library) and of the server's. kernel32 only, already loaded in every process.
#pragma once

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string>

namespace VpNativeMachine
{
// BOOL IsWow64Process2(HANDLE hProcess, USHORT* pProcessMachine, USHORT* pNativeMachine)
typedef BOOL(WINAPI* IsWow64Process2Fn)(HANDLE, USHORT*, USHORT*);

inline std::string Fmt(const char* fmt, ...)
{
	char b[256];
	va_list ap;
	va_start(ap, fmt);
	_vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, ap);
	va_end(ap);
	return b;
}

// kernel32's IsWow64Process2, or NULL where this Windows does not have it
inline IsWow64Process2Fn Resolve()
{
	HMODULE k = GetModuleHandleW(L"kernel32.dll");
	return k ? (IsWow64Process2Fn)(void*)GetProcAddress(k, "IsWow64Process2") : NULL;
}

// The IMAGE_FILE_MACHINE_* values a Windows can run on natively; NULL for any other value
inline const char* MachineName(unsigned m)
{
	switch (m)
	{
	case 0x014C: return "x86";          // IMAGE_FILE_MACHINE_I386
	case 0x8664: return "x64 (AMD64)";  // IMAGE_FILE_MACHINE_AMD64
	case 0xAA64: return "ARM64";        // IMAGE_FILE_MACHINE_ARM64
	case 0x01C4: return "ARM (ARMNT)";  // IMAGE_FILE_MACHINE_ARMNT
	case 0x0200: return "IA64";         // IMAGE_FILE_MACHINE_IA64
	default: return NULL;
	}
}

// "native machine ARM64 (0xAA64)"; "native machine not known (IsWow64Process2 is not available on this Windows)";
// "native machine not known (IsWow64Process2 failed, error N)"; "native machine 0xNNNN (not a machine this report
// names)". fn and process are the test's seams: Clause() asks kernel32 about this process.
inline std::string Clause(IsWow64Process2Fn fn, HANDLE process)
{
	if (!fn) return "native machine not known (IsWow64Process2 is not available on this Windows)";
	USHORT pm = 0, nm = 0;
	if (!fn(process, &pm, &nm))
		return Fmt("native machine not known (IsWow64Process2 failed, error %lu)", GetLastError());
	const char* n = MachineName(nm);
	return n ? Fmt("native machine %s (0x%04X)", n, (unsigned)nm)
	         : Fmt("native machine 0x%04X (not a machine this report names)", (unsigned)nm);
}
inline std::string Clause() { return Clause(Resolve(), GetCurrentProcess()); }

// The processor line's inner text: "native architecture 9; native machine ARM64 (0xAA64)". arch is
// GetNativeSystemInfo's wProcessorArchitecture (kept as before: a reader of older reports finds the same number).
inline std::string ArchText(unsigned arch, IsWow64Process2Fn fn, HANDLE process)
{
	return Fmt("native architecture %u; ", arch) + Clause(fn, process);
}
inline std::string ArchText(unsigned arch) { return ArchText(arch, Resolve(), GetCurrentProcess()); }
}  // namespace VpNativeMachine
