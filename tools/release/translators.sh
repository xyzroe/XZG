#!/usr/bin/env bash
# Print a "Translators" markdown block: authors of commits on the i18n branch of xyzroe/XZG
# (Weblate commits carry the translator as author) made since the previous release tag.
# Usage: translators.sh [since-date-ISO]   (default: date of the previous v* tag, else all time)
set -euo pipefail
REPO=${I18N_REPO:-https://github.com/xyzroe/XZG.git}
SINCE=${1:-$(git log -1 --format=%cI "$(git describe --tags --abbrev=0 --match 'v*' HEAD^ 2>/dev/null)" 2>/dev/null || true)}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
git clone -q --bare --single-branch --branch i18n "$REPO" "$T/r" 2>/dev/null || exit 0
names=$(git -C "$T/r" log ${SINCE:+--since="$SINCE"} --format='%aN' i18n \
  | grep -viE '^(weblate|xyzroe)' | sort -u | sed 's/^/- /')
[ -n "$names" ] && printf '## Translators\nThanks to everyone who translated this release:\n%s\n' "$names"
exit 0
