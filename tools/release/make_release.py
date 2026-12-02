#!/usr/bin/env python3
"""Assemble a GitHub release (app, LittleFS image, manifest.json) from build/.

Schema: docs/OTA_UPDATE.md. Examples:
  make_release.py --repo owner/XZG_esp-idf --notes "text"            # only writes dist/
  make_release.py --repo owner/XZG_esp-idf --notes-file n.md --publish
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys

APP_MAX = 0x190000
FS_SIZE = 0xB0000
VER_OFF = 0x20 + 0x10  # image header 0x18 + segment header 0x8 -> esp_app_desc_t, version at +16


def git(*args, root):
    return subprocess.check_output(["git", *args], cwd=root, text=True, stderr=subprocess.DEVNULL).strip()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def die(msg):
    sys.exit("make_release: " + msg)


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", default=os.path.join(root, "build"))
    ap.add_argument("--out", default=os.path.join(root, "dist"))
    ap.add_argument("--repo", required=True, help="owner/name")
    ap.add_argument("--notes", default="")
    ap.add_argument("--notes-file")
    ap.add_argument("--allow-dirty", action="store_true")
    ap.add_argument("--publish", action="store_true")
    ap.add_argument("--force", action="store_true", help="publish even if the tag exists")
    a = ap.parse_args()

    app_src = os.path.join(a.build_dir, "XZG_esp-idf.bin")
    fs_src = os.path.join(a.build_dir, "littlefs.bin")
    for p in (app_src, fs_src):
        if not os.path.isfile(p):
            die("missing " + p)

    with open(app_src, "rb") as f:
        head = f.read(VER_OFF + 32)
    if head[0] != 0xE9:
        die("app image magic is not 0xE9")
    if os.path.getsize(app_src) > APP_MAX:
        die("app larger than 0x%X" % APP_MAX)
    version = head[VER_OFF:VER_OFF + 32].split(b"\0")[0].decode()
    with open(os.path.join(a.build_dir, "project_description.json")) as f:
        pv = json.load(f)["project_version"]
    if version != pv:
        die("app descriptor version %r != project_description %r" % (version, pv))
    m = re.fullmatch(r"(\d{8}) \(([0-9a-f]{7,})(-dirty)?\)", version)
    if not m:
        die("unexpected version format %r" % version)
    date, commit, dirty = m.group(1), m.group(2), bool(m.group(3))
    if os.path.getsize(fs_src) != FS_SIZE:
        die("littlefs.bin size != 0x%X" % FS_SIZE)

    try:
        ts = int(git("show", "-s", "--format=%ct", commit, root=root))
        fsrev = ""
        fp = os.path.join(root, "fs_data", "fsrev.txt")
        if os.path.isfile(fp):
            fsrev = open(fp).read().strip()
        if not fsrev:
            fsrev = git("log", "-1", "--format=%h", "--abbrev=7", "--", "websrc", root=root)
        head_commit = git("rev-parse", "--short=7", "HEAD", root=root)
    except subprocess.CalledProcessError:
        die("git metadata not available for commit " + commit)
    if head_commit != commit:
        print("warning: build commit %s != HEAD %s" % (commit, head_commit), file=sys.stderr)
    if (dirty or fsrev.endswith("-dirty")) and not a.allow_dirty:
        die("dirty build (%s, fs %s); use --allow-dirty" % (version, fsrev))
    tag = "v%s-%s" % (date, commit)

    notes = a.notes
    if a.notes_file:
        notes = open(a.notes_file).read()
    notes = " ".join(notes.split())[:200]

    os.makedirs(a.out, exist_ok=True)
    shutil.copyfile(app_src, os.path.join(a.out, "XZG_esp-idf.bin"))
    shutil.copyfile(fs_src, os.path.join(a.out, "littlefs.bin"))
    manifest = {
        "schema": 1, "chip": "esp32", "version": version, "tag": tag, "commit": commit, "ts": ts,
        "notes": notes, "url": "https://github.com/%s/releases/tag/%s" % (a.repo, tag),
        "app": {"file": "XZG_esp-idf.bin", "size": os.path.getsize(app_src), "sha256": sha256(app_src)},
        "fs": {"rev": fsrev, "file": "littlefs.bin", "size": os.path.getsize(fs_src), "sha256": sha256(fs_src)},
    }
    with open(os.path.join(a.out, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=1)
        f.write("\n")

    if a.publish:
        r = subprocess.run(["gh", "release", "view", tag, "--repo", a.repo], capture_output=True)
        if r.returncode == 0 and not a.force:
            die("release %s already exists (use --force)" % tag)
        if r.returncode == 0:
            subprocess.check_call(["gh", "release", "delete", tag, "--repo", a.repo, "--yes"])
        files = [os.path.join(a.out, n) for n in ("XZG_esp-idf.bin", "littlefs.bin", "manifest.json")]
        subprocess.check_call(["gh", "release", "create", tag, *files, "--repo", a.repo,
                               "--target", commit, "--title", "XZG " + version, "--notes", notes or version])
    print(tag)


if __name__ == "__main__":
    main()
