#!/usr/bin/env python3
"""Python port of the LEGACY (Arduino) XZG update logic, to test what legacy devices do with releases:latest/xzg.json.

Ported from xyzroe/XZG origin/main (2026-12, version 20261115):
  compare_versions   <- src/etc.cpp  compareVersions()     (Arduino String substring/indexOf/toInt/compareTo semantics)
  fetch_latest       <- src/web.cpp  fetchLatestEspFw()    (manifest URL web.cpp:29, image URL web.cpp:27-28 + 2270-2275)
  update_available   <- src/etc.cpp  checkUpdateAvail()    (compareVersions(latest, VERSION) > 0)
  check_file_sys     <- src/main.cpp checkFileSys()        (fs_sha vs /x/commit -> automatic FS download at boot)
  get_esp_update     <- src/web.cpp  getEspUpdate()        (Update.begin only on HTTP 200, follows redirects)
Older generations look elsewhere (checked in the sources of every tag; run on hardware: docs/OTA_UPDATE.md, "Legacy channel"):
  20240421-20240914  : GitHub API /releases, FIRST release, SECOND asset -> latest_from_api(). 20240415/20240420: only their web page, FIRST asset
  20240926-20240926.2: releases:20240914/manifest.json, first part of the first build -> latest_from_esp_manifest()
  20240927-20261115  : releases:latest/xzg.json -> fetch_latest()
LEGACY_SRC_SHA keeps the sha256 of those function bodies; tools/test/legacy_offer_test.py fails if the legacy source changes.

  legacy_sim.py --manifest-url http://127.0.0.1:8000/latest/xzg.json --download-base http://127.0.0.1:8000/download/ \\
      --device-version 20261115 [--commit f8fa7af | --no-commit-file]
  legacy_sim.py --api-list https://api.github.com/repos/xyzroe/XZG/releases --device-version 20240914
Exit 0 = the device would do nothing harmful; exit 3 = the device would write LittleFS (legacy FS image found).
"""
import argparse, json, re, sys, urllib.error, urllib.request

FW_UPDATE_URL_BASE = "https://github.com/xyzroe/XZG/releases/download/"
FW_UPDATE_URL_RELEASE_NAME = "XZG_"
FW_UPDATE_RELEASE_MANIFEST_URL = "https://raw.githubusercontent.com/xyzroe/XZG/refs/heads/releases/latest/xzg.json"
LEGACY_FUNCS = {"src/etc.cpp": ["int compareVersions("], "src/web.cpp": ["FirmwareInfo fetchLatestEspFw(", "void getEspUpdate("],
                "src/main.cpp": ["void checkFileSys()\n{\n  FirmwareInfo"]}
LEGACY_SRC_SHA = {"int compareVersions(": "e120e4e3f0c72e7a", "FirmwareInfo fetchLatestEspFw(": "c55a7cea39ec5066",
                  "void getEspUpdate(": "59fae0057553c5c6", "void checkFileSys()\n{\n  FirmwareInfo": "4a7ec809169115ca"}


def legacy_body_sha(src, sig):
    """sha256[:16] of a function body in a legacy source file (signature .. first line that is just '}')"""
    import hashlib
    i = src.index(sig)
    j = src.index("\n}\n", i) + 3
    return hashlib.sha256(src[i:j].encode()).hexdigest()[:16]


def to_int(s):
    """Arduino String::toInt() = atol(): optional spaces/sign, leading digits, else 0"""
    m = re.match(r"\s*([+-]?\d+)", s)
    return int(m.group(1)) if m else 0


def substring(s, left, right=None):
    """Arduino String::substring(unsigned left, unsigned right): -1 becomes UINT_MAX, swapped if left > right, clipped"""
    left &= 0xFFFFFFFF
    right = len(s) if right is None else right & 0xFFFFFFFF
    if left > right:
        left, right = right, left
    return s[min(left, len(s)):min(right, len(s))]


def compare_versions(v1, v2):
    """etc.cpp compareVersions(); > 0 means v1 is newer"""
    d = to_int(substring(v1, 0, v1.find("."))) - to_int(substring(v2, 0, v2.find(".")))
    if d:
        return d
    s1, s2 = substring(v1, v1.find(".") + 1), substring(v2, v2.find(".") + 1)
    if not s1:
        return -1
    if not s2:
        return 1
    return (s1 > s2) - (s1 < s2)  # String::compareTo (strcmp sign)


# "XZG_<tag>.ota.bin" twice in front of every other asset: GitHub lists assets by name, not in upload order
OFFER_PREFIX = ("00_", "01_")
JSON_POOL = 8192   # DynamicJsonDocument of fetchLatestEspFw() / fetchGitHubReleaseInfo()


def offer_names(tag):
    return ["%sXZG_%s.ota.bin" % (p, tag) for p in OFFER_PREFIX]


def github_order(names):
    """order of "assets" in the GitHub API: by name, letter case ignored (checked on 213 releases of 6 repositories, 2026-12-25)"""
    return sorted(names, key=str.lower)


def version_of(url, dev):
    """extractVersionFromURL(): until 20240603.1 the tag in the path, later the FILE NAME between the last "_" and ".ota.bin" / ".bin" """
    if compare_versions(dev, "20240607") < 0:
        a = url.find("/download/") + 10
        return url[a:url.find("/", a)]
    a, b = url.rfind("_") + 1, url.find(".ota.bin")
    b = b if b != -1 else url.find(".bin")
    return substring(url, a, b) if b != -1 else ""


