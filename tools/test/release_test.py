#!/usr/bin/env python3
"""make_release.py on synthetic builds (no firmware build needed): 9 variants, 2 loaders, bridge, certs.
Checks assets, sha256, manifest schema 2 and its size limit, full.bin layout (persist/nvs stay 0xFF), flash.json, rejections."""
import hashlib, json, os, re, shutil, subprocess, sys, tempfile

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
mk = [sys.executable, os.path.join(root, "tools/release/make_release.py")]
commit = subprocess.check_output(["git", "rev-parse", "--short=7", "HEAD"], cwd=root, text=True).strip()
VER = "20261223 (%s)" % commit
VARS = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal", "esp32-4mb-solo"]


def image(path, ver, size, fill, cores=2):
    b = bytearray(size)
    b[:] = bytes([fill]) * size
    b[0] = 0xE9
    b[0x30:0x30 + 32] = ver.encode().ljust(32, b"\0")
    b[288:296] = b"CORS" + bytes([cores, 0, 0, 0])
    open(path, "wb").write(b)


def parts(csv):
    r = {}
    for line in open(os.path.join(root, csv)):
        f = [x.strip() for x in line.split("#")[0].split(",")]
        if len(f) >= 5 and f[0]:
            r[f[0]] = (int(f[3], 0), int(f[4], 0))
    return r


