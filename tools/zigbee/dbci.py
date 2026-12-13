#!/usr/bin/env python3
"""dbci.py - CI build of the xzg_zigbee device library (docs/ZIGBEE_LIBRARY.md, "CI and publishing").

  dbci.py --upstream <homed-service-zigbee clone> [--common <homed-common clone>] --out <db dir> [--prev <db dir>]

Runs dbgen.py on the pinned upstream checkout, compares with the previous build (default: what is
already in --out), and writes into --out (replacing it):
  v1/index.json, v1/<hash>.json  - served as <libUrl>/v1/... (firmware before the v2 client)
  v2/index.json, v2/m/, v2/d/    - manufacturer chain (root -> manufacturer -> description), current client
  meta.json                      - schema, upstream sha, model count, generated (upstream commit time), sizes
  report.md                      - new/changed/removed models, unknown handler names, unconvertible models,
                                   firmware handler coverage (check_handlers.py), size statistics
  coverage.json                  - machine readable check_handlers.py result
Same input = same bytes (no wall clock anywhere).  Exit 1 on a schema regression (see --help).
"""
import argparse, glob, hashlib, json, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_handlers  # noqa: E402

SCHEMA = 1
MAX_DESC = 32 * 1024     # zb_lib.h ZB_LIB_MAX_DESC
MAX_INDEX = 64 * 1024    # v1 index.json (old firmware)
MAX_ROOT = 8 * 1024      # zb_lib.h ZB_LIB_MAX_ROOT  (v2/index.json)
MAX_MANUF = 12 * 1024    # zb_lib.h ZB_LIB_MAX_MANUF (v2/m/<hash>.json)
SCHEMA2 = 2


def v2_check(stage, prev):
    """-> (errors, stats) of <stage>/v2 (manufacturer chain) against itself and the previous build"""
    v2, err = os.path.join(stage, "v2"), []
    try:
        root = json.load(open(os.path.join(v2, "index.json"), encoding="utf-8"))
    except (OSError, ValueError):
        return ["v2/index.json missing or invalid"], {}
    try:
        proot = json.load(open(os.path.join(prev or "", "v2", "index.json"), encoding="utf-8"))
    except (OSError, ValueError):
        proot = None
    if root.get("s") != SCHEMA2:
        err.append("v2 root schema %r != %d" % (root.get("s"), SCHEMA2))
    if proot and proot.get("s") != root.get("s"):
        err.append("v2 schema changed %r -> %r (client compatibility)" % (proot.get("s"), root.get("s")))
    rsize = os.path.getsize(os.path.join(v2, "index.json"))
    if rsize > MAX_ROOT:
        err.append("v2/index.json over %d bytes" % MAX_ROOT)
    m = root.get("m", "")
    pre = [m[i:i + 6] for i in range(0, len(m), 6)]
    mfiles = sorted(glob.glob(os.path.join(v2, "m", "*.json")))
    dfiles = set(os.path.basename(f)[:-5] for f in glob.glob(os.path.join(v2, "d", "*.json")))
    if pre != sorted(set(pre)) or set(pre) != set(os.path.basename(f)[:6] for f in mfiles) or root.get("n") != len(mfiles):
        err.append("v2 root does not match v2/m/*.json")
    used, msizes, models = set(), [], 0
    for f in mfiles:
        msizes.append(os.path.getsize(f))
        if msizes[-1] > MAX_MANUF:
            err.append("%s over %d bytes" % (os.path.basename(f), MAX_MANUF))
        g = json.load(open(f, encoding="utf-8"))
        if set(g) != {"n", "l"} or not g["l"]:
            err.append("%s: bad manufacturer file" % os.path.basename(f))
            continue
        models += len(g["l"])
        for model, ch in g["l"].items():
            if ch not in dfiles:
                err.append("%s: %s -> %s.json missing" % (os.path.basename(f), model or "*", ch))
            used.add(ch)
    if root.get("c") != models:
        err.append("v2 root count %r != %d models in v2/m" % (root.get("c"), models))
    if dfiles - used:
        err.append("v2/d: %d unreferenced files" % len(dfiles - used))
    dsizes = [os.path.getsize(os.path.join(v2, "d", h + ".json")) for h in sorted(dfiles)]
    err += ["v2/d/%s.json over %d bytes" % (h, MAX_DESC) for h, n in zip(sorted(dfiles), dsizes) if n > MAX_DESC]
    st = {"root": rsize, "manufacturers": len(mfiles), "m_avg": sum(msizes) // max(1, len(msizes)), "m_max": max(msizes or [0]),
          "descriptions": len(dfiles), "d_max": max(dsizes or [0]), "total": rsize + sum(msizes) + sum(dsizes)}
    return err, st
DESC_KEYS = {"s", "m", "n", "d", "v", "e", "p", "a", "b", "r", "o", "multi", "poll", "ep"}


