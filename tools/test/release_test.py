#!/usr/bin/env python3
"""Run make_release.py on the existing build/ into a temp dir and verify assets and manifest.json."""
import hashlib, json, os, subprocess, sys, tempfile

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
mk = [sys.executable, os.path.join(root, "tools/release/make_release.py")]
with tempfile.TemporaryDirectory() as out:
    tag = subprocess.check_output(mk + ["--out", out, "--notes", "test", "--allow-dirty", "esp32=" + os.path.join(root, "build")],
                                  text=True).strip()
    assert tag == "nightly", tag
    m = json.load(open(os.path.join(out, "manifest.json")))
    pd = json.load(open(os.path.join(root, "build/project_description.json")))
    assert m["schema"] == 1 and m["chip"] == "esp32" and m["tag"] == tag and "url" not in m
    assert m["version"] == pd["project_version"] and m["version"].endswith(m["commit"] + ")") or "-dirty" in m["version"], m["version"]
    assert isinstance(m["ts"], int) and m["ts"] > 0 and m["notes"] == "test"
    v = m["variants"]["esp32"]
    assert v["ptable"].endswith(".csv") and v["app"]["file"] == "xzg-esp32-nightly.bin" and v["fs"]["file"] == "xzg-esp32-nightly-fs.bin"
    if os.path.isfile(os.path.join(root, "build/merged-binary.bin")):
        assert v["full"]["file"] == "xzg-esp32-nightly-full.bin" and v["full"]["offset"] == 0
    for k in ("app", "fs"):
        assert v[k]["sha256"] == m[k]["sha256"], k
        for f, a in ((m[k]["file"], m[k]), (v[k]["file"], v[k])):
            d = open(os.path.join(out, f), "rb").read()
            assert a["size"] == len(d) and a["sha256"] == hashlib.sha256(d).hexdigest(), f
    assert m["fs"]["size"] == 0xB0000 and m["fs"]["rev"]
    # bad tags rejected (old v<date>-<hash> scheme included); removed --repo flag rejected
    for extra in (["--tag", "v20261215-abcdef0"], ["--tag", "2026121"], ["--repo", "o/r"]):
        r = subprocess.run(mk + ["--out", out, "--allow-dirty"] + extra, capture_output=True)
        assert r.returncode != 0, extra
print("OK", tag)
