#!/usr/bin/env python3
"""Two-way merge of web UI translations between `main` and the Weblate branch `i18n`.

  i18n_sync.py merge --main <dir> --i18n <dir> --target i18n|main [--prefer i18n|main] [--report FILE]
  i18n_sync.py check <dir>              # JSON validity, key parity and placeholders against en.json
  i18n_sync.py check --coverage <dir>   # ... and every key used by the code exists in en.json
  i18n_sync.py check --complete <dir>   # ... and every language has every key (main, PRs)
  i18n_sync.py fill <dir>               # add the English text for keys a language lacks

<dir> is a checkout root that contains websrc/json/*.json.

Ownership:
  en.json        code-owned: edited in code PRs on main, copied verbatim to i18n (Weblate's source file).
  <lang>.json    Weblate-owned: for every key of main's en.json the value is taken from i18n if it is a
                 non-empty string with the same {{placeholders}} as English, otherwise from main (same
                 rules; an i18n value that is just the English text yields to a translation on main), otherwise: target main gets the English text (the device serves one language file
                 without English fallback), target i18n leaves the key out (untranslated in Weblate; an
                 English copy taken from main is not sent back as a translation). `fill <dir>` adds the
                 English texts locally after a code PR added keys; `check` fails on a missing key. Keys that are not in
                 en.json are dropped (removed/renamed source strings). Key order follows en.json.
  --prefer main  swaps the precedence (one-time bootstrap when main holds newer translations).

Coverage (`check --coverage`): every key referenced by websrc/html/*.html, websrc/js/*.js (not *.min.js) and
main/**/*.c|h must exist in en.json with a non-empty text (i18next shows a missing key raw and an empty text as blank;
other languages fall back to English for a missing key). Found are: data-i18n="k;k2[attr]"
attributes, quoted literals shaped like a key ("p.xx.yy", top level l|p|c|md|ts), arguments of the Zigbee
helpers zbT/zbUi/zbOtaT (prefixes p.zb./p.zb.ui./p.zb.ota.) and, in files that use zbT, literals "grp.key"
whose first segment is a group of p.zb. Keys built at run time ("prefix." + x) cannot be checked; every such
prefix must be listed in DYNAMIC below with its known suffixes (or None when the suffix set is open and the
code has a fallback), so a new dynamic prefix fails the check until it is documented here.

Both targets use the same merge, so main -> i18n -> main reaches a fixed point after one round
(no sync loop). A file is rewritten only if its parsed content changes; formatting-only differences
(e.g. Weblate's serializer) never produce a commit. Exit code 0; prints the changed files.
"""
import argparse, glob, json, os, re, sys

PH = re.compile(r"\{\{\s*[^{}]+?\s*\}\}")
JDIR = os.path.join("websrc", "json")


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def flat(d, p=""):
    out = {}
    for k, v in d.items():
        if isinstance(v, dict):
            out.update(flat(v, p + k + "\x00"))
        else:
            out[p + k] = v
    return out


def unflat(items):
    root = {}
    for k, v in items:
        cur, parts = root, k.split("\x00")
        for part in parts[:-1]:
            cur = cur.setdefault(part, {})
        cur[parts[-1]] = v
    return root


def placeholders(s):
    return sorted(m.replace(" ", "") for m in PH.findall(s))


def usable(v, src):
    if isinstance(src, str) and src.strip() == "":
        return isinstance(v, str)  # English itself is empty (e.g. an unused placeholder text)
    return isinstance(v, str) and v.strip() != "" and placeholders(v) == placeholders(src)


PLURAL = re.compile(r"_(zero|one|two|few|many|other)$")


def has_key(d, k):
    """k (or, for a plural form, any form of the same base) is in the flat language dict d"""
    if k in d:
        return True
    b = PLURAL.sub("", k)
    return b != k and any(x != k and PLURAL.sub("", x) == b for x in d)


