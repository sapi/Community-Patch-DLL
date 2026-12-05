# deps/sqlite/c5sqlite.cmake - the bundled SQLite for the CMake builders (ticket 5172, K56, fork #43). Written
# 2026-12-03 for this repository (GPL-3.0-or-later; SQLite itself is public domain, deps/sqlite/README.md).
#
# Included by models/CMakeLists.txt (c5models) and render/src/units/CMakeLists.txt (c5r_models). It compiles
# deps/sqlite/sqlite3.c (the official amalgamation, unchanged) and the binder server/src/common/sqlite_api.cpp into an
# OBJECT library whose objects go INTO the given static library, so every program that links c5models.lib or
# c5r_models.lib by path (server.exe through server/build_server.py, the Python test builders of server/tests/render/)
# gets SQLite without naming another library.
#
#   c5_sqlite_into(<static library target>)
#
# C is compiled with the C++ compiler of the project (clang-cl normally, cl.exe in the ASan variants), so the toolchain
# stays the one of decision D15. The SQLite compile options are the C5_SQLITE_DEFINES below; README.md says why.

get_filename_component(C5_SQLITE_DIR "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(C5_SQLITE_REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT CMAKE_C_COMPILER_LOADED)
    if(NOT CMAKE_C_COMPILER)
        set(CMAKE_C_COMPILER "${CMAKE_CXX_COMPILER}")
    endif()
    enable_language(C)
endif()

set(C5_SQLITE_DEFINES SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION=1)

function(c5_sqlite_into lib)
    set(obj ${lib}_sqlite)
    add_library(${obj} OBJECT "${C5_SQLITE_DIR}/sqlite3.c" "${C5_SQLITE_REPO}/server/src/common/sqlite_api.cpp")
    target_compile_definitions(${obj} PRIVATE ${C5_SQLITE_DEFINES})
    # sqlite3.c: SQLite's own code, compiled as published with warnings off. sqlite_api.cpp: our code, warnings as
    # errors as the rest of the library (cl.exe in the ASan variants builds at /W3 without /WX, as models' set does).
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        target_compile_options(${obj} PRIVATE $<$<COMPILE_LANGUAGE:C>:/W0> $<$<COMPILE_LANGUAGE:CXX>:/W3 /EHsc>)
    else()
        target_compile_options(${obj} PRIVATE $<$<COMPILE_LANGUAGE:C>:/W0>
                               $<$<COMPILE_LANGUAGE:CXX>:/W4 /WX -Wno-unused-parameter /EHsc>)
    endif()
    target_sources(${lib} PRIVATE $<TARGET_OBJECTS:${obj}>)
endfunction()
