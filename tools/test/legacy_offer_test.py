#!/usr/bin/env python3
"""legacy_offer.py + legacy_sim.py against a local mock of GitHub (api, release downloads, raw releases branch). No network.
Optional: LEGACY_REPO=<checkout of xyzroe/XZG> (default ~/xzg_development/XZG) -> checks that legacy_sim still matches the
legacy sources (function bodies at LEGACY_REF, default origin/legacy)."""
import hashlib, http.server, json, os, shutil, subprocess, sys, tempfile, threading

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(root, "tools", "release"))
import legacy_sim  # noqa: E402

TAG = "20261228"
ORIG = '{\n  "name": "XZG Firmware",\n  "version": "20261115",\n  "fw_sha": "7d06ee4",\n  "fs_sha": "f8fa7af"\n}\n'
state = {"latest": TAG, "files": {}, "first": TAG}
OLDMAN = json.dumps({"name": "XZG Firmware", "version": "20240914", "builds": [{"chipFamily": "ESP32", "improv": False, "parts": [
    {"path": "https://raw.githubusercontent.com/xyzroe/XZG/releases/20240914/XZG_20240914.full.bin", "offset": 0}]}]}, indent=2) + "\n"
USER = {k: "https://api.github.com/users/github-actions%5Bbot%5D/" + k for k in ("login", "avatar_url", "url", "html_url", "followers_url", "following_url",
        "gists_url", "starred_url", "subscriptions_url", "organizations_url", "repos_url", "events_url", "received_events_url", "type")}


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def body(self):
        p = self.path
        if p == "/api/repos/xyzroe/XZG/releases/latest":
            return json.dumps({"tag_name": state["latest"]}).encode() if state["latest"] else None
        if p == "/api/repos/xyzroe/XZG/releases":
            return json.dumps([release(t) for t in dict.fromkeys([state["first"], state["latest"], "20261115"]) if t]).encode()
        if p == "/raw/latest/xzg.json":
            f = os.path.join(rel_dir, "latest", "xzg.json")
            return open(f, "rb").read() if os.path.isfile(f) else None
        pre = "/web/xyzroe/XZG/releases/"
        if p == pre + "latest/download/manifest.json" and state["latest"]:
            return state["files"].get("%s/manifest.json" % state["latest"])
        if p.startswith(pre + "download/"):
            return state["files"].get(p[len(pre + "download/"):])
        return None

    def do_GET(self, head=False):
        b = self.body()
        self.send_response(200 if b is not None else 404)
        self.send_header("Content-Length", str(len(b or b"")))
        self.end_headers()
        if b and not head:
            self.wfile.write(b)

    def do_HEAD(self):
        self.do_GET(True)


tmp = tempfile.mkdtemp()
rel_dir = os.path.join(tmp, "releases")
os.makedirs(rel_dir + "/latest")
srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
threading.Thread(target=srv.serve_forever, daemon=True).start()
B = "http://127.0.0.1:%d" % srv.server_port
RAW, DL = B + "/raw/latest/xzg.json", B + "/web/xyzroe/XZG/releases/download/"


def release(tag):
    """as the GitHub API returns it: same keys and order, assets by name"""
    names = [f.split("/")[1] for f in state["files"] if f.startswith(tag + "/")] + ["flash.json", "xzg-loader-esp32-%s.bin" % tag]
    u = "https://api.github.com/repos/xyzroe/XZG/releases/"
    return {"url": u + "1", "assets_url": u + "1/assets", "upload_url": u + "1/assets{?name,label}", "html_url": DL + tag, "id": 1, "author": USER,
            "node_id": "RE_kwDOLlMpgs4", "tag_name": tag, "target_commitish": "main", "name": tag, "draft": False, "immutable": False,
            "prerelease": False, "created_at": "2026-12-25T00:16:29Z", "updated_at": "2026-12-25T00:33:44Z", "published_at": "2026-12-25T00:33:44Z",
            "assets": [{"url": u + "assets/1", "id": 1, "node_id": "RA_kwDOLlMpgs434k1S", "name": n, "label": "", "uploader": USER,
                        "content_type": "application/octet-stream", "state": "uploaded", "size": 1, "digest": "sha256:" + hashlib.sha256(n.encode()).hexdigest(),
                        "download_count": 1, "created_at": "2026-12-25T00:33:19Z", "updated_at": "2026-12-25T00:33:20Z",
                        "browser_download_url": DL + tag + "/" + n} for n in legacy_sim.github_order(names)],
            "tarball_url": u, "zipball_url": u, "body": "x" * 4000}


