#!/usr/bin/env python3
"""partitions_{4,8,16}mb.csv: IDF parser accepts them, layout rules hold, values equal main/xzg_parts.h.

  IDF_PATH=~/esp/v6.1.1 python3 tools/test/ptable_test.py [build_dir ...] [--md]
With build dirs: the binary table of each build must be byte-identical to the CSV of its flash size.
With --md: also prints the table of docs/PARTITIONS.md (Markdown); paste it there after a change to the CSVs.
"""
import os, re, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(os.environ["IDF_PATH"], "components", "partition_table"))
import gen_esp32part as g

g.quiet = True
g.offset_part_table = 0x8000
g.primary_bootloader_offset = 0x1000
NAMES = ["nvs", "otadata", "app0", "loader", "persist", "littlefs", "coredump", "certs"]
TYPES = {"nvs": (1, 2), "otadata": (1, 0), "app0": (0, 0x10), "loader": (0, 0), "persist": (1, 0x41),
         "littlefs": (1, 0x83), "coredump": (1, 3), "certs": (1, 0x40)}
hdr = open(os.path.join(ROOT, "main", "xzg_parts.h")).read()
D = {k: int(v, 16) for k, v in re.findall(r"#define (XZG_\w+)\s+(0x[0-9A-Fa-f]+)", hdr)}
def block(name):   # rows {MB: [values]} of one layout array in xzg_parts.h
    body = re.search(r"%s\[\] = \{(.*?)\n\};" % name, hdr, re.S)[1]
    return {int(m[0]): [int(x, 16) for x in re.findall(r"0x[0-9A-F]+", m[1])]
            for m in re.findall(r"^\s*\{(\d+),\s*(0x[^}]*)\}", body, re.M)}


rows = block("XZG_LAYOUTS")
assert sorted(rows) == [4, 8, 16]
apps = [r[0] for r in rows.values()]
assert len(apps) == len(set(apps)), "app0 sizes must identify the layout"
# app0 sizing (docs/PARTITIONS.md): >= 2 x the largest app (ESP32 16 MB, 1,739,360 B on 2026-12-24) on 8/16 MB;
# the 4 MB table is not changed by this rule
assert all(rows[mb][0] >= 2 * 1739360 for mb in (8, 16))
assert (D["XZG_SUB_CERTS"], D["XZG_SUB_PERSIST"], D["XZG_SUB_WEBFS"]) == (0x40, 0x41, 0x83)


def load(mb):
    with open(os.path.join(ROOT, "partitions_%dmb.csv" % mb)) as f:
        t = g.PartitionTable.from_csv(f.read())
    t.verify()
    return t


for mb, h in rows.items():
    t = load(mb)
    assert [p.name for p in t] == NAMES, mb
    end = 0x9000
    for p in t:
        assert (p.type, p.subtype) == TYPES[p.name], (mb, p.name)
        assert p.offset == end, "%d MB: gap or overlap before %s" % (mb, p.name)
        assert p.offset % (0x10000 if p.type == 0 else 0x1000) == 0 and p.size % 0x1000 == 0, (mb, p.name)
        end = p.offset + p.size
    assert end == mb << 20, "%d MB: table ends at 0x%X" % (mb, end)
    q = {p.name: p for p in t}
    assert h == [q["app0"].size, q["loader"].offset, q["persist"].offset, q["persist"].size, q["littlefs"].offset,
                 q["littlefs"].size, q["coredump"].offset, q["certs"].offset], "%d MB: xzg_parts.h differs" % mb
    for n, o, s in (("nvs", "NVS_OFF", "NVS_SIZE"), ("otadata", "OTADATA_OFF", "OTADATA_SIZE"), ("app0", "APP_OFF", None),
                    ("loader", None, "LOADER_SIZE"), ("coredump", None, "COREDUMP_SIZE"), ("certs", None, "CERTS_SIZE")):
        assert o is None or q[n].offset == D["XZG_" + o], (mb, n)
        assert s is None or q[n].size == D["XZG_" + s], (mb, n)
    print("partitions_%dmb.csv ok" % mb)

for b in [a for a in sys.argv[1:] if not a.startswith("-")]:
    cfg = open(os.path.join(b, "sdkconfig")).read()
    mb = int(re.search(r'CONFIG_ESPTOOLPY_FLASHSIZE="(\d+)MB"', cfg)[1])
    name = os.path.basename(b.rstrip("/"))
    octal = name.endswith("-octal")
    if "esp32s3" in name:   # PSRAM mode follows the variant; flash stays quad in every S3 variant
        assert ("CONFIG_SPIRAM_MODE_OCT=y" in cfg) == octal, name + ": PSRAM mode does not match the variant name"
        assert ("CONFIG_SPIRAM_MODE_QUAD=y" in cfg) == (not octal), name
        assert "CONFIG_ESPTOOLPY_OCT_FLASH=y" not in cfg, name + ": octal flash is not supported"
        assert "CONFIG_SPIRAM_IGNORE_NOTFOUND=y" in cfg, name
    solo = name.endswith("-solo")
    assert ("CONFIG_FREERTOS_UNICORE=y" in cfg) == solo, name + ": single-core setting does not match the variant name"
    assert not solo or (mb == 4 and "esp32s3" not in name), "solo is esp32-4mb only"
    assert not octal or mb >= 8, "no octal variant below 8 MB"
    raw = open(os.path.join(b, "partition_table", "partition-table.bin"), "rb").read()
    assert raw == load(mb).to_binary(), b + ": table differs from the CSV"
    print("%s ok (%d MB)" % (name, mb))

if "--md" in sys.argv:
    ts = {mb: load(mb) for mb in (4, 8, 16)}
    SUB = {"nvs": "nvs", "otadata": "ota", "app0": "ota_0", "loader": "factory", "persist": "0x41", "littlefs": "littlefs (0x83)",
           "coredump": "coredump", "certs": "0x40"}
    TY = {0: "app", 1: "data"}
    print("| Partition | type / subtype | 4 MB: offset / size | 8 MB | 16 MB |")
    print("|---|---|---|---|---|")
    for i, p in enumerate(ts[4]):
        cells = ["0x%X / 0x%X" % (ts[mb][i].offset, ts[mb][i].size) for mb in (4, 8, 16)]
        print("| `%s` | %s / %s | %s | %s | %s |" % (p.name, TY[p.type], SUB[p.name], cells[0], cells[1] if cells[1] != cells[0] else "same",
                                                      cells[2] if cells[2] != cells[0] else "same"))
