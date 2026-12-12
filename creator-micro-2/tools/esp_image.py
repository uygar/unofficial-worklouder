#!/usr/bin/env python3
"""Parse an ESP32-family merged flash image.

Reads the bootloader image, partition table and every app partition found in the
file, prints their layout, and (with --out) carves each piece to disk and writes
an ELF of the app so a disassembler can load it at the right addresses.

Usage: python3 -I esp_image.py <merged.bin> [--out DIR]
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

CHIP_IDS = {
    0x0000: "ESP32", 0x0002: "ESP32-S2", 0x0005: "ESP32-C3", 0x0009: "ESP32-S3",
    0x000C: "ESP32-C2", 0x000D: "ESP32-C6", 0x0010: "ESP32-H2", 0x0012: "ESP32-P4",
}
SPI_MODES = {0: "QIO", 1: "QOUT", 2: "DIO", 3: "DOUT", 4: "FAST_READ", 5: "SLOW_READ"}
FLASH_SIZES = {0: "1MB", 1: "2MB", 2: "4MB", 3: "8MB", 4: "16MB", 5: "32MB", 6: "64MB", 7: "128MB"}
FLASH_FREQS = {0: "40MHz", 1: "26MHz", 2: "20MHz", 0xF: "80MHz"}
PART_TYPES = {0: "app", 1: "data"}
APP_SUBTYPES = {0x00: "factory", 0x20: "test", **{0x10 + i: f"ota_{i}" for i in range(16)}}
DATA_SUBTYPES = {0x00: "ota", 0x01: "phy", 0x02: "nvs", 0x03: "coredump", 0x04: "nvs_keys",
                 0x05: "efuse", 0x06: "undefined", 0x80: "esphttpd", 0x81: "fat",
                 0x82: "spiffs", 0x83: "littlefs"}

# ESP32-S3 address-space regions, used to name ELF sections.
S3_REGIONS = [
    (0x3C000000, 0x3E000000, ".flash.rodata", "r"),
    (0x3FC88000, 0x3FD00000, ".dram0.data", "rw"),
    (0x40370000, 0x403E0000, ".iram0.text", "rx"),
    (0x42000000, 0x44000000, ".flash.text", "rx"),
    (0x50000000, 0x50002000, ".rtc.data", "rw"),
    (0x600FE000, 0x60100000, ".rtc.fast", "rwx"),
]


def cstr(b):
    return b.split(b"\0", 1)[0].decode("utf-8", "replace")


def parse_image(data, off):
    """Parse one esp_image at file offset `off`. Returns dict or None."""
    if off + 24 > len(data) or data[off] != 0xE9:
        return None
    (magic, nseg, spi_mode, size_freq, entry, wp_pin, d0, d1, d2, chip_id,
     min_rev, min_rev_full, max_rev_full, _res, hash_appended) = struct.unpack_from(
        "<BBBBIBBBBHBHH4sB", data, off)
    img = {
        "offset": off, "segments": [], "entry": entry, "chip": CHIP_IDS.get(chip_id, hex(chip_id)),
        "spi_mode": SPI_MODES.get(spi_mode, spi_mode),
        "flash_size": FLASH_SIZES.get(size_freq >> 4, size_freq >> 4),
        "flash_freq": FLASH_FREQS.get(size_freq & 0xF, size_freq & 0xF),
        "min_chip_rev_full": min_rev_full, "max_chip_rev_full": max_rev_full,
        "hash_appended": bool(hash_appended),
    }
    p = off + 24
    checksum = 0xEF
    for _ in range(nseg):
        if p + 8 > len(data):
            return None
        addr, size = struct.unpack_from("<II", data, p)
        p += 8
        if p + size > len(data):
            return None
        seg = data[p:p + size]
        for byte in seg:
            checksum ^= byte
        img["segments"].append({"vaddr": addr, "size": size, "file_offset": p})
        p += size
    p = (p + 16) & ~15  # checksum is the last byte of the 16-byte padded block
    img["checksum_ok"] = data[p - 1] == checksum
    end = p
    if hash_appended:
        digest = data[p:p + 32]
        img["sha256_ok"] = hashlib.sha256(data[off:p]).digest() == digest
        end = p + 32
    img["length"] = end - off
    return img


def parse_app_desc(data, img):
    seg = img["segments"][0]
    o = seg["file_offset"]
    if struct.unpack_from("<I", data, o)[0] != 0xABCD5432:
        return None
    return {
        "secure_version": struct.unpack_from("<I", data, o + 4)[0],
        "version": cstr(data[o + 16:o + 48]),
        "project_name": cstr(data[o + 48:o + 80]),
        "time": cstr(data[o + 80:o + 96]),
        "date": cstr(data[o + 96:o + 112]),
        "idf_ver": cstr(data[o + 112:o + 144]),
        "app_elf_sha256": data[o + 144:o + 176].hex(),
    }


def parse_bootloader_desc(data, img):
    # esp_bootloader_desc_t sits at the start of the bootloader's first (DRAM) segment.
    o = img["segments"][0]["file_offset"]
    if data[o] != 0x50:
        return None
    return {
        "version": struct.unpack_from("<I", data, o + 4)[0],
        "idf_ver": cstr(data[o + 8:o + 40]),
        "date_time": cstr(data[o + 40:o + 64]),
    }


def parse_partition_table(data, off=0x8000):
    parts = []
    for i in range(95):
        e = data[off + 32 * i: off + 32 * i + 32]
        if len(e) < 32 or e[:2] != b"\xAA\x50":
            break
        ptype, sub, poff, psize = struct.unpack_from("<BBII", e, 2)
        tname = PART_TYPES.get(ptype, hex(ptype))
        sname = (APP_SUBTYPES if ptype == 0 else DATA_SUBTYPES).get(sub, hex(sub))
        parts.append({"label": cstr(e[12:28]), "type": tname, "subtype": sname,
                      "offset": poff, "size": psize, "flags": struct.unpack_from("<I", e, 28)[0]})
    return parts


def region_for(addr):
    for lo, hi, name, perm in S3_REGIONS:
        if lo <= addr < hi:
            return name, perm
    return f".seg_{addr:08x}", "rw"


def write_elf(data, img, path):
    """Minimal ELF32-LE Xtensa file: one PT_LOAD and one section per image segment."""
    segs = [s for s in img["segments"] if s["size"]]
    names = [b""]
    used = {}
    sec_names = []
    for s in segs:
        base, perm = region_for(s["vaddr"])
        n = used.get(base, 0)
        used[base] = n + 1
        sec_names.append((base if n == 0 else f"{base}.{n}", perm))
    shstr = b"\0"
    name_off = []
    for name, _ in sec_names:
        name_off.append(len(shstr))
        shstr += name.encode() + b"\0"
    shstr_name_off = len(shstr)
    shstr += b".shstrtab\0"

    ehsize, phsize, shsize = 52, 32, 40
    phoff = ehsize
    body_off = phoff + phsize * len(segs)
    blobs, offsets = [], []
    cur = body_off
    for s in segs:
        cur = (cur + 3) & ~3
        offsets.append(cur)
        blobs.append(data[s["file_offset"]:s["file_offset"] + s["size"]])
        cur += s["size"]
    shstr_off = cur
    cur += len(shstr)
    shoff = (cur + 3) & ~3
    shnum = len(segs) + 2

    out = bytearray()
    out += b"\x7fELF" + bytes([1, 1, 1, 0]) + b"\0" * 8
    out += struct.pack("<HHIIIIIHHHHHH", 2, 94, 1, img["entry"], phoff, shoff, 0x300,
                       ehsize, phsize, len(segs), shsize, shnum, shnum - 1)
    for s, o, (_, perm) in zip(segs, offsets, sec_names):
        flags = (4 if "r" in perm else 0) | (2 if "w" in perm else 0) | (1 if "x" in perm else 0)
        out += struct.pack("<IIIIIIII", 1, o, s["vaddr"], s["vaddr"], s["size"], s["size"], flags, 4)
    for o, b in zip(offsets, blobs):
        out += b"\0" * (o - len(out))
        out += b
    out += shstr
    out += b"\0" * (shoff - len(out))
    out += b"\0" * shsize
    for s, o, noff, (_, perm) in zip(segs, offsets, name_off, sec_names):
        flags = 2 | (1 if "w" in perm else 0) | (4 if "x" in perm else 0)
        out += struct.pack("<IIIIIIIIII", noff, 1, flags, s["vaddr"], o, s["size"], 0, 0, 4, 0)
    out += struct.pack("<IIIIIIIIII", shstr_name_off, 3, 0, 0, shstr_off, len(shstr), 0, 0, 1, 0)
    Path(path).write_bytes(out)


def show_image(title, img):
    print(f"\n== {title} @ 0x{img['offset']:06x}  ({img['length']} bytes)")
    print(f"   chip={img['chip']}  entry=0x{img['entry']:08x}  flash={img['flash_size']} "
          f"{img['spi_mode']} {img['flash_freq']}  checksum_ok={img['checksum_ok']} "
          f"sha256_ok={img.get('sha256_ok')}")
    for i, s in enumerate(img["segments"]):
        name, perm = region_for(s["vaddr"])
        print(f"   seg{i}: vaddr=0x{s['vaddr']:08x} size=0x{s['size']:06x} "
              f"file=0x{s['file_offset']:06x}  {name} [{perm}]")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--out")
    a = ap.parse_args()
    data = Path(a.image).read_bytes()
    out = Path(a.out) if a.out else None
    if out:
        out.mkdir(parents=True, exist_ok=True)
    summary = {"file": {"size": len(data), "sha256": hashlib.sha256(data).hexdigest()}}

    boot = parse_image(data, 0)
    if boot:
        show_image("bootloader", boot)
        bdesc = parse_bootloader_desc(data, boot)
        print("   desc:", bdesc)
        summary["bootloader"] = {**boot, "desc": bdesc}
        if out:
            (out / "bootloader.bin").write_bytes(data[:boot["length"]])

    parts = parse_partition_table(data)
    print("\n== partition table @ 0x008000")
    for p in parts:
        present = "in file" if p["offset"] < len(data) else "not in file"
        print(f"   {p['label']:<10} {p['type']:<5} {p['subtype']:<9} off=0x{p['offset']:06x} "
              f"size=0x{p['size']:06x} ({p['size'] // 1024} KiB)  {present}")
    summary["partitions"] = parts
    if out:
        (out / "partition-table.bin").write_bytes(data[0x8000:0x9000])
        rows = ["# Name, Type, SubType, Offset, Size, Flags"]
        rows += [f"{p['label']}, {p['type']}, {p['subtype']}, 0x{p['offset']:x}, 0x{p['size']:x}," for p in parts]
        (out / "partitions.csv").write_text("\n".join(rows) + "\n")

    summary["apps"] = []
    for p in parts:
        if p["type"] != "app" or p["offset"] >= len(data):
            continue
        img = parse_image(data, p["offset"])
        if not img:
            continue
        show_image(f"app '{p['label']}'", img)
        desc = parse_app_desc(data, img)
        print("   desc:", desc)
        summary["apps"].append({"label": p["label"], **img, "desc": desc})
        if out:
            (out / f"app-{p['label']}.bin").write_bytes(data[p["offset"]:p["offset"] + img["length"]])
            write_elf(data, img, out / f"app-{p['label']}.elf")

    tail = max([boot["length"] if boot else 0] + [x["offset"] + x["length"] for x in summary["apps"]])
    print(f"\nfile size 0x{len(data):x}; last parsed image ends at 0x{tail:x}; "
          f"trailing bytes: {len(data) - tail}")
    if out:
        (out / "layout.json").write_text(json.dumps(summary, indent=2))
        print(f"wrote pieces to {out}")


if __name__ == "__main__":
    sys.exit(main())
