// common/include/vp64_rename_retry.h - THE one place of the VP64 rename retry: how often a refused rename or replace
// is tried again, and how long to wait before each try (25 x 200 ms, about 5 s in all). An antivirus scan or the
// search indexer can hold a file just written for a moment; Windows then refuses the rename (error 5 or 32).
//
// Read by:
//   - the installer: tools/installer/install.iss #includes this file (P64MoveRetries, P64MoveWaitMs, used by
//     P64MoveFileRetry; log lines "LOUD: rename refused ..."), and so do its test programs in tools/installer/tests
//     through install.iss;
//   - vp64fonts (fonts/include/vp64_fonts.h #includes it: RenameWithRetry's default tries and wait, used by the
//     generator's final rename of <out>.partial; log lines "cannot rename yet ...") and its test test_fonts.cpp;
//   - the Python tests (tools/installer/tests/rename_retry_header.py parses the two #define lines), and the guard test
//     tools/installer/tests/test_rename_retry.py, which fails when a retry count or interval is defined anywhere else.
// To change the retry, change the two numbers below and nothing else.
//
// This file is read by TWO preprocessors: the C/C++ preprocessor and Inno Setup's (ISPP, Inno Setup 6.2.2). Keep it to
// what both accept (checked with ISCC 6.2.2):
//   - comments only as whole lines starting with // (ISPP drops them; a /* */ block would reach the Pascal code, and
//     a comment after a #define value is an ISPP error);
//   - only #ifndef / #define / #endif, each #define a plain decimal integer;
//   - included with a path relative to the including file, never through an include-path flag (so every build, CMake,
//     server/build_server.py, the test_asan.py scripts and ISCC, finds it with no change).
#ifndef VP64_RENAME_RETRY_H
#define VP64_RENAME_RETRY_H
#define VP64_RENAME_RETRIES 25
#define VP64_RENAME_WAIT_MS 200
#endif
