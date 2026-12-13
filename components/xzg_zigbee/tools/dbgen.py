#!/usr/bin/env python3
"""dbgen.py - convert the HOMEd ZigBee device library into the xzg_zigbee library format.

Input:  HOMEd ZigBee "database" (deploy/data/usr/share/homed-zigbee/*.json):
        { "<manufacturerName>": [ {"modelNames": [...], "description": ..., "properties": [...],
          "actions": [...], "bindings": [...], "reportings": [...], "polls": [...], "exposes": [...],
          "options": {...}, "endpointId": 1 | [1, 2]} ] }
Output: <out>/v1/<hash>.json  - one description per manufacturer+model (docs/ZIGBEE_INTERFACES.md 3.1)
        <out>/v1/index.json   - {"schema":1,"upstream":..,"generated":..,"minFw":..,"count":N,"h":[...]}
        <out>/v2/...          - manufacturer chain (root -> manufacturer -> description), see write_v2()
        report on stdout (markdown; --report-json for the machine readable form)

Hash = FNV-1a 32 over lower(manufacturer) + 0x1f + model (D4).  An empty part is a wildcard:
HOMEd renames some manufacturers before the lookup (DeviceList::identityHandler), so the real
name is not always known:
  * key "TUYA" + Tuya-like modelNames (HOMEd swaps the fields there)  -> m = model, n = ""
  * key "TUYA" + plain modelNames (fallback by the original model id) -> m = "", n = model
  * LUMI / IKEA of Sweden / ORVIBO / EFEKTA (aliases for several names) -> m = "", n = model
The client tries exact, then m-wildcard, then n-wildcard (zb_fmt_candidates()).

Host only, no dependencies beyond the Python standard library.
"""
import argparse
import datetime
import glob
import json
import os
import re
import sys

SCHEMA = 1                      # v1: index.json + <hash>.json (kept for firmware before the v2 client)
SCHEMA2 = 2                     # v2: manufacturer chain, see write_v2()
ROOT_HEX = 6                    # v2 root: 24-bit manufacturer hash prefixes (a filter; false positive = one 404)
MANUF_MAX = MODEL_MAX = 32      # zb_types.h manuf[33]/model[33]
NAME_MAX = 30                   # ZB_LIB_NAME_MAX
DESC_MAX = 16 * 1024            # ZB_LIB_MAX_DESC
META_KEYS = ("type", "unit", "class", "enum", "round", "state")   # of homed expose.json (icon is dropped)
SPECIAL = {"switch": "rw", "lock": "rw", "light": "rw", "media": "rw", "cover": "rw", "thermostat": "rw",
           "thermostatProgram": "rw"}                               # ExposeObject::special() + zigbee addition
ALIAS_WILDCARD = ("LUMI", "IKEA of Sweden", "ORVIBO", "EFEKTA")
TUYA_MANUF = re.compile(r"^_(TZ[23E][0-9]{3}|TYZB01)_\S+$")
TS_MODEL = re.compile(r"^TS[0-9]{3}[0-9EF][AB]?$")
KINDS = (("properties", "Property", "prop"), ("actions", "Action", "act"), ("bindings", "Binding", "bind"),
         ("reportings", "Reporting", "rep"), ("polls", "Poll", "poll"))


def fnv(text):
    h = 2166136261
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def lib_hash(manuf, model):
    return fnv("%s\x1f%s" % (manuf.lower(), model))


def manuf_hash(manuf):
    return fnv(manuf.lower())


