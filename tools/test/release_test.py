#!/usr/bin/env python3
"""Run make_release.py on the existing build/ into a temp dir and verify the manifest."""
import hashlib, json, os, subprocess, sys, tempfile

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
with tempfile.TemporaryDirectory() as out:
    tag = subprocess.check_output([sys.executable, os.path.join(root, "tools/release/make_release.py"),
                                   "--repo", "o/r", "--out", out, "--notes", "test", "--allow-dirty", "esp32=" + os.path.join(root, "build")],
                                  text=True).strip()
    m = json.load(open(os.path.join(out, "manifest.json")))
    pd = json.load(open(os.path.join(root, "build/project_description.json")))
    assert m["schema"] == 1 and m["chip"] == "esp32" and m["tag"] == tag
    assert m["version"] == pd["project_version"], m["version"]
    assert m["url"] == "https://github.com/o/r/releases/tag/" + tag
    assert tag == "v%s-%s" % (m["version"][:8], m["commit"])
    assert isinstance(m["ts"], int) and m["ts"] > 0
    for k in ("app", "fs"):
        p = os.path.join(out, m[k]["file"])
        assert m["variants"]["esp32"][k]["sha256"] == m[k]["sha256"], k
        d = open(p, "rb").read()
        assert m[k]["size"] == len(d) and m[k]["sha256"] == hashlib.sha256(d).hexdigest(), k
    assert m["fs"]["size"] == 0xB0000 and m["fs"]["rev"]
print("OK", tag)
