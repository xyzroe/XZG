#!/usr/bin/env bash
# Sync web UI translations with the `i18n` branch of xyzroe/XZG (Weblate project xzg-fw, component web).
#   tools/i18n-sync.sh pull   - take translations from i18n branch into websrc/json/ (all langs, en.json too)
#   tools/i18n-sync.sh push   - publish local websrc/json/*.json (esp. new keys in en.json) to i18n branch
# Normally not needed: the workflow .github/workflows/i18n_sync.yml syncs both directions automatically
# (merge logic in tools/i18n_sync.py). Manual use only for debugging.
# Needs push access to xyzroe/XZG; use GH_TOKEN env or your git credentials.
set -euo pipefail
REPO=${I18N_REPO:-https://github.com/xyzroe/XZG.git}; BR=i18n
ROOT=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
URL=$REPO; [ -n "${GH_TOKEN:-}" ] && URL=${REPO/https:\/\//https:\/\/xyzroe:$GH_TOKEN@}
git clone -q --branch $BR --single-branch "$URL" "$T/r"
case "${1:-}" in
  pull) cp "$T"/r/websrc/json/*.json "$ROOT/websrc/json/"; echo "pulled; review with git diff websrc/json";;
  push) cp "$ROOT"/websrc/json/*.json "$T/r/websrc/json/"; cd "$T/r"
        git diff --quiet && { echo "nothing to push"; exit 0; }
        git pull -q --rebase 2>/dev/null || true
        git -c user.name="${GIT_AUTHOR_NAME:-xyzroe}" -c user.email="${GIT_AUTHOR_EMAIL:-i@xyzroe.cc}" commit -qam "i18n: sync from XZG_esp-idf"
        git push -q origin $BR; echo pushed;;
  *) echo "usage: $0 pull|push" >&2; exit 2;;
esac