def merge_lang(en, first, second, fill=False, skip_en=None, main=None, changed=()):
    """fill: a key that neither side has gets the English text (main: the device serves one language file, no English
    fallback, docs/I18N.md). skip_en: the side whose English copies are not taken (target i18n: Weblate keeps them untranslated)"""
    out, stats = [], {"first": 0, "second": 0, "missing": 0, "bad_placeholders": 0, "filled": 0}
    for k, src in en.items():
        sides = [("first", first), ("second", second)]
        code = k in changed  # English text changed in code: Weblate's value translates the old text, main wins
        if code and second is main:
            sides.reverse()
        # an English copy never beats a real translation of the other side (Weblate may hold one it was given
        # before the language was translated on main, and "prefer i18n" would bring it back to main forever)
        if not code and first.get(k) == src and usable(second.get(k), src) and second[k] != src:
            sides.reverse()
        for name, d in sides:
            v = d.get(k)
            if not code and d is skip_en and v == src:
                continue
            if usable(v, src):
                out.append((k, v)); stats[name] += 1
                break
            if isinstance(v, str) and v.strip() and isinstance(src, str) and placeholders(v) != placeholders(src):
                stats["bad_placeholders"] += 1
        else:
            stats["missing"] += 1
            if fill and not has_key(dict(out), k):
                out.append((k, src)); stats["filled"] += 1
    return unflat(out), stats


def dump(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=4)
        f.write("\n")


def langs(root):
    return {os.path.basename(p)[:-5] for p in glob.glob(os.path.join(root, JDIR, "*.json"))}


def cmd_merge(a):
    mdir, idir = a.main, a.i18n
    en_path = os.path.join(mdir, JDIR, "en.json")
    en_tree = load(en_path); en = flat(en_tree)
    tgt = idir if a.target == "i18n" else mdir
    changed, report = [], []
    # keys whose English text differs from the one Weblate still has (i18n en.json)
    ip = os.path.join(idir, JDIR, "en.json")
    old_en = flat(load(ip)) if os.path.exists(ip) else {}
    src_changed = {k for k in en if k in old_en and old_en[k] != en[k]}
    if a.target == "i18n":
        p = os.path.join(idir, JDIR, "en.json")
        if not os.path.exists(p) or load(p) != en_tree:
            dump(p, en_tree); changed.append("en.json")
    for lang in sorted((langs(mdir) | langs(idir)) - {"en"}):
        side = lambda r: flat(load(os.path.join(r, JDIR, lang + ".json"))) if os.path.exists(os.path.join(r, JDIR, lang + ".json")) else {}
        m, i = side(mdir), side(idir)
        for k in src_changed:  # an untranslated copy of the old English is not a translation
            if m.get(k) == old_en[k] and m[k] != en[k]:
                del m[k]
        first, second = (m, i) if a.prefer == "main" else (i, m)
        tm = a.target == "main"
        data, st = merge_lang(en, first, second, fill=tm, skip_en=None if tm else m, main=m, changed=src_changed)
        p = os.path.join(tgt, JDIR, lang + ".json")
        old = load(p) if os.path.exists(p) else None
        if old != data:
            dump(p, data); changed.append(lang + ".json")
        n = len(en) - st["missing"]  # English copies (filled) do not count as translated
        report.append(f"| {lang} | {n}/{len(en)} | {100*n/len(en):.0f}% | {st['bad_placeholders']} |")
    print("\n".join(changed) if changed else "no changes")
    if a.report:
        with open(a.report, "w", encoding="utf-8") as f:
            f.write("| language | translated | % | dropped (placeholder mismatch) |\n|---|---|---|---|\n")
            f.write("\n".join(report) + "\n")


