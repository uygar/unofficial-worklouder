#!/usr/bin/env python3
"""Write out the original sources embedded in a JavaScript source map.

  sourcemap_sources.py FILE.js.map OUTDIR [--all]

Bundlers can embed each original file in the map's `sourcesContent`. By default only
the package's own files are written; --all also writes the bundled dependencies
(anything with node_modules in its path). Paths are checked so nothing is written
outside OUTDIR.
"""
import argparse
import json
import os
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("map")
    ap.add_argument("outdir")
    ap.add_argument("--all", action="store_true")
    a = ap.parse_args()

    with open(a.map, encoding="utf-8") as f:
        m = json.load(f)
    sources = m.get("sources", [])
    contents = m.get("sourcesContent") or []
    out = os.path.abspath(a.outdir)
    written = skipped = 0
    for src, content in zip(sources, contents):
        if not content or (not a.all and "node_modules" in src):
            skipped += 1
            continue
        rel = src
        while rel.startswith(("../", "./", "/")):
            rel = rel.split("/", 1)[1]
        rel = rel.replace("webpack://", "").replace("\\", "/")
        dest = os.path.abspath(os.path.join(out, rel))
        if not dest.startswith(out + os.sep):
            print(f"skipped unsafe path: {src}", file=sys.stderr)
            continue
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "w", encoding="utf-8") as f:
            f.write(content)
        written += 1
    print(f"{len(sources)} sources in map, wrote {written}, skipped {skipped}")
    if not contents:
        print("this map carries no sourcesContent", file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
