#!/usr/bin/env python3
"""Assemble release assets for one or more build variants (schema: docs/OTA_UPDATE.md).

  make_release.py --tag 20261215 --out dist esp32=build esp32-zb4mb=build-zb4mb ...
  make_release.py --out dist                    # local: variant esp32 from build/, tag v<date>-<hash>

Per variant V and release tag T: xzg-V-T.bin (app), xzg-V-T-fs.bin (LittleFS), xzg-V-T-full.bin (merged image for
USB flashing at 0x0, if <build>/merged-binary.bin exists). One manifest.json: top level = variant esp32 in the
schema-1 shape current firmware reads, "variants" = every variant. Legacy XZG_esp-idf.bin/littlefs.bin = esp32 copy.
Publishing is done by .github/workflows/release.yml (gh release upload).
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys

VER_OFF = 0x20 + 0x10  # image header 0x18 + segment header 0x8 -> esp_app_desc_t, version at +16
LEGACY = "esp32"       # variant served under the fixed names to firmware that predates "variants"


def git(*args, root):
    return subprocess.check_output(["git", *args], cwd=root, text=True).strip()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(65536), b""):
            h.update(b)
    return h.hexdigest()


def die(msg):
    sys.exit("make_release: " + msg)


def sdkconfig(bdir, pd):
    cfg = {}
    p = os.path.join(bdir, "sdkconfig")
    for line in open(p if os.path.isfile(p) else pd["config_file"]):
        m = re.match(r"(CONFIG_\w+)=(.*)", line.strip())
        if m:
            cfg[m.group(1)] = m.group(2).strip('"')
    return cfg


def partitions(root, csv):
    parts = {}
    for line in open(os.path.join(root, csv)):
        f = [x.strip() for x in line.split("#")[0].split(",")]
        if len(f) >= 5 and f[0]:
            parts[f[0]] = int(f[4], 0)
    return parts


def asset(path, name, out):
    shutil.copyfile(path, os.path.join(out, name))
    return {"file": name, "size": os.path.getsize(path), "sha256": sha256(path)}


def variant(root, name, bdir, tag, out, allow_dirty):
    pd = json.load(open(os.path.join(bdir, "project_description.json")))
    app_src = os.path.join(bdir, pd["app_bin"]) if "app_bin" in pd else os.path.join(bdir, "XZG_esp-idf.bin")
    fs_src = os.path.join(bdir, "littlefs.bin")
    for p in (app_src, fs_src):
        if not os.path.isfile(p):
            die("%s: missing %s" % (name, p))
    with open(app_src, "rb") as f:
        head = f.read(VER_OFF + 32)
    if head[0] != 0xE9:
        die(name + ": app image magic is not 0xE9")
    version = head[VER_OFF:VER_OFF + 32].split(b"\0")[0].decode()
    if version != pd["project_version"]:
        die("%s: app descriptor %r != project_description %r" % (name, version, pd["project_version"]))
    m = re.fullmatch(r"(\d{8}(?:\.\d+)?) \(([0-9a-f]{7,})(-dirty)?\)", version)
    if not m:
        die("%s: unexpected version format %r" % (name, version))
    if m.group(3) and not allow_dirty:
        die("%s: dirty build %s" % (name, version))
    cfg = sdkconfig(bdir, pd)
    ptable = cfg.get("CONFIG_PARTITION_TABLE_CUSTOM_FILENAME", "partitions.csv")
    parts = partitions(root, ptable)
    app_max = parts.get("app0", 0)
    if not app_max or os.path.getsize(app_src) > app_max:
        die("%s: app %d bytes does not fit app0 0x%X" % (name, os.path.getsize(app_src), app_max))
    if os.path.getsize(fs_src) != parts.get("littlefs"):
        die("%s: littlefs.bin size != partition size" % name)
    fsrev = open(os.path.join(root, "fs_data", "fsrev.txt")).read().strip()
    if fsrev.endswith("-dirty") and not allow_dirty:
        die("%s: dirty FS revision %s" % (name, fsrev))
    base = "xzg-%s-%s" % (name, tag)
    v = {"chip": pd.get("target", cfg.get("CONFIG_IDF_TARGET", "esp32")), "version": version, "commit": m.group(2),
         "flash": cfg.get("CONFIG_ESPTOOLPY_FLASHSIZE", ""), "ptable": ptable, "ota": "app1" in parts,
         "app": dict(asset(app_src, base + ".bin", out), max=app_max),
         "fs": dict(asset(fs_src, base + "-fs.bin", out), rev=fsrev)}
    merged = os.path.join(bdir, "merged-binary.bin")
    if os.path.isfile(merged):
        v["full"] = dict(asset(merged, base + "-full.bin", out), offset=0)
    if name == LEGACY:
        shutil.copyfile(app_src, os.path.join(out, "XZG_esp-idf.bin"))
        shutil.copyfile(fs_src, os.path.join(out, "littlefs.bin"))
    return v


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("builds", nargs="*", help="variant=build_dir (default esp32=build)")
    ap.add_argument("--out", default=os.path.join(root, "dist"))
    ap.add_argument("--tag", help="release tag (YYYYMMDD[.N] or nightly); default v<date>-<hash7>")
    ap.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY", "xyzroe/XZG"))
    ap.add_argument("--notes", default="")
    ap.add_argument("--allow-dirty", action="store_true")
    a = ap.parse_args()
    builds = [b.split("=", 1) for b in (a.builds or ["esp32=" + os.path.join(root, "build")])]
    os.makedirs(a.out, exist_ok=True)
    commit = git("rev-parse", "--short=7", "HEAD", root=root)
    tag = a.tag or "v%s-%s" % (git("show", "-s", "--format=%cd", "--date=format:%Y%m%d", "HEAD", root=root), commit)
    if re.fullmatch(r"\d{8}(\.\d+)?", tag) is None and tag != "nightly" and not tag.startswith("v"):
        die("bad tag " + tag)
    variants = {n: variant(root, n, os.path.abspath(d), tag, a.out, a.allow_dirty) for n, d in builds}
    for n, v in variants.items():
        if v["commit"] != commit:
            die("%s built from %s, HEAD is %s" % (n, v["commit"], commit))
        if tag[0].isdigit() and not v["version"].startswith(tag + " "):
            die("%s: version %r does not match tag %s (set XZG_VERSION_DATE)" % (n, v["version"], tag))
    first = variants.get(LEGACY) or next(iter(variants.values()))
    man = {"schema": 1, "chip": first["chip"], "version": first["version"], "tag": tag, "commit": commit,
           "ts": int(git("show", "-s", "--format=%ct", "HEAD", root=root)),
           "notes": " ".join(a.notes.split())[:200], "url": "https://github.com/%s/releases/tag/%s" % (a.repo, tag)}
    if LEGACY in variants:  # fixed names read by fwupdate.c (APP_FILE/FS_FILE)
        lv = variants[LEGACY]
        man["app"] = {"file": "XZG_esp-idf.bin", "size": lv["app"]["size"], "sha256": lv["app"]["sha256"]}
        man["fs"] = {"rev": lv["fs"]["rev"], "file": "littlefs.bin", "size": lv["fs"]["size"], "sha256": lv["fs"]["sha256"]}
    man["variants"] = variants
    txt = json.dumps(man, separators=(",", ":"))
    if len(txt) > 4000:  # MANIFEST_MAX in fwupdate.c
        die("manifest.json is %d bytes, firmware reads at most 4096" % len(txt))
    with open(os.path.join(a.out, "manifest.json"), "w") as f:
        f.write(txt + "\n")
    print(tag)


if __name__ == "__main__":
    main()
