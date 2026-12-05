# deps/sqlite: the SQLite the server and the model library link (ticket 5172)

`sqlite3.c` and `sqlite3.h` here are SQLite's official amalgamation, unchanged, byte for byte as sqlite.org publishes
them. They are not our code. Ticket 5172 (K56, fork #43) brought them in: before it, the server's game database copy
(`server/src/feed/srv_feed_dbcopy.cpp`), the model library's art tables (`models/src/art_db.cpp`) and the save's
active-mods read (`server/src/remote/srv_remote_savemods.cpp`) bound SQLite from System32's `winsqlite3.dll`, which
Steam's Proton 10.0 does not have. With the source here, they work wherever the server runs.

## Origin and pin

| | |
|---|---|
| Version | SQLite 3.54.1 (`SQLITE_SOURCE_ID` "2026-10-16 14:45:20 555e07ef33f69a0957d24d8e555b702464a131d6f1607f4c3c1e4551e8e6ca76") |
| Download | https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip (from https://www.sqlite.org/download.html) |
| Zip size | 2,990,966 bytes |
| Zip SHA3-256, as sqlite.org publishes it | `92281c86e2957f9b9305890f9ac04204caa7b677cc868dc326d942689df28e30` (matched by the download) |
| Zip SHA-256, computed on the download | `0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9` |
| `sqlite3.c` SHA-256 (9,582,521 bytes) | `0c657666d819f261cc4007526ad57e1669de9949df7a8ea847aa284a2bf0ee52` |
| `sqlite3.h` SHA-256 (695,729 bytes) | `d6c84557261893439b341d2e6c35187ae3ea24fbfd843ad94616f72d89242b8c` |
| Taken | 2026-12-03 17:16 EST by ticket 5172's implementer; the other two files of the zip (`shell.c`, `sqlite3ext.h`) are not used and not kept |

Source only: no prebuilt SQLite DLL or library from anywhere, and no `winsqlite3.dll` from another system (AGENTS.md
section 4). `.gitattributes` here keeps git from changing line endings, so the files stay byte-identical to the zip's.
To check them: `python -I -c "import hashlib,sys;[print(f, hashlib.sha256(open(f,'rb').read()).hexdigest()) for f in sys.argv[1:]]" deps/sqlite/sqlite3.c deps/sqlite/sqlite3.h`
and compare with the table.

## Licence

SQLite is in the public domain (https://www.sqlite.org/copyright.html), which fits this repository's GPL-3.0-or-later
(decision D22). The notice, as it stands at the top of `sqlite3.h` and of every part of `sqlite3.c`:

    The author disclaims copyright to this source code.  In place of
    a legal notice, here is a blessing:

       May you do good and not evil.
       May you find forgiveness for yourself and forgive others.
       May you share freely, never taking more than you give.

The installer's third-party notices (`tools/installer/notice.txt`) name it.

## How it is built

One compile option set for every builder (keep them equal):

- `SQLITE_THREADSAFE=1` (SQLite's default, serialized): the database copy runs on the server's remote thread, the model
  layer's reads on the render side; each has its own connections.
- `SQLITE_OMIT_LOAD_EXTENSION=1`: no extension loading, so the bundled SQLite never calls `LoadLibrary`.
- Everything else is SQLite's default. The readers need `file:` URIs with `mode=ro&immutable=1` (they pass
  `SQLITE_OPEN_URI` themselves, so `SQLITE_USE_URI` is not needed), the online backup API, `PRAGMA data_version` and
  `PRAGMA quick_check`: all are in the default build.

The builders:

- `deps/sqlite/c5sqlite.cmake`, `c5_sqlite_into(<lib>)`: compiles `sqlite3.c` (C, warnings off) and the binder
  `server/src/common/sqlite_api.cpp` into an OBJECT library whose objects go into the given static library. Used by
  `models/CMakeLists.txt` (`c5models.lib`: the models tests and tools, `artresolve` among them) and
  `render/src/units/CMakeLists.txt` (`c5r_models.lib`: c5render's tests and tools, `cityscene` and `unitscene` among
  them, server.exe through `server/build_server.py`, and the Python builders of `server/tests/render/` that link
  `c5r_models.lib` by path). C is compiled by the project's own C++ compiler (clang-cl; cl.exe in the ASan variants).
- `server/tests/feed/sqlite_bundle.py`: the same two files for the server's Python test builders that compile
  `srv_feed_dbcopy.cpp` or `srv_remote_savemods.cpp` directly (`server/tests/feed/run_feed_test.py`,
  `run_render_events_test.py`, `server/tests/remote/test_savemods.py`).

The binder (`server/src/common/sqlite_api.h`) returns the bundled SQLite by default. The TEST key
`C5_SQLITE_SOURCE=winsqlite3` (environment) binds System32's `winsqlite3.dll` instead, only to compare the two.

## Updating

Take a newer amalgamation only from sqlite.org's download page, check its SHA3-256 against the page, replace the two
files, update the table above and the knowledge base (`research/06-tooling-and-workflows/known-crash-causes.md` K56),
and run the builders' tests (ticket 5172's acceptance lists them).