def publish(tag, bridge=b"\xE9" + b"\x01" * 780000, alias=None, fs=False):
    man = {"schema": 2, "tag": tag, "commit": "abcdef1234", "bridge": {"esp32": {
        "file": "xzg-bridge-esp32-%s.bin" % tag, "size": len(bridge), "sha256": hashlib.sha256(bridge).hexdigest()}}}
    state["files"]["%s/manifest.json" % tag] = json.dumps(man).encode()
    state["files"]["%s/XZG_%s.ota.bin" % (tag, tag)] = bridge if alias is None else alias
    for n in legacy_sim.offer_names(tag):
        state["files"]["%s/%s" % (tag, n)] = bridge
    if fs:
        state["files"]["%s/XZG_%s.fs.bin" % (tag, tag)] = b"fs"


def offer(*extra, ok=True):
    r = subprocess.run([sys.executable, os.path.join(root, "tools/release/legacy_offer.py"), "--releases-dir", rel_dir,
                        "--api", B + "/api", "--web", B + "/web", *extra], capture_output=True, text=True)
    assert (r.returncode == 0) == ok, (extra, r.stdout, r.stderr)
    return r.stdout + r.stderr


def sim(dev, commit):
    return legacy_sim.simulate(RAW, DL, dev, commit)


def xzg():
    return open(os.path.join(rel_dir, "latest", "xzg.json")).read()


