#!/usr/bin/env python3
"""Cross-reference helper for an ESP32-S3 (Xtensa) app image.

  xref.py str  "<substring>"...        strings and the code sites that load them
  xref.py addr 0x3c110a14              code sites that load this 32-bit value
  xref.py fn   0x42001234...           clean disassembly of the enclosing function
  xref.py callers 0x42001234... [-b N] call sites of the enclosing function (+N lines before)
  xref.py read 0x3c110a14 [-n N]       hex bytes at a virtual address

Common options: --app APP.bin  --elf APP.elf  --objdump PATH

Xtensa loads 32-bit constants with `l32r reg, <literal slot>`, so a reference to a
string or function pointer is found in two hops: the literal slot holding the value,
then the l32r that reads the slot. Function starts are found from the raw bytes
(`entry a1, N` on a 4-byte boundary) because a linear disassembly loses sync on the
literal pools and padding that sit between functions.
"""
import argparse
import bisect
import os
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_OBJDUMP = os.path.expanduser(
    "~/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-objdump")
CODE_RANGES = [(0x40370000, 0x403E0000), (0x42000000, 0x44000000)]
LINE = re.compile(r"^([0-9a-f]{8}):\t")
L32R = re.compile(r"\tl32r\ta\d+, 0x([0-9a-f]+)")


def is_code(addr):
    return any(lo <= addr < hi for lo, hi in CODE_RANGES)


class App:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        self.segs = []
        p = 24
        for _ in range(self.data[1]):
            addr, size = struct.unpack_from("<II", self.data, p)
            self.segs.append((addr, size, p + 8))
            p += 8 + size
        self._starts = None
        self._l32r = None
        self._calls = None

    def v2o(self, vaddr):
        for addr, size, off in self.segs:
            if addr <= vaddr < addr + size:
                return off + (vaddr - addr)
        return None

    def o2v(self, off):
        for addr, size, o in self.segs:
            if o <= off < o + size:
                return addr + (off - o)
        return None

    def read(self, vaddr, n):
        o = self.v2o(vaddr)
        return None if o is None else self.data[o:o + n]

    def u32(self, vaddr):
        b = self.read(vaddr, 4)
        return struct.unpack("<I", b)[0] if b and len(b) == 4 else None

    def cstr(self, vaddr, limit=400):
        b = self.read(vaddr, limit)
        return None if b is None else b.split(b"\0", 1)[0].decode("utf-8", "replace")

    def find_strings(self, needle):
        out, start, nb = [], 0, needle.encode()
        while True:
            i = self.data.find(nb, start)
            if i < 0:
                return out
            s = i
            while s > 0 and self.data[s - 1] != 0:
                s -= 1
            v = self.o2v(s)
            if v is not None and (v, s) not in out:
                out.append((v, s))
            start = i + 1

    def literal_slots(self, value):
        pat, out, start = struct.pack("<I", value), [], 0
        while True:
            i = self.data.find(pat, start)
            if i < 0:
                return out
            v = self.o2v(i)
            if v is not None and v % 4 == 0:
                out.append(v)
            start = i + 1

    # --- raw-byte scans over the code segments -------------------------------
    def code_segs(self):
        return [(a, s, o) for a, s, o in self.segs if is_code(a)]

    def func_starts(self):
        """`entry a1, N`: bytes 36 x1 0y on a 4-byte boundary, frame 16..2040 bytes."""
        if self._starts is None:
            starts = []
            for addr, size, off in self.code_segs():
                first = (-addr) % 4
                for i in range(first, size - 3, 4):
                    b0, b1, b2 = self.data[off + i], self.data[off + i + 1], self.data[off + i + 2]
                    if b0 == 0x36 and (b1 & 0x0F) == 1 and b2 <= 0x0F:
                        frame = ((b2 << 4) | (b1 >> 4)) * 8
                        if 16 <= frame <= 2040:
                            starts.append(addr + i)
            self._starts = sorted(starts)
        return self._starts

    def func_of(self, addr):
        starts = self.func_starts()
        i = bisect.bisect_right(starts, addr) - 1
        return starts[i] if i >= 0 else None

    def func_end(self, start):
        starts = self.func_starts()
        i = bisect.bisect_right(starts, start)
        if i < len(starts):
            return starts[i]
        for addr, size, _ in self.code_segs():
            if addr <= start < addr + size:
                return addr + size
        return start + 0x400

    def scan_refs(self):
        """Byte-level scan for l32r and call8 at every offset (over-approximates)."""
        if self._l32r is not None:
            return
        self._l32r, self._calls = {}, {}
        for addr, size, off in self.code_segs():
            d = self.data
            for i in range(size - 2):
                b0 = d[off + i]
                pc = addr + i
                if b0 & 0x0F == 0x01:  # l32r at, imm16
                    imm = d[off + i + 1] | (d[off + i + 2] << 8)
                    target = (((pc + 3) & ~3) + ((imm | ~0xFFFF) << 2)) & 0xFFFFFFFF
                    self._l32r.setdefault(target, []).append(pc)
                elif b0 & 0x3F == 0x25:  # call8 (n=2 in bits 5:4, op0=5)
                    imm18 = (b0 >> 6) | (d[off + i + 1] << 2) | (d[off + i + 2] << 10)
                    if imm18 & 0x20000:
                        imm18 -= 0x40000
                    target = ((pc & ~3) + (imm18 << 2) + 4) & 0xFFFFFFFF
                    self._calls.setdefault(target, []).append(pc)

    def load_sites(self, value):
        self.scan_refs()
        return sorted((site, slot) for slot in self.literal_slots(value)
                      for site in self._l32r.get(slot, []))

    def call_sites(self, target):
        self.scan_refs()
        return sorted(self._calls.get(target, []))


