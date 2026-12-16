#!/usr/bin/env python3
"""Flash/FS usage per build variant.
  size_report.py emit <build_dir> <out.json> [--fs-dir fs_data]   (build job)
  size_report.py report <dir_with_build-*_dirs> [--summary FILE] [--md FILE] [--threshold 90]  (release job)
App usage = XZG_esp-idf.bin size vs the app0 partition; FS usage = bytes of files in fs_data
(fallback: non-0xFF 4K blocks of littlefs.bin) vs the littlefs partition. Partition table from
sdkconfig CONFIG_PARTITION_TABLE_CUSTOM_FILENAME (CSV in repo root)."""
import argparse, glob, json, os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))

def num(s):
    s = s.strip().upper()
    m = re.fullmatch(r"(0X[0-9A-F]+|\d+)([KM]?)", s)
    v = int(m.group(1), 0)
    return v * {"": 1, "K": 1024, "M": 1048576}[m.group(2)]

def parts(csv):
    out = {}
    for line in open(csv):
        line = line.split("#")[0].strip()
        if not line: continue
        f = [x.strip() for x in line.split(",")]
        out[f[0]] = {"type": f[1], "sub": f[2], "size": num(f[4])}
    return out

def emit(bd, outp, fsdir):
    sc = open(os.path.join(bd, "sdkconfig")).read()
    csv = re.search(r'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="([^"]+)"', sc).group(1)
    p = parts(os.path.join(ROOT, csv))
    app_p = p.get("app0") or next(v for v in p.values() if v["type"] == "app")
    fs_p = next(v for v in p.values() if v["sub"] == "littlefs")
    app = os.path.getsize(os.path.join(bd, "XZG_esp-idf.bin"))
    if fsdir and os.path.isdir(fsdir):
        fs = sum(os.path.getsize(os.path.join(d, f)) for d, _, fl in os.walk(fsdir) for f in fl); how = "files"
    else:
        data = open(os.path.join(bd, "littlefs.bin"), "rb").read()
        fs = sum(4096 for i in range(0, len(data), 4096) if data[i:i+4096].count(255) != len(data[i:i+4096])); how = "blocks"
    json.dump({"variant": os.path.basename(bd.rstrip("/")).removeprefix("build-"), "partition_table": csv,
               "app": {"used": app, "size": app_p["size"]}, "fs": {"used": fs, "size": fs_p["size"], "how": how}},
              open(outp, "w"), indent=1)

def cell(d):
    pct = 100.0 * d["used"] / d["size"]
    return f'{d["used"]:,} / {d["size"]:,} ({pct:.1f}%), free {d["size"]-d["used"]:,}', pct

def report(root, summary, md, thr):
    rows, warn = [], []
    for f in sorted(glob.glob(os.path.join(root, "build-*", "size.json"))):
        j = json.load(open(f))
        a, ap = cell(j["app"]); s, sp = cell(j["fs"])
        rows.append(f'| {j["variant"]} | {j["partition_table"]} | {a} | {s} |')
        for what, pc in (("app", ap), ("fs", sp)):
            if pc > thr: warn.append(f'::warning title=Partition almost full::{j["variant"]} {what} partition is {pc:.1f}% full')
    t = "### Flash / FS usage per variant (bytes)\n\n| variant | partition table | app (used / partition) | web FS (used / partition) |\n|---|---|---|---|\n" + "\n".join(rows) + "\n"
    print(t); [print(w) for w in warn]
    if summary: open(summary, "a").write(t)
    if md: open(md, "a").write("\n" + t)
    return 0 if rows else 1

ap = argparse.ArgumentParser(); sp = ap.add_subparsers(dest="cmd", required=True)
e = sp.add_parser("emit"); e.add_argument("bd"); e.add_argument("out"); e.add_argument("--fs-dir")
r = sp.add_parser("report"); r.add_argument("root"); r.add_argument("--summary"); r.add_argument("--md"); r.add_argument("--threshold", type=float, default=90)
a = ap.parse_args()
if a.cmd == "emit": emit(a.bd, a.out, a.fs_dir)
else: sys.exit(report(a.root, a.summary, a.md, a.threshold))
