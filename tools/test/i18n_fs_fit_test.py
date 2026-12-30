#!/usr/bin/env python3
"""Every web UI language must fit the smallest web FS (littlefs partition) next to the file it replaces.

main/i18n_dl.c writes the new language as json/lang.tmp (whitespace outside strings dropped, i18n_logic.h
i18n_min_feed) while the current json/lang.json (or the image file json/lang.json.gz) is still there, and needs
FREE_MARGIN bytes left. This check rebuilds that worst case from the built web FS (fs_data/, made by the web build)
for every pair old -> new of websrc/json/*.json and the smallest littlefs partition of partitions_*.csv, with a
conservative LittleFS estimate (4 KiB blocks, every file at least one block, 2 blocks per directory and for the
superblock, plus the files the firmware adds at run time).

  python3 tools/test/i18n_fs_fit_test.py [fs_data]        (after tools/build_variant.sh or the gulp build)
  python3 tools/test/i18n_fs_fit_test.py --self-test
"""
import glob
import math
import os
import re
import sys

BLOCK = 4096
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RUNTIME_BLOCKS = 2 + 1 + 1 + 1  # dir x/ + x/commit, fsrev.txt, .web_stamp (made at run time / build time)


def strip(data: bytes) -> bytes:
    """i18n_min_feed: drop whitespace outside strings."""
    out = bytearray()
    st = 0
    for c in data:
        if st == 0:
            if c in b" \t\r\n":
                continue
            if c == 0x22:
                st = 1
        elif st == 1:
            if c == 0x5C:
                st = 2
            elif c == 0x22:
                st = 0
        else:
            st = 1
        out.append(c)
    return bytes(out)


def blocks(n: int) -> int:
    return max(1, math.ceil(n / BLOCK))


def fs_base(fs_dir: str):
    """blocks of the FS image without json/lang.json.gz, and the blocks of that file"""
    total, gz = 2, 0  # superblock pair
    for d, _, files in os.walk(fs_dir):
        total += 2  # metadata pair of every directory (the root one is the superblock pair, counted twice: margin)
        for f in files:
            b = blocks(os.path.getsize(os.path.join(d, f)))
            if os.path.relpath(os.path.join(d, f), fs_dir) == os.path.join("json", "lang.json.gz"):
                gz = b
            else:
                total += b
    return total + RUNTIME_BLOCKS, gz


def littlefs_sizes():
    sizes = {}
    for p in sorted(glob.glob(os.path.join(ROOT, "partitions*.csv"))):
        for line in open(p):
            f = [x.strip() for x in line.split(",")]
            if len(f) >= 5 and f[0] == "littlefs":
                sizes[os.path.basename(p)] = int(f[4], 0)
    return sizes


def free_margin():
    src = open(os.path.join(ROOT, "main", "i18n_dl.c")).read()
    return int(re.search(r"#define FREE_MARGIN (\d+)", src).group(1))


def check(base, gz, langs, size, margin, out=print):
    """langs: {code: stored bytes}. Returns the failing (old, new, free) cases."""
    bad = []
    cap = size // BLOCK
    for new, nb in langs.items():
        olds = [("image", gz)] + [(o, blocks(ob)) for o, ob in langs.items()]
        worst = max(olds, key=lambda x: x[1])
        free = (cap - base - worst[1] - blocks(nb)) * BLOCK
        out(f"  {new}: stored {nb:6d} B ({blocks(nb)} blocks), worst old {worst[0]}: {free - margin:7d} B spare")
        if free < margin:
            bad.append((worst[0], new, free))
    return bad


def self_test():
    assert strip(b' {\n "a b" : "x \\" \\\\ y" ,\t"c":[ 1 ] }\n') == b'{"a b":"x \\" \\\\ y","c":[1]}'
    langs = {"en": 60000, "uk": 95000}
    assert not check(100, 6, langs, 704 * 1024, 16384, out=lambda *_: None)
    # the 2026-12-30 failure: pretty-printed files (130 kB) next to each other on 704 kB
    assert check(110, 6, {"ru": 130022, "uk": 130258}, 704 * 1024, 16384, out=lambda *_: None)
    print("i18n_fs_fit_test self-test: ok")


def main():
    if "--self-test" in sys.argv:
        return self_test()
    fs_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "fs_data")
    if not os.path.isfile(os.path.join(fs_dir, "json", "lang.json.gz")):
        sys.exit(f"{fs_dir}: no built web FS (json/lang.json.gz); run the web build first")
    base, gz = fs_base(fs_dir)
    langs = {os.path.basename(p)[:-5]: len(strip(open(p, "rb").read()))
             for p in sorted(glob.glob(os.path.join(ROOT, "websrc", "json", "*.json")))}
    margin = free_margin()
    fails = []
    for i, (name, size) in enumerate(sorted(littlefs_sizes().items(), key=lambda x: x[1])):
        print(f"{name}: littlefs {size // 1024} KiB, web FS ~{base * BLOCK // 1024} KiB without the language, margin {margin} B")
        fails += [(name,) + b for b in check(base, gz, langs, size, margin, out=print if i == 0 else lambda *_: None)]
    for name, old, new, free in fails:
        print(f"FAIL {name}: {new} does not fit next to {old} ({free} B free, {margin} needed)")
    print("i18n_fs_fit_test: " + ("FAILED" if fails else "ok"))
    sys.exit(1 if fails else 0)


if __name__ == "__main__":
    main()