try:
    open(os.path.join(rel_dir, "latest", "xzg.json"), "w").write(ORIG)
    os.makedirs(rel_dir + "/20240914")
    MP = os.path.join(rel_dir, "20240914", "manifest.json")
    open(MP, "w").write(OLDMAN)
    # today: legacy device 20261115 with the matching FS sees nothing
    r = sim("20261115", "f8fa7af")
    assert not r["update"] and not r["fs_download"], r
    # Arduino semantics of compareVersions
    c = legacy_sim.compare_versions
    assert c("20261228", "20261115") > 0 and c("nightly", "20261115") < 0 and c("v1.0", "20240914") < 0
    assert c("20261115", "20261115") == 0 and c("20261115.1", "20261115") < 0, "legacy quirk: .n is NOT newer than the plain tag"
    publish(TAG)
    # refusals
    offer("--tag", "nightly", ok=False)
    offer("--tag", "20261101", ok=False)                       # older than 20261115
    offer("--tag", "20261115", "--dry-run", ok=False)          # not newer, and not Latest
    state["latest"] = "20240914"
    assert "releases/latest" in offer("--tag", TAG, ok=False)
    state["latest"] = TAG
    publish(TAG, alias=b"\xE9other")
    assert "not the bridge" in offer("--tag", TAG, ok=False)
    publish(TAG, fs=True)
    assert "fs.bin" in offer("--tag", TAG, ok=False)
    del state["files"]["%s/XZG_%s.fs.bin" % (TAG, TAG)]
    del state["files"]["%s/manifest.json" % TAG]
    offer("--tag", TAG, ok=False)
    publish(TAG)
    assert xzg() == ORIG
    # 20240914 and older: only the first release of the list and its first two assets count
    state["first"] = "nightly"
    assert "first release of the GitHub list" in offer("--tag", TAG, ok=False)
    state["first"] = TAG
    n0, n1 = legacy_sim.offer_names(TAG)
    keep = state["files"].pop("%s/%s" % (TAG, n0))
    assert "first two assets" in offer("--tag", TAG, ok=False)
    state["files"]["%s/%s" % (TAG, n0)] = b"\xE9x"
    assert "is not the bridge" in offer("--tag", TAG, ok=False)
    state["files"]["%s/%s" % (TAG, n0)] = keep
    body = json.dumps([release(TAG)])
    L = legacy_sim.latest_from_api
    for dev in ("20240421", "20240504", "20240525.1.1", "20240603.1", "20240607", "20240707", "20240914"):
        assert L(body, dev) == (DL + "%s/%s" % (TAG, n1), TAG), dev
    rel = release(TAG)
    pool = legacy_sim.json_pool(rel)
    assert 3000 < pool < 6500, pool                                # far from the 8192 bytes of the old firmware
    rel["author"] = {str(i): "x" * 90 + str(i) for i in range(60)}
    assert L(json.dumps([rel]), "20240914") == ("", "")
    # a file name without "_<tag>" is no version for 20240607 and later (seen on hardware), and today's list offers nothing
    assert legacy_sim.version_of("https://x/releases/download/20261228/00-bridge-20261228.ota.bin", "20240914") != "20261228"
    assert legacy_sim.version_of("https://x/releases/download/20261228/manifest.json", "20240914") == ""
    assert legacy_sim.github_order(["XZG_1.ota.bin", "xzg-a", "flash.json", "manifest.json", "01_X", "00_X"]) == ["00_X", "01_X", "flash.json", "manifest.json", "xzg-a", "XZG_1.ota.bin"]
    assert open(MP).read() == OLDMAN
    # dry run: diff only
    out = offer("--tag", TAG, "--dry-run")
    assert '+  "version": "20261228"' in out and '-  "fs_sha"' in out and xzg() == ORIG, out
    # offer
    offer("--tag", TAG)
    j = json.loads(xzg())
    assert j == {"name": "XZG Firmware", "version": TAG, "fw_sha": "abcdef1"}, j
    # 20240926.x: first build of 20240914/manifest.json; web installers still find the ESP32 build
    m = json.load(open(MP))
    assert legacy_sim.latest_from_esp_manifest(open(MP).read()) == (B + "/web/xyzroe/XZG/releases/download/%s/XZG_%s.ota.bin" % (TAG, TAG), TAG)
    assert [b for b in m["builds"] if b["chipFamily"] == "ESP32"] == json.loads(OLDMAN)["builds"] and len(m["builds"]) == 2, m
    assert legacy_sim.latest_from_esp_manifest(OLDMAN)[1] == "20240914"
    r = sim("20261115", "f8fa7af")
    assert r["update"] and r["ota_url"] == DL + "%s/XZG_%s.ota.bin" % (TAG, TAG) and r["ota_status"] == 200, r
    assert not r["fs_download"] and not r["fs_written"], r
    r = sim("20240914", "1234567")
    assert r["update"] and not r["fs_download"], r
    r = sim("20261115", None)                                    # /x/commit missing: FS GET -> 404 -> nothing written
    assert r["fs_download"] and r["fs_status"] == 404 and not r["fs_written"], r
    # the detector works: a release WITH XZG_<tag>.fs.bin would be written at boot
    state["files"]["%s/XZG_%s.fs.bin" % (TAG, TAG)] = b"fs"
    assert sim("20261115", None)["fs_written"]
    del state["files"]["%s/XZG_%s.fs.bin" % (TAG, TAG)]
    # CLI
    cli = [sys.executable, os.path.join(root, "tools/release/legacy_sim.py"), "--manifest-url", RAW, "--download-base", DL,
           "--device-version", "20261115", "--commit", "f8fa7af"]
    o = subprocess.run(cli, capture_output=True, text=True)
    assert o.returncode == 0 and "update available 20261228" in o.stdout and "fs: no download" in o.stdout, o.stdout
    # a later tag of the same day is offered over the first one only with a dot suffix (string compare of the suffix)
    offer("--tag", TAG, "--dry-run")                              # same version again: allowed (idempotent re-run)
    # restore: byte-identical to the pre-switch file, devices on 20261115 see nothing
    offer("--mode", "restore")
    assert xzg() == ORIG and open(MP).read() == OLDMAN
    r = sim("20261115", "f8fa7af")
    assert not r["update"] and not r["fs_download"], r
    # nightly in xzg.json would never be offered
    open(os.path.join(rel_dir, "latest", "xzg.json"), "w").write('{"version":"nightly"}')
    assert not sim("20261115", "f8fa7af")["update"]
finally:
    srv.shutdown()
    shutil.rmtree(tmp)

repo = os.environ.get("LEGACY_REPO", os.path.expanduser("~/xzg_development/XZG"))
if os.path.exists(os.path.join(repo, ".git")):
    # legacy Arduino sources live on the "legacy" branch since main became the IDF firmware
    ref = os.environ.get("LEGACY_REF")
    if not ref:
        has = subprocess.run(["git", "rev-parse", "-q", "--verify", "origin/legacy"], cwd=repo, capture_output=True).returncode == 0
        ref = "origin/legacy" if has else "origin/main"
    for f, sigs in legacy_sim.LEGACY_FUNCS.items():
        src = subprocess.check_output(["git", "show", ref + ":" + f], cwd=repo, text=True)
        for s in sigs:
            assert legacy_sim.legacy_body_sha(src, s) == legacy_sim.LEGACY_SRC_SHA[s], "legacy source changed: %s %s" % (f, s)
        if f == "src/web.cpp":
            assert legacy_sim.FW_UPDATE_RELEASE_MANIFEST_URL in src and legacy_sim.FW_UPDATE_URL_BASE in src
    print("legacy sources match (%s %s)" % (repo, ref))
else:
    print("SKIP legacy source check (no %s)" % repo)
print("OK")
