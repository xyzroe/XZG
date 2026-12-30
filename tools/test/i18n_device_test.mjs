// Web UI language on the device (docs/I18N.md): the browser loads only /json/lang.json and cleans it (functions.js
// i18nSanitize, no English reference: strings only, the tag <br>, no other < >, no ASCII quotes); the firmware list of
// languages matches the selector; every shipped language file is complete and passes unchanged in meaning; the FS gets one
// language file (English) and the page has no switching logic left. Usage: node tools/test/i18n_device_test.mjs
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../..");
const src = fs.readFileSync(path.join(root, "websrc/js/functions.js"), "utf8");
const cut = (a, b) => src.slice(src.indexOf(a), src.indexOf(b, src.indexOf(a)));
const ctx = {};
vm.runInNewContext(cut("const i18nText", "// what the device serves") + "this.S=i18nSanitize;", ctx);
const S = ctx.S;
let fail = 0;
const ok = (c, m) => (c ? console.log("ok " + m) : (fail++, console.log("FAIL " + m)));
const r = S({ a: "<img src=x onerror=alert(1)>", b: "<b>Das</b><br>jetzt", n: { c: "y {{n}}" }, k_few: "{{count}} шт", x: "<script>alert(1)</script>", __proto__: { p: 1 } });
ok(r.a === "‹img src=x onerror=alert(1)›" && !/[<>]/.test(r.a), "injected tag defused (no < >)");
ok(r.b === "‹b›Das‹/b›<br>jetzt", "only <br> stays a tag");
ok(r.x === "‹script›alert(1)‹/script›", "script tag defused");
ok(S({ b: "<br onclick=x>" }).b === "‹br onclick=x›" && S({ b: "<BR>" }).b === "‹BR›", "<br> with attributes or other spelling defused");
ok(S({ a: 'x" onmouseover=\'a\'' }).a === "x” onmouseover=’a’", "quotes cannot leave an HTML attribute");
ok(r.n.c === "y {{n}}" && r.k_few === "{{count}} шт", "nested and plural keys kept");
ok(Object.keys(S({ a: 5, b: ["x"], c: null, d: true })).length === 0 && Object.keys(S([1])).length === 0 && Object.keys(S(null)).length === 0 && Object.keys(S("x")).length === 0, "wrong types dropped");
ok(!Object.prototype.hasOwnProperty.call(S(JSON.parse('{"__proto__":{"a":"x"},"constructor":"c","a b":"x","a<":"y"}')), "__proto__") && ({}).a === undefined && Object.keys(S(JSON.parse('{"constructor":"c","a b":"x","a<":"y"}'))).length === 0, "no prototype pollution, odd keys dropped");
let deep = { v: "x" };
for (let i = 0; i < 40; i++) deep = { d: deep };
ok(JSON.stringify(S(deep)).length < 200, "nesting limited");
const L = src.match(/let languages = \[([\s\S]*?)\];/)[1].match(/value: "(\w+)"/g).map((x) => x.slice(8, -1));
const C = fs.readFileSync(path.join(root, "main/i18n_logic.h"), "utf8").match(/i18n_langs\[\] = \{([^}]*)\}/)[1].match(/"(\w+)"/g).map((x) => x.slice(1, -1));
ok(L.length === 14 && L.every((l) => fs.existsSync(path.join(root, "websrc/json", l + ".json"))), "14 languages in the selector, each has websrc/json/<lang>.json");
ok(JSON.stringify(L) === JSON.stringify(C), "selector list = firmware list (main/i18n_logic.h)");
const count = (o) => Object.values(o).reduce((n, v) => n + (typeof v === "object" ? count(v) : 1), 0);
const tagless = (o) => Object.values(o).every((v) => (typeof v === "object" ? tagless(v) : !/[<>]/.test(v.replace(/<br>/g, ""))));
for (const f of fs.readdirSync(path.join(root, "websrc/json"))) {
  const j = JSON.parse(fs.readFileSync(path.join(root, "websrc/json", f), "utf8"));
  const s = S(j);
  ok(count(j) === count(s) && tagless(s) && fs.statSync(path.join(root, "websrc/json", f)).size < 400000, `${f}: all ${count(j)} strings kept, under the size limit`);
}
const g = fs.readFileSync(path.join(root, "tools/web/gulpfile.js"), "utf8");
ok(/src\("\.\.\/\.\.\/websrc\/json\/en\.json"\)/.test(g) && /basename = "lang\.json"/.test(g) && !g.includes("__XZG_I18N_REF__"), "gulp: the FS gets English as json/lang.json only");
const i18n = cut("// Languages (docs/I18N.md)", "function localize()");
ok(!/localStorage|navigator\.(user)?[lL]anguage|raw\.githubusercontent|ghUrl|I18N_REF/.test(i18n) && !src.includes("selected-lang") && !src.includes("xzg-gh-mirror"), "no browser fetch, cache, detection or switching left");
ok(src.includes('fetch("/json/lang.json"') && !src.includes("/json/en.json"), "the page loads only /json/lang.json");
ok(/<select id="lang" class="form-select" name="lang">/.test(fs.readFileSync(path.join(root, "websrc/html/general.html"), "utf8")), "General page: the select is a saved setting (name=lang)");
const zjs = fs.readFileSync(path.join(root, "websrc/js/zigbee.js"), "utf8");
for (const f of fs.readdirSync(path.join(root, "websrc/json")).filter((f) => f.endsWith(".json"))) {
  const j = JSON.parse(fs.readFileSync(path.join(root, "websrc/json", f), "utf8"));
  ok(/\{\{ex\}\}/.test(S(j).p.zb.d.optHint), `${f}: optHint takes the JSON examples from the code`);
}
ok(/zbT\("d\.optHint", \{ ex: ZB_OPT_EX/.test(zjs), "optHint examples passed by zigbee.js");
console.log(fail ? fail + " FAILED" : "ALL OK");
process.exit(fail ? 1 : 0);
