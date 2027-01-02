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
  $S check $([ "$1" = main ] && echo --complete) "$([ "$1" = i18n ] && echo i || echo m)" >/dev/null || fail "check after merge to $1"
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
[ "$(val c4/websrc/json/de.json a.n)" = "{{count}} devices" ] || fail "placeholder-mismatch string reached main (main gets the English text)"
echo "ok 4 Weblate edit -> main, broken placeholder dropped (English text in main)"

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
rm -rf c5b; git clone -q -b main origin.git c5b; git clone -q -b i18n origin.git c5c
[ "$(val c5b/websrc/json/de.json a.new)" = New ] || fail "main: missing key not filled with English"
[ "$(val c5c/websrc/json/de.json a.new)" = None ] || fail "English copy of main sent to Weblate as a translation"
$S check --complete c5b >/dev/null || fail "main must be complete"
$S check --complete c5c >/dev/null && fail "check --complete must fail on a missing key"
cp -r c5c c5d && $S fill c5d >/dev/null && $S check --complete c5d >/dev/null || fail "fill must complete the files"
echo "ok 5b main complete (English copies), i18n keeps them untranslated, fill"
# 6. coverage: every key used by the code exists in en.json (check --coverage)
cd "$T"; C=cov; mkdir -p $C/websrc/html $C/websrc/js
j $C/websrc/json/en.json '{"p":{"a":{"t":"Title","tt":"Tip"},"zb":{"ui":{"x":"X"},"st":{"s":{"up":"Up","starting":"Starting","down":"Down","error":"Error"}}}},"c":{"ok":"OK","en":"On","dis":"Off"}}'
j $C/websrc/html/a.html '<span data-i18n="p.a.t"></span><input data-i18n="p.a.t[placeholder];p.a.tt[title]">'
j $C/websrc/js/a.js 'const zbT = (k, o) => i18next.t("p.zb." + k, o); const zbUi = (k, o) => zbT("ui." + k, o);
x(i18next.t(on ? "c.en" : "c.dis")); x(zbUi("x")); x(i18next.t("p.zb.st.s." + s)); const M = {a: "c.ok"};'
j $C/websrc/json/de.json '{"c":{"ok":"OK"}}'
$S check --coverage $C >/dev/null || fail "coverage should pass"
python3 -c "import json;p='$C/websrc/json/en.json';d=json.load(open(p));del d['p']['a']['tt'];json.dump(d,open(p,'w'))"
out=$($S check --coverage $C) && fail "removed used key not detected"
grep -q "missing in en.json: p.a.tt" <<<"$out" || fail "missing key not listed: $out"
$S check $C >/dev/null || fail "plain check must not run coverage"
python3 -c "import json;p='$C/websrc/json/en.json';d=json.load(open(p));d['p']['a']['tt']='Tip';del d['c']['dis'];json.dump(d,open(p,'w'))"
out=$($S check --coverage $C) && fail "ternary branch key not detected"
grep -q "missing in en.json: c.dis" <<<"$out" || fail "ternary key not listed"
python3 -c "import json;p='$C/websrc/json/en.json';d=json.load(open(p));d['c']['dis']='Off';del d['p']['zb']['ui']['x'];json.dump(d,open(p,'w'))"
out=$($S check --coverage $C) && fail "helper key not detected"
grep -q "missing in en.json: p.zb.ui.x" <<<"$out" || fail "helper key p.zb.ui.x not listed"
python3 -c "import json;p='$C/websrc/json/en.json';d=json.load(open(p));d['p']['zb']['ui']['x']='X';del d['p']['zb']['st']['s']['down'];json.dump(d,open(p,'w'))"
out=$($S check --coverage $C) && fail "documented dynamic suffix not checked"
grep -q "missing in en.json: p.zb.st.s.down" <<<"$out" || fail "dynamic suffix not listed"
python3 -c "import json;p='$C/websrc/json/en.json';d=json.load(open(p));d['p']['zb']['st']['s']['down']='Down';json.dump(d,open(p,'w'))"
echo 'x(i18next.t("p.new." + v));' >> $C/websrc/js/a.js
out=$($S check --coverage $C) && fail "undocumented run-time prefix not detected"
grep -q "not listed in DYNAMIC.*p.new\." <<<"$out" || fail "undocumented prefix not listed"
$S check --coverage "$ROOT" >/dev/null || fail "the repository itself has keys missing in en.json"
echo "ok 6 coverage: used keys exist in en.json (repo passes, removed key / undocumented prefix fail)"
# 7. Weblate holds an English copy where main has a translation: the translation wins in both directions
rm -rf e; mkdir -p e/m e/i
j e/m/websrc/json/en.json '{"never":"never","ok":"OK"}'
j e/m/websrc/json/es.json '{"never":"nunca","ok":"OK"}'
j e/i/websrc/json/es.json '{"never":"never","ok":"Vale"}'
cp -R e/m e/m2; $S merge --main e/m2 --i18n e/i --target main >/dev/null
[ "$(val e/m2/websrc/json/es.json never)" = "nunca" ] || fail "English copy from Weblate replaced a translation"
[ "$(val e/m2/websrc/json/es.json ok)" = "Vale" ] || fail "Weblate translation not taken"
$S merge --main e/m --i18n e/i --target i18n >/dev/null
[ "$(val e/i/websrc/json/es.json never)" = "nunca" ] || fail "translation not sent to Weblate over its English copy"
echo "ok 7 English copy does not replace a translation"
# 8. the English text changed in code: main's new translation beats Weblate's translation of the old text
rm -rf s; mkdir -p s/m s/i
j s/m/websrc/json/en.json '{"bl":"BLE","k":"Keep"}'
j s/m/websrc/json/de.json '{"bl":"BLE","k":"Alt"}'
j s/i/websrc/json/en.json '{"bl":"Bluetooth","k":"Keep"}'
j s/i/websrc/json/de.json '{"bl":"BT-Proxy","k":"Neu"}'
for first in main i18n; do
  rm -rf s/m2 s/i2; cp -R s/m s/m2; cp -R s/i s/i2
  if [ $first = i18n ]; then $S merge --main s/m2 --i18n s/i2 --target i18n >/dev/null; fi
  $S merge --main s/m2 --i18n s/i2 --target main >/dev/null
  [ "$(val s/m2/websrc/json/de.json bl)" = "BLE" ] || fail "old Weblate translation came back after a source change ($first first)"
  [ "$(val s/m2/websrc/json/de.json k)" = "Neu" ] || fail "Weblate translation of an unchanged source not taken"
done
echo "ok 8 source change: the old translation does not come back"
echo "ALL OK"
