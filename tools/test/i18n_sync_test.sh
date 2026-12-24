#!/usr/bin/env bash
# Local test of the main <-> i18n (Weblate) sync (tools/i18n_sync.py, .github/workflows/i18n_sync.yml steps)
# with throw-away bare repos. No network. Usage: tools/test/i18n_sync_test.sh
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd); S="python3 $ROOT/tools/i18n_sync.py"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; cd "$T"
export GIT_AUTHOR_NAME=xyzroe GIT_AUTHOR_EMAIL=i@xyzroe.cc GIT_COMMITTER_NAME=xyzroe GIT_COMMITTER_EMAIL=i@xyzroe.cc
fail() { echo "FAIL: $*"; exit 1; }
j() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }

git init -q --bare origin.git
git clone -q origin.git w 2>/dev/null; cd w
j websrc/json/en.json '{"a":{"hi":"Hello","n":"{{count}} devices"},"old":"Old"}'
j websrc/json/ru.json '{"a":{"hi":"Привет (main)"},"old":"Старый"}'
git add -A; git commit -qm init; git branch -M main; git push -q origin main
git switch -q -c i18n
j websrc/json/ru.json '{"a":{"hi":"Привет"}}'
j websrc/json/de.json '{"a":{"hi":"Hallo"}}'
git add -A; git commit -qm "weblate initial"; git push -q origin i18n
cd ..

run() {  # run <target> [prefer] -> mimics one workflow job; prints "commit" or "nochange"
  rm -rf m i; git clone -q -b main origin.git m; git clone -q -b i18n origin.git i
  $S merge --main m --i18n i --target "$1" --prefer "${2:-i18n}" >/dev/null
  $S check "$([ "$1" = i18n ] && echo i || echo m)" >/dev/null || fail "check after merge to $1"
  local d; d=$([ "$1" = i18n ] && echo i || echo m)
  git -C $d add websrc/json
  if git -C $d diff --cached --quiet; then echo nochange; return; fi
  git -C $d commit -qm "sync to $1"; git -C $d push -q origin HEAD:"$([ "$1" = i18n ] && echo i18n || echo main)"; echo commit
}
val() { python3 -c "import json,sys;d=json.load(open('$1'));
for k in '$2'.split('.'): d=d.get(k) if isinstance(d,dict) else None
print(d)"; }

# 1. bootstrap: main -> i18n with prefer=main (main holds newer ru text)
[ "$(run i18n main)" = commit ] || fail "bootstrap should commit"
git clone -q -b i18n origin.git c1
[ "$(val c1/websrc/json/ru.json a.hi)" = "Привет (main)" ] || fail "prefer=main not applied"
[ "$(val c1/websrc/json/ru.json old)" = "Старый" ] || fail "ru.old lost"
cmp -s <(python3 -c "import json;print(json.load(open('c1/websrc/json/en.json')))") <(python3 -c "import json;print(json.load(open('w/websrc/json/en.json')))") || fail "en not copied"
echo "ok 1 bootstrap main -> i18n"

# 2. back to main gives de.json (new language) once, then a fixed point in both directions
[ "$(run main)" = commit ] || fail "de.json should reach main"
[ "$(run main)" = nochange ] || fail "loop: main changed twice"
[ "$(run i18n)" = nochange ] || fail "loop: i18n changed after round trip"
echo "ok 2 i18n -> main, fixed point (no loop)"

# 3. Weblate reformats files (indent 2, different key order) -> no commit
rm -rf wb; git clone -q -b i18n origin.git wb
python3 - wb/websrc/json/ru.json <<'EOF'
import json,sys; p=sys.argv[1]; d=json.load(open(p)); d=dict(reversed(list(d.items())))
open(p,"w").write(json.dumps(d,ensure_ascii=False,indent=2))
EOF
git -C wb commit -qam "weblate reformat"; git -C wb push -q origin i18n
[ "$(run main)" = nochange ] || fail "format-only change produced a PR"
[ "$(run i18n)" = nochange ] || fail "format-only change rewritten on i18n"
echo "ok 3 formatting churn ignored"

# 4. Weblate translation + a broken placeholder -> PR content has the good one, drops the broken one
python3 - wb/websrc/json/de.json <<'EOF'
import json,sys; p=sys.argv[1]; d=json.load(open(p)); d["a"]["n"]="{{anzahl}} Geräte"; d["old"]="Alt"
open(p,"w").write(json.dumps(d,ensure_ascii=False,indent=2))
EOF
git -C wb commit -qam "weblate de"; git -C wb push -q origin i18n
[ "$(run main)" = commit ] || fail "translation should reach main"
git clone -q -b main origin.git c4
[ "$(val c4/websrc/json/de.json old)" = Alt ] || fail "de.old missing in main"
[ "$(val c4/websrc/json/de.json a.n)" = None ] || fail "placeholder-mismatch string reached main"
echo "ok 4 Weblate edit -> main, broken placeholder dropped (falls back to en)"

# 5. code PR removes key 'old' and adds 'a.new' in en.json -> i18n drops 'old' everywhere, keeps the rest
rm -rf wm; git clone -q -b main origin.git wm
j wm/websrc/json/en.json '{"a":{"hi":"Hello","n":"{{count}} devices","new":"New"}}'
git -C wm commit -qam "feat: new string"; git -C wm push -q origin main
[ "$(run i18n)" = commit ] || fail "en change should reach i18n"
rm -rf c5; git clone -q -b i18n origin.git c5
[ "$(val c5/websrc/json/de.json old)" = None ] || fail "removed key kept on i18n"
[ "$(val c5/websrc/json/ru.json a.hi)" = "Привет (main)" ] || fail "ru lost"
[ "$(val c5/websrc/json/en.json a.new)" = New ] || fail "new source string missing"
[ "$(run main)" = commit ] || fail "main should lose the removed key in other languages"
[ "$(run main)" = nochange ] && [ "$(run i18n)" = nochange ] || fail "loop after key removal"
echo "ok 5 key removal/addition propagates, fixed point"
echo "ALL OK"
