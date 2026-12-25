#!/usr/bin/env python3
"""tools/release/webinstall.py snapshot against a mock GitHub (release list + asset downloads) with dists made by make_release.py:
only stable releases, every release kept, shared parts once, cache reuse, sha256 checks, and the emulated ESP Web Tools flash
(erase + parts) is byte-identical to the release -full.bin."""
import hashlib, http.server, json, os, re, shutil, subprocess, sys, tempfile, threading

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
W = [sys.executable, os.path.join(root, "tools/release/webinstall.py")]
commit = subprocess.check_output(["git", "rev-parse", "--short=7", "HEAD"], cwd=root, text=True).strip()
VARS = ["esp32-4mb", "esp32-16mb", "esp32s3-8mb-octal", "esp32-4mb-solo"]


def parts(csv):
    r = {}
    for line in open(os.path.join(root, csv)):
        f = [x.strip() for x in line.split("#")[0].split(",")]
        if len(f) >= 5 and f[0]:
            r[f[0]] = (int(f[3], 0), int(f[4], 0))
    return r


def image(path, ver, size, fill, cores=2):
    b = bytearray(bytes([fill]) * size)
    b[0] = 0xE9
    b[0x30:0x30 + 32] = ver.encode().ljust(32, b"\0")
    b[288:296] = b"CORS" + bytes([cores, 0, 0, 0])
    open(path, "wb").write(b)


