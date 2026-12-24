#!/usr/bin/env python3
"""Web installer snapshot (ESP Web Tools) for the wiki page xzg.xyzroe.cc/install/.

GitHub release assets have no CORS (302 to release-assets.githubusercontent.com without Access-Control-Allow-Origin);
raw.githubusercontent.com has `*`. GitHub Releases stay the source of truth; the orphan branch `installer` is a pure,
regenerable snapshot, rebuilt from scratch by every stable release (release.yml job `webinstall`, ONE commit, force-pushed):

  installer/index.json                     all installable releases, newest first: ESP-IDF releases (this snapshot) +
                                           legacy releases (their manifests stay on the `releases` branch, not copied)
  installer/<tag>/<file>                   every file of flash.json for every variant, ONCE per release (loader per chip and
                                           certs are shared by several variants)
  installer/<tag>/manifest-<variant>.json  multi-part ESP Web Tools manifest: parts = flash.json list (boot 0x1000/0x0, ptable
                                           0x8000, app, loader, LittleFS, certs at their partition offsets)

Every stable release is kept forever (no pruning). A release is "stable" = not draft, not prerelease, tag YYYYMMDD[.n], has
manifest.json + flash.json. Install = ESP Web Tools "new install" with erase: the manifests have improv=false and no
new_install_prompt_erase, so ESP Web Tools always erases the whole flash first and then writes the parts. The result is
byte-identical to the release's -full.bin (nvs, otadata, persist, coredump = 0xFF: clean install; otadata blank = the
loader runs first). Keeping settings is the esptool flash.json procedure (same files, same offsets, no erase).

  webinstall.py snapshot --repo xyzroe/XZG --out inst [--cache prev_snapshot] [--legacy-releases rel] [--require-tag T]
  webinstall.py check    --dir inst
  webinstall.py image    --dir inst --manifest <tag>/manifest-<variant>.json --flash-mb 4 --out img.bin   # emulated flash
"""
import argparse, hashlib, json, os, re, shutil, sys, time, urllib.error, urllib.request

CHIP = {"esp32": "ESP32", "esp32s3": "ESP32-S3"}
TAG_RE = r"\d{8}(\.\d+)*"
RAW = "https://raw.githubusercontent.com/%s/%s/%s"


def die(msg):
    sys.exit("webinstall: " + msg)


def tag_key(t):
    return [int(x) for x in t.split(".")]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


class _NoAuthOnRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        new = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new is not None:
            new.remove_header("Authorization")
        return new


_open = urllib.request.build_opener(_NoAuthOnRedirect).open


def fetch(url, token=None, dest=None, tries=3):
    req = urllib.request.Request(url, headers={"User-Agent": "xzg-webinstall"})
    if token:
        req.add_header("Authorization", "Bearer " + token)
    for i in range(tries):
        try:
            with _open(req, timeout=120) as r:
                if dest is None:
                    return r.read()
                with open(dest, "wb") as f:
                    shutil.copyfileobj(r, f, 1 << 20)
                return dest
        except urllib.error.HTTPError as e:
            if e.code < 500 or i == tries - 1:
                die("%s: HTTP %s" % (url, e.code))
        except urllib.error.URLError as e:
            if i == tries - 1:
                die("%s: %s" % (url, e.reason))
        time.sleep(5 * (i + 1))


def stable_releases(api, repo, token):
    out, page = [], 1
    while True:
        rels = json.loads(fetch("%s/repos/%s/releases?per_page=100&page=%d" % (api, repo, page), token))
        if not rels:
            return out
        for r in rels:
            names = {a["name"]: a for a in r.get("assets", [])}
            if (not r.get("draft") and not r.get("prerelease") and re.fullmatch(TAG_RE, r["tag_name"])
                    and "manifest.json" in names and "flash.json" in names):
                out.append({"tag": r["tag_name"], "assets": names, "date": (r.get("published_at") or "")[:10]})
        page += 1


def known_sha(man):
    """file -> sha256 for every asset the release manifest describes"""
    k = {}
    for v in man.get("variants", {}).values():
        for key in ("app", "fs", "full"):
            if key in v:
                k[v[key]["file"]] = v[key]["sha256"]
    for e in list(man.get("loaders", {}).values()) + [man.get("certs") or {}]:
        if "file" in e:
            k[e["file"]] = e["sha256"]
    return k


