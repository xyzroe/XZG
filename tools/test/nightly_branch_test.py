#!/usr/bin/env python3
"""tools/release/nightly_branch.sh against a local bare repository, with the files of make_release.py (synthetic builds of
tools/test/release_test.py). Checks: one orphan commit with exactly dist/ + README.md, byte-identical, author/committer, every file
named in manifest.json/flash.json present, the same names as a stable release with "nightly" for the tag minus the legacy copies,
a later run replaces everything (no leftovers, still one commit), refusals; and that release.yml calls the script and publishes no
release or tag."""
import json, os, shutil, subprocess, sys, tempfile
import yaml

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
script = os.path.join(root, "tools/release/nightly_branch.sh")


def run(*a, env=None, ok=True, cwd=None):
    r = subprocess.run(a, capture_output=True, text=True, env=dict(os.environ, **(env or {})), cwd=cwd)
    assert (r.returncode == 0) == ok, (a, r.returncode, r.stdout[-500:], r.stderr[-800:])
    return r


def git(repo, *a):
    return run("git", "-C", repo, *a).stdout.strip()


with tempfile.TemporaryDirectory() as tmp:
    keep = os.path.join(tmp, "keep")
    run(sys.executable, os.path.join(root, "tools/test/release_test.py"), env={"RELEASE_TEST_KEEP": keep})
    dist, stable = os.path.join(keep, "nightly"), os.path.join(keep, "20261223")
    names = sorted(os.listdir(dist))
    # same names as a stable release, "nightly" for the tag; only the legacy copies of the bridge are missing
    legacy = sorted(n for n in os.listdir(stable) if n.startswith(("XZG_", "00_", "01_")))
    assert legacy == ["00_XZG_20261223.ota.bin", "01_XZG_20261223.ota.bin", "XZG_20261223.ota.bin"], legacy
    assert names == sorted(n.replace("20261223", "nightly") for n in os.listdir(stable) if n not in legacy), names
    assert len(names) == 9 * 5 + 2 + 1 + 1 + 2, len(names)   # variants x (app, fs, full, boot, ptable), loaders, certs, bridge, manifest, flash

    remote = os.path.join(tmp, "remote.git")
    run("git", "init", "-q", "--bare", remote)
    sha = "0123456789abcdef0123456789abcdef01234567"
    # first run with an extra file, the second one must drop it
    d1 = os.path.join(tmp, "d1"); shutil.copytree(dist, d1)
    open(os.path.join(d1, "xzg-old-nightly.bin"), "wb").write(b"old")
    run("bash", script, d1, remote, "xyzroe/XZG", sha, env={"AUTHOR_NAME": "", "AUTHOR_EMAIL": ""})
    r = run("bash", script, dist, remote, "xyzroe/XZG", sha)
    assert "files -> https://raw.githubusercontent.com/xyzroe/XZG/nightly/" in r.stdout, r.stdout
    assert git(remote, "rev-list", "--count", "nightly") == "1"
    assert git(remote, "log", "-1", "--format=%P", "nightly") == "", "not an orphan commit"
    assert git(remote, "log", "-1", "--format=%an <%ae>|%cn <%ce>", "nightly") == "xyzroe <i@xyzroe.cc>|xyzroe <i@xyzroe.cc>"
    assert git(remote, "log", "-1", "--format=%s", "nightly").startswith("nightly 20261223 (") and sha in git(remote, "log", "-1", "--format=%s", "nightly")
    tree = sorted(git(remote, "ls-tree", "--name-only", "nightly").splitlines())
    assert tree == sorted(names + ["README.md"]), set(tree) ^ set(names + ["README.md"])
    co = os.path.join(tmp, "co")
    run("git", "clone", "-q", "-b", "nightly", remote, co)
    for n in names:
        assert open(os.path.join(co, n), "rb").read() == open(os.path.join(dist, n), "rb").read(), n
    m, fl = json.load(open(os.path.join(co, "manifest.json"))), json.load(open(os.path.join(co, "flash.json")))
    assert m["tag"] == fl["tag"] == "nightly"
    files = {v[k]["file"] for v in m["variants"].values() for k in ("app", "fs", "full")} | {e["file"] for e in m["loaders"].values()}
    files |= {m["certs"]["file"], m["bridge"]["esp32"]["file"]} | {e["file"] for lst in fl["variants"].values() for e in lst}
    assert all("/" not in f and os.path.isfile(os.path.join(co, f)) for f in files), "manifest/flash.json name a file that is not next to them"
    readme = open(os.path.join(co, "README.md")).read()
    assert all("https://raw.githubusercontent.com/xyzroe/XZG/nightly/" + n in readme for n in names)
    assert git(remote, "tag") == "", "a tag was created"

    # refusals; the branch stays as it is
    head = git(remote, "rev-parse", "nightly")
    def refused(d, why, env=None, rem=remote):
        r = run("bash", script, d, rem, "xyzroe/XZG", sha, env=env, ok=False)
        assert why in r.stderr, (why, r.stderr[-400:])
        assert git(remote, "rev-parse", "nightly") == head
    refused(stable, "not nightly")                                         # a stable dist (and its legacy copies)
    d2 = os.path.join(tmp, "d2"); shutil.copytree(dist, d2)
    shutil.copyfile(os.path.join(d2, "xzg-bridge-esp32-nightly.bin"), os.path.join(d2, "XZG_nightly.ota.bin"))
    refused(d2, "legacy file XZG_nightly.ota.bin")
    os.remove(os.path.join(d2, "XZG_nightly.ota.bin")); os.remove(os.path.join(d2, "xzg-esp32-8mb-nightly-full.bin"))
    refused(d2, "missing xzg-esp32-8mb-nightly-full.bin")
    refused(dist, "GitHub refuses files", env={"MAX_FILE_MB": "4"})           # 4 MB full.bin = 4 MiB
    git(remote, "tag", "nightly", "nightly")
    refused(dist, "has a tag 'nightly'")
    git(remote, "tag", "-d", "nightly")

# release.yml: nightly = this script on push to main; no release, no tag for it
wf = yaml.safe_load(open(os.path.join(root, ".github/workflows/release.yml")))
on = wf[True]
assert on["push"]["branches"] == ["main"] and len(on["push"]["tags"]) == 2 and "docs/**" in on["push"]["paths-ignore"]
assert "github.event_name }}\" = \"push\"" in wf["jobs"]["plan"]["steps"][0]["run"], "push to main must build everything"
steps = wf["jobs"]["release"]["steps"]
st = [s for s in steps if s.get("name", "").startswith("Publish nightly")]
assert len(st) == 1 and "tools/release/nightly_branch.sh dist " in st[0]["run"] and "github.event_name == 'push'" in st[0]["if"]
txt = open(os.path.join(root, ".github/workflows/release.yml")).read()
assert "gh release create nightly" not in txt and "refs/tags/nightly" not in txt and "gh release upload nightly" not in txt
print("nightly_branch_test: ok")
