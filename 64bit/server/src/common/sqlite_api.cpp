// sqlite_api.cpp - sqlite_api.h (ticket 5172). Written 2026-12-03 for this repository (GPL-3.0-or-later).
// SQLite itself is deps/sqlite/sqlite3.c (the official amalgamation, public domain), compiled as C by every builder
// that compiles this file (models/CMakeLists.txt, render/src/units/CMakeLists.txt into c5r_models, the server's test
// builders); see deps/sqlite/README.md for the compile options.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "sqlite_api.h"
#include "../../../deps/sqlite/sqlite3.h"

namespace c5sqlite {
namespace {

template <class F> bool Bind(HMODULE m, const char* name, F& f, std::string& why)
{
	f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
	if (!f && why.empty()) why = std::string("winsqlite3.dll has no ") + name;
	return f != nullptr;
}

// The TEST key C5_SQLITE_SOURCE: "" (absent) = bundled, "winsqlite3" = System32's DLL, anything else = an error.
std::string SourceKey()
{
	char v[64] = {};
	const DWORD n = GetEnvironmentVariableA("C5_SQLITE_SOURCE", v, (DWORD)sizeof(v));
	if (n == 0) return std::string();
	if (n >= sizeof(v)) return std::string("(too long)");
	return std::string(v, n);
}

}  // namespace

const Api& Bundled()
{
	static const Api a = [] {
		Api r;
		r.open_v2 = &sqlite3_open_v2;
		r.close = &sqlite3_close;
		r.errmsg = &sqlite3_errmsg;
		r.busy_timeout = &sqlite3_busy_timeout;
		r.backup_init = &sqlite3_backup_init;
		r.backup_step = &sqlite3_backup_step;
		r.backup_finish = &sqlite3_backup_finish;
		r.backup_pagecount = &sqlite3_backup_pagecount;
		r.prepare_v2 = &sqlite3_prepare_v2;
		r.step = &sqlite3_step;
		r.finalize = &sqlite3_finalize;
		r.column_count = &sqlite3_column_count;
		r.column_type = &sqlite3_column_type;
		r.column_text = &sqlite3_column_text;
		r.column_bytes = &sqlite3_column_bytes;
		r.column_int64 = &sqlite3_column_int64;
		r.libversion = &sqlite3_libversion;
		r.source = std::string("bundled SQLite ") + sqlite3_libversion();
		r.ok = true;
		return r;
	}();
	return a;
}

const Api& Winsqlite3()
{
	static const Api a = [] {
		Api r;
		r.source = "winsqlite3.dll (System32)";
		HMODULE m = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!m)
		{
			r.why = "winsqlite3.dll not loadable from System32 (error " + std::to_string(GetLastError()) + ")";
			return r;
		}
		bool ok = Bind(m, "sqlite3_open_v2", r.open_v2, r.why);
		ok &= Bind(m, "sqlite3_close", r.close, r.why);
		ok &= Bind(m, "sqlite3_errmsg", r.errmsg, r.why);
		ok &= Bind(m, "sqlite3_busy_timeout", r.busy_timeout, r.why);
		ok &= Bind(m, "sqlite3_backup_init", r.backup_init, r.why);
		ok &= Bind(m, "sqlite3_backup_step", r.backup_step, r.why);
		ok &= Bind(m, "sqlite3_backup_finish", r.backup_finish, r.why);
		ok &= Bind(m, "sqlite3_backup_pagecount", r.backup_pagecount, r.why);
		ok &= Bind(m, "sqlite3_prepare_v2", r.prepare_v2, r.why);
		ok &= Bind(m, "sqlite3_step", r.step, r.why);
		ok &= Bind(m, "sqlite3_finalize", r.finalize, r.why);
		ok &= Bind(m, "sqlite3_column_count", r.column_count, r.why);
		ok &= Bind(m, "sqlite3_column_type", r.column_type, r.why);
		ok &= Bind(m, "sqlite3_column_text", r.column_text, r.why);
		ok &= Bind(m, "sqlite3_column_bytes", r.column_bytes, r.why);
		ok &= Bind(m, "sqlite3_column_int64", r.column_int64, r.why);
		ok &= Bind(m, "sqlite3_libversion", r.libversion, r.why);
		if (ok) r.source += std::string(" SQLite ") + r.libversion();
		r.ok = ok;
		return r;
	}();
	return a;
}

const Api& Get()
{
	static const Api* const chosen = []() -> const Api* {
		const std::string key = SourceKey();
		if (key.empty()) return &Bundled();
		if (key == "winsqlite3") return &Winsqlite3();
		static Api bad;
		bad.why = "C5_SQLITE_SOURCE=" + key + " is not a known SQLite source (TEST key: unset, or winsqlite3)";
		bad.source = "none";
		return &bad;
	}();
	return *chosen;
}

}  // namespace c5sqlite
