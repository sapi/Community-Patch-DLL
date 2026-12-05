"""The bundled SQLite for the server's Python test builders (ticket 5172, K56; written 2026-12-03).

server/src/feed/srv_feed_dbcopy.cpp and server/src/remote/srv_remote_savemods.cpp take SQLite from the binder
server/src/common/sqlite_api.cpp, which links the official amalgamation deps/sqlite/sqlite3.c (public domain;
deps/sqlite/README.md). A builder that compiles either source compiles these two as well; this module does it once per
output folder and compiler and returns the object files:

    objs = sqlite_bundle.objects('clang', clang_cl_path, env, out_dir)      # clang-cl x64 /O2 (the server's toolchain)
    objs = sqlite_bundle.objects('asan', cl_path, env, out_dir)             # MSVC cl /fsanitize=address /Od
    objs = sqlite_bundle.objects('asan', cl_path, env, out_dir, crt='/MT')  # for a program built with the static CRT

The SQLite defines are those of deps/sqlite/c5sqlite.cmake (DEFINES below; keep the two equal). sqlite3.c is compiled
as published with warnings off; sqlite_api.cpp at /W4 /WX (clang) as the code that uses it. An object is rebuilt when
its source, the binder header or the flags changed (a stamp beside it). Raises RuntimeError naming the failing compile.
Python standard library.
"""
import hashlib
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SQLITE_DIR = REPO / 'deps' / 'sqlite'
SQLITE_C = SQLITE_DIR / 'sqlite3.c'
API_CPP = REPO / 'server' / 'src' / 'common' / 'sqlite_api.cpp'
API_H = REPO / 'server' / 'src' / 'common' / 'sqlite_api.h'
DEFINES = ['SQLITE_THREADSAFE=1', 'SQLITE_OMIT_LOAD_EXTENSION=1']   # = C5_SQLITE_DEFINES of c5sqlite.cmake
NOWIN = 0x08000000  # CREATE_NO_WINDOW


def _flags(kind, crt):
    d = [f'/D{x}' for x in DEFINES]
    if kind == 'clang':
        c = ['-m64', '/nologo', '/c', crt, '/O2', '/Zi', '/W0'] + d
        cpp = ['-m64', '/nologo', '/c', crt, '/O2', '/Zi', '/EHsc', '/std:c++14', '/W4', '/WX',
               '-Wno-unused-parameter'] + d
    elif kind == 'asan':
        c = ['/nologo', '/c', crt, '/Od', '/Oy-', '/Zi', '/W0', '/fsanitize=address'] + d
        cpp = ['/nologo', '/c', crt, '/Od', '/Oy-', '/Zi', '/EHsc', '/std:c++14', '/W3', '/utf-8',
               '/fsanitize=address'] + d
    else:
        raise ValueError(kind)
    return c, cpp


def objects(kind, compiler, env, out, crt='/MD'):
    """Compile sqlite3.c and sqlite_api.cpp for `kind` ('clang' or 'asan') and the C runtime `crt` ('/MD', the
    default, or '/MT' for a program built with the static runtime) into <out>/sqlite-<kind>[-mt]/; return the two .obj
    paths."""
    if crt not in ('/MD', '/MT'):
        raise ValueError(crt)
    odir = Path(out) / (f'sqlite-{kind}' + ('-mt' if crt == '/MT' else ''))
    odir.mkdir(parents=True, exist_ok=True)
    cflags, cppflags = _flags(kind, crt)
    res = []
    for src, fl, lang in ((SQLITE_C, cflags, '/TC'), (API_CPP, cppflags, '/TP')):
        obj = odir / (src.stem + '.obj')
        h = hashlib.sha256()
        for part in [str(compiler)] + fl:
            h.update(part.encode() + b'\0')
        for f in (src, API_H) if src == API_CPP else (src,):
            h.update(f.read_bytes())
        stamp = obj.with_suffix('.stamp')
        key = h.hexdigest()
        if obj.exists() and stamp.exists() and stamp.read_text() == key:
            res.append(obj)
            continue
        cmd = [str(compiler)] + fl + [f'/Fo{obj}', f'/Fd{odir / "sqlite.pdb"}', lang, str(src)]
        cp = subprocess.run(cmd, capture_output=True, text=True, errors='replace', env=env, cwd=str(odir),
                            creationflags=NOWIN)
        print(f'compile {src.name} ({kind}): rc={cp.returncode}')
        if cp.returncode != 0 or not obj.exists():
            raise RuntimeError(f'{src.name} ({kind}) failed: {(cp.stdout + cp.stderr).strip()[-3000:]}')
        stamp.write_text(key)
        res.append(obj)
    return res
