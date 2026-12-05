// standin_server.cpp - a stand-in server.exe for the hermetic installer tests (one-off 9081). Test-only, never shipped.
//
// It links the REAL server/src/srv_write_options.cpp and options/src/vp64_options.cpp, so that build_installer.py's
// run of the staged payload's server.exe --write-options ... --write-options-schema ... gives exactly what the shipped
// server.exe gives for the same table. Any other command line exits 3. Built by the tests with LLVM clang:
//   clang++ -O1 -std=c++14 -I options/include -I server/src tools/installer/tests/standin_server.cpp
//           server/src/srv_write_options.cpp options/src/vp64_options.cpp -o server.exe
// SPDX-License-Identifier: GPL-3.0-or-later
#include "srv_write_options.h"

int main(int argc, char** argv)
{
	const int rc = SrvWriteOptionsVerb(argc, argv);
	return rc >= 0 ? rc : 3;
}
