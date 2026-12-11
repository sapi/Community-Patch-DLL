// report_processor_unit.cpp - ticket 5365: the processor line's native machine (shell/common/vp_native_machine.h) with a
// stub in place of kernel32's IsWow64Process2. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Built by proxy/tests/report_processor/test_report_processor.py in the proxy's toolchain (clang-cl -m32, VC9 headers,
// as proxy_report.cpp and vp64helper.cpp) and in the server's (clang-cl -m64, as srv_exe_crash.cpp), and once under MSVC
// /fsanitize=address. Prints one line per case:
//   CASE <name>|<ArchText's or Clause's text>|<handle the stub saw: same|other|none>
// and the real machine's lines:
//   REAL resolve=<0|1>|<Clause()>|<ArchText(GetNativeSystemInfo's architecture)>|arch=<n>
#include "../../../shell/common/vp_native_machine.h"
#include <stdio.h>
#include <string.h>

namespace
{
USHORT g_native = 0, g_process = 0;
BOOL g_ok = TRUE;
DWORD g_err = 0;
HANDLE g_seen = NULL;
int g_calls = 0;

BOOL WINAPI StubIsWow64Process2(HANDLE h, USHORT* pProcess, USHORT* pNative)
{
	++g_calls;
	g_seen = h;
	if (!g_ok)
	{
		SetLastError(g_err);
		return FALSE;
	}
	*pProcess = g_process;
	*pNative = g_native;
	return TRUE;
}

// a pseudo handle the stub must be handed through unchanged
HANDLE const kProbe = (HANDLE)(INT_PTR)0x5365;

void Case(const char* name, unsigned arch, VpNativeMachine::IsWow64Process2Fn fn, BOOL ok, DWORD err, USHORT process,
          USHORT native)
{
	g_ok = ok;
	g_err = err;
	g_process = process;
	g_native = native;
	g_seen = NULL;
	g_calls = 0;
	const std::string t = VpNativeMachine::ArchText(arch, fn, kProbe);
	printf("CASE %s|%s|%s|calls=%d\n", name, t.c_str(), g_seen == kProbe ? "same" : (g_seen ? "other" : "none"), g_calls);
}
}  // namespace

int main()
{
	// the stub: every machine the header names, an unknown one, a failure, and no function at all
	Case("missing", 9, NULL, TRUE, 0, 0, 0);
	Case("arm64-x64emu", 9, StubIsWow64Process2, TRUE, 0, 0 /* IMAGE_FILE_MACHINE_UNKNOWN: x64 emulation is not WOW64 */,
	     0xAA64);
	Case("arm64-wow", 0, StubIsWow64Process2, TRUE, 0, 0x014C, 0xAA64);
	Case("amd64", 9, StubIsWow64Process2, TRUE, 0, 0x014C, 0x8664);
	Case("x86", 0, StubIsWow64Process2, TRUE, 0, 0, 0x014C);
	Case("armnt", 5, StubIsWow64Process2, TRUE, 0, 0, 0x01C4);
	Case("ia64", 6, StubIsWow64Process2, TRUE, 0, 0, 0x0200);
	Case("unknown", 9, StubIsWow64Process2, TRUE, 0, 0, 0x1234);
	Case("failed", 9, StubIsWow64Process2, FALSE, 87, 0, 0xAA64);
	Case("failed-0", 9, StubIsWow64Process2, FALSE, 0, 0, 0xAA64);

	// this machine, through kernel32 (what the three reports print)
	SYSTEM_INFO si;
	GetNativeSystemInfo(&si);
	const std::string clause = VpNativeMachine::Clause();
	const std::string arch = VpNativeMachine::ArchText(si.wProcessorArchitecture);
	printf("REAL resolve=%d|%s|%s|arch=%u|ptr=%u\n", VpNativeMachine::Resolve() ? 1 : 0, clause.c_str(), arch.c_str(),
	       (unsigned)si.wProcessorArchitecture, (unsigned)(sizeof(void*) * 8));
	return 0;
}
