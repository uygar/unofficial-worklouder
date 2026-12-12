#!/usr/bin/env python3
"""Derive function names for the stripped app image.

Sources of names, most reliable first:
  rom   ESP32-S3 ROM symbols from the SDK's esp32s3.rom*.ld files (exact addresses).
  sig   A C++ signature string the function passes to an assert/error check
        (compilers emit __PRETTY_FUNCTION__ for these), e.g.
        "void worklouder::wl_io::init_encoder_gpio()".
  log   The vendor logger call pattern: function-name string in a14 followed by a
        source-file string in a12. Names the function "<file stem>__<name>".

Outputs a TSV (address, kind, name, comment) and the list of function start addresses.

Usage: python3 -I make_names.py --rom-ld DIR --names OUT.tsv --starts OUT.txt [--app APP.bin]
"""
import argparse
import collections
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from xref import App  # noqa: E402

FILE_RE = re.compile(r"([\w\-]+)\.(?:cpp|c|cc|tpp|hpp|h)$")
IDENT_RE = re.compile(r"^[A-Za-z_~][A-Za-z0-9_~]{2,60}$")
TOKEN_RE = re.compile(r"^[\w:<>\*&,~{}]+$")
ROM_RE = re.compile(r"^\s*(?:PROVIDE\s*\(\s*)?(\w+)\s*=\s*(0x[0-9a-fA-F]+)")


def insn_len(b0):
    op0 = b0 & 0x0F
    if op0 in (0xE, 0xF):
        return 4  # ESP32-S3 vector extension
    if 0x8 <= op0 <= 0xD:
        return 2  # density (narrow) instructions
    return 3


def l32r_loads(app, start, end):
    """Linear decode of one function; yields (pc, register, literal value)."""
    off = app.v2o(start)
    d = app.data
    pc = start
    for seg_addr, seg_size, _ in app.segs:  # the last function of a segment ends with it
        if seg_addr <= start < seg_addr + seg_size:
            end = min(end, seg_addr + seg_size)
    while pc < end - 2:
        b0 = d[off + (pc - start)]
        if b0 & 0x0F == 0x01:
            imm = d[off + (pc - start) + 1] | (d[off + (pc - start) + 2] << 8)
            target = (((pc + 3) & ~3) + ((imm | ~0xFFFF) << 2)) & 0xFFFFFFFF
            val = app.u32(target)
            if val is not None:
                yield pc, b0 >> 4, val
        pc += insn_len(b0)


def rodata_str(app, val):
    if not (0x3C000000 <= val < 0x3E000000):
        return None
    s = app.cstr(val, 300)
    if not s or len(s) < 3 or any(ord(c) < 32 or ord(c) > 126 for c in s):
        return None
    return s


def is_signature(s):
    """True for __PRETTY_FUNCTION__ text: [qualifiers] [return type] ns::name(args)[...].

    Rejects log messages and asserted expressions, which also contain '::' and '('.
    """
    if "(" not in s or "%" in s:
        return False
    toks = s.split("(")[0].split()
    if not toks or len(toks) > 4 or "::" not in toks[-1]:
        return False
    if not all(TOKEN_RE.match(t) for t in toks):
        return False
    return s.endswith(")") or s.endswith(">") or s.endswith("]") or s.endswith("const")


def name_from_signature(sig):
    """'void worklouder::wl_io::init_encoder_gpio()' -> 'wl_io__init_encoder_gpio'."""
    suffix = ""
    m = re.search(r" \[with (.*)\]$", sig)
    if m:
        vals = re.findall(r"=\s*([^;\]]+)", m.group(1))
        tail = [re.sub(r"[^A-Za-z0-9_]+", "_", v.split("::")[-1].strip()).strip("_") for v in vals]
        suffix = "__" + "_".join(t for t in tail if t)
        sig = sig[:m.start()]
    lam = "__lambda" if "<lambda" in sig else ""
    head = sig.split("(")[0].strip()
    if not head:
        return None
    qual = head.split()[-1].lstrip("*&")
    qual = qual.replace("worklouder::", "").replace("{anonymous}::", "")
    qual = re.sub(r"<[^>]*>", "", qual).replace("::", "__")
    qual = re.sub(r"[^A-Za-z0-9_~]+", "_", qual).strip("_")
    return (qual + lam + suffix) or None