# Run-time built keys: prefix -> known suffixes (each must exist in en.json) or None (open set, the code
# passes a defaultValue or the server text). A key prefix found in code but missing here fails the check.
DYNAMIC = {
    # helpers (zigbee.js); their literal arguments are expanded and checked like any key
    "p.zb.": None,            # zbT(k)
    "p.uart.u": ("1", "2"),   # modUartName(n) (functions.js, Modules card)
    "automation.": None,           # auT(k) (automation.js): block/field/error/value tables, all with a defaultValue or listed in en.json
    "p.zb.ui.": None,         # zbUi(k)
    "p.zb.ota.": None,        # zbOtaT(k)
    "p.zb.st.libS.": ("ok", "off", "error", "noIndex"),  # zbLibHtml(lib.state), defaultValue = state
    # functions.js
    "p.to.fu.st.": None,      # fwuSt(state): firmware update states, defaultValue = state
    "p.to.pst_": None,        # backup persistence state, defaultValue = state
    "p.zb.err.": None,        # /saveParams error text (functions.js) and API error codes (zigbee.js), defaultValue = text
    "p.ir.": None,            # irT(k)
    "p.ir.err.": ("badJson", "badTimings", "badCode", "noProtocols", "badName", "nameUsed", "notFound", "noLast", "busy", "blocked", "noTx", "noRx", "noSpace", "noStorage", "tooLong", "badValue", "timeout", "noMem", "unknownCmd", "sendFailed", "webOnly", "notLearned", "noModel"),  # ir.js, reasons of xzg_ir_component
    "p.ir.tab.": ("devices", "codes", "receiver", "use", "edit"),  # ir.js from here on: tabs, kinds, layouts, words of the component, keys (defaultValue = id)
    "p.ir.cat.": ("all", "remote", "ac", "fan"),
    "p.ir.kind.": ("remote", "ac", "fan"),
    "p.ir.tpl.": ("uni", "tv", "box", "audio", "proj", "rgb", "own"),
    "p.ir.mode.": ("off", "auto", "cool", "heat", "dry", "fan_only"),
    "p.ir.fan.": ("auto", "quiet", "low", "medium_low", "medium", "medium_high", "high", "turbo"),
    "p.ir.swing.": ("off", "vertical", "horizontal", "both"),
    "p.ir.ac.": ("mode", "temp", "fan", "swing"),
    "p.ir.fanc.": ("on", "osc"),
    "p.ir.ed.": None,         # labels of the fields
    "p.ir.pr.": None,
    "p.ir.k.": None,
    "p.ir.s.": ("idle", "learning", "learned", "sending", "error"),  # ir.js, state
    "p.ble.": None,           # bleT(k)
    "p.ble.v.": None,         # ble.js: name of a value (ble_props.h of xzg_ble_component), then p.zb.k., then the humanised name
    "p.ble.e.": ("press", "double_press", "triple_press", "long_press", "long_double_press", "long_triple_press", "hold_press", "hold_release", "rotate_left", "rotate_right", "off", "on", "toggle", "step_up", "step_down", "other"),
    "p.ble.w.": ("unlocked", "locked", "here", "away"),
    "p.ble.role.": ("0", "1", "2"),
    "p.ble.roleH.": ("0", "1", "2"),
    "p.ble.s.": ("scan", "search", "stop"),
    "p.ble.st.": ("advRate", "advDropped", "clients", "connUsed", "heapMin"),
    "p.ble.enc.": ("need", "bad", "yes"),
    "p.ble.body.": ("m", "f"),
    "p.ble.fmts.": ("generic", "std"),
    "p.ble.err.": ("noMem", "scan", "noStorage", "notFound", "unknownCmd", "exists", "full", "notRunning", "tooLong", "badJson", "badMac", "badName", "badKey", "badBody"),
    "p.zb.cf.txpErr.": ("refused", "noAnswer", "resetNeeded"),  # zigbee.js, TX power error of the coordinator
    "p.zb.cnt.": None,        # zigbee.js, radio counter names (ZB_CNT)
    "radioops.": None,        # rotT(k) (radioops.js)
    "p.zb.st.s.": ("up", "starting", "down", "error"),     # Zigbee stack state badge (zbState)
    # zigbee.js
    "p.zb.d.ast.": tuple(x + h for x in ("ok", "unsupported", "error", "timeout", "pending", "notRead") for h in ("", "H")),  # ZB_AST
    "p.zb.d.tab.": None,      # optional per-tab hint, defaultValue ""
    "p.zb.dev.": None,        # dev.<power>, defaultValue = power (router/end are literal)
    "p.zb.dev.iv.": None,     # interview state, defaultValue = state
    "p.zb.dev.lib.": ("none", "ok", "pending", "missing", "generic", "nomem"),  # d.lib from firmware
    "p.zb.k.": None,          # property name, defaultValue = humanised name
    "p.zb.net.bad.": ("zbPanId", "zbExtPanId", "zbNetKey"),  # input ids validated by zbNetCheck
    "p.zb.st.fs.": ("full", "noCache"),
    "p.zb.ui.c.": ("open", "stop", "close", "warmer", "cooler"),  # cover buttons, thermostat steps
    "p.zb.ui.cat.": ("all", "light", "power", "cover", "climate", "sensor", "remote", "other", "offline", "battery"),
    "p.zb.ui.tab.": ("state", "config", "adv", "raw", "device", "coord"),
    "p.zb.ui.u.": ("s", "min", "h", "d"),                     # zbAgo units
    "p.zb.ui.v.": ("open", "closed", "on", "off", "motion", "clear", "detected", "leak", "dry", "alarm", "yes", "no"),  # ZB_BIN + switch/lock; other values have defaultValue
    "p.zb.ota.err.": None,    # HTTP status, defaultValue = statusText
    "p.zb.ota.state.": ("idle", "querying", "wait_query", "transfer", "verify", "done", "failed", "cancelled"),  # zbota_api.c
    "p.zb.ota.why.": None,    # defaultValue = reason
    "p.zb.ota.zcl.x": None,   # ZCL status hex, defaultValue = 0x..
}
KEYRE = re.compile(r"^(?:l|p|c|md|ts)\.[A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)*$")
PRERE = re.compile(r"^(?:l|p|c|md|ts)\.(?:[A-Za-z0-9_]+\.)*$")
SUBRE = re.compile(r"^[A-Za-z0-9_]+(?:\.[A-Za-z0-9_]+)*$")
STRRE = re.compile(r'"((?:[^"\\\n]|\\.)*)"|\'((?:[^\'\\\n]|\\.)*)\'|`((?:[^`\\]|\\.)*)`')
ATTRRE = re.compile(r'data-i18n=(?:"([^"]*)"|\'([^\']*)\')')
HELPERS = {"zbT": "p.zb.", "zbUi": "p.zb.ui.", "zbOtaT": "p.zb.ota."}