def make_dist(tmp, tag, fill):
    """synthetic builds -> make_release.py -> dist (4 variants, both loaders, bridge)"""
    ver, w = "%s (%s)" % (tag, commit), os.path.join(tmp, "b-" + tag)
    args = []
    for n in VARS:
        chip, mb = re.match(r"(esp32s?3?)-(\d+)mb", n).groups()
        b = os.path.join(w, n)
        os.makedirs(b + "/bootloader"); os.makedirs(b + "/partition_table")
        csv = "partitions_%smb.csv" % mb
        open(b + "/sdkconfig", "w").write('CONFIG_ESPTOOLPY_FLASHSIZE="%sMB"\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="%s"\n%s' % (
            mb, csv, "CONFIG_SPIRAM_MODE_OCT=y\n" if n.endswith("octal") else "CONFIG_FREERTOS_UNICORE=y\n" if n.endswith("solo") else ""))
        json.dump({"project_version": ver, "target": chip, "app_bin": "XZG_esp-idf.bin"}, open(b + "/project_description.json", "w"))
        image(b + "/XZG_esp-idf.bin", ver, 300000 + fill, fill, 1 if n.endswith("solo") else 2)
        open(b + "/littlefs.bin", "wb").write(bytes([fill + 1]) * parts(csv)["littlefs"][1])
        open(b + "/bootloader/bootloader.bin", "wb").write(b"\x33" * 20000)
        open(b + "/partition_table/partition-table.bin", "wb").write(b"\x44" * 3072)
        args.append("%s=%s" % (n, b))
    for c in ("esp32", "esp32s3"):
        b = os.path.join(w, "ldr-" + c); os.makedirs(b)
        image(b + "/xzg_loader.bin", "ldr1", 500000, 0x55, 1)
        json.dump({"project_version": "ldr1"}, open(b + "/project_description.json", "w"))
        args += ["--loader", "%s=%s" % (c, b)]
    br = os.path.join(w, "bridge"); os.makedirs(br)
    bb = bytearray(b"\x66" * 1000); bb[0], bb[12], bb[13], bb[23] = 0xE9, 0, 0, 1; bb[288:296] = b"CORS\1\0\0\0"  # plain ESP32 image: chip id 0 (WP1 legacy alias check)
    open(br + "/xzg_bridge.bin", "wb").write(bb)
    fsrev = os.path.join(w, "fsrev.txt"); open(fsrev, "w").write("abc1234\n")
    out = os.path.join(tmp, "dist-" + tag)
    subprocess.check_call([sys.executable, os.path.join(root, "tools/release/make_release.py"), "--tag", tag, "--out", out, "--fsrev",
                           fsrev, "--certs", os.path.join(root, "tools/bridge/certs/loader_roots.pem"), "--bridge", "esp32=" + br,
                           "--allow-dirty", "--partial"] + args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return out


class Mock:
    """mock GitHub: /api/repos/xyzroe/XZG/releases (one page) + /dl/<tag>/<asset>"""

    def __init__(self):
        self.files, self.rels = {}, []
        me = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                m = re.fullmatch(r"/api/repos/xyzroe/XZG/releases\?per_page=100&page=(\d+)", self.path)
                b = json.dumps(me.rels if m.group(1) == "1" else []).encode() if m else me.files.get(self.path)
                self.send_response(200 if b is not None else 404)
                self.send_header("Content-Length", str(len(b or b"")))
                self.end_headers()
                self.wfile.write(b or b"")
        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        self.base = "http://127.0.0.1:%d" % self.srv.server_port

    def publish(self, tag, dist, **kw):
        assets = []
        for f in sorted(os.listdir(dist)):
            if kw.get("drop") == f:
                continue
            u = "/dl/%s/%s" % (tag, f)
            self.files[u] = open(os.path.join(dist, f), "rb").read()
            assets.append({"name": f, "size": len(self.files[u]), "browser_download_url": self.base + u})
        self.rels.append({"tag_name": tag, "draft": kw.get("draft", False), "prerelease": kw.get("pre", False), "assets": assets,
                          "published_at": "2026-12-28T10:00:00Z"})


def main():
    tmp = tempfile.mkdtemp()
    mk = Mock()
    B = mk.base

    def run(*a, ok=True):
        r = subprocess.run(W + list(a), capture_output=True, text=True, env=dict(os.environ, GITHUB_API_URL=B + "/api"))
        assert (r.returncode == 0) == ok, (a, r.stdout, r.stderr)
        return r.stdout + r.stderr



    try:
        d1, d2 = make_dist(tmp, "20261228", 0x11), make_dist(tmp, "20270105", 0x21)
        mk.publish("20261228", d1); mk.publish("20270105", d2)
        mk.publish("20270110", d2, pre=True); mk.publish("20270111", d2, draft=True); mk.publish("nightly", d2, pre=True)
        mk.publish("20270112", d2, drop="flash.json")          # no flash.json: not installable
        legacy = os.path.join(tmp, "rel"); os.makedirs(legacy + "/20261115"); os.makedirs(legacy + "/latest")
        open(legacy + "/20261115/manifest.json", "w").write("{}")
        s1 = os.path.join(tmp, "snap1")
        out = run("snapshot", "--out", s1, "--legacy-releases", legacy, "--require-tag", "20270105")
        run("check", "--dir", s1)
        idx = json.load(open(os.path.join(s1, "index.json")))
        assert [(e["tag"], e["kind"]) for e in idx["releases"]] == [("20270105", "idf"), ("20261228", "idf"), ("20261115", "legacy")], idx
        assert sorted(os.listdir(s1)) == ["20261228", "20270105", "README.md", "index.json"]
        for tag, dist in (("20261228", d1), ("20270105", d2)):
            man = json.load(open(os.path.join(dist, "manifest.json")))
            for v in VARS:
                mf = json.load(open(os.path.join(s1, tag, "manifest-%s.json" % v)))
                assert "new_install_prompt_erase" not in mf and mf["builds"][0]["improv"] is False   # => ESP Web Tools always erases
                assert len(mf["builds"][0]["parts"]) == 6
                img = subprocess.run(W + ["image", "--dir", s1, "--manifest", "%s/manifest-%s.json" % (tag, v), "--flash-mb",
                                          str(man["variants"][v]["flash"]), "--out", os.path.join(tmp, "img")], check=True)
                full = open(os.path.join(dist, man["variants"][v]["full"]["file"]), "rb").read()
                assert open(os.path.join(tmp, "img"), "rb").read() == full, "erase + parts != full.bin for %s %s" % (tag, v)
            stored = os.listdir(os.path.join(s1, tag))
            assert not [f for f in stored if f.endswith("-full.bin") or "bridge" in f or f.startswith("XZG_")], stored
            assert stored.count("xzg-loader-esp32-%s.bin" % tag) == 1 and stored.count("xzg-certs-%s.bin" % tag) == 1
            refs = [p["path"] for v in VARS for p in json.load(open(os.path.join(s1, tag, "manifest-%s.json" % v)))["builds"][0]["parts"]]
            assert sum(r.endswith("/xzg-certs-%s.bin" % tag) for r in refs) == 4 and sum(r.endswith("loader-esp32-%s.bin" % tag) for r in refs) == 3
            assert all(r.startswith("https://raw.githubusercontent.com/xyzroe/XZG/installer/%s/" % tag) for r in refs)
        # rebuild with the previous snapshot as cache: same result, apps/fs/loaders/certs not downloaded again; a bad cache file is ignored
        open(os.path.join(s1, "20261228", "xzg-esp32-4mb-20261228.bin"), "ab").write(b"x")
        s2 = os.path.join(tmp, "snap2")
        out = run("snapshot", "--out", s2, "--cache", s1, "--legacy-releases", legacy)
        assert "from cache" in out and "(0 from cache)" not in out, out
        run("check", "--dir", s2)
        assert open(os.path.join(s2, "20261228/xzg-esp32-4mb-20261228.bin"), "rb").read() == open(os.path.join(d1, "xzg-esp32-4mb-20261228.bin"), "rb").read()
        # refusals: non-empty out, missing required tag, size limit, an asset that differs from the release manifest
        run("snapshot", "--out", s2, ok=False)
        run("snapshot", "--out", os.path.join(tmp, "s3"), "--require-tag", "20270201", "--require-wait", "0", ok=False)
        assert "limit" in run("snapshot", "--out", os.path.join(tmp, "s4"), "--limit-mb", "1", ok=False)
        mk.files["/dl/20261228/xzg-esp32-16mb-20261228.bin"] = b"\xE9corrupt"
        assert "differs" in run("snapshot", "--out", os.path.join(tmp, "s5"), ok=False)
    finally:
        mk.srv.shutdown()
        shutil.rmtree(tmp)
    print("OK")


if __name__ == "__main__":
    main()