with tempfile.TemporaryDirectory() as tmp:
    out, fsrev = os.path.join(tmp, "dist"), os.path.join(tmp, "fsrev.txt")
    open(fsrev, "w").write("abc1234\n")
    args, mkdirs = [], {}
    for n in VARS:
        chip, mbs = re.match(r"(esp32s?3?)-(\d+)mb", n).groups()
        mb = int(mbs)
        b = os.path.join(tmp, "build-" + n)
        os.makedirs(b + "/bootloader"); os.makedirs(b + "/partition_table")
        csv = "partitions_%dmb.csv" % mb
        solo = n.endswith("-solo")
        oct_ = "CONFIG_SPIRAM_MODE_OCT=y\n" if n.endswith("octal") else "CONFIG_FREERTOS_UNICORE=y\n" if solo else ""
        open(b + "/sdkconfig", "w").write('CONFIG_ESPTOOLPY_FLASHSIZE="%dMB"\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="%s"\n%s' % (mb, csv, oct_))
        json.dump({"project_version": VER, "target": chip, "app_bin": "XZG_esp-idf.bin"}, open(b + "/project_description.json", "w"))
        p = parts(csv)
        image(b + "/XZG_esp-idf.bin", VER, 300000, 0x11, 1 if solo else 2)
        open(b + "/littlefs.bin", "wb").write(b"\x22" * p["littlefs"][1])
        open(b + "/bootloader/bootloader.bin", "wb").write(b"\x33" * 20000)
        open(b + "/partition_table/partition-table.bin", "wb").write(b"\x44" * 3072)
        args.append("%s=%s" % (n, b))
    for c in ("esp32", "esp32s3"):
        b = os.path.join(tmp, "build-loader-" + c)
        os.makedirs(b)
        image(b + "/xzg_loader.bin", "ldr1", 500000, 0x55, 1)
        json.dump({"project_version": "ldr1"}, open(b + "/project_description.json", "w"))
        args += ["--loader", "%s=%s" % (c, b)]
    br = os.path.join(tmp, "build-bridge"); os.makedirs(br)
    def bridge(path, size, chip=0, hashed=1):
        b = bytearray(b"\x66" * size)
        b[0], b[12], b[13], b[23] = 0xE9, chip & 0xFF, chip >> 8, hashed
        b[288:296] = b"CORS\1\0\0\0"
        open(path, "wb").write(b)
    bridge(br + "/xzg_bridge.bin", 1000)
    base = mk + ["--out", out, "--fsrev", fsrev, "--certs", os.path.join(root, "tools/bridge/certs/loader_roots.pem"), "--bridge", "esp32=" + br]
    try:
        tag = subprocess.check_output(base + ["--tag", "nightly", "--notes", "test", "--allow-dirty"] + args, text=True, stderr=subprocess.STDOUT).strip()
    except subprocess.CalledProcessError as e:
        sys.exit(e.output[-600:])
    assert tag.splitlines()[-1] == "nightly", tag
    tag = "nightly"
    mtxt = open(os.path.join(out, "manifest.json")).read()
    m = json.loads(mtxt)
    assert len(mtxt) <= 8000, len(mtxt)
    assert m["schema"] == 2 and m["tag"] == tag and "app" not in m and "fs" not in m and m["notes"] == "test"
    assert sorted(m["variants"]) == sorted(VARS) and sorted(m["loaders"]) == ["esp32", "esp32s3"] and "esp32" in m["bridge"]
    assert m["certs"]["size"] == 0x4000 and m["certs"]["seq"] == 1

    def check(a):
        d = open(os.path.join(out, a["file"]), "rb").read()
        assert a["size"] == len(d) and a["sha256"] == hashlib.sha256(d).hexdigest(), a["file"]
        return d
    for n, v in m["variants"].items():
        p = parts("partitions_%smb.csv" % re.search(r"-(\d+)mb", n)[1])
        assert v["chip"] == n.split("-")[0] and v["flash"] == int(re.search(r"-(\d+)mb", n)[1])
        assert v["app"]["file"] == "xzg-%s-nightly.bin" % n and v["app"]["max"] == p["app0"][1]
        assert v["fs"]["size"] == p["littlefs"][1] and v["fs"]["rev"] == "abc1234"
        check(v["app"]); check(v["fs"])
        full = check(v["full"])
        assert len(full) == v["flash"] << 20 and v["full"]["offset"] == 0
        boot = 0x1000 if v["chip"] == "esp32" else 0
        assert full[boot] == 0x33 and full[0x8000] == 0x44 and full[p["app0"][0]] == 0xE9
        assert full[p["loader"][0]] == 0xE9 and full[p["littlefs"][0]] == 0x22 and full[p["certs"][0]:p["certs"][0] + 4] == b"XZGC"
        for blank in ("nvs", "otadata", "persist", "coredump"):   # must stay 0xFF: nothing of the user's data is in the image
            o, s = p[blank]
            assert full[o:o + s] == b"\xff" * s, (n, blank)
    for c, e in m["loaders"].items():
        check(e); assert e["proto"] >= 2 and e["cores"] == 1 and e["version"] == "ldr1"
    check(m["certs"]); check(m["bridge"]["esp32"])
    assert "legacy" not in m["bridge"]["esp32"] and not [f for f in os.listdir(out) if f.startswith("XZG_")], "nightly got a legacy alias"
    assert subprocess.run(base + ["--tag", "nightly", "--allow-dirty", "--legacy-alias", "on"] + args, capture_output=True).returncode != 0
    fl = json.load(open(os.path.join(out, "flash.json")))
    for n in VARS:
        offs = [x["offset"] for x in fl["variants"][n]]
        assert offs == sorted(offs) and len(offs) == 6, n
        assert all(os.path.isfile(os.path.join(out, x["file"])) for x in fl["variants"][n]), n
    keep = os.environ.get("RELEASE_TEST_KEEP")  # tools/test/nightly_branch_test.py publishes these files
    if keep:
        shutil.copytree(out, os.path.join(keep, "nightly"))
    # rejected: bad tag, old repo flag, a missing variant, unknown variant name
    for extra in (["--tag", "v20261215-abcdef0"], ["--tag", "2026121"], ["--repo", "o/r"]):
        assert subprocess.run(base + ["--allow-dirty"] + extra + args, capture_output=True).returncode != 0, extra
    assert subprocess.run(base + ["--allow-dirty"] + args[1:], capture_output=True).returncode != 0, "missing variant"
    assert subprocess.run(base + ["--allow-dirty", "--partial", "esp32-zb4mb=" + args[0].split("=")[1]] + args[8:],
                          capture_output=True).returncode != 0, "old variant name"
    # number of cores: image, sdkconfig and name must agree; no record, or a loader / bridge for two cores = no release
    bd = {n: os.path.join(tmp, "build-" + n) for n in VARS}
    def refused(why):
        r = subprocess.run(base + ["--tag", "nightly", "--allow-dirty"] + args, capture_output=True, text=True)
        assert r.returncode != 0 and why in r.stderr, (why, r.stderr[-300:])
    for n, cores in (("esp32-4mb-solo", 2), ("esp32-4mb", 1), ("esp32s3-8mb", 1)):
        good = open(bd[n] + "/XZG_esp-idf.bin", "rb").read()
        image(bd[n] + "/XZG_esp-idf.bin", VER, 300000, 0x11, cores); refused("built for %d core" % cores)
        open(bd[n] + "/XZG_esp-idf.bin", "wb").write(good[:288] + bytes(8) + good[296:]); refused("no record")
        open(bd[n] + "/XZG_esp-idf.bin", "wb").write(good)
    swapped = [a.replace("esp32-4mb=", "X=").replace("esp32-4mb-solo=", "esp32-4mb=").replace("X=", "esp32-4mb-solo=") for a in args]
    r = subprocess.run(base + ["--tag", "nightly", "--allow-dirty"] + swapped, capture_output=True, text=True)
    assert r.returncode != 0 and "solo=" in r.stderr, "build dirs swapped"
    for f, size in ((os.path.join(tmp, "build-loader-esp32", "xzg_loader.bin"), 500000), (br + "/xzg_bridge.bin", 1000)):
        good = open(f, "rb").read()
        image(f, "ldr1", size, 0x55, 2); refused("not a single-core build")
        open(f, "wb").write(good)
    # stable tag: legacy alias XZG_<tag>.ota.bin = byte copy of the bridge, refusals for unusable bridges and legacy FS images
    out2 = os.path.join(tmp, "dist2")
    b2 = [x if not x.startswith(out) else out2 for x in base]
    r = subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty"] + args, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr[-600:]
    m2 = json.load(open(os.path.join(out2, "manifest.json")))
    if keep:
        shutil.copytree(out2, os.path.join(keep, "20261223"))
    al = os.path.join(out2, "XZG_20261223.ota.bin")
    assert m2["bridge"]["esp32"]["legacy"] == "XZG_20261223.ota.bin"
    assert hashlib.sha256(open(al, "rb").read()).hexdigest() == m2["bridge"]["esp32"]["sha256"]
    assert not [f for f in os.listdir(out2) if f.endswith(".fs.bin") and f.startswith("XZG_")]
    # old devices up to 20240914: the first two assets, as GitHub lists them, are the bridge
    sys.path.insert(0, os.path.join(root, "tools/release"))
    import legacy_sim
    first = legacy_sim.github_order(os.listdir(out2))[:2]
    assert first == ["00_XZG_20261223.ota.bin", "01_XZG_20261223.ota.bin"], first
    assert all(open(os.path.join(out2, f), "rb").read() == open(al, "rb").read() for f in first)
    assert not [f for f in os.listdir(out) if f[0].isdigit()], "nightly got the bridge copies"
    open(os.path.join(out2, "00_a.bin"), "wb").write(b"x")   # anything that sorts in between
    r = subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty"] + args, capture_output=True, text=True)
    assert r.returncode != 0 and "first two assets" in r.stderr, r.stderr[-300:]
    os.remove(os.path.join(out2, "00_a.bin"))
    assert subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty", "--legacy-alias", "off"] + args, capture_output=True).returncode != 0
    for f in first:
        os.remove(os.path.join(out2, f))
    assert subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty", "--legacy-alias", "off"] + args, capture_output=True).returncode == 0
    m3 = json.load(open(os.path.join(out2, "manifest.json")))
    assert "legacy" not in m3["bridge"]["esp32"]
    open(os.path.join(out2, "XZG_20261223.fs.bin"), "wb").write(b"x")
    assert subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty"] + args, capture_output=True).returncode != 0, "legacy fs image"
    os.remove(os.path.join(out2, "XZG_20261223.fs.bin"))
    for kw, why in (({"size": 0x100001}, "too big"), ({"size": 1000, "chip": 9}, "S3 bridge"), ({"size": 1000, "hashed": 0}, "no sha")):
        bridge(br + "/xzg_bridge.bin", **kw)
        assert subprocess.run(b2 + ["--tag", "20261223", "--allow-dirty"] + args, capture_output=True).returncode != 0, why
    bridge(br + "/xzg_bridge.bin", 1000)
print("OK")
