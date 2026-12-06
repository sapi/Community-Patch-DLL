// main.cpp - vp64fonts.exe: rebuilds the game's interface fonts at 2x (or 4x and 2x) from the player's own install.
//   vp64fonts.exe --game <install folder> --out <new folder> [--scale 2|4] [--threads N] [--log <file>]
// Exit 0 done; 2 usage; 3 an input missing or unreadable; 4 an input not in the expected form or a fit worse than the guard;
// 5 the output cannot be written (or --out exists). On a non-zero exit --out holds nothing this program wrote.
// --log <file> gets the same text as stdout/stderr, also on failure (a usage error is only on stderr).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <windows.h>
#include <stdio.h>

static void Put(const std::string& s, FILE* f)
{
	fwrite(s.data(), 1, s.size(), f);
	fflush(f);
}

int wmain(int argc, wchar_t** argv)
{
	Vp64Fonts::GenArgs a;
	std::string err;
	if (!Vp64Fonts::ParseCommandLine(argc, argv, a, err))
	{
		if (!err.empty()) Put("vp64fonts: " + err + "\n", stderr);
		Put("usage: vp64fonts.exe --game <install folder> --out <new folder> [--scale 2|4] [--threads N] [--log <file>]\n"
		    "  exit codes: 0 done, 2 usage, 3 an input is missing, 4 an input is not in the expected form, 5 the output cannot be written\n",
		    stderr);
		return Vp64Fonts::kExitUsage;
	}
	std::string log;
	const int rc = Vp64Fonts::RunGenerator(a, log);
	Put(log, rc == 0 ? stdout : stderr);
	return rc;
}
