#!/usr/bin/env python3
"""Check the screenshot placeholders of the wiki against docs/screenshots.yml.

Run from the root of the mkdocs branch:  python3 scripts/check_screenshots.py
Exit code 0 = consistent, 1 = problems (printed).

A placeholder is a line of its own in a page:
    ![<alt text>](assets/images/wiki/<name>.png)
Every placeholder needs an entry in docs/screenshots.yml and every entry must be used
by one of the pages it names.
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS = os.path.join(ROOT, "docs")
SPEC = os.path.join(DOCS, "screenshots.yml")
IMG_DIR = os.path.join(DOCS, "assets", "images", "wiki")
LINE = re.compile(r"^\s*!\[[^\]]+\]\(assets/images/wiki/([a-z0-9]+(?:-[a-z0-9]+)*)\.png\)$")
ANYWHERE = re.compile(r"!\[[^\]\n]*\]\(assets/images/wiki/([^)\s]+)\)")
REQUIRED = ("name", "page", "device_page", "state", "viewport", "theme", "crop", "status")
STATUSES = ("current", "retake", "missing", "static")


def load_spec():
    entries = {}
    with open(SPEC, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            try:
                e = json.loads(line)
            except ValueError as exc:
                print("screenshots.yml line %d: not a JSON object: %s" % (n, exc))
                continue
            if not isinstance(e, dict):
                print("screenshots.yml line %d: not an object" % n)
                continue
            e["_line"] = n
            entries[e.get("name")] = e
    return entries


def main():
    spec = load_spec()
    problems = []
    used = {}
    for fn in sorted(os.listdir(DOCS)):
        if not fn.endswith(".md"):
            continue
        with open(os.path.join(DOCS, fn), encoding="utf-8") as f:
            for n, line in enumerate(f, 1):
                s = line.rstrip()
                m = LINE.match(s)
                if not m:
                    if ANYWHERE.search(s) and "assets/images/wiki/" in s:
                        problems.append("%s:%d: placeholder is not on a line of its own" % (fn, n))
                    continue
                name = m.group(1)
                used.setdefault(name, []).append(fn)
                if name not in spec:
                    problems.append("%s:%d: %s.png has no entry in screenshots.yml" % (fn, n, name))
    for name, e in spec.items():
        ln = e["_line"]
        for key in REQUIRED:
            if not e.get(key):
                problems.append("screenshots.yml line %d: %s: field %r missing" % (ln, name, key))
        if e.get("status") not in STATUSES:
            problems.append("screenshots.yml line %d: %s: unknown status %r" % (ln, name, e.get("status")))
        if not re.fullmatch(r"[a-z0-9]+(?:-[a-z0-9]+)*", name or ""):
            problems.append("screenshots.yml line %d: name %r is not lowercase-dash" % (ln, name))
        if e.get("theme") not in ("light", "dark"):
            problems.append("screenshots.yml line %d: %s: theme must be light or dark" % (ln, name))
        pages = [p.strip() for p in str(e.get("page", "")).split(",") if p.strip()]
        for p in pages:
            if not os.path.isfile(os.path.join(DOCS, p)):
                problems.append("screenshots.yml line %d: %s: page %s does not exist" % (ln, name, p))
            elif p not in used.get(name, []):
                problems.append("screenshots.yml line %d: %s: page %s does not show the image" % (ln, name, p))
        for p in used.get(name, []):
            if p not in pages:
                problems.append("screenshots.yml line %d: %s: shown in %s but not listed in page" % (ln, name, p))
        path = os.path.join(IMG_DIR, name + ".png")
        exists = os.path.isfile(path)
        if e.get("status") == "missing" and exists:
            problems.append("screenshots.yml line %d: %s: status missing, but the file exists" % (ln, name))
        if e.get("status") in ("current", "retake", "static") and not exists:
            problems.append("screenshots.yml line %d: %s: status %s, but the file is missing" % (ln, name, e.get("status")))

    count = {}
    for e in spec.values():
        count[e.get("status")] = count.get(e.get("status"), 0) + 1
    print("placeholders in pages: %d, entries in screenshots.yml: %d" % (len(used), len(spec)))
    print("by status: " + ", ".join("%s %d" % kv for kv in sorted(count.items())))
    for p in problems:
        print("PROBLEM: " + p)
    print("OK" if not problems else "%d problem(s)" % len(problems))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
