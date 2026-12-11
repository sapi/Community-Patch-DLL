// sync_archive_standin.cpp - ticket 5367 (K68, fork #68): the EXE's receive path of a peer's out-of-sync check, as a
// stand-in for test_sync_archive.py. Hand-written; no EXE code (D83): the steps are the knowledge base's description of
// the EXE's behaviour (research/03-dll-engine-boundary/sync-archives-multiplayer.md 3.1).
//
// What the EXE does when another machine's sync check arrives (3.1): it takes its own copy of the object (a DLL object
// the DLL handed out: here the proxy's wrapper), calls the object's GetSyncArchive() through its vtable slot (DLLCALL is
// __stdcall, `this` the first stack argument), and runs its own compiled compare on the returned archive: the archive's
// word at +8 is its variable list (after the vtable pointer and the vector's proxy word), and for each variable index of
// the peer's message the compare reads list[index] with no bound check.
//
// The stand-in loads the BUILT proxy as the EXE does (DllGetGameContext boots the server), makes an object with the
// proxy's own vtable of the wrapper class (its RVA read from the proxy's PDB by the test) and the handle the test names,
// and calls the GetSyncArchive slot of that vtable: the same body the EXE reaches. Since ticket 5367 the call must never
// return (the proxy ends the game with the report); before it, the proxy returned a zeroed dummy archive (list pointer 0).
//
//   sync_archive_standin.exe <proxy dll> <lua dir> <SetDLLIFace slot> <vtable rva> <GetSyncArchive slot> <handle type>
//                            <handle id> <label>
//
// Output: "standin: ..." lines. A call that returns prints "standin: GetSyncArchive returned ...", what the compare would
// read, then shuts the proxy down in order (SetDLLIFace(NULL), FreeLibrary) and ends with exit code 7 and
// "standin: FAIL: ...". A stand-in failure before the call: exit code 1. The proxy's own end: its exit code (3).
// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void* (*GetCtxFn)();
typedef bool(__stdcall* SetDllIFaceFn)(void* self, void* p);
typedef void*(__stdcall* GetArchiveFn)(void* self);

static int Fail(int code, const char* why)
{
	printf("standin: FAIL: %s\n", why);
	fflush(stdout);
	return code;
}

// The wrapper's layout (proxy_ifaces.gen.h: class Proxy_<I> : public <I>, one member vpipc::Handle m_h): the vtable
// pointer, then the handle's type and id. Padding behind it in case a later generator adds members.
struct FakeWrapper
{
	void* vtable;
	unsigned long type;
	long id;
	unsigned char pad[248];
};
static FakeWrapper g_obj;

int main(int argc, char** argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc < 9)
		return Fail(1, "usage: sync_archive_standin.exe <proxy dll> <lua dir> <SetDLLIFace slot> <vtable rva> "
		               "<GetSyncArchive slot> <handle type> <handle id> <label>");
	const char* dll = argv[1];
	SetDllDirectoryA(argv[2]);  // lua51_Win32.dll, which the proxy imports
	const int setSlot = atoi(argv[3]);
	const unsigned long vtRva = strtoul(argv[4], NULL, 10);
	const int slot = atoi(argv[5]);
	const unsigned long type = strtoul(argv[6], NULL, 0);
	const long id = strtol(argv[7], NULL, 10);
	const char* label = argv[8];
	if (!vtRva || slot <= 1) return Fail(1, "bad vtable rva or slot");

	HMODULE h = LoadLibraryA(dll);
	if (!h)
	{
		char m[96];
		sprintf_s(m, "LoadLibrary failed: error %u", (unsigned)GetLastError());
		return Fail(1, m);
	}
	GetCtxFn get = (GetCtxFn)GetProcAddress(h, "DllGetGameContext");
	if (!get) return Fail(1, "no DllGetGameContext export");
	void* ctx = get();
	printf("standin: DllGetGameContext -> %p\n", ctx);
	if (!ctx) return Fail(1, "DllGetGameContext returned NULL");

	g_obj.vtable = reinterpret_cast<char*>(h) + vtRva;
	g_obj.type = type;
	g_obj.id = id;
	GetArchiveFn f = reinterpret_cast<GetArchiveFn*>(g_obj.vtable)[slot];
	printf("standin: %s: calling GetSyncArchive (vtable slot %d) of a wrapper with handle type 0x%lX id %ld, as the "
	       "EXE's receive path of a peer's sync check does\n", label, slot, type, id);
	void* archive = f(&g_obj);

	// Reached only when the proxy answered the call: what the EXE's compare would do next.
	printf("standin: GetSyncArchive returned %p\n", archive);
	void* list = archive ? *reinterpret_cast<void**>(reinterpret_cast<char*>(archive) + 8) : NULL;
	void* vt = archive ? *reinterpret_cast<void**>(archive) : NULL;
	printf("standin: the archive's vtable pointer %p, its variable list (archive + 8) %p\n", vt, list);
	if (!list)
		printf("standin: the compare would read list[index] at address 4 x index (an access violation: read of 0x0 for "
		       "index 0, 0x44 for index 17)\n");
	SetDllIFaceFn s = (*reinterpret_cast<SetDllIFaceFn**>(ctx))[setSlot];
	s(ctx, NULL);
	FreeLibrary(h);
	return Fail(7, "GetSyncArchive returned to the compare (it must end the game instead)");
}