def _call_args(src, start):
    """Text of the first argument of a call whose "(" is at src[start] (stops at a top-level comma)."""
    depth, i = 0, start
    while i < len(src):
        ch = src[i]
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
            if depth == 0:
                return src[start + 1:i]
        elif ch == "," and depth == 1:
            return src[start + 1:i]
        elif ch in "\"'`":
            m = STRRE.match(src, i)
            if m:
                i = m.end(); continue
        i += 1
    return src[start + 1:]


UNK = "\x01"  # unknown run-time part of a key


def _split(e, sep):
    """Split e at top-level occurrences of sep (outside brackets and string literals)."""
    out, depth, i, last = [], 0, 0, 0
    while i < len(e):
        ch = e[i]
        if ch in "\"'`":
            m = STRRE.match(e, i)
            if m:
                i = m.end(); continue
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
        elif depth == 0 and e.startswith(sep, i) and not (sep == "+" and e.startswith("++", i)):
            out.append(e[last:i]); i += len(sep); last = i; continue
        i += 1
    return out + [e[last:]]


def _lit(e):
    m = STRRE.fullmatch(e)
    if m and m.group(3) is None or (m and "${" not in m.group(3)):
        return next(g for g in m.groups() if g is not None)
    return None


def _eval(e):
    """Possible string values of a JS expression; UNK marks a part only known at run time."""
    e = e.strip()
    if not e:
        return {UNK}
    q = _split(e, "?")
    if len(q) > 1:  # cond ? a : b (nested ternaries are in the branches)
        rest = "?".join(q[1:])
        br = _split(rest, ":")
        if len(br) >= 2:
            k = 1 + rest.count("?") - rest.count("?.")
            return _eval(":".join(br[:k])) | _eval(":".join(br[k:])) if len(br) > k else _eval(br[0]) | _eval(":".join(br[1:]))
    for op in ("||", "??"):
        parts = _split(e, op)
        if len(parts) > 1:
            return set().union(*(_eval(x) for x in parts))
    parts = _split(e, "+")
    if len(parts) > 1:
        vals = {""}
        for x in parts:
            vals = {a + b for a in vals for b in _eval(x)}
        return vals
    v = _lit(e)
    if v is not None:
        return {v}
    if e[0] == "(" and e[-1] == ")":
        return _eval(e[1:-1])
    m = re.match(r"^\{(.*)\}\s*\[.*\]$", e, re.S)  # {a: "x", b: "y"}[k]
    if m:
        return {next(g for g in sm.groups() if g is not None) for sm in STRRE.finditer(m.group(1))} | {UNK}
    return {UNK}