def release_snapshot(rel, repo, out, cache, token):
    tag = rel["tag"]
    d = os.path.join(out, tag)
    os.makedirs(d, exist_ok=True)
    man = json.loads(fetch(rel["assets"]["manifest.json"]["browser_download_url"], token))
    fl = json.loads(fetch(rel["assets"]["flash.json"]["browser_download_url"], token))
    if man.get("tag") != tag or fl.get("tag") != tag:
        die("%s: manifest/flash.json are for %s/%s" % (tag, man.get("tag"), fl.get("tag")))
    shas, got, reused = known_sha(man), set(), 0
    manifests = {}
    for v, parts in sorted(fl["variants"].items()):
        info = man["variants"].get(v)
        if not info or info["chip"] not in CHIP:
            die("%s: variant %s not in manifest.json" % (tag, v))
        for p in parts:
            f = p["file"]
            if f in got:
                continue  # shared part (loader, certs): stored once per release
            if f not in rel["assets"]:
                die("%s: flash.json names %s, not a release asset" % (tag, f))
            dst, old = os.path.join(d, f), cache and os.path.join(cache, tag, f)
            if old and f in shas and os.path.isfile(old) and sha256(old) == shas[f]:
                shutil.copyfile(old, dst)
                reused += 1
            else:
                fetch(rel["assets"][f]["browser_download_url"], None, dst)
            if os.path.getsize(dst) != rel["assets"][f]["size"] or (f in shas and sha256(dst) != shas[f]):
                die("%s: %s size/sha256 differs from the release" % (tag, f))
            got.add(f)
        m = {"name": "XZG %s %s" % (tag, v), "version": tag,
             "builds": [{"chipFamily": CHIP[info["chip"]], "improv": False,
                         "parts": [{"path": RAW % (repo, "installer", "%s/%s" % (tag, p["file"])), "offset": int(p["offset"])}
                                   for p in sorted(parts, key=lambda x: x["offset"])]}]}
        with open(os.path.join(d, "manifest-%s.json" % v), "w") as fh:
            json.dump(m, fh, indent=1)
            fh.write("\n")
        manifests[v] = {"manifest": RAW % (repo, "installer", "%s/manifest-%s.json" % (tag, v)), "chip": info["chip"],
                        "flash": info["flash"]}
    print("%s: %d variants, %d files (%d from cache)" % (tag, len(manifests), len(got), reused))
    return {"tag": tag, "kind": "idf", "date": rel["date"] or "%s-%s-%s" % (tag[:4], tag[4:6], tag[6:8]),
            "manifests": manifests, "release": "https://github.com/%s/releases/tag/%s" % (repo, tag)}


def legacy_entries(rel_dir, repo):
    out = []
    for t in os.listdir(rel_dir) if rel_dir else []:
        if re.fullmatch(TAG_RE, t) and os.path.isfile(os.path.join(rel_dir, t, "manifest.json")):
            out.append({"tag": t, "kind": "legacy", "date": "%s-%s-%s" % (t[:4], t[4:6], t[6:8]),
                        "manifests": {"esp32": {"manifest": RAW % (repo, "releases", "%s/manifest.json" % t), "chip": "esp32"}},
                        "release": "https://github.com/%s/releases/tag/%s" % (repo, t)})
    return out


def dir_bytes(d):
    return sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(d) for f in fs)


def cmd_snapshot(a):
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    if os.path.exists(a.out) and os.listdir(a.out):
        die("%s is not empty (the snapshot is always built from scratch)" % a.out)
    os.makedirs(a.out, exist_ok=True)
    for i in range(6):  # a just-published release can take a moment to show up in the list
        rels = stable_releases(a.api, a.repo, token)
        if not a.require_tag or any(r["tag"] == a.require_tag for r in rels):
            break
        time.sleep(a.require_wait)
    else:
        die("release %s is not in the stable release list" % a.require_tag)
    entries = [release_snapshot(r, a.repo, a.out, a.cache, token) for r in sorted(rels, key=lambda r: tag_key(r["tag"]))]
    idf = {e["tag"] for e in entries}
    entries += [e for e in legacy_entries(a.legacy_releases, a.repo) if e["tag"] not in idf]
    entries.sort(key=lambda e: tag_key(e["tag"]), reverse=True)
    with open(os.path.join(a.out, "index.json"), "w") as f:
        json.dump({"schema": 1, "repo": a.repo, "updated": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
                   "releases": entries}, f, indent=1)
        f.write("\n")
    with open(os.path.join(a.out, "README.md"), "w") as f:
        f.write("Web installer snapshot (ESP Web Tools) of every stable XZG release: %s.\nGenerated by tools/release/webinstall.py "
                "from the GitHub release assets; rewritten as ONE orphan commit by every release. Do not edit.\n"
                % ", ".join(sorted(idf, key=tag_key, reverse=True)))
    mb = dir_bytes(a.out) / 1e6
    print("snapshot: %d ESP-IDF releases, %d legacy, %.1f MB raw" % (len(idf), len(entries) - len(idf), mb))
    if a.limit_mb and mb > a.limit_mb:
        die("snapshot is %.0f MB raw, limit %d MB" % (mb, a.limit_mb))