def load_db(d):
    """-> (index or None, {hash: (sha256, label)})"""
    v1 = os.path.join(d or "", "v1")
    try:
        index = json.load(open(os.path.join(v1, "index.json"), encoding="utf-8"))
    except (OSError, ValueError):
        return None, {}
    files = {}
    for f in glob.glob(os.path.join(v1, "*.json")):
        h = os.path.basename(f)[:-5]
        if h == "index":
            continue
        raw = open(f, "rb").read()
        try:
            j = json.loads(raw)
            label = "%s / %s" % (j.get("m") or "*", j.get("n") or "*")
        except ValueError:
            label = "?"
        files[h] = (hashlib.sha256(raw).hexdigest(), label)
    return index, files


def regressions(index, files, stage_v1, prev_index, max_drop):
    err = []
    if index.get("schema") != SCHEMA:
        err.append("index schema %r != %d" % (index.get("schema"), SCHEMA))
    if prev_index and prev_index.get("schema") not in (None, index.get("schema")):
        err.append("schema changed %r -> %r (client compatibility)" % (prev_index.get("schema"), index.get("schema")))
    if index.get("count") != len(index.get("h", [])) or sorted(index["h"]) != index["h"] or set(index["h"]) != set(files):
        err.append("index.json does not match the v1/*.json files")
    if os.path.getsize(os.path.join(stage_v1, "index.json")) > MAX_INDEX:
        err.append("index.json over %d bytes" % MAX_INDEX)
    for h in sorted(files):
        p = os.path.join(stage_v1, h + ".json")
        if os.path.getsize(p) > MAX_DESC:
            err.append("%s.json over %d bytes" % (h, MAX_DESC))
        d = json.load(open(p, encoding="utf-8"))
        if d.get("s") != SCHEMA or not (d.get("m") or d.get("n")) or set(d) - DESC_KEYS:
            err.append("%s.json: bad schema/identity or unknown keys %s" % (h, sorted(set(d) - DESC_KEYS)))
    if prev_index and prev_index.get("count") and index["count"] < prev_index["count"] * (1 - max_drop / 100.0):
        err.append("model count dropped %d -> %d (more than %g %%)" % (prev_index["count"], index["count"], max_drop))
    return err


