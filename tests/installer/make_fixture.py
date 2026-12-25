#!/usr/bin/env python3
"""Local fixture of the `installer` branch for page tests (the real branch is empty until a release is promoted): synthetic
builds of all 9 variants -> make_release.py -> mock GitHub -> tools/release/webinstall.py snapshot, plus one legacy entry.
Reuses tools/test/webinstall_test.py of a main checkout. Images are synthetic: never flash them.
usage: python3 make_fixture.py <main checkout> <out dir>   then serve <out dir>/.. and open install/?installer=<url of out dir>/"""
import json, os, subprocess, sys, tempfile
main, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
sys.path.insert(0, os.path.join(main, "tools/test"))
import webinstall_test as T
T.VARS = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal", "esp32-4mb-solo"]
tmp = tempfile.mkdtemp()
mk = T.Mock()
mk.publish("20261228", T.make_dist(tmp, "20261228", 0x11))
legacy = os.path.join(tmp, "rel", "20250101")
os.makedirs(legacy)
json.dump({"name": "XZG", "version": "20250101", "builds": [{"chipFamily": "ESP32", "parts": [{"path": "XZG_20250101.full.bin", "offset": 0}]}]},
          open(os.path.join(legacy, "manifest.json"), "w"))
r = subprocess.run(T.W + ["snapshot", "--out", out, "--legacy-releases", os.path.dirname(legacy)], capture_output=True, text=True,
                   env=dict(os.environ, GITHUB_API_URL=mk.base + "/api"))
print(r.stdout + r.stderr)
sys.exit(r.returncode)