def used_keys(root, en):
    """-> ({key: [file, ...]}, {run-time key prefix: [file, ...]})"""
    files = [f for f in glob.glob(os.path.join(root, "websrc", "js", "*.js")) if ".min." not in f]
    files += glob.glob(os.path.join(root, "websrc", "html", "*.html"))
    files += [f for f in glob.glob(os.path.join(root, "main", "**", "*"), recursive=True) if f.endswith((".c", ".h"))]
    zbgroups = {k.split("\x00")[2] for k in en if k.startswith("p\x00zb\x00") and k.count("\x00") >= 3}
    keys, dyn = {}, {}

    def add(d, k, f):
        r = os.path.relpath(f, root)
        if r not in d.setdefault(k, []):
            d[k].append(r)

    for f in sorted(files):
        with open(f, encoding="utf-8", errors="ignore") as fh:
            src = fh.read()
        for m in ATTRRE.finditer(src):
            for part in (m.group(1) if m.group(1) is not None else m.group(2)).split(";"):
                k = part.split("[")[0].strip()
                if KEYRE.match(k):
                    add(keys, k, f)
        spans = []
        if f.endswith(".js"):
            for name, pre in list(HELPERS.items()) + [("i18next.t", "")]:
                for m in re.finditer(r"(?<![\w.])" + re.escape(name) + r"\(", src):
                    arg = _call_args(src, m.end() - 1)
                    spans.append((m.end(), m.end() + len(arg)))
                    for v in _eval(arg):
                        if v == UNK or (not pre and UNK not in v and not KEYRE.match(v)):
                            continue  # a variable (its literal values are found below) or not a key
                        if UNK in v:
                            if v.index(UNK) > 0:
                                add(dyn, pre + v[:v.index(UNK)], f)
                        elif SUBRE.match(v):
                            add(keys, pre + v, f)
        inside = lambda i: any(a <= i < b for a, b in spans)
        for m in STRRE.finditer(src):
            if inside(m.start()):
                continue
            v = next(g for g in m.groups() if g is not None)
            if KEYRE.match(v):
                add(keys, v, f)
            elif PRERE.match(v) and re.match(r"\s*\+", src[m.end():]):
                add(dyn, v, f)
            elif f.endswith(".js") and "zbT(" in src and SUBRE.match(v) and "." in v and v.split(".")[0] in zbgroups:
                add(keys, "p.zb." + v, f)  # helper argument held in a table, e.g. {joined: "ev.joined"}[x]
    for pre in dyn:  # the documented suffixes of every run-time prefix the code really builds
        for x in DYNAMIC.get(pre) or ():
            keys.setdefault(pre + x, []).append("DYNAMIC in tools/i18n_sync.py")
    return keys, dyn


