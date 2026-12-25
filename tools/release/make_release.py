#!/usr/bin/env python3
"""Assemble release assets (manifest schema 2, docs/PARTITIONS.md).

  make_release.py --tag 20261215 --out dist --certs tools/bridge/certs/loader_roots.pem \
      --loader esp32=build-loader-esp32 --loader esp32s3=build-loader-esp32s3 --bridge esp32=tools/bridge/build \
      esp32-4mb=build-esp32-4mb ... esp32s3-16mb-octal=build-esp32s3-16mb-octal

Per app variant V and tag T: xzg-V-T.bin (app, app0), xzg-V-T-fs.bin (LittleFS), xzg-V-T-full.bin (clean install, flash at 0x0:
bootloader, table, app, loader, LittleFS, certs; nvs, otadata, persist, coredump stay 0xFF), xzg-V-T-boot.bin (bootloader),
xzg-V-T-ptable.bin. Per chip: xzg-loader-C-T.bin; xzg-certs-T.bin (mkcerts.py); optional xzg-bridge-esp32-T.bin.
Stable tags also get the bridge as XZG_T.ota.bin, 00_XZG_T.ota.bin and 01_XZG_T.ota.bin for the old firmware (legacy_sim.py).
manifest.json (schema 2, read by the firmware, <= 8000 bytes) lists variants, loaders, certs, bridge. flash.json (for flashers) lists
per variant the offset of every file for a flash that KEEPS settings: flashing full.bin at 0x0 erases nvs and persist, even though
the file has no data there (esptool erases the whole range it writes).
Publishing is done by .github/workflows/release.yml (gh release upload).
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import legacy_sim  # noqa: E402

VER_OFF = 0x20 + 0x10  # image header 0x18 + segment header 0x8 -> esp_app_desc_t, version at +16
MANIFEST_MAX = 8000    # firmware reads at most 8192 (fwupdate.c MANIFEST_MAX, fetch.c)
VARIANTS = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb",
            "esp32s3-8mb-octal", "esp32s3-16mb-octal", "esp32-4mb-solo"]
CORES_OFF, CORES_MAGIC = 288, b"CORS"  # record in the image: main/xzg_cores.h
BOOT_OFF = {"esp32": 0x1000, "esp32s3": 0x0}
TABLE_OFF = 0x8000
LEGACY_SLOT = 0x140000  # legacy Arduino XZG app0/app1 size (tools/bridge/partitions_legacyA.csv)
BRIDGE_GATE = 0x100000  # tools/bridge/size_gate.cmake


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
            parts[f[0]] = (int(f[3], 0), int(f[4], 0))  # offset, size
    return parts


def asset(path, name, out):
    if os.path.abspath(path) != os.path.abspath(os.path.join(out, name)):
        shutil.copyfile(path, os.path.join(out, name))
    return {"file": name, "size": os.path.getsize(path), "sha256": sha256(path)}


def app_version(path, name):
    with open(path, "rb") as f:
        head = f.read(VER_OFF + 32)
    if head[0] != 0xE9:
        die(name + ": image magic is not 0xE9")
    return head[VER_OFF:VER_OFF + 32].split(b"\0")[0].decode()


def image_cores(path, name):
    """CPU cores the image was built for. A release without the record would leave the loader unable to tell the builds apart."""
    with open(path, "rb") as f:
        rec = f.read(CORES_OFF + 8)[CORES_OFF:]
    if rec[:4] != CORES_MAGIC or rec[4] not in (1, 2):
        die(name + ": no record of the number of CPU cores (main/xzg_cores.h)")
    return rec[4]


def check_legacy_image(path):
    """The legacy updater (Arduino Update + esp_ota_set_boot_partition) accepts only a plain ESP32 app image."""
    d = open(path, "rb").read(24)
    n = os.path.getsize(path)
    if len(d) < 24 or d[0] != 0xE9:
        die("legacy alias: %s magic is not 0xE9" % path)
    if d[12] | d[13] << 8:
        die("legacy alias: %s chip id %d is not ESP32 (0)" % (path, d[12] | d[13] << 8))
    if d[23] != 1:
        die("legacy alias: %s has no appended SHA-256 (hash_appended=%d)" % (path, d[23]))
    if n > BRIDGE_GATE or n > LEGACY_SLOT:
        die("legacy alias: %s is %d bytes, limit 0x%X (gate) / 0x%X (legacy slot)" % (path, n, BRIDGE_GATE, LEGACY_SLOT))


def merge(path, flash_size, items):
    """items = [(offset, file)]; 0xFF everywhere else. Refuses overlaps and files beyond the flash."""
    img = bytearray(b"\xff" * flash_size)
    used = []
    for off, f in sorted(items):
        d = open(f, "rb").read()
        if off + len(d) > flash_size:
            die("%s does not fit the flash (0x%X + %d)" % (f, off, len(d)))
        if used and off < used[-1]:
            die("%s overlaps the previous file at 0x%X" % (f, off))
        img[off:off + len(d)] = d
        used.append(off + len(d))
    open(path, "wb").write(img)


def variant(root, name, bdir, tag, out, allow_dirty, loaders, certs_file, no_loader_ok, fsrev_file):
    pd = json.load(open(os.path.join(bdir, "project_description.json")))
    app_src = os.path.join(bdir, pd["app_bin"]) if "app_bin" in pd else os.path.join(bdir, "XZG_esp-idf.bin")
    fs_src = os.path.join(bdir, "littlefs.bin")
    boot_src = os.path.join(bdir, "bootloader", "bootloader.bin")
    pt_src = os.path.join(bdir, "partition_table", "partition-table.bin")
    for p in (app_src, fs_src, boot_src, pt_src):
        if not os.path.isfile(p):
            die("%s: missing %s" % (name, p))
    version = app_version(app_src, name)
    if version != pd["project_version"]:
        die("%s: app descriptor %r != project_description %r" % (name, version, pd["project_version"]))
    m = re.fullmatch(r"(\d{8}(?:\.\d+)?) \(([0-9a-f]{7,})(-dirty)?\)", version)
    if not m:
        die("%s: unexpected version format %r" % (name, version))
    if m.group(3) and not allow_dirty:
        die("%s: dirty build %s" % (name, version))
    cfg = sdkconfig(bdir, pd)
    chip = pd.get("target", cfg.get("CONFIG_IDF_TARGET", "esp32"))
    mb = int(re.fullmatch(r"(\d+)MB", cfg["CONFIG_ESPTOOLPY_FLASHSIZE"])[1])
    solo = cfg.get("CONFIG_FREERTOS_UNICORE") == "y"
    if name != "%s-%dmb%s%s" % (chip, mb, "-octal" if cfg.get("CONFIG_SPIRAM_MODE_OCT") == "y" else "", "-solo" if solo else ""):
        die("%s: build is %s, %d MB, octal=%s, solo=%s" % (name, chip, mb, cfg.get("CONFIG_SPIRAM_MODE_OCT"), solo))
    if image_cores(app_src, name) != (1 if solo else 2):
        die("%s: the image is built for %d core(s)" % (name, image_cores(app_src, name)))
    ptable = cfg["CONFIG_PARTITION_TABLE_CUSTOM_FILENAME"]
    parts = partitions(root, ptable)
    for need in ("app0", "loader", "littlefs", "certs", "persist"):
        if need not in parts:
            die("%s: %s has no partition %s" % (name, ptable, need))
    (app_off, app_max), (ldr_off, ldr_max), (fs_off, fs_size), (crt_off, crt_size) = (
        parts["app0"], parts["loader"], parts["littlefs"], parts["certs"])
    if os.path.getsize(app_src) > app_max:
        die("%s: app %d bytes does not fit app0 0x%X" % (name, os.path.getsize(app_src), app_max))
    if os.path.getsize(fs_src) != fs_size:
        die("%s: littlefs.bin size != partition size" % name)
    has_loader = chip in loaders
    if not has_loader and not no_loader_ok:
        die("%s: no loader build for %s" % (name, chip))
    if has_loader and os.path.getsize(loaders[chip]["bin"]) > ldr_max:
        die("%s: loader does not fit 0x%X" % (name, ldr_max))
    if os.path.getsize(certs_file) != crt_size:
        die("%s: certs file %d bytes, partition %d" % (name, os.path.getsize(certs_file), crt_size))
    if crt_off + crt_size != mb << 20:
        die("%s: certs is not the last partition" % name)
    fsrev = open(fsrev_file).read().strip()
    if fsrev.endswith("-dirty") and not allow_dirty:
        die("%s: dirty FS revision %s" % (name, fsrev))
    base = "xzg-%s-%s" % (name, tag)
    v = {"chip": chip, "flash": mb, "version": version, "commit": m.group(2),
         "app": dict(asset(app_src, base + ".bin", out), max=app_max),
         "fs": dict(asset(fs_src, base + "-fs.bin", out), rev=fsrev)}
    boot = asset(boot_src, base + "-boot.bin", out)
    ptab = asset(pt_src, base + "-ptable.bin", out)
    flash = [[BOOT_OFF[chip], boot["file"]], [TABLE_OFF, ptab["file"]], [app_off, v["app"]["file"]]]
    if has_loader:
        # clean install: everything except nvs, otadata (blank = the loader runs first), persist, coredump
        full = os.path.join(out, base + "-full.bin")
        merge(full, mb << 20, [(BOOT_OFF[chip], boot_src), (TABLE_OFF, pt_src), (app_off, app_src), (ldr_off, loaders[chip]["bin"]),
                               (fs_off, fs_src), (crt_off, certs_file)])
        v["full"] = {"file": base + "-full.bin", "size": os.path.getsize(full), "sha256": sha256(full), "offset": 0,
                     "erases": ["nvs", "persist", "coredump"]}
        flash.append([ldr_off, loaders[chip]["file"]])
    # flash list that keeps nvs and persist (several files, e.g. esptool write_flash <offset> <file> ...)
    flash += [[fs_off, v["fs"]["file"]], [crt_off, os.path.basename(certs_file)]]
    return v, flash


def loader_entry(root, chip, bdir, tag, out):
    """loader build dir (idf.py -B ... -DXZG_PROFILE=loader): xzg_loader.bin + project_description.json"""
    src = os.path.join(bdir, "xzg_loader.bin")
    if not os.path.isfile(src):
        die("loader %s: missing %s" % (chip, src))
    pd = json.load(open(os.path.join(bdir, "project_description.json")))
    proto = int(re.search(r"#define\s+LDR_PROTO\s+(\d+)", open(os.path.join(root, "main", "ldr_proto.h")).read())[1])
    e = asset(src, "xzg-loader-%s-%s.bin" % (chip, tag), out)
    e.update({"version": app_version(src, "loader " + chip), "proto": proto, "cores": image_cores(src, "loader " + chip), "bin": src})
    if e["cores"] != 1:  # one loader for all boards of a chip: the bridge installs it on ESP32-SOLO-1 as well
        die("loader %s: not a single-core build (CONFIG_FREERTOS_UNICORE)" % chip)
    return e


def main():
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser()
    ap.add_argument("builds", nargs="*", help="variant=build_dir for every app variant")
    ap.add_argument("--out", default=os.path.join(root, "dist"))
    ap.add_argument("--tag", default="nightly", help="release tag: YYYYMMDD[.N] or nightly")
    ap.add_argument("--notes", default="")
    ap.add_argument("--allow-dirty", action="store_true")
    ap.add_argument("--loader", action="append", default=[], help="chip=loader_build_dir (needed for every chip in the variants)")
    ap.add_argument("--bridge", action="append", default=[], help="chip=bridge_build_dir (optional, esp32)")
    ap.add_argument("--certs", required=True, help="roots PEM (tools/bridge/certs/loader_roots.pem) or a ready certs.bin of 16 KB")
    ap.add_argument("--certs-seq", type=int, default=1)
    ap.add_argument("--allow-no-loader", action="store_true", help="a chip without loader build gets no full.bin (until the S3 loader exists)")
    ap.add_argument("--fsrev", default=os.path.join(root, "fs_data", "fsrev.txt"))
    ap.add_argument("--legacy-alias", choices=["auto", "on", "off"], default="auto",
                    help="XZG_<tag>.ota.bin = copy of the esp32 bridge for legacy devices (auto: on for YYYYMMDD tags, never for nightly)")
    ap.add_argument("--partial", action="store_true", help="allow fewer than the 9 app variants (local tests)")
    a = ap.parse_args()
    if not a.builds:
        die("no variant builds given")
    builds = [b.split("=", 1) for b in a.builds]
    for n, _ in builds:
        if n not in VARIANTS:
            die("unknown variant %s (allowed: %s)" % (n, ", ".join(VARIANTS)))
    if not a.partial and sorted(n for n, _ in builds) != sorted(VARIANTS):
        die("the release needs exactly these variants: " + ", ".join(VARIANTS))
    os.makedirs(a.out, exist_ok=True)
    commit = git("rev-parse", "--short=7", "HEAD", root=root)
    tag = a.tag
    if re.fullmatch(r"\d{8}(\.\d+)?", tag) is None and tag != "nightly":
        die("bad tag " + tag)
    certs_out = os.path.join(a.out, "xzg-certs-%s.bin" % tag)
    if os.path.getsize(a.certs) == 0x4000 and not a.certs.endswith(".pem"):
        shutil.copyfile(a.certs, certs_out)
    else:
        subprocess.check_call([sys.executable, os.path.join(root, "tools", "bridge", "mkcerts.py"), a.certs, certs_out,
                               str(a.certs_seq)], stdout=subprocess.DEVNULL)
    certs = asset(certs_out, os.path.basename(certs_out), a.out)
    certs["seq"] = a.certs_seq
    loaders = {c: loader_entry(root, c, os.path.abspath(d), tag, a.out) for c, d in (x.split("=", 1) for x in a.loader)}
    variants, flashlist = {}, {}
    for n, d in builds:
        variants[n], flashlist[n] = variant(root, n, os.path.abspath(d), tag, a.out, a.allow_dirty, loaders, certs_out, a.allow_no_loader, a.fsrev)
    for n, v in variants.items():
        if v["commit"] != commit:
            die("%s built from %s, HEAD is %s" % (n, v["commit"], commit))
        if tag[0].isdigit() and not v["version"].startswith(tag + " "):
            die("%s: version %r does not match tag %s (set XZG_VERSION_DATE)" % (n, v["version"], tag))
    first = next(iter(variants.values()))
    man = {"schema": 2, "version": first["version"], "tag": tag, "commit": commit,
           "ts": int(git("show", "-s", "--format=%ct", "HEAD", root=root)), "notes": " ".join(a.notes.split())[:200]}
    man["variants"] = variants
    man["loaders"] = {c: {k: e[k] for k in ("version", "proto", "cores", "file", "size", "sha256")} for c, e in loaders.items()}
    man["certs"] = {k: certs[k] for k in ("seq", "file", "size", "sha256")}
    bridges = {}
    for x in a.bridge:
        c, d = x.split("=", 1)
        src = os.path.join(d, "xzg_bridge.bin")
        if not os.path.isfile(src):
            die("bridge: missing " + src)
        if image_cores(src, "bridge") != 1:
            die("bridge: not a single-core build")
        bridges[c] = asset(src, "xzg-bridge-%s-%s.bin" % (c, tag), a.out)
    alias = a.legacy_alias == "on" or (a.legacy_alias == "auto" and tag != "nightly")
    if alias and tag == "nightly":
        die("nightly never gets the legacy alias (legacy compareVersions cannot handle it)")
    if alias:
        if "esp32" not in bridges:
            die("legacy alias needs --bridge esp32=...")
        name = "XZG_%s.ota.bin" % tag  # legacy web.cpp: <FW_UPDATE_URL_BASE><version>/XZG_<version>.ota.bin
        check_legacy_image(os.path.join(a.out, bridges["esp32"]["file"]))
        shutil.copyfile(os.path.join(a.out, bridges["esp32"]["file"]), os.path.join(a.out, name))
        bridges["esp32"]["legacy"] = name
        # 20240914 and older take the first or second asset of the newest release, whatever it is
        for n in legacy_sim.offer_names(tag):
            shutil.copyfile(os.path.join(a.out, bridges["esp32"]["file"]), os.path.join(a.out, n))
    if bridges:
        man["bridge"] = bridges
    # a XZG_<tag>.fs.bin asset would be written to LittleFS of every legacy device at boot (legacy main.cpp checkFileSys)
    bad = [f for f in os.listdir(a.out) if re.fullmatch(r"XZG_.*\.fs\.bin", f)]
    if bad:
        die("refusing legacy FS images in the release: " + ", ".join(bad))
    names = set(os.listdir(a.out)) | {"manifest.json", "flash.json"}
    if alias and legacy_sim.github_order(names)[:2] != legacy_sim.offer_names(tag):
        die("the first two assets must be the bridge for old devices, not " + ", ".join(legacy_sim.github_order(names)[:2]))
    if not alias and any(n.startswith(legacy_sim.OFFER_PREFIX) for n in names):
        die("--out has bridge copies for old devices, but this is no stable release")
    txt = json.dumps(man, separators=(",", ":"))
    if len(txt) > MANIFEST_MAX:  # MANIFEST_MAX in fwupdate.c / fetch.c is 8192
        die("manifest.json is %d bytes, the limit is %d" % (len(txt), MANIFEST_MAX))
    with open(os.path.join(a.out, "manifest.json"), "w") as f:
        f.write(txt + "\n")
    fl = {"schema": 2, "tag": tag, "note": "keep-settings flash: write each file at its offset; full.bin at 0x0 erases nvs and persist",
          "variants": {n: [{"offset": o, "file": f} for o, f in lst] for n, lst in flashlist.items()}}
    with open(os.path.join(a.out, "flash.json"), "w") as f:
        json.dump(fl, f, indent=1)
        f.write("\n")
    print(tag, "manifest %d bytes" % len(txt), file=sys.stderr)
    print(tag)


if __name__ == "__main__":
    main()
