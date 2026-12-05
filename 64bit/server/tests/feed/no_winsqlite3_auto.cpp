// no_winsqlite3_auto.cpp - links no_winsqlite3.h's stand-in into a test program that has no flag of its own for it
// (ticket 5172). Written 2026-12-03 for this repository (GPL-3.0-or-later).
//
// With the environment variable C5_TEST_NO_WINSQLITE3=1 the stand-in is installed before main() (a static object of
// this file), so every load of System32's winsqlite3.dll by the program's own code is refused, as on Proton 10.0
// (K56). At exit one line on stdout says how many loads were refused and whether winsqlite3.dll was ever in the
// process: "NO-WINSQLITE3 slots N refused N loaded no|yes". Without the variable nothing happens and nothing is
// printed. Used by server/tests/remote/test_savemods.py.
#include "no_winsqlite3.h"
#include <stdio.h>
#include <stdlib.h>

namespace {

void Report()
{
	printf("NO-WINSQLITE3 slots %d refused %ld loaded %s\n", NoWinsqlite3::Install(), NoWinsqlite3::Blocked(),
	       NoWinsqlite3::Loaded() ? "yes" : "no");
	fflush(stdout);
}

struct AutoInstall
{
	AutoInstall()
	{
		char v[8] = {};
		if (GetEnvironmentVariableA("C5_TEST_NO_WINSQLITE3", v, (DWORD)sizeof(v)) && v[0] == '1')
		{
			NoWinsqlite3::Install();
			atexit(Report);
		}
	}
} g_autoInstall;

}  // namespace