def flash_image(base, manifest_rel, flash_mb):
    """Emulates ESP Web Tools new install: erase the whole flash (0xFF), then write every part at its offset."""
    m = json.load(open(os.path.join(base, manifest_rel)))
    img = bytearray(b"\xff" * (flash_mb << 20))
    end = 0
    for p in m["builds"][0]["parts"]:
        rel = p["path"].split("/installer/", 1)[1]
        data = open(os.path.join(base, rel), "rb").read()
        if p["offset"] < end or p["offset"] + len(data) > len(img):
            die("%s: part %s overlaps or exceeds the flash" % (manifest_rel, rel))
        img[p["offset"]:p["offset"] + len(data)] = data
        end = p["offset"] + len(data)
    return bytes(img)


def cmd_check(a):
    idx = json.load(open(os.path.join(a.dir, "index.json")))
    tags = [e["tag"] for e in idx["releases"]]
    if tags != sorted(tags, key=tag_key, reverse=True) or len(set(tags)) != len(tags):
        die("index.json: tags not unique/sorted")
    pre = RAW % (idx["repo"], "installer", "")
    n = 0
    for e in idx["releases"]:
        if e["kind"] == "legacy":
            continue
        if e["kind"] != "idf" or not e["manifests"]:
            die("index.json: bad entry %s" % e["tag"])
        for v, m in e["manifests"].items():
            if not m["manifest"].startswith(pre):
                die("%s %s: manifest not on installer" % (e["tag"], v))
            mf = json.load(open(os.path.join(a.dir, m["manifest"][len(pre):])))
            b = mf["builds"][0]
            if b["chipFamily"] != CHIP[m["chip"]] or b.get("improv") is not False or mf.get("new_install_prompt_erase"):
                die("%s %s: chipFamily/improv/erase settings" % (e["tag"], v))
            if not all(isinstance(p["offset"], int) and p["path"].startswith(pre) for p in b["parts"]):
                die("%s %s: parts" % (e["tag"], v))
            flash_image(a.dir, m["manifest"][len(pre):], m["flash"])
            n += 1
    print("check ok: %d releases in the index, %d ESP-IDF manifests" % (len(tags), n))


def cmd_image(a):
    open(a.out, "wb").write(flash_image(a.dir, a.manifest, a.flash_mb))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    p = sp.add_parser("snapshot")
    p.add_argument("--repo", default="xyzroe/XZG")
    p.add_argument("--out", required=True)
    p.add_argument("--api", default=os.environ.get("GITHUB_API_URL", "https://api.github.com"))
    p.add_argument("--cache", help="previous snapshot: files whose sha256 matches the release manifest are not downloaded again")
    p.add_argument("--legacy-releases", help="checkout of the releases branch (only */manifest.json is read)")
    p.add_argument("--require-tag", help="fail unless this tag is in the snapshot (the release that triggered the run)")
    p.add_argument("--require-wait", type=int, default=10, help="seconds between the 6 listing attempts for --require-tag")
    p.add_argument("--limit-mb", type=int, default=0, help="fail if the raw snapshot is larger (0 = no limit)")
    p = sp.add_parser("check")
    p.add_argument("--dir", required=True)
    p = sp.add_parser("image")
    p.add_argument("--dir", required=True)
    p.add_argument("--manifest", required=True)
    p.add_argument("--flash-mb", type=int, required=True)
    p.add_argument("--out", required=True)
    a = ap.parse_args()
    {"snapshot": cmd_snapshot, "check": cmd_check, "image": cmd_image}[a.cmd](a)


if __name__ == "__main__":
    main()
