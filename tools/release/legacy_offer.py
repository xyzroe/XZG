#!/usr/bin/env python3
"""Switch legacy (Arduino) XZG devices to a new release: verify, then write releases:latest/xzg.json.

Legacy devices read raw.githubusercontent.com/xyzroe/XZG/refs/heads/releases/latest/xzg.json and, when "version" is newer,
offer releases/download/<version>/XZG_<version>.ota.bin (= the migration bridge, make_release.py --legacy-alias).
  offer   : tag must be YYYYMMDD[.n], newer than the current xzg.json for the legacy compareVersions, == /releases/latest,
            latest/download/manifest.json has tag == tag and a bridge, XZG_<tag>.ota.bin sha256 == bridge sha256,
            no XZG_<tag>.fs.bin (would be written to LittleFS at boot). Writes {"name","version","fw_sha"} WITHOUT fs_sha,
            then replays the legacy logic (legacy_sim.py) on the new file.
  restore : writes RESTORE (the exact pre-switch content, legacy 20261115) back.
Writes <releases-dir>/latest/xzg.json only; committing/pushing is the workflow's job (.github/workflows/legacy_offer.yml).
--dry-run prints the diff and writes nothing. Exit != 0 = refused.
"""
import argparse, difflib, hashlib, json, os, re, sys, urllib.error, urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import legacy_sim  # noqa: E402

RESTORE = {"name": "XZG Firmware", "version": "20261115", "fw_sha": "7d06ee4", "fs_sha": "f8fa7af"}  # releases:latest/xzg.json before the switch


def die(msg):
    sys.exit("legacy_offer: REFUSED: " + msg)


def get(url, token=None, accept=None):
    req = urllib.request.Request(url)
    if token:
        req.add_header("Authorization", "Bearer " + token)
    if accept:
        req.add_header("Accept", accept)
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, b""
    except urllib.error.URLError as e:
        die("%s: %s" % (url, e.reason))


def dump(d):
    return json.dumps(d, indent=2) + "\n"  # byte-identical format to the legacy file


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", choices=["offer", "restore"], default="offer")
    ap.add_argument("--tag", help="release tag to offer (mode offer)")
    ap.add_argument("--repo", default="xyzroe/XZG")
    ap.add_argument("--releases-dir", required=True, help="checkout of the releases branch")
    ap.add_argument("--api", default="https://api.github.com")
    ap.add_argument("--web", default="https://github.com", help="base of <repo>/releases/... downloads")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()
    path = os.path.join(a.releases_dir, "latest", "xzg.json")
    old_txt = open(path).read() if os.path.isfile(path) else ""
    try:
        old = json.loads(old_txt) if old_txt else {}
    except ValueError:
        old = {}
    if a.mode == "restore":
        new = RESTORE
    else:
        tag = a.tag or die("--tag is required")
        if not re.fullmatch(r"\d{8}(\.\d+)?", tag):
            die("tag %r is not YYYYMMDD[.n]" % tag)
        cur = str(old.get("version", ""))
        if legacy_sim.compare_versions(tag, cur) <= 0 and tag != cur:
            die("legacy compareVersions(%s, %s) <= 0: legacy devices would not see it as newer" % (tag, cur))
        tok = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
        code, body = get("%s/repos/%s/releases/latest" % (a.api, a.repo), tok, "application/vnd.github+json")
        latest = json.loads(body).get("tag_name") if code == 200 else None
        if latest != tag:
            die("/releases/latest is %r (HTTP %s), not %s: publish the release as Latest first" % (latest, code, tag))
        rel = "%s/%s/releases" % (a.web, a.repo)
        code, body = get(rel + "/latest/download/manifest.json")
        if code != 200:
            die("latest/download/manifest.json: HTTP %s" % code)
        man = json.loads(body)
        if man.get("tag") != tag:
            die("latest manifest tag is %r" % man.get("tag"))
        br = (man.get("bridge") or {}).get("esp32")
        if not br:
            die("manifest has no esp32 bridge")
        code, img = get("%s/download/%s/XZG_%s.ota.bin" % (rel, tag, tag))
        if code != 200:
            die("XZG_%s.ota.bin: HTTP %s" % (tag, code))
        if hashlib.sha256(img).hexdigest() != br["sha256"] or len(img) != br["size"]:
            die("XZG_%s.ota.bin is not the bridge of the manifest" % tag)
        if img[0] != 0xE9 or len(img) > 0x140000:
            die("XZG_%s.ota.bin is not an ESP32 image that fits the legacy slot" % tag)
        code, _ = get("%s/download/%s/XZG_%s.fs.bin" % (rel, tag, tag))
        if code != 404:
            die("XZG_%s.fs.bin answers HTTP %s (must be 404: legacy devices would write it to LittleFS)" % (tag, code))
        new = {"name": "XZG Firmware", "version": tag, "fw_sha": man["commit"][:7]}
        # replay the legacy logic on the new content: typical devices must see the update and never write LittleFS
        for dev, commit in (("20261115", "f8fa7af"), ("20240914", "0000000"), ("20261115", None)):
            r = legacy_sim.simulate("", rel + "/download/", dev, commit, body=dump(new), fetch_images=False)
            if not r["update"] or r["fs_download"] and commit is not None:
                die("legacy replay for %s/%s: %s" % (dev, commit, r))
            if r["ota_url"] != "%s/download/%s/XZG_%s.ota.bin" % (rel, tag, tag):
                die("legacy replay url %s" % r["ota_url"])
    new_txt = dump(new)
    diff = "".join(difflib.unified_diff(old_txt.splitlines(True), new_txt.splitlines(True), "a/latest/xzg.json", "b/latest/xzg.json"))
    print(diff or "latest/xzg.json unchanged")
    if a.dry_run:
        print("dry run: nothing written")
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(new_txt)
    print("written", path)


if __name__ == "__main__":
    main()