def parse_rom(ld_dir):
    out = {}
    for p in sorted(Path(ld_dir).glob("esp32s3.rom*.ld")):
        for line in p.read_text(errors="replace").splitlines():
            m = ROM_RE.match(line)
            if m:
                out.setdefault(int(m.group(2), 16), m.group(1))
    return out


def main():
    ap = argparse.ArgumentParser()
    here = Path(__file__).resolve().parent
    ap.add_argument("--app", default=str(here.parent / "stock" / "app-factory.bin"))
    ap.add_argument("--rom-ld", required=True)
    ap.add_argument("--names", required=True)
    ap.add_argument("--starts", required=True)
    a = ap.parse_args()

    app = App(a.app)
    starts = app.func_starts()
    rows = []  # (addr, kind, name, comment)

    proposals = {}  # addr -> (kind, name, comment)
    for start in starts:
        end = app.func_end(start)
        loads = list(l32r_loads(app, start, end))
        sigs, files, logs = collections.Counter(), collections.Counter(), collections.Counter()
        for i, (pc, reg, val) in enumerate(loads):
            s = rodata_str(app, val)
            if s is None:
                continue
            fm = FILE_RE.search(s)
            if fm and " " not in s:
                files[s.split("/")[-1]] += 1
            if is_signature(s):
                sigs[s] += 1
            if reg == 14 and IDENT_RE.match(s):
                # vendor logger: l32r a14,<function name> ; l32r a12,<file> follows closely
                for pc2, reg2, val2 in loads[i + 1:i + 3]:
                    s2 = rodata_str(app, val2)
                    if reg2 == 12 and s2 and FILE_RE.search(s2) and " " not in s2:
                        logs[(FILE_RE.search(s2).group(1), s)] += 1
                        break
        src = files.most_common(1)[0][0] if files else ""
        if sigs:
            sig, _ = sigs.most_common(1)[0]
            name = name_from_signature(sig)
            if name:
                others = [s for s in sigs if s != sig]
                comment = sig + (f" | also asserts for: {'; '.join(others[:3])}" if others else "")
                proposals[start] = ("sig", name, comment)
                continue
        if logs:
            (stem, ident), _ = logs.most_common(1)[0]
            others = [f"{st}::{i}" for (st, i) in logs if (st, i) != (stem, ident)]
            comment = f"logs as {stem}::{ident}" + (f" | also logs as: {', '.join(others[:4])}" if others else "")
            proposals[start] = ("log", f"{stem}__{ident}", comment)
            continue
        if src:
            proposals[start] = ("src", "", f"references source file {src}")

    # A name shared by several functions (inlined asserts, template copies) gets the address appended.
    counts = collections.Counter(n for _, n, _ in proposals.values() if n)
    for addr in sorted(proposals):
        kind, name, comment = proposals[addr]
        if name and counts[name] > 1:
            name = f"{name}_{addr:08x}"
        rows.append((addr, kind, name, comment))

    rom = parse_rom(a.rom_ld)
    for addr in sorted(rom):
        if 0x40000000 <= addr < 0x40060000:
            rows.append((addr, "rom", rom[addr], "ESP32-S3 ROM function"))
        elif 0x3FF00000 <= addr < 0x3FF20000:
            rows.append((addr, "romdata", rom[addr], "ESP32-S3 ROM data"))

    with open(a.names, "w") as f:
        for addr, kind, name, comment in rows:
            f.write(f"{addr:08x}\t{kind}\t{name}\t{comment}\n")
    Path(a.starts).write_text("".join(f"{s:08x}\n" for s in starts))

    by_kind = collections.Counter(k for _, k, _, _ in rows)
    print(f"function starts: {len(starts)}")
    for k in ("sig", "log", "src", "rom", "romdata"):
        print(f"  {k:8} {by_kind[k]}")


if __name__ == "__main__":
    sys.exit(main())