def lst(items, limit=200):
    items = list(items)
    if not items:
        return "none\n"
    more = "\n- ... and %d more" % (len(items) - limit) if len(items) > limit else ""
    return "\n".join("- " + x for x in items[:limit]) + more + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--upstream", required=True, help="clone of u236/homed-service-zigbee at the pinned sha")
    ap.add_argument("--common", help="clone of u236/homed-common (expose.json); default: <upstream>/../homed-common")
    ap.add_argument("--out", required=True)
    ap.add_argument("--prev", help="previous build to diff against (default: current content of --out)")
    ap.add_argument("--handlers", default=os.path.join(HERE, "..", "..", "components", "xzg_zigbee", "handlers"))
    ap.add_argument("--max-drop", type=float, default=20.0, help="fail if the model count drops by more than this %%")
    a = ap.parse_args()

    up = os.path.abspath(a.upstream)
    common = os.path.abspath(a.common or os.path.join(up, "..", "homed-common"))
    src = os.path.join(up, "deploy", "data", "usr", "share", "homed-zigbee")
    sha = subprocess.run(["git", "rev-parse", "HEAD"], cwd=up, capture_output=True, text=True).stdout.strip() or "unknown"
    csha = subprocess.run(["git", "rev-parse", "HEAD"], cwd=common, capture_output=True, text=True).stdout.strip() if os.path.isdir(common) else ""

    tmp = tempfile.mkdtemp(prefix="dbci-")
    try:
        stage = os.path.join(tmp, "db")
        rj = os.path.join(tmp, "dbgen.json")
        r = subprocess.run([sys.executable, os.path.join(HERE, "dbgen.py"), "--src", src, "--homed-src", up,
                            "--expose", os.path.join(common, "expose.json"), "--upstream", sha, "--out", stage,
                            "--report-json", rj, "--quiet"], capture_output=True, text=True)
        sys.stderr.write(r.stderr)
        if r.returncode:
            sys.exit("dbgen failed: %s" % r.stdout[-2000:])
        rep = json.load(open(rj, encoding="utf-8"))
        st = rep["stats"]
        index, files = load_db(stage)
        prev_index, prev = load_db(a.prev if a.prev is not None else a.out)

        stage_v1 = os.path.join(stage, "v1")
        err = regressions(index, files, stage_v1, prev_index, a.max_drop)
        err2, v2 = v2_check(stage, a.prev if a.prev is not None else a.out)
        err += err2
        cov = check_handlers.check(stage, check_handlers.firmware_names(a.handlers))

        sizes = [os.path.getsize(os.path.join(stage_v1, h + ".json")) for h in files]
        isize = os.path.getsize(os.path.join(stage_v1, "index.json"))
        new = sorted(files[h][1] + " (%s)" % h for h in files if h not in prev)
        gone = sorted(prev[h][1] + " (%s)" % h for h in prev if h not in files)
        changed = sorted(files[h][1] + " (%s)" % h for h in files if h in prev and prev[h][0] != files[h][0])
        meta = {"schema": SCHEMA, "upstream": {"repo": "u236/homed-service-zigbee", "sha": sha},
                "common": {"repo": "u236/homed-common", "sha": csha or "none"},
                "generated": index["generated"], "minFw": index["minFw"], "models": index["count"],
                "v2": dict(v2, schema=SCHEMA2), "bytes": {"index": isize, "total": sum(sizes) + isize, "max": max(sizes), "avg": sum(sizes) // len(sizes)},
                "coverage": {"descriptions": cov["descriptions"], "fully_supported": cov["fully_supported"]}}

        unknown = []
        for kind, names in sorted(st["handlers"].items()):
            unknown += ["%s `%s` (%d uses)" % (kind, n, c) for n, c in sorted(names.items())]
        md = ["# Zigbee device library build", "",
              "| | |", "|---|---|",
              "| upstream | u236/homed-service-zigbee `%s` |" % sha,
              "| homed-common | `%s` |" % (csha or "none"),
              "| generated (upstream commit time) | %s |" % index["generated"],
              "| schema | %d |" % SCHEMA,
              "| models (descriptions) | %d (from %d records, %d files) |" % (index["count"], st["records"], st["files"]),
              "| exact / wildcard | %d / %d |" % (st["exact"], sum(st["wildcard"].values())),
              "| sizes | total %d B, index %d B, max file %d B, average %d B (limits %d / %d) |" % (meta["bytes"]["total"], isize, meta["bytes"]["max"], meta["bytes"]["avg"], MAX_DESC, MAX_INDEX),
              "| v2 (manufacturer chain, schema %d) | root %d B, %d manufacturer files avg %d B / max %d B, %d unique descriptions max %d B, total %d B (limits %d / %d / %d) |" % (
                  SCHEMA2, v2.get("root", 0), v2.get("manufacturers", 0), v2.get("m_avg", 0), v2.get("m_max", 0), v2.get("descriptions", 0), v2.get("d_max", 0), v2.get("total", 0), MAX_ROOT, MAX_MANUF, MAX_DESC),
              "| vs previous build | %d new, %d changed, %d removed%s |" % (len(new), len(changed), len(gone), "" if prev_index else " (no previous build)"),
              "| schema regressions | %s |" % (len(err) or "none"), ""]
        if err:
            md += ["## Schema regressions (build FAILED)", "", lst(err)]
        md += ["## New models", "", lst(new), "## Changed models", "", lst(changed), "## Removed models", "", lst(gone),
               "## Handler names unknown to the HOMEd registry", "", lst(unknown),
               "## Models not converted", "", lst(sorted(set("%s / %s: %s" % (s["manufacturer"], s["model"] or "*", s["reason"]) for s in st["skipped"]))),
               "## Lists truncated on the device", "", lst(sorted(st["over_limit"])),
               check_handlers.markdown(cov), ""]

        if os.path.isdir(a.out):
            for x in ("v1", "v2", "meta.json", "report.md", "coverage.json"):
                p = os.path.join(a.out, x)
                shutil.rmtree(p) if os.path.isdir(p) else (os.remove(p) if os.path.exists(p) else None)
        os.makedirs(a.out, exist_ok=True)
        shutil.copytree(stage_v1, os.path.join(a.out, "v1"))
        shutil.copytree(os.path.join(stage, "v2"), os.path.join(a.out, "v2"))
        with open(os.path.join(a.out, "meta.json"), "w", encoding="utf-8") as f:
            json.dump(meta, f, indent=1, sort_keys=True)
            f.write("\n")
        with open(os.path.join(a.out, "coverage.json"), "w", encoding="utf-8") as f:
            json.dump(cov, f, indent=1, sort_keys=True)
            f.write("\n")
        with open(os.path.join(a.out, "report.md"), "w", encoding="utf-8") as f:
            f.write("\n".join(md))
        print("dbci: %d models, %d new / %d changed / %d removed, coverage %d/%d, %d regressions" % (
            index["count"], len(new), len(changed), len(gone), cov["fully_supported"], cov["descriptions"], len(err)))
        for e in err[:20]:
            print("REGRESSION: " + e, file=sys.stderr)
        if len(err) > 20:
            print("REGRESSION: ... %d more, see report.md" % (len(err) - 20), file=sys.stderr)
        return 1 if err else 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
