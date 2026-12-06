// main.cpp - vp64uiart.exe: upscales the game's interface art to fixed sizes from the player's own install.
//   vp64uiart.exe --game <install folder> --out <new folder> --sizes 150,200 [--mods <folder>] [--db <file>] [--threads N] [--log <file>]
// Exit 0 done; 2 usage; 3 an input missing; 4 an input not in the expected form or the coverage check failed; 5 the output cannot be
// written (or --out exists). On a non-zero exit --out holds nothing this program wrote.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include <stdio.h>

static void Put(const std::string& s, FILE* f)
{
	fwrite(s.data(), 1, s.size(), f);
	fflush(f);
}

int wmain(int argc, wchar_t** argv)
{
	Vp64UiArt::GenArgs a;
	std::string err;
	if (!Vp64UiArt::ParseCommandLine(argc, argv, a, err))
	{
		if (!err.empty()) Put("vp64uiart: " + err + "\n", stderr);
		Put("usage: vp64uiart.exe --game <install folder> --out <new folder> --sizes 125,150,200,250,300 [--mods <folder>] [--db <file>] [--threads N] [--log <file>]\n"
		    "  exit codes: 0 done, 2 usage, 3 an input is missing, 4 an input is not in the expected form, 5 the output cannot be written\n",
		    stderr);
		return Vp64UiArt::kExitUsage;
	}
	std::string log;
	const int rc = Vp64UiArt::RunGenerator(a, log);
	Put(log, rc == 0 ? stdout : stderr);
	return rc;
}