def write_v2(base, entries, head):
    """v2 = three small levels instead of one index of every model (docs/ZIGBEE_LIBRARY.md "Format v2"):
    v2/index.json        {"s":2,"u":upstream,"g":generated,"f":minFw,"c":<descriptions>,"n":<manufacturers>,
                          "m":"<hex6><hex6>..."}  sorted 24-bit prefixes of fnv(lower(manufacturer)); "" = wildcard group
    v2/m/<hex8>.json     {"n":"<manufacturer>","l":{"<model>":"<content hash>",...}}  "" model = any model of it;
                         the wildcard group (manufacturer "") lists models valid for any manufacturer
    v2/d/<hex8>.json     description without s/m/n (identity comes from the chain), named by fnv(text):
                         content-addressed, shared by every model with the same description, never changes."""
    out = os.path.join(base, "v2")
    for sub in ("m", "d"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
        for old in glob.glob(os.path.join(out, sub, "*.json")):
            os.remove(old)
    groups, texts, names = {}, {}, {}
    for h in sorted(entries):
        (manuf, model, _), desc = entries[h][0], entries[h][1]
        body = {k: v for k, v in desc.items() if k not in ("s", "m", "n")}
        text = json.dumps(body, ensure_ascii=False, separators=(",", ":"), sort_keys=True)
        ch = fnv(text)
        if texts.setdefault(ch, text) != text:
            sys.exit("v2: content hash collision %08x" % ch)
        mh = manuf_hash(manuf or "")
        if names.setdefault(mh, (manuf or "").lower()) != (manuf or "").lower():
            sys.exit("v2: manufacturer hash collision %08x %s / %s" % (mh, names[mh], manuf))
        g = groups.setdefault(mh, {"n": manuf or "", "l": {}})
        g["l"][model or ""] = "%08x" % ch
    sizes = {"m": [], "d": []}
    for ch, text in texts.items():
        raw = text.encode("utf-8")
        sizes["d"].append(len(raw))
        with open(os.path.join(out, "d", "%08x.json" % ch), "wb") as f:
            f.write(raw)
    for mh, g in groups.items():
        raw = json.dumps({"n": g["n"], "l": dict(sorted(g["l"].items()))}, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        sizes["m"].append(len(raw))
        with open(os.path.join(out, "m", "%08x.json" % mh), "wb") as f:
            f.write(raw)
    pre = sorted(set(("%08x" % mh)[:ROOT_HEX] for mh in groups))
    root = {"s": SCHEMA2, "u": head["upstream"], "g": head["generated"], "f": head["minFw"], "c": len(entries),
            "n": len(groups), "m": "".join(pre)}
    rtext = json.dumps(root, separators=(",", ":"))
    with open(os.path.join(out, "index.json"), "w", encoding="utf-8") as f:
        f.write(rtext)
    return {"root": len(rtext), "manufacturers": len(groups), "m_max": max(sizes["m"]), "m_avg": sum(sizes["m"]) // len(sizes["m"]),
            "m_total": sum(sizes["m"]), "d_files": len(texts), "d_max": max(sizes["d"]), "d_total": sum(sizes["d"]),
            "total": len(rtext) + sum(sizes["m"]) + sum(sizes["d"])}


def identity(key, model):
    """-> (manuf or None, model or None, reason)"""
    if key == "TUYA":
        if TUYA_MANUF.match(model) or model.startswith("TUYA"):
            return model, None, "tuya: model is the real manufacturer name"
        return None, model, "tuya: fallback by model id, any manufacturer"
    if key in ALIAS_WILDCARD:
        return None, model, "alias %s: any manufacturer" % key
    return key, model, "exact"


class Homed:
    """Handler registry and binding/reporting tables, parsed from the HOMEd ZigBee sources."""

    REG = r'qRegisterMetaType\s*<\s*(\w+(?:::\w+)*)\s*>\s*\(\s*"(\w+)(Property|Action|Binding|Reporting|Poll)"\s*\)'
    DEF = r"^#define\s+(CLUSTER_\w+|DATA_TYPE_\w+)\s+(0x[0-9A-Fa-f]+|\d+)"
    NUM = r"^(0x[0-9A-Fa-f]+|\d+)$"

    def __init__(self, root):
        self.registry = {k: set() for _, _, k in KINDS}
        self.bind = {}
        self.rep = {}
        self.const = {}
        self.ok = bool(root)
        if not root:
            return
        cls_of = {}
        paths = glob.glob(os.path.join(root, "**", "*.cpp"), recursive=True) + glob.glob(os.path.join(root, "**", "*.h"), recursive=True)
        texts = {}
        for path in paths:
            try:
                text = open(path, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            texts[path] = text
            for full, name, kind in re.findall(self.REG, text):
                cls_of[(name, kind)] = full.split("::")[-1]
                for _, k, short in KINDS:
                    if k == kind:
                        self.registry[short].add(name)
        for text in texts.values():
            self.const.update(dict((n, int(v, 0)) for n, v in re.findall(self.DEF, text, re.M)))

        def classes(base):
            found = []
            for text in texts.values():
                flat = re.sub(r"\s+", " ", text)
                for name, args in re.findall(r"class\s+(\w+)\s*:\s*public\s+%s\s*{\s*public:\s*\w+\(void\)\s*:\s*%s\(([^)]*)\)" % (base, base), flat):
                    args = re.sub(r"\{([^{}]*)\}", lambda m: "{" + m.group(1).replace(",", "") + "}", args)   # {a, b} lists stay one token
                    found.append((name, [x.strip() for x in args.split(",")]))
            return found

        def val(token):
            return self.const[token] if token in self.const else (int(token, 0) if re.match(self.NUM, token) else -1)

        bind, rep = {}, {}
        for name, args in classes("BindingObject"):
            bind[name] = val(args[1])
        for name, args in classes("ReportingObject"):
            rep[name] = dict(c=val(args[1]), a=[int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\d+", args[2])], t=val(args[3]),
                             min=int(args[4], 0), max=int(args[5], 0), ch=int(args[6], 0) if len(args) > 6 else 1)
        # DB names are registry names ("statusReporting"), the tables are keyed by class name
        self.bind = {n: bind[c] for (n, k), c in cls_of.items() if k == "Binding" and c in bind}
        self.rep = {n: rep[c] for (n, k), c in cls_of.items() if k == "Reporting" and c in rep}


def endpoints_of(rec):
    ep = rec.get("endpointId", 1)
    if isinstance(ep, list):
        return [e for e in ep if isinstance(e, int) and 1 <= e <= 254], True
    return [ep if isinstance(ep, int) and 1 <= ep <= 254 else 1], False


def refs(eps, names, key):
    names = [n for n in names if isinstance(n, str) and 0 < len(n) <= NAME_MAX]
    return [{"ep": e, key: names} for e in eps] if names else []


def convert(rec, key, manuf, model, vendor, eps, multi, expose_meta, homed, warn):
    """-> (description dict or None, notes)"""
    out = {"s": SCHEMA}
    if manuf is not None:
        out["m"] = manuf
    if model is not None:
        out["n"] = model
    if isinstance(rec.get("description"), str) and rec["description"]:
        out["d"] = rec["description"][:63]
    if vendor:
        out["v"] = vendor[:NAME_MAX]
    if multi:
        out["multi"] = 1

    props = [p for p in rec.get("properties", []) if isinstance(p, str)]
    acts = [a for a in rec.get("actions", []) if isinstance(a, str)]
    exps = [e for e in rec.get("exposes", []) if isinstance(e, str)]
    for name in exps:
        if len(name) > NAME_MAX:
            warn("expose name longer than %d dropped" % NAME_MAX, name)
    out["e"] = refs(eps, exps, "x")
    out["p"] = refs(eps, props, "n")
    out["a"] = refs(eps, acts, "n")

    binds, reps = [], []
    for b in rec.get("bindings", []):
        if isinstance(b, int) and 0 <= b <= 0xFFFF:
            binds += [{"ep": e, "c": [b]} for e in eps]
        elif isinstance(b, str):
            c = homed.bind.get(b)
            if c is None or c < 0:
                warn("binding without cluster table", b)
            else:
                binds += [{"ep": e, "c": [c]} for e in eps]
    for r in rec.get("reportings", []):
        if not isinstance(r, str):
            continue
        t = homed.rep.get(r)
        if not t or t["c"] < 0 or t["t"] < 0 or not t["a"]:
            warn("reporting without table", r)
            continue
        for e in eps:
            reps += [{"ep": e, "c": t["c"], "a": a, "t": t["t"], "min": t["min"], "max": t["max"], "ch": t["ch"]} for a in t["a"]]
    if binds:
        out["b"] = binds
    if reps:
        out["r"] = reps

    # options: verbatim (keys get the "_<ep>" suffix for endpoint arrays, as HOMEd does) + expose metadata
    opts = rec.get("options") if isinstance(rec.get("options"), dict) else {}
    options = {}
    for k, v in opts.items():
        for e in (eps if multi else [None]):
            options[k if e is None else "%s_%d" % (k, e)] = v
    for e in eps:
        for name in exps:
            if len(name) > NAME_MAX:
                continue
            base = name.split("_")[0]
            okey = name if not multi else "%s_%d" % (base, e)
            meta = {k: v for k, v in expose_meta.get(base, {}).items() if k in META_KEYS} if base not in SPECIAL else {"type": base}
            own = options.get(okey)
            if isinstance(own, dict):
                meta.update(own)
            access = SPECIAL.get(base)
            if access is None:
                in_p, in_a = base in props, base in acts
                if in_p and in_a:
                    access = "rw"
                elif in_p:
                    access = "r"
                elif in_a:
                    access = "w"
            if not meta and access is None:
                if base not in expose_meta:
                    warn("expose not in expose.json", base)
                continue
            if access:
                meta["access"] = access
            options[okey] = meta
    for e in eps:
        # customAttributes: reportings declared in the options
        for ck in ["customAttributes"] + ["customAttributes_%d" % x for x in eps]:
            items = opts.get(ck) if isinstance(opts.get(ck), dict) else {}
            for aname, a in items.items():
                if not isinstance(a, dict) or not isinstance(a.get("reporting"), dict):
                    continue
                try:
                    c, aid, t = int(a["clusterId"]), int(a["attributeId"]), int(a["dataType"])
                except (KeyError, TypeError, ValueError):
                    continue
                rr = a["reporting"]
                reps.append({"ep": e, "c": c, "a": aid, "t": t, "min": int(rr.get("minInterval", 0)), "max": int(rr.get("maxInterval", 3600)),
                             "ch": int(rr.get("valueChange", 1))})
    if reps and "r" not in out:
        out["r"] = reps
    if options:
        out["o"] = options
    return out


def merge(parts):
    """HOMEd applies every record of one model that matches, each on its own endpoints: same here."""
    out = {}
    for d in parts:
        for k, v in d.items():
            if k in ("s", "m", "n", "multi"):
                out[k] = v if k not in out or k == "multi" else out[k]
            elif k in ("v", "d"):
                out.setdefault(k, v)
            elif k == "o":
                out.setdefault("o", {}).update(v)
            else:
                out.setdefault(k, []).extend(v)
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", default=os.path.expanduser("~/scratch/homed-zigbee-src/deploy/data/usr/share/homed-zigbee"), help="directory with the HOMEd ZigBee *.json")
    ap.add_argument("--out", required=True, help="output directory (index.json + /v1/<hash>.json are written below it)")
    ap.add_argument("--homed-src", help="HOMEd ZigBee sources (registry of handlers, binding/reporting tables); default: search upwards from --src")
    ap.add_argument("--expose", default=os.path.expanduser("~/scratch/homed-common/expose.json"), help="homed-common expose.json (type/unit/class/enum of exposes)")
    ap.add_argument("--upstream", help="library version string for index.json (default: git HEAD of --homed-src)")
    ap.add_argument("--implemented", help="file with handler names our firmware implements (one per line): reports the names the DB needs but the firmware lacks")
    ap.add_argument("--report-json", help="also write the report to this file")
    ap.add_argument("--generated", help="timestamp for index.json (default: commit time of --homed-src HEAD, else SOURCE_DATE_EPOCH, else now) - keeps the output byte-identical for the same input")
    ap.add_argument("--min-fw", help="minFw for index.json, YYYYMMDD (default: date of --generated)")
    ap.add_argument("--quiet", action="store_true", help="print only the summary")
    a = ap.parse_args()

    homed_root = a.homed_src
    if not homed_root:
        p = a.src
        while p and not os.path.exists(os.path.join(p, "reporting.h")) and p != os.path.dirname(p):
            p = os.path.dirname(p)
        homed_root = p if os.path.exists(os.path.join(p, "reporting.h")) else None
    homed = Homed(homed_root)
    try:
        expose_meta = json.load(open(a.expose, encoding="utf-8"))
    except (OSError, ValueError):
        expose_meta = {}
        print("warning: expose.json not readable (%s), exposes get no type/unit/class" % a.expose, file=sys.stderr)
    implemented = set()
    if a.implemented:
        implemented = set(x.strip() for x in open(a.implemented) if x.strip() and not x.startswith("#"))

    files = sorted(glob.glob(os.path.join(a.src, "*.json")))
    if not files:
        sys.exit("no *.json in %s" % a.src)

    st = dict(files=len(files), records=0, models=0, merged_models=0, descriptions=0, wildcard={}, exact=0, skipped=[],
              handlers={k: {} for _, _, k in KINDS}, exposes={}, no_props=0, polls=0, size_max=0, size_total=0, oversize=[],
              longest_name=[0, 0, 0], over_limit=[])
    entries = {}       # hash -> [identity, description, text]
    reasons = {}

    def note(what, key, model):
        st["skipped"].append({"reason": what, "manufacturer": key, "model": model})

    for path in files:
        vendor = os.path.splitext(os.path.basename(path))[0]
        data = json.load(open(path, encoding="utf-8"))
        for key, recs in data.items():
            for rec in recs if isinstance(recs, list) else []:
                if not isinstance(rec, dict):
                    continue
                st["records"] += 1
                models = rec.get("modelNames")
                if not isinstance(models, list) or not models:
                    note("record without modelNames", key, None)
                    continue
                eps, multi = endpoints_of(rec)
                warns = []

                def warn_add(kind, name, warns=warns):
                    warns.append((kind, name))

                for m in models:
                    if not isinstance(m, str) or not m:
                        continue
                    st["models"] += 1
                    st["longest_name"] = [max(st["longest_name"][0], len(key)), max(st["longest_name"][1], len(m)),
                                          max(st["longest_name"][2], max([len(x) for k in ("properties", "actions", "exposes") for x in rec.get(k, []) or [] if isinstance(x, str)] + [0]))]
                    if key == "GLEDOPTO" and m in ("GL-C-007-1ID", "GL-C-007-2ID"):
                        note("model id is synthesized by HOMEd from the endpoint layout, the device reports GL-C-007", key, m)
                        continue
                    manuf, model, why = identity(key, m)
                    if (manuf is not None and len(manuf) > MANUF_MAX) or (model is not None and len(model) > MODEL_MAX):
                        note("name longer than %d characters" % MANUF_MAX, manuf, model)
                        continue
                    h = lib_hash(manuf or "", model or "")
                    reasons[h] = why
                    desc = convert(rec, key, manuf, model, vendor, eps, multi, expose_meta, homed, warn_add)
                    if h in entries:
                        st["merged_models"] += 1
                        entries[h][1] = merge([entries[h][1], desc])
                        continue
                    entries[h] = [(manuf, model, why), desc]
                if not rec.get("properties") and not rec.get("exposes"):
                    st["no_props"] += 1
                for list_name, _, short in KINDS:
                    for n in rec.get(list_name, []) if isinstance(rec.get(list_name), list) else []:
                        if isinstance(n, str) and n not in homed.registry[short]:
                            st["handlers"][short][n] = st["handlers"][short].get(n, 0) + 1
                for kind, name in warns:
                    st["exposes"]["%s: %s" % (kind, name)] = st["exposes"].get("%s: %s" % (kind, name), 0) + 1
                st["polls"] += len(rec.get("polls", []) or [])

    out = os.path.join(a.out, "v1")
    os.makedirs(out, exist_ok=True)
    for old in glob.glob(os.path.join(out, "*.json")):
        if os.path.basename(old) != "index.json":
            os.remove(old)
    missing = {k: {} for k in ("prop", "act")}
    for h in sorted(entries):
        d = entries[h][1]
        text = json.dumps(d, ensure_ascii=False, separators=(",", ":"))
        raw = text.encode("utf-8")
        entries[h].append(text)
        st["descriptions"] += 1
        why = reasons[h]
        if why == "exact":
            st["exact"] += 1
        else:
            st["wildcard"][why] = st["wildcard"].get(why, 0) + 1
        st["size_max"], st["size_total"] = max(st["size_max"], len(raw)), st["size_total"] + len(raw)
        if len(raw) > DESC_MAX:
            st["oversize"].append("%s/%s" % (d.get("m", "*"), d.get("n", "*")))
        big = [k for k in ("e", "p", "a", "b", "r") if len(d.get(k, [])) > {"e": 64, "p": 64, "a": 64, "b": 32, "r": 48}[k]]
        if big:
            st["over_limit"].append("%s/%s: %s" % (d.get("m", "*"), d.get("n", "*"), ",".join(big)))
        if implemented:
            for short, k in (("prop", "p"), ("act", "a")):
                for item in d.get(k, []):
                    for n in item["n"]:
                        if n not in implemented:
                            missing[short][n] = missing[short].get(n, 0) + 1
        with open(os.path.join(out, "%08x.json" % h), "wb") as f:
            f.write(raw)

    hashes = sorted(entries)
    upstream = a.upstream
    if not upstream and homed_root and os.path.isdir(os.path.join(homed_root, ".git")):
        import subprocess
        upstream = subprocess.run(["git", "rev-parse", "HEAD"], cwd=homed_root, capture_output=True, text=True).stdout.strip()
    gen = a.generated
    if not gen and homed_root and os.path.isdir(os.path.join(homed_root, ".git")):
        import subprocess
        ct = subprocess.run(["git", "log", "-1", "--format=%ct"], cwd=homed_root, capture_output=True, text=True).stdout.strip()
        if ct.isdigit():
            gen = datetime.datetime.fromtimestamp(int(ct), datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    if not gen and os.environ.get("SOURCE_DATE_EPOCH", "").isdigit():
        gen = datetime.datetime.fromtimestamp(int(os.environ["SOURCE_DATE_EPOCH"]), datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    if not gen:
        gen = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    index = {"schema": SCHEMA, "upstream": upstream or "unknown", "generated": gen,
             "minFw": a.min_fw or gen[:10].replace("-", ""), "count": len(hashes), "h": ["%08x" % h for h in hashes]}
    itext = json.dumps(index, ensure_ascii=False, separators=(",", ":"))
    with open(os.path.join(out, "index.json"), "w", encoding="utf-8") as f:
        f.write(itext)
    v2 = write_v2(a.out, entries, index)

    report = {"homed_src": homed_root, "handlers_known": homed.ok, "tables": {"bindings": sorted(homed.bind), "reportings": sorted(homed.rep)},
              "expose_meta": len(expose_meta), "index": index, "v2": v2, "stats": st, "missing_in_firmware": missing}
    if a.report_json:
        with open(a.report_json, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=1, ensure_ascii=False)
    if a.quiet:
        print("dbgen: %d descriptions from %d records in %d files, index %d bytes, max file %d bytes; v2: root %d B, %d manufacturer files (avg %d B, max %d B), %d unique descriptions, total %d B" % (st["descriptions"], st["records"], st["files"], len(itext.encode("utf-8")), st["size_max"], v2["root"], v2["manufacturers"], v2["m_avg"], v2["m_max"], v2["d_files"], v2["total"]))
        return 0
    print("# dbgen report\n")
    print("| | |\n|---|---|")
    print("| HOMEd library files | %d |" % st["files"])
    print("| records / model names | %d / %d |" % (st["records"], st["models"]))
    print("| descriptions written | %d (%d model names were extra records of the same model, merged) |" % (st["descriptions"], st["merged_models"]))
    print("| exact (manufacturer + model) | %d |" % st["exact"])
    for why, n in sorted(st["wildcard"].items(), key=lambda x: -x[1]):
        print("| wildcard: %s | %d |" % (why, n))
    print("| skipped model names | %d |" % len(st["skipped"]))
    for item in sorted(set("%s/%s (%s)" % (s["manufacturer"], s["model"] or "*", s["reason"]) for s in st["skipped"])):
        print("|   %s | |" % item)
    print("| index.json | %d bytes, %d hashes |" % (len(itext.encode("utf-8")), len(hashes)))
    print("| v2 root index.json | %d bytes, %d manufacturers |" % (v2["root"], v2["manufacturers"]))
    print("| v2/m/*.json | avg %d bytes, max %d bytes, %d total |" % (v2["m_avg"], v2["m_max"], v2["m_total"]))
    print("| v2/d/*.json (content-addressed) | %d files, max %d bytes, %d total; v2 total %d bytes |" % (v2["d_files"], v2["d_max"], v2["d_total"], v2["total"]))
    print("| /v1/*.json | %d bytes total, %d bytes max, %d over %d KB |" % (st["size_total"], st["size_max"], len(st["oversize"]), DESC_MAX // 1024))
    for item in st["oversize"]:
        print("|   oversized %s | |" % item)
    print("| lists longer than the firmware limit (truncated on the device) | %d |" % len(st["over_limit"]))
    for item in st["over_limit"]:
        print("|   %s | |" % item)
    print("| longest manufacturer / model / handler name | %d / %d / %d (limits %d / %d / %d) |" % (st["longest_name"][0], st["longest_name"][1], st["longest_name"][2], MANUF_MAX, MODEL_MAX, NAME_MAX))
    print("| handler tables from HOMEd sources | %d bindings, %d reportings |" % (len(homed.bind), len(homed.rep)))
    print("| records without properties/exposes | %d |" % st["no_props"])
    for short, title in (("prop", "properties"), ("act", "actions"), ("bind", "bindings"), ("rep", "reportings"), ("poll", "polls")):
        u = st["handlers"][short]
        print("| %s names not in the HOMEd registry | %d names, %d uses |" % (title, len(u), sum(u.values())))
        for n, c in sorted(u.items(), key=lambda x: -x[1]):
            print("|   %s | %d |" % (n, c))
    print("| expose warnings | %d kinds |" % len(st["exposes"]))
    for n, c in sorted(st["exposes"].items(), key=lambda x: -x[1])[:30]:
        print("|   %s | %d |" % (n, c))
    print("| polls (not converted, no contract key) | %d |" % st["polls"])
    if implemented:
        for short, title in (("prop", "properties"), ("act", "actions")):
            print("| %s names used in descriptions but not in --implemented | %d names, %d descriptions |" % (title, len(missing[short]), sum(missing[short].values())))
            for n, c in sorted(missing[short].items(), key=lambda x: -x[1])[:40]:
                print("|   %s | %d |" % (n, c))
    return 0


if __name__ == "__main__":
    sys.exit(main())
