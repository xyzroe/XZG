#!/usr/bin/env bash
# Publish the nightly build as the orphan branch `nightly`: ONE commit with exactly the files of dist/ (make_release.py --tag nightly)
# plus a README.md with the permanent links, force-pushed over the previous one. No GitHub release, no tag: the old firmware reads
# GitHub releases (20240421-20240914: the first release of the list) and the branches `releases` and `zb_fws` only, the new firmware
# reads /releases/latest. Nobody is offered a nightly; it is downloaded from
#   https://raw.githubusercontent.com/<repo>/nightly/<file>   (no login, CORS *; same file names as a release, tag "nightly")
#
#   nightly_branch.sh <dist dir> <remote url or path> [<repo> [<commit sha>]]
# env: BRANCH (nightly), AUTHOR_NAME/AUTHOR_EMAIL (xyzroe <i@xyzroe.cc>), MAX_FILE_MB (100: GitHub refuses larger files; > 50 warns)
# Refuses: manifest tag other than nightly, a file named in manifest.json/flash.json that is missing, a legacy name (XZG_*, 00_*, 01_*:
# make_release.py never gives them to nightly), a file over MAX_FILE_MB, an existing tag of the same name on the remote (ambiguous ref).
set -euo pipefail
dist=${1:?dist dir}; remote=${2:?remote}; repo=${3:-xyzroe/XZG}; sha=${4:-}
branch=${BRANCH:-nightly}
name=${AUTHOR_NAME:-xyzroe}; email=${AUTHOR_EMAIL:-i@xyzroe.cc}
max=$(( ${MAX_FILE_MB:-100} * 1024 * 1024 ))
die() { echo "nightly_branch: $*" >&2; exit 1; }

dist=$(cd "$dist" && pwd)
if [ ! -f "$dist/manifest.json" ] || [ ! -f "$dist/flash.json" ]; then die "$dist has no manifest.json/flash.json"; fi
python3 - "$dist" "$branch" <<'PY' || exit 1
import json, os, sys
d, tag = sys.argv[1], sys.argv[2]
m = json.load(open(os.path.join(d, "manifest.json")))
f = json.load(open(os.path.join(d, "flash.json")))
err = []
if m.get("tag") != tag or f.get("tag") != tag:
    err.append("manifest/flash tag is %r/%r, not %s" % (m.get("tag"), f.get("tag"), tag))
need = set()
for v in m.get("variants", {}).values():
    need |= {v[k]["file"] for k in ("app", "fs", "full") if k in v}
for k in ("loaders", "bridge"):
    need |= {e["file"] for e in (m.get(k) or {}).values()}
if m.get("certs"):
    need.add(m["certs"]["file"])
for lst in f.get("variants", {}).values():
    need |= {e["file"] for e in lst}
have = set(os.listdir(d))
err += ["missing %s (named in manifest.json/flash.json)" % n for n in sorted(need - have)]
err += ["legacy file %s does not belong to a nightly" % n for n in sorted(have) if n.startswith(("XZG_", "00_", "01_"))]
err += ["unexpected entry %s" % n for n in sorted(have) if not os.path.isfile(os.path.join(d, n)) or n.startswith(".")]
if err:
    sys.exit("nightly_branch: " + "; ".join(err))
PY
for f in "$dist"/*; do
  s=$(wc -c < "$f" | tr -d ' ')
  [ "$s" -lt "$max" ] || die "$(basename "$f") is $s bytes, GitHub refuses files of 100 MiB and more"
  [ "$s" -lt $((50 * 1024 * 1024)) ] || echo "::warning::$(basename "$f") is $s bytes (> 50 MiB)"
done
if git ls-remote --exit-code --tags "$remote" "refs/tags/$branch" >/dev/null 2>&1; then
  die "the remote has a tag '$branch' (old nightly release?): delete the release and the tag first, a branch of the same name is ambiguous"
fi

ver=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["version"])' "$dist/manifest.json")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$dist"/* "$work/"
raw="https://raw.githubusercontent.com/$repo/$branch"
{
  echo "# XZG nightly $ver"
  echo
  echo "Automatic build of the last merge into \`main\`${sha:+ ([${sha:0:7}](https://github.com/$repo/commit/$sha))}. Not a stable release: devices never"
  echo "offer it, install it by file upload or USB. This branch is replaced by every build (one commit, force-pushed)."
  echo "Same files and names as a release, with \`nightly\` instead of the date. Not included: the legacy copies of the bridge"
  echo "(\`XZG_<tag>.ota.bin\`, \`00_...\`, \`01_...\`): for an old Arduino XZG upload \`xzg-bridge-esp32-nightly.bin\`."
  echo
  echo "Permanent links: \`$raw/<file>\`"
  echo
  for f in "$dist"/*; do f=$(basename "$f"); echo "- [$f]($raw/$f)"; done
} > "$work/README.md"
git -C "$work" init -q -b "$branch"
git -C "$work" add -A
git -C "$work" -c user.name="$name" -c user.email="$email" -c commit.gpgsign=false \
  commit -q -m "nightly $ver${sha:+ ($sha)}"
git -C "$work" log -1 --format='%h %an <%ae> | %cn <%ce> | %s'
git -C "$work" push -q -f "$remote" "HEAD:refs/heads/$branch"
n=("$dist"/*)
echo "nightly_branch: ${#n[@]} files -> $raw/"
