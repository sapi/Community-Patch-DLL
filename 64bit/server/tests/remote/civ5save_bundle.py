"""The .Civ5Save container for the server's Python test builders (ticket 5245, written 2026-12-05).

server/src/remote/srv_remote_savemods.cpp finds a loaded save among the saves and reads its pieces through
server/src/srv_civ5save.cpp, which links zlib 1.2.3 (deps/third-party.lock `[zlib]`, the tarball server/build_server.py
unpacks). A unit test that links srv_remote_savemods.cpp links these as well; this module compiles them once per output
folder and compiler and returns the object files:

    objs = civ5save_bundle.objects('clang', clang_cl_path, env, out_dir)             # clang-cl x64 /O2 (as the server)
    objs = civ5save_bundle.objects('asan', cl_path, env, out_dir, crt='/MT')         # MSVC cl /fsanitize=address /Od

zlib's C files are compiled as published with warnings off; srv_civ5save.cpp at /W3 /WX as the server's own code. The
zlib tarball comes from tools/x64-dll/thirdparty.py (its cache; offline when it is there). An object is rebuilt when its
source or the flags changed (a stamp beside it). Raises RuntimeError naming the failing compile. Python standard library.
"""
import hashlib
import importlib.util
import subprocess
import tarfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
CIV5SAVE_CPP = REPO / 'server' / 'src' / 'srv_civ5save.cpp'
CIV5SAVE_H = REPO / 'server' / 'src' / 'srv_civ5save.h'
# zlib 1.2.3's library sources, as server/build_server.py ZLIB_C (no gz file API)
ZLIB_C = ['adler32', 'compress', 'crc32', 'deflate', 'infback', 'inffast', 'inflate', 'inftrees', 'trees', 'uncompr',
          'zutil']
NOWIN = 0x08000000  # CREATE_NO_WINDOW


def _thirdparty():
    spec = importlib.util.spec_from_file_location('thirdparty', REPO / 'tools' / 'x64-dll' / 'thirdparty.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def zlib_source(out):
    """The verified zlib tarball unpacked under <out>/zlib (once); returns the source folder."""
    tp = _thirdparty()
    e = tp.read_lock()['zlib']
    tgz = tp.ensure('zlib')
    root = Path(out) / 'zlib'
    src = root / f'zlib-{e["version"]}'
    stamp = root / ('.verified-' + e['sha256'].lower()[:16])
    if not stamp.exists():
        root.mkdir(parents=True, exist_ok=True)
        with tarfile.open(tgz, 'r:gz') as tf:
            tf.extractall(root, filter='data')  # no absolute paths, no links out of the tree, no special files
        stamp.write_text(e['sha256'].lower() + '\n')
    if not (src / 'deflate.c').exists():
        raise RuntimeError(f'unpacked zlib at {src} has no deflate.c')
    return src


def _flags(kind, crt, zsrc):
    if kind == 'clang':
        c = ['-m64', '/nologo', '/c', crt, '/O2', '/Zi', '/W0', '/DNDEBUG', '/D_CRT_SECURE_NO_WARNINGS',
             '/D_CRT_NONSTDC_NO_DEPRECATE']
        cpp = ['-m64', '/nologo', '/c', crt, '/O2', '/Zi', '/EHsc', '/std:c++14', '/W3', '/WX',
               '/D_CRT_SECURE_NO_WARNINGS', f'/I{zsrc}', f'/I{REPO / "server" / "src"}']
    elif kind == 'asan':
        c = ['/nologo', '/c', crt, '/Od', '/Oy-', '/Zi', '/W0', '/fsanitize=address', '/D_CRT_SECURE_NO_WARNINGS',
             '/D_CRT_NONSTDC_NO_DEPRECATE']
        cpp = ['/nologo', '/c', crt, '/Od', '/Oy-', '/Zi', '/EHsc', '/std:c++14', '/W3', '/utf-8', '/fsanitize=address',
               '/D_CRT_SECURE_NO_WARNINGS', f'/I{zsrc}', f'/I{REPO / "server" / "src"}']
    else:
        raise ValueError(kind)
    return c, cpp


def objects(kind, compiler, env, out, crt='/MD'):
    """Compile zlib's C files and srv_civ5save.cpp for `kind` ('clang' or 'asan') and the C runtime `crt` ('/MD' or
    '/MT') into <out>/civ5save-<kind>[-mt]/; return the .obj paths."""
    if crt not in ('/MD', '/MT'):
        raise ValueError(crt)
    zsrc = zlib_source(out)
    odir = Path(out) / (f'civ5save-{kind}' + ('-mt' if crt == '/MT' else ''))
    odir.mkdir(parents=True, exist_ok=True)
    cflags, cppflags = _flags(kind, crt, zsrc)
    jobs = [(zsrc / (n + '.c'), cflags + [f'/I{zsrc}'], '/TC', ()) for n in ZLIB_C]
    jobs.append((CIV5SAVE_CPP, cppflags, '/TP', (CIV5SAVE_H,)))
    res = []
    for src, fl, lang, deps in jobs:
        obj = odir / (src.stem + '.obj')
        h = hashlib.sha256()
        for part in [str(compiler)] + fl:
            h.update(part.encode() + b'\0')
        for f in (src,) + tuple(deps):
            h.update(f.read_bytes())
        stamp = obj.with_suffix('.stamp')
        key = h.hexdigest()
        if obj.exists() and stamp.exists() and stamp.read_text() == key:
            res.append(obj)
            continue
        cmd = [str(compiler)] + fl + [f'/Fo{obj}', f'/Fd{odir / "civ5save.pdb"}', lang, str(src)]
        cp = subprocess.run(cmd, capture_output=True, text=True, errors='replace', env=env, cwd=str(odir),
                            creationflags=NOWIN)
        if cp.returncode != 0 or not obj.exists():
            raise RuntimeError(f'{src.name} ({kind}) failed: {(cp.stdout + cp.stderr).strip()[-3000:]}')
        stamp.write_text(key)
        res.append(obj)
    print(f'civ5save bundle ({kind}, {crt}): {len(res)} objects in {odir}')
    return res
