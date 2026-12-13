#!/usr/bin/env python3
"""check_handlers.py - which property/action handler names of the device library the firmware lacks.

Reads the handler tables (zb_props_*[] / zb_actions_*[] = { { "name", fn, ... }, ... }) straight from
components/xzg_zigbee/handlers/*.c and every <db>/v1/<hash>.json ("p"/"a" lists, docs/ZIGBEE_LIBRARY.md),
and prints the unsupported names with the number of descriptions that use them (coverage estimate).

  check_handlers.py --db <dir with v1/> [--handlers components/xzg_zigbee/handlers] [--json out.json] [--md]
Exit code 0 always (coverage is informational); --fail-below N exits 1 if model coverage < N %.
"""
import argparse, glob, json, os, re, sys

TABLE = re.compile(r"^const\s+zb_(prop|action)_entry_t\s+zb_\w+\s*\[\]\s*=\s*\{(.*?)^\};", re.S | re.M)
ENTRY = re.compile(r"\{\s*\"([A-Za-z0-9_]+)\"\s*,")


def firmware_names(hdir):
    names = {"p": set(), "a": set()}
    for path in sorted(glob.glob(os.path.join(hdir, "*.c"))):
        for kind, body in TABLE.findall(open(path, encoding="utf-8").read()):
            names["p" if kind == "prop" else "a"].update(ENTRY.findall(body))
    return names


def check(db, names):
    files = sorted(f for f in glob.glob(os.path.join(db, "v1", "*.json")) if not f.endswith("index.json"))
    miss = {"p": {}, "a": {}}
    full = 0
    for f in files:
        d = json.load(open(f, encoding="utf-8"))
        ok = True
        for k in ("p", "a"):
            for n in sorted({n for item in d.get(k, []) for n in item.get("n", [])}):
                if n not in names[k]:
                    miss[k][n] = miss[k].get(n, 0) + 1
                    ok = False
        full += ok
    return {"descriptions": len(files), "fully_supported": full,
            "firmware": {k: len(v) for k, v in names.items()},
            "missing": {k: dict(sorted(v.items(), key=lambda x: (-x[1], x[0]))) for k, v in miss.items()}}


def markdown(r):
    pct = 100.0 * r["fully_supported"] / max(r["descriptions"], 1)
    out = ["## Handler coverage", "",
           "Firmware tables: %d properties, %d actions. Descriptions with every property/action implemented: "
           "**%d / %d (%.1f %%)**." % (r["firmware"]["p"], r["firmware"]["a"], r["fully_supported"], r["descriptions"], pct), ""]
    for k, title in (("p", "properties"), ("a", "actions")):
        m = r["missing"][k]
        out.append("### Unsupported %s: %d names, %d uses" % (title, len(m), sum(m.values())))
        out.append("")
        out.append(", ".join("`%s` %d" % x for x in m.items()) or "none")
        out.append("")
    return "\n".join(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--db", required=True)
    ap.add_argument("--handlers", default=os.path.join(here, "..", "..", "components", "xzg_zigbee", "handlers"))
    ap.add_argument("--json")
    ap.add_argument("--md", action="store_true", help="markdown instead of plain text")
    ap.add_argument("--fail-below", type=float)
    a = ap.parse_args()
    names = firmware_names(a.handlers)
    if not names["p"] or not names["a"]:
        sys.exit("no handler tables found in %s" % a.handlers)
    r = check(a.db, names)
    if a.json:
        with open(a.json, "w", encoding="utf-8") as f:
            json.dump(r, f, indent=1, sort_keys=True)
    if a.md:
        print(markdown(r))
    else:
        print("coverage %d/%d descriptions; firmware %d props %d actions" % (r["fully_supported"], r["descriptions"], r["firmware"]["p"], r["firmware"]["a"]))
        for k in ("p", "a"):
            for n, c in r["missing"][k].items():
                print("%s %-32s %d" % ("prop" if k == "p" else "act ", n, c))
    pct = 100.0 * r["fully_supported"] / max(r["descriptions"], 1)
    return 1 if a.fail_below is not None and pct < a.fail_below else 0


if __name__ == "__main__":
    sys.exit(main())
