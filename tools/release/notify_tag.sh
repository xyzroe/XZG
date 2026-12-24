#!/usr/bin/env bash
# Tag to announce (notify_release.yml): $1 if given, else the GitHub "Latest" release (never a prerelease, never nightly).
# Usage: notify_tag.sh <owner/repo> [tag]
set -euo pipefail
R="$1"; T="${2:-}"
[ -n "$T" ] || T=$(gh api "repos/$R/releases/latest" -q .tag_name)
if [ -z "$T" ] || [ "$T" = nightly ]; then echo "notify_tag: refusing '$T' (nightly or empty)" >&2; exit 1; fi
if [ "$(gh release view "$T" -R "$R" --json isPrerelease -q .isPrerelease)" = true ]; then
  echo "notify_tag: $T is a prerelease" >&2; exit 1
fi
echo "$T"
