#!/usr/bin/env python3
"""Python port of the LEGACY (Arduino) XZG update logic, to test what legacy devices do with releases:latest/xzg.json.

Ported from xyzroe/XZG origin/main (2026-12, version 20261115):
  compare_versions   <- src/etc.cpp  compareVersions()     (Arduino String substring/indexOf/toInt/compareTo semantics)
  fetch_latest       <- src/web.cpp  fetchLatestEspFw()    (manifest URL web.cpp:29, image URL web.cpp:27-28 + 2270-2275)
  update_available   <- src/etc.cpp  checkUpdateAvail()    (compareVersions(latest, VERSION) > 0)
  check_file_sys     <- src/main.cpp checkFileSys()        (fs_sha vs /x/commit -> automatic FS download at boot)
  get_esp_update     <- src/web.cpp  getEspUpdate()        (Update.begin only on HTTP 200, follows redirects)
LEGACY_SRC_SHA keeps the sha256 of those function bodies; tools/test/legacy_offer_test.py fails if the legacy source changes.

  legacy_sim.py --manifest-url http://127.0.0.1:8000/latest/xzg.json --download-base http://127.0.0.1:8000/download/ \\
      --device-version 20261115 [--commit f8fa7af | --no-commit-file]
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
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--commit", help="content of /x/commit on the device (first 7 chars count)")
    g.add_argument("--no-commit-file", action="store_true")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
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
