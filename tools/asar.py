#!/usr/bin/env python3
"""List or extract an Electron ASAR archive without running anything from it.

  asar.py list APP.asar [--depth N]                 directory sizes down to depth N
  asar.py extract APP.asar OUTDIR [--include P]...   write files whose path starts with P
                                [--exclude P]...     (default: everything)

Files marked "unpacked" live beside the archive in APP.asar.unpacked and are copied
from there. Paths are checked so nothing is written outside OUTDIR.
"""
import argparse
import collections
import json
import os
import struct
import sys
from pathlib import Path


def read_header(path):
    with open(path, "rb") as f:
        _, header_size, _, json_len = struct.unpack("<IIII", f.read(16))
        header = json.loads(f.read(json_len).decode("utf-8"))
    return header, 8 + header_size


def walk(node, prefix=""):
    for name, child in node.get("files", {}).items():
        p = f"{prefix}{name}"
        if "files" in child:
            yield from walk(child, p + "/")
        elif "link" not in child:
            yield p, child


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("list"); s.add_argument("asar"); s.add_argument("--depth", type=int, default=2)
    s = sub.add_parser("extract"); s.add_argument("asar"); s.add_argument("outdir")
    s.add_argument("--include", action="append", default=[])
    s.add_argument("--exclude", action="append", default=[])
    a = ap.parse_args()

    header, base = read_header(a.asar)
    files = list(walk(header))

    if a.cmd == "list":
        sizes, counts = collections.Counter(), collections.Counter()
        for p, meta in files:
            key = "/".join(p.split("/")[:a.depth])
            sizes[key] += int(meta.get("size", 0))
            counts[key] += 1
        print(f"{len(files)} files")
        for key, size in sizes.most_common(60):
            print(f"{size / 1e6:9.2f} MB  {counts[key]:6d} files  {key}")
        return

    out = Path(a.outdir).resolve()
    out.mkdir(parents=True, exist_ok=True)
    unpacked_root = Path(a.asar + ".unpacked")
    written = 0
    with open(a.asar, "rb") as f:
        for p, meta in files:
            if a.include and not any(p.startswith(i) for i in a.include):
                continue
            if any(p.startswith(e) for e in a.exclude):
                continue
            dest = (out / p).resolve()
            if out not in dest.parents:
                print(f"skipped unsafe path: {p}", file=sys.stderr)
                continue
            dest.parent.mkdir(parents=True, exist_ok=True)
            if meta.get("unpacked"):
                src = unpacked_root / p
                if not src.is_file():
                    continue
                data = src.read_bytes()
            else:
                f.seek(base + int(meta["offset"]))
                data = f.read(int(meta["size"]))
            dest.write_bytes(data)
            written += 1
    print(f"wrote {written} files to {out}")


if __name__ == "__main__":
    sys.exit(main())
