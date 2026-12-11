"""Ticket 5389: the kept copy of the 3907 exports that the repository's tests read by default.

Copies six whole exports (every file under each export folder) from SOURCE (the originals, the 3907 catalogue's
RenderDoc exports) into DEST, then writes DEST/SHA256SUMS.txt (SHA-256, relative path, size) and DEST/README.txt (its
readers and originals). Copy only: it never deletes or overwrites a file whose bytes differ (it stops and names it), and
it refuses a DEST that is not under C:/ or F:/c5-64bit-work/keep/ (the kept folder, COMMON's kept-folder rule).
Nothing of it is committed (D83: game data).

    python -I render/tests/forest/make_kept_refset.py SOURCE DEST [--from EXPORT=FOLDER ...]
    e.g. SOURCE = F:/c5-64bit-work/0301/3907/exports, DEST = C:/c5-64bit-work/keep/3907-exports
    --from cities/c_ancient=C:/c5-64bit-work/<t>/x/cities/c_ancient takes that export from a rebuilt folder instead

Exit 0 done, 1 a source file missing or a differing file at DEST, 2 usage. Own code (2026-12-08).
"""
import hashlib
import os
import re
import shutil
import sys

NAMED = re.compile(r"^\d+_([0-9a-f]{8})\.(?:bin|dxbc)$")

# export -> who reads it by default
EXPORTS = {
    "units_land/L01": "c5r_forest_draw (manifest), test_unit_shadow.py",
    "units_land/L10": "test_unit_shadow.py",
    "units_sea/S01": "test_unit_shadow.py",
    "units_sea/S04": "c5r_forest_draw (manifest)",
    "cities/c_ancient": "c5r_forest_draw (manifest), test_unit_shadow.py",
    "p4_shown_all": "c5r_forest_draw (manifest)",
}
KEEP_ROOTS = ("c:/c5-64bit-work/keep/", "f:/c5-64bit-work/keep/")

README = """3907-exports - KEPT (ticket 5389, 2026-12-08). Do not remove.

Read by default (the variable still overrides):
  render/tests/forest/draw_util.cpp (ctest c5r_forest_draw, render/tests/forest/draw_test.cpp), C5R_FOREST_REF:
    the files render/evidence/0431/4551/manifest.txt names in units_land/L01, units_sea/S04, cities/c_ancient,
    p4_shown_all (and units_land/L01/draws.json as the presence check)
  server/tests/render/shadow/test_unit_shadow.py, C5_3907_EXPORTS: draws.json, draws/*/state.json and textures of
    units_land/L01, units_sea/S01, cities/c_ancient, units_land/L10
Described in research/05-graphics-composition/trees.md section 11.6.

Contents: six whole exports of the 3907 stock catalogue (0302's rdc-export --select all), {files} files,
{bytes:,} bytes. SHA256SUMS.txt lists each file's SHA-256, relative path and size.

Originals (RenderDoc exports of captures of the running game, 2026-11-14/15, instance c5h-c, RenderDoc 1.47;
D83: never committed): {source}/<export>. The captures (.rdc) are gone; their zip.xml conversions are kept in
{source}/xml (and the 3907 folder's xml/), and the exporter rebuilds an export from them alone:
  python -I tools/harness/cli.py rdc-export <stand-in>/<capture stem>.rdc <new folder> --xml-dir <conversion folder>
         --select all
  (the .rdc is read only for its name: an empty stand-in file with the capture's name serves; ticket 5389 rebuilt the
  four cities exports this way on 2026-12-08). runs/<scenario>/<frame>.json of the 3907 folder names each frame's
  capture.
Re-create this folder: python -I render/tests/forest/make_kept_refset.py <originals> <this folder>   (copy only)
Check it: python -I render/tests/forest/check_refset.py <this folder>

This kept folder is the reference. The originals' place is not complete (MC, 2026-12-08): of {source}/cities only
c_ancient (and c_renaissance if its copy finished) were copied back after the rebuild; c_industrial and c_modern exist
only as their conversions in {source}/xml (rebuild as above when needed).

History: the default was {source}, under ticket 0301's tree; the MC's F: clean-up of 2026-12-08 removed
exports/cities there and every render ctest failed c5r_forest_draw ('reference file missing'). Ticket 5389 rebuilt
the cities exports and made this kept copy.
"""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def main(argv=None):
    a = list(sys.argv[1:] if argv is None else argv)
    bases = {}
    while "--from" in a:
        i = a.index("--from")
        if i + 1 >= len(a) or "=" not in a[i + 1] or a[i + 1].split("=", 1)[0] not in EXPORTS:
            print("--from wants EXPORT=FOLDER with EXPORT one of %s" % ", ".join(EXPORTS))
            return 2
        ex, folder = a[i + 1].split("=", 1)
        bases[ex] = os.path.abspath(folder)
        del a[i:i + 2]
    if len(a) != 2:
        print(__doc__)
        return 2
    src, dst = os.path.abspath(a[0]), os.path.abspath(a[1])
    norm = dst.replace("\\", "/").lower() + "/"
    if not any(norm.startswith(r) and len(norm) > len(r) for r in KEEP_ROOTS):
        print("DEST %s is not a sub-folder of the kept folder %s" % (dst, " or ".join(KEEP_ROOTS)))
        return 2
    plan = []
    for ex in EXPORTS:
        base = bases.get(ex, os.path.join(src, ex))
        if not os.path.isfile(os.path.join(base, "draws.json")):
            print("MISSING export %s (no draws.json)" % base)
            return 1
        for dirpath, _dirs, files in os.walk(base):
            for f in files:
                p = os.path.join(dirpath, f)
                plan.append((p, ex + "/" + os.path.relpath(p, base).replace("\\", "/")))
    sums, total = [], 0
    for p, rel in sorted(plan, key=lambda x: x[1]):
        d = os.path.join(dst, rel)
        size = os.path.getsize(p)
        if os.path.exists(d):
            if os.path.getsize(d) != size:
                print("DIFFERS at DEST, not overwritten: %s" % d)
                return 1
            h = sha256(d)
        else:
            # one read of the source (the originals sit on a slow disk); the copy is hashed on DEST
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copyfile(p, d + ".part")
            if os.path.getsize(d + ".part") != size:
                print("copy of %s is short" % rel)
                return 1
            h = sha256(d + ".part")
            os.replace(d + ".part", d)
        # the exporter names a data file <resource id>_<first 8 hex of its SHA-256><ext>: the bytes must match the name
        m = NAMED.match(os.path.basename(rel))
        if m and not h.startswith(m.group(1)):
            print("%s: SHA-256 %s does not match its name" % (rel, h[:8]))
            return 1
        sums.append("%s  %s  %d" % (h, rel, size))
        total += size
    with open(os.path.join(dst, "SHA256SUMS.txt"), "w", newline="\n") as f:
        f.write("\n".join(sums) + "\n")
    with open(os.path.join(dst, "README.txt"), "w", newline="\n") as f:
        f.write(README.format(files=len(sums), bytes=total, source=src.replace("\\", "/")))
    print("kept %d files, %d bytes of %d exports in %s" % (len(sums), total, len(EXPORTS), dst))
    return 0


if __name__ == "__main__":
    sys.exit(main())
