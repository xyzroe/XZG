#!/usr/bin/env python3
"""Two-way merge of web UI translations between `main` and the Weblate branch `i18n`.

  i18n_sync.py merge --main <dir> --i18n <dir> --target i18n|main [--prefer i18n|main] [--report FILE]
  i18n_sync.py check <dir>              # JSON validity, key parity and placeholders against en.json

<dir> is a checkout root that contains websrc/json/*.json.

Ownership:
  en.json        code-owned: edited in code PRs on main, copied verbatim to i18n (Weblate's source file).
  <lang>.json    Weblate-owned: for every key of main's en.json the value is taken from i18n if it is a
                 non-empty string with the same {{placeholders}} as English, otherwise from main (same
                 rules), otherwise the key is left out (i18next falls back to en). Keys that are not in
                 en.json are dropped (removed/renamed source strings). Key order follows en.json.
  --prefer main  swaps the precedence (one-time bootstrap when main holds newer translations).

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


def merge_lang(en, first, second):
    out, stats = [], {"first": 0, "second": 0, "missing": 0, "bad_placeholders": 0}
    for k, src in en.items():
        for name, d in (("first", first), ("second", second)):
            v = d.get(k)
            if usable(v, src):
                out.append((k, v)); stats[name] += 1
                break
            if isinstance(v, str) and v.strip() and isinstance(src, str) and placeholders(v) != placeholders(src):
                stats["bad_placeholders"] += 1
        else:
            stats["missing"] += 1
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
    if a.target == "i18n":
        p = os.path.join(idir, JDIR, "en.json")
        if not os.path.exists(p) or load(p) != en_tree:
            dump(p, en_tree); changed.append("en.json")
    for lang in sorted((langs(mdir) | langs(idir)) - {"en"}):
        side = lambda r: flat(load(os.path.join(r, JDIR, lang + ".json"))) if os.path.exists(os.path.join(r, JDIR, lang + ".json")) else {}
        m, i = side(mdir), side(idir)
        first, second = (m, i) if a.prefer == "main" else (i, m)
        data, st = merge_lang(en, first, second)
        p = os.path.join(tgt, JDIR, lang + ".json")
        old = load(p) if os.path.exists(p) else None
        if old != data:
            dump(p, data); changed.append(lang + ".json")
        n = len(en) - st["missing"]
        report.append(f"| {lang} | {n}/{len(en)} | {100*n/len(en):.0f}% | {st['bad_placeholders']} |")
    print("\n".join(changed) if changed else "no changes")
    if a.report:
        with open(a.report, "w", encoding="utf-8") as f:
            f.write("| language | translated | % | dropped (placeholder mismatch) |\n|---|---|---|---|\n")
            f.write("\n".join(report) + "\n")


def cmd_check(a):
    bad = 0
    en = flat(load(os.path.join(a.dir, JDIR, "en.json")))
    for lang in sorted(langs(a.dir) - {"en"}):
        try:
            d = flat(load(os.path.join(a.dir, JDIR, lang + ".json")))
        except ValueError as e:
            print(f"::error::{lang}.json: invalid JSON: {e}"); bad += 1; continue
        extra = sorted(set(d) - set(en))
        wrong = [k for k in d if k in en and not usable(d[k], en[k])]
        if extra or wrong:
            bad += 1
            print(f"::error::{lang}.json: {len(extra)} keys not in en.json, {len(wrong)} empty/placeholder-mismatch values"
                  f" (e.g. {', '.join(k.replace(chr(0), '.') for k in (extra + wrong)[:3])})")
    print("check failed" if bad else f"check ok ({len(langs(a.dir))} files, {len(en)} keys)")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    m = sp.add_parser("merge"); m.add_argument("--main", required=True); m.add_argument("--i18n", required=True)
    m.add_argument("--target", choices=["i18n", "main"], required=True)
    m.add_argument("--prefer", choices=["i18n", "main"], default="i18n"); m.add_argument("--report")
    c = sp.add_parser("check"); c.add_argument("dir")
    a = ap.parse_args()
    sys.exit(cmd_merge(a) if a.cmd == "merge" else cmd_check(a))


if __name__ == "__main__":
    main()
