# Task 26 - clang -Werror build of the UI-art generator

## Cause
`build_server.py` compiles vp64uiart/vp64fonts with clang-cl `/W4 /WX`; clang's /W4 includes
`-Wmissing-field-initializers`, MSVC's does not. `Exclusion{name, origin, reason}` left the `TexInfo info` member out.

## Evidence (red first)
New test `64bit/server/tests/test_ui_tools_warnings.py` before the fix: `test_vp64uiart_units_compile_without_warnings`
FAILED, `generate.cpp: rc=1 ... 3 errors generated` (lines 409, 426, 499). After fixing generate.cpp it failed again on
`package.cpp` (3 more identical sites, lines 80, 87, 119; clang stops per file, so build_server's log had only shown generate.cpp).

## Fix
All six `Exclusion{...}` initializers got an explicit `TexInfo()` (same value as before: empty header). No flag, pragma
or suppression change; build_server.py's warning flags are unchanged. No other warnings in uiart/, fonts/ or the headers
they include (ui_art_format.h / ui_art_codec.h / vp64_rename_retry.h are reached through the sources' includes).

## Guard
`build_server.py`: the argument lists moved verbatim into `vp64fonts_compile_args()` and `vp64uiart_compile_units()`
(build functions call them; behaviour identical). The test imports those, so it can never drift from the real build, and
runs clang-cl `-fsyntax-only` over every fonts/uiart unit (plus render gamefs / sqlite_api units), failing on any
non-zero exit or any "warning" text. Chosen over a copied flag list (drifts) or a full build_server run (minutes, needs
the DLL source). Skips if clang-cl / vcvars are absent. Runs in ~2 s.
Run: `PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 python -m pytest -q -p no:cacheprovider server/tests/test_ui_tools_warnings.py` (from 64bit/).

## Verification
- new test: 3 passed (was 1 failed on old code).
- cmake Release build + ctest (`c5-rc/vp64-work/t26/build_x64.cmd`): test_fonts passed (227 s); test_uiart passed on re-run (896 checks).
  On its first run in ctest, test_uiart failed 5 checks in TestThreadsDeterministic (generator exit != ok at the first run);
  direct re-run and ctest re-run both passed (896/0). Not reproduced; possibly a transient file-system race; unexplained.
- build_server.py's own functions (release): `vp64fonts.exe` and `vp64uiart.exe` compiled and linked, out under
  `c5-rc/vp64-work/t26/build/server` (script `t26/tools.py`; full build_server needs the DLL source, not run).
