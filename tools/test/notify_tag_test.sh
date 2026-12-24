#!/usr/bin/env bash
# tools/release/notify_tag.sh with a mocked `gh` (MOCK_LATEST, MOCK_PRE): default = Latest, nightly/prerelease refused.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd); bin=$(mktemp -d); trap 'rm -rf "$bin"' EXIT
cat > "$bin/gh" <<'M'
#!/usr/bin/env bash
case "$1 $2" in
  "api repos/o/r/releases/latest") echo "$MOCK_LATEST" ;;
  "release view") [ "$3" = nightly ] && echo true || echo "${MOCK_PRE:-false}" ;;
esac
M
chmod +x "$bin/gh"; export PATH="$bin:$PATH"; fail=0
t() { exp="$1"; shift; out=$("$here/tools/release/notify_tag.sh" o/r "$@" 2>/dev/null) && got="$out" || got=FAIL
      [ "$got" = "$exp" ] && echo "ok   $* -> $got" || { echo "FAIL $* -> $got (want $exp)"; fail=1; }; }
MOCK_LATEST=20261228 t 20261228
MOCK_LATEST=20261228 t 20261228 ""
MOCK_LATEST=20261228 t 20240914 20240914
MOCK_LATEST=20261228 t FAIL nightly
MOCK_LATEST=nightly t FAIL
MOCK_LATEST= t FAIL
MOCK_LATEST=20261228 MOCK_PRE=true t FAIL 20241001
exit $fail
