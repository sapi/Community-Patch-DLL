# fonts/ - vp64fonts: the interface fonts at 2x and 4x (x64 tree only)

`vp64fonts.exe` rebuilds the six Tw Cen MT interface fonts of Civilization V at twice their resolution (or four and
twice with `--scale 4`), from the player's own install and without any font file. The VP64 installer runs it after the
install for the UI sizes ticked (`--scale 2` for 1.25x to 2x, `--scale 4` when 2.5x or 3x is ticked) and places the
result as a package folder that the game loads. Design and measurements:
`research/05-graphics-composition/ui-fonts-2x.md`.

## What it does

1. Reads `<game>\Resource\DX9\UITextures.fpk` and `<game>\Assets\UI\Fonts\Tw Cent MT\TwCenMT{14,16,18,20,22,24}.ggxml`.
2. Checks them (exit 3 for a missing input, exit 4 for one not in the expected form): five textures per font (plain,
   Base, Shadow, Stroke, Soft), every texture the size the `.ggxml` declares, every glyph rectangle inside it, a Base layer
   with ink, at least one glyph the fit can score.
3. Rebuilds the outlines of the glyphs from the 24 pt bitmaps (`Outline`, with the shared top and bottom of capitals and
   digits), fits scale and a shift per glyph to each font's own 1x Base layer (`FitFont`), moves each glyph across to its
   design place in its advance (`PlaceByDesign`: the 1x bitmaps sit on whole pixels, up to half a pixel off; the mean place
   per point over the six fonts averages that out, so a glyph centred by design is centred at 2x, and no ink is pushed out
   of the glyph's rectangle), fits the Shadow, Soft and Stroke formulas to the game's 1x layers (`FitEffects`), and draws the
   2x Base and the three effect layers from it.
   With `--scale 4` it also draws them at 4x from the same fit and effect parameters (both fits run once).
   The fit runs at every install; nothing is cached or saved between runs.
4. Refuses a fit whose median per-glyph rmse is above 30 (exit 4): the glyphs are not the shapes the program expects.
5. Writes every texture as an A8 DDS: the game file's own header with 2x size and two levels, level 0 the 2x layer,
   level 1 the game's own 1x texture byte for byte. With `--scale 4`: 4x size and three levels, level 0 the 4x layer,
   level 1 the 2x layer (byte for byte what `--scale 2` writes as its level 0), level 2 the game's 1x texture.

## Output

```
<out>\files.txt                                    <relative path> TAB <sha256>, sorted, not listing itself
<out>\VP64_HiDPI_Fonts\VP64_HiDPI_Fonts_{0,1,2}.Civ5Pkg   BaseGame/050, Expansion1/150, Expansion2/250
<out>\VP64_HiDPI_Fonts\Fonts\<src>                 the textures the six .ggxml name
```

The names and layout are the same at both scales; the `.Civ5Pkg` files are identical.

### The 4x chain

The game's sampler picks the mip level by itself as the UI scale changes (1x samples the game's own 1x level, 2x the 2x
level). For the UI scales 2.5x and 3x the glyphs need a level above 2x, and mip levels must halve, so `--scale 4` gives
4x + 2x + 1x (each texture four times the bytes of its 2x level on top). The 4x level is the 2x recipe at K = 4: the Base
from the fitted outline with 4 x 4 samples per texture pixel and the capitals' band snapped to a whole 4x pixel; Shadow
offset 4 px, Soft sigma x 4, Stroke r x 4 (done in tiles, `StrokeTiled`, which gives `Stroke`'s pixels in bounded memory).

It is written into `<out>.partial` and renamed to `<out>` at the end, so `<out>` holds all of it or does not exist. A
refused rename (an antivirus scan holding a file just written: Windows refuses to rename a folder while a file in it is
open) is tried again with VP64's one rename retry, each try a `cannot rename yet (error N: text), retry i of n in w ms`
line in the log (`RenameWithRetry`; the installer's own retry logs `LOUD: rename refused ...` instead). The count and the
interval (25 tries, 200 ms apart, about 5 s) are defined in one place only, `64bit/common/include/vp64_rename_retry.h`,
which the installer's `install.iss` #includes too; change them there and nowhere else
(`tools/installer/tests/test_rename_retry.py` fails on a copy anywhere else).
On any non-zero exit `<out>` and `<out>.partial` hold nothing this program wrote. An existing `<out>` or `<out>.partial`
is refused (exit 5) and left alone; the parent of `<out>` must exist.

## Command line

```
vp64fonts.exe --game <install folder> --out <new folder> [--scale 2|4] [--threads N] [--log <file>]
```

`--scale` is 2 (the default) or 4; anything else is a usage error (exit 2). `--scale 2` writes exactly what the program
wrote before the option existed. A 4x run fails where a 2x run fails, with the same exit code.

`--log <file>` also writes the whole text of the run (the same lines that go to stdout, or to stderr on a failure, ending in the
`error: ...` reason) to that file, UTF-8, when the run ends, success or failure. The installer uses it, because it starts the
program hidden and cannot read its output. The file must be outside `--out` and is never shipped (it can name files and sizes
of the player's install). A log that cannot be written does not change the exit code; a usage error (exit 2) is only on stderr.

`--threads` defaults to all hardware threads (0). The result does not depend on it. The program prints, per font, the
fit (median and 90th percentile rmse, scale), the fitted effect parameters (`shadowOp softSigma softGain strokeR`) and the
times (with `--scale 4` also the 4x render), then the total.

| Exit | Meaning |
|---|---|
| 0 | done |
| 2 | usage |
| 3 | an input is missing or cannot be read (pack, a `.ggxml`, a texture the `.ggxml` names) |
| 4 | an input is not in the expected form, or the fit is worse than the guard |
| 5 | the output cannot be written, or `<out>` / `<out>.partial` exists |

## Files

| Path | What |
|---|---|
| `include/vp64_fonts.h` | All types and entry points |
| `src/fpk.cpp`, `src/dds.cpp` | The pack index; DDS read (plain and block-tagged), A8 write with mip levels |
| `src/imageops.cpp` | Cubic zoom, Gaussian, distance transform, bilinear sampling, box average, shift |
| `src/ggxml.cpp` | The `.ggxml` subset the fonts use |
| `src/outline.cpp`, `src/fit.cpp`, `src/placement.cpp`, `src/effects.cpp` | Outlines, the registration fit, the design placement across the advance, the effect formulas and their fit |
| `src/sha256.cpp` | SHA-256 for `files.txt` (own code, known-answer tests) |
| `src/generate.cpp`, `src/main.cpp` | `RunGenerator`, `ParseCommandLine`; the program |
| `tests/` | The tests and the synthetic install builder (`synth_font.*`) |
| `test_asan.py` | The tests under MSVC `/fsanitize=address`, with a canary that must be caught |

## Tests

```
python ipc/build.py --arch x64 --target test_fonts
build/x64/Release/fonts/test_fonts.exe build/x64/Release/fonts/scratch
python fonts/test_asan.py
```

The tests use a synthetic install made by `tests/synth_font.cpp` (drawn shapes, no game data); the end-to-end tests run
the whole generator on it, with the failure cases: missing pack or font, a texture of another size, a glyph outside its
texture, a blank Base, no scorable glyph, a fit that is too bad, an existing output, an output that cannot be written
(also with a test-only fault seam in `GenArgs::failAfterWrites`, which the program never sets). The `--scale 2` output
of the synthetic install is pinned (its `files.txt`, which holds every file's SHA-256); a `--scale 4` run must hold that
output as its levels 1 and 2, and fails where a 2x run fails. The full suite takes about two minutes, most of it one
single-threaded full run that must equal the all-threads run byte for byte.

## What it never does

It never writes inside the game folder and never keeps anything between runs. Nothing derived from the game (a glyph, a
texture, a picture, a fitted number) is committed or shipped: the tests use the synthetic install only, and the
program's output exists only on the player's machine (rule G2 of `CONTRIBUTING.md`).
