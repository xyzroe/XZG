#!/usr/bin/env python3
"""Compact list of the GitHub releases for the web UI's all-releases window (read through raw.githubusercontent.com,
so the device and the browser never need api.github.com). Published to the data branch `releases-list` of the repo
by .github/workflows/releases_list.yml (docs/GITHUB_MIRROR.md).

usage: releases_list.py --repo xyzroe/XZG --out releases.json          (GitHub API; token from GH_TOKEN/GITHUB_TOKEN)
       releases_list.py --from api.json --out releases.json            (saved /releases JSON, for tests)

Output: {"v":1,"releases":[{"tag":..,"date":..,"pre":bool,"body":..,"assets":[names]}, ...]} newest first, drafts skipped."""
import argparse, json, os, sys, urllib.request

MAX = 60  # releases kept; the window shows all of them


def fetch(api, repo, token):
    out, page = [], 1
    while True:
        rq = urllib.request.Request("%s/repos/%s/releases?per_page=100&page=%d" % (api, repo, page),
                                    headers={"Accept": "application/vnd.github+json", "User-Agent": "xzg-releases-list"})
        if token:
            rq.add_header("Authorization", "Bearer " + token)
        with urllib.request.urlopen(rq, timeout=60) as r:
            got = json.load(r)
        out += got
        if len(got) < 100:
            return out
        page += 1


def compact(rels):
    rels = [r for r in rels if not r.get("draft")]
    rels.sort(key=lambda r: r.get("published_at") or r.get("created_at") or "", reverse=True)
    return {"v": 1, "releases": [{"tag": r["tag_name"], "date": r.get("published_at") or r.get("created_at") or "",
                                  "pre": bool(r.get("prerelease")), "body": (r.get("body") or "").replace("\r\n", "\n"),
                                  "assets": [a["name"] for a in r.get("assets") or []]} for r in rels[:MAX]]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "xyzroe/XZG"))
    ap.add_argument("--api", default=os.environ.get("GITHUB_API_URL", "https://api.github.com"))
    ap.add_argument("--from", dest="src", help="saved /releases JSON instead of the API")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    rels = json.load(open(a.src)) if a.src else fetch(a.api, a.repo, os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN"))
    if not isinstance(rels, list):
        sys.exit("not a release list")
    data = compact(rels)
    with open(a.out, "w") as f:
        json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
        f.write("\n")
    print("%s: %d releases, %d bytes" % (a.out, len(data["releases"]), os.path.getsize(a.out)))


if __name__ == "__main__":
    main()
