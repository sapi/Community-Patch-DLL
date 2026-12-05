// sqlite_api.h - the one SQLite of the server side and the model library (ticket 5172, K56, fork #43). Written
// 2026-12-03 for this repository (GPL-3.0-or-later).
//
// Before 5172 three places bound SQLite's C API from System32's winsqlite3.dll at run time and had no other source:
// server/src/feed/srv_feed_dbcopy.cpp (the game database copy for the render side), models/src/art_db.cpp (the model
// layer's art tables) and server/src/remote/srv_remote_savemods.cpp (the save's activated mods). Steam's Proton 10.0
// (and Wine before its 2026-04 import) has no winsqlite3.dll, so on it no copy was ever made and the cities and
// landmarks install bound ended every game about 30 s in (research/06-tooling-and-workflows/known-crash-causes.md K56).
//
// Now all three take the function table from here. By default it is SQLite built from the official amalgamation
// (deps/sqlite/, sqlite.org, public domain; version and hashes in deps/sqlite/README.md) and linked statically, so no
// SQLite DLL is loaded at all. The TEST key C5_SQLITE_SOURCE=winsqlite3 (environment, read once at the first call)
// binds System32's winsqlite3.dll instead, only to compare the two; when that DLL is missing the table is not ok and
// names why, as the sites did before. No other value is accepted: any other non-empty value gives a table that is not
// ok, naming the value (a mistyped key never falls back quietly).
//
// Every type here is SQLite's own (sqlite3.h declares the same typedefs), so the sites need no SQLite header.
#pragma once
#include <string>

extern "C" {
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef struct sqlite3_backup sqlite3_backup;
}

namespace c5sqlite {

// Result codes and flags the sites use (values from sqlite3.h, stable since SQLite 3.5).
const int kOk = 0, kBusy = 5, kLocked = 6, kRow = 100, kDone = 101;
const int kNull = 5;   // sqlite3_column_type: SQLITE_NULL
const int kOpenReadOnly = 0x1, kOpenReadWrite = 0x2, kOpenCreate = 0x4, kOpenUri = 0x40;

struct Api
{
	bool ok = false;
	std::string why;      // when !ok: what is missing, named
	std::string source;   // "bundled SQLite 3.54.1" or "winsqlite3.dll (System32) SQLite 3.x.y"
	int (*open_v2)(const char*, sqlite3**, int, const char*) = nullptr;
	int (*close)(sqlite3*) = nullptr;
	const char* (*errmsg)(sqlite3*) = nullptr;
	int (*busy_timeout)(sqlite3*, int) = nullptr;
	sqlite3_backup* (*backup_init)(sqlite3*, const char*, sqlite3*, const char*) = nullptr;
	int (*backup_step)(sqlite3_backup*, int) = nullptr;
	int (*backup_finish)(sqlite3_backup*) = nullptr;
	int (*backup_pagecount)(sqlite3_backup*) = nullptr;
	int (*prepare_v2)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = nullptr;
	int (*step)(sqlite3_stmt*) = nullptr;
	int (*finalize)(sqlite3_stmt*) = nullptr;
	int (*column_count)(sqlite3_stmt*) = nullptr;
	int (*column_type)(sqlite3_stmt*, int) = nullptr;
	const unsigned char* (*column_text)(sqlite3_stmt*, int) = nullptr;
	int (*column_bytes)(sqlite3_stmt*, int) = nullptr;
	long long (*column_int64)(sqlite3_stmt*, int) = nullptr;
	const char* (*libversion)(void) = nullptr;
};

// The process's table: Bundled() unless the TEST key above names winsqlite3. Thread-safe (a function-local static).
const Api& Get();
// The statically linked amalgamation; always ok.
const Api& Bundled();
// System32's winsqlite3.dll, bound at the first call (LoadLibraryExW with LOAD_LIBRARY_SEARCH_SYSTEM32, as the three
// sites did); not ok when the DLL or one of the functions is missing.
const Api& Winsqlite3();

}  // namespace c5sqlite