def json_pool(rel):
    """bytes ArduinoJson 6 needs on the ESP32 for a release up to and including its second asset: 16 per value, every
    different string once. More than JSON_POOL and browser_download_url (the last key of an asset) would be missing."""
    strings = set()

    def walk(v):
        if isinstance(v, dict):
            strings.update(v)
            return sum(16 + walk(x) for x in v.values())
        if isinstance(v, list):
            return sum(16 + walk(x) for x in v)
        if isinstance(v, str):
            strings.add(v)
        return 0
    head = {}
    for k, v in rel.items():
        head[k] = v[:2] if k == "assets" else v
        if k == "assets":
            break
    return 16 + walk(head) + sum(len(s.encode()) + 1 for s in strings)


def latest_from_api(body, dev):
    """20240421-20240914: (url, version) out of api.github.com/repos/xyzroe/XZG/releases"""
    rels = json.loads(body)
    if not rels or len(rels[0]["assets"]) < 2 or json_pool(rels[0]) > JSON_POOL:
        return "", ""
    url = rels[0]["assets"][1]["browser_download_url"]
    return url, version_of(url, dev)


def latest_from_esp_manifest(body):
    """20240926, .1, .2: (url, version) out of releases:20240914/manifest.json"""
    b = json.loads(body).get("builds") or []
    url = b[0]["parts"][0]["path"].replace(".full.", ".ota.") if b and b[0].get("parts") else ""
    return url, version_of(url, "20240926")


def http_get(url, method="GET"):
    """HTTPClient with HTTPC_STRICT_FOLLOW_REDIRECTS (urllib follows redirects); returns (code, body)"""
    try:
        with urllib.request.urlopen(urllib.request.Request(url, method=method), timeout=20) as r:
            return r.status, r.read() if method == "GET" else b""
    except urllib.error.HTTPError as e:
        return e.code, b""
    except urllib.error.URLError:
        return -1, b""


def fetch_latest(manifest_url, download_base, typ, body=None):
    """web.cpp fetchLatestEspFw(type): {version, url, sha}; empty strings when nothing found"""
    info = {"version": "", "url": "", "sha": ""}
    if body is None:
        code, body = http_get(manifest_url)
        if code <= 0:
            return info
    try:
        rel = json.loads(body)
    except ValueError:
        return info
    if not isinstance(rel, dict):
        return info
    if "version" in rel:
        info["version"] = str(rel["version"])
        info["url"] = download_base + info["version"] + "/" + FW_UPDATE_URL_RELEASE_NAME + info["version"] + "." + typ + ".bin"
    key = "fs_sha" if typ == "fs" else "fw_sha"
    if key in rel:
        info["sha"] = str(rel[key])
    return info


def update_available(latest_version, device_version):
    """etc.cpp checkUpdateAvail()"""
    return len(latest_version) > 0 and compare_versions(latest_version, device_version) > 0


def check_file_sys(fs_info, device_commit):
    """main.cpp checkFileSys(): True = the device downloads fs_info['url'] and writes LittleFS (without asking)"""
    if device_commit is None:  # /x/commit missing
        return True
    git_sha = fs_info["sha"][:7]
    return len(git_sha) == 7 and git_sha != device_commit[:7]


def simulate(manifest_url, download_base, device_version, device_commit, body=None, fetch_images=True):
    """One boot + update check of a legacy device. Returns a dict with the decisions."""
    ota = fetch_latest(manifest_url, download_base, "ota", body)
    fs = fetch_latest(manifest_url, download_base, "fs", body)
    r = {"latest": ota["version"], "update": update_available(ota["version"], device_version), "ota_url": ota["url"],
         "fs_download": check_file_sys(fs, device_commit), "fs_url": fs["url"], "fs_written": False, "ota_status": None}
    if fetch_images and r["fs_download"] and fs["url"]:
        r["fs_status"] = http_get(fs["url"], "HEAD")[0]
        r["fs_written"] = r["fs_status"] == 200  # getEspUpdate/FS task writes only on HTTP 200
    if fetch_images and r["update"]:
        r["ota_status"] = http_get(ota["url"], "HEAD")[0]
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest-url", default=FW_UPDATE_RELEASE_MANIFEST_URL)
    ap.add_argument("--download-base", default=FW_UPDATE_URL_BASE)
    ap.add_argument("--device-version", required=True, help="legacy VERSION of the device, e.g. 20261115")
    ap.add_argument("--api-list", metavar="URL", help="release list for a device of 20240421-20240914 instead of xzg.json; exit 4 = nothing offered")
    g = ap.add_mutually_exclusive_group()
    g.add_argument("--commit", help="content of /x/commit on the device (first 7 chars count)")
    g.add_argument("--no-commit-file", action="store_true")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    if a.api_list:
        code, body = http_get(a.api_list)
        url, ver = latest_from_api(body, a.device_version) if code == 200 else ("", "")
        ok = update_available(ver, a.device_version)
        print("%s: %s" % (a.device_version, "update available %s, %s" % (ver, url) if ok else "no update (HTTP %s, %r)" % (code, url)))
        sys.exit(0 if ok else 4)
    if not a.commit and not a.no_commit_file:
        ap.error("--commit or --no-commit-file is needed")
    r = simulate(a.manifest_url, a.download_base, a.device_version, None if a.no_commit_file else a.commit)
    if a.json:
        print(json.dumps(r))
    else:
        print("latest %r: %s" % (r["latest"], ("update available %s, url %s (HTTP %s)" % (r["latest"], r["ota_url"], r["ota_status"]))
                                 if r["update"] else "no update"))
        print("fs: " + ("no download" if not r["fs_download"] else
                        "download %s -> HTTP %s -> %s" % (r["fs_url"], r.get("fs_status"),
                                                          "LITTLEFS WRITTEN" if r["fs_written"] else "nothing written")))
    sys.exit(3 if r["fs_written"] else 0)


if __name__ == "__main__":
    main()
