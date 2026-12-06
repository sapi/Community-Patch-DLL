// ui_peek_peer.cpp - a module that stands in for the proxy's PeekMessageW thunk (its FixSmoothWheel hook in the EXE's
// import slot) for the UI scaling tests: shell/tests/ui_scale_test.cpp, and test_host.exe --fake-peek-peer (copied as
// CvGameCore_Expansion2.dll it also stands in for the game DLL, which the EXE unloads at every return to the main menu).
// Written 2026-12-06 for this repository (GPL-3.0-or-later). Test program only, never shipped. The UI scaling mouse hook
// chains to PeerPeek; the tests unload this module and check that the hook no longer calls into it.
#include <windows.h>

static volatile LONG g_calls;
#pragma comment(linker, "/EXPORT:PeerPeek=_PeerPeek@20")   // the undecorated name GetProcAddress asks for (x86 stdcall)

extern "C" __declspec(dllexport) BOOL WINAPI PeerPeek(LPMSG m, HWND h, UINT lo, UINT hi, UINT rm)
{
	InterlockedIncrement(&g_calls);
	const BOOL got = PeekMessageW(m, h, lo, hi, rm);
	// test_host's mouse probes (its ProbeCursor rule): wParam 0xC5C5 gets pt = its position, as Windows makes it for real
	// input; 0xC5C6 (a re-post) a pt 37, 41 pixels off its position
	if (got && m && m->message == WM_MOUSEMOVE && (m->wParam == 0xC5C5 || m->wParam == 0xC5C6))
	{
		POINT p = { (short)LOWORD(m->lParam), (short)HIWORD(m->lParam) };
		ClientToScreen(m->hwnd, &p);
		if (m->wParam == 0xC5C6) { p.x += 37; p.y += 41; }
		m->pt = p;
	}
	return got;
}

extern "C" __declspec(dllexport) LONG PeerCalls() { return g_calls; }