def coverage(root, en):
    """-> list of error lines (empty = every used key exists in en.json)"""
    keys, dyn = used_keys(root, en)
    have = {k.replace("\x00", ".") for k in en}
    groups = {k.rsplit(".", i)[0] for k in have for i in range(1, k.count(".") + 1)}
    errs = []
    for k in sorted(keys):
        if k in have:
            continue
        if k in groups:
            continue  # a group used as prefix in a literal (e.g. "p.zb.ui" + ...) is not a text key
        errs.append(f"missing in en.json: {k}  ({', '.join(keys[k][:3])})")
    for k in sorted(set(keys) & have):
        if not str(en.get(k.replace(".", "\x00"), "x")).strip():
            errs.append(f"empty English text (renders blank): {k}  ({', '.join(keys[k][:3])})")
    for p in sorted(set(dyn) - set(DYNAMIC)):
        errs.append(f"run-time key prefix not listed in DYNAMIC (tools/i18n_sync.py): {p}  ({', '.join(dyn[p][:3])})")
    return errs


def cmd_check(a):
    bad = 0
    en = flat(load(os.path.join(a.dir, JDIR, "en.json")))
    for lang in sorted(langs(a.dir) - {"en"}):
        try:
            d = flat(load(os.path.join(a.dir, JDIR, lang + ".json")))
        except ValueError as e:
            print(f"::error::{lang}.json: invalid JSON: {e}"); bad += 1; continue
        extra = sorted(set(d) - set(en))
        miss = [k for k in en if not has_key(d, k)] if a.complete else []
        if miss:
            bad += 1
            print(f"::error::{lang}.json: {len(miss)} keys missing (the device serves one language file without English fallback;"
                  f" run: python3 tools/i18n_sync.py fill .), e.g. {', '.join(k.replace(chr(0), '.') for k in miss[:3])}")
        wrong = [k for k in d if k in en and not usable(d[k], en[k])]
        if extra or wrong:
            bad += 1
            print(f"::error::{lang}.json: {len(extra)} keys not in en.json, {len(wrong)} empty/placeholder-mismatch values"
                  f" (e.g. {', '.join(k.replace(chr(0), '.') for k in (extra + wrong)[:3])})")
    if a.coverage:
        errs = coverage(a.dir, en)
        for e in errs:
            print("::error::" + e)
        if errs:
            print(f"coverage: {len(errs)} problem(s); add the English text to websrc/json/en.json or fix the reference")
            bad += 1
        else:
            print("coverage ok: every key used by the code exists in en.json")
    print("check failed" if bad else f"check ok ({len(langs(a.dir))} files, {len(en)} keys)")
    return 1 if bad else 0


def cmd_fill(a):
    """every language gets the English text for the keys it lacks (after a code PR added keys to en.json)"""
    en = flat(load(os.path.join(a.dir, JDIR, "en.json")))
    for lang in sorted(langs(a.dir) - {"en"}):
        p = os.path.join(a.dir, JDIR, lang + ".json")
        d = flat(load(p))
        data, st = merge_lang(en, d, {}, fill=True)
        if load(p) != data:
            dump(p, data); print(f"{lang}.json: {st['filled']} English text(s) added")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    m = sp.add_parser("merge"); m.add_argument("--main", required=True); m.add_argument("--i18n", required=True)
    m.add_argument("--target", choices=["i18n", "main"], required=True)
    m.add_argument("--prefer", choices=["i18n", "main"], default="i18n"); m.add_argument("--report")
    c = sp.add_parser("check"); c.add_argument("dir")
    c.add_argument("--coverage", action="store_true", help="also fail if a key used by the code is missing in en.json")
    c.add_argument("--complete", action="store_true", help="also fail if a language lacks a key of en.json (main: one file on the device)")
    f = sp.add_parser("fill"); f.add_argument("dir")
    a = ap.parse_args()
    sys.exit(cmd_merge(a) if a.cmd == "merge" else cmd_fill(a) if a.cmd == "fill" else cmd_check(a))


if __name__ == "__main__":
    main()
