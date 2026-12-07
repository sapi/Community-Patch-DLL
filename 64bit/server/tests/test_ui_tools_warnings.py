"""vp64uiart/vp64fonts compile clean under the release build's own compiler flags (task 26).

Run: PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 python -I -m pytest -q -p no:cacheprovider server/tests/test_ui_tools_warnings.py

The cmake/MSVC builds of uiart/ and fonts/ never raised -Wmissing-field-initializers, but server/build_server.py
compiles both tools with clang-cl /W4 /WX, which does; the installer build broke on it. This test takes the argument
lists from build_server.py itself (vp64fonts_compile_args, vp64uiart_compile_units), so they cannot drift, and runs
every unit with -fsyntax-only (no object files, so no output folder is needed). It is skipped where clang-cl or the
Visual Studio environment is absent.
"""
from __future__ import annotations

import concurrent.futures
import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location('build_server_t26', REPO / 'server' / 'build_server.py')
bs = importlib.util.module_from_spec(_spec)
sys.modules['build_server_t26'] = bs
_spec.loader.exec_module(bs)

OUT = Path(tempfile.gettempdir()) / 'vp64-t26-out' / 'x'   # only used to shape the reproducible-path arguments


@pytest.fixture(scope='module')
def env():
    if not Path(bs.x64build.CLANG_CL).exists():
        pytest.skip('clang-cl is not installed')
    cache = Path(tempfile.gettempdir()) / 'vp64-t26-out' / 'vcvars-env.json'
    cache.parent.mkdir(parents=True, exist_ok=True)
    try:
        return bs.x64build.repro_env(bs.x64build.load_vcvars_env(lambda *a, **k: None, cache))
    except BaseException as e:   # die() exits when vcvars64.bat is missing
        pytest.skip(f'no Visual Studio environment: {e}')


def _check(args, src, env):
    cwd, rel = bs.x64build.source_cwd(src, bs.REPO)
    cp = subprocess.run([str(bs.x64build.CLANG_CL)] + args + ['-fsyntax-only', rel], capture_output=True, text=True,
                        errors='replace', env=env, cwd=cwd)
    return src, cp.returncode, (cp.stdout + cp.stderr).strip()


def _problems(jobs, env):
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, min(8, os.cpu_count() or 4))) as pool:
        results = list(pool.map(lambda j: _check(j[0], j[1], env), jobs))
    return [f'{src.name}: rc={rc}\n{text}' for src, rc, text in results if rc != 0 or 'warning' in text]


def test_the_tools_warning_flags_are_the_strict_ones():
    base, units = bs.vp64uiart_compile_units('release', OUT)
    assert '/WX' in bs.vp64fonts_compile_args('release', OUT)
    own = [c for c, extra in units if c.parent.parent.name in ('uiart', 'fonts')]
    assert own and all('/WX' in dict(units)[c] for c in own)


def test_vp64fonts_units_compile_without_warnings(env):
    args = bs.vp64fonts_compile_args('release', OUT)
    jobs = [(args, c) for c in sorted((bs.REPO / 'fonts' / 'src').glob('*.cpp'))]
    assert jobs
    assert not _problems(jobs, env)


def test_vp64uiart_units_compile_without_warnings(env):
    base, units = bs.vp64uiart_compile_units('release', OUT)
    jobs = [(base + extra, c) for c, extra in units if c.suffix == '.cpp']
    assert jobs
    assert not _problems(jobs, env)
