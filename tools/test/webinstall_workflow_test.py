#!/usr/bin/env python3
"""Runs every `run:` block of the release.yml job `webinstall` with bash against a mock GitHub (tools/test/webinstall_test.py) and
a local bare origin, for 3 releases in a row: `installer` stays ONE orphan commit, keeps EVERY stable release, author xyzroe,
the size guard stops an oversized snapshot before the push. Needs PyYAML."""
import json, os, subprocess, sys, tempfile
import yaml

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import webinstall_test as wt  # noqa: E402

job = yaml.safe_load(open(os.path.join(root, ".github/workflows/release.yml")))["jobs"]["webinstall"]
if "uses" in job:  # release.yml calls the reusable workflow (./.github/workflows/installer.yml): test its job
    job = yaml.safe_load(open(os.path.join(root, job["uses"].removeprefix("./"))))["jobs"]["webinstall"]
runs = [s["run"] for s in job["steps"] if "run" in s]
T = tempfile.mkdtemp()
bare = os.path.join(T, "origin.git")


def sh(c, cwd, env=None, ok=True):
    r = subprocess.run(["bash", "-e", "-o", "pipefail", "-c", c], cwd=cwd, env=env, capture_output=True, text=True)
    assert (r.returncode == 0) == ok, (c[:80], r.stdout[-800:], r.stderr[-800:])
    return r.stdout


def o(c):
    return sh(c, bare).strip()


sh("git init -q --bare origin.git && git clone -q origin.git seed 2>/dev/null && cd seed && git checkout -q -b releases && "
   "mkdir -p latest 20261115 && echo '{}' > latest/xzg.json && echo '{}' > 20261115/manifest.json && "
   "git add -A && git -c user.name=t -c user.email=t@t commit -qm s && git push -q origin releases", T)
gc = os.path.join(T, "gitconfig")
open(gc, "w").write('[url "%s"]\n\tinsteadOf = https://x-access-token:tok@github.com/xyzroe/XZG.git\n'
                    '[user]\n\tname = wrong\n\temail = wrong@example.invalid\n' % bare)
mk = wt.Mock()
try:
    for n, (tag, fill) in enumerate((("20261228", 0x11), ("20270105", 0x21), ("20270201", 0x31))):
        mk.publish(tag, wt.make_dist(T, tag, fill))
        mk.publish("nightly-" + tag, wt.make_dist(T, tag + ".9", fill), pre=True) if n == 0 else None
        ws = os.path.join(T, "ws-" + tag)
        os.makedirs(ws)
        sh("git init -q && git remote add origin %s && cp -r %s/tools . && git clone -q -b releases %s rel" % (bare, root, bare), ws)
        env = dict(os.environ, GIT_CONFIG_GLOBAL=gc, GITHUB_REF_NAME=tag, GITHUB_REPOSITORY="xyzroe/XZG", GH_TOKEN="tok",
                   NAME="xyzroe", EMAIL="i@xyzroe.cc", LIMIT_MB="800", GITHUB_API_URL=mk.base + "/api",
                   GITHUB_STEP_SUMMARY=os.path.join(ws, "summary"))
        for r in runs:
            sh(r, ws, env)
        assert o("git rev-list --count installer") == "1"
        tree = o("git ls-tree --name-only installer").split()
        assert tree == sorted(["20261228", "20270105", "20270201"][:n + 1] + ["README.md", "index.json"]), tree
        print(tag, open(env["GITHUB_STEP_SUMMARY"]).read().strip())
    assert o("git log -1 --format='%an <%ae> | %cn <%ce>' installer") == "xyzroe <i@xyzroe.cc> | xyzroe <i@xyzroe.cc>"
    idx = json.loads(o("git show installer:index.json"))
    assert [e["tag"] for e in idx["releases"]] == ["20270201", "20270105", "20261228", "20261115"]
    assert o("git rev-list --count releases") == "1", "the job must not write to releases"
    # size guard: limit 0 MB -> fails before the push, installer unchanged
    before = o("git rev-parse installer")
    ws = os.path.join(T, "ws-guard"); os.makedirs(ws)
    sh("git init -q && git remote add origin %s && cp -r %s/tools . && git clone -q -b releases %s rel" % (bare, root, bare), ws)
    env.update(LIMIT_MB="0", GITHUB_STEP_SUMMARY=os.path.join(ws, "summary"))
    for r in runs[:-1]:
        sh(r, ws, env)
    assert "> 0 MB" in sh(runs[-1], ws, env, ok=False) and o("git rev-parse installer") == before
finally:
    mk.srv.shutdown()
    subprocess.run(["rm", "-rf", T])
print("OK")
