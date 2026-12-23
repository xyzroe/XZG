#!/usr/bin/env python3
"""make_release.py on synthetic builds (no firmware build needed): 8 variants, 2 loaders, bridge, certs.
Checks assets, sha256, manifest schema 2 and its size limit, full.bin layout (persist/nvs stay 0xFF), flash.json, rejections."""
import hashlib, json, os, re, subprocess, sys, tempfile

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
mk = [sys.executable, os.path.join(root, "tools/release/make_release.py")]
commit = subprocess.check_output(["git", "rev-parse", "--short=7", "HEAD"], cwd=root, text=True).strip()
VER = "20261223 (%s)" % commit
VARS = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal"]


def image(path, ver, size, fill):
    b = bytearray(size)
    b[:] = bytes([fill]) * size
    b[0] = 0xE9
    b[0x30:0x30 + 32] = ver.encode().ljust(32, b"\0")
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
        oct_ = "CONFIG_SPIRAM_MODE_OCT=y\n" if n.endswith("octal") else ""
        open(b + "/sdkconfig", "w").write('CONFIG_ESPTOOLPY_FLASHSIZE="%dMB"\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME="%s"\n%s' % (mb, csv, oct_))
        json.dump({"project_version": VER, "target": chip, "app_bin": "XZG_esp-idf.bin"}, open(b + "/project_description.json", "w"))
        p = parts(csv)
        image(b + "/XZG_esp-idf.bin", VER, 300000, 0x11)
        open(b + "/littlefs.bin", "wb").write(b"\x22" * p["littlefs"][1])
        open(b + "/bootloader/bootloader.bin", "wb").write(b"\x33" * 20000)
        open(b + "/partition_table/partition-table.bin", "wb").write(b"\x44" * 3072)
        args.append("%s=%s" % (n, b))
    for c in ("esp32", "esp32s3"):
        b = os.path.join(tmp, "build-loader-" + c)
        os.makedirs(b)
        image(b + "/xzg_loader.bin", "ldr1", 500000, 0x55)
        json.dump({"project_version": "ldr1"}, open(b + "/project_description.json", "w"))
        args += ["--loader", "%s=%s" % (c, b)]
    br = os.path.join(tmp, "build-bridge"); os.makedirs(br)
    open(br + "/xzg_bridge.bin", "wb").write(b"\xE9" * 1000)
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
        check(e); assert e["proto"] >= 2 and e["version"] == "ldr1"
    check(m["certs"]); check(m["bridge"]["esp32"])
    fl = json.load(open(os.path.join(out, "flash.json")))
    for n in VARS:
        offs = [x["offset"] for x in fl["variants"][n]]
        assert offs == sorted(offs) and len(offs) == 6, n
        assert all(os.path.isfile(os.path.join(out, x["file"])) for x in fl["variants"][n]), n
    # rejected: bad tag, old repo flag, a missing variant, unknown variant name
    for extra in (["--tag", "v20261215-abcdef0"], ["--tag", "2026121"], ["--repo", "o/r"]):
        assert subprocess.run(base + ["--allow-dirty"] + extra + args, capture_output=True).returncode != 0, extra
    assert subprocess.run(base + ["--allow-dirty"] + args[1:], capture_output=True).returncode != 0, "missing variant"
    assert subprocess.run(base + ["--allow-dirty", "--partial", "esp32-zb4mb=" + args[0].split("=")[1]] + args[8:],
                          capture_output=True).returncode != 0, "old variant name"
print("OK")
