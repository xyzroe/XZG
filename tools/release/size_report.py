#!/usr/bin/env python3
"""Flash/FS usage per build variant.
  size_report.py emit <build_dir> <out.json> [--fs-dir fs_data]   (build job)
  size_report.py emit-loader <loader_build_dir> <out.json> [--name esp32]       (loader job; slot = partition "loader")
  size_report.py report <dir_with_build-*_dirs> [--summary FILE] [--md FILE] [--threshold 90] [--fs-threshold 85] [--warn-only]
Gate (release job): app > 90 % of app0, loader > 90 % of its slot, LittleFS > 85 % of partition = exit 1 (::error::), --warn-only = warning.
App usage = XZG_esp-idf.bin size vs the app0 partition; FS usage = non-0xFF 4K blocks of littlefs.bin
(matches on-device esp_littlefs_info(); fallback: bytes of files in --fs-dir when littlefs.bin is absent)
vs the littlefs partition. Partition table from sdkconfig CONFIG_PARTITION_TABLE_CUSTOM_FILENAME (CSV in repo root)."""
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
    fs_bin = os.path.join(bd, "littlefs.bin")
    if os.path.isfile(fs_bin):
        data = open(fs_bin, "rb").read()
        fs = sum(4096 for i in range(0, len(data), 4096) if data[i:i+4096].count(255) != len(data[i:i+4096])); how = "blocks"
    elif fsdir and os.path.isdir(fsdir):
        fs = sum(os.path.getsize(os.path.join(d, f)) for d, _, fl in os.walk(fsdir) for f in fl); how = "files"
    else:
        raise FileNotFoundError(f"neither {fs_bin} nor --fs-dir found")
    json.dump({"variant": os.path.basename(bd.rstrip("/")).removeprefix("build-"), "partition_table": csv,
               "app": {"used": app, "size": app_p["size"]}, "fs": {"used": fs, "size": fs_p["size"], "how": how}},
              open(outp, "w"), indent=1)

def emit_loader(bd, outp, name):
    p = parts(os.path.join(ROOT, "partitions_8mb.csv"))["loader"]   # the loader slot is 0xC0000 in every table
    used = os.path.getsize(os.path.join(bd, "xzg_loader.bin"))
    json.dump({"variant": "loader-" + name, "loader": {"used": used, "size": p["size"]}}, open(outp, "w"), indent=1)

def cell(d):
    pct = 100.0 * d["used"] / d["size"]
    return f'{d["used"]:,} / {d["size"]:,} ({pct:.1f}%), free {d["size"]-d["used"]:,}', pct

def report(root, summary, md, thr, fthr, warn_only):
    rows, bad = [], []
    lrows = []
    for f in sorted(glob.glob(os.path.join(root, "**", "size.json"), recursive=True)):
        j = json.load(open(f))
        if "loader" in j:
            l, lp = cell(j["loader"]); lrows.append(f'| {j["variant"]} | {l} |')
            if lp > thr: bad.append(f'{j["variant"]} is {lp:.1f}% of its slot (limit {thr:g}%)')
            continue
        a, ap = cell(j["app"]); s, sp = cell(j["fs"])
        rows.append(f'| {j["variant"]} | {j["partition_table"]} | {a} | {s} |')
        if ap > thr: bad.append(f'{j["variant"]} app is {ap:.1f}% of app0 (limit {thr:g}%)')
        if sp > fthr: bad.append(f'{j["variant"]} web files are {sp:.1f}% of littlefs (limit {fthr:g}%)')
    t = "### Flash / FS usage per variant (bytes)\n\n| variant | partition table | app (used / partition) | web FS (used / partition) |\n|---|---|---|---|\n" + "\n".join(rows) + "\n"
    if lrows: t += "\n### Loader (used / slot)\n\n| loader | size |\n|---|---|\n" + "\n".join(lrows) + "\n"
    print(t)
    for b in bad: print(("::warning" if warn_only else "::error") + " title=Size gate::" + b)
    if summary: open(summary, "a").write(t)
    if md: open(md, "a").write("\n" + t)
    return 1 if not rows or (bad and not warn_only) else 0

ap = argparse.ArgumentParser(); sp = ap.add_subparsers(dest="cmd", required=True)
e = sp.add_parser("emit"); e.add_argument("bd"); e.add_argument("out"); e.add_argument("--fs-dir")
el = sp.add_parser("emit-loader"); el.add_argument("bd"); el.add_argument("out"); el.add_argument("--name", default="esp32")
r = sp.add_parser("report"); r.add_argument("root"); r.add_argument("--summary"); r.add_argument("--md"); r.add_argument("--threshold", type=float, default=90); r.add_argument("--fs-threshold", type=float, default=85); r.add_argument("--warn-only", action="store_true")
a = ap.parse_args()
if a.cmd == "emit": emit(a.bd, a.out, a.fs_dir)
elif a.cmd == "emit-loader": emit_loader(a.bd, a.out, a.name)
else: sys.exit(report(a.root, a.summary, a.md, a.threshold, a.fs_threshold, a.warn_only))
