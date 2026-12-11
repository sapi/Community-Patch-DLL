// c5r_test_launcher: the command ctest runs for every c5r_add_test() test (ticket 5216, 2026-12-04).
//
//     c5r_test_launcher.exe <test.exe> [args...]
//
// Why. ctest (CMake 4.1.1, measured 2026-12-04) starts each test with the default error mode (0), not the error mode of
// the shell that started ctest. A test executable that then fails to start (a missing DLL: 0xC0000135; a DLL whose
// initialisation fails: 0xC0000142) makes the loader raise a hard-error box on the interactive desktop, which is the
// owner's desktop on the workstation, and ctest waits on it until someone presses OK (2026-12-04 12:37-14:14: six boxes,
// 98 minutes; research/06-tooling-and-workflows/test-runs-no-error-boxes.md).
//
// What it does. It sets SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX) on itself
// and starts the test with CreateProcessW without CREATE_DEFAULT_ERROR_MODE, so the test inherits that mode: a start
// failure ends the test with its status code in ctest's log instead of a box, and a crash raises no Windows Error
// Reporting box. The test runs in a job object with JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE (BREAKAWAY_OK, so a test that
// starts a helper with CREATE_BREAKAWAY_FROM_JOB still can): when ctest ends the launcher (its TIMEOUT) or the launcher
// ends, the test and whatever it started end too, and nothing is left running (D217). The exit code is the test's own,
// so SKIP_RETURN_CODE 77 and every failure code pass through unchanged. Std handles, environment and working folder are
// the launcher's (ctest's).
//
// Imports KERNEL32 only (static CRT, no sanitizer even in the ASan variant: c5r_add_test clears the target's options),
// so the launcher itself has no DLL that could fail to load. It cannot help when its own console has lost its host
// (the 2026-12-04 trigger): every console process started into such a console fails, the launcher too. Against that,
// start the run through tools/testrun/testrun.py, which gives the run a console of its own.
#include <windows.h>

#include <stdio.h>
#include <wchar.h>

namespace {

// The rest of the command line after argv[0], by CommandLineToArgvW's rule for the program name: a quoted name runs to
// the next quote, an unquoted one to the first blank. The rest keeps ctest's own quoting, character for character.
const wchar_t* after_program_name(const wchar_t* p) {
    if (*p == L'"') {
        ++p;
        while (*p && *p != L'"')
            ++p;
        if (*p)
            ++p;
    } else {
        while (*p && *p != L' ' && *p != L'\t')
            ++p;
    }
    while (*p == L' ' || *p == L'\t')
        ++p;
    return p;
}

const char* start_failure_name(DWORD code) {
    switch (code) {
    case 0xC0000135u: return "STATUS_DLL_NOT_FOUND";
    case 0xC0000139u: return "STATUS_ENTRYPOINT_NOT_FOUND";
    case 0xC0000142u: return "STATUS_DLL_INIT_FAILED";
    case 0xC000007Bu: return "STATUS_INVALID_IMAGE_FORMAT";
    default: return nullptr;
    }
}

}  // namespace

int wmain() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    const wchar_t* rest = after_program_name(GetCommandLineW());
    if (!*rest) {
        fprintf(stderr, "usage: c5r_test_launcher <test.exe> [args...]\n");
        return 2;
    }
    const size_t n = wcslen(rest);
    wchar_t* cmd = static_cast<wchar_t*>(HeapAlloc(GetProcessHeap(), 0, (n + 1) * sizeof(wchar_t)));
    if (!cmd)
        return 2;
    wmemcpy(cmd, rest, n + 1);  // CreateProcessW may write into its command line

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li))) {
            CloseHandle(job);
            job = nullptr;
        }
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &si, &pi)) {
        const DWORD err = GetLastError();
        fprintf(stderr, "c5r_test_launcher: cannot start %ls: error %lu\n", rest, err);
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) ? 127 : 126;
    }
    if (job && !AssignProcessToJobObject(job, pi.hProcess))
        fprintf(stderr, "c5r_test_launcher: note: no job object (error %lu); the test runs without it\n", GetLastError());
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    if (const char* name = start_failure_name(code))
        fprintf(stderr, "c5r_test_launcher: %ls did not start: 0x%08lX %s (no box: the launcher sets SEM_FAILCRITICALERRORS)\n",
                rest, code, name);
    if (job)
        CloseHandle(job);  // KILL_ON_JOB_CLOSE: anything the test left running ends here
    return static_cast<int>(code);
}
