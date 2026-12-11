"""Ticket 5389: is a 3907 reference set (the catalogue's RenderDoc exports) whole?

For every export folder under ROOT that holds a draws.json (or only the ones named), it reads every draw's state.json and
checks that each file the state names (buffers, textures, shaders: every "file" key) exists under the export, with the
recorded "size" where the state gives one. It also checks the forest test manifest (render/evidence/0431/4551/
manifest.txt): every file a manifest line names must exist with the size the line gives. File names, sizes and counts
only: no bytes of the capture are read beyond the JSON (D83).

    python -I render/tests/forest/check_refset.py ROOT [--export units_land/L01 ...] [--manifest FILE] [--json OUT]

Exit 0 when nothing is missing, 1 when something is (each missing file is listed), 2 on usage. Own code (2026-12-08).
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
MANIFEST = os.path.join(REPO, "render", "evidence", "0431", "4551", "manifest.txt")


def files_in(node, out):
    """Every {"file": ..., "size"?: ...} under a state.json node."""
    if isinstance(node, dict):
        f = node.get("file")
        if isinstance(f, str):
            out.append((f, node.get("size") if isinstance(node.get("size"), int) else None))
        for v in node.values():
            files_in(v, out)
    elif isinstance(node, list):
        for v in node:
            files_in(v, out)


def exports_under(root):
    found = []
    for dirpath, dirnames, filenames in os.walk(root):
        if "draws.json" in filenames:
            found.append(os.path.relpath(dirpath, root).replace("\\", "/"))
            dirnames[:] = []   # an export's own sub-folders hold no export
        dirnames[:] = [d for d in dirnames if d != "xml"]
    return sorted(found)


def check_export(root, ex):
    base = os.path.join(root, ex)
    res = {"export": ex, "draws": 0, "files": 0, "missing": [], "wrong_size": []}
    try:
        idx = json.load(open(os.path.join(base, "draws.json")))
    except (OSError, ValueError) as e:
        res["missing"].append("draws.json (%s)" % type(e).__name__)
        return res
    seen = {}
    for d in idx.get("draws", []):
        res["draws"] += 1
        sp = os.path.join(base, d["dir"], "state.json")
        try:
            s = json.load(open(sp))
        except (OSError, ValueError) as e:
            res["missing"].append("%s/state.json (%s)" % (d["dir"], type(e).__name__))
            continue
        lst = []
        files_in(s, lst)
        for f, size in lst:
            if f not in seen or (seen[f] is None and size is not None):
                seen[f] = size
    for f, size in sorted(seen.items()):
        p = os.path.join(base, f)
        res["files"] += 1
        if not os.path.isfile(p):
            res["missing"].append(f)
        elif size is not None and os.path.getsize(p) != size:
            res["wrong_size"].append("%s (%d, want %d)" % (f, os.path.getsize(p), size))
    return res


def check_manifest(root, path):
    res = {"manifest": path, "exports": [], "files": 0, "missing": [], "wrong_size": []}
    ex = None
    seen = set()
    for line in open(path, encoding="utf-8"):
        w = line.split()
        if not w or w[0].startswith("#"):
            continue
        if w[0] == "export":
            ex = w[1]
            res["exports"].append(ex)
            continue
        refs = []
        if w[0] == "shaders":
            refs = [(w[1], None), (w[2], None)]
        elif w[0] == "draw":
            k = {w[i]: i for i in range(len(w))}
            refs = [(w[k["cb1"] + 1], 240), (w[k["cb7"] + 1], 1440), (w[k["vb"] + 1], int(w[k["vb"] + 2])),
                    (w[k["ib"] + 1], int(w[k["ib"] + 2]))]
            for t in range(9):
                f = w[k["t%d" % t] + 1]
                if f != "-":
                    refs.append((f, None))
        for f, size in refs:
            key = (ex, f)
            if key in seen:
                continue
            seen.add(key)
            res["files"] += 1
            p = os.path.join(root, ex, f)
            if not os.path.isfile(p):
                res["missing"].append("%s/%s" % (ex, f))
            elif size is not None and os.path.getsize(p) != size:
                res["wrong_size"].append("%s/%s (%d, want %d)" % (ex, f, os.path.getsize(p), size))
    return res


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("root", help="the reference set's root (the folder holding units_land, units_sea, cities, p4_*)")
    ap.add_argument("--export", action="append", default=[], help="check only this export (repeatable)")
    ap.add_argument("--manifest", default=MANIFEST, help="the forest test manifest (default the repository's)")
    ap.add_argument("--json", help="also write the result here")
    a = ap.parse_args(argv)
    if not os.path.isdir(a.root):
        print("not a folder: %s" % a.root)
        return 2
    exports = a.export or exports_under(a.root)
    out = {"root": a.root, "exports": [check_export(a.root, e) for e in exports],
           "forest_manifest": check_manifest(a.root, a.manifest)}
    bad = 0
    for r in out["exports"] + [out["forest_manifest"]]:
        name = r.get("export") or "forest manifest"
        n = len(r["missing"]) + len(r["wrong_size"])
        bad += n
        print("%-28s %5s draws %6d files  %s" % (name, r.get("draws", "-"), r["files"],
                                                "OK" if not n else "%d MISSING, %d WRONG SIZE" % (len(r["missing"]), len(r["wrong_size"]))))
        for f in (r["missing"] + r["wrong_size"])[:8]:
            print("    %s" % f)
        if n > 8:
            print("    ... %d more" % (n - 8))
    print("TOTAL: %d exports, %s" % (len(exports), "complete" if not bad else "%d files missing or wrong" % bad))
    if a.json:
        with open(a.json, "w", newline="\n") as f:
            json.dump(out, f, indent=1)
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())
