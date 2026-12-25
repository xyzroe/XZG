#!/usr/bin/env python3
"""Switch legacy (Arduino) XZG devices to a new release: verify, then write releases:latest/xzg.json and releases:20240914/manifest.json.

Legacy devices read raw.githubusercontent.com/xyzroe/XZG/refs/heads/releases/latest/xzg.json and, when "version" is newer,
offer releases/download/<version>/XZG_<version>.ota.bin (= the migration bridge, make_release.py --legacy-alias).
  offer   : tag must be YYYYMMDD[.n], newer than the current xzg.json for the legacy compareVersions, == /releases/latest,
            latest/download/manifest.json has tag == tag and a bridge, XZG_<tag>.ota.bin sha256 == bridge sha256,
            no XZG_<tag>.fs.bin (would be written to LittleFS at boot). Writes {"name","version","fw_sha"} WITHOUT fs_sha,
            then replays the legacy logic (legacy_sim.py) on the new file.
            20240926, .1 and .2 read 20240914/manifest.json: the bridge becomes its first build, under a chip name that no
            web installer looks for, so installing 20240914 over USB keeps working.
            20240914 and older read the GitHub API, nothing can be switched there: the release has to be the first of the list
            with the bridge as its first two assets (make_release.py). Refused if it is not.
  restore : writes RESTORE (the exact pre-switch content, legacy 20261115) back and removes the extra build. The GitHub API keeps
            offering: to stop that, delete the two assets 00_XZG_<tag>.ota.bin and 01_XZG_<tag>.ota.bin.
Writes these two files only; committing/pushing is the workflow's job (.github/workflows/legacy_offer.yml).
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


OLD_MANIFEST = os.path.join("20240914", "manifest.json")
OLD_CHIP = "XZG-OTA"  # chipFamily of the extra build


def old_manifest(txt, url):
    """20240914/manifest.json with (url) or without (None) the build for the updater of 20240926.x"""
    d = json.loads(txt)
    d["builds"] = [b for b in d["builds"] if b.get("chipFamily") != OLD_CHIP]
    if url:
        d["builds"].insert(0, {"chipFamily": OLD_CHIP, "parts": [{"path": url, "offset": 0}]})
    return dump(d)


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
    mpath = os.path.join(a.releases_dir, OLD_MANIFEST)
    old_man = open(mpath).read() if os.path.isfile(mpath) else die("%s is missing" % OLD_MANIFEST)
    if a.mode == "restore":
        new, new_man = RESTORE, old_manifest(old_man, None)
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
        ota = "%s/download/%s/XZG_%s.ota.bin" % (rel, tag, tag)
        # 20240914 and older: the list exactly as such a device gets it
        code, body = get("%s/repos/%s/releases" % (a.api, a.repo), tok, "application/vnd.github+json")
        rels = json.loads(body) if code == 200 else []
        if not rels or rels[0]["tag_name"] != tag:
            die("the first release of the GitHub list is %r, not %s: 20240914 and older look only there (a newer nightly?)"
                % (rels and rels[0]["tag_name"], tag))
        want = legacy_sim.offer_names(tag)
        if [x["name"] for x in rels[0]["assets"][:2]] != want:
            die("the first two assets of %s are %s, not %s" % (tag, [x["name"] for x in rels[0]["assets"][:2]], want))
        for n in want:
            code, img = get("%s/download/%s/%s" % (rel, tag, n))
            if code != 200 or hashlib.sha256(img).hexdigest() != br["sha256"]:
                die("%s is not the bridge of the manifest (HTTP %s)" % (n, code))
        for dev in ("20240504", "20240603.1", "20240607", "20240914"):
            url, ver = legacy_sim.latest_from_api(body, dev)
            if ver != tag or not url.endswith(want[1]):
                die("legacy replay for %s: %r %r" % (dev, url, ver))
        new_man = old_manifest(old_man, ota)
        if legacy_sim.latest_from_esp_manifest(new_man) != (ota, tag):
            die("legacy replay for 20240926")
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
    diff += "".join(difflib.unified_diff(old_man.splitlines(True), new_man.splitlines(True), "a/" + OLD_MANIFEST, "b/" + OLD_MANIFEST))
    print(diff or "nothing to change")
    if a.dry_run:
        print("dry run: nothing written")
        return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(new_txt)
    with open(mpath, "w") as f:
        f.write(new_man)
    print("written", path, mpath)


if __name__ == "__main__":
    main()
