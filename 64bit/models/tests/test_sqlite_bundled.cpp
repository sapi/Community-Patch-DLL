// test_sqlite_bundled.cpp - ticket 5172 (K56, fork #43): the model library's game-database reader (SqliteTables,
// src/art_db.cpp) works on a system without System32's winsqlite3.dll, through the SQLite bundled from deps/sqlite/
// (server/src/common/sqlite_api.h). Hermetic: the database is made here with the bundled SQLite in the test's own
// folder; no game file is read. Written 2026-12-03 for this repository (GPL-3.0-or-later).
//
// The program first installs server/tests/feed/no_winsqlite3.h's stand-in (every load of winsqlite3.dll by this
// program refused, as on Proton 10.0), then: the table source is available and names the bundled SQLite; a database
// opened read-only and immutable gives its rows; winsqlite3.dll was never in the process. Negative tests: a file that is
// not a database, a missing file, and the comparison binder (the TEST key's winsqlite3 path) refused, each named.
#include "c5models/art.h"
#include "testing.h"

#include "../../server/tests/feed/no_winsqlite3.h"
#include "../../server/src/common/sqlite_api.h"
#include "../../deps/sqlite/sqlite3.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace c5m;

namespace {

std::string here_dir() {
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string d(buf);
    const size_t s = d.find_last_of("\\/");
    return s == std::string::npos ? std::string(".") : d.substr(0, s);
}

bool make_db(const std::string& path) {
    DeleteFileA(path.c_str());
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return false;
    }
    const int rc = sqlite3_exec(db,
                                "CREATE TABLE Units(Type TEXT, UnitArtInfo TEXT, Cost INTEGER);"
                                "INSERT INTO Units VALUES('UNIT_WARRIOR', 'ART_DEF_UNIT__WARRIOR', 40);"
                                "INSERT INTO Units VALUES('UNIT_GHOST', NULL, 1);",
                                nullptr, nullptr, nullptr);
    sqlite3_close(db);
    return rc == SQLITE_OK;
}

}  // namespace

int main() {
    const int slots = NoWinsqlite3::Install();
    CHECK(slots > 0);   // the stand-in has an import slot to refuse through, or this run proves nothing
    std::printf("info: %d import slots replaced\n", slots);

    // the binder: the bundled SQLite by default (this test never sets the TEST key C5_SQLITE_SOURCE)
    char key[32] = {};
    if (GetEnvironmentVariableA("C5_SQLITE_SOURCE", key, sizeof(key))) {
        std::printf("SKIP C5_SQLITE_SOURCE is set (%s); this test is the default path\n", key);
        t::skipped() = true;
        return t::finish();
    }
    const c5sqlite::Api& a = c5sqlite::Get();
    CHECK(a.ok);
    CHECK(a.source == std::string("bundled SQLite ") + SQLITE_VERSION);
    CHECK(std::strcmp(a.libversion(), SQLITE_VERSION) == 0);
    std::printf("info: SQLite source: %s\n", a.source.c_str());
    CHECK(SqliteTables::available());

    const std::string dir = here_dir();
    const std::string dbp = dir + "\\test_sqlite_bundled.db";
    CHECK(make_db(dbp));
    {
        SqliteTables st;
        Error e;
        CHECK(st.open(dbp, &e));
        std::vector<DbRow> rows;
        CHECK(st.rows("Units", {"Type", "UnitArtInfo", "Cost"}, rows, &e));
        CHECK(rows.size() == 2);
        if (rows.size() == 2) {
            CHECK(rows[0][0].text == "UNIT_WARRIOR" && rows[0][1].text == "ART_DEF_UNIT__WARRIOR" && rows[0][2].text == "40");
            CHECK(rows[1][0].text == "UNIT_GHOST" && rows[1][1].null);
        }
        CHECK(!st.rows("NoSuchTable", {"Type"}, rows, &e) && e.code == Err::NotFound);
        // SQLite's default double-quoted-string rule (SQLITE_DQS, on in winsqlite3 and here alike): a quoted name that
        // is no column reads as a string literal, so a missing column is not an error. Kept as winsqlite3 had it.
        CHECK(st.rows("Units", {"NoSuchColumn"}, rows, &e) && rows.size() == 2 && rows[0][0].text == "NoSuchColumn");
    }
    // negatives, each named
    {
        const std::string junk = dir + "\\test_sqlite_bundled.junk";
        FILE* f = std::fopen(junk.c_str(), "wb");
        if (f) { std::fputs("this is not a database file at all, sixteen bytes and more", f); std::fclose(f); }
        SqliteTables st;
        Error e;
        std::vector<DbRow> rows;
        const bool opened = st.open(junk, &e);   // the immutable open is lazy: the first read must fail
        CHECK(!opened || !st.rows("Units", {"Type"}, rows, &e));
        CHECK(!e.what.empty());
        std::printf("info: not a database: %s\n", e.what.c_str());
        SqliteTables st2;
        Error e2;
        CHECK(!st2.open(dir + "\\no-such-file.db", &e2) && e2.code == Err::NotFound);
    }
    // the comparison binder (what C5_SQLITE_SOURCE=winsqlite3 would use) on this system: refused, named
    const c5sqlite::Api& w = c5sqlite::Winsqlite3();
    CHECK(!w.ok && w.why.find("winsqlite3.dll not loadable from System32") == 0);
    std::printf("info: winsqlite3 binder: %s\n", w.why.c_str());
    CHECK(NoWinsqlite3::Blocked() >= 1);
    CHECK(!NoWinsqlite3::Loaded());
    std::printf("info: %ld loads of winsqlite3 refused; winsqlite3.dll in the process: %s\n", NoWinsqlite3::Blocked(),
                NoWinsqlite3::Loaded() ? "yes" : "no");
    DeleteFileA(dbp.c_str());
    return t::finish();
}
