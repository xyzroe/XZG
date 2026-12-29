#!/usr/bin/env python3
"""tools/release/releases_list.py: compact list from a saved /releases answer (drafts out, newest first, assets as names)."""
import json, os, subprocess, sys, tempfile

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
api = [
    {"tag_name": "20261115", "draft": False, "prerelease": True, "published_at": "2026-11-15T15:42:20Z", "body": "a\r\nb",
     "assets": [{"name": "manifest.json", "download_count": 3}, {"name": "xzg-esp32-4mb-20261115.bin"}]},
    {"tag_name": "draft1", "draft": True, "prerelease": False, "published_at": None, "body": "x", "assets": []},
    {"tag_name": "20261228", "draft": False, "prerelease": False, "published_at": "2026-12-28T14:16:58Z", "body": None, "assets": []},
]
with tempfile.TemporaryDirectory() as d:
    src, out = os.path.join(d, "api.json"), os.path.join(d, "releases.json")
    json.dump(api, open(src, "w"))
    subprocess.check_call([sys.executable, os.path.join(root, "tools", "release", "releases_list.py"), "--from", src, "--out", out])
    got = json.load(open(out))
assert got["v"] == 1, got
r = got["releases"]
assert [x["tag"] for x in r] == ["20261228", "20261115"], r
assert r[0] == {"tag": "20261228", "date": "2026-12-28T14:16:58Z", "pre": False, "body": "", "assets": []}, r[0]
assert r[1]["pre"] is True and r[1]["body"] == "a\nb" and r[1]["assets"] == ["manifest.json", "xzg-esp32-4mb-20261115.bin"], r[1]
print("releases_list_test: all passed")
