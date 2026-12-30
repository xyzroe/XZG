// Remote translations (websrc/js/functions.js i18nSanitize): fetched JSON is remote data, only strings with exactly the HTML
// tags of the English text survive. Also checks that every shipped translation keeps (almost) all its keys and that the
// gulp build puts only en.json into the FS. Usage: node tools/test/i18n_remote_test.mjs
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), "../..");
const src = fs.readFileSync(path.join(root, "websrc/js/functions.js"), "utf8");
const cut = (a, b) => src.slice(src.indexOf(a), src.indexOf(b, src.indexOf(a)));
const ctx = {};
vm.runInNewContext(cut("const i18nTags", "let i18nEn") + "this.S=i18nSanitize;", ctx);
const S = ctx.S;
let fail = 0;
const ok = (c, m) => (c ? console.log("ok " + m) : (fail++, console.log("FAIL " + m)));
const en = { a: "Plain", b: "Use <b>this</b><br>now", n: { c: "x {{n}}" }, k_one: "{{count}} item", k_other: "{{count}} items" };
const r = S({ a: "<img src=x onerror=alert(1)>", b: "<b>Das</b><br>jetzt", n: { c: "y {{n}}", z: "extra" }, k_few: "{{count}} шт", k_many: "<script>", __proto__: { p: 1 }, x: "unknown" }, en);
ok(r.a === undefined, "tag injected into plain text dropped");
ok(r.b === "<b>Das</b><br>jetzt", "same tags kept");
ok(S({ b: "<b onclick=x>Das</b><br>" }, en).b === undefined, "changed tag attributes dropped");
ok(S({ b: "a > b <b>c</b><br>" }, en).b === undefined, "stray > dropped");
ok(S({ a: 'x" onmouseover=\'a\'' }, en).a === "x” onmouseover=’a’", "quotes cannot leave an HTML attribute");
ok(S({ b: '<b>l\'a</b><br>"' }, en).b === "<b>l’a</b><br>”", "quotes inside the text replaced, tags untouched");
const L = src.match(/let languages = \[([\s\S]*?)\];/)[1].match(/value: "(\w+)"/g).map((x) => x.slice(8, -1));
ok(L.length === 14 && L.every((l) => fs.existsSync(path.join(root, "websrc/json", l + ".json"))), "14 languages in the selector, each has websrc/json/<lang>.json");
ok(r.n.c === "y {{n}}" && r.n.z === undefined && r.x === undefined, "nested kept, unknown keys dropped");
ok(r.k_few === "{{count}} шт" && r.k_many === undefined, "plural forms checked against the English base");
ok(S({ a: 5, b: { x: "y" }, n: "str" }, en).a === undefined && Object.keys(S([1], en)).length === 0 && Object.keys(S(null, en)).length === 0, "wrong types dropped");
ok(!Object.prototype.hasOwnProperty.call(S(JSON.parse('{"__proto__":{"a":"x"}}'), en), "__proto__") && ({}).a === undefined, "no prototype pollution");
const E = JSON.parse(fs.readFileSync(path.join(root, "websrc/json/en.json"), "utf8"));
const count = (o) => Object.values(o).reduce((n, v) => n + (typeof v === "object" ? count(v) : 1), 0);
for (const f of fs.readdirSync(path.join(root, "websrc/json")).filter((f) => f !== "en.json")) {
  const j = JSON.parse(fs.readFileSync(path.join(root, "websrc/json", f), "utf8"));
  const a = count(j), b = count(S(j, E));
  ok(a === b, `${f}: ${b}/${a} strings pass the sanitizer`);
  ok(/\{\{ex\}\}/.test(j.p.zb.d.optHint), `${f}: optHint takes the JSON examples from the code`);
}
ok(/\{\{ex\}\}/.test(E.p.zb.d.optHint) && /zbT\("d\.optHint", \{ ex: ZB_OPT_EX/.test(fs.readFileSync(path.join(root, "websrc/js/zigbee.js"), "utf8")), "optHint examples passed by zigbee.js");
const g = fs.readFileSync(path.join(root, "tools/web/gulpfile.js"), "utf8");
ok(/src\("\.\.\/\.\.\/websrc\/json\/en\.json"\)/.test(g) && g.includes("__XZG_I18N_REF__"), "gulp: FS gets en.json only, ref injected");
ok(src.includes('"__XZG_I18N_REF__"') && !fs.existsSync(path.join(root, "websrc/js/i18nextHttp.min.js")), "functions.js placeholder, no http backend");
console.log(fail ? fail + " FAILED" : "ALL OK");
process.exit(fail ? 1 : 0);