def disassemble(app, a, start, end):
    cmd = [a.objdump, "-d", f"--start-address={start:#x}", f"--stop-address={end:#x}", a.elf]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    return [ln for ln in out.splitlines() if LINE.match(ln)]


def annotate(app, line):
    m = L32R.search(line)
    if not m:
        return line
    val = app.u32(int(m.group(1), 16))
    if val is None:
        return line
    note = f"  ; ={val:#010x}"
    if 0x3C000000 <= val < 0x3E000000:
        s = app.cstr(val, 90)
        if s and len(s) >= 3 and all(31 < ord(c) < 127 for c in s[:12]):
            note += f' "{s[:80]}"'
    elif is_code(val) and app.func_of(val) == val:
        note += " (fn)"
    return line + note


def show_fn(app, a, addr, before=None):
    start = app.func_of(addr)
    if start is None:
        print(f"{addr:#x}: no enclosing function")
        return
    lines = disassemble(app, a, start, app.func_end(start))
    if before is not None:  # only the `before` lines leading up to addr
        idx = [i for i, ln in enumerate(lines) if int(ln[:8], 16) <= addr]
        hi = idx[-1] + 1 if idx else 0
        lines = lines[max(0, hi - before - 1):hi + 1]
    for ln in lines:
        print(annotate(app, ln))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--app", default=str(HERE.parent / "stock" / "app-factory.bin"))
    ap.add_argument("--elf", default=str(HERE.parent / "stock" / "app-factory.elf"))
    ap.add_argument("--objdump", default=DEFAULT_OBJDUMP)
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("str"); s.add_argument("needle", nargs="+")
    s = sub.add_parser("addr"); s.add_argument("value")
    s = sub.add_parser("fn"); s.add_argument("addr", nargs="+")
    s = sub.add_parser("callers"); s.add_argument("addr", nargs="+"); s.add_argument("-b", type=int, default=0)
    s = sub.add_parser("read"); s.add_argument("addr"); s.add_argument("-n", type=int, default=64)
    a = ap.parse_args()
    app = App(a.app)

    if a.cmd == "read":
        v = int(a.addr, 16)
        b = app.read(v, a.n) or b""
        for i in range(0, len(b), 16):
            c = b[i:i + 16]
            print(f"{v + i:08x}  {c.hex(' '):<47}  {''.join(chr(x) if 31 < x < 127 else '.' for x in c)}")
    elif a.cmd == "str":
        for needle in a.needle:
            for v, off in app.find_strings(needle):
                print(f'{v:#010x} (file {off:#x}) "{app.cstr(v, 120)}"')
                for site, slot in app.load_sites(v):
                    print(f"    loaded at {site:#010x} in fn {app.func_of(site):#010x}")
    elif a.cmd == "addr":
        for site, slot in app.load_sites(int(a.value, 16)):
            print(f"loaded at {site:#010x} in fn {app.func_of(site):#010x} via literal {slot:#010x}")
    elif a.cmd == "fn":
        for addr in a.addr:
            v = int(addr, 16)
            print(f"--- function {app.func_of(v):#010x} (contains {v:#010x})")
            show_fn(app, a, v)
    elif a.cmd == "callers":
        for addr in a.addr:
            target = app.func_of(int(addr, 16))
            print(f"--- callers of {target:#010x}")
            sites = [(s_, "call8") for s_ in app.call_sites(target)]
            sites += [(s_, "l32r/callx8") for s_, _ in app.load_sites(target)]
            for site, kind in sorted(sites):
                print(f"{site:#010x} ({kind}) in fn {app.func_of(site):#010x}")
                if a.b:
                    show_fn(app, a, site, before=a.b)


if __name__ == "__main__":
    sys.exit(main())
