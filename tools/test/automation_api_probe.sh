#!/usr/bin/env bash
# automation_api_probe.sh - curl probe of the automations REST API (PLAN §9, SCHEMA.md §C5).
# Usage: tools/test/automation_api_probe.sh <device-ip> [cookie-file]
#   Non-destructive by default: reads status/rules/log, checks guards and validation (/check only).
#   AU_WRITE=1 also re-saves the current rules file unchanged and toggles nothing else.
# Exit code = number of failed checks.
set -u
H=${1:?device ip}; CK=${2:-}
B="http://$H"
C=(curl -s -m 10); [ -n "$CK" ] && C+=(-b "$CK")
fail=0
chk() { # name expected_code actual_code body
  if [ "$2" = "$3" ]; then echo "ok   $1 ($3)"; else echo "FAIL $1: want $2 got $3 :: ${4:0:160}"; fail=$((fail+1)); fi
}
req() { # method path [body] [extra curl args...] -> sets CODE BODY
  local m=$1 p=$2 d=${3:-}; shift 3 2>/dev/null || shift $#
  local out; out=$("${C[@]}" -X "$m" -w '\n%{http_code}' ${d:+--data-binary "$d"} -H 'Content-Type: application/json' "$@" "$B$p")
  CODE=${out##*$'\n'}; BODY=${out%$'\n'*}
}
X=(-H 'X-XZG: 1')

req GET /api/automation;               chk "status" 200 "$CODE" "$BODY"
echo "$BODY" | grep -q '"limits"' && echo "ok   status has limits" || { echo "FAIL status body: ${BODY:0:160}"; fail=$((fail+1)); }
echo "$BODY" | grep -q '"gw":\[{"key":"eth","bin":true}' && echo "ok   status has gw" || { echo "FAIL status gw: ${BODY:0:160}"; fail=$((fail+1)); }
req GET '/api/automation/check?id=0';   chk "check id 0 -> 400" 400 "$CODE" "$BODY"
req GET '/api/automation/check?id=255'; case "$CODE" in 404|409) echo "ok   check missing rule -> $CODE";; *) echo "FAIL check missing rule: $CODE $BODY"; fail=$((fail+1));; esac
req GET /api/automation/rules;         chk "rules get" 200 "$CODE" "$BODY"; RULES=$BODY
req GET /api/automation/log;           chk "log" 200 "$CODE" "$BODY"

# guards
req POST /api/automation/check '{"v":1,"rules":[]}';                                  chk "no X-XZG -> 403" 403 "$CODE" "$BODY"
req POST /api/automation/check '{"v":1,"rules":[]}' -H 'X-XZG: 2';                    chk "bad X-XZG -> 403" 403 "$CODE" "$BODY"
req POST /api/automation/check '{"v":1,"rules":[]}' "${X[@]}" -H 'Origin: http://evil.example'; chk "origin mismatch -> 403" 403 "$CODE" "$BODY"
req POST /api/automation/check '{"v":1,"rules":[]}' "${X[@]}" -H "Origin: http://$H";  chk "origin match -> 200" 200 "$CODE" "$BODY"

# validation (no save)
req POST /api/automation/check '{"v":1,"rules":[]}' "${X[@]}";   chk "check empty" 200 "$CODE" "$BODY"
req POST /api/automation/check '{"v":1,"rules":[' "${X[@]}";     chk "check bad json" 400 "$CODE" "$BODY"; echo "$BODY" | grep -q '"err":"json"' || { echo "FAIL err json: $BODY"; fail=$((fail+1)); }
req POST /api/automation/check '{"v":9,"rules":[]}' "${X[@]}";   chk "check version" 400 "$CODE" "$BODY"
BIG=$(python3 -c 'print("{\"v\":1,\"rules\":[],\"x\":\""+"a"*70000+"\"}")')
req POST /api/automation/check "$BIG" "${X[@]}";                 chk "check too big" 400 "$CODE" "$BODY"

# id routes
req POST /api/automation/run '{"id":250}' "${X[@]}";             [[ "$CODE" == 404 || "$CODE" == 409 ]] && echo "ok   run unknown id ($CODE)" || { echo "FAIL run unknown: $CODE $BODY"; fail=$((fail+1)); }
req POST /api/automation/rule '{"id":250,"on":true}' "${X[@]}";  [[ "$CODE" == 404 || "$CODE" == 409 ]] && echo "ok   rule unknown id ($CODE)" || { echo "FAIL rule unknown: $CODE $BODY"; fail=$((fail+1)); }
req POST /api/automation/run '{"x":1}' "${X[@]}";                chk "run no id" 400 "$CODE" "$BODY"
req POST /api/automation/cfg '{"on":"yes"}' "${X[@]}";           chk "cfg bad type" 400 "$CODE" "$BODY"
req POST /api/automation/safe '{}' "${X[@]}";                    chk "safe without off" 400 "$CODE" "$BODY"

if [ "${AU_WRITE:-0}" = 1 ]; then
  req POST /api/automation/rules "$RULES" "${X[@]}";             chk "rules re-save" 200 "$CODE" "$BODY"
fi
echo "failed: $fail"; exit $fail
